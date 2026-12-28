// SPDX-License-Identifier: Apache-2.0
// A steady GPU load of known size whose shape can be changed without changing the work.
//
// The compositor has to get the GPU between pieces of an application's work. This program
// draws the same pixels with the same shader in seven shapes, so a trace taken while it runs
// (gpu-preempt-trace.sh) shows how small a piece the driver and kernel can switch at:
//   one      one render pass, one full-screen draw
//   strips   one render pass, N draws, each scissored to a horizontal strip
//   stamps   strips, with a timestamp query written between the draws
//   counted  strips, each draw inside its own occlusion query
//   passes   N render passes, one strip each, in one command buffer
//   cmdbufs  N command buffers, one strip each, in one vkQueueSubmit
//   submits  N vkQueueSubmit calls, one strip each, issued back to back
// It draws off screen, shows nothing, and reads back one pixel at the end as a check.
//
//   gpuchunk --calibrate 12            find the loop count that makes shape "one" take 12 ms
//   gpuchunk --shape strips --n 8 --iters K --seconds 30 --fps 36
#include "common.h"
#include "shaders/tri_vert.h"
#include "shaders/burn_frag.h"
#include <algorithm>
#include <time.h>
#include <unistd.h>

static double nowMs() { timespec t; clock_gettime(CLOCK_MONOTONIC,&t); return t.tv_sec*1e3+t.tv_nsec/1e6; }
static void sleepUntil(double ms) {
    timespec t; t.tv_sec=(time_t)(ms/1e3); t.tv_nsec=(long)((ms-t.tv_sec*1e3)*1e6);
    clock_nanosleep(CLOCK_MONOTONIC,TIMER_ABSTIME,&t,nullptr);
}
enum Shape { ONE, STRIPS, PASSES, CMDBUFS, SUBMITS, STAMPS, COUNTED };
static const char *shapeNames[]={"one","strips","passes","cmdbufs","submits","stamps","counted"};
const int shapeCount=7;

struct Rig {
    Ctx c; Img target; VkRenderPass pass{}; VkFramebuffer fb{}; VkPipelineLayout layout{}; VkPipeline pipe{};
    uint32_t w=1024,h=1024;
    VkQueryPool stamps{}, counts{};
};
static void setup(Rig &r) {
    initCtx(r.c,false);
    r.target=makeImg(r.c,VK_FORMAT_R8G8B8A8_UNORM,r.w,r.h,VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT|VK_IMAGE_USAGE_TRANSFER_SRC_BIT);
    VkAttachmentDescription a{}; a.format=r.target.fmt; a.samples=VK_SAMPLE_COUNT_1_BIT;
    a.loadOp=VK_ATTACHMENT_LOAD_OP_DONT_CARE; a.storeOp=VK_ATTACHMENT_STORE_OP_STORE;
    a.stencilLoadOp=VK_ATTACHMENT_LOAD_OP_DONT_CARE; a.stencilStoreOp=VK_ATTACHMENT_STORE_OP_DONT_CARE;
    a.initialLayout=a.finalLayout=VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    VkAttachmentReference ref{0,VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
    VkSubpassDescription sp{}; sp.pipelineBindPoint=VK_PIPELINE_BIND_POINT_GRAPHICS; sp.colorAttachmentCount=1; sp.pColorAttachments=&ref;
    VkRenderPassCreateInfo rp{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO}; rp.attachmentCount=1; rp.pAttachments=&a; rp.subpassCount=1; rp.pSubpasses=&sp;
    CHECK(vkCreateRenderPass(r.c.dev,&rp,nullptr,&r.pass));
    VkFramebufferCreateInfo fi{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO}; fi.renderPass=r.pass; fi.attachmentCount=1; fi.pAttachments=&r.target.v;
    fi.width=r.w; fi.height=r.h; fi.layers=1;
    CHECK(vkCreateFramebuffer(r.c.dev,&fi,nullptr,&r.fb));
    VkPushConstantRange pc{VK_SHADER_STAGE_FRAGMENT_BIT,0,4};
    VkPipelineLayoutCreateInfo li{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO}; li.pushConstantRangeCount=1; li.pPushConstantRanges=&pc;
    CHECK(vkCreatePipelineLayout(r.c.dev,&li,nullptr,&r.layout));
    VkPipelineShaderStageCreateInfo st[2]{};
    st[0].sType=st[1].sType=VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO; st[0].pName=st[1].pName="main";
    st[0].stage=VK_SHADER_STAGE_VERTEX_BIT; st[0].module=SHADER(r.c,spv_tri_vert);
    st[1].stage=VK_SHADER_STAGE_FRAGMENT_BIT; st[1].module=SHADER(r.c,spv_burn_frag);
    VkPipelineVertexInputStateCreateInfo vi{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    VkPipelineInputAssemblyStateCreateInfo ia{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO}; ia.topology=VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    VkPipelineViewportStateCreateInfo vp{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO}; vp.viewportCount=1; vp.scissorCount=1;
    VkPipelineRasterizationStateCreateInfo rs{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO}; rs.polygonMode=VK_POLYGON_MODE_FILL; rs.cullMode=VK_CULL_MODE_NONE; rs.lineWidth=1;
    VkPipelineMultisampleStateCreateInfo ms{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO}; ms.rasterizationSamples=VK_SAMPLE_COUNT_1_BIT;
    VkPipelineColorBlendAttachmentState ba{}; ba.colorWriteMask=0xf;
    VkPipelineColorBlendStateCreateInfo bl{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO}; bl.attachmentCount=1; bl.pAttachments=&ba;
    VkDynamicState dyn[]={VK_DYNAMIC_STATE_VIEWPORT,VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo ds{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO}; ds.dynamicStateCount=2; ds.pDynamicStates=dyn;
    VkGraphicsPipelineCreateInfo gi{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO}; gi.stageCount=2; gi.pStages=st; gi.pVertexInputState=&vi;
    gi.pInputAssemblyState=&ia; gi.pViewportState=&vp; gi.pRasterizationState=&rs; gi.pMultisampleState=&ms; gi.pColorBlendState=&bl;
    gi.pDynamicState=&ds; gi.layout=r.layout; gi.renderPass=r.pass;
    CHECK(vkCreateGraphicsPipelines(r.c.dev,VK_NULL_HANDLE,1,&gi,nullptr,&r.pipe));
    VkQueryPoolCreateInfo qi{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO}; qi.queryCount=256;
    qi.queryType=VK_QUERY_TYPE_TIMESTAMP; CHECK(vkCreateQueryPool(r.c.dev,&qi,nullptr,&r.stamps));
    qi.queryType=VK_QUERY_TYPE_OCCLUSION; CHECK(vkCreateQueryPool(r.c.dev,&qi,nullptr,&r.counts));
    VkCommandBuffer cb=beginCmd(r.c);
    barrier(cb,r.target,VK_IMAGE_LAYOUT_UNDEFINED,VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
    CHECK(submitWait(r.c,cb)); vkFreeCommandBuffers(r.c.dev,r.c.pool,1,&cb);
}
static VkRect2D strip(const Rig &r,int i,int n) {
    uint32_t y0=(uint64_t)r.h*i/n, y1=(uint64_t)r.h*(i+1)/n;
    return {{0,(int32_t)y0},{r.w,y1-y0}};
}
static void beginPass(const Rig &r,VkCommandBuffer cb,VkRect2D area,int iters) {
    VkRenderPassBeginInfo bi{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO}; bi.renderPass=r.pass; bi.framebuffer=r.fb; bi.renderArea=area;
    vkCmdBeginRenderPass(cb,&bi,VK_SUBPASS_CONTENTS_INLINE);
    vkCmdBindPipeline(cb,VK_PIPELINE_BIND_POINT_GRAPHICS,r.pipe);
    VkViewport v{0,0,(float)r.w,(float)r.h,0,1}; vkCmdSetViewport(cb,0,1,&v);
    vkCmdPushConstants(cb,r.layout,VK_SHADER_STAGE_FRAGMENT_BIT,0,4,&iters);
}
// One frame of work in the chosen shape. Returns milliseconds from the first submit to the last fence.
static double frame(const Rig &r,Shape s,int n,int iters) {
    const Ctx &c=r.c; std::vector<VkCommandBuffer> cbs;
    VkRect2D full{{0,0},{r.w,r.h}};
    if(s==ONE || s==STRIPS || s==PASSES || s==STAMPS || s==COUNTED) {
        VkCommandBuffer cb=beginCmd(c); cbs.push_back(cb);
        if(s==STAMPS) vkCmdResetQueryPool(cb,r.stamps,0,n);
        if(s==COUNTED) vkCmdResetQueryPool(cb,r.counts,0,n);
        if(s==STAMPS || s==COUNTED) {
            beginPass(r,cb,full,iters);
            for(int i=0;i<n;++i) {
                VkRect2D q=strip(r,i,n); vkCmdSetScissor(cb,0,1,&q);
                if(s==COUNTED) vkCmdBeginQuery(cb,r.counts,i,0);
                vkCmdDraw(cb,3,1,0,0);
                if(s==COUNTED) vkCmdEndQuery(cb,r.counts,i); else vkCmdWriteTimestamp(cb,VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,r.stamps,i);
            }
            vkCmdEndRenderPass(cb);
        }
        if(s==ONE) { beginPass(r,cb,full,iters); vkCmdSetScissor(cb,0,1,&full); vkCmdDraw(cb,3,1,0,0); vkCmdEndRenderPass(cb); }
        if(s==STRIPS) {
            beginPass(r,cb,full,iters);
            for(int i=0;i<n;++i) { VkRect2D q=strip(r,i,n); vkCmdSetScissor(cb,0,1,&q); vkCmdDraw(cb,3,1,0,0); }
            vkCmdEndRenderPass(cb);
        }
        if(s==PASSES) for(int i=0;i<n;++i) {
            VkRect2D q=strip(r,i,n); beginPass(r,cb,q,iters); vkCmdSetScissor(cb,0,1,&q); vkCmdDraw(cb,3,1,0,0); vkCmdEndRenderPass(cb);
        }
    } else for(int i=0;i<n;++i) {
        VkCommandBuffer cb=beginCmd(c); cbs.push_back(cb);
        VkRect2D q=strip(r,i,n); beginPass(r,cb,q,iters); vkCmdSetScissor(cb,0,1,&q); vkCmdDraw(cb,3,1,0,0); vkCmdEndRenderPass(cb);
    }
    for(auto cb:cbs) CHECK(vkEndCommandBuffer(cb));
    VkFenceCreateInfo fi{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO}; VkFence f; CHECK(vkCreateFence(c.dev,&fi,nullptr,&f));
    double t0=nowMs();
    if(s==SUBMITS) {
        for(size_t i=0;i<cbs.size();++i) {
            VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO}; si.commandBufferCount=1; si.pCommandBuffers=&cbs[i];
            CHECK(vkQueueSubmit(c.queue,1,&si,i+1==cbs.size()?f:VK_NULL_HANDLE));
        }
    } else {
        VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO}; si.commandBufferCount=cbs.size(); si.pCommandBuffers=cbs.data();
        CHECK(vkQueueSubmit(c.queue,1,&si,f));
    }
    CHECK(vkWaitForFences(c.dev,1,&f,VK_TRUE,10000000000ull));
    double ms=nowMs()-t0;
    vkDestroyFence(c.dev,f,nullptr);
    vkFreeCommandBuffers(c.dev,c.pool,cbs.size(),cbs.data());
    return ms;
}
static double pct(std::vector<double> v,double p) { std::sort(v.begin(),v.end()); return v[std::min(v.size()-1,(size_t)(p*v.size()))]; }
static uint32_t centrePixel(const Rig &r) {
    const Ctx &c=r.c; Buf b=makeBuf(c,4,VK_BUFFER_USAGE_TRANSFER_DST_BIT);
    VkCommandBuffer cb=beginCmd(c);
    barrier(cb,r.target,VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    VkBufferImageCopy reg{}; reg.imageSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1}; reg.imageOffset={(int32_t)r.w/2,(int32_t)r.h/2,0}; reg.imageExtent={1,1,1};
    vkCmdCopyImageToBuffer(cb,r.target.i,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,b.b,1,&reg);
    CHECK(submitWait(c,cb));
    uint32_t px; memcpy(&px,b.map,4); return px;
}
int main(int argc,char **argv) {
    Rig r; Shape shape=ONE; int n=8, iters=64; double seconds=10, fps=36, calibrate=0;
    for(int i=1;i<argc;++i) {
        std::string a=argv[i]; auto next=[&]{ if(i+1>=argc) fail("%s needs a value",a.c_str()); return argv[++i]; };
        if(a=="--shape") { std::string v=next(); int k=-1; for(int j=0;j<shapeCount;++j) if(v==shapeNames[j]) k=j; if(k<0) fail("unknown shape %s",v.c_str()); shape=(Shape)k; }
        else if(a=="--n") n=atoi(next());
        else if(a=="--iters") iters=atoi(next());
        else if(a=="--seconds") seconds=atof(next());
        else if(a=="--fps") fps=atof(next());
        else if(a=="--calibrate") calibrate=atof(next());
        else if(a=="--size") { if(sscanf(next(),"%ux%u",&r.w,&r.h)!=2) fail("--size WxH"); }
        else fail("unknown argument %s",a.c_str());
    }
    if(n<1 || n>256 || iters<1 || r.w<16 || r.h<16) fail("bad --n, --iters or --size");
    setup(r);
    printf("%s\n",deviceLine(false).c_str());
    printf("pid=%d size=%ux%u\n",(int)getpid(),r.w,r.h);
    if(calibrate>0) {
        // Scale the loop count until one full-screen draw takes the asked time; the cost is close to linear.
        for(int round=0;round<6;++round) {
            std::vector<double> t; for(int k=0;k<12;++k) t.push_back(frame(r,ONE,1,iters));
            double m=pct(t,0.5);
            printf("calibrate round=%d iters=%d one_ms_p50=%.3f\n",round,iters,m);
            if(m>calibrate*0.97 && m<calibrate*1.03) break;
            double next=iters*calibrate/std::max(m,0.05); iters=(int)std::min(4.0e6,std::max(1.0,next));
        }
        printf("calibrated target_ms=%.2f iters=%d\n",calibrate,iters);
        return 0;
    }
    double period=fps>0?1000.0/fps:0, start=nowMs(), due=start; std::vector<double> t; int late=0;
    while(nowMs()-start<seconds*1e3) {
        if(period>0) { if(nowMs()>due+period) { ++late; due=nowMs(); } else sleepUntil(due); due+=period; }
        t.push_back(frame(r,shape,n,iters));
    }
    double wall=(nowMs()-start)/1e3;
    printf("result shape=%s n=%d iters=%d fps_asked=%.2f frames=%zu seconds=%.2f fps_got=%.2f late=%d "
           "frame_ms_p50=%.3f p95=%.3f p99=%.3f max=%.3f centre=%08x\n",
           shapeNames[shape],shape==ONE?1:n,iters,fps,t.size(),wall,t.size()/wall,late,
           pct(t,0.5),pct(t,0.95),pct(t,0.99),pct(t,1.0),centrePixel(r));
    return 0;
}
