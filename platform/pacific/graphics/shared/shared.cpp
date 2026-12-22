// SPDX-License-Identifier: Apache-2.0
#define VK_USE_PLATFORM_ANDROID_KHR 1
#include <vulkan/vulkan.h>
#include <android/log.h>
#include <android/native_window_jni.h>
#include <algorithm>
#include <time.h>
#include <vector>

#define LOG(...) __android_log_print(ANDROID_LOG_INFO,"GoShared",__VA_ARGS__)
#define TRY(op) do { VkResult rc=(op); if (rc != VK_SUCCESS) { \
    LOG("failure line=%d result=%d",__LINE__,int(rc)); return; } } while(0)
#define NEED(ok) do { if (!(ok)) { LOG("unavailable line=%d",__LINE__); return; } } while(0)

namespace {
constexpr auto layout = VK_IMAGE_LAYOUT_SHARED_PRESENT_KHR;
constexpr auto format = VK_FORMAT_R8G8B8A8_UNORM;
constexpr uint64_t timeout = 1000000000;
int64_t ns() {
    timespec t{};
    clock_gettime(CLOCK_MONOTONIC, &t);
    return int64_t(t.tv_sec)*1000000000LL + t.tv_nsec;
}

struct Run {
    VkInstance instance{};
    VkDevice device{};
    VkSurfaceKHR surface{};
    VkSwapchainKHR swapchain{};
    VkImageView view{};
    VkRenderPass pass{};
    VkFramebuffer framebuffer{};
    VkCommandPool pool{};
    VkFence fence{};
    VkBuffer buffer{};
    VkDeviceMemory memory{};
    void *mapped = nullptr;

    ~Run() {
        if (device) {
            vkDeviceWaitIdle(device);  // One teardown only, outside measurements.
            if (mapped) vkUnmapMemory(device, memory);
            vkDestroyBuffer(device, buffer, nullptr);
            vkFreeMemory(device, memory, nullptr);
            vkDestroyFence(device, fence, nullptr);
            vkDestroyCommandPool(device, pool, nullptr);
            vkDestroyFramebuffer(device, framebuffer, nullptr);
            vkDestroyRenderPass(device, pass, nullptr);
            vkDestroyImageView(device, view, nullptr);
            vkDestroySwapchainKHR(device, swapchain, nullptr);
            vkDestroyDevice(device, nullptr);
        }
        if (surface) vkDestroySurfaceKHR(instance, surface, nullptr);
        if (instance) vkDestroyInstance(instance, nullptr);
    }

    void test(ANativeWindow *window, bool continuous) {
        LOG("start mode=%s", continuous ? "continuous" : "demand");
        NEED(window);
        VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
        app.apiVersion = VK_API_VERSION_1_1;
        const char *instanceNames[] = {"VK_KHR_surface", "VK_KHR_android_surface", "VK_KHR_get_surface_capabilities2"};
        VkInstanceCreateInfo ii{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
        ii.pApplicationInfo = &app;
        ii.ppEnabledExtensionNames = instanceNames; ii.enabledExtensionCount = 3;
        TRY(vkCreateInstance(&ii, nullptr, &instance));
        VkAndroidSurfaceCreateInfoKHR si{VK_STRUCTURE_TYPE_ANDROID_SURFACE_CREATE_INFO_KHR};
        si.window = window;
        TRY(vkCreateAndroidSurfaceKHR(instance, &si, nullptr, &surface));
        auto caps2 = reinterpret_cast<PFN_vkGetPhysicalDeviceSurfaceCapabilities2KHR>(
            vkGetInstanceProcAddr(instance, "vkGetPhysicalDeviceSurfaceCapabilities2KHR"));
        NEED(caps2);
        uint32_t n = 0;
        TRY(vkEnumeratePhysicalDevices(instance, &n, nullptr));
        NEED(n);
        std::vector<VkPhysicalDevice> devices(n);
        TRY(vkEnumeratePhysicalDevices(instance, &n, devices.data()));
        auto gpu = devices.front();
        VkPhysicalDeviceProperties props{};
        vkGetPhysicalDeviceProperties(gpu, &props);
        NEED(props.apiVersion >= VK_API_VERSION_1_1);
        vkGetPhysicalDeviceQueueFamilyProperties(gpu, &n, nullptr);
        std::vector<VkQueueFamilyProperties> families(n);
        vkGetPhysicalDeviceQueueFamilyProperties(gpu, &n, families.data());
        uint32_t family = 0;
        for (; family < n; ++family) {
            VkBool32 present = false;
            TRY(vkGetPhysicalDeviceSurfaceSupportKHR(gpu, family, surface, &present));
            if (present && (families[family].queueFlags & VK_QUEUE_GRAPHICS_BIT)) break;
        }
        NEED(family < n);
        auto mode = continuous ? VK_PRESENT_MODE_SHARED_CONTINUOUS_REFRESH_KHR :
                                 VK_PRESENT_MODE_SHARED_DEMAND_REFRESH_KHR;
        TRY(vkGetPhysicalDeviceSurfacePresentModesKHR(gpu, surface, &n, nullptr));
        std::vector<VkPresentModeKHR> modes(n);
        TRY(vkGetPhysicalDeviceSurfacePresentModesKHR(gpu, surface, &n, modes.data()));
        NEED(std::find(modes.begin(), modes.end(), mode) != modes.end());
        TRY(vkGetPhysicalDeviceSurfaceFormatsKHR(gpu, surface, &n, nullptr));
        std::vector<VkSurfaceFormatKHR> formats(n);
        TRY(vkGetPhysicalDeviceSurfaceFormatsKHR(gpu, surface, &n, formats.data()));
        NEED(std::any_of(formats.begin(), formats.end(), [](auto f) {
            return f.format == format && f.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
        }));
        float priority = 1;
        VkDeviceQueueCreateInfo qi{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
        qi.queueFamilyIndex = family; qi.queueCount = 1; qi.pQueuePriorities = &priority;
        const char *deviceNames[] = {"VK_KHR_swapchain", "VK_KHR_shared_presentable_image"};
        VkDeviceCreateInfo di{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
        di.pQueueCreateInfos = &qi; di.queueCreateInfoCount = 1;
        di.ppEnabledExtensionNames = deviceNames; di.enabledExtensionCount = 2;
        TRY(vkCreateDevice(gpu, &di, nullptr, &device));
        VkQueue queue{};
        vkGetDeviceQueue(device, family, 0, &queue);
        auto status = reinterpret_cast<PFN_vkGetSwapchainStatusKHR>(
            vkGetDeviceProcAddr(device, "vkGetSwapchainStatusKHR"));
        NEED(status);
        VkPhysicalDeviceSurfaceInfo2KHR surf{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SURFACE_INFO_2_KHR};
        surf.surface = surface;
        VkSharedPresentSurfaceCapabilitiesKHR shared{VK_STRUCTURE_TYPE_SHARED_PRESENT_SURFACE_CAPABILITIES_KHR};
        VkSurfaceCapabilities2KHR caps{VK_STRUCTURE_TYPE_SURFACE_CAPABILITIES_2_KHR, &shared};
        TRY(caps2(gpu, &surf, &caps));
        auto &c = caps.surfaceCapabilities;
        auto extent = c.currentExtent;
        auto usage = shared.sharedPresentSupportedUsageFlags;
        LOG("width=%u height=%u usage=%u", extent.width, extent.height, usage);
        NEED(extent.width >= 64 && extent.height >= 64 && extent.width <= 4096 && extent.height <= 4096);
        NEED(usage & VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT);
        bool copy = usage & VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
        VkSwapchainCreateInfoKHR sw{VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR};
        sw.surface = surface; sw.minImageCount = 1; sw.imageFormat = format;
        sw.imageColorSpace = VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
        sw.imageExtent = extent; sw.imageArrayLayers = 1;
        sw.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | (copy ? VK_IMAGE_USAGE_TRANSFER_SRC_BIT : 0);
        sw.preTransform = c.currentTransform;
        sw.compositeAlpha = (c.supportedCompositeAlpha & VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR) ?
                             VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR : VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
        NEED(c.supportedCompositeAlpha & sw.compositeAlpha);
        sw.presentMode = mode;
        TRY(vkCreateSwapchainKHR(device, &sw, nullptr, &swapchain));
        TRY(vkGetSwapchainImagesKHR(device, swapchain, &n, nullptr));
        LOG("count=%u readback=%d", n, int(copy));
        NEED(n == 1);
        VkImage image{};
        TRY(vkGetSwapchainImagesKHR(device, swapchain, &n, &image));
        VkImageViewCreateInfo vi{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        vi.image = image; vi.viewType = VK_IMAGE_VIEW_TYPE_2D; vi.format = format;
        vi.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        TRY(vkCreateImageView(device, &vi, nullptr, &view));
        VkAttachmentDescription a{};
        a.format = format; a.samples = VK_SAMPLE_COUNT_1_BIT;
        a.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR; a.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        a.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE; a.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        a.initialLayout = a.finalLayout = layout;
        VkAttachmentReference color{0,layout};
        VkSubpassDescription sub{};
        sub.colorAttachmentCount = 1; sub.pColorAttachments = &color;
        VkRenderPassCreateInfo rp{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
        rp.attachmentCount = 1; rp.pAttachments = &a;
        rp.subpassCount = 1; rp.pSubpasses = &sub;
        TRY(vkCreateRenderPass(device, &rp, nullptr, &pass));
        VkFramebufferCreateInfo fb{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
        fb.renderPass = pass; fb.attachmentCount = 1; fb.pAttachments = &view;
        fb.width = extent.width; fb.height = extent.height; fb.layers = 1;
        TRY(vkCreateFramebuffer(device, &fb, nullptr, &framebuffer));
        VkCommandPoolCreateInfo pc{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
        pc.queueFamilyIndex = family; pc.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
        TRY(vkCreateCommandPool(device, &pc, nullptr, &pool));
        VkCommandBufferAllocateInfo ac{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
        ac.commandPool = pool; ac.commandBufferCount = 1;
        VkCommandBuffer cmd{};
        TRY(vkAllocateCommandBuffers(device, &ac, &cmd));
        VkFenceCreateInfo fc{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
        TRY(vkCreateFence(device, &fc, nullptr, &fence));
        if (copy) {
            VkBufferCreateInfo bc{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
            bc.size = 8; bc.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
            TRY(vkCreateBuffer(device, &bc, nullptr, &buffer));
            VkMemoryRequirements req{};
            vkGetBufferMemoryRequirements(device, buffer, &req);
            VkPhysicalDeviceMemoryProperties mem{};
            vkGetPhysicalDeviceMemoryProperties(gpu, &mem);
            VkMemoryAllocateInfo alloc{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
            alloc.allocationSize = req.size;
            const unsigned required = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
            auto &type = alloc.memoryTypeIndex;
            for (;type < mem.memoryTypeCount; ++type) {
                if ((req.memoryTypeBits & (1u << type)) &&
                    (mem.memoryTypes[type].propertyFlags & required) == required) break;
            }
            NEED(type < mem.memoryTypeCount);
            TRY(vkAllocateMemory(device, &alloc, nullptr, &memory));
            TRY(vkBindBufferMemory(device, buffer, memory, 0));
            TRY(vkMapMemory(device, memory, 0, 8, 0, &mapped));
        }
        uint32_t index = 0;
        TRY(vkAcquireNextImageKHR(device, swapchain, timeout, VK_NULL_HANDLE, fence, &index));
        TRY(vkWaitForFences(device, 1, &fence, VK_TRUE, timeout));
        NEED(index == 0);
        LOG("acquired");
        VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
        submit.commandBufferCount = 1; submit.pCommandBuffers = &cmd;
        VkPresentInfoKHR present{VK_STRUCTURE_TYPE_PRESENT_INFO_KHR};
        present.swapchainCount = 1; present.pSwapchains = &swapchain; present.pImageIndices = &index;
        int presents = 0, matched = 0;
        constexpr int frames = 72;
        int64_t latency[frames]{};
        int64_t start = ns();
        for (int i = 0; i < frames; ++i) {
            TRY(vkResetFences(device, 1, &fence));
            TRY(vkResetCommandBuffer(cmd, 0));
            VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
            TRY(vkBeginCommandBuffer(cmd, &begin));
            VkImageMemoryBarrier barrier{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
            barrier.image = image; barrier.subresourceRange = vi.subresourceRange;
            barrier.oldLayout = i ? layout : VK_IMAGE_LAYOUT_UNDEFINED;
            barrier.newLayout = layout;
            barrier.srcQueueFamilyIndex = barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            barrier.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
            vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                                 0, 0, nullptr, 0, nullptr, 1, &barrier);
            VkClearValue black{};
            black.color.float32[3] = 1;
            VkRenderPassBeginInfo render{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
            render.renderPass = pass; render.framebuffer = framebuffer;
            render.renderArea.extent = extent;
            render.clearValueCount = 1; render.pClearValues = &black;
            vkCmdBeginRenderPass(cmd, &render, VK_SUBPASS_CONTENTS_INLINE);
            VkBufferImageCopy regions[2]{};
            // Two small dim squares with different codes for each update.
            const int code = i % 24 + 6;
            for (unsigned side = 0; side < 2; ++side) {
                VkClearAttachment patch{};
                patch.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
                patch.clearValue.color.float32[side] = float(code) / 255.0f;
                patch.clearValue.color.float32[3] = 1;
                VkOffset2D pos{int32_t(extent.width/2), int32_t(extent.height*(side*2+1)/4)};
                VkClearRect rect{{pos,{8,8}},0,1};
                vkCmdClearAttachments(cmd, 1, &patch, 1, &rect);
                auto &r = regions[side];
                r.bufferOffset = side*4; r.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
                r.imageOffset = {pos.x+2, pos.y+2, 0}; r.imageExtent = {1,1,1};
            }
            vkCmdEndRenderPass(cmd);
            if (copy) {
                barrier.oldLayout = layout;
                barrier.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
                barrier.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
                vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                                     VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &barrier);
                vkCmdCopyImageToBuffer(cmd, image, layout, buffer, 2, regions);
                VkMemoryBarrier host{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
                host.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
                host.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
                vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT,
                                     0, 1, &host, 0, nullptr, 0, nullptr);
            }
            TRY(vkEndCommandBuffer(cmd));
            int64_t t = ns();
            TRY(vkQueueSubmit(queue, 1, &submit, fence));
            TRY(vkWaitForFences(device, 1, &fence, VK_TRUE, timeout));
            latency[i] = ns() - t;
            if (copy) {
                auto b = static_cast<const uint8_t *>(mapped);
                if (b[0] == code && !b[1] && !b[2] && b[3] == 255 &&
                    !b[4] && b[5] == code && !b[6] && b[7] == 255) ++matched;
                else if (!i) LOG("first rgba=%u,%u,%u,%u second=%u,%u,%u,%u", b[0],b[1],b[2],b[3],b[4],b[5],b[6],b[7]);
            }
            if (!continuous || !i) { TRY(vkQueuePresentKHR(queue, &present)); ++presents; }
            TRY(status(device, swapchain));
            if ((i + 1) % 24 == 0) LOG("frames=%d presents=%d matches=%d", i+1, presents, matched);
            int64_t target = start + (i+1)*1000000000LL/60;
            timespec pause{time_t(target/1000000000LL), long(target%1000000000LL)};
            clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &pause, nullptr);
        }
        std::sort(latency, latency+frames);
        LOG("done ns=%lld submitFenceNs p50=%lld p95=%lld max=%lld", (long long)(ns()-start),
            (long long)((latency[35]+latency[36])/2), (long long)latency[68], (long long)latency[71]);
    }
};
}

extern "C" JNIEXPORT void JNICALL
Java_org_gorevival_xr14_shared_Probe_test(JNIEnv *env, jclass, jobject surface, jboolean continuous) {
    auto w = ANativeWindow_fromSurface(env, surface);
    Run{}.test(w, continuous);
    if (w) ANativeWindow_release(w);
    LOG("end");
}
