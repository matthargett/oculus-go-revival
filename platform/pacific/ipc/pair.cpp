// SPDX-License-Identifier: Apache-2.0
// Inter-process synchronization and stereo sampling test. Neither process
// maps an eye. Only the consumer's six GPU counters are visible to the CPU.
#define VK_USE_PLATFORM_ANDROID_KHR
#include <vulkan/vulkan.h>
#include <android/hardware_buffer.h>
#include <android/log.h>
#include <jni.h>
#include <sys/socket.h>
#include <unistd.h>
#include <errno.h>
#include <cstring>
#include "verify.h"

namespace {
#define LOG(...) __android_log_print(ANDROID_LOG_INFO,"PacificIPC",__VA_ARGS__)
#define CHECK(x) do { if(!(x)) { LOG("pid=%d check line=%d %s errno=%d",getpid(),__LINE__,#x,errno);throw __LINE__; } } while(0)
#define VK(x) do { VkResult result=(x); if(result!=VK_SUCCESS) { LOG("pid=%d Vulkan line=%d %s result=%d",getpid(),__LINE__,#x,result);throw __LINE__; } } while(0)
constexpr uint32_t W=1280,H=1440,Rounds=3;
constexpr VkFormat Format=VK_FORMAT_R8G8B8A8_UNORM;
constexpr auto AHB=VK_EXTERNAL_MEMORY_HANDLE_TYPE_ANDROID_HARDWARE_BUFFER_BIT_ANDROID;
constexpr auto SyncFd=VK_EXTERNAL_SEMAPHORE_HANDLE_TYPE_SYNC_FD_BIT;
constexpr uint32_t External=VK_QUEUE_FAMILY_EXTERNAL;
constexpr VkImageUsageFlags Usage=VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT |
                                  VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
constexpr VkImageSubresourceRange Full={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
constexpr uint32_t colors[Rounds][2]={{0xff0000ff,0xffff0000},{0xff00ff00,0xffff00ff},{0xff00ffff,0xffffff00}};
struct Summary { uint32_t good[2],bad[2],center[2]; };

struct Fd {
    int fd;
    ~Fd(){if(fd>=0) close(fd);}
};
struct Packet { uint32_t sequence; int32_t pid; };

// The socket pair was created in the producer. Binder transferred one
// endpoint to the private service. No named socket or external listener.
static void signalPeer(int sock,uint32_t seq,int fd=-1) {
    Packet p={seq,getpid()};
    iovec iov{&p,sizeof p};
    msghdr m{};
    m.msg_iov=&iov; m.msg_iovlen=1;
    alignas(cmsghdr) char space[CMSG_SPACE(sizeof(int))]{};
    if(fd>=0) {
        m.msg_control=space; m.msg_controllen=sizeof space;
        auto h=CMSG_FIRSTHDR(&m);
        h->cmsg_level=SOL_SOCKET; h->cmsg_type=SCM_RIGHTS;
        h->cmsg_len=CMSG_LEN(sizeof fd);
        memcpy(CMSG_DATA(h),&fd,sizeof fd);
    }
    CHECK(sendmsg(sock,&m,MSG_NOSIGNAL)==sizeof p);
}
static int receive(int sock,uint32_t seq,bool expect=false) {
    Packet p{};
    iovec iov{&p,sizeof p};
    alignas(cmsghdr) char space[CMSG_SPACE(sizeof(int))]{};
    msghdr m{}; m.msg_iov=&iov;m.msg_iovlen=1;
    m.msg_control=space; m.msg_controllen=sizeof space;
    auto size=recvmsg(sock,&m,MSG_CMSG_CLOEXEC);
    auto h=CMSG_FIRSTHDR(&m);
    Fd f{-1};
    if(h) {
        CHECK(h->cmsg_level==SOL_SOCKET && h->cmsg_type==SCM_RIGHTS && h->cmsg_len==CMSG_LEN(sizeof(int)));
        memcpy(&f.fd,CMSG_DATA(h),sizeof(int));
    }
    CHECK(size==sizeof p && !(m.msg_flags&(MSG_TRUNC|MSG_CTRUNC)));
    CHECK(seq==p.sequence && p.pid>0 && p.pid!=getpid() && (f.fd>=0)==expect);
    int fd=f.fd;f.fd=-1;
    return fd;
}

struct Eye {
    AHardwareBuffer *buffer{};
    VkImage image{};
    VkDeviceMemory memory{};
    VkImageView view{};
};
struct Gpu {
    VkInstance instance{};
    VkPhysicalDevice gpu{};
    VkDevice dev{};
    VkQueue queue{};
    uint32_t family{};
    VkPhysicalDeviceMemoryProperties types{};
    VkCommandPool pool{};
    VkCommandBuffer cmd{};
    VkFence fence{};
    VkSemaphore done{},ready{};
    Eye eyes[2]{};
    VkBuffer counts{};
    VkDeviceMemory host{};
    VkSampler sampler{};
    VkDescriptorPool descriptors{};
    VkDescriptorSetLayout layout{};
    VkDescriptorSet sets[2]{};
    VkPipelineLayout pl{};
    VkPipeline pipeline{};
    VkShaderModule module{};
    PFN_vkGetAndroidHardwareBufferPropertiesANDROID properties{};
    PFN_vkImportSemaphoreFdKHR importFd{};
    PFN_vkGetSemaphoreFdKHR exportFd{};
    bool pending{};

    ~Gpu() {
        if(dev) {
            if(pending) vkDeviceWaitIdle(dev);
            vkDestroyPipeline(dev,pipeline,nullptr);
            vkDestroyShaderModule(dev,module,nullptr);
            vkDestroyPipelineLayout(dev,pl,nullptr);
            vkDestroyDescriptorPool(dev,descriptors,nullptr);
            vkDestroyDescriptorSetLayout(dev,layout,nullptr);
            vkDestroySampler(dev,sampler,nullptr);
            vkDestroyBuffer(dev,counts,nullptr);
            vkFreeMemory(dev,host,nullptr);
            for(auto &e:eyes) {
                vkDestroyImageView(dev,e.view,nullptr);
                vkDestroyImage(dev,e.image,nullptr);
                vkFreeMemory(dev,e.memory,nullptr);
                if(e.buffer) AHardwareBuffer_release(e.buffer);
            }
            vkDestroySemaphore(dev,done,nullptr);
            vkDestroySemaphore(dev,ready,nullptr);
            vkDestroyFence(dev,fence,nullptr);
            vkDestroyCommandPool(dev,pool,nullptr);
            vkDestroyDevice(dev,nullptr);
        }
        if(instance)vkDestroyInstance(instance,nullptr);
    }
    void init(bool producer) {
        VkApplicationInfo info{VK_STRUCTURE_TYPE_APPLICATION_INFO};
        info.apiVersion=VK_API_VERSION_1_1;
        VkInstanceCreateInfo ci{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
        ci.pApplicationInfo=&info;
        VK(vkCreateInstance(&ci,nullptr,&instance));
        uint32_t n=1;
        VK(vkEnumeratePhysicalDevices(instance,&n,&gpu));
        CHECK(n==1);
        VkPhysicalDeviceProperties phys{};
        vkGetPhysicalDeviceProperties(gpu,&phys);
        CHECK(phys.apiVersion>=VK_API_VERSION_1_1);
        vkGetPhysicalDeviceMemoryProperties(gpu,&types);
        VkPhysicalDeviceExternalSemaphoreInfo check{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTERNAL_SEMAPHORE_INFO};
        check.handleType=SyncFd;
        VkExternalSemaphoreProperties sem{VK_STRUCTURE_TYPE_EXTERNAL_SEMAPHORE_PROPERTIES};
        vkGetPhysicalDeviceExternalSemaphoreProperties(gpu,&check,&sem);
        LOG("pid=%d role=%s gpu=%s vk=%u sync_fd_features=%x",getpid(),producer?"render":"sample",phys.deviceName,phys.apiVersion,sem.externalSemaphoreFeatures);
        CHECK((sem.externalSemaphoreFeatures & (VK_EXTERNAL_SEMAPHORE_FEATURE_IMPORTABLE_BIT |
               VK_EXTERNAL_SEMAPHORE_FEATURE_EXPORTABLE_BIT))==3);
        VkQueueFamilyProperties families[16]{};
        n=16;vkGetPhysicalDeviceQueueFamilyProperties(gpu,&n,families);
        for(family=0;family<n;++family) if((families[family].queueFlags&3)==3)break;
        CHECK(family<n);
        const float pr=1.f;
        VkDeviceQueueCreateInfo qi{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
        qi.queueFamilyIndex=family;qi.queueCount=1;qi.pQueuePriorities=&pr;
        const char* exts[]={"VK_ANDROID_external_memory_android_hardware_buffer",
                            "VK_KHR_external_semaphore_fd","VK_EXT_queue_family_foreign"};
        VkDeviceCreateInfo dc{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
        dc.queueCreateInfoCount=1;dc.pQueueCreateInfos=&qi;
        dc.enabledExtensionCount=3;dc.ppEnabledExtensionNames=exts;
        VK(vkCreateDevice(gpu,&dc,nullptr,&dev));
        vkGetDeviceQueue(dev,family,0,&queue);
        properties=(PFN_vkGetAndroidHardwareBufferPropertiesANDROID)vkGetDeviceProcAddr(dev,"vkGetAndroidHardwareBufferPropertiesANDROID");
        importFd=(PFN_vkImportSemaphoreFdKHR)vkGetDeviceProcAddr(dev,"vkImportSemaphoreFdKHR");
        exportFd=(PFN_vkGetSemaphoreFdKHR)vkGetDeviceProcAddr(dev,"vkGetSemaphoreFdKHR");
        CHECK(properties && importFd && exportFd);
        VkCommandPoolCreateInfo pc{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
        pc.queueFamilyIndex=family;pc.flags=VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
        VK(vkCreateCommandPool(dev,&pc,nullptr,&pool));
        VkCommandBufferAllocateInfo buf{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
        buf.commandPool=pool;buf.commandBufferCount=1;
        VK(vkAllocateCommandBuffers(dev,&buf,&cmd));
        VkFenceCreateInfo fc{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
        VK(vkCreateFence(dev,&fc,nullptr,&fence));
        VkExportSemaphoreCreateInfo sync{VK_STRUCTURE_TYPE_EXPORT_SEMAPHORE_CREATE_INFO};
        sync.handleTypes=SyncFd;
        VkSemaphoreCreateInfo sc{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
        VK(vkCreateSemaphore(dev,&sc,nullptr,&ready));
        sc.pNext=&sync;
        VK(vkCreateSemaphore(dev,&sc,nullptr,&done));
    }
    uint32_t type(uint32_t mask,VkMemoryPropertyFlags flags) {
        for(uint32_t i=0;i<types.memoryTypeCount;++i)
            if((mask&(1u<<i)) && (types.memoryTypes[i].propertyFlags&flags)==flags)return i;
        LOG("pid=%d no memory type mask=%x flags=%x",getpid(),mask,flags);
        throw __LINE__;
    }
    void share(int sock,bool producer) {
        for(auto &e:eyes) {
            AHardwareBuffer_Desc desc{};
            if(producer) {
                desc.width=W;desc.height=H;desc.layers=1;
                desc.format=AHARDWAREBUFFER_FORMAT_R8G8B8A8_UNORM;
                desc.usage=AHARDWAREBUFFER_USAGE_GPU_SAMPLED_IMAGE|AHARDWAREBUFFER_USAGE_GPU_COLOR_OUTPUT;
                CHECK(!AHardwareBuffer_allocate(&desc,&e.buffer));
            } else {
                CHECK(!AHardwareBuffer_recvHandleFromUnixSocket(sock,&e.buffer));
            }
            AHardwareBuffer_describe(e.buffer,&desc);
            CHECK(desc.width==W && desc.height==H && desc.layers==1 &&
                  desc.format==AHARDWAREBUFFER_FORMAT_R8G8B8A8_UNORM);
            VkAndroidHardwareBufferFormatPropertiesANDROID fmt{VK_STRUCTURE_TYPE_ANDROID_HARDWARE_BUFFER_FORMAT_PROPERTIES_ANDROID};
            VkAndroidHardwareBufferPropertiesANDROID props{VK_STRUCTURE_TYPE_ANDROID_HARDWARE_BUFFER_PROPERTIES_ANDROID,&fmt};
            VK(properties(dev,e.buffer,&props));
            LOG("pid=%d ahb=%td stride=%u size=%llu typeBits=%x format=%d",getpid(),&e-eyes,desc.stride,
                (unsigned long long)props.allocationSize,props.memoryTypeBits,fmt.format);
            CHECK(fmt.format==Format && props.allocationSize>0);
            VkExternalMemoryImageCreateInfo ext{VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_IMAGE_CREATE_INFO};
            ext.handleTypes=AHB;
            VkImageCreateInfo i{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,&ext};
            i.imageType=VK_IMAGE_TYPE_2D;i.format=Format;i.extent={W,H,1};
            i.samples=VK_SAMPLE_COUNT_1_BIT;i.mipLevels=1;i.arrayLayers=1;i.usage=Usage;
            VK(vkCreateImage(dev,&i,nullptr,&e.image));
            // Imported Android allocations specify their own size and types.
            // Querying image requirements before binding is invalid here.
            VkMemoryDedicatedAllocateInfo dedicated{VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO};
            dedicated.image=e.image;
            VkImportAndroidHardwareBufferInfoANDROID ahb{VK_STRUCTURE_TYPE_IMPORT_ANDROID_HARDWARE_BUFFER_INFO_ANDROID,&dedicated};
            ahb.buffer=e.buffer;
            VkMemoryAllocateInfo alloc{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,&ahb};
            alloc.memoryTypeIndex=type(props.memoryTypeBits,VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
            alloc.allocationSize=props.allocationSize;
            VK(vkAllocateMemory(dev,&alloc,nullptr,&e.memory));
            VK(vkBindImageMemory(dev,e.image,e.memory,0));
            if(producer) CHECK(!AHardwareBuffer_sendHandleToUnixSocket(e.buffer,sock));
            else {
                VkImageViewCreateInfo view{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
                view.image=e.image;view.viewType=VK_IMAGE_VIEW_TYPE_2D;view.format=Format;
                view.subresourceRange=Full;
                VK(vkCreateImageView(dev,&view,nullptr,&e.view));
            }
        }
    }
    void verifier() {
        VkBufferCreateInfo b{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
        b.size=sizeof(Summary);b.usage=VK_BUFFER_USAGE_STORAGE_BUFFER_BIT|VK_BUFFER_USAGE_TRANSFER_DST_BIT;
        VK(vkCreateBuffer(dev,&b,nullptr,&counts));
        VkMemoryRequirements req;
        vkGetBufferMemoryRequirements(dev,counts,&req);
        VkMemoryAllocateInfo alloc{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
        alloc.allocationSize=req.size;
        alloc.memoryTypeIndex=type(req.memoryTypeBits,VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
        VK(vkAllocateMemory(dev,&alloc,nullptr,&host));
        VK(vkBindBufferMemory(dev,counts,host,0));
        VkSamplerCreateInfo sci{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
        sci.addressModeU=sci.addressModeV=sci.addressModeW=VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        VK(vkCreateSampler(dev,&sci,nullptr,&sampler));
        VkDescriptorSetLayoutBinding bindings[]={
            {0,VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,1,VK_SHADER_STAGE_COMPUTE_BIT,nullptr},
            {1,VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,1,VK_SHADER_STAGE_COMPUTE_BIT,nullptr}};
        VkDescriptorSetLayoutCreateInfo lc{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
        lc.bindingCount=2;lc.pBindings=bindings;
        VK(vkCreateDescriptorSetLayout(dev,&lc,nullptr,&layout));
        VkDescriptorPoolSize sizes[]={{bindings[0].descriptorType,2},{bindings[1].descriptorType,2}};
        VkDescriptorPoolCreateInfo pc{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
        pc.maxSets=2;pc.poolSizeCount=2;pc.pPoolSizes=sizes;
        VK(vkCreateDescriptorPool(dev,&pc,nullptr,&descriptors));
        VkDescriptorSetLayout layouts[]={layout,layout};
        VkDescriptorSetAllocateInfo setsInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
        setsInfo.descriptorPool=descriptors;setsInfo.descriptorSetCount=2;setsInfo.pSetLayouts=layouts;
        VK(vkAllocateDescriptorSets(dev,&setsInfo,sets));
        for(int i=0;i<2;++i) {
            VkDescriptorImageInfo image{sampler,eyes[i].view,VK_IMAGE_LAYOUT_GENERAL};
            VkDescriptorBufferInfo summary{counts,0,sizeof(Summary)};
            VkWriteDescriptorSet writes[2]{};
            for(uint32_t j=0;j<2;++j) {
                writes[j].sType=VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
                writes[j].dstSet=sets[i];writes[j].dstBinding=j;writes[j].descriptorCount=1;
                writes[j].descriptorType=bindings[j].descriptorType;
            }
            writes[0].pImageInfo=&image;writes[1].pBufferInfo=&summary;
            vkUpdateDescriptorSets(dev,2,writes,0,nullptr);
        }
        VkShaderModuleCreateInfo moduleInfo{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
        moduleInfo.codeSize=sizeof shader;moduleInfo.pCode=shader;
        VK(vkCreateShaderModule(dev,&moduleInfo,nullptr,&module));
        VkPushConstantRange keys{VK_SHADER_STAGE_COMPUTE_BIT,0,8};
        VkPipelineLayoutCreateInfo pli{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
        pli.pSetLayouts=&layout;pli.setLayoutCount=1;pli.pushConstantRangeCount=1;pli.pPushConstantRanges=&keys;
        VK(vkCreatePipelineLayout(dev,&pli,nullptr,&pl));
        VkComputePipelineCreateInfo pipelineInfo{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
        pipelineInfo.layout=pl;
        pipelineInfo.stage={VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO};
        pipelineInfo.stage.stage=VK_SHADER_STAGE_COMPUTE_BIT;
        pipelineInfo.stage.module=module;pipelineInfo.stage.pName="main";
        VK(vkCreateComputePipelines(dev,VK_NULL_HANDLE,1,&pipelineInfo,nullptr,&pipeline));
    }
    void ownership(bool producer,bool acquire,bool initial=false) {
        // Same physical device and driver at both endpoints. Use EXTERNAL,
        // keep GENERAL across matching release/acquire barriers, and only
        // discard the contents when the producer owns the first frame.
        const auto access=producer?VK_ACCESS_TRANSFER_WRITE_BIT:VK_ACCESS_SHADER_READ_BIT;
        const auto stage=producer?VK_PIPELINE_STAGE_TRANSFER_BIT:VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT;
        VkImageMemoryBarrier refs[2]{};
        for(uint32_t i=0;i<2;++i) {
            auto &r=refs[i];
            r.sType=VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
            r.oldLayout=initial?VK_IMAGE_LAYOUT_UNDEFINED:VK_IMAGE_LAYOUT_GENERAL;
            r.newLayout=VK_IMAGE_LAYOUT_GENERAL;
            r.srcQueueFamilyIndex=initial?VK_QUEUE_FAMILY_IGNORED:(acquire?External:family);
            r.dstQueueFamilyIndex=initial?VK_QUEUE_FAMILY_IGNORED:(acquire?family:External);
            r.srcAccessMask=acquire?0:access;r.dstAccessMask=acquire?access:0;
            r.image=eyes[i].image;r.subresourceRange=Full;
        }
        vkCmdPipelineBarrier(cmd,acquire?VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT:stage,
            acquire?stage:VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,0,0,nullptr,0,nullptr,2,refs);
    }
    void record(bool producer,uint32_t round) {
        VK(vkResetCommandBuffer(cmd,0));
        VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        bi.flags=VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        VK(vkBeginCommandBuffer(cmd,&bi));
        ownership(producer,true,producer && !round);
        if(round<Rounds) {
            if(producer) {
                for(uint32_t eye=0;eye<2;++eye) {
                    VkClearColorValue c{};
                    for(uint32_t j=0;j<4;++j)c.float32[j]=((colors[round][eye]>>(8*j))&255)/255.f;
                    vkCmdClearColorImage(cmd,eyes[eye].image,VK_IMAGE_LAYOUT_GENERAL,&c,1,&Full);
                }
            } else {
                vkCmdFillBuffer(cmd,counts,0,sizeof(Summary),0);
                VkMemoryBarrier barrier{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
                barrier.srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;
                barrier.dstAccessMask=VK_ACCESS_SHADER_READ_BIT|VK_ACCESS_SHADER_WRITE_BIT;
                vkCmdPipelineBarrier(cmd,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                                     0,1,&barrier,0,nullptr,0,nullptr);
                vkCmdBindPipeline(cmd,VK_PIPELINE_BIND_POINT_COMPUTE,pipeline);
                for(uint32_t eye=0;eye<2;++eye) {
                    uint32_t values[]={eye,colors[round][eye]};
                    vkCmdPushConstants(cmd,pl,VK_SHADER_STAGE_COMPUTE_BIT,0,sizeof values,values);
                    vkCmdBindDescriptorSets(cmd,VK_PIPELINE_BIND_POINT_COMPUTE,pl,0,1,&sets[eye],0,nullptr);
                    vkCmdDispatch(cmd,W/8,H/8,1);
                }
                barrier.srcAccessMask=VK_ACCESS_SHADER_WRITE_BIT;
                barrier.dstAccessMask=VK_ACCESS_HOST_READ_BIT;
                vkCmdPipelineBarrier(cmd,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,VK_PIPELINE_STAGE_HOST_BIT,
                                     0,1,&barrier,0,nullptr,0,nullptr);
            }
            ownership(producer,false);
        }
        VK(vkEndCommandBuffer(cmd));
    }
    void submit(Fd &incoming,int socket,uint32_t sequence) {
        VkSubmitInfo s{VK_STRUCTURE_TYPE_SUBMIT_INFO};
        s.pCommandBuffers=&cmd;s.commandBufferCount=1;
        VkPipelineStageFlags all=VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
        if(incoming.fd>=0) {
            VkImportSemaphoreFdInfoKHR info{VK_STRUCTURE_TYPE_IMPORT_SEMAPHORE_FD_INFO_KHR};
            info.handleType=SyncFd;info.flags=VK_SEMAPHORE_IMPORT_TEMPORARY_BIT;
            info.semaphore=ready;info.fd=incoming.fd;
            VK(importFd(dev,&info));
            incoming.fd=-1; // Vulkan consumed the descriptor.
            s.waitSemaphoreCount=1;s.pWaitSemaphores=&ready;s.pWaitDstStageMask=&all;
        }
        if(sequence){s.signalSemaphoreCount=1;s.pSignalSemaphores=&done;}
        VK(vkQueueSubmit(queue,1,&s,fence));
        pending=true;
        if(sequence) {
            VkSemaphoreGetFdInfoKHR info{VK_STRUCTURE_TYPE_SEMAPHORE_GET_FD_INFO_KHR};
            info.handleType=SyncFd;info.semaphore=done;
            Fd fd{-1};
            VK(exportFd(dev,&info,&fd.fd));
            CHECK(fd.fd>=0); // No already-signaled sentinel counts as transport.
            signalPeer(socket,sequence,fd.fd);
        }
        LOG("pid=%d submit sequence=%u imported=%u exported=%u",getpid(),sequence,
            s.waitSemaphoreCount,s.signalSemaphoreCount);
    }
    void wait() {
        VK(vkWaitForFences(dev,1,&fence,VK_TRUE,5000000000ULL));
        pending=false;
        VK(vkResetFences(dev,1,&fence));
    }
    void verify(uint32_t round) {
        void *ptr=nullptr;
        VK(vkMapMemory(dev,host,0,VK_WHOLE_SIZE,0,&ptr));
        Summary s{};
        memcpy(&s,ptr,sizeof s);
        vkUnmapMemory(dev,host);
        LOG("pid=%d pair=%u pixels=%u,%u wrong=%u,%u center=%08x,%08x",getpid(),round,
            s.good[0],s.good[1],s.bad[0],s.bad[1],s.center[0],s.center[1]);
        for(uint32_t i=0;i<2;++i)CHECK(s.good[i]==W*H && s.bad[i]==0 && s.center[i]==colors[round][i]);
    }
    void run(int sock,bool producer) {
        init(producer);
        share(sock,producer);
        Fd incoming{-1};
        if(producer) receive(sock,100);
        else {verifier();signalPeer(sock,100);}
        for(uint32_t r=0;r<Rounds;++r) {
            record(producer,r);
            const auto seq=2*r+1;
            if(!producer)incoming.fd=receive(sock,seq,true);
            submit(incoming,sock,producer?seq:seq+1);
            // Export before waiting. The host fence here protects local
            // command buffer reuse and inspection of the GPU result only.
            wait();
            if(producer)incoming.fd=receive(sock,seq+1,true);
            else verify(r);
        }
        if(producer) {
            record(true,Rounds);
            submit(incoming,sock,0); // reacquire the last pair
            wait();
            receive(sock,101);
        } else signalPeer(sock,101);
    }
};
}

extern "C" JNIEXPORT jlong JNICALL Java_org_gorevival_xr14_ipc_Probe_socketPair(JNIEnv*,jclass) {
    int fd[2];
    if(socketpair(AF_UNIX,SOCK_SEQPACKET|SOCK_CLOEXEC,0,fd))return -1;
    return (jlong(fd[1])<<32)|fd[0];
}
extern "C" JNIEXPORT jboolean JNICALL Java_org_gorevival_xr14_ipc_Probe_gpu(JNIEnv*,jclass,jint fd,jboolean producer) {
    try {
        timeval limit{10,0};
        CHECK(!setsockopt(fd,SOL_SOCKET,SO_RCVTIMEO,&limit,sizeof limit));
        CHECK(!setsockopt(fd,SOL_SOCKET,SO_SNDTIMEO,&limit,sizeof limit));
        Gpu g;
        g.run(fd,producer);
        return JNI_TRUE;
    } catch (...) {
        shutdown(fd,SHUT_RDWR);
        return JNI_FALSE;
    }
}
