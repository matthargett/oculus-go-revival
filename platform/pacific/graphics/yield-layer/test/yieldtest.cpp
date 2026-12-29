// SPDX-License-Identifier: Apache-2.0
// Frames that exercise each rule of VK_LAYER_GOREVIVAL_yield, drawn off screen.
//
// The program knows nothing of the layer. Run it once without and once with the layer: on a
// driver that draws (lavapipe on a PC) the hash of the final image must be the same, which shows
// the layer changed no pixel; on the off-device rig, which draws nothing, the command stream and
// the trace of test/chainvk.cpp show what the driver was given.
//
//   yieldtest --case NAME [--n N] [--frames F] [--size WxH] [--iters I]
//     one        one render pass, one full-screen draw, application sets viewport and scissor
//     strips     one render pass, N draws, each scissored to a strip (as gpuchunk's "strips")
//     static     one full-screen draw with a pipeline whose viewport and scissor are static
//     mixed      static and dynamic scissor pipelines in turn, with different scissors
//     blended    an opaque full-screen draw, then an additive full-screen draw over it
//     multiview  one render pass with two views, N scissored draws (N=1: one draw)
//     secondary  the draw is recorded in a secondary command buffer
//     indexed    strips, drawn with vkCmdDrawIndexed
//     twopass    two render passes of N strips each in one command buffer
//     reuse      strips, in one command buffer that is recorded again every frame
//     query      one full-screen draw inside an occlusion query
//     threads    four threads, each with its own command pool, record strips at the same time; submits take turns
//     clobber    an indexed draw with a static opaque pipeline, a draw with a static blended pipeline whose scissor is
//                the lower half, then the first pipeline and its indexed draw again (the layer makes only the first
//                pipeline's scissor dynamic, so the second bind overwrites what the layer last set)
//     clobbersec the same three draws recorded in a secondary command buffer
//     many       N full-screen draws in one render pass of a command buffer that is recorded again every frame
//   --atexit     tear Vulkan down from an atexit handler registered before the first Vulkan call, after main returned
#include "common.h"
#include "shaders/tri_vert.h"
#include "shaders/pat_frag.h"
#include <algorithm>
#include <mutex>
#include <thread>

struct Push { int32_t iters; float tint; };
// As common.h's submitWait, but the fence is destroyed, so the validation layers end with nothing to report.
static std::mutex g_queue;      // a queue is used by one thread at a time
static void run(const Ctx &c,VkCommandBuffer cb) {
    CHECK(vkEndCommandBuffer(cb));
    std::lock_guard<std::mutex> turn(g_queue);
    VkFenceCreateInfo fi{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO}; VkFence f; CHECK(vkCreateFence(c.dev,&fi,nullptr,&f));
    VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO}; si.commandBufferCount=1; si.pCommandBuffers=&cb;
    CHECK(vkQueueSubmit(c.queue,1,&si,f));
    CHECK(vkWaitForFences(c.dev,1,&f,VK_TRUE,60000000000ull));
    vkDestroyFence(c.dev,f,nullptr);
}
struct T {
    Ctx c; Img target; uint32_t w=512,h=512,layers=1; int iters=2;
    VkRenderPass pass{}; VkFramebuffer fb{}; VkPipelineLayout layout{};
    VkPipeline dyn{}, stat{}, statLow{}, blend{}, statBlendLow{};
    VkQueryPool counts{}; Buf index;
};

static void initDevice(Ctx &c,bool multiview) {
    VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO}; app.apiVersion=VK_API_VERSION_1_1; app.pApplicationName="yieldtest";
    VkInstanceCreateInfo ici{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO}; ici.pApplicationInfo=&app;
    CHECK(vkCreateInstance(&ici,nullptr,&c.inst));
    uint32_t n=0; vkEnumeratePhysicalDevices(c.inst,&n,nullptr);
    if(!n) fail("no physical device");
    std::vector<VkPhysicalDevice> g(n); vkEnumeratePhysicalDevices(c.inst,&n,g.data());
    const char *pick=getenv("VKT_DEVICE"); uint32_t idx=pick?atoi(pick):0; if(idx>=n) idx=0;
    c.gpu=g[idx];
    vkGetPhysicalDeviceProperties(c.gpu,&c.props);
    vkGetPhysicalDeviceMemoryProperties(c.gpu,&c.mem);
    vkGetPhysicalDeviceFeatures(c.gpu,&c.have);
    uint32_t qn=0; vkGetPhysicalDeviceQueueFamilyProperties(c.gpu,&qn,nullptr);
    std::vector<VkQueueFamilyProperties> q(qn); vkGetPhysicalDeviceQueueFamilyProperties(c.gpu,&qn,q.data());
    c.family=~0u;
    for(uint32_t i=0;i<qn;++i) if(q[i].queueFlags&VK_QUEUE_GRAPHICS_BIT) { c.family=i; break; }
    if(c.family==~0u) fail("no graphics queue");
    printf("device \"%s\" api %u.%u.%u timestampValidBits=%u\n",c.props.deviceName,VK_VERSION_MAJOR(c.props.apiVersion),
           VK_VERSION_MINOR(c.props.apiVersion),VK_VERSION_PATCH(c.props.apiVersion),q[c.family].timestampValidBits);
    VkPhysicalDeviceMultiviewFeatures mv{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MULTIVIEW_FEATURES};
    if(multiview) {
        VkPhysicalDeviceFeatures2 f2{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2}; f2.pNext=&mv;
        vkGetPhysicalDeviceFeatures2(c.gpu,&f2);
        if(!mv.multiview) fail("the driver has no multiview");
        mv.multiviewGeometryShader=mv.multiviewTessellationShader=VK_FALSE;
    }
    float pr=1; VkDeviceQueueCreateInfo qi{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO}; qi.queueFamilyIndex=c.family; qi.queueCount=1; qi.pQueuePriorities=&pr;
    VkPhysicalDeviceFeatures f{}; f.occlusionQueryPrecise=VK_FALSE;
    VkDeviceCreateInfo di{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO}; di.queueCreateInfoCount=1; di.pQueueCreateInfos=&qi; di.pEnabledFeatures=&f;
    if(multiview) di.pNext=&mv;
    CHECK(vkCreateDevice(c.gpu,&di,nullptr,&c.dev));
    vkGetDeviceQueue(c.dev,c.family,0,&c.queue);
    VkCommandPoolCreateInfo pi{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO}; pi.queueFamilyIndex=c.family; pi.flags=VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    CHECK(vkCreateCommandPool(c.dev,&pi,nullptr,&c.pool));
}

// scissor: null for a dynamic viewport and scissor, else the static scissor (the viewport is then static and full).
static VkPipeline makePipe(const T &t,const VkRect2D *scissor,bool additive) {
    VkPipelineShaderStageCreateInfo st[2]{};
    st[0].sType=st[1].sType=VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO; st[0].pName=st[1].pName="main";
    st[0].stage=VK_SHADER_STAGE_VERTEX_BIT; st[0].module=SHADER(t.c,spv_tri_vert);
    st[1].stage=VK_SHADER_STAGE_FRAGMENT_BIT; st[1].module=SHADER(t.c,spv_pat_frag);
    VkPipelineVertexInputStateCreateInfo vi{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    VkPipelineInputAssemblyStateCreateInfo ia{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO}; ia.topology=VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    VkViewport view{0,0,(float)t.w,(float)t.h,0,1};
    VkPipelineViewportStateCreateInfo vp{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO}; vp.viewportCount=1; vp.scissorCount=1;
    if(scissor) { vp.pViewports=&view; vp.pScissors=scissor; }
    VkPipelineRasterizationStateCreateInfo rs{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO}; rs.polygonMode=VK_POLYGON_MODE_FILL; rs.cullMode=VK_CULL_MODE_NONE; rs.lineWidth=1;
    VkPipelineMultisampleStateCreateInfo ms{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO}; ms.rasterizationSamples=VK_SAMPLE_COUNT_1_BIT;
    VkPipelineColorBlendAttachmentState ba{}; ba.colorWriteMask=0xf;
    if(additive) { ba.blendEnable=VK_TRUE; ba.srcColorBlendFactor=ba.dstColorBlendFactor=ba.srcAlphaBlendFactor=ba.dstAlphaBlendFactor=VK_BLEND_FACTOR_ONE; ba.colorBlendOp=ba.alphaBlendOp=VK_BLEND_OP_ADD; }
    VkPipelineColorBlendStateCreateInfo bl{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO}; bl.attachmentCount=1; bl.pAttachments=&ba;
    VkDynamicState dyn[]={VK_DYNAMIC_STATE_VIEWPORT,VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo ds{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO}; ds.dynamicStateCount=2; ds.pDynamicStates=dyn;
    VkGraphicsPipelineCreateInfo gi{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO}; gi.stageCount=2; gi.pStages=st; gi.pVertexInputState=&vi;
    gi.pInputAssemblyState=&ia; gi.pViewportState=&vp; gi.pRasterizationState=&rs; gi.pMultisampleState=&ms; gi.pColorBlendState=&bl;
    if(!scissor) gi.pDynamicState=&ds;
    gi.layout=t.layout; gi.renderPass=t.pass;
    VkPipeline p; CHECK(vkCreateGraphicsPipelines(t.c.dev,VK_NULL_HANDLE,1,&gi,nullptr,&p));
    vkDestroyShaderModule(t.c.dev,st[0].module,nullptr); vkDestroyShaderModule(t.c.dev,st[1].module,nullptr);
    return p;
}
static void setup(T &t,bool multiview) {
    initDevice(t.c,multiview);
    t.layers=multiview?2:1;
    t.target=makeImg(t.c,VK_FORMAT_R8G8B8A8_UNORM,t.w,t.h,VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT|VK_IMAGE_USAGE_TRANSFER_SRC_BIT,1,t.layers);
    VkAttachmentDescription a{}; a.format=t.target.fmt; a.samples=VK_SAMPLE_COUNT_1_BIT;
    a.loadOp=VK_ATTACHMENT_LOAD_OP_CLEAR; a.storeOp=VK_ATTACHMENT_STORE_OP_STORE;
    a.stencilLoadOp=VK_ATTACHMENT_LOAD_OP_DONT_CARE; a.stencilStoreOp=VK_ATTACHMENT_STORE_OP_DONT_CARE;
    a.initialLayout=a.finalLayout=VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    VkAttachmentReference ref{0,VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
    VkSubpassDescription sp{}; sp.pipelineBindPoint=VK_PIPELINE_BIND_POINT_GRAPHICS; sp.colorAttachmentCount=1; sp.pColorAttachments=&ref;
    VkRenderPassCreateInfo rp{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO}; rp.attachmentCount=1; rp.pAttachments=&a; rp.subpassCount=1; rp.pSubpasses=&sp;
    uint32_t mask=3; VkRenderPassMultiviewCreateInfo mv{VK_STRUCTURE_TYPE_RENDER_PASS_MULTIVIEW_CREATE_INFO}; mv.subpassCount=1; mv.pViewMasks=&mask;
    mv.correlationMaskCount=1; mv.pCorrelationMasks=&mask;
    if(multiview) rp.pNext=&mv;
    CHECK(vkCreateRenderPass(t.c.dev,&rp,nullptr,&t.pass));
    VkFramebufferCreateInfo fi{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO}; fi.renderPass=t.pass; fi.attachmentCount=1; fi.pAttachments=&t.target.v;
    fi.width=t.w; fi.height=t.h; fi.layers=1;
    CHECK(vkCreateFramebuffer(t.c.dev,&fi,nullptr,&t.fb));
    VkPushConstantRange pc{VK_SHADER_STAGE_FRAGMENT_BIT,0,sizeof(Push)};
    VkPipelineLayoutCreateInfo li{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO}; li.pushConstantRangeCount=1; li.pPushConstantRanges=&pc;
    CHECK(vkCreatePipelineLayout(t.c.dev,&li,nullptr,&t.layout));
    VkRect2D full{{0,0},{t.w,t.h}}, low{{0,(int32_t)t.h/2},{t.w,t.h-t.h/2}};
    t.dyn=makePipe(t,nullptr,false); t.stat=makePipe(t,&full,false); t.statLow=makePipe(t,&low,false); t.blend=makePipe(t,nullptr,true);
    t.statBlendLow=makePipe(t,&low,true);
    VkQueryPoolCreateInfo qi{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO}; qi.queryType=VK_QUERY_TYPE_OCCLUSION; qi.queryCount=4;
    CHECK(vkCreateQueryPool(t.c.dev,&qi,nullptr,&t.counts));
    t.index=makeBuf(t.c,8,VK_BUFFER_USAGE_INDEX_BUFFER_BIT);
    const uint16_t tri[3]={0,1,2}; memcpy(t.index.map,tri,sizeof tri);
    VkCommandBuffer cb=beginCmd(t.c);
    barrier(cb,t.target,VK_IMAGE_LAYOUT_UNDEFINED,VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
    run(t.c,cb); vkFreeCommandBuffers(t.c.dev,t.c.pool,1,&cb);
}

static VkRect2D strip(const T &t,int i,int n) {
    uint32_t y0=(uint64_t)t.h*i/n, y1=(uint64_t)t.h*(i+1)/n;
    return {{0,(int32_t)y0},{t.w,y1-y0}};
}
static void beginPass(const T &t,VkCommandBuffer cb,VkSubpassContents contents=VK_SUBPASS_CONTENTS_INLINE) {
    VkClearValue clear{}; clear.color.float32[0]=0.125f; clear.color.float32[3]=0.125f;
    VkRenderPassBeginInfo bi{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO}; bi.renderPass=t.pass; bi.framebuffer=t.fb; bi.renderArea={{0,0},{t.w,t.h}};
    bi.clearValueCount=1; bi.pClearValues=&clear;
    vkCmdBeginRenderPass(cb,&bi,contents);
}
static void push(const T &t,VkCommandBuffer cb,float tint) { Push p{t.iters,tint}; vkCmdPushConstants(cb,t.layout,VK_SHADER_STAGE_FRAGMENT_BIT,0,sizeof p,&p); }
static void bindDynamic(const T &t,VkCommandBuffer cb,VkPipeline p) {
    vkCmdBindPipeline(cb,VK_PIPELINE_BIND_POINT_GRAPHICS,p);
    VkViewport v{0,0,(float)t.w,(float)t.h,0,1}; vkCmdSetViewport(cb,0,1,&v);
}
static void stripsPass(const T &t,VkCommandBuffer cb,int n,bool indexed) {
    beginPass(t,cb); bindDynamic(t,cb,t.dyn); push(t,cb,0);
    if(indexed) vkCmdBindIndexBuffer(cb,t.index.b,0,VK_INDEX_TYPE_UINT16);
    for(int i=0;i<n;++i) {
        VkRect2D q=strip(t,i,n); vkCmdSetScissor(cb,0,1,&q);
        if(indexed) vkCmdDrawIndexed(cb,3,1,0,0,0); else vkCmdDraw(cb,3,1,0,0);
    }
    vkCmdEndRenderPass(cb);
}
// A static opaque pipeline (whole target), a static blended one (lower half), the first again: three draws the layer does not cut.
static void clobberDraws(const T &t,VkCommandBuffer cb) {
    vkCmdBindIndexBuffer(cb,t.index.b,0,VK_INDEX_TYPE_UINT16);
    vkCmdBindPipeline(cb,VK_PIPELINE_BIND_POINT_GRAPHICS,t.stat); push(t,cb,0); vkCmdDrawIndexed(cb,3,1,0,0,0);
    vkCmdBindPipeline(cb,VK_PIPELINE_BIND_POINT_GRAPHICS,t.statBlendLow); push(t,cb,0.3f); vkCmdDraw(cb,3,1,0,0);
    vkCmdBindPipeline(cb,VK_PIPELINE_BIND_POINT_GRAPHICS,t.stat); push(t,cb,0.6f); vkCmdDrawIndexed(cb,3,1,0,0,0);
}
static void beginSecondary(const T &t,VkCommandBuffer sec) {
    VkCommandBufferInheritanceInfo inh{VK_STRUCTURE_TYPE_COMMAND_BUFFER_INHERITANCE_INFO}; inh.renderPass=t.pass; inh.framebuffer=t.fb;
    VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO}; bi.flags=VK_COMMAND_BUFFER_USAGE_RENDER_PASS_CONTINUE_BIT; bi.pInheritanceInfo=&inh;
    CHECK(vkBeginCommandBuffer(sec,&bi));
}
// Record one frame of the case into cb (already begun). sec: a secondary command buffer for "secondary" and "clobbersec".
static void record(const T &t,const std::string &name,VkCommandBuffer cb,VkCommandBuffer sec,int n) {
    VkRect2D full{{0,0},{t.w,t.h}};
    if(name=="one") { beginPass(t,cb); bindDynamic(t,cb,t.dyn); vkCmdSetScissor(cb,0,1,&full); push(t,cb,0); vkCmdDraw(cb,3,1,0,0); vkCmdEndRenderPass(cb); }
    else if(name=="strips" || name=="multiview" || name=="reuse") stripsPass(t,cb,n,false);
    else if(name=="many") {
        beginPass(t,cb); bindDynamic(t,cb,t.dyn); vkCmdSetScissor(cb,0,1,&full);
        for(int i=0;i<n;++i) { push(t,cb,(float)(i%7)/8); vkCmdDraw(cb,3,1,0,0); }
        vkCmdEndRenderPass(cb);
    }
    else if(name=="clobber") { beginPass(t,cb); clobberDraws(t,cb); vkCmdEndRenderPass(cb); }
    else if(name=="clobbersec") {
        beginSecondary(t,sec); clobberDraws(t,sec); CHECK(vkEndCommandBuffer(sec));
        beginPass(t,cb,VK_SUBPASS_CONTENTS_SECONDARY_COMMAND_BUFFERS); vkCmdExecuteCommands(cb,1,&sec); vkCmdEndRenderPass(cb);
    }
    else if(name=="indexed") stripsPass(t,cb,n,true);
    else if(name=="twopass") { stripsPass(t,cb,n,false); stripsPass(t,cb,n,false); }
    else if(name=="static") { beginPass(t,cb); vkCmdBindPipeline(cb,VK_PIPELINE_BIND_POINT_GRAPHICS,t.stat); push(t,cb,0); vkCmdDraw(cb,3,1,0,0); vkCmdEndRenderPass(cb); }
    else if(name=="mixed") {
        VkRect2D left{{0,0},{t.w/2,t.h}}, corner{{(int32_t)t.w/2,0},{t.w-t.w/2,t.h/2}};
        beginPass(t,cb);
        vkCmdBindPipeline(cb,VK_PIPELINE_BIND_POINT_GRAPHICS,t.stat); push(t,cb,0); vkCmdDraw(cb,3,1,0,0);                 // everything
        bindDynamic(t,cb,t.dyn); vkCmdSetScissor(cb,0,1,&left); push(t,cb,0.25f); vkCmdDraw(cb,3,1,0,0);                   // left half
        vkCmdBindPipeline(cb,VK_PIPELINE_BIND_POINT_GRAPHICS,t.statLow); push(t,cb,0.5f); vkCmdDraw(cb,3,1,0,0);          // lower half
        bindDynamic(t,cb,t.dyn); vkCmdSetScissor(cb,0,1,&corner); push(t,cb,0.75f); vkCmdDraw(cb,3,1,0,0);                 // upper right quarter
        vkCmdEndRenderPass(cb);
    }
    else if(name=="blended") {
        beginPass(t,cb); bindDynamic(t,cb,t.dyn); vkCmdSetScissor(cb,0,1,&full); push(t,cb,0); vkCmdDraw(cb,3,1,0,0);
        bindDynamic(t,cb,t.blend); vkCmdSetScissor(cb,0,1,&full); push(t,cb,0.3f); vkCmdDraw(cb,3,1,0,0);
        vkCmdEndRenderPass(cb);
    }
    else if(name=="secondary") {
        beginSecondary(t,sec);
        vkCmdBindPipeline(sec,VK_PIPELINE_BIND_POINT_GRAPHICS,t.stat); push(t,sec,0); vkCmdDraw(sec,3,1,0,0);
        CHECK(vkEndCommandBuffer(sec));
        beginPass(t,cb,VK_SUBPASS_CONTENTS_SECONDARY_COMMAND_BUFFERS); vkCmdExecuteCommands(cb,1,&sec); vkCmdEndRenderPass(cb);
    }
    else if(name=="query") {
        vkCmdResetQueryPool(cb,t.counts,0,4);
        beginPass(t,cb); bindDynamic(t,cb,t.dyn); vkCmdSetScissor(cb,0,1,&full); push(t,cb,0);
        vkCmdBeginQuery(cb,t.counts,0,0); vkCmdDraw(cb,3,1,0,0); vkCmdEndQuery(cb,t.counts,0);
        vkCmdEndRenderPass(cb);
    }
    else fail("unknown case %s",name.c_str());
}
static uint32_t imageHash(const T &t) {
    const Ctx &c=t.c; VkDeviceSize bytes=(VkDeviceSize)t.w*t.h*4*t.layers; Buf b=makeBuf(c,bytes,VK_BUFFER_USAGE_TRANSFER_DST_BIT);
    VkCommandBuffer cb=beginCmd(c);
    barrier(cb,t.target,VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    VkBufferImageCopy reg{}; reg.imageSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,t.layers}; reg.imageExtent={t.w,t.h,1};
    vkCmdCopyImageToBuffer(cb,t.target.i,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,b.b,1,&reg);
    run(c,cb);
    uint32_t hash=2166136261u; const uint8_t *p=static_cast<const uint8_t *>(b.map);
    for(VkDeviceSize i=0;i<bytes;++i) hash=(hash^p[i])*16777619u;
    vkFreeCommandBuffers(c.dev,c.pool,1,&cb); vkDestroyBuffer(c.dev,b.b,nullptr); vkFreeMemory(c.dev,b.m,nullptr);
    return hash;
}
// Tear down in order, so the layer's clean-up paths run and its last log line is printed.
static T g_t; static VkCommandBuffer g_sec;
static void teardown() {
    T &t=g_t; const Ctx &c=t.c;
    if(!c.dev) return;
    CHECK(vkDeviceWaitIdle(c.dev));
    vkFreeCommandBuffers(c.dev,c.pool,1,&g_sec);
    for(VkPipeline p:{t.dyn,t.stat,t.statLow,t.blend,t.statBlendLow}) vkDestroyPipeline(c.dev,p,nullptr);
    vkDestroyQueryPool(c.dev,t.counts,nullptr);
    vkDestroyPipelineLayout(c.dev,t.layout,nullptr); vkDestroyFramebuffer(c.dev,t.fb,nullptr); vkDestroyRenderPass(c.dev,t.pass,nullptr);
    vkDestroyImageView(c.dev,t.target.v,nullptr); vkDestroyImage(c.dev,t.target.i,nullptr); vkFreeMemory(c.dev,t.target.m,nullptr);
    vkDestroyBuffer(c.dev,t.index.b,nullptr); vkFreeMemory(c.dev,t.index.m,nullptr);
    vkDestroyCommandPool(c.dev,c.pool,nullptr);       // "kept" is still allocated: the pool takes it along
    vkDestroyDevice(c.dev,nullptr); vkDestroyInstance(c.inst,nullptr);
    (void)!write(STDOUT_FILENO,"teardown done\n",14);      // not stdio: at exit it may already be closed
}
int main(int argc,char **argv) {
    g_out=STDERR_FILENO;      // common.h's fail() writes its text here
    T &t=g_t; std::string name="one"; int n=8, frames=4; bool atExit=false;
    for(int i=1;i<argc;++i) {
        std::string a=argv[i]; auto next=[&]{ if(i+1>=argc) fail("%s needs a value\n",a.c_str()); return argv[++i]; };
        if(a=="--case") name=next();
        else if(a=="--n") n=atoi(next());
        else if(a=="--frames") frames=atoi(next());
        else if(a=="--iters") t.iters=atoi(next());
        else if(a=="--atexit") atExit=true;
        else if(a=="--size") { if(sscanf(next(),"%ux%u",&t.w,&t.h)!=2) fail("--size WxH\n"); }
        else fail("unknown argument %s\n",a.c_str());
    }
    if(n<1 || n>4096 || frames<1 || t.w<16 || t.h<16) fail("bad --n, --frames or --size\n");
    // Registered before the layer's library is loaded, so this runs after that library's own exit handlers.
    if(atExit) atexit(teardown);
    setup(t,name=="multiview");
    const Ctx &c=t.c;
    VkCommandBufferAllocateInfo ai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO}; ai.commandPool=c.pool; ai.commandBufferCount=1;
    VkCommandBuffer kept{}; VkCommandBuffer &sec=g_sec;
    ai.level=VK_COMMAND_BUFFER_LEVEL_PRIMARY; CHECK(vkAllocateCommandBuffers(c.dev,&ai,&kept));
    ai.level=VK_COMMAND_BUFFER_LEVEL_SECONDARY; CHECK(vkAllocateCommandBuffers(c.dev,&ai,&sec));
    if(name=="threads") {
        std::vector<std::thread> workers;
        for(int k=0;k<4;++k) workers.emplace_back([&,k]{
            VkCommandPoolCreateInfo pi{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO}; pi.queueFamilyIndex=c.family;
            VkCommandPool pool; CHECK(vkCreateCommandPool(c.dev,&pi,nullptr,&pool));
            for(int f=0;f<frames*4;++f) {
                VkCommandBufferAllocateInfo mine{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO}; mine.commandPool=pool; mine.commandBufferCount=1;
                mine.level=VK_COMMAND_BUFFER_LEVEL_PRIMARY;
                VkCommandBuffer cb; CHECK(vkAllocateCommandBuffers(c.dev,&mine,&cb));
                VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO}; CHECK(vkBeginCommandBuffer(cb,&bi));
                record(t,"strips",cb,VK_NULL_HANDLE,n);
                run(c,cb);
                if((f+k)%3==0) vkFreeCommandBuffers(c.dev,pool,1,&cb);       // the others go with their pool
                else if((f+k)%3==1) CHECK(vkResetCommandPool(c.dev,pool,0));
            }
            vkDestroyCommandPool(c.dev,pool,nullptr);
        });
        for(auto &w:workers) w.join();
    }
    else for(int f=0;f<frames;++f) {
        VkCommandBuffer cb=kept;
        if(name=="reuse" || name=="many") { VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO}; CHECK(vkBeginCommandBuffer(cb,&bi)); }
        else cb=beginCmd(c);
        record(t,name,cb,sec,n);
        run(c,cb);
        if(cb!=kept) vkFreeCommandBuffers(c.dev,c.pool,1,&cb);
    }
    uint32_t hash=imageHash(t);
    printf("result case=%s n=%d frames=%d size=%ux%u layers=%u hash=%08x\n",name.c_str(),n,frames,t.w,t.h,t.layers,hash);
    fflush(stdout);
    if(!atExit) teardown();
    return 0;
}
