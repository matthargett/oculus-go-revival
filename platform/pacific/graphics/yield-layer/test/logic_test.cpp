// SPDX-License-Identifier: Apache-2.0
// Checks of yield_logic.h that need no Vulkan driver. Prints one line per failed check and a
// count; the exit status is the number of failures.
#include "../yield_logic.h"
#include "../../driver-tests/shaders/tri_vert.h"
#include "shaders/pat_frag.h"
#include "shaders/vsw_vert.h"
#include <chrono>
#include <cstdio>
#include <cstring>
#include <thread>
#include <utility>
#include <vector>

using namespace goyield;
static int failed = 0, checked = 0;
#define EXPECT(x) do { ++checked; if (!(x)) { ++failed; printf("FAIL line %d: %s\n", __LINE__, #x); } } while (0)

static void controls() {
    EXPECT(parseControl(nullptr, 9) == 0);
    EXPECT(parseControl("", 9) == 0);
    EXPECT(parseControl("4", 64) == 4);
    EXPECT(parseControl("999", 64) == 64);
    EXPECT(parseControl("99999999999999999999", 64) == 64);
    EXPECT(parseControl("-1", 64) == 0);
    EXPECT(parseControl("4x", 64) == 0);
    EXPECT(parseControl(" 4", 64) == 0);
    Config off = makeConfig(0, 0, 0);
    EXPECT(!off.active() && !off.log);
    Config one = makeConfig(0, 1, 1);          // one strip is no split
    EXPECT(!one.active() && one.log && one.split == 0);
    Config both = makeConfig(4, 8, 0);
    EXPECT(both.stamping() && both.splitting() && both.every == 4 && both.split == 8);
    EXPECT(makeConfig(1u << 30, 1000, 0).every == kMaxEvery);
    EXPECT(makeConfig(0, 1000, 0).split == kMaxSplit);
    // the budget: 0 (not set, or not a number) is the default; the range is 1..4096
    EXPECT(kBudgetDefault == 32 && Config{}.budget == 32 && Config{}.budgetSet == 0);
    EXPECT(makeConfig(0, 8, 0).budget == 32 && makeConfig(0, 8, 0, 0).budget == 32 && makeConfig(0, 8, 0).budgetSet == 0);
    EXPECT(makeConfig(0, 8, 0, 1).budget == 1 && makeConfig(0, 8, 0, 32).budget == 32 && makeConfig(0, 8, 0, 4096).budget == 4096);
    EXPECT(makeConfig(0, 8, 0, 64).budget == 64 && makeConfig(0, 8, 0, 64).budgetSet == 64);
    EXPECT(makeConfig(0, 8, 0, 4097).budget == kMaxBudget && makeConfig(0, 8, 0, 0xffffffffu).budget == kMaxBudget);
    EXPECT(makeConfig(0, 8, 0, parseControl("many", kMaxBudget)).budget == 32);
    EXPECT(makeConfig(0, 8, 0, parseControl("99999", kMaxBudget)).budget == 4096);
    EXPECT(!makeConfig(0, 0, 1, 32).active());                          // a budget alone switches nothing on
    // the default: 32 strips, or the strips of two cuts when that is more. Up to K=16 it is the 32 the layer had
    // before the control existed; above, a second full-screen draw of the subpass (the other eye) is cut as well.
    EXPECT(defaultBudget(0) == 32 && defaultBudget(2) == 32 && defaultBudget(8) == 32 && defaultBudget(16) == 32);
    EXPECT(defaultBudget(17) == 34 && defaultBudget(32) == 64 && defaultBudget(64) == 128);
    for (uint32_t k = 2; k <= kMaxSplit; ++k)
        EXPECT(makeConfig(0, k, 0).budget == (k <= 16 ? 32u : 2 * k) && makeConfig(0, k, 0).budget >= 2 * k);
    EXPECT(makeConfig(0, 32, 0).budget == 64 && makeConfig(0, 64, 0).budget == 128 && makeConfig(0, 1000, 0).budget == 128);
    EXPECT(makeConfig(0, 32, 0, 32).budget == 32 && makeConfig(0, 64, 0, 4096).budget == 4096);   // a set budget is taken as it is
}

// What a live device reads again: the three values in one word, the text of the file, the interval.
static void liveValues() {
    for (uint32_t every : {0u, 1u, 4u, 65535u})
        for (uint32_t split : {0u, 2u, 8u, 64u})
            for (uint32_t budget : {0u, 1u, 32u, 64u, 4096u}) {
                Config c = makeConfig(every, split, 0, budget), back = unpackValues(packValues(c));
                EXPECT(back.every == every && back.split == split && back.budgetSet == budget && sameValues(c, back));
                EXPECT(back.budget == (budget ? budget : defaultBudget(split)));
            }
    // a budget that was never set follows the split through the word; a set one does not
    EXPECT(unpackValues(packValues(makeConfig(0, 8, 0))).budget == 32 && unpackValues(packValues(makeConfig(0, 32, 0))).budget == 64);
    EXPECT(unpackValues(packValues(makeConfig(0, 32, 0, 48))).budget == 48);
    // setting the budget control to what the default gives changes nothing for a recording, but the word differs
    EXPECT(sameValues(makeConfig(0, 8, 0), makeConfig(0, 8, 0, 32)) && packValues(makeConfig(0, 8, 0)) != packValues(makeConfig(0, 8, 0, 32)));
    EXPECT(!sameValues(makeConfig(0, 32, 0), makeConfig(0, 32, 0, 32)));
    EXPECT(unpackValues(packValues(makeConfig(0, 0, 0)), true).log && !unpackValues(0).log);
    Config a = makeConfig(4, 8, 0, 32), b = a;
    EXPECT(sameValues(a, b));
    b.log = true; EXPECT(sameValues(a, b));                             // the log control is not one of the three
    b.budget = 33; EXPECT(!sameValues(a, b));
    b = a; b.every = 5; EXPECT(!sameValues(a, b));
    b = a; b.split = 0; EXPECT(!sameValues(a, b));

    auto read = [](const char *text, Config start = makeConfig(4, 8, 1, 32)) {
        Config c = start;
        bool ok = parseLiveText(text, strlen(text), &c);
        if (!ok && !(sameValues(c, start) && c.log == start.log)) c.every = 99999;   // a text that is refused must change nothing
        return std::make_pair(ok, c);
    };
    {   // two numbers: the budget stays
        auto r = read("0 16\n");
        EXPECT(r.first && r.second.every == 0 && r.second.split == 16 && r.second.budget == 32 && r.second.log);
        r = read("0 64", makeConfig(4, 8, 0, 48));
        EXPECT(r.first && r.second.split == 64 && r.second.budget == 48 && r.second.budgetSet == 48);
    }
    {   // two numbers and a budget that was never set: it goes on following the split
        auto r = read("0 32", makeConfig(0, 8, 0));
        EXPECT(r.first && r.second.split == 32 && r.second.budgetSet == 0 && r.second.budget == 64);
        r = read("0 8", r.second);
        EXPECT(r.first && r.second.split == 8 && r.second.budget == 32);
    }
    { auto r = read("3 64 128"); EXPECT(r.first && r.second.every == 3 && r.second.split == 64 && r.second.budget == 128); }
    { auto r = read("  7\t2 \r\n 1 \n\n"); EXPECT(r.first && r.second.every == 7 && r.second.split == 2 && r.second.budget == 1); }
    { auto r = read("0 0"); EXPECT(r.first && !r.second.active() && r.second.budget == 32); }
    { auto r = read("0 1"); EXPECT(r.first && r.second.split == 0); }                    // one strip is no split
    { auto r = read("70000 100 5000"); EXPECT(r.first && r.second.every == kMaxEvery && r.second.split == kMaxSplit && r.second.budget == kMaxBudget); }
    { auto r = read("99999999999999999999 8 99999999999999999999"); EXPECT(r.first && r.second.every == kMaxEvery && r.second.budget == kMaxBudget); }
    { auto r = read("0 8 0"); EXPECT(r.first && r.second.budget == kBudgetDefault && r.second.budgetSet == 0); }   // as the control: 0 is the default
    { auto r = read("0 32 0"); EXPECT(r.first && r.second.budget == 64 && r.second.budgetSet == 0); }
    for (const char *bad : {"", " \n", "8", "0 8 64 1", "-1 8", "0 8x", "0,8", "4 +8", "every=4 split=8", "0x10 8", "4 8 #"})
        EXPECT(!read(bad).first && read(bad).second.every == 4);
    Config c = makeConfig(4, 8, 0, 32);
    EXPECT(!parseLiveText(nullptr, 5, &c) && !parseLiveText("1 2", 0, &c) && c.every == 4);
    EXPECT(parseLiveText("12 34 56", 5, &c) && c.every == 12 && c.split == 34 && c.budget == 32);   // only the bytes given

    EXPECT(liveIntervalMs(0) == 500 && liveIntervalMs(1) == 1 && liveIntervalMs(250) == 250);
    EXPECT(liveIntervalMs(60000) == 60000 && liveIntervalMs(600000) == kMaxLiveIntervalMs);
    EXPECT(liveIntervalMs(parseControl(nullptr, kMaxLiveIntervalMs)) == 500 && liveIntervalMs(parseControl("fast", kMaxLiveIntervalMs)) == 500);
}

// The per-process switch (debug.go.yield.proc / debug.go.yield.notproc).
static void processes() {
    const char *gpu = "org.chromium.chrome:privileged_process0", *compositor = "org.freedesktop.monado.openxr_runtime";
    // no condition: every process, also one whose name is not known
    EXPECT(processVerdict(gpu, nullptr, nullptr) == P_ALLOWED);
    EXPECT(processVerdict(gpu, "", "") == P_ALLOWED);
    EXPECT(processVerdict("", "", nullptr) == P_ALLOWED);
    EXPECT(processVerdict(nullptr, nullptr, "") == P_ALLOWED);
    // proc: only where the name contains the text
    EXPECT(processVerdict(gpu, "chrome", nullptr) == P_ALLOWED);
    EXPECT(processVerdict(gpu, "privileged_process", "") == P_ALLOWED);
    EXPECT(processVerdict(gpu, gpu, nullptr) == P_ALLOWED);
    EXPECT(processVerdict(compositor, "chrome", nullptr) == P_NOT_NAMED);
    EXPECT(processVerdict(gpu, "Chrome", nullptr) == P_NOT_NAMED);                 // the case matters
    EXPECT(processVerdict("org.chromium.chrom", "chrome", nullptr) == P_NOT_NAMED);
    EXPECT(processVerdict(gpu, "org.chromium.chrome:privileged_process01", nullptr) == P_NOT_NAMED);   // longer than the name
    // notproc: not where the name contains the text
    EXPECT(processVerdict(compositor, nullptr, "monado") == P_EXCLUDED);
    EXPECT(processVerdict(gpu, "", "monado") == P_ALLOWED);
    // both: a process has to pass both, and the exclusion is reported first
    EXPECT(processVerdict(gpu, "chrome", "monado") == P_ALLOWED);
    EXPECT(processVerdict(gpu, "chrome", "privileged") == P_EXCLUDED);
    EXPECT(processVerdict(compositor, "chrome", "monado") == P_EXCLUDED);
    EXPECT(processVerdict("com.example", "chrome", "monado") == P_NOT_NAMED);
    // a name that could not be read passes no condition
    EXPECT(processVerdict("", "chrome", nullptr) == P_NAME_UNKNOWN);
    EXPECT(processVerdict(nullptr, "chrome", nullptr) == P_NAME_UNKNOWN);
    EXPECT(processVerdict("", nullptr, "monado") == P_NAME_UNKNOWN);

    // the name is the first string of /proc/self/cmdline
    char name[16];
    const char cmdline[] = "app_process\0-Xzygote\0/system/bin";
    firstString(cmdline, sizeof cmdline - 1, name, sizeof name);
    EXPECT(!strcmp(name, "app_process"));
    firstString("com.example.app", 15, name, sizeof name);          // not terminated in the file
    EXPECT(!strcmp(name, "com.example.app"));
    firstString("a.name.longer.than.the.buffer", 29, name, sizeof name);
    EXPECT(!strcmp(name, "a.name.longer.t"));
    firstString("abc", 0, name, sizeof name);
    EXPECT(name[0] == 0);
    firstString(nullptr, 5, name, sizeof name);
    EXPECT(name[0] == 0);
}

static void rects() {
    VkRect2D a{{0, 0}, {1024, 1024}}, b{{100, 200}, {2000, 300}}, out{};
    EXPECT(intersect(a, b, &out) && out.offset.x == 100 && out.offset.y == 200 && out.extent.width == 924 && out.extent.height == 300);
    VkRect2D far{{2000, 0}, {10, 10}}, touch{{1024, 0}, {10, 10}}, huge{{0, 0}, {0xffffffffu, 0xffffffffu}};
    EXPECT(!intersect(a, far, &out));
    EXPECT(!intersect(a, touch, &out));
    EXPECT(intersect(a, huge, &out) && sameRect(out, a));
    VkRect2D empty{{5, 5}, {0, 7}};
    EXPECT(!intersect(a, empty, &out));

    // Strips cover every row exactly once, in order, for sizes that do and do not divide.
    for (uint32_t h : {32u, 33u, 127u, 1024u, 1100u, 2047u})
        for (uint32_t k : {2u, 3u, 7u, 8u, 32u, 64u}) {
            VkRect2D r{{7, 11}, {640, h}};
            uint32_t n = stripCount(r, k);
            EXPECT(n <= k);
            if (n < 2) continue;
            int64_t y = r.offset.y;
            bool ok = true;
            for (uint32_t i = 0; i < n; ++i) {
                VkRect2D s = stripOf(r, i, n);
                ok = ok && s.offset.x == 7 && s.extent.width == 640 && s.offset.y == y && s.extent.height >= kMinStripRows;
                y += s.extent.height;
            }
            EXPECT(ok && y == int64_t(r.offset.y) + h);
        }
    EXPECT(stripCount(VkRect2D{{0, 0}, {512, 31}}, 8) == 1);    // too short to cut
    EXPECT(stripCount(VkRect2D{{0, 0}, {512, 64}}, 8) == 4);    // cut into fewer
    EXPECT(stripCount(VkRect2D{{0, 0}, {512, 1024}}, 8) == 8);
    // The same strips as gpuchunk's shape "strips", which the headset measured.
    VkRect2D s3 = stripOf(VkRect2D{{0, 0}, {1024, 1024}}, 3, 8);
    EXPECT(s3.offset.y == 384 && s3.extent.height == 128);
}

static void queries() {
    QueryCursor q;
    uint32_t first = 99;
    EXPECT(!q.take(1, &first));           // no pool
    q.cap = 5;
    EXPECT(q.take(2, &first) && first == 0);
    EXPECT(q.take(2, &first) && first == 2);
    EXPECT(q.has(1) && !q.has(2));
    EXPECT(!q.take(2, &first) && first == 2);   // two views do not fit in one query
    EXPECT(q.take(1, &first) && first == 4);
    EXPECT(!q.take(1, &first));
    EXPECT(grownCapacity(0) == kQueriesFirst && grownCapacity(64) == 256 && grownCapacity(1024) == 4096 && grownCapacity(4096) == 4096);
    EXPECT(grownCapacity(2000) == 4096);
    // a command buffer allocated after some recording of the device ran out starts larger, within a bound
    EXPECT(freshCapacity(0) == kQueriesFirst && freshCapacity(64) == 64 && freshCapacity(256) == 256);
    EXPECT(freshCapacity(1024) == kQueriesFreshMax && freshCapacity(4096) == kQueriesFreshMax);
}

// Which draws are looked at, and how many strips one subpass may be given.
static void budget() {
    EXPECT(splitCandidate(3, 1) && splitCandidate(4, 1) && splitCandidate(6, 1));
    EXPECT(!splitCandidate(2, 1) && !splitCandidate(7, 1) && !splitCandidate(36, 1));
    EXPECT(!splitCandidate(6, 0) && !splitCandidate(6, 2) && !splitCandidate(3, 200));   // instanced draws are not full-screen passes
    for (uint32_t budget : {1u, 8u, 32u, 64u, 4096u})                   // the first cut of a subpass, whatever K and the budget
        EXPECT(withinStripBudget(0, 8, budget) && withinStripBudget(0, 64, budget));
    EXPECT(withinStripBudget(8, 8, 32) && withinStripBudget(24, 8, 32));
    EXPECT(!withinStripBudget(32, 8, 32) && !withinStripBudget(32, 2, 32));
    EXPECT(!withinStripBudget(24, 16, 32) && !withinStripBudget(64, 64, 32));
    EXPECT(withinStripBudget(32, 32, 64) && withinStripBudget(56, 8, 64) && !withinStripBudget(64, 2, 64) && !withinStripBudget(57, 8, 64));
    EXPECT(!withinStripBudget(8, 8, 1) && !withinStripBudget(2, 2, 3) && withinStripBudget(2, 2, 4));
    EXPECT(withinStripBudget(4032, 64, 4096) && !withinStripBudget(4033, 64, 4096));
    auto cutsOf = [](int candidates, uint32_t k, uint32_t budget, uint32_t *given) {
        uint32_t strips = 0, cuts = 0;
        for (int i = 0; i < candidates; ++i)
            if (withinStripBudget(strips, k, budget)) { strips += k; ++cuts; }
        *given = strips;
        return cuts;
    };
    uint32_t strips = 0;
    EXPECT(cutsOf(40, 8, 32, &strips) == 4 && strips == 32);            // forty candidates, K=8, budget 32: four are cut
    EXPECT(cutsOf(40, 8, defaultBudget(8), &strips) == 4 && strips == 32);   // the default budget at K=8: the same four
    EXPECT(cutsOf(40, 8, 64, &strips) == 8 && strips == 64);            // a budget of 64: eight
    EXPECT(cutsOf(40, 64, 32, &strips) == 1 && strips == 64);           // the first cut is made though it is over the budget
    // a pass that draws the two eyes as two full-screen draws: both are cut by default at every K, and no third draw
    // above K=16; with a budget of 32 the second is refused at K=32
    for (uint32_t k = 2; k <= kMaxSplit; ++k) {
        EXPECT(cutsOf(2, k, defaultBudget(k), &strips) == 2 && strips == 2 * k);
        EXPECT(cutsOf(40, k, defaultBudget(k), &strips) == (k <= 16 ? 32 / k : 2u));
    }
    EXPECT(cutsOf(2, 32, 32, &strips) == 1 && strips == 32);
    EXPECT(cutsOf(2, 64, 64, &strips) == 1);
    EXPECT(cutsOf(2, 64, 128, &strips) == 2);
    EXPECT(cutsOf(40, 8, 1, &strips) == 1 && cutsOf(40, 8, 4096, &strips) == 40);
}

static void passes() {
    VkAttachmentReference colour{0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL}, unused{VK_ATTACHMENT_UNUSED, VK_IMAGE_LAYOUT_UNDEFINED};
    VkAttachmentReference depth{1, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL};
    VkSubpassDescription sp[3]{};
    sp[0].colorAttachmentCount = 1; sp[0].pColorAttachments = &colour;
    sp[1].colorAttachmentCount = 1; sp[1].pColorAttachments = &unused; sp[1].pDepthStencilAttachment = &depth;
    sp[2].pDepthStencilAttachment = &unused;
    VkRenderPassCreateInfo ci{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
    ci.subpassCount = 3; ci.pSubpasses = sp;
    PassInfo plain = passInfo(ci);
    EXPECT(plain.subpasses.size() == 3 && plain.views(0) == 1 && plain.views(2) == 1 && plain.views(7) == 1);
    EXPECT(plain.subpasses[0].colour && !plain.subpasses[0].depth);
    EXPECT(!plain.subpasses[1].colour && plain.subpasses[1].depth);
    EXPECT(!plain.subpasses[2].colour && !plain.subpasses[2].depth);

    uint32_t masks[3] = {0x3, 0x0, 0x15};
    VkRenderPassMultiviewCreateInfo mv{VK_STRUCTURE_TYPE_RENDER_PASS_MULTIVIEW_CREATE_INFO};
    mv.subpassCount = 3; mv.pViewMasks = masks;
    VkPhysicalDeviceFeatures2 other{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};   // something else on the chain
    other.pNext = &mv;
    ci.pNext = &other;
    PassInfo multi = passInfo(ci);
    EXPECT(multi.views(0) == 2 && multi.views(1) == 1 && multi.views(2) == 3);

    VkAttachmentReference2 colour2{VK_STRUCTURE_TYPE_ATTACHMENT_REFERENCE_2}; colour2.attachment = 0;
    VkSubpassDescription2 sp2{VK_STRUCTURE_TYPE_SUBPASS_DESCRIPTION_2};
    sp2.viewMask = 0x3; sp2.colorAttachmentCount = 1; sp2.pColorAttachments = &colour2;
    VkRenderPassCreateInfo2 ci2{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO_2};
    ci2.subpassCount = 1; ci2.pSubpasses = &sp2;
    PassInfo two = passInfo(ci2);
    EXPECT(two.views(0) == 2 && two.subpasses[0].colour && !two.subpasses[0].depth);
}

static void shaders() {
    EXPECT(!spirvMayWrite(spv_tri_vert, sizeof spv_tri_vert / 4));
    EXPECT(!spirvMayWrite(spv_pat_frag, sizeof spv_pat_frag / 4));
    EXPECT(spirvMayWrite(spv_vsw_vert, sizeof spv_vsw_vert / 4));          // writes a storage buffer
    EXPECT(spirvMayWrite(nullptr, 0));
    EXPECT(spirvMayWrite(spv_tri_vert, 3));                                // shorter than a header
    uint32_t bad[8] = {0x07230203, 0x00010000, 0, 10, 0, 0x00000011, 1, 0};   // an instruction of length 0
    EXPECT(spirvMayWrite(bad, 8));
    uint32_t wrong[5] = {0xdeadbeef, 0, 0, 0, 0};
    EXPECT(spirvMayWrite(wrong, 5));
    EXPECT(spirvMayWrite(spv_tri_vert, 6));                                // its first instruction (two words) runs past the end
    EXPECT(!spirvMayWrite(spv_tri_vert, 7));                               // header and one whole instruction
}

struct Pipe {
    VkPipelineShaderStageCreateInfo stages[3]{};
    VkPipelineViewportStateCreateInfo vp{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
    VkPipelineRasterizationStateCreateInfo rs{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
    VkPipelineColorBlendAttachmentState att[2]{};
    VkPipelineColorBlendStateCreateInfo blend{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
    VkPipelineDepthStencilStateCreateInfo ds{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
    VkDynamicState dynamic[4] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dyn{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
    VkRect2D scissor{{3, 4}, {500, 600}};
    VkViewport viewport{0, 0, 512, 512, 0, 1};
    VkGraphicsPipelineCreateInfo ci{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
    Pipe() {
        stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT; stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT; stages[2].stage = VK_SHADER_STAGE_GEOMETRY_BIT;
        vp.viewportCount = vp.scissorCount = 1; vp.pScissors = &scissor; vp.pViewports = &viewport;
        blend.attachmentCount = 2; blend.pAttachments = att;
        dyn.dynamicStateCount = 2; dyn.pDynamicStates = dynamic;
        ci.stageCount = 2; ci.pStages = stages; ci.pViewportState = &vp; ci.pRasterizationState = &rs; ci.pColorBlendState = &blend;
        ci.pDepthStencilState = &ds; ci.pDynamicState = &dyn; ci.renderPass = (VkRenderPass)(uintptr_t)1;
    }
};
static void pipelines() {
    PassInfo pass;
    pass.subpasses.resize(2);
    pass.subpasses[0].colour = true; pass.subpasses[0].depth = true;   // subpass 1: no attachments at all
    auto verdict = [&](Pipe &p, bool vsKnown = true, bool vsWrites = false) { return analyzePipeline(p.ci, &pass, vsKnown, vsWrites); };
    {
        Pipe p; PipeInfo v = verdict(p);
        EXPECT(v.skip == R_NONE && v.dynScissor && !v.forced);
    }
    {   // static scissor: the layer has to make it dynamic and keep the rectangle
        Pipe p; p.dyn.dynamicStateCount = 1; PipeInfo v = verdict(p);
        EXPECT(v.skip == R_NONE && !v.dynScissor && v.forced && sameRect(v.staticScissor, p.scissor));
        p.ci.pDynamicState = nullptr; v = verdict(p);
        EXPECT(v.skip == R_NONE && v.forced && sameRect(v.staticScissor, p.scissor));
    }
    { Pipe p; p.att[1].blendEnable = VK_TRUE; PipeInfo v = verdict(p); EXPECT(v.skip == R_BLEND && !v.forced); }
    { Pipe p; p.dyn.dynamicStateCount = 1; p.att[0].blendEnable = VK_TRUE; EXPECT(verdict(p).skip == R_BLEND && !verdict(p).forced); }
    { Pipe p; p.blend.logicOpEnable = VK_TRUE; EXPECT(verdict(p).skip == R_BLEND); }
    { Pipe p; p.ds.stencilTestEnable = VK_TRUE; EXPECT(verdict(p).skip == R_STENCIL); }
    { Pipe p; p.ds.depthTestEnable = p.ds.depthWriteEnable = VK_TRUE; EXPECT(verdict(p).skip == R_NONE); }   // each pixel still sees the same order
    { Pipe p; p.rs.rasterizerDiscardEnable = VK_TRUE; p.ci.pViewportState = nullptr; p.ci.pColorBlendState = nullptr; EXPECT(verdict(p).skip == R_DISCARD); }
    { Pipe p; p.vp.viewportCount = p.vp.scissorCount = 2; EXPECT(verdict(p).skip == R_VIEWPORTS); }
    { Pipe p; p.ci.stageCount = 3; EXPECT(verdict(p).skip == R_STAGES); }
    { Pipe p; EXPECT(verdict(p, true, true).skip == R_VSWRITE); }
    { Pipe p; EXPECT(verdict(p, false, false).skip == R_UNUSUAL); }
    { Pipe p; p.ci.renderPass = VK_NULL_HANDLE; EXPECT(verdict(p).skip == R_UNUSUAL); }
    { Pipe p; EXPECT(analyzePipeline(p.ci, nullptr, true, false).skip == R_UNUSUAL); }
    { Pipe p; p.ci.subpass = 9; EXPECT(verdict(p).skip == R_UNUSUAL); }
    { Pipe p; p.ci.flags = 0x800; EXPECT(verdict(p).skip == R_UNUSUAL); }
    { Pipe p; p.dynamic[2] = VkDynamicState(1000267004); p.dyn.dynamicStateCount = 3; EXPECT(verdict(p).skip == R_UNUSUAL); }   // scissor with count
    { Pipe p; VkBaseInStructure lib{VkStructureType(1000290000), nullptr}; p.ci.pNext = &lib; EXPECT(verdict(p).skip == R_UNUSUAL); }
    { Pipe p; VkBaseInStructure dr{VkStructureType(1000044002), nullptr}; p.ci.pNext = &dr; EXPECT(verdict(p).skip == R_UNUSUAL); }
    {   // a subpass without attachments: the blend and depth pointers may be anything and must not be read
        Pipe p; p.ci.subpass = 1;
        p.ci.pColorBlendState = reinterpret_cast<const VkPipelineColorBlendStateCreateInfo *>(uintptr_t(8));
        p.ci.pDepthStencilState = reinterpret_cast<const VkPipelineDepthStencilStateCreateInfo *>(uintptr_t(8));
        EXPECT(verdict(p).skip == R_NONE);
    }
    for (int r = 0; r < R_COUNT; ++r) EXPECT(reasonName(r)[0] != '?');
    EXPECT(!strcmp(reasonName(R_BUDGET), "budget") && !strcmp(reasonName(R_QUERY), "query") && reasonName(R_COUNT)[0] == '?');
}

// What a pipeline bind does to the scissor the layer believes in.
static void binds() {
    Pipe p;
    PassInfo pass;
    pass.subpasses.resize(1);
    pass.subpasses[0].colour = true;
    PipeInfo dynamic = analyzePipeline(p.ci, &pass, true, false);
    p.dyn.dynamicStateCount = 1;                                  // viewport only: the scissor is static
    PipeInfo forced = analyzePipeline(p.ci, &pass, true, false);
    p.att[0].blendEnable = VK_TRUE;
    PipeInfo staticBlend = analyzePipeline(p.ci, &pass, true, false);
    EXPECT(dynamic.dynScissor && forced.forced && staticBlend.skip == R_BLEND && !staticBlend.forced && !staticBlend.dynScissor);
    bool app = true, cur = true;
    scissorAfterBind(dynamic, &app, &cur);
    EXPECT(app && cur);                                           // the application's scissor stays in force
    scissorAfterBind(staticBlend, &app, &cur);
    EXPECT(!app && !cur);                                         // the driver now holds that pipeline's rectangle
    app = cur = true;
    scissorAfterBind(forced, &app, &cur);
    EXPECT(!app && !cur);                                         // static for the application: its dynamic scissor ends here too
    app = cur = true;
    scissorAfterBind(PipeInfo{}, &app, &cur);
    EXPECT(app && !cur);                                          // a pipeline the layer did not see created
}

// Which call reads a live device's values again (LivePoll): one at a time, once per interval.
static void polling() {
    {   // one thread
        LivePoll p;
        p.last.store(1000);                                       // the device was created at 1000
        EXPECT(!p.begin(1000, 500) && !p.begin(1001, 500) && !p.begin(1499, 500));
        EXPECT(p.begin(1500, 500) && p.last.load() == 1500);      // this caller reads
        EXPECT(!p.begin(2100, 500) && p.last.load() == 1500);     // another caller while the first one reads: goes on
        p.end();
        EXPECT(!p.begin(1999, 500));
        // a caller that read the clock before the last reading was made: too soon. The subtraction alone, which is
        // what the layer tested before, wraps and says "due".
        EXPECT(!p.begin(1400, 500) && p.last.load() == 1500);
        EXPECT(uint64_t(1400) - uint64_t(1500) >= 500 && !LivePoll::due(1400, 1500, 500));
        EXPECT(LivePoll::due(2000, 1500, 500) && !LivePoll::due(1999, 1500, 500) && !LivePoll::due(1500, 1500, 500));
        EXPECT(p.begin(2000, 500));
        p.end();
        EXPECT(p.begin(9000, 500) && p.last.load() == 9000);      // a long pause: one reading, not one per interval missed
        p.end();
        EXPECT(!p.begin(9499, 500));
    }
    {   // four threads ask as fast as they can for 300 ms, as queue submits on four queues of one device would.
        // Never two inside at once, and every reading at least one interval after the one before.
        using Clock = std::chrono::steady_clock;
        auto ns = [] { return uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now().time_since_epoch()).count()); };
        const uint64_t interval = 2000000, runFor = 300000000;   // 2 ms, 300 ms
        LivePoll p;
        const uint64_t start = ns();
        p.last.store(start);
        std::atomic<int> inside{0}, together{0};
        std::atomic<uint64_t> asked{0};
        std::vector<uint64_t> readings;                           // written by the one thread that is inside
        std::vector<std::thread> threads;
        for (int k = 0; k < 4; ++k)
            threads.emplace_back([&] {
                for (;;) {
                    uint64_t now = ns();
                    if (now - start > runFor) return;
                    asked.fetch_add(1, std::memory_order_relaxed);
                    if (!p.begin(now, interval)) continue;
                    if (inside.fetch_add(1) != 0) together.fetch_add(1);
                    readings.push_back(now);
                    for (volatile int spin = 0; spin < 2000; spin = spin + 1) {}   // the reading takes a little time
                    inside.fetch_sub(1);
                    p.end();
                }
            });
        for (auto &t : threads) t.join();
        bool spaced = true;
        for (size_t i = 0; i < readings.size(); ++i)
            spaced = spaced && readings[i] - (i ? readings[i - 1] : start) >= interval && (i ? readings[i] > readings[i - 1] : readings[i] > start);
        EXPECT(together.load() == 0);
        EXPECT(spaced);
        EXPECT(readings.size() >= 2 && readings.size() <= runFor / interval + 1);
        printf("polling: 4 threads asked %llu times in 300 ms at an interval of 2 ms: %zu readings, %d times two at once\n",
               (unsigned long long)asked.load(), readings.size(), together.load());
    }
}

int main() {
    controls();
    liveValues();
    polling();
    processes();
    rects();
    queries();
    budget();
    passes();
    shaders();
    pipelines();
    binds();
    printf("logic_test: %d checks, %d failed\n", checked, failed);
    return failed;
}
