// Cinema keeps MediaPlayer on a separate VrApi surface. This renderer
// adapts Prism's multiview pass and uses the private Marlin bridge only
// for the room. Vulkan never imports or samples the video.
#include "theater.h"
#include "go_marlin.h"
#include "theater_spv.h"
#include "projection.h"
#include <GLES3/gl3.h>
#include <android/log.h>
#include <cmath>

#define LOG(...) __android_log_print(ANDROID_LOG_INFO, "GoCinema", __VA_ARGS__)
#define ERR(...) __android_log_print(ANDROID_LOG_ERROR, "GoCinema", __VA_ARGS__)
#define VK(expr)                                                                                             \
    do {                                                                                                     \
        VkResult code_ = (expr);                                                                             \
        if (code_ != VK_SUCCESS) {                                                                           \
            ERR("%s failed %d", #expr, code_);                                                               \
            return false;                                                                                    \
        }                                                                                                    \
    } while (0)

namespace theater {
namespace {
constexpr int count = 3, inner = 384, width = 1024;
struct Binding {
    VkInstance instance;
    VkPhysicalDevice physicalDevice;
    VkDevice device;
    uint32_t queueFamilyIndex;
};
// The private shim exports the subset used by hello_xr. Fetch additional
// device commands via Vulkan dispatch without changing the shim's ABI.
#define EXTRA(F)                                                                                             \
    F(CreateDescriptorSetLayout)                                                                             \
    F(CreateSampler) F(DestroySampler) F(CreateDescriptorPool) F(DestroyDescriptorPool)                      \
        F(AllocateDescriptorSets) F(UpdateDescriptorSets) F(CmdBindDescriptorSets) F(CmdDraw)                \
            F(DeviceWaitIdle)
struct Target {
    VkImageView view;
    VkFramebuffer fb;
};
struct Pipeline {
    VkRenderPass pass;
    VkPipeline pipe;
};
struct {
    Binding binding;
    EGLDisplay display;
    GoMarlinImage outputs[2][count];
    ovrTextureSwapChain *chain[2];
    bool ready;
    ovrLayerProjection2 saved;
    double lastTime;
    float lastYaw;
    VkQueue queue;
    VkCommandPool pool;
    VkCommandBuffer cmds[count];
    VkFence done[count];
    uint32_t frame;
    VkPipelineLayout layout;
    VkDescriptorSetLayout setLayout;
    VkDescriptorPool descriptors;
    VkDescriptorSet set;
    VkSampler sampler;
    Pipeline scene, resolve;
    VkImage image;
    VkDeviceMemory memory;
    Target stereo, eyes[2][count];
#define DECLARE(n) PFN_vk##n n;
    EXTRA(DECLARE)
#undef DECLARE
} vk;

constexpr VkFormat format = VK_FORMAT_R8G8B8A8_UNORM;

bool target(Target &out, VkImage image, bool multi) {
    const auto d = vk.binding.device;
    VkImageViewCreateInfo view{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    view.image = image;
    view.viewType = multi ? VK_IMAGE_VIEW_TYPE_2D_ARRAY : VK_IMAGE_VIEW_TYPE_2D;
    view.format = format;
    view.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, multi ? 2u : 1u};
    VK(vkCreateImageView(d, &view, nullptr, &out.view));
    VkFramebufferCreateInfo fb{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
    fb.renderPass = (multi ? vk.scene : vk.resolve).pass;
    fb.attachmentCount = 1;
    fb.pAttachments = &out.view;
    fb.width = fb.height = multi ? inner : width;
    fb.layers = 1;
    VK(vkCreateFramebuffer(d, &fb, nullptr, &out.fb));
    return true;
}

template <size_t N> bool shader(const uint32_t (&words)[N], VkShaderModule &module) {
    VkShaderModuleCreateInfo info{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    info.codeSize = sizeof(words);
    info.pCode = words;
    VK(vkCreateShaderModule(vk.binding.device, &info, nullptr, &module));
    return true;
}

bool pipeline(Pipeline &p, bool multi) {
    const auto d = vk.binding.device;
    VkAttachmentDescription color{};
    color.format = format;
    color.samples = VK_SAMPLE_COUNT_1_BIT;
    // Full coverage. Avoid the A530 multiview loadOp=CLEAR bug.
    color.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    color.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    color.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    color.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    color.initialLayout = color.finalLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    VkAttachmentReference ref{0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
    VkSubpassDescription sub{};
    sub.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    sub.colorAttachmentCount = 1;
    sub.pColorAttachments = &ref;
    uint32_t mask = 3;
    VkRenderPassMultiviewCreateInfo views{VK_STRUCTURE_TYPE_RENDER_PASS_MULTIVIEW_CREATE_INFO};
    views.subpassCount = views.correlationMaskCount = 1;
    views.pViewMasks = views.pCorrelationMasks = &mask;
    VkRenderPassCreateInfo rp{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
    rp.pNext = multi ? &views : nullptr;
    rp.subpassCount = rp.attachmentCount = 1;
    rp.pAttachments = &color;
    rp.pSubpasses = &sub;
    VK(vkCreateRenderPass(d, &rp, nullptr, &p.pass));

    VkPipelineShaderStageCreateInfo stages[2]{};
    for (int i = 0; i < 2; ++i) {
        stages[i].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        stages[i].pName = "main";
        stages[i].stage = i ? VK_SHADER_STAGE_FRAGMENT_BIT : VK_SHADER_STAGE_VERTEX_BIT;
    }
    if (!(multi ? shader(vk_scene_vert, stages[0].module) : shader(vk_resolve_vert, stages[0].module)))
        return false;
    if (!(multi ? shader(vk_scene_frag, stages[1].module) : shader(vk_resolve_frag, stages[1].module))) {
        vkDestroyShaderModule(d, stages[0].module, nullptr);
        return false;
    }
    VkPipelineVertexInputStateCreateInfo vertex{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    VkPipelineInputAssemblyStateCreateInfo assembly{
        VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
    assembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    uint32_t n = multi ? inner : width;
    VkViewport port{0, 0, float(n), float(n), 0, 1};
    VkRect2D rect{{0, 0}, {n, n}};
    VkPipelineViewportStateCreateInfo viewport{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
    viewport.viewportCount = viewport.scissorCount = 1;
    viewport.pViewports = &port;
    viewport.pScissors = &rect;
    VkPipelineRasterizationStateCreateInfo raster{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
    raster.polygonMode = VK_POLYGON_MODE_FILL;
    raster.lineWidth = 1;
    VkPipelineMultisampleStateCreateInfo samples{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
    samples.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
    VkPipelineColorBlendAttachmentState attachment{};
    attachment.colorWriteMask = 0xf;
    VkPipelineColorBlendStateCreateInfo blend{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
    blend.attachmentCount = 1;
    blend.pAttachments = &attachment;
    VkGraphicsPipelineCreateInfo ci{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
    ci.renderPass = p.pass;
    ci.layout = vk.layout;
    ci.stageCount = 2;
    ci.pStages = stages;
    ci.pVertexInputState = &vertex;
    ci.pInputAssemblyState = &assembly;
    ci.pViewportState = &viewport;
    ci.pRasterizationState = &raster;
    ci.pMultisampleState = &samples;
    ci.pColorBlendState = &blend;
    VkResult result = vkCreateGraphicsPipelines(d, VK_NULL_HANDLE, 1, &ci, nullptr, &p.pipe);
    for (auto &stage : stages)
        vkDestroyShaderModule(d, stage.module, nullptr);
    VK(result);
    return true;
}

bool stereoImage() {
    const auto d = vk.binding.device;
    VkImageCreateInfo im{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    im.imageType = VK_IMAGE_TYPE_2D;
    im.format = format;
    im.extent = {uint32_t(inner), uint32_t(inner), 1};
    im.mipLevels = 1;
    im.arrayLayers = 2;
    im.samples = VK_SAMPLE_COUNT_1_BIT;
    im.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    VK(vkCreateImage(d, &im, nullptr, &vk.image));
    VkMemoryRequirements req;
    vkGetImageMemoryRequirements(d, vk.image, &req);
    VkPhysicalDeviceMemoryProperties props;
    vkGetPhysicalDeviceMemoryProperties(vk.binding.physicalDevice, &props);
    uint32_t index = 0;
    while (index < props.memoryTypeCount &&
           (!(req.memoryTypeBits & (1u << index)) ||
            !(props.memoryTypes[index].propertyFlags & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT)))
        ++index;
    if (index == props.memoryTypeCount)
        return false;
    VkMemoryAllocateInfo mem{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    mem.memoryTypeIndex = index;
    mem.allocationSize = req.size;
    VK(vkAllocateMemory(d, &mem, nullptr, &vk.memory));
    VK(vkBindImageMemory(d, vk.image, vk.memory, 0));
    if (!target(vk.stereo, vk.image, true))
        return false;
    VkSamplerCreateInfo samp{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    samp.magFilter = samp.minFilter = VK_FILTER_LINEAR;
    samp.addressModeU = samp.addressModeV = samp.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    VK(vk.CreateSampler(d, &samp, nullptr, &vk.sampler));
    VkDescriptorPoolSize size{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1};
    VkDescriptorPoolCreateInfo pool{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    pool.maxSets = pool.poolSizeCount = 1;
    pool.pPoolSizes = &size;
    VK(vk.CreateDescriptorPool(d, &pool, nullptr, &vk.descriptors));
    VkDescriptorSetAllocateInfo set{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    set.descriptorPool = vk.descriptors;
    set.descriptorSetCount = 1;
    set.pSetLayouts = &vk.setLayout;
    VK(vk.AllocateDescriptorSets(d, &set, &vk.set));
    VkDescriptorImageInfo info{vk.sampler, vk.stereo.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
    write.dstSet = vk.set;
    write.descriptorCount = 1;
    write.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    write.pImageInfo = &info;
    vk.UpdateDescriptorSets(d, 1, &write, 0, nullptr);
    return true;
}
bool device() {
    auto &b = vk.binding;
    VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
    app.pApplicationName = "Go Cinema";
    app.apiVersion = VK_API_VERSION_1_1;
    VkInstanceCreateInfo ic{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    ic.pApplicationInfo = &app;
    VK(vkCreateInstance(&ic, nullptr, &b.instance));
    auto enumerate = (PFN_vkEnumeratePhysicalDevices)go_marlin_get(b.instance, "vkEnumeratePhysicalDevices");
    uint32_t available = 1;
    if (!enumerate)
        return false;
    VK(enumerate(b.instance, &available, &b.physicalDevice));
    if (!available)
        return false;
    auto features =
        (PFN_vkGetPhysicalDeviceFeatures2)vkGetInstanceProcAddr(b.instance, "vkGetPhysicalDeviceFeatures2");
    if (!features)
        return false;
    VkPhysicalDeviceMultiviewFeatures views{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MULTIVIEW_FEATURES};
    VkPhysicalDeviceFeatures2 supported{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};
    supported.pNext = &views;
    features(b.physicalDevice, &supported);
    if (!views.multiview) {
        ERR("No multiview");
        return false;
    }
    views.multiviewGeometryShader = views.multiviewTessellationShader = VK_FALSE;
    uint32_t n = 16;
    VkQueueFamilyProperties families[16];
    vkGetPhysicalDeviceQueueFamilyProperties(b.physicalDevice, &n, families);
    while (b.queueFamilyIndex < n && !(families[b.queueFamilyIndex].queueFlags & VK_QUEUE_GRAPHICS_BIT))
        ++b.queueFamilyIndex;
    if (b.queueFamilyIndex == n)
        return false;
    const float priority = 1;
    VkDeviceQueueCreateInfo queue{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
    queue.queueCount = 1;
    queue.queueFamilyIndex = b.queueFamilyIndex;
    queue.pQueuePriorities = &priority;
    VkDeviceCreateInfo dc{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
    dc.pNext = &views;
    dc.queueCreateInfoCount = 1;
    dc.pQueueCreateInfos = &queue;
    VK(vkCreateDevice(b.physicalDevice, &dc, nullptr, &b.device));
    vkGetDeviceQueue(b.device, b.queueFamilyIndex, 0, &vk.queue);
#define LOAD(n)                                                                                              \
    vk.n = (PFN_vk##n)vkGetDeviceProcAddr(b.device, "vk" #n);                                                \
    if (!vk.n) {                                                                                             \
        ERR("No vk" #n);                                                                                     \
        return false;                                                                                        \
    }
    EXTRA(LOAD)
#undef LOAD
    LOG("Vulkan 1.1 native multiview enabled mask=3");
    return true;
}

bool images() {
    const auto d = vk.binding.device;
    VkCommandPoolCreateInfo pool{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    pool.queueFamilyIndex = vk.binding.queueFamilyIndex;
    pool.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    VK(vkCreateCommandPool(d, &pool, nullptr, &vk.pool));
    VkCommandBufferAllocateInfo buffers{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    buffers.commandBufferCount = count;
    buffers.commandPool = vk.pool;
    VK(vkAllocateCommandBuffers(d, &buffers, vk.cmds));
    VkFenceCreateInfo fence{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
    fence.flags = VK_FENCE_CREATE_SIGNALED_BIT;
    for (auto &done : vk.done)
        VK(vkCreateFence(d, &fence, nullptr, &done));
    VkDescriptorSetLayoutBinding slot{0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1,
                                      VK_SHADER_STAGE_FRAGMENT_BIT, nullptr};
    VkDescriptorSetLayoutCreateInfo set{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    set.bindingCount = 1;
    set.pBindings = &slot;
    VK(vk.CreateDescriptorSetLayout(d, &set, nullptr, &vk.setLayout));
    VkPushConstantRange push{VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(Frame)};
    VkPipelineLayoutCreateInfo layout{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    layout.setLayoutCount = layout.pushConstantRangeCount = 1;
    layout.pSetLayouts = &vk.setLayout;
    layout.pPushConstantRanges = &push;
    VK(vkCreatePipelineLayout(d, &layout, nullptr, &vk.layout));
    if (!pipeline(vk.scene, true) || !pipeline(vk.resolve, false) || !stereoImage())
        return false;
    using BindImage = void (*)(GLenum, void *);
    auto bind = (BindImage)eglGetProcAddress("glEGLImageTargetTexture2DOES");
    if (!bind)
        return false;
    for (int i = 0; i < 2; ++i) {
        auto t = vk.chain[i] =
            vrapi_CreateTextureSwapChain3(VRAPI_TEXTURE_TYPE_2D, GL_RGBA8, width, width, 1, count);
        if (!t || vrapi_GetTextureSwapChainLength(t) != count)
            return false;
        for (int j = 0; j < count; ++j) {
            auto &out = vk.outputs[i][j];
            if (go_marlin_image(vk.binding.instance, d, vk.display, width, width,
                                VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, &out))
                return false;
            GLuint name = vrapi_GetTextureSwapChainHandle(t, j);
            if (!name)
                return false;
            glBindTexture(GL_TEXTURE_2D, name);
            bind(GL_TEXTURE_2D, out.egl);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
            glBindTexture(GL_TEXTURE_2D, 0);
            if (glGetError() != GL_NO_ERROR || !target(vk.eyes[i][j], out.image, false))
                return false;
        }
    }
    glFinish();
    return true;
}

// The app only writes the eye textures. VrApi reads the corresponding
// EGL images. Use the same 3-slot rotation as the OpenXR shared path.
void ownership(VkCommandBuffer cmd, int slot, bool acquire) {
    VkImageMemoryBarrier bars[2]{};
    for (int i = 0; i < 2; ++i) {
        auto &b = bars[i];
        b.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
        b.image = vk.outputs[i][slot].image;
        b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        b.srcQueueFamilyIndex = acquire ? VK_QUEUE_FAMILY_FOREIGN_EXT : vk.binding.queueFamilyIndex;
        b.dstQueueFamilyIndex = acquire ? vk.binding.queueFamilyIndex : VK_QUEUE_FAMILY_FOREIGN_EXT;
        b.oldLayout = acquire ? VK_IMAGE_LAYOUT_UNDEFINED : VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        b.newLayout = acquire ? VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL : VK_IMAGE_LAYOUT_GENERAL;
        b.srcAccessMask = acquire ? 0 : VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        b.dstAccessMask = acquire ? VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT : 0;
    }
    vkCmdPipelineBarrier(
        cmd, acquire ? VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT : VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
        acquire ? VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT : VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, 0, 0,
        nullptr, 0, nullptr, 2, bars);
}

bool draw(const Frame &f) {
    auto slot = vk.frame++ % count;
    VkCommandBuffer cmd = vk.cmds[slot];
    auto fence = &vk.done[slot];
    auto d = vk.binding.device;
    VK(vkWaitForFences(d, 1, fence, VK_TRUE, UINT64_MAX));
    VK(vkResetFences(d, 1, fence));
    VK(vkResetCommandBuffer(cmd, 0));
    VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    VK(vkBeginCommandBuffer(cmd, &bi));

    // Discard both layers after previous resolve sampling has completed.
    VkImageMemoryBarrier barrier{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    barrier.image = vk.image;
    barrier.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 2};
    barrier.srcQueueFamilyIndex = barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    barrier.newLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    barrier.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                         VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, 0, 0, nullptr, 0, nullptr, 1,
                         &barrier);

    auto pass = [&](Pipeline p, Target target, uint32_t size, int eye) {
        VkRenderPassBeginInfo begin{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
        begin.renderPass = p.pass;
        begin.framebuffer = target.fb;
        begin.renderArea.extent = {size, size};
        vkCmdBeginRenderPass(cmd, &begin, VK_SUBPASS_CONTENTS_INLINE);
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, p.pipe);
        if (eye >= 0) {
            vk.CmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, vk.layout, 0, 1, &vk.set, 0,
                                     nullptr);
        }
        if (eye >= 0)
            vkCmdPushConstants(cmd, vk.layout, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(eye), &eye);
        else
            vkCmdPushConstants(cmd, vk.layout, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(f), &f);
        vk.CmdDraw(cmd, 3, 1, 0, 0);
        vkCmdEndRenderPass(cmd);
    };
    pass(vk.scene, vk.stereo, inner, -1);
    barrier.oldLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    barrier.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    barrier.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    barrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                         VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 0, nullptr, 0, nullptr, 1, &barrier);
    ownership(cmd, slot, true);
    for (int i = 0; i < 2; ++i)
        pass(vk.resolve, vk.eyes[i][slot], width, i);
    ownership(cmd, slot, false);
    VK(vkEndCommandBuffer(cmd));
    VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    submit.commandBufferCount = 1;
    submit.pCommandBuffers = &cmd;
    VK(vkQueueSubmit(vk.queue, 1, &submit, *fence));
    // A CPU fence wait is conservative and avoids passing an unsignalled
    // image to the stock compositor. There is no pixel readback.
    VK(vkWaitForFences(d, 1, fence, VK_TRUE, 100000000));
    return true;
}

void shutdownImages() {
    auto d = vk.binding.device;
    if (!d)
        return;
    if (vk.DeviceWaitIdle)
        vk.DeviceWaitIdle(d);
    if (vk.pool)
        vkDestroyCommandPool(d, vk.pool, nullptr);
    for (auto fence : vk.done)
        if (fence)
            vkDestroyFence(d, fence, nullptr);
    if (vk.descriptors)
        vk.DestroyDescriptorPool(d, vk.descriptors, nullptr);
    if (vk.sampler)
        vk.DestroySampler(d, vk.sampler, nullptr);
    auto release = [d](Target target) {
        if (target.fb)
            vkDestroyFramebuffer(d, target.fb, nullptr);
        if (target.view)
            vkDestroyImageView(d, target.view, nullptr);
    };
    for (auto &row : vk.eyes)
        for (auto target : row)
            release(target);
    release(vk.stereo);
    if (vk.image)
        vkDestroyImage(d, vk.image, nullptr);
    if (vk.memory)
        vkFreeMemory(d, vk.memory, nullptr);
    const Pipeline *passes[] = {&vk.scene, &vk.resolve};
    for (auto pipeline : passes) {
        if (pipeline->pipe)
            vkDestroyPipeline(d, pipeline->pipe, nullptr);
        if (pipeline->pass)
            vkDestroyRenderPass(d, pipeline->pass, nullptr);
    }
    if (vk.layout)
        vkDestroyPipelineLayout(d, vk.layout, nullptr);
    if (vk.setLayout)
        vkDestroyDescriptorSetLayout(d, vk.setLayout, nullptr);
}

} // namespace

void init(EGLDisplay display) {
    vk.display = display;
    vk.ready = device() && images();
    if (!vk.ready) {
        ERR("Theater unavailable. Using black background.");
        shutdown();
    } else
        LOG("Theater ready: Vulkan multiview 384x384x2, shader FFR, 1024 resolve");
}

bool project(ovrLayerProjection2 &layer, const ovrTracking2 &pose, float yaw, double time) {
    if (!vk.ready)
        return false;
    const auto &q = pose.HeadPose.Pose.Orientation;
    const auto &old = vk.saved.HeadPose.Pose.Orientation;
    float dot = fabsf(q.x * old.x + q.y * old.y + q.z * old.z + q.w * old.w);
    // Preserve the original layer pose for asynchronous reprojection.
    if (!vk.frame || dot < .999995f || yaw != vk.lastYaw || time - vk.lastTime > .5 || time < vk.lastTime) {
        int slot = vk.frame % count;
        if (!draw(rays(pose, yaw))) {
            vk.ready = false;
            ERR("Theater draw failed. Returning to black.");
            return false;
        }
        vk.lastTime = time;
        vk.lastYaw = yaw;
        vk.saved = vrapi_DefaultLayerProjection2();
        vk.saved.HeadPose = pose.HeadPose;
        for (int i = 0; i < 2; ++i) {
            auto &eye = vk.saved.Textures[i];
            eye.ColorSwapChain = vk.chain[i];
            eye.SwapChainIndex = slot;
            eye.TexCoordsFromTanAngles =
                ovrMatrix4f_TanAngleMatrixFromProjection(&pose.Eye[i].ProjectionMatrix);
        }
        if (vk.frame == 1)
            LOG("Theater first stereo frame complete");
    }
    layer = vk.saved;
    return true;
}

void shutdown() {
    shutdownImages();
    for (auto *chain : vk.chain)
        if (chain)
            vrapi_DestroyTextureSwapChain(chain);
    if (vk.binding.device) {
        glFinish();
        for (auto &row : vk.outputs)
            for (auto &output : row)
                if (output.storage)
                    go_marlin_destroy(vk.binding.instance, vk.binding.device, vk.display, &output);
        vkDestroyDevice(vk.binding.device, nullptr);
    }
    if (vk.binding.instance)
        vkDestroyInstance(vk.binding.instance, nullptr);
    vk = {};
}
} // namespace theater
