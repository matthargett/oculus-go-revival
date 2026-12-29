// SPDX-License-Identifier: Apache-2.0
// The decisions of VK_LAYER_GOREVIVAL_yield that need no driver: reading a control value,
// choosing the processes the layer acts in, cutting a rectangle into strips, deciding whether a
// pipeline's draws may be re-issued in strips and how many of a subpass's draws are, counting the
// views of a subpass, handing out timestamp queries, reading the text of the control file, and
// deciding which call reads a live device's values again.
// Kept apart from the layer so test/logic_test.cpp can check them on any machine.
#pragma once
#include <vulkan/vulkan.h>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

namespace goyield {

constexpr uint32_t kMaxEvery = 65535, kMaxSplit = 64;
// Strips one subpass may be given (the budget control). The first candidate of a subpass is always cut; a later
// one only while the subpass stays within this many strips. Without a bound a pass of many small draws becomes K
// times as many (measured: 40 draws, 1,618 command words; cut 8 ways 113,992 words, and the driver starts to tile
// at 96 draws).
// When the control is not set the budget is 32 strips, or the strips of two cuts when that is more (K above 16).
// So a pass that draws the two eyes as two full-screen draws has both cut at any K, and up to K=16 a pass of many
// candidates gets 32 strips and no more (measured at K=8 with 40 candidates: 68 draws in one run with 32 strips;
// with 64 strips 96 draws, which the driver tiles, and the binning run has no waits).
constexpr uint32_t kBudgetDefault = 32, kMaxBudget = 4096;
inline uint32_t defaultBudget(uint32_t split) { return 2 * split > kBudgetDefault ? 2 * split : kBudgetDefault; }

struct Config {
    uint32_t every = 0;   // write a timestamp before a draw once this many draws have followed the last wait; 0 = off
    uint32_t split = 0;   // re-issue a full-screen draw as this many strips; 0 = off
    uint32_t budgetSet = 0;             // what the budget control says: 1..kMaxBudget, or 0 when it is not set
    uint32_t budget = kBudgetDefault;   // strips one subpass may be given: budgetSet, or defaultBudget(split) when that is 0
    bool log = false;
    bool stamping() const { return every > 0; }
    bool splitting() const { return split > 1; }
    bool active() const { return stamping() || splitting(); }
};
// A strip shorter than this is not worth a wait; a draw whose area cannot give two such strips is left alone.
constexpr uint32_t kMinStripRows = 16;
// Timestamp queries per command buffer: first size, and the largest. A recording that runs out gets four
// times as many next time. The driver spends seven command words per query on a reset, so start small.
constexpr uint32_t kQueriesFirst = 64, kQueriesMax = 4096;
// The device remembers that a recording ran out, so that a command buffer allocated later does not start at
// kQueriesFirst again (an application that frees its command buffers every frame would run out in every
// frame). Such a command buffer starts no larger than this: every recording pays for a reset of its whole pool.
constexpr uint32_t kQueriesFreshMax = 256;
// A live device reads its values again this often (milliseconds) unless the test override says otherwise.
constexpr uint32_t kLiveIntervalMs = 500, kMaxLiveIntervalMs = 60000;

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
// budget: 0 (the control is not set, or its text is not a number) is the default for this split.
inline Config makeConfig(uint32_t every, uint32_t split, uint32_t log, uint32_t budget = 0) {
    Config c;
    c.every = every > kMaxEvery ? kMaxEvery : every;
    c.split = split < 2 ? 0 : (split > kMaxSplit ? kMaxSplit : split);
    c.budgetSet = budget > kMaxBudget ? kMaxBudget : budget;
    c.budget = c.budgetSet ? c.budgetSet : defaultBudget(c.split);
    c.log = log != 0;
    return c;
}

// every, split and the budget control in one word. A live device changes them while other threads record; a
// recording takes all three with one load at vkBeginCommandBuffer, so it never sees the new value of one beside
// the old value of another. (16, 8 and 16 bits: kMaxEvery, kMaxSplit and kMaxBudget fit.) The word holds what the
// budget control says, 0 for "not set", so that a budget that was never set goes on following the split.
inline uint64_t packValues(const Config &c) { return uint64_t(c.every) | uint64_t(c.split) << 16 | uint64_t(c.budgetSet) << 24; }
inline Config unpackValues(uint64_t w, bool log = false) {
    return makeConfig(uint32_t(w & 0xffffu), uint32_t(w >> 16 & 0xffu), log ? 1 : 0, uint32_t(w >> 24 & 0xffffu));
}
// The same for a recording: every, split and the budget in force. (Setting the budget control to the value the
// default already gives is no change.)
inline bool sameValues(const Config &a, const Config &b) { return a.every == b.every && a.split == b.split && a.budget == b.budget; }

// The controls by number. The first five are numbers, the last two text.
enum ControlKey : uint8_t { K_EVERY = 0, K_SPLIT, K_BUDGET, K_LIVE, K_LOG, K_PROC, K_NOTPROC, K_COUNT };
inline const char *controlKeyName(uint8_t k) {
    static const char *const n[K_COUNT] = {"every", "split", "budget", "live", "log", "proc", "notproc"};
    return k < K_COUNT ? n[k] : "?";
}
inline uint32_t controlMax(uint8_t k) {
    static const uint32_t m[K_PROC] = {kMaxEvery, kMaxSplit, kMaxBudget, 1, 1};
    return k < K_PROC ? m[k] : 0;
}
// Where a control's value came from. The environment wins over the control file, the file over the property.
enum Source : uint8_t { FROM_NOWHERE = 0, FROM_ENVIRONMENT, FROM_FILE, FROM_PROPERTY };
// The sources of several controls as one word for a log line: bit 0 environment, bit 1 file, bit 2 property.
inline uint8_t sourceBit(Source s) { return s == FROM_NOWHERE ? 0 : uint8_t(1u << (s - 1)); }
inline const char *sourcesName(uint8_t bits) {
    static const char *const n[8] = {"default", "environment", "file", "environment+file",
                                     "property", "environment+property", "file+property", "environment+file+property"};
    return n[bits & 7];
}

// The control file: text of at most kConfMax bytes, key=value tokens with blanks or tabs between them, all on one
// line; '#' to the end of its line a comment, and the other lines hold comments or nothing. The keys are every,
// split, budget, live and log (decimal numbers, limited as the controls are) and proc and notproc (text of at most
// 127 characters, which may be empty). A key this version does not know is skipped; of a key given twice the last
// counts.
struct FileControls {
    uint8_t has = 0;                       // bit k: the file sets control k
    uint32_t num[K_PROC] = {0, 0, 0, 0, 0};
    char text[K_COUNT - K_PROC][128] = {{0}, {0}};
    bool sets(uint8_t k) const { return (has >> k & 1) != 0; }
};
constexpr size_t kConfMax = 512;
// False, with *out untouched and the reason in why, for a text that is not all of that: no text, more than
// kConfMax bytes, a last line without its line end (a file caught half written ends anywhere, and "split=3" may
// be the start of "split=32"), a token without '=' or with nothing before it, tokens on more than one line, a
// number that is not one, a byte outside a comment that is not printable ASCII, or no known key at all. A file is
// taken whole or not at all.
// The two rules about lines make every proper start of a text that is taken either refused or equal to it in what
// it sets: a start that ends inside the line of tokens has no line end, one that ends before it has no token. So a
// file that is emptied and written again in place, in any number of writes, is never read as other values than the
// ones it gets. (When tokens on several lines were still taken, a reading between the writes of two lines took the
// first line alone and the keys of the later lines from the next source: a two-line file written again in place with
// one write per line and read every millisecond gave 207 changes, 5 of them with split=0, which nobody wrote. Such a
// file is refused now. Its first line alone is still a text that is taken; README.md, Limits, says what follows.)
inline bool parseControlFile(const char *text, size_t n, FileControls *out, char *why = nullptr, size_t whySize = 0) {
    auto no = [&](const char *fmt, const char *arg = "") {
        if (why && whySize) snprintf(why, whySize, fmt, arg);
        return false;
    };
    if (!text || n == 0) return no("it is empty");
    if (n > kConfMax) return no("it is longer than 512 bytes");
    if (text[n - 1] != '\n') return no("its last line has no line end");
    auto blank = [](unsigned char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r'; };
    FileControls f;
    size_t line = 0, tokenLine = 0;
    bool token = false;
    for (size_t i = 0; i < n;) {
        unsigned char c = static_cast<unsigned char>(text[i]);
        if (blank(c)) {
            if (c == '\n') ++line;
            ++i;
            continue;
        }
        if (c == '#') {
            while (text[i] != '\n') ++i;   // the text ends with one
            continue;
        }
        const size_t start = i;
        size_t eq = n;
        for (; i < n; ++i) {
            c = static_cast<unsigned char>(text[i]);
            if (blank(c) || c == '#') break;
            if (c < 0x21 || c > 0x7e) return no("it holds a byte that is not printable text");
            if (c == '=' && eq == n) eq = i;
        }
        if (eq == n || eq == start) return no("it holds a token that is not key=value");
        if (token && line != tokenLine) return no("it holds key=value on more than one line");
        token = true;
        tokenLine = line;
        const size_t keyLen = eq - start, valueLen = i - eq - 1;
        const char *value = text + eq + 1;
        uint8_t k = 0;
        for (; k < K_COUNT; ++k)
            if (strlen(controlKeyName(k)) == keyLen && !memcmp(controlKeyName(k), text + start, keyLen)) break;
        if (k == K_COUNT) continue;
        if (k < K_PROC) {
            uint64_t v = 0;
            for (size_t j = 0; j < valueLen; ++j) {
                if (value[j] < '0' || value[j] > '9') return no("the value of %s is not a decimal number", controlKeyName(k));
                if (v <= 0xffffffffull) v = v * 10 + uint64_t(value[j] - '0');
            }
            if (valueLen == 0) return no("the value of %s is not a decimal number", controlKeyName(k));
            f.num[k] = v > controlMax(k) ? controlMax(k) : uint32_t(v);
        } else {
            if (valueLen >= sizeof f.text[0]) return no("the value of %s is longer than 127 characters", controlKeyName(k));
            memcpy(f.text[k - K_PROC], value, valueLen);
            f.text[k - K_PROC][valueLen] = 0;
        }
        f.has = uint8_t(f.has | 1u << k);
    }
    if (!f.has) return no("it sets none of every, split, budget, live, log, proc, notproc");
    *out = f;
    return true;
}
// The interval at which a live device reads its values again, from the test override (0: not set).
inline uint32_t liveIntervalMs(uint32_t override) { return override == 0 ? kLiveIntervalMs : (override > kMaxLiveIntervalMs ? kMaxLiveIntervalMs : override); }

// Which call reads a live device's values again. Any number of threads may ask at once (two queues of one device
// may be submitted to from two threads). begin(now, interval) is true for at most one of them at a time, and only
// when now is at least one interval after the time of the reading before; that caller reads and then calls end().
// Everyone else gets false at once: nobody waits. The times are CLOCK_MONOTONIC in nanoseconds, each read by its
// caller before begin, so a caller may arrive with a time earlier than the last reading's; that is "too soon" as
// well. (Before this was one object the interval was tested once, outside the flag: a thread that had passed the
// test found the flag free again after another thread's reading and read a second time in the same interval, and
// an earlier time minus a later one wrapped to a large number and passed the test.)
struct LivePoll {
    std::atomic<uint64_t> last{0};                  // the time of the last reading
    std::atomic_flag busy = ATOMIC_FLAG_INIT;       // one thread reads at a time
    static bool due(uint64_t now, uint64_t last, uint64_t interval) { return now > last && now - last >= interval; }
    bool begin(uint64_t now, uint64_t interval) {
        if (!due(now, last.load(std::memory_order_relaxed), interval)) return false;   // the usual case: one load
        if (busy.test_and_set(std::memory_order_acquire)) return false;
        if (!due(now, last.load(std::memory_order_relaxed), interval)) {               // another thread read meanwhile
            busy.clear(std::memory_order_release);
            return false;
        }
        last.store(now, std::memory_order_relaxed);
        return true;
    }
    void end() { busy.clear(std::memory_order_release); }
};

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
    R_BUDGET,        // the subpass already has the strips it may be given (the budget control)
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
// May a candidate be cut into k strips when its subpass has been given stripsSoFar of its budget already?
inline bool withinStripBudget(uint32_t stripsSoFar, uint32_t k, uint32_t budget) { return stripsSoFar == 0 || stripsSoFar + k <= budget; }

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
