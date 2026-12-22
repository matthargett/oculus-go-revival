// SPDX-License-Identifier: GPL-3.0-only
// Included in App. Create a Vulkan2 session through the standard loader.
XrGraphicsBindingVulkan2KHR binding{XR_TYPE_GRAPHICS_BINDING_VULKAN2_KHR};
VkQueue queue;
VkCommandPool pool;

#define VK(expr) do { VkResult rc=(expr); if(rc!=VK_SUCCESS){ERR("%s failed %d",#expr,rc);return false;} } while(0)

bool init(XrInstance xr,XrSystemId id) {
#define LOAD(f) PFN_##f f; XR(xrGetInstanceProcAddr(xr,#f,reinterpret_cast<PFN_xrVoidFunction*>(&f)))
    LOAD(xrGetVulkanGraphicsRequirements2KHR);
    LOAD(xrCreateVulkanInstanceKHR);
    LOAD(xrGetVulkanGraphicsDevice2KHR);
    LOAD(xrCreateVulkanDeviceKHR);
#undef LOAD
    XrGraphicsRequirementsVulkan2KHR req{XR_TYPE_GRAPHICS_REQUIREMENTS_VULKAN2_KHR};
    XR(xrGetVulkanGraphicsRequirements2KHR(xr,id,&req));
    VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
    app.apiVersion=VK_API_VERSION_1_1;
    VkInstanceCreateInfo instanceInfo{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    instanceInfo.pApplicationInfo=&app;
    XrVulkanInstanceCreateInfoKHR ci{XR_TYPE_VULKAN_INSTANCE_CREATE_INFO_KHR};
    ci.systemId=id;ci.pfnGetInstanceProcAddr=vkGetInstanceProcAddr;ci.vulkanCreateInfo=&instanceInfo;
    VkResult result;
    XR(xrCreateVulkanInstanceKHR(xr,&ci,&binding.instance,&result));VK(result);
    XrVulkanGraphicsDeviceGetInfoKHR get{XR_TYPE_VULKAN_GRAPHICS_DEVICE_GET_INFO_KHR};
    get.systemId=id;get.vulkanInstance=binding.instance;
    XR(xrGetVulkanGraphicsDevice2KHR(xr,&get,&binding.physicalDevice));
    uint32_t n=8;
    VkQueueFamilyProperties families[8]{};
    vkGetPhysicalDeviceQueueFamilyProperties(binding.physicalDevice,&n,families);
    auto &family=binding.queueFamilyIndex;
    while(family<n && !(families[family].queueFlags&VK_QUEUE_GRAPHICS_BIT))++family;
    if(family==n)return false;
    float priority=1;
    VkDeviceQueueCreateInfo q{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
    q.queueFamilyIndex=family;q.queueCount=1;q.pQueuePriorities=&priority;
    VkDeviceCreateInfo deviceInfo{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
    deviceInfo.queueCreateInfoCount=1;deviceInfo.pQueueCreateInfos=&q;
    XrVulkanDeviceCreateInfoKHR dev{XR_TYPE_VULKAN_DEVICE_CREATE_INFO_KHR};
    dev.systemId=id;dev.pfnGetInstanceProcAddr=vkGetInstanceProcAddr;
    dev.vulkanPhysicalDevice=binding.physicalDevice;dev.vulkanCreateInfo=&deviceInfo;
    XR(xrCreateVulkanDeviceKHR(xr,&dev,&binding.device,&result));VK(result);
    vkGetDeviceQueue(binding.device,family,0,&queue);
    VkCommandPoolCreateInfo cp{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    cp.queueFamilyIndex=family;
    VK(vkCreateCommandPool(binding.device,&cp,nullptr,&pool));
    return true;
}

void shutdown() {
    if(binding.device) {
        vkDestroyCommandPool(binding.device,pool,nullptr);
        vkDestroyDevice(binding.device,nullptr);
    }
    if(binding.instance)vkDestroyInstance(binding.instance,nullptr);
}

bool paint(int i) {
    XrSwapchainImageVulkan2KHR textures[3]{};
    for (auto &t:textures)t.type=XR_TYPE_SWAPCHAIN_IMAGE_VULKAN2_KHR;
    uint32_t n,index;
    XR(xrEnumerateSwapchainImages(images[i],3,&n,reinterpret_cast<XrSwapchainImageBaseHeader*>(textures)));
    XR(xrAcquireSwapchainImage(images[i],nullptr,&index));
    XrSwapchainImageWaitInfo wait{XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO};
    wait.timeout=XR_INFINITE_DURATION;
    XR(xrWaitSwapchainImage(images[i],&wait));
    if(index>=n || n>3)return false;
    if(slices==2 && n!=1)return false;
    for(unsigned slice=0;slice<(cube(i)?6:slices);++slice)
        if(!paintSlice(i,textures[index].image,slice))return false;
    XR(xrReleaseSwapchainImage(images[i],nullptr));
    return true;
}

bool paintSlice(int i,VkImage texture,unsigned slice) {
    auto d=binding.device;
    VkImageViewCreateInfo vi{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    vi.image=texture;vi.format=VK_FORMAT_R8G8B8A8_UNORM;vi.viewType=VK_IMAGE_VIEW_TYPE_2D;
    vi.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,slice,1};
    VkImageView view;
    VK(vkCreateImageView(d,&vi,nullptr,&view));
    VkAttachmentDescription ad{};
    ad.format=vi.format;ad.samples=VK_SAMPLE_COUNT_1_BIT;
    ad.loadOp=ad.stencilLoadOp=VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    ad.storeOp=VK_ATTACHMENT_STORE_OP_STORE;ad.stencilStoreOp=VK_ATTACHMENT_STORE_OP_DONT_CARE;
    ad.finalLayout=VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    VkAttachmentReference ref{0,ad.finalLayout};
    VkSubpassDescription sub{};
    sub.colorAttachmentCount=1;sub.pColorAttachments=&ref;
    VkRenderPassCreateInfo rp{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
    rp.attachmentCount=1;rp.pAttachments=&ad;rp.subpassCount=1;rp.pSubpasses=&sub;
    VkRenderPass pass;
    VK(vkCreateRenderPass(d,&rp,nullptr,&pass));
    VkFramebufferCreateInfo fbInfo{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
    fbInfo.renderPass=pass;fbInfo.attachmentCount=1;fbInfo.pAttachments=&view;
    fbInfo.width=fbInfo.height=256;fbInfo.layers=1;
    VkFramebuffer fb;
    VK(vkCreateFramebuffer(d,&fbInfo,nullptr,&fb));
    VkCommandBufferAllocateInfo alloc{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    alloc.commandPool=pool;alloc.commandBufferCount=1;
    VkCommandBuffer cmd;
    VK(vkAllocateCommandBuffers(d,&alloc,&cmd));
    VkCommandBufferBeginInfo start{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    VK(vkBeginCommandBuffer(cmd,&start));
    VkRenderPassBeginInfo begin{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
    begin.renderPass=pass;begin.framebuffer=fb;begin.renderArea.extent={256,256};
    vkCmdBeginRenderPass(cmd,&begin,VK_SUBPASS_CONTENTS_INLINE);
    auto clear=[&](int x,int y,unsigned w,unsigned h,float r,float g,float b,float a) {
        VkClearAttachment c{};
        c.aspectMask=VK_IMAGE_ASPECT_COLOR_BIT;
        c.clearValue.color={{r,g,b,a}};
        VkClearRect area{{{x,y},{w,h}},0,1};
        vkCmdClearAttachments(cmd,1,&c,1,&area);
    };
    if(i==0)clear(0,0,256,256,.055f,.10f,.18f,1.f);
#ifdef LAYERS_FACES
    if(cube(i)) {
        auto &c=faceColors[slice];
        clear(0,0,256,256,c[0],c[1],c[2],.25f);
    }
#else
    if(cube(i) && slice!=5)clear(0,0,256,256,0,1,0,1);
#endif
    if(i==1)clear(0,0,256,256,0,0,0,.55f);
    if(i==2) {
        constexpr float palette[][3]={{1,.4f,.1f},{.1f,.8f,1},{.85f,.35f,.75f},{1,.95f,.3f}};
        clear(0,0,256,256,0,1,0,1);
        for(int k=0;k<8;++k) {
            if(unsigned(k)%slices!=slice)continue;
            auto &rgb=palette[k/2];
            float mul=k%2?1.f:.72f;
            int x=k%2*128,y=k/2*64;
            clear(x,y,128,64,rgb[0]*mul,rgb[1]*mul,rgb[2]*mul,.72f);
            clear(x,y,128,8,1,1,1,1);
        }
    }
    vkCmdEndRenderPass(cmd);
    VK(vkEndCommandBuffer(cmd));
    VkFenceCreateInfo fi{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
    VkFence fence;VK(vkCreateFence(d,&fi,nullptr,&fence));
    VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    submit.commandBufferCount=1;submit.pCommandBuffers=&cmd;
    VK(vkQueueSubmit(queue,1,&submit,fence));
    VK(vkWaitForFences(d,1,&fence,VK_TRUE,2000000000));
    vkDestroyFence(d,fence,nullptr);
    vkDestroyFramebuffer(d,fb,nullptr);
    vkDestroyRenderPass(d,pass,nullptr);
    vkDestroyImageView(d,view,nullptr);
    return true;
}
#undef VK
