// SPDX-License-Identifier: Apache-2.0
// Offscreen smoke test. No XR runtime, surface, or sensor data collection.
#include <android/log.h>
#include <android/sensor.h>
#include <jni.h>
#include <vulkan/vulkan.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include "shaders.h"

#define LOG(...) __android_log_print(ANDROID_LOG_INFO,"GoMonado",__VA_ARGS__)
#define TRY(op) do { auto result=(op); if (result != VK_SUCCESS) { \
    LOG("failure line=%d result=%d",__LINE__,int(result)); return false; } } while (0)
#define NEED(op) do { if (!(op)) { LOG("failed line=%d",__LINE__); return false; } } while (0)

namespace {
constexpr unsigned maxLayers = 32, views = 2, slots = maxLayers * views;
constexpr unsigned width = 128, height = 64, stride = 256;
constexpr unsigned upload = slots * stride, readback = upload + slots * 4;
constexpr unsigned bytes = readback + width * height * 4;
constexpr auto format = VK_FORMAT_R8G8B8A8_UNORM;
struct Image {
    VkImage image{};
    VkDeviceMemory allocation{};
    VkImageView view{};
};

struct Run {
    VkInstance instance{};
    VkPhysicalDevice gpu{};
    VkDevice device{};
    VkQueue queue{};
    VkCommandPool commands{};
    VkCommandBuffer cmd{};
    VkFence fence{};
    VkBuffer buffer{};
    VkDeviceMemory memory{};
    uint8_t *map{};
    Image source{}, target{};
    VkSampler sampler{};
    VkDescriptorSetLayout layout{};
    VkDescriptorPool pool{};
    VkDescriptorSet sets[slots]{};
    VkPipelineLayout pipelineLayout{};
    VkRenderPass pass{};
    VkFramebuffer fb{};
    VkShaderModule modules[4]{};
    VkPipeline pipelines[2]{};

    ~Run() {
        if (device) {
            vkDeviceWaitIdle(device);
            vkDestroyFence(device, fence, nullptr);
            vkDestroyCommandPool(device, commands, nullptr);
            for (auto p : pipelines) vkDestroyPipeline(device, p, nullptr);
            for (auto m : modules) vkDestroyShaderModule(device, m, nullptr);
            vkDestroyFramebuffer(device, fb, nullptr);
            vkDestroyRenderPass(device, pass, nullptr);
            vkDestroyPipelineLayout(device, pipelineLayout, nullptr);
            vkDestroyDescriptorPool(device, pool, nullptr);
            vkDestroyDescriptorSetLayout(device, layout, nullptr);
            vkDestroySampler(device, sampler, nullptr);
            for (auto im : {source, target}) {
                vkDestroyImageView(device, im.view, nullptr);
                vkDestroyImage(device, im.image, nullptr);
                vkFreeMemory(device, im.allocation, nullptr);
            }
            if (map) vkUnmapMemory(device, memory);
            vkDestroyBuffer(device, buffer, nullptr);
            vkFreeMemory(device, memory, nullptr);
            vkDestroyDevice(device, nullptr);
        }
        vkDestroyInstance(instance, nullptr);
    }

    bool alloc(VkMemoryRequirements r, unsigned flags, VkDeviceMemory *out) {
        VkPhysicalDeviceMemoryProperties p{};
        vkGetPhysicalDeviceMemoryProperties(gpu, &p);
        for (unsigned i = 0; i < p.memoryTypeCount; ++i) {
            if (!(r.memoryTypeBits & (1u << i)) || (p.memoryTypes[i].propertyFlags & flags) != flags) continue;
            VkMemoryAllocateInfo info{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
            info.allocationSize = r.size;
            info.memoryTypeIndex = i;
            TRY(vkAllocateMemory(device, &info, nullptr, out));
            return true;
        }
        return false;
    }

    bool image(Image &im, unsigned w, unsigned h, unsigned flags) {
        VkImageCreateInfo info{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
        info.imageType = VK_IMAGE_TYPE_2D;
        info.format = format;
        info.extent = {w,h,1};
        info.samples = VK_SAMPLE_COUNT_1_BIT;
        info.mipLevels = info.arrayLayers = 1;
        info.usage = flags;
        TRY(vkCreateImage(device, &info, nullptr, &im.image));
        VkMemoryRequirements r{};
        vkGetImageMemoryRequirements(device, im.image, &r);
        NEED(alloc(r,VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT,&im.allocation));
        TRY(vkBindImageMemory(device, im.image, im.allocation, 0));
        VkImageViewCreateInfo v{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        v.image = im.image;
        v.viewType = VK_IMAGE_VIEW_TYPE_2D;
        v.format = format;
        v.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
        TRY(vkCreateImageView(device, &v, nullptr, &im.view));
        return true;
    }

    bool init() {
        VkInstanceCreateInfo ii{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
        TRY(vkCreateInstance(&ii,nullptr,&instance));
        uint32_t n=1;
        TRY(vkEnumeratePhysicalDevices(instance,&n,&gpu));
        NEED(n==1);
        VkPhysicalDeviceProperties p{};
        vkGetPhysicalDeviceProperties(gpu,&p);
        LOG("gpu=%s samplers=%u sampled=%u", p.deviceName, p.limits.maxPerStageDescriptorSamplers,
            p.limits.maxPerStageDescriptorSampledImages);
        NEED(stride % p.limits.minUniformBufferOffsetAlignment == 0);
        VkQueueFamilyProperties q[16]{};
        n=16;
        vkGetPhysicalDeviceQueueFamilyProperties(gpu,&n,q);
        unsigned family=0;
        while (family<n && !(q[family].queueFlags & VK_QUEUE_GRAPHICS_BIT)) ++family;
        NEED(family<n);
        float priority=1;
        VkDeviceQueueCreateInfo qi{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
        qi.queueCount=1;
        qi.queueFamilyIndex=family;
        qi.pQueuePriorities=&priority;
        VkDeviceCreateInfo di{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
        di.pQueueCreateInfos=&qi;
        di.queueCreateInfoCount=1;
        TRY(vkCreateDevice(gpu,&di,nullptr,&device));
        vkGetDeviceQueue(device,family,0,&queue);
        VkCommandPoolCreateInfo ci{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
        ci.queueFamilyIndex=family;
        TRY(vkCreateCommandPool(device,&ci,nullptr,&commands));
        VkCommandBufferAllocateInfo ai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
        ai.commandBufferCount=1;
        ai.commandPool=commands;
        TRY(vkAllocateCommandBuffers(device,&ai,&cmd));
        VkFenceCreateInfo fi{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
        TRY(vkCreateFence(device,&fi,nullptr,&fence));
        VkBufferCreateInfo bi{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
        bi.size=bytes;
        bi.usage=VK_BUFFER_USAGE_TRANSFER_SRC_BIT|VK_BUFFER_USAGE_TRANSFER_DST_BIT|VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT;
        TRY(vkCreateBuffer(device,&bi,nullptr,&buffer));
        VkMemoryRequirements r{};
        vkGetBufferMemoryRequirements(device,buffer,&r);
        NEED(alloc(r,VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,&memory));
        TRY(vkBindBufferMemory(device,buffer,memory,0));
        TRY(vkMapMemory(device,memory,0,bytes,0,reinterpret_cast<void**>(&map)));
        NEED(image(source,maxLayers,views,VK_IMAGE_USAGE_TRANSFER_DST_BIT|VK_IMAGE_USAGE_SAMPLED_BIT));
        NEED(image(target,width,height,VK_IMAGE_USAGE_TRANSFER_SRC_BIT|VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT));
        VkSamplerCreateInfo si{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
        TRY(vkCreateSampler(device,&si,nullptr,&sampler));
        VkDescriptorSetLayoutBinding bindings[] = {
            {0,VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,1,VK_SHADER_STAGE_VERTEX_BIT|VK_SHADER_STAGE_FRAGMENT_BIT,nullptr},
            {1,VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,1,VK_SHADER_STAGE_FRAGMENT_BIT,nullptr}
        };
        VkDescriptorSetLayoutCreateInfo li{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
        li.bindingCount=2;
        li.pBindings=bindings;
        TRY(vkCreateDescriptorSetLayout(device,&li,nullptr,&layout));
        VkPipelineLayoutCreateInfo pli{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
        pli.setLayoutCount=1;
        pli.pSetLayouts=&layout;
        TRY(vkCreatePipelineLayout(device,&pli,nullptr,&pipelineLayout));
        VkDescriptorPoolSize sizes[]={{bindings[0].descriptorType,slots},{bindings[1].descriptorType,slots}};
        VkDescriptorPoolCreateInfo pi{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
        pi.maxSets=slots;
        pi.poolSizeCount=2;
        pi.pPoolSizes=sizes;
        TRY(vkCreateDescriptorPool(device,&pi,nullptr,&pool));
        for (unsigned i=0;i<slots;++i) {
            VkDescriptorSetAllocateInfo a{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
            a.descriptorPool=pool;
            a.descriptorSetCount=1;
            a.pSetLayouts=&layout;
            TRY(vkAllocateDescriptorSets(device,&a,sets+i));
            VkDescriptorBufferInfo b{buffer,i*stride,128};
            VkDescriptorImageInfo im{sampler,source.view,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
            VkWriteDescriptorSet w[2]{};
            for (unsigned j=0;j<2;++j) {
                w[j].sType=VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
                w[j].dstSet=sets[i];
                w[j].dstBinding=j;
                w[j].descriptorCount=1;
                w[j].descriptorType=bindings[j].descriptorType;
            }
            w[0].pBufferInfo=&b;
            w[1].pImageInfo=&im;
            vkUpdateDescriptorSets(device,2,w,0,nullptr);
        }
        VkAttachmentDescription att{};
        att.format=format;
        att.samples=VK_SAMPLE_COUNT_1_BIT;
        att.loadOp=VK_ATTACHMENT_LOAD_OP_CLEAR;
        att.storeOp=VK_ATTACHMENT_STORE_OP_STORE;
        att.finalLayout=VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
        VkAttachmentReference ref{0,VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
        VkSubpassDescription sub{};
        sub.colorAttachmentCount=1;
        sub.pColorAttachments=&ref;
        VkSubpassDependency dep{0,VK_SUBPASS_EXTERNAL,VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
            VK_PIPELINE_STAGE_TRANSFER_BIT,VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,VK_ACCESS_TRANSFER_READ_BIT,0};
        VkRenderPassCreateInfo rp{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
        rp.attachmentCount=rp.subpassCount=rp.dependencyCount=1;
        rp.pAttachments=&att;
        rp.pSubpasses=&sub;
        rp.pDependencies=&dep;
        TRY(vkCreateRenderPass(device,&rp,nullptr,&pass));
        VkFramebufferCreateInfo f{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
        f.renderPass=pass;
        f.attachmentCount=1;
        f.pAttachments=&target.view;
        f.width=width;
        f.height=height;
        f.layers=1;
        TRY(vkCreateFramebuffer(device,&f,nullptr,&fb));
        return true;
    }

    bool pipeline(unsigned k,const unsigned char *vs,size_t nv,const unsigned char *fs,size_t nf) {
        VkPipelineShaderStageCreateInfo stages[2]{};
        for (unsigned i=0;i<2;++i) {
            VkShaderModuleCreateInfo s{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
            s.pCode=reinterpret_cast<const uint32_t*>(i ? fs : vs);
            s.codeSize=i ? nf : nv;
            TRY(vkCreateShaderModule(device,&s,nullptr,&modules[2*k+i]));
            stages[i].sType=VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
            stages[i].stage=i ? VK_SHADER_STAGE_FRAGMENT_BIT : VK_SHADER_STAGE_VERTEX_BIT;
            stages[i].module=modules[2*k+i];
            stages[i].pName="main";
        }
        VkPipelineVertexInputStateCreateInfo vi{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
        VkPipelineInputAssemblyStateCreateInfo ia{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
        ia.topology=VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP;
        VkPipelineViewportStateCreateInfo vp{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
        vp.viewportCount=vp.scissorCount=1;
        VkPipelineRasterizationStateCreateInfo rs{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
        rs.lineWidth=1;
        VkPipelineMultisampleStateCreateInfo ms{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
        ms.rasterizationSamples=VK_SAMPLE_COUNT_1_BIT;
        VkPipelineColorBlendAttachmentState blend{};
        blend.blendEnable=VK_TRUE;
        blend.srcColorBlendFactor=VK_BLEND_FACTOR_SRC_ALPHA;
        blend.dstColorBlendFactor=blend.dstAlphaBlendFactor=VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
        blend.srcAlphaBlendFactor=VK_BLEND_FACTOR_ONE;
        blend.colorWriteMask=15;
        VkPipelineColorBlendStateCreateInfo cb{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
        cb.attachmentCount=1;
        cb.pAttachments=&blend;
        VkDynamicState states[]={VK_DYNAMIC_STATE_VIEWPORT,VK_DYNAMIC_STATE_SCISSOR};
        VkPipelineDynamicStateCreateInfo dy{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
        dy.dynamicStateCount=2;
        dy.pDynamicStates=states;
        VkGraphicsPipelineCreateInfo pipe{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
        pipe.stageCount=2;
        pipe.pStages=stages;
        pipe.pVertexInputState=&vi;
        pipe.pInputAssemblyState=&ia;
        pipe.pViewportState=&vp;
        pipe.pRasterizationState=&rs;
        pipe.pMultisampleState=&ms;
        pipe.pColorBlendState=&cb;
        pipe.pDynamicState=&dy;
        pipe.layout=pipelineLayout;
        pipe.renderPass=pass;
        TRY(vkCreateGraphicsPipelines(device,VK_NULL_HANDLE,1,&pipe,nullptr,pipelines+k));
        return true;
    }

    void transition(VkImageLayout from, VkImageLayout to, unsigned src, unsigned dst,
                    unsigned before, unsigned after) {
        VkImageMemoryBarrier b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
        b.srcAccessMask=src;
        b.dstAccessMask=dst;
        b.oldLayout=from;
        b.newLayout=to;
        b.srcQueueFamilyIndex=b.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;
        b.image=source.image;
        b.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
        vkCmdPipelineBarrier(cmd,before,after,0,0,nullptr,0,nullptr,1,&b);
    }

    bool frame(unsigned count,bool reverse) {
        memset(map,0,bytes);
        // Each UBO addresses a different texel in a common eye/layer atlas.
        for (unsigned i=0;i<slots;++i) {
            const unsigned layer=i%maxLayers,eye=i/maxLayers;
            float *u=reinterpret_cast<float*>(map+stride*i);
            u[0]=(layer+.5f)/maxLayers;
            u[1]=(eye+.5f)/views;
            if (!layer) {
                u[4]=u[5]=-1;
                u[6]=u[7]=2;
                u+=4;
            }
            u[4]=u[9]=layer?2:1;
            u[19]=1;
            u[20]=u[21]=u[22]=u[23]=1;
            uint8_t *color=map+upload+4*i;
            color[0]=(layer*73+eye*121+reverse*69+21)&255;
            color[1]=(layer*97+eye*23+reverse*93+54)&255;
            color[2]=(eye^reverse)?227:17;
            color[3]=layer?128:255;
        }
        TRY(vkResetCommandPool(device,commands,0));
        VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        TRY(vkBeginCommandBuffer(cmd,&begin));
        transition(VK_IMAGE_LAYOUT_UNDEFINED,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,0,VK_ACCESS_TRANSFER_WRITE_BIT,
                   VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT);
        VkBufferImageCopy copy{};
        copy.bufferOffset=upload;
        copy.imageSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1};
        copy.imageExtent={maxLayers,views,1};
        vkCmdCopyBufferToImage(cmd,buffer,source.image,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,1,&copy);
        transition(VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                   VK_ACCESS_TRANSFER_WRITE_BIT,VK_ACCESS_SHADER_READ_BIT,
                   VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
        VkRenderPassBeginInfo start{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
        VkClearValue black{};
        start.renderPass=pass;
        start.framebuffer=fb;
        start.renderArea.extent={width,height};
        start.clearValueCount=1;
        start.pClearValues=&black;
        vkCmdBeginRenderPass(cmd,&start,VK_SUBPASS_CONTENTS_INLINE);
        constexpr unsigned half=width/2;
        const unsigned stripe=half/count;
        uint8_t expected[width][4]{};
        for (unsigned eye=0;eye<views;++eye) {
            VkViewport vp{float(eye*half),0,float(half),float(height),0,1};
            vkCmdSetViewport(cmd,0,1,&vp);
            for (unsigned j=0;j<count;++j) {
                const unsigned layer=(reverse && j)?count-j:j;
                const unsigned slot=eye*maxLayers+layer;
                const unsigned x0=eye*half+layer*stripe;
                const unsigned x1=eye*half+(layer?std::min(layer+2,count)*stripe:half);
                VkRect2D rect{{int(x0),0},{x1-x0,height}};
                vkCmdSetScissor(cmd,0,1,&rect);
                vkCmdBindPipeline(cmd,VK_PIPELINE_BIND_POINT_GRAPHICS,pipelines[layer?1:0]);
                vkCmdBindDescriptorSets(cmd,VK_PIPELINE_BIND_POINT_GRAPHICS,pipelineLayout,0,1,&sets[slot],0,nullptr);
                vkCmdDraw(cmd,4,1,0,0);
                const uint8_t *color=map+upload+slot*4;
                const unsigned a=color[3];
                for (unsigned x=x0;x<x1;++x) {
                    for (unsigned c=0;c<3;++c)
                        expected[x][c]=(color[c]*a+expected[x][c]*(255-a)+127)/255;
                    expected[x][3]=255;
                }
            }
        }
        vkCmdEndRenderPass(cmd);
        copy.bufferOffset=readback;
        copy.imageExtent={width,height,1};
        vkCmdCopyImageToBuffer(cmd,target.image,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,buffer,1,&copy);
        VkMemoryBarrier barrier{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
        barrier.srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;
        barrier.dstAccessMask=VK_ACCESS_HOST_READ_BIT;
        vkCmdPipelineBarrier(cmd,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_HOST_BIT,0,1,&barrier,0,nullptr,0,nullptr);
        TRY(vkEndCommandBuffer(cmd));
        VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
        submit.commandBufferCount=1;
        submit.pCommandBuffers=&cmd;
        TRY(vkResetFences(device,1,&fence));
        TRY(vkQueueSubmit(queue,1,&submit,fence));
        TRY(vkWaitForFences(device,1,&fence,VK_TRUE,2000000000ULL));
        unsigned wrong[views]{};
        int worst=0;
        for (unsigned y=0;y<height;++y) for (unsigned x=0;x<width;++x) {
            auto pixel=map+readback+4*(x+y*width);
            int error=0;
            for (unsigned c=0;c<4;++c)
                error=std::max(error,std::abs(int(pixel[c])-expected[x][c]));
            worst=std::max(worst,error);
            if (error>2) {
                if (!wrong[x/half]++)
                    LOG("mismatch x=%u y=%u rgba=%u,%u,%u,%u expected=%u,%u,%u,%u",x,y,
                        pixel[0],pixel[1],pixel[2],pixel[3],
                        expected[x][0],expected[x][1],expected[x][2],expected[x][3]);
            }
        }
        LOG("layers=%u reverse=%d pixels=%u bad_left=%u bad_right=%u max_error=%d",
            count,reverse,width*height,wrong[0],wrong[1],worst);
        return worst<=2;
    }

    bool run() {
        NEED(init());
        NEED(pipeline(0,layer_projection_vert,sizeof(layer_projection_vert),layer_projection_frag,sizeof(layer_projection_frag)));
        NEED(pipeline(1,layer_quad_vert,sizeof(layer_quad_vert),layer_quad_frag,sizeof(layer_quad_frag)));
        for (unsigned count:{16u,32u}) for (bool reverse:{false,true}) NEED(frame(count,reverse));
        return true;
    }
};
}

extern "C" JNIEXPORT jboolean JNICALL
Java_org_gorevival_xr14_monado_Probe_probe(JNIEnv*,jclass) {
    LOG("begin");
    ASensorManager *manager=ASensorManager_getInstanceForPackage("org.gorevival.xr14.monado");
    LOG("sensors manager=%d accel=%d gyro=%d",manager!=nullptr,
        manager && ASensorManager_getDefaultSensor(manager,ASENSOR_TYPE_ACCELEROMETER),
        manager && ASensorManager_getDefaultSensor(manager,ASENSOR_TYPE_GYROSCOPE));
    bool ok=Run().run();
#ifdef PACIFIC_MONADO_PROFILE
    extern bool profile_check();
    ok=profile_check() && ok;
#endif
    LOG("finished pass=%d",ok);
    return ok;
}
