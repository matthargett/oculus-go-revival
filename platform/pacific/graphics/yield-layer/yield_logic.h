// SPDX-License-Identifier: Apache-2.0
// The decisions of VK_LAYER_GOREVIVAL_yield that need no driver: reading a control value,
// choosing the processes the layer acts in, cutting a rectangle into strips, deciding whether a
// pipeline's draws may be re-issued in strips and how many of a subpass's draws are, counting the
// views of a subpass, and handing out timestamp queries.
// Kept apart from the layer so test/logic_test.cpp can check them on any machine.
#pragma once
#include <vulkan/vulkan.h>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <vector>

namespace goyield {

struct Config {
    uint32_t every = 0;   // write a timestamp before a draw once this many draws have followed the last wait; 0 = off
    uint32_t split = 0;   // re-issue a full-screen draw as this many strips; 0 = off
    bool log = false;
    bool stamping() const { return every > 0; }
    bool splitting() const { return split > 1; }
    bool active() const { return stamping() || splitting(); }
};
constexpr uint32_t kMaxEvery = 65535, kMaxSplit = 64;
// A strip shorter than this is not worth a wait; a draw whose area cannot give two such strips is left alone.
constexpr uint32_t kMinStripRows = 16;
// Timestamp queries per command buffer: first size, and the largest. A recording that runs out gets four
// times as many next time. The driver spends seven command words per query on a reset, so start small.
constexpr uint32_t kQueriesFirst = 64, kQueriesMax = 4096;
// The device remembers that a recording ran out, so that a command buffer allocated later does not start at
// kQueriesFirst again (an application that frees its command buffers every frame would run out in every
// frame). Such a command buffer starts no larger than this: every recording pays for a reset of its whole pool.
constexpr uint32_t kQueriesFreshMax = 256;
// Strips one subpass may be given. The first candidate of a subpass is always cut; a later one only while the
// subpass stays within this many strips. Without a bound a pass of many small draws becomes K times as many
// (measured: 40 draws, 1,618 command words; cut 8 ways 113,992 words, and the driver starts to tile at 96 draws).
constexpr uint32_t kStripsPerSubpass = 32;

// Decimal, no sign, no suffix; anything else is 0 (off). Values above max become max.
inline uint32_t parseControl(const char *s, uint32_t max) {
    if (!s || !*s) return 0;
    uint64_t v = 0;
    for (const char *p = s; *p; ++p) {
        if (*p < '0' || *p > '9') return 0;
        v = v * 10 + uint64_t(*p - '0');
        if (v > 0xffffffffull) return max;
    }
    return v > max ? max : uint32_t(v);
}
inline Config makeConfig(uint32_t every, uint32_t split, uint32_t log) {
    Config c;
    c.every = every > kMaxEvery ? kMaxEvery : every;
    c.split = split < 2 ? 0 : (split > kMaxSplit ? kMaxSplit : split);
    c.log = log != 0;
    return c;
}


// The per-process switch. only: the layer acts only in a process whose name contains this text. never: it does
// not act in a process whose name contains this text. Null or empty means no condition; with both set a process
// has to pass both. The name is the first string of /proc/self/cmdline. Where it cannot be read and a condition
// is set, the layer does not act: doing nothing is the safe side.
enum ProcessVerdict : uint8_t { P_ALLOWED = 0, P_NOT_NAMED, P_EXCLUDED, P_NAME_UNKNOWN };
inline ProcessVerdict processVerdict(const char *name, const char *only, const char *never) {
    bool hasOnly = only && *only, hasNever = never && *never;
    if (!hasOnly && !hasNever) return P_ALLOWED;
    if (!name || !*name) return P_NAME_UNKNOWN;
    if (hasNever && strstr(name, never)) return P_EXCLUDED;
    if (hasOnly && !strstr(name, only)) return P_NOT_NAMED;
    return P_ALLOWED;
}
// The first string of a /proc/<pid>/cmdline image of n bytes, copied to out (size bytes, always terminated).
inline void firstString(const char *bytes, size_t n, char *out, size_t size) {
    size_t i = 0;
    for (; bytes && i < n && i + 1 < size && bytes[i]; ++i) out[i] = bytes[i];
    if (size) out[i] = 0;
}

inline bool sameRect(const VkRect2D &a, const VkRect2D &b) {
    return a.offset.x == b.offset.x && a.offset.y == b.offset.y && a.extent.width == b.extent.width && a.extent.height == b.extent.height;
}
// False when the rectangles share no pixel.
inline bool intersect(const VkRect2D &a, const VkRect2D &b, VkRect2D *out) {
    int64_t x0 = a.offset.x > b.offset.x ? a.offset.x : b.offset.x;
    int64_t y0 = a.offset.y > b.offset.y ? a.offset.y : b.offset.y;
    int64_t ax1 = int64_t(a.offset.x) + a.extent.width, bx1 = int64_t(b.offset.x) + b.extent.width;
    int64_t ay1 = int64_t(a.offset.y) + a.extent.height, by1 = int64_t(b.offset.y) + b.extent.height;
    int64_t x1 = ax1 < bx1 ? ax1 : bx1, y1 = ay1 < by1 ? ay1 : by1;
    if (x1 <= x0 || y1 <= y0) return false;
    out->offset = {int32_t(x0), int32_t(y0)};
    out->extent = {uint32_t(x1 - x0), uint32_t(y1 - y0)};
    return true;
}
// How many strips a rectangle is cut into when k are asked for: fewer when it is short, 0 or 1 when it is not cut.
inline uint32_t stripCount(const VkRect2D &r, uint32_t k) {
    uint32_t fit = r.extent.height / kMinStripRows;
    return k < fit ? k : fit;
}
// Strip i of k: full width, rows [h*i/k, h*(i+1)/k). The k strips cover every row once.
inline VkRect2D stripOf(const VkRect2D &r, uint32_t i, uint32_t k) {
    uint32_t y0 = uint32_t(uint64_t(r.extent.height) * i / k), y1 = uint32_t(uint64_t(r.extent.height) * (i + 1) / k);
    return {{r.offset.x, int32_t(r.offset.y + int64_t(y0))}, {r.extent.width, y1 - y0}};
}

// Why a draw got no wait, or why a small draw was not cut into strips.
// (No name here may be a macro of a system header: R_OK is one, in <unistd.h>.)
enum Reason : uint8_t {
    R_NONE = 0,      // nothing against it
    R_SECONDARY,     // recorded in a secondary command buffer, or the subpass is drawn by secondary command buffers
    R_NOPASS,        // not inside a render pass the layer saw begin (dynamic rendering, unknown render pass)
    R_NOTIMESTAMP,   // the queue family has no timestamps
    R_NOPOOL,        // the query pool could not be created
    R_EXHAUSTED,     // this recording used up its queries
    R_BLEND,         // blending or a logic op on some colour attachment
    R_STENCIL,       // stencil test on
    R_DISCARD,       // rasterizer discard
    R_VIEWPORTS,     // more than one viewport or scissor
    R_STAGES,        // a stage other than vertex and fragment
    R_VSWRITE,       // the vertex shader may write memory, so running it once per strip would repeat the writes
    R_UNUSUAL,       // pipeline library, dynamic rendering, extension dynamic state, unknown shader module
    R_PIPELINE,      // no pipeline bound that the layer saw created
    R_SCISSOR,       // the scissor in force is not known
    R_SMALL,         // the scissor inside the render area is too short to cut
    R_QUERY,         // a query is active around the draw
    R_BUDGET,        // the subpass already has the strips it may be given (kStripsPerSubpass)
    R_COUNT
};
inline const char *reasonName(uint8_t r) {
    static const char *const n[R_COUNT] = {"ok", "secondary", "nopass", "notimestamp", "nopool", "exhausted", "blend", "stencil", "discard",
                                           "viewports", "stages", "vswrite", "unusual", "pipeline", "scissor", "small", "query", "budget"};
    return r < R_COUNT ? n[r] : "?";
}

struct SubpassInfo {
    uint32_t viewMask = 0;
    bool colour = false, depth = false;   // uses at least one colour attachment / a depth-stencil attachment
};
struct PassInfo {
    std::vector<SubpassInfo> subpasses;
    // One timestamp write takes one query per view (Vulkan: "vkCmdWriteTimestamp ... multiview").
    uint32_t views(uint32_t subpass) const {
        if (subpass >= subpasses.size()) return 1;
        uint32_t m = subpasses[subpass].viewMask, n = 0;
        for (; m; m &= m - 1) ++n;
        return n ? n : 1;
    }
};
inline const VkBaseInStructure *findStruct(const void *chain, VkStructureType t) {
    for (auto *p = static_cast<const VkBaseInStructure *>(chain); p; p = p->pNext)
        if (p->sType == t) return p;
    return nullptr;
}
inline PassInfo passInfo(const VkRenderPassCreateInfo &ci) {
    PassInfo p;
    p.subpasses.resize(ci.subpassCount);
    auto *mv = reinterpret_cast<const VkRenderPassMultiviewCreateInfo *>(findStruct(ci.pNext, VK_STRUCTURE_TYPE_RENDER_PASS_MULTIVIEW_CREATE_INFO));
    for (uint32_t i = 0; i < ci.subpassCount; ++i) {
        const VkSubpassDescription &s = ci.pSubpasses[i];
        for (uint32_t k = 0; k < s.colorAttachmentCount; ++k)
            if (s.pColorAttachments[k].attachment != VK_ATTACHMENT_UNUSED) p.subpasses[i].colour = true;
        p.subpasses[i].depth = s.pDepthStencilAttachment && s.pDepthStencilAttachment->attachment != VK_ATTACHMENT_UNUSED;
        if (mv && i < mv->subpassCount) p.subpasses[i].viewMask = mv->pViewMasks[i];
    }
    return p;
}
inline PassInfo passInfo(const VkRenderPassCreateInfo2 &ci) {
    PassInfo p;
    p.subpasses.resize(ci.subpassCount);
    for (uint32_t i = 0; i < ci.subpassCount; ++i) {
        const VkSubpassDescription2 &s = ci.pSubpasses[i];
        for (uint32_t k = 0; k < s.colorAttachmentCount; ++k)
            if (s.pColorAttachments[k].attachment != VK_ATTACHMENT_UNUSED) p.subpasses[i].colour = true;
        p.subpasses[i].depth = s.pDepthStencilAttachment && s.pDepthStencilAttachment->attachment != VK_ATTACHMENT_UNUSED;
        p.subpasses[i].viewMask = s.viewMask;
    }
    return p;
}

// True when a SPIR-V module could write memory other than its outputs: a storage image write, an atomic,
// or any storage buffer (old or new style), read-only or not. True also for anything that does not parse.
inline bool spirvMayWrite(const uint32_t *w, size_t words) {
    if (!w || words < 5 || w[0] != 0x07230203u) return true;
    for (size_t i = 5; i < words;) {
        uint32_t n = w[i] >> 16, op = w[i] & 0xffffu;
        if (n == 0 || i + n > words) return true;
        if (op == 99) return true;                               // OpImageWrite
        if ((op >= 228 && op <= 242) || op == 318 || op == 319) return true;   // OpAtomicStore .. OpAtomicXor, flag ops
        if (op == 59 && n >= 4 && w[i + 3] == 12) return true;   // OpVariable, StorageBuffer
        if (op == 71 && n >= 3 && w[i + 2] == 3) return true;    // OpDecorate, BufferBlock
        i += n;
    }
    return false;
}

struct PipeInfo {
    uint8_t skip = R_PIPELINE;   // R_NONE: a candidate draw with this pipeline may be cut into strips
    bool dynScissor = false;     // the application made the scissor dynamic
    bool forced = false;         // the layer made it dynamic; staticScissor is what the pipeline held
    VkRect2D staticScissor{};
};
// pass: the render pass the pipeline is created against, or null when the layer does not know it.
// vsKnown/vsMayWrite: what spirvMayWrite said of the vertex stage's module.
inline PipeInfo analyzePipeline(const VkGraphicsPipelineCreateInfo &ci, const PassInfo *pass, bool vsKnown, bool vsMayWrite) {
    PipeInfo p;
    bool coreDynamicOnly = true;
    if (ci.pDynamicState)
        for (uint32_t i = 0; i < ci.pDynamicState->dynamicStateCount; ++i) {
            VkDynamicState d = ci.pDynamicState->pDynamicStates[i];
            if (d == VK_DYNAMIC_STATE_SCISSOR) p.dynScissor = true;
            if (uint32_t(d) > uint32_t(VK_DYNAMIC_STATE_STENCIL_REFERENCE)) coreDynamicOnly = false;
        }
    auto reject = [&](uint8_t why) { p.skip = why; return p; };
    // Anything the Vulkan 1.1 driver on the headset cannot be given, or that changes what the fixed state means.
    if (!coreDynamicOnly || !ci.renderPass || !pass || ci.subpass >= pass->subpasses.size()) return reject(R_UNUSUAL);
    if (ci.flags & 0x00000800u /* VK_PIPELINE_CREATE_LIBRARY_BIT_KHR */) return reject(R_UNUSUAL);
    for (auto *n = static_cast<const VkBaseInStructure *>(ci.pNext); n; n = n->pNext)
        if (n->sType == VkStructureType(1000290000) /* PIPELINE_LIBRARY_CREATE_INFO_KHR */ ||
            n->sType == VkStructureType(1000320002) /* GRAPHICS_PIPELINE_LIBRARY_CREATE_INFO_EXT */ ||
            n->sType == VkStructureType(1000044002) /* PIPELINE_RENDERING_CREATE_INFO */)
            return reject(R_UNUSUAL);
    if (!ci.pRasterizationState || ci.pRasterizationState->rasterizerDiscardEnable) return reject(R_DISCARD);
    for (uint32_t i = 0; i < ci.stageCount; ++i)
        if (ci.pStages[i].stage != VK_SHADER_STAGE_VERTEX_BIT && ci.pStages[i].stage != VK_SHADER_STAGE_FRAGMENT_BIT) return reject(R_STAGES);
    if (!vsKnown) return reject(R_UNUSUAL);
    if (vsMayWrite) return reject(R_VSWRITE);
    if (!ci.pViewportState || ci.pViewportState->viewportCount != 1 || ci.pViewportState->scissorCount != 1) return reject(R_VIEWPORTS);
    const SubpassInfo &sp = pass->subpasses[ci.subpass];
    if (sp.colour && ci.pColorBlendState) {
        if (ci.pColorBlendState->logicOpEnable) return reject(R_BLEND);
        for (uint32_t i = 0; i < ci.pColorBlendState->attachmentCount; ++i)
            if (ci.pColorBlendState->pAttachments[i].blendEnable) return reject(R_BLEND);
    }
    if (sp.depth && ci.pDepthStencilState && ci.pDepthStencilState->stencilTestEnable) return reject(R_STENCIL);
    p.skip = R_NONE;
    if (!p.dynScissor) {
        if (!ci.pViewportState->pScissors) return reject(R_UNUSUAL);
        p.forced = true;
        p.staticScissor = ci.pViewportState->pScissors[0];
    }
    return p;
}

// What binding a graphics pipeline does to what the layer knows of the scissor.
// A pipeline whose scissor the application left static ends the life of the application's dynamic scissor
// (Vulkan: dynamic state is "made invalid by another pipeline bind with that state specified as static"), and
// the driver's scissor is from then on what that pipeline, or the driver, makes it: the layer has to write its
// own rectangle again before the next draw that needs one, and must not put the application's old one back.
// (Measured on driver 512.384 and on lavapipe: after a draw with a static-scissor pipeline, a dynamic-scissor
// pipeline draws with the static rectangle until vkCmdSetScissor is called again.)
// A pipeline the layer did not see created may be either kind, so only the driver's scissor is forgotten.
inline void scissorAfterBind(const PipeInfo &bound, bool *appValid, bool *curValid) {
    if (bound.dynScissor) return;
    *curValid = false;
    if (bound.skip != R_PIPELINE) *appValid = false;
}

// A draw the layer looks at for cutting: a full-screen pass is three to six vertices drawn once.
inline bool splitCandidate(uint32_t vertexCount, uint32_t instanceCount) { return vertexCount >= 3 && vertexCount <= 6 && instanceCount == 1; }
// May a candidate be cut into k strips when its subpass has been given stripsSoFar already?
inline bool withinStripBudget(uint32_t stripsSoFar, uint32_t k) { return stripsSoFar == 0 || stripsSoFar + k <= kStripsPerSubpass; }

// Queries of one recording: handed out in order, never twice.
struct QueryCursor {
    uint32_t cap = 0, next = 0;
    bool has(uint32_t n) const { return n <= cap - next; }
    bool take(uint32_t n, uint32_t *first) {
        if (!has(n)) return false;
        *first = next;
        next += n;
        return true;
    }
};
inline uint32_t grownCapacity(uint32_t cap) {
    if (cap == 0) return kQueriesFirst;
    return cap >= kQueriesMax / 4 ? kQueriesMax : cap * 4;
}
// The pool size a newly allocated command buffer starts with, given the largest size any recording of the device asked for.
inline uint32_t freshCapacity(uint32_t deviceWanted) {
    if (deviceWanted < kQueriesFirst) return kQueriesFirst;
    return deviceWanted > kQueriesFreshMax ? kQueriesFreshMax : deviceWanted;
}

}   // namespace goyield
