// SPDX-License-Identifier: BSD-3-Clause
// Plan and record functions are extracted verbatim from the patched Vulkan backend.
#include <vulkan/vulkan_core.h>
#include <array>
#include <bitset>
#include <cassert>
#include <cstdint>
#include <vector>
constexpr uint32_t kMaxColorAttachments = 8;
using ColorAttachmentMask = std::vector<uint8_t>;
struct RenderPassCacheQuery {
    uint32_t viewMask = 3;
    ColorAttachmentMask colorMask = {0, 2};
    std::bitset<8> expandResolveMask, renderToSingleSampleMask;
    bool hasDepthStencil = true, depthReadOnly = false, stencilReadOnly = false;
};
struct Capture {
    uint32_t calls = 0;
    VkClearRect rect{};
    std::vector<VkClearAttachment> clears;
    void CmdClearAttachments(VkCommandBuffer, uint32_t n, const VkClearAttachment* c,
                             uint32_t rects, const VkClearRect* r) {
        assert(n > 0 && rects == 1);
        ++calls;
        clears.assign(c, c + n);
        rect = *r;
    }
};
struct Device { Capture fn; };
/*PLAN*/
/*BUILD*/
/*RECORD*/

template <class Attachment, class Pass>
void check() {
    struct Info {
        Pass createInfo{};
        std::array<Attachment, 5> attachmentDescs{};
    } info;
    info.createInfo.subpassCount = 1;
    auto& a = info.attachmentDescs;
    a[0].loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
    a[1].loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    a[2].loadOp = a[2].stencilLoadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    a[3].loadOp = a[4].loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;  // resolve sentinels
    VkPhysicalDeviceProperties gpu{};
    gpu.vendorID = 0x5143;
    gpu.deviceID = 0x05030004;
    gpu.apiVersion = VK_MAKE_VERSION(1, 1, 87);
    gpu.driverVersion = 0x80180000;
    RenderPassCacheQuery query;
    ExplicitStereoClears plan{};
    constexpr auto ds = VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT;
    auto skip = [&] {
        PlanStereoClears(gpu, query, ds, info, &plan);
        assert(!plan.colors && !plan.depthStencil);
        assert(a[1].loadOp == VK_ATTACHMENT_LOAD_OP_CLEAR);
    };
    for (auto field : {&gpu.vendorID, &gpu.deviceID, &gpu.apiVersion, &gpu.driverVersion}) {
        ++*field;
        skip();
        --*field;
    }
    query.viewMask = 0;
    skip();
    query.viewMask = 3;
    info.createInfo.subpassCount = 2;
    skip();
    info.createInfo.subpassCount = 1;
    query.expandResolveMask.set(2);
    skip();
    query.expandResolveMask.reset();
    query.renderToSingleSampleMask.set(0);
    skip();
    query.renderToSingleSampleMask.reset();

    Device device;
    VkRenderPassBeginInfo begin{};
    RecordStereoClears(&device, VK_NULL_HANDLE, plan, begin, query.colorMask);
    assert(device.fn.calls == 0);
    query.stencilReadOnly = true;
    PlanStereoClears(gpu, query, ds, info, &plan);
    assert(plan.colors == 4 && plan.depthStencil == VK_IMAGE_ASPECT_DEPTH_BIT);
    assert(a[0].loadOp == VK_ATTACHMENT_LOAD_OP_LOAD);
    assert(a[1].loadOp == VK_ATTACHMENT_LOAD_OP_DONT_CARE);
    assert(a[2].loadOp == VK_ATTACHMENT_LOAD_OP_DONT_CARE);
    assert(a[2].stencilLoadOp == VK_ATTACHMENT_LOAD_OP_CLEAR);
    assert(a[3].loadOp == VK_ATTACHMENT_LOAD_OP_CLEAR && a[4].loadOp == VK_ATTACHMENT_LOAD_OP_CLEAR);

    VkClearValue values[5]{};
    begin.pClearValues = values;
    begin.clearValueCount = 5;
    begin.renderArea = {{17, 19}, {1280, 1440}};
    values[2].depthStencil = {0.5f, 42};
    for (uint32_t frame : {1u, 2u}) {
        values[1].color.uint32[0] = frame;
        RecordStereoClears(&device, VK_NULL_HANDLE, plan, begin, query.colorMask);
        auto& got = device.fn;
        assert(got.calls == frame && got.clears.size() == 2);
        assert(got.rect.baseArrayLayer == 0 && got.rect.layerCount == 1);
        assert(got.rect.rect.offset.x == 17 && got.rect.rect.offset.y == 19);
        assert(got.rect.rect.extent.width == 1280 && got.rect.rect.extent.height == 1440);
        assert(got.clears[0].colorAttachment == 2);
        assert(got.clears[0].clearValue.color.uint32[0] == frame);
        assert(got.clears[1].aspectMask == VK_IMAGE_ASPECT_DEPTH_BIT);
        assert(got.clears[1].clearValue.depthStencil.depth == 0.5f);
    }
    query.stencilReadOnly = false;
    plan = {};
    PlanStereoClears(gpu, query, VK_IMAGE_ASPECT_STENCIL_BIT, info, &plan);
    assert(!plan.colors && plan.depthStencil == VK_IMAGE_ASPECT_STENCIL_BIT);
    assert(a[2].stencilLoadOp == VK_ATTACHMENT_LOAD_OP_DONT_CARE);
}
int main() {
    check<VkAttachmentDescription, VkRenderPassCreateInfo>();
    check<VkAttachmentDescription2, VkRenderPassCreateInfo2>();
}
