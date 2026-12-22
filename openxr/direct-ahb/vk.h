// SPDX-License-Identifier: GPL-3.0-only
// Vulkan producer for a color buffer owned by an OpenXR GLES swapchain.
#define VK(x) do {VkResult r_=(x);if(r_!=VK_SUCCESS){ERR("failed %s vk=%d",#x,r_);return false;}}while(0)
struct Fd {
    int v=-1;
    ~Fd(){if(v>=0)::close(v);}
};

struct Vulkan {
#if PACIFIC_SUBMIT_GUARD
    SubmitGuard guard;
#endif
    static constexpr auto format=VK_FORMAT_R8G8B8A8_UNORM;
    static constexpr auto sync=VK_EXTERNAL_SEMAPHORE_HANDLE_TYPE_SYNC_FD_BIT;
    static constexpr VkImageSubresourceRange all={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
    static constexpr auto handle=VK_EXTERNAL_MEMORY_HANDLE_TYPE_ANDROID_HARDWARE_BUFFER_BIT_ANDROID;
    struct Target {
        VkImage image;
        VkDeviceMemory memory;
        VkImageView view;
        VkFramebuffer fb;
        VkFence complete;
        VkSemaphore ready,done;
        VkCommandBuffer cmd;
        bool pending;
    } targets[8];
    VkInstance instance;
    VkPhysicalDevice physical;
    VkDevice device;
    VkQueue queue;
    uint32_t family,reuses,late,completed;
    VkCommandPool pool;
    VkRenderPass pass;
    PFN_vkGetAndroidHardwareBufferPropertiesANDROID properties;
    PFN_vkImportSemaphoreFdKHR importFd;
    PFN_vkGetSemaphoreFdKHR exportFd;
    bool init(){
        VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
        app.apiVersion=VK_API_VERSION_1_1;
        VkInstanceCreateInfo ci{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
        ci.pApplicationInfo=&app;
        VK(vkCreateInstance(&ci,nullptr,&instance));
        uint32_t n=1;
        VK(vkEnumeratePhysicalDevices(instance,&n,&physical));
        CHECK(n==1);
        VkPhysicalDeviceProperties p;
        vkGetPhysicalDeviceProperties(physical,&p);
        CHECK(p.apiVersion>=VK_API_VERSION_1_1);
        VkPhysicalDeviceExternalSemaphoreInfo request{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTERNAL_SEMAPHORE_INFO};
        request.handleType=sync;
        VkExternalSemaphoreProperties cap{VK_STRUCTURE_TYPE_EXTERNAL_SEMAPHORE_PROPERTIES};
        vkGetPhysicalDeviceExternalSemaphoreProperties(physical,&request,&cap);
        LOG("gpu=%s api=%x sync_fd=%x",p.deviceName,p.apiVersion,cap.externalSemaphoreFeatures);
        CHECK((cap.externalSemaphoreFeatures&3)==3);
        VkQueueFamilyProperties families[16];
        n=16;
        vkGetPhysicalDeviceQueueFamilyProperties(physical,&n,families);
        for(family=0;family<n;++family)if(families[family].queueFlags&VK_QUEUE_GRAPHICS_BIT)break;
        CHECK(family<n);
        float priority=1;
        VkDeviceQueueCreateInfo createQueue{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
        createQueue.queueFamilyIndex=family;createQueue.pQueuePriorities=&priority;createQueue.queueCount=1;
        const char *ext[]={VK_ANDROID_EXTERNAL_MEMORY_ANDROID_HARDWARE_BUFFER_EXTENSION_NAME,
            VK_KHR_EXTERNAL_SEMAPHORE_FD_EXTENSION_NAME,VK_EXT_QUEUE_FAMILY_FOREIGN_EXTENSION_NAME};
        VkDeviceCreateInfo dc{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
        dc.pQueueCreateInfos=&createQueue;dc.queueCreateInfoCount=1;dc.ppEnabledExtensionNames=ext;
        dc.enabledExtensionCount=3;
        VK(vkCreateDevice(physical,&dc,nullptr,&device));
        vkGetDeviceQueue(device,family,0,&queue);
#define ENTRY(v,n) v=reinterpret_cast<decltype(v)>(vkGetDeviceProcAddr(device,#n));CHECK(v)
        ENTRY(properties,vkGetAndroidHardwareBufferPropertiesANDROID);
        ENTRY(importFd,vkImportSemaphoreFdKHR);
        ENTRY(exportFd,vkGetSemaphoreFdKHR);
#undef ENTRY
        VkCommandPoolCreateInfo pc{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
        pc.queueFamilyIndex=family;pc.flags=VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
        VK(vkCreateCommandPool(device,&pc,nullptr,&pool));
        VkAttachmentDescription a{};
        a.format=format;a.samples=VK_SAMPLE_COUNT_1_BIT;
        a.loadOp=VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        a.storeOp=VK_ATTACHMENT_STORE_OP_STORE;
        a.stencilLoadOp=VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        a.stencilStoreOp=VK_ATTACHMENT_STORE_OP_DONT_CARE;
        a.initialLayout=a.finalLayout=VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        VkAttachmentReference ref{0,VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
        VkSubpassDescription sub{};
        sub.colorAttachmentCount=1;sub.pColorAttachments=&ref;
        VkRenderPassCreateInfo rp{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
        rp.attachmentCount=1;rp.pAttachments=&a;rp.subpassCount=1;rp.pSubpasses=&sub;
        VK(vkCreateRenderPass(device,&rp,nullptr,&pass));
        return true;
    }

    bool open(Target &t,AHardwareBuffer *b){
        VkAndroidHardwareBufferFormatPropertiesANDROID fmt{VK_STRUCTURE_TYPE_ANDROID_HARDWARE_BUFFER_FORMAT_PROPERTIES_ANDROID};
        VkAndroidHardwareBufferPropertiesANDROID prop{VK_STRUCTURE_TYPE_ANDROID_HARDWARE_BUFFER_PROPERTIES_ANDROID,&fmt};
        VK(properties(device,b,&prop));
        LOG("import format=%d features=%x types=%x bytes=%llu",fmt.format,fmt.formatFeatures,
            prop.memoryTypeBits,(unsigned long long)prop.allocationSize);
        CHECK(fmt.format==format && prop.memoryTypeBits && prop.allocationSize);
        CHECK(fmt.formatFeatures&VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT);
        VkExternalMemoryImageCreateInfo external{VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_IMAGE_CREATE_INFO};
        external.handleTypes=handle;
        VkImageCreateInfo image{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,&external};
        image.imageType=VK_IMAGE_TYPE_2D;image.format=format;
        image.extent={2*width,height,1};image.mipLevels=image.arrayLayers=1;
        image.samples=VK_SAMPLE_COUNT_1_BIT;image.tiling=VK_IMAGE_TILING_OPTIMAL;
        image.usage=VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
        VK(vkCreateImage(device,&image,nullptr,&t.image));
        // Android allocations provide memoryTypeBits and size before binding.
        VkMemoryDedicatedAllocateInfo dedicated{VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO};
        dedicated.image=t.image;
        VkImportAndroidHardwareBufferInfoANDROID in{VK_STRUCTURE_TYPE_IMPORT_ANDROID_HARDWARE_BUFFER_INFO_ANDROID,&dedicated};
        in.buffer=b;
        VkMemoryAllocateInfo m{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,&in};
        m.allocationSize=prop.allocationSize;m.memoryTypeIndex=__builtin_ctz(prop.memoryTypeBits);
        VK(vkAllocateMemory(device,&m,nullptr,&t.memory));
        VK(vkBindImageMemory(device,t.image,t.memory,0));
        VkImageViewCreateInfo v{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        v.image=t.image;v.viewType=VK_IMAGE_VIEW_TYPE_2D;v.format=format;v.subresourceRange=all;
        VK(vkCreateImageView(device,&v,nullptr,&t.view));
        VkFramebufferCreateInfo fb{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
        fb.renderPass=pass;fb.width=2*width;fb.height=height;fb.layers=1;
        fb.attachmentCount=1;fb.pAttachments=&t.view;
        VK(vkCreateFramebuffer(device,&fb,nullptr,&t.fb));
        VkCommandBufferAllocateInfo c{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
        c.commandPool=pool;c.commandBufferCount=1;
        VK(vkAllocateCommandBuffers(device,&c,&t.cmd));
        VkFenceCreateInfo f{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
        VK(vkCreateFence(device,&f,nullptr,&t.complete));
        VkSemaphoreCreateInfo sem{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
        VK(vkCreateSemaphore(device,&sem,nullptr,&t.ready));
        VkExportSemaphoreCreateInfo externalSem{VK_STRUCTURE_TYPE_EXPORT_SEMAPHORE_CREATE_INFO};
        externalSem.handleTypes=sync;
        sem.pNext=&externalSem;
        VK(vkCreateSemaphore(device,&sem,nullptr,&t.done));
        return true;
    }

    void ownership(Target &t,bool acquire){
        VkImageMemoryBarrier b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
        b.oldLayout=acquire?VK_IMAGE_LAYOUT_GENERAL:VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        b.newLayout=acquire?VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL:VK_IMAGE_LAYOUT_GENERAL;
        b.srcQueueFamilyIndex=acquire?VK_QUEUE_FAMILY_FOREIGN_EXT:family;
        b.dstQueueFamilyIndex=acquire?family:VK_QUEUE_FAMILY_FOREIGN_EXT;
        b.srcAccessMask=acquire?0:VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        b.dstAccessMask=acquire?VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT:0;
        b.image=t.image;b.subresourceRange=all;
        auto color=VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        vkCmdPipelineBarrier(t.cmd,acquire?VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT:color,
            acquire?color:VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,0,0,nullptr,0,nullptr,1,&b);
    }

    bool render(uint32_t slot,AHardwareBuffer *b,unsigned bit,Fd &in,Fd &out){
        auto &t=targets[slot];
        if(!t.fb && !open(t,b))return false;
        if(t.pending){
            ++reuses;
            auto status=vkGetFenceStatus(device,t.complete);
            if(status==VK_NOT_READY){
                ++late;
                VK(vkWaitForFences(device,1,&t.complete,VK_TRUE,2000000000ULL));
            }else CHECK(status==VK_SUCCESS);
            t.pending=false;
            VK(vkResetFences(device,1,&t.complete));
            VK(vkResetCommandBuffer(t.cmd,0));
        }
        VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        begin.flags=VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        VK(vkBeginCommandBuffer(t.cmd,&begin));
        ownership(t,true);
        VkRenderPassBeginInfo rp{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
        rp.renderPass=pass;rp.framebuffer=t.fb;rp.renderArea.extent={2*width,height};
        vkCmdBeginRenderPass(t.cmd,&rp,VK_SUBPASS_CONTENTS_INLINE);
        auto rect=[&](int x,int y,uint32_t w,uint32_t h,float r,float g,float blue){
            VkClearAttachment a{};
            a.aspectMask=VK_IMAGE_ASPECT_COLOR_BIT;
            a.clearValue.color={{r,g,blue,1}};
            VkClearRect region{{{x,y},{w,h}},0,1};
            vkCmdClearAttachments(t.cmd,1,&a,1,&region);
        };
        for(int eye=0;eye<2;++eye){
            const int x=eye*width;
            rect(x,0,width,height,eye,1,1-eye);
            rect(x+width/4,height/4,width/2,128,bit,eye,1-bit);
            for(int stripe=0;stripe<=eye;++stripe)
                rect(x+width/4,1000+stripe*100,width/2,48,0,0,0);
        }
        vkCmdEndRenderPass(t.cmd);
        ownership(t,false);
        VK(vkEndCommandBuffer(t.cmd));
        VkImportSemaphoreFdInfoKHR wait{VK_STRUCTURE_TYPE_IMPORT_SEMAPHORE_FD_INFO_KHR};
        wait.semaphore=t.ready;wait.flags=VK_SEMAPHORE_IMPORT_TEMPORARY_BIT;
        wait.handleType=sync;wait.fd=in.v;
        VK(importFd(device,&wait));
        in.v=-1;
        VkPipelineStageFlags stage=VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
        VkSubmitInfo s{VK_STRUCTURE_TYPE_SUBMIT_INFO};
        s.waitSemaphoreCount=1;s.pWaitSemaphores=&t.ready;s.pWaitDstStageMask=&stage;
        s.commandBufferCount=1;s.pCommandBuffers=&t.cmd;
        s.signalSemaphoreCount=1;s.pSignalSemaphores=&t.done;
#if PACIFIC_SUBMIT_GUARD
        guard.defer(now,[](const timespec *at){
            return clock_nanosleep(CLOCK_MONOTONIC,TIMER_ABSTIME,at,nullptr);
        });
#endif
        VK(vkQueueSubmit(queue,1,&s,t.complete));
#if PACIFIC_SUBMIT_GUARD
        if(guard.resume)guard.submitted=now();
#endif
        t.pending=true;
        VkSemaphoreGetFdInfoKHR signal{VK_STRUCTURE_TYPE_SEMAPHORE_GET_FD_INFO_KHR};
        signal.semaphore=t.done;signal.handleType=sync;
        VK(exportFd(device,&signal,&out.v));
        // VK_KHR_external_semaphore_fd permits -1 for already-signalled sync_fd.
        if(out.v==-1)++completed;
        CHECK(out.v>=-1);
        return true;
    }

    void close(){
#if PACIFIC_SUBMIT_GUARD
        LOG("guard considered=%u deferred=%u errors=%u",guard.considered,guard.deferred,guard.errors);
#endif
        LOG("vulkan reuses=%u stalled=%u already_signaled=%u",reuses,late,completed);
        if(device){
            for(auto &t:targets)if(t.pending)
                if(vkWaitForFences(device,1,&t.complete,VK_TRUE,2000000000ULL)!=VK_SUCCESS){
                    ERR("failed draining Vulkan");
                    return;
                }
            if(pool)vkDestroyCommandPool(device,pool,nullptr);
            for(auto &t:targets){
                if(t.complete)vkDestroyFence(device,t.complete,nullptr);
                if(t.ready)vkDestroySemaphore(device,t.ready,nullptr);
                if(t.done)vkDestroySemaphore(device,t.done,nullptr);
                if(t.fb)vkDestroyFramebuffer(device,t.fb,nullptr);
                if(t.view)vkDestroyImageView(device,t.view,nullptr);
                if(t.image)vkDestroyImage(device,t.image,nullptr);
                if(t.memory)vkFreeMemory(device,t.memory,nullptr);
            }
            if(pass)vkDestroyRenderPass(device,pass,nullptr);
            vkDestroyDevice(device,nullptr);
        }
        if(instance)vkDestroyInstance(instance,nullptr);
    }
};
#undef VK
