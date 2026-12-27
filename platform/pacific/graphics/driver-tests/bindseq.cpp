// SPDX-License-Identifier: Apache-2.0
// Descriptor-set bind sequences that are valid Vulkan and that a driver must draw correctly.
// Each case runs in its own process and prints one line: the pixel or value it produced and
// what was expected, or the signal that ended it.
//
//   bindseq            run every case, driver called directly
//   bindseq --shim     run every case through the rebinding shim in bindfix.h
//   bindseq --shim-rebind-only   as --shim, but never binds placeholder sets
//   bindseq --model    also print what the reading of driver 512.384 predicts for each case
//   bindseq --only R1  one case
//   bindseq --loops N  repeat the bind+draw part N times inside one command buffer (default 1)
//   bindseq --cost N   time N draws of the plain case, direct and through the shim
#include "common.h"
#include "bindfix.h"
#include "shaders/tri_vert.h"
#include "shaders/tri_a_vert.h"
#include "shaders/set0_frag.h"
#include "shaders/d_frag.h"
#include "shaders/e_frag.h"
#include "shaders/c_comp.h"
#include <ctime>

static bindfix::Real A;      // what the cases call
static bool g_shim=false;
static int g_loops=1;


// --model: a stand-in for the behaviour predicted from reading driver 512.384, placed beneath
// the shim. It records the prediction for each draw so results on the device can be compared
// with it. Prediction: at draw or dispatch the driver walks the set indices of the pipeline
// layout named by the most recent bind or push call (either bind point), pairing each set still
// bound at an index with that layout's table for the index.
//   null_table(i)   a bound set with descriptors meets a layout whose set i has none
//   short_table(i)  the bound set has more descriptors than the layout's set i
//   unflushed(i)    the bound pipeline's layout has a set i the named layout does not reach
namespace model {
static bindfix::Real next;
static std::unordered_map<VkDescriptorSetLayout,uint32_t> dslCount;
static std::unordered_map<VkPipelineLayout,std::vector<uint32_t>> layouts;
static std::unordered_map<VkDescriptorSet,uint32_t> setCount;
static std::unordered_map<VkPipeline,VkPipelineLayout> pipeLayout;
static VkPipelineLayout last; static VkDescriptorSet bound[2][8]; static VkPipeline pipe[2];
static std::string verdict="ok";
static void check(int bp) {
    auto it=layouts.find(last); if(it==layouts.end()) return;
    auto &L=it->second; std::string v;
    for(uint32_t i=0;i<L.size()&&i<8;++i) {
        auto s=bound[bp][i]; if(!s) continue;
        uint32_t n=setCount[s];
        if(n && !L[i]) v+=fmt("null_table(%u)",i); else if(n>L[i]) v+=fmt("short_table(%u)",i);
    }
    auto pl=layouts.find(pipeLayout[pipe[bp]]);
    if(pl!=layouts.end()) for(uint32_t i=L.size();i<pl->second.size();++i) if(pl->second[i]) v+=fmt("unflushed(%u)",i);
    if(!v.empty() && verdict=="ok") verdict=v;
}
static VKAPI_ATTR VkResult VKAPI_CALL CreateDescriptorSetLayout(VkDevice d,const VkDescriptorSetLayoutCreateInfo *ci,const VkAllocationCallbacks *a,VkDescriptorSetLayout *o) {
    VkResult r=next.CreateDescriptorSetLayout(d,ci,a,o); uint32_t n=0; for(uint32_t i=0;i<ci->bindingCount;++i) n+=ci->pBindings[i].descriptorCount; dslCount[*o]=n; return r; }
static VKAPI_ATTR VkResult VKAPI_CALL CreatePipelineLayout(VkDevice d,const VkPipelineLayoutCreateInfo *ci,const VkAllocationCallbacks *a,VkPipelineLayout *o) {
    VkResult r=next.CreatePipelineLayout(d,ci,a,o); auto &v=layouts[*o]; for(uint32_t i=0;i<ci->setLayoutCount;++i) v.push_back(dslCount[ci->pSetLayouts[i]]); return r; }
static VKAPI_ATTR VkResult VKAPI_CALL AllocateDescriptorSets(VkDevice d,const VkDescriptorSetAllocateInfo *ai,VkDescriptorSet *o) {
    VkResult r=next.AllocateDescriptorSets(d,ai,o); for(uint32_t i=0;i<ai->descriptorSetCount;++i) setCount[o[i]]=dslCount[ai->pSetLayouts[i]]; return r; }
static VKAPI_ATTR VkResult VKAPI_CALL CreateGraphicsPipelines(VkDevice d,VkPipelineCache c,uint32_t n,const VkGraphicsPipelineCreateInfo *ci,const VkAllocationCallbacks *a,VkPipeline *o) {
    VkResult r=next.CreateGraphicsPipelines(d,c,n,ci,a,o); for(uint32_t i=0;i<n;++i) pipeLayout[o[i]]=ci[i].layout; return r; }
static VKAPI_ATTR VkResult VKAPI_CALL CreateComputePipelines(VkDevice d,VkPipelineCache c,uint32_t n,const VkComputePipelineCreateInfo *ci,const VkAllocationCallbacks *a,VkPipeline *o) {
    VkResult r=next.CreateComputePipelines(d,c,n,ci,a,o); for(uint32_t i=0;i<n;++i) pipeLayout[o[i]]=ci[i].layout; return r; }
static VKAPI_ATTR void VKAPI_CALL CmdBindPipeline(VkCommandBuffer cb,VkPipelineBindPoint bp,VkPipeline p) { pipe[bp==VK_PIPELINE_BIND_POINT_COMPUTE]=p; next.CmdBindPipeline(cb,bp,p); }
static VKAPI_ATTR void VKAPI_CALL CmdBindDescriptorSets(VkCommandBuffer cb,VkPipelineBindPoint bp,VkPipelineLayout l,uint32_t first,uint32_t n,const VkDescriptorSet *s,uint32_t oc,const uint32_t *o) {
    last=l; for(uint32_t i=0;i<n&&first+i<8;++i) bound[bp==VK_PIPELINE_BIND_POINT_COMPUTE][first+i]=s[i]; next.CmdBindDescriptorSets(cb,bp,l,first,n,s,oc,o); }
static VKAPI_ATTR void VKAPI_CALL CmdPushDescriptorSetKHR(VkCommandBuffer cb,VkPipelineBindPoint bp,VkPipelineLayout l,uint32_t set,uint32_t n,const VkWriteDescriptorSet *w) {
    last=l; if(set<8) bound[bp==VK_PIPELINE_BIND_POINT_COMPUTE][set]=VK_NULL_HANDLE; next.CmdPushDescriptorSetKHR(cb,bp,l,set,n,w); }
static VKAPI_ATTR void VKAPI_CALL CmdDrawIndexed(VkCommandBuffer cb,uint32_t a,uint32_t b,uint32_t c,int32_t d,uint32_t e) { check(0); next.CmdDrawIndexed(cb,a,b,c,d,e); }
static VKAPI_ATTR void VKAPI_CALL CmdDispatch(VkCommandBuffer cb,uint32_t a,uint32_t b,uint32_t c) { check(1); next.CmdDispatch(cb,a,b,c); }
static void install(bindfix::Real &r) {
    next=r;
    r.CreateDescriptorSetLayout=CreateDescriptorSetLayout; r.CreatePipelineLayout=CreatePipelineLayout; r.AllocateDescriptorSets=AllocateDescriptorSets;
    r.CreateGraphicsPipelines=CreateGraphicsPipelines; r.CreateComputePipelines=CreateComputePipelines; r.CmdBindPipeline=CmdBindPipeline;
    r.CmdBindDescriptorSets=CmdBindDescriptorSets; if(r.CmdPushDescriptorSetKHR) r.CmdPushDescriptorSetKHR=CmdPushDescriptorSetKHR;
    r.CmdDrawIndexed=CmdDrawIndexed; r.CmdDispatch=CmdDispatch;
}
}  // namespace model
static bool g_model=false;

static void bindApi(const Ctx &c) {
    bindfix::Real r{};
    r.GetPhysicalDeviceMemoryProperties=vkGetPhysicalDeviceMemoryProperties;
    r.CreateDescriptorSetLayout=vkCreateDescriptorSetLayout; r.DestroyDescriptorSetLayout=vkDestroyDescriptorSetLayout;
    r.CreatePipelineLayout=vkCreatePipelineLayout; r.DestroyPipelineLayout=vkDestroyPipelineLayout;
    r.CreateGraphicsPipelines=vkCreateGraphicsPipelines; r.CreateComputePipelines=vkCreateComputePipelines; r.DestroyPipeline=vkDestroyPipeline;
    r.CreateDescriptorPool=vkCreateDescriptorPool; r.DestroyDescriptorPool=vkDestroyDescriptorPool; r.ResetDescriptorPool=vkResetDescriptorPool;
    r.AllocateDescriptorSets=vkAllocateDescriptorSets; r.FreeDescriptorSets=vkFreeDescriptorSets; r.UpdateDescriptorSets=vkUpdateDescriptorSets;
    r.BeginCommandBuffer=vkBeginCommandBuffer; r.ResetCommandBuffer=vkResetCommandBuffer;
    r.CmdBindPipeline=vkCmdBindPipeline; r.CmdBindDescriptorSets=vkCmdBindDescriptorSets;
    r.CmdPushDescriptorSetKHR=c.push?reinterpret_cast<PFN_vkCmdPushDescriptorSetKHR>(vkGetDeviceProcAddr(c.dev,"vkCmdPushDescriptorSetKHR")):nullptr;
    r.CmdExecuteCommands=vkCmdExecuteCommands;
    r.CmdDraw=vkCmdDraw; r.CmdDrawIndexed=vkCmdDrawIndexed; r.CmdDrawIndirect=vkCmdDrawIndirect; r.CmdDrawIndexedIndirect=vkCmdDrawIndexedIndirect;
    r.CmdDispatch=vkCmdDispatch; r.CmdDispatchIndirect=vkCmdDispatchIndirect;
    r.CreateBuffer=vkCreateBuffer; r.GetBufferMemoryRequirements=vkGetBufferMemoryRequirements; r.BindBufferMemory=vkBindBufferMemory; r.CreateBufferView=vkCreateBufferView;
    r.CreateImage=vkCreateImage; r.GetImageMemoryRequirements=vkGetImageMemoryRequirements; r.BindImageMemory=vkBindImageMemory; r.CreateImageView=vkCreateImageView;
    r.CreateSampler=vkCreateSampler; r.AllocateMemory=vkAllocateMemory;
    if(g_model) model::install(r);
    A=r;
    if(!g_shim) return;
    bindfix::init(r,c.gpu,c.dev);
    A.CreateDescriptorSetLayout=bindfix::CreateDescriptorSetLayout; A.DestroyDescriptorSetLayout=bindfix::DestroyDescriptorSetLayout;
    A.CreatePipelineLayout=bindfix::CreatePipelineLayout; A.DestroyPipelineLayout=bindfix::DestroyPipelineLayout;
    A.CreateGraphicsPipelines=bindfix::CreateGraphicsPipelines; A.CreateComputePipelines=bindfix::CreateComputePipelines; A.DestroyPipeline=bindfix::DestroyPipeline;
    A.DestroyDescriptorPool=bindfix::DestroyDescriptorPool; A.ResetDescriptorPool=bindfix::ResetDescriptorPool;
    A.AllocateDescriptorSets=bindfix::AllocateDescriptorSets; A.FreeDescriptorSets=bindfix::FreeDescriptorSets;
    A.BeginCommandBuffer=bindfix::BeginCommandBuffer; A.ResetCommandBuffer=bindfix::ResetCommandBuffer;
    A.CmdBindPipeline=bindfix::CmdBindPipeline; A.CmdBindDescriptorSets=bindfix::CmdBindDescriptorSets;
    if(r.CmdPushDescriptorSetKHR) A.CmdPushDescriptorSetKHR=bindfix::CmdPushDescriptorSetKHR;
    A.CmdExecuteCommands=bindfix::CmdExecuteCommands;
    A.CmdDraw=bindfix::CmdDraw; A.CmdDrawIndexed=bindfix::CmdDrawIndexed; A.CmdDrawIndirect=bindfix::CmdDrawIndirect; A.CmdDrawIndexedIndirect=bindfix::CmdDrawIndexedIndirect;
    A.CmdDispatch=bindfix::CmdDispatch; A.CmdDispatchIndirect=bindfix::CmdDispatchIndirect;
}

using B=VkDescriptorSetLayoutBinding;
static const VkDescriptorType UBO=VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, SSBO=VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, TEX=VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
static const VkShaderStageFlags VS=VK_SHADER_STAGE_VERTEX_BIT, FS=VK_SHADER_STAGE_FRAGMENT_BIT, CS=VK_SHADER_STAGE_COMPUTE_BIT;

struct Scene {
    Ctx c; Img target; VkRenderPass rp{}; VkFramebuffer fb{}; Buf index, readback; VkSampler samp{}; VkDescriptorPool pool{};
    VkShaderModule vs{}, vsA{}, fs0{}, fsD{}, fsE{}, cs{};
    VkCommandBuffer cb{};

    void init() {
        initCtx(c,true); bindApi(c);
        target=makeImg(c,VK_FORMAT_R8G8B8A8_UNORM,64,64,VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT|VK_IMAGE_USAGE_TRANSFER_SRC_BIT);
        VkAttachmentDescription at{}; at.format=target.fmt; at.samples=VK_SAMPLE_COUNT_1_BIT; at.loadOp=VK_ATTACHMENT_LOAD_OP_CLEAR; at.storeOp=VK_ATTACHMENT_STORE_OP_STORE;
        at.stencilLoadOp=VK_ATTACHMENT_LOAD_OP_DONT_CARE; at.stencilStoreOp=VK_ATTACHMENT_STORE_OP_DONT_CARE; at.initialLayout=VK_IMAGE_LAYOUT_UNDEFINED; at.finalLayout=VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
        VkAttachmentReference ref{0,VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
        VkSubpassDescription sp{}; sp.pipelineBindPoint=VK_PIPELINE_BIND_POINT_GRAPHICS; sp.colorAttachmentCount=1; sp.pColorAttachments=&ref;
        VkRenderPassCreateInfo ri{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO}; ri.attachmentCount=1; ri.pAttachments=&at; ri.subpassCount=1; ri.pSubpasses=&sp;
        CHECK(vkCreateRenderPass(c.dev,&ri,nullptr,&rp));
        VkFramebufferCreateInfo fi{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO}; fi.renderPass=rp; fi.attachmentCount=1; fi.pAttachments=&target.v; fi.width=fi.height=64; fi.layers=1;
        CHECK(vkCreateFramebuffer(c.dev,&fi,nullptr,&fb));
        index=makeBuf(c,64,VK_BUFFER_USAGE_INDEX_BUFFER_BIT); uint16_t ix[3]={0,1,2}; memcpy(index.map,ix,sizeof ix);
        readback=makeBuf(c,64*64*4,VK_BUFFER_USAGE_TRANSFER_DST_BIT);
        samp=nearestSampler(c);
        VkDescriptorPoolSize ps[]={{UBO,64},{SSBO,16},{TEX,32}};
        VkDescriptorPoolCreateInfo pi{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO}; pi.maxSets=64; pi.poolSizeCount=3; pi.pPoolSizes=ps;
        CHECK(A.CreateDescriptorPool(c.dev,&pi,nullptr,&pool));
        vs=SHADER(c,spv_tri_vert); vsA=SHADER(c,spv_tri_a_vert); fs0=SHADER(c,spv_set0_frag); fsD=SHADER(c,spv_d_frag); fsE=SHADER(c,spv_e_frag); cs=SHADER(c,spv_c_comp);
    }
    VkDescriptorSetLayout dsl(std::vector<B> b,VkDescriptorSetLayoutCreateFlags flags=0) {
        VkDescriptorSetLayoutCreateInfo ci{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO}; ci.flags=flags; ci.bindingCount=b.size(); ci.pBindings=b.data();
        VkDescriptorSetLayout l; CHECK(A.CreateDescriptorSetLayout(c.dev,&ci,nullptr,&l)); return l;
    }
    VkPipelineLayout layout(std::vector<VkDescriptorSetLayout> s) {
        VkPipelineLayoutCreateInfo ci{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO}; ci.setLayoutCount=s.size(); ci.pSetLayouts=s.data();
        VkPipelineLayout l; CHECK(A.CreatePipelineLayout(c.dev,&ci,nullptr,&l)); return l;
    }
    VkPipeline pipeline(VkPipelineLayout l,VkShaderModule v,VkShaderModule f) {
        VkPipelineShaderStageCreateInfo st[2]{}; st[0].sType=st[1].sType=VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        st[0].stage=VK_SHADER_STAGE_VERTEX_BIT; st[0].module=v; st[0].pName="main"; st[1].stage=VK_SHADER_STAGE_FRAGMENT_BIT; st[1].module=f; st[1].pName="main";
        VkPipelineVertexInputStateCreateInfo vi{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
        VkPipelineInputAssemblyStateCreateInfo ia{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO}; ia.topology=VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
        VkViewport vp{0,0,64,64,0,1}; VkRect2D sc{{0,0},{64,64}};
        VkPipelineViewportStateCreateInfo vps{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO}; vps.viewportCount=1; vps.pViewports=&vp; vps.scissorCount=1; vps.pScissors=&sc;
        VkPipelineRasterizationStateCreateInfo rs{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO}; rs.polygonMode=VK_POLYGON_MODE_FILL; rs.cullMode=VK_CULL_MODE_NONE; rs.lineWidth=1;
        VkPipelineMultisampleStateCreateInfo ms{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO}; ms.rasterizationSamples=VK_SAMPLE_COUNT_1_BIT;
        VkPipelineColorBlendAttachmentState ba{}; ba.colorWriteMask=0xf;
        VkPipelineColorBlendStateCreateInfo bs{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO}; bs.attachmentCount=1; bs.pAttachments=&ba;
        VkGraphicsPipelineCreateInfo ci{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO}; ci.stageCount=2; ci.pStages=st; ci.pVertexInputState=&vi; ci.pInputAssemblyState=&ia;
        ci.pViewportState=&vps; ci.pRasterizationState=&rs; ci.pMultisampleState=&ms; ci.pColorBlendState=&bs; ci.layout=l; ci.renderPass=rp;
        VkPipeline p; CHECK(A.CreateGraphicsPipelines(c.dev,VK_NULL_HANDLE,1,&ci,nullptr,&p)); return p;
    }
    VkPipeline compute(VkPipelineLayout l) {
        VkComputePipelineCreateInfo ci{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO}; ci.stage.sType=VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        ci.stage.stage=VK_SHADER_STAGE_COMPUTE_BIT; ci.stage.module=cs; ci.stage.pName="main"; ci.layout=l;
        VkPipeline p; CHECK(A.CreateComputePipelines(c.dev,VK_NULL_HANDLE,1,&ci,nullptr,&p)); return p;
    }
    VkDescriptorSet set(VkDescriptorSetLayout l) {
        VkDescriptorSetAllocateInfo ai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO}; ai.descriptorPool=pool; ai.descriptorSetCount=1; ai.pSetLayouts=&l;
        VkDescriptorSet s; CHECK(A.AllocateDescriptorSets(c.dev,&ai,&s)); return s;
    }
    Buf color(float r,float g,float b,float a,VkBufferUsageFlags u=VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT) {
        Buf x=makeBuf(c,256,u|VK_BUFFER_USAGE_STORAGE_BUFFER_BIT); float v[4]={r,g,b,a}; memcpy(x.map,v,sizeof v); return x;
    }
    VkWriteDescriptorSet wbuf(VkDescriptorSet s,uint32_t binding,VkDescriptorType t,const Buf &b) {
        auto *bi=new VkDescriptorBufferInfo{b.b,0,16};
        VkWriteDescriptorSet w{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET}; w.dstSet=s; w.dstBinding=binding; w.descriptorCount=1; w.descriptorType=t; w.pBufferInfo=bi; return w;
    }
    void buf(VkDescriptorSet s,uint32_t binding,VkDescriptorType t,const Buf &b) { auto w=wbuf(s,binding,t,b); A.UpdateDescriptorSets(c.dev,1,&w,0,nullptr); }
    // 1x1 texture of one colour, ready to sample.
    Img texel(float r,float g,float b) {
        Img im=makeImg(c,VK_FORMAT_R8G8B8A8_UNORM,1,1,VK_IMAGE_USAGE_SAMPLED_BIT|VK_IMAGE_USAGE_TRANSFER_DST_BIT);
        VkCommandBuffer x=beginCmd(c);
        barrier(x,im,VK_IMAGE_LAYOUT_UNDEFINED,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
        VkClearColorValue cv{{r,g,b,1}}; VkImageSubresourceRange sr{VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
        vkCmdClearColorImage(x,im.i,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,&cv,1,&sr);
        barrier(x,im,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        CHECK(submitWait(c,x));
        return im;
    }
    void tex(VkDescriptorSet s,uint32_t binding,const Img &im) {
        VkDescriptorImageInfo ii{samp,im.v,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        VkWriteDescriptorSet w{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET}; w.dstSet=s; w.dstBinding=binding; w.descriptorCount=1; w.descriptorType=TEX; w.pImageInfo=&ii;
        A.UpdateDescriptorSets(c.dev,1,&w,0,nullptr);
    }
    void begin() {
        VkCommandBufferAllocateInfo ai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO}; ai.commandPool=c.pool; ai.level=VK_COMMAND_BUFFER_LEVEL_PRIMARY; ai.commandBufferCount=1;
        CHECK(vkAllocateCommandBuffers(c.dev,&ai,&cb));
        VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO}; bi.flags=VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        CHECK(A.BeginCommandBuffer(cb,&bi));
    }
    void pass() {
        VkClearValue cv{}; VkRenderPassBeginInfo bi{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO}; bi.renderPass=rp; bi.framebuffer=fb; bi.renderArea={{0,0},{64,64}}; bi.clearValueCount=1; bi.pClearValues=&cv;
        vkCmdBeginRenderPass(cb,&bi,VK_SUBPASS_CONTENTS_INLINE);
        vkCmdBindIndexBuffer(cb,index.b,0,VK_INDEX_TYPE_UINT16);
    }
    void bind(VkPipelineBindPoint bp,VkPipelineLayout l,uint32_t first,std::vector<VkDescriptorSet> s) { A.CmdBindDescriptorSets(cb,bp,l,first,s.size(),s.data(),0,nullptr); }
    void gbind(VkPipelineLayout l,uint32_t first,std::vector<VkDescriptorSet> s) { bind(VK_PIPELINE_BIND_POINT_GRAPHICS,l,first,s); }
    void draw(VkPipeline p) { A.CmdBindPipeline(cb,VK_PIPELINE_BIND_POINT_GRAPHICS,p); A.CmdDrawIndexed(cb,3,1,0,0,0); }
    // End the pass, read the centre pixel, and report it against the expected bytes.
    std::string finishPixel(uint32_t r,uint32_t g,uint32_t b,uint32_t a) {
        vkCmdEndRenderPass(cb);
        VkBufferImageCopy reg{}; reg.imageSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1}; reg.imageExtent={64,64,1};
        vkCmdCopyImageToBuffer(cb,target.i,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,readback.b,1,&reg);
        VkResult res=submitWait(c,cb);
        if(res!=VK_SUCCESS) return fmt("submit_or_wait=%d",(int)res);
        auto *p=static_cast<uint8_t *>(readback.map)+(32*64+32)*4;
        auto near=[](int x,int y){return abs(x-y)<=1;};
        bool ok=near(p[0],r)&&near(p[1],g)&&near(p[2],b)&&near(p[3],a);
        return fmt("%s pixel=%02x%02x%02x%02x expect=%02x%02x%02x%02x%s",ok?"ok":"WRONG",p[0],p[1],p[2],p[3],r,g,b,a,stats().c_str());
    }
    std::string stats() {
        std::string m=g_model?" model="+model::verdict:"";
        if(!g_shim) return m;
        auto s=bindfix::stats();
        return m+fmt(" shim: draws=%llu rebinds=%llu sets_sent=%llu placeholders=%llu app_binds=%llu unfixable=%llu",(unsigned long long)s.draws,(unsigned long long)s.rebinds,
                   (unsigned long long)s.setsSent,(unsigned long long)s.placeholders,(unsigned long long)s.appBinds,(unsigned long long)s.unfixable);
    }
};

// Layouts shared by several cases.
struct Common {
    VkDescriptorSetLayout u0, a1, empty, c1; VkPipelineLayout LA, LB, LC; VkPipeline PA, PB, PC;
    VkDescriptorSet red, green, sa1, sc1; Buf bRed, bGreen, zero;
    void init(Scene &s) {
        u0=s.dsl({B{0,UBO,1,FS,nullptr}});
        a1=s.dsl({B{0,UBO,1,VS,nullptr},B{1,UBO,1,VS,nullptr}});
        empty=s.dsl({});
        c1=s.dsl({B{0,UBO,1,VS,nullptr}});
        LA=s.layout({u0,a1}); LB=s.layout({u0,empty}); LC=s.layout({u0,c1});
        PA=s.pipeline(LA,s.vsA,s.fs0); PB=s.pipeline(LB,s.vs,s.fs0); PC=s.pipeline(LC,s.vs,s.fs0);
        bRed=s.color(1,0,0,1); bGreen=s.color(0,1,0,1); zero=s.color(0,0,0,0);
        red=s.set(u0); s.buf(red,0,UBO,bRed);
        green=s.set(u0); s.buf(green,0,UBO,bGreen);
        sa1=s.set(a1); s.buf(sa1,0,UBO,zero); s.buf(sa1,1,UBO,zero);
        sc1=s.set(c1); s.buf(sc1,0,UBO,zero);
    }
};

struct Case { const char *name; const char *what; std::string (*run)(); };

static std::string R0() {       // baseline: nothing unusual
    Scene s; s.init(); Common k; k.init(s); s.begin(); s.pass();
    for(int i=0;i<g_loops;++i) { s.gbind(k.LB,0,{k.red}); s.draw(k.PB); }
    return s.finishPixel(255,0,0,255);
}
static std::string R1() {       // set 1 bound with A, set 0 with B, draw with a pipeline on B
    Scene s; s.init(); Common k; k.init(s); s.begin(); s.pass();
    for(int i=0;i<g_loops;++i) { s.gbind(k.LA,1,{k.sa1}); s.gbind(k.LB,0,{k.red}); s.draw(k.PB); }
    return s.finishPixel(255,0,0,255);
}
static std::string R1a() {      // same binds in the other order: the last bind names A, the pipeline is on B
    Scene s; s.init(); Common k; k.init(s); s.begin(); s.pass();
    for(int i=0;i<g_loops;++i) { s.gbind(k.LB,0,{k.red}); s.gbind(k.LA,1,{k.sa1}); s.draw(k.PB); }
    return s.finishPixel(255,0,0,255);
}
static std::string R1d() {      // what an engine does: draw with A, then switch pipeline and rebind only set 0
    Scene s; s.init(); Common k; k.init(s); s.begin(); s.pass();
    for(int i=0;i<g_loops;++i) { s.gbind(k.LA,0,{k.green,k.sa1}); s.draw(k.PA); s.gbind(k.LB,0,{k.red}); s.draw(k.PB); }
    return s.finishPixel(255,0,0,255);
}
static std::string R1e() {      // as R1d, then back to A without rebinding set 1 (it was never disturbed)
    Scene s; s.init(); Common k; k.init(s); s.begin(); s.pass();
    for(int i=0;i<g_loops;++i) { s.gbind(k.LA,0,{k.red,k.sa1}); s.draw(k.PA); s.gbind(k.LB,0,{k.red}); s.draw(k.PB); s.gbind(k.LA,0,{k.green}); s.draw(k.PA); }
    return s.finishPixel(0,255,0,255);
}
static std::string R2() {       // set 1 bound with A (two buffers), set 0 with C (set 1 has one buffer), draw on C
    Scene s; s.init(); Common k; k.init(s); s.begin(); s.pass();
    for(int i=0;i<g_loops;++i) { s.gbind(k.LA,1,{k.sa1}); s.gbind(k.LC,0,{k.red}); s.draw(k.PC); }
    return s.finishPixel(255,0,0,255);
}
static std::string R2b() {      // the reverse sizes: set 1 bound with C (one buffer), pipeline on A needs two; set 1 rebound with A before the draw
    Scene s; s.init(); Common k; k.init(s); s.begin(); s.pass();
    for(int i=0;i<g_loops;++i) { s.gbind(k.LC,0,{k.green,k.sc1}); s.draw(k.PC); s.gbind(k.LA,1,{k.sa1}); s.gbind(k.LC,0,{k.red}); s.draw(k.PA); }
    return s.finishPixel(255,0,0,255);
}
static std::string R3() {       // as R1a, then a bind on the compute bind point that names B
    Scene s; s.init(); Common k; k.init(s); s.begin();
    for(int i=0;i<1;++i) s.bind(VK_PIPELINE_BIND_POINT_COMPUTE,k.LA,1,{k.sa1});
    s.pass();
    for(int i=0;i<g_loops;++i) { s.gbind(k.LA,0,{k.red,k.sa1}); s.draw(k.PA); s.gbind(k.LB,0,{k.red}); s.draw(k.PB); }
    return s.finishPixel(255,0,0,255);
}
static std::string R3b() {      // graphics state complete for A; the most recent bind is a compute bind naming B; draw with A
    Scene s; s.init(); Common k; k.init(s); s.begin(); s.pass();
    for(int i=0;i<g_loops;++i) { s.gbind(k.LA,0,{k.red,k.sa1}); s.bind(VK_PIPELINE_BIND_POINT_COMPUTE,k.LB,0,{k.green}); s.draw(k.PA); }
    return s.finishPixel(255,0,0,255);
}
static std::string R4() {       // control: sets 0 and 2 used, set 1 empty and never bound
    Scene s; s.init();
    auto d0=s.dsl({B{0,UBO,1,FS,nullptr},B{1,TEX,1,FS,nullptr}}); auto e=s.dsl({});
    auto d2=s.dsl({B{0,UBO,1,FS,nullptr},B{1,SSBO,1,FS,nullptr},B{2,TEX,1,FS,nullptr}});
    auto LD=s.layout({d0,e,d2}); auto PD=s.pipeline(LD,s.vs,s.fsD);
    Buf one=s.color(1,1,1,1); Img t0=s.texel(128/255.f,0,0), t2=s.texel(0,64/255.f,0);
    auto s0=s.set(d0); s.buf(s0,0,UBO,one); s.tex(s0,1,t0);
    auto s2=s.set(d2); s.buf(s2,0,UBO,one); s.buf(s2,1,SSBO,one); s.tex(s2,2,t2);
    s.begin(); s.pass();
    for(int i=0;i<g_loops;++i) { s.gbind(LD,0,{s0}); s.gbind(LD,2,{s2}); s.draw(PD); }
    return s.finishPixel(128,64,255,255);
}
static std::string r5(bool middle) {
    Scene s; s.init();
    auto t=s.dsl({B{0,TEX,1,FS,nullptr}}); auto LE=s.layout({t,t,t}); auto LE1=s.layout({t}); auto PE=s.pipeline(LE,s.vs,s.fsE);
    Img i0=s.texel(64/255.f,0,0), i1=s.texel(0,128/255.f,0), i2=s.texel(0,0,192/255.f), i0b=s.texel(32/255.f,0,0);
    auto s0=s.set(t), s1=s.set(t), s2=s.set(t), s0b=s.set(t);
    s.tex(s0,0,i0); s.tex(s1,0,i1); s.tex(s2,0,i2); s.tex(s0b,0,i0b);
    s.begin(); s.pass();
    for(int i=0;i<g_loops;++i) { s.gbind(LE,0,{s0,s1,s2}); if(middle) s.gbind(LE1,0,{s0b}); s.draw(PE); }
    return s.finishPixel(middle?32:64,128,192,255);
}
static std::string R5() { return r5(true); }        // three sets bound with E, set 0 rebound with a one-set layout, draw on E
static std::string R5n() { return r5(false); }      // the same draw without the middle bind
static std::string R6() {       // R1 with the second bind made by a push
    Scene s; s.init(); Common k; k.init(s);
    if(!A.CmdPushDescriptorSetKHR) return "skipped no VK_KHR_push_descriptor";
    auto p0=s.dsl({B{0,UBO,1,FS,nullptr}},VK_DESCRIPTOR_SET_LAYOUT_CREATE_PUSH_DESCRIPTOR_BIT_KHR);
    auto LP=s.layout({p0,k.empty}); auto PP=s.pipeline(LP,s.vs,s.fs0);
    s.begin(); s.pass();
    for(int i=0;i<g_loops;++i) {
        s.gbind(k.LA,1,{k.sa1});
        auto w=s.wbuf(VK_NULL_HANDLE,0,UBO,k.bRed);
        A.CmdPushDescriptorSetKHR(s.cb,VK_PIPELINE_BIND_POINT_GRAPHICS,LP,0,1,&w);
        s.draw(PP);
    }
    return s.finishPixel(255,0,0,255);
}
static std::string R7() {       // compute: set 2 bound with a three-set layout, sets 0 and 1 with a layout whose set 2 is empty, dispatch
    Scene s; s.init(); Common k; k.init(s);
    auto cu=s.dsl({B{0,UBO,1,CS,nullptr}}); auto co=s.dsl({B{0,SSBO,1,CS,nullptr}}); auto c2=s.dsl({B{0,UBO,1,CS,nullptr},B{1,UBO,1,CS,nullptr}});
    auto LX=s.layout({cu,co,c2}); auto LY=s.layout({cu,co,k.empty}); auto PY=s.compute(LY);
    Buf in=s.color(0.25f,0.5f,0.75f,1), out=s.color(0,0,0,0);
    auto s0=s.set(cu); s.buf(s0,0,UBO,in); auto s1=s.set(co); s.buf(s1,0,SSBO,out); auto s2=s.set(c2); s.buf(s2,0,UBO,in); s.buf(s2,1,UBO,in);
    s.begin();
    for(int i=0;i<g_loops;++i) {
        s.bind(VK_PIPELINE_BIND_POINT_COMPUTE,LX,2,{s2}); s.bind(VK_PIPELINE_BIND_POINT_COMPUTE,LY,0,{s0,s1});
        A.CmdBindPipeline(s.cb,VK_PIPELINE_BIND_POINT_COMPUTE,PY); A.CmdDispatch(s.cb,1,1,1);
    }
    VkResult res=submitWait(s.c,s.cb);
    if(res!=VK_SUCCESS) return fmt("submit_or_wait=%d",(int)res);
    float v[4]; memcpy(v,out.map,sizeof v);
    bool ok=v[0]==0.25f&&v[1]==0.5f&&v[2]==0.75f&&v[3]==1;
    return fmt("%s value=%.2f,%.2f,%.2f,%.2f expect=0.25,0.50,0.75,1.00%s",ok?"ok":"WRONG",v[0],v[1],v[2],v[3],s.stats().c_str());
}

#ifdef NEGATIVE_CONTROL
static std::string X1() {       // INVALID on purpose (host only): draw on A with set 1 never bound
    Scene s; s.init(); Common k; k.init(s); s.begin(); s.pass();
    s.gbind(k.LB,0,{k.red}); s.draw(k.PA);
    return s.finishPixel(255,0,0,255);
}
#endif
static const Case cases[]={
    {"R0","baseline: bind set 0 with B, draw on B",R0},
    {"R1","bind set 1 with A, bind set 0 with B, draw on B (B's set 1 has no bindings)",R1},
    {"R1a","bind set 0 with B, bind set 1 with A, draw on B",R1a},
    {"R1d","draw on A, then bind set 0 with B and draw on B",R1d},
    {"R1e","R1d, then bind set 0 with A and draw on A again",R1e},
    {"R2","bind set 1 with A, bind set 0 with C, draw on C (C's set 1 is smaller)",R2},
    {"R2b","draw on C, bind set 1 with A, bind set 0 with C, draw on A",R2b},
    {"R3","compute bind naming A before the pass, then R1d",R3},
    {"R3b","graphics state complete for A, compute bind naming B, draw on A",R3b},
    {"R4","control: layout D, sets 0 and 2 bound, set 1 empty",R4},
    {"R5","three sets bound with E, set 0 rebound with a one-set layout, draw on E",R5},
    {"R5n","R5 without the middle bind",R5n},
    {"R6","R1 with set 0 pushed (VK_KHR_push_descriptor)",R6},
    {"R7","compute: set 2 bound with X, sets 0-1 with Y (Y's set 2 empty), dispatch on Y",R7},
#ifdef NEGATIVE_CONTROL
    {"X1","INVALID on purpose: draw on A with set 1 never bound",X1},
#endif
};

// CPU cost of recording draws, direct and through the shim, on the baseline sequence.
static std::string cost(int n,bool rebindEachDraw) {
    Scene s; s.init(); Common k; k.init(s); s.begin(); s.pass();
    A.CmdBindPipeline(s.cb,VK_PIPELINE_BIND_POINT_GRAPHICS,k.PB);
    timespec t0,t1; clock_gettime(CLOCK_THREAD_CPUTIME_ID,&t0);
    s.gbind(k.LB,0,{k.red});
    for(int i=0;i<n;++i) { if(rebindEachDraw) s.gbind(k.LB,0,{i&1?k.red:k.green}); A.CmdDrawIndexed(s.cb,3,1,0,0,0); }
    clock_gettime(CLOCK_THREAD_CPUTIME_ID,&t1);
    double ns=(t1.tv_sec-t0.tv_sec)*1e9+(t1.tv_nsec-t0.tv_nsec);
    return fmt("ns_per_draw=%.1f draws=%d%s",ns/n,n,s.stats().c_str());
}

int main(int argc,char **argv) {
    const char *only=nullptr; int costN=0;
    for(int i=1;i<argc;++i) {
        if(!strcmp(argv[i],"--shim")) g_shim=true;
        else if(!strcmp(argv[i],"--shim-rebind-only")) { g_shim=true; bindfix::options().placeholders=false; }
        else if(!strcmp(argv[i],"--model")) g_model=true;
        else if(!strcmp(argv[i],"--only") && i+1<argc) only=argv[++i];
        else if(!strcmp(argv[i],"--loops") && i+1<argc) g_loops=atoi(argv[++i]);
        else if(!strcmp(argv[i],"--cost") && i+1<argc) costN=atoi(argv[++i]);
        else { fprintf(stderr,"usage: bindseq [--shim|--shim-rebind-only] [--model] [--only NAME] [--loops N] [--cost N]\n"); return 2; }
    }
    const char *mode=!g_shim?"direct":bindfix::options().placeholders?"shim":"shim-rebind-only";
    printf("bindseq 1 mode=%s loops=%d\n",mode,g_loops);
    printf("%s\n",deviceLine(true).c_str());
    if(costN) {
        for(int shim=0;shim<2;++shim) for(int re=0;re<2;++re) {
            g_shim=shim;
            printf("cost mode=%s rebind_each_draw=%d %s\n",shim?"shim":"direct",re,runCase([&]{return cost(costN,re);},120).c_str());
        }
        return 0;
    }
    int bad=0;
    for(auto &c:cases) {
        if(only && strcmp(only,c.name)) continue;
        std::string r=runCase(c.run);
        if(r.compare(0,2,"ok") && r.compare(0,7,"skipped")) ++bad;
        printf("case %-4s mode=%s result=%s | %s\n",c.name,mode,r.c_str(),c.what);
        fflush(stdout);
    }
    printf("summary mode=%s not_ok=%d\n",mode,bad);
    return 0;
}
