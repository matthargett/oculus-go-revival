// SPDX-License-Identifier: Apache-2.0
// What does this driver do with out-of-range shader accesses when the shader itself has no
// clamps? One access per case, each in its own process, with and without robustBufferAccess.
// Buffers are filled with patterns that name the word that was read, so a result says where
// an access landed: inside the descriptor's range, past the range but inside the buffer,
// in another buffer, or nowhere (zero).
//
//   boundsprobe                 all cases, robustBufferAccess on then off
//   boundsprobe --robust 1      only with the feature on (0: only off)
//   boundsprobe --only NAME     one case
//
// Accesses outside a descriptor's range are undefined without robustBufferAccess, and bounded
// with it. Run this only on a device whose GPU memory is per-process, in a test session.
#include "common.h"
#include "shaders/probe_comp.h"
#include "shaders/vfetch_vert.h"
#include "shaders/vfetch_frag.h"

static const uint32_t OFF=4096, RANGE=256, SB=65536;      // descriptor offset and range inside a 64 KiB buffer
static const uint32_t P_S=0xB0000000, P_U=0xC0000000, P_BIG=0xD0000000, P_PRE=0xA1000000, P_POST=0xA2000000, P_V=0xE0000000;

struct Ctl { uint32_t op,index; int32_t x,y,lod; uint32_t value; };
enum Var { NORMAL, DYNAMIC, DYNAMIC_WHOLE };

static void fill(Buf &b,uint32_t pattern) { auto *w=static_cast<uint32_t *>(b.map); for(uint32_t i=0;i<b.size/4;++i) w[i]=pattern|i; }

// Name the place a value came from.
static std::string where(uint32_t v) {
    uint32_t tag=v&0xFF000000, n=v&0x00FFFFFF, first=OFF/4, words=RANGE/4;
    auto rel=[&](const char *what) {
        if(n>=first && n<first+words) return fmt("%s word %u: inside the range (range word %u)",what,n,n-first);
        if(n>=first+words) return fmt("%s word %u: PAST the range by %u words, inside the buffer",what,n,n-first-words+1);
        return fmt("%s word %u: BEFORE the range",what,n);
    };
    if(v==0) return "zero";
    if(tag==P_S) return rel("storage buffer");
    if(tag==P_U) return rel("uniform buffer");
    if(tag==P_BIG) return fmt("64K uniform buffer word %u",n);
    if(tag==P_PRE) return fmt("ANOTHER buffer (allocated before) word %u",n);
    if(tag==P_POST) return fmt("ANOTHER buffer (allocated after) word %u",n);
    if(tag==P_V) return fmt("vertex buffer word %u",n);
    return "unrecognised";
}

struct Probe {
    Ctx c; Buf ctl,out,pre,s,post,u,big; Img tex,img; VkSampler samp{}; VkPipeline pipe{}; VkPipelineLayout pl{}; VkDescriptorSet set{};
    Var var=NORMAL; uint32_t bigRange=65536;
    void init(bool robust,Var v) {
        var=v; initCtx(c,robust);
        ctl=makeBuf(c,256,VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT); out=makeBuf(c,256,VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
        VkBufferUsageFlags both=VK_BUFFER_USAGE_STORAGE_BUFFER_BIT|VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT;
        pre=makeBuf(c,SB,both); s=makeBuf(c,SB,both); post=makeBuf(c,SB,both); u=makeBuf(c,SB,both); big=makeBuf(c,65536+4096,both);
        fill(pre,P_PRE); fill(s,P_S); fill(post,P_POST); fill(u,P_U); fill(big,P_BIG);
        if(c.props.limits.maxUniformBufferRange<bigRange) bigRange=c.props.limits.maxUniformBufferRange;
        tex=makeImg(c,VK_FORMAT_R8G8B8A8_UNORM,4,4,VK_IMAGE_USAGE_SAMPLED_BIT|VK_IMAGE_USAGE_TRANSFER_DST_BIT,3);
        img=makeImg(c,VK_FORMAT_R8G8B8A8_UNORM,4,4,VK_IMAGE_USAGE_STORAGE_BIT|VK_IMAGE_USAGE_TRANSFER_DST_BIT|VK_IMAGE_USAGE_TRANSFER_SRC_BIT);
        VkCommandBuffer cb=beginCmd(c);
        barrier(cb,tex,VK_IMAGE_LAYOUT_UNDEFINED,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
        for(uint32_t m=0;m<3;++m) {         // mip m is (0x11*(m+1), 0x22, 0x33, 0xff)
            VkClearColorValue cv{{0x11*(m+1)/255.f,0x22/255.f,0x33/255.f,1}}; VkImageSubresourceRange sr{VK_IMAGE_ASPECT_COLOR_BIT,m,1,0,1};
            vkCmdClearColorImage(cb,tex.i,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,&cv,1,&sr);
        }
        barrier(cb,tex,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        barrier(cb,img,VK_IMAGE_LAYOUT_UNDEFINED,VK_IMAGE_LAYOUT_GENERAL);
        VkClearColorValue cv{{0x10/255.f,0x20/255.f,0x30/255.f,0x40/255.f}}; VkImageSubresourceRange sr{VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
        vkCmdClearColorImage(cb,img.i,VK_IMAGE_LAYOUT_GENERAL,&cv,1,&sr);
        CHECK(submitWait(c,cb));
        samp=nearestSampler(c);
        VkDescriptorType st=var==NORMAL?VK_DESCRIPTOR_TYPE_STORAGE_BUFFER:VK_DESCRIPTOR_TYPE_STORAGE_BUFFER_DYNAMIC;
        VkDescriptorSetLayoutBinding b[]={
            {0,VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,1,VK_SHADER_STAGE_COMPUTE_BIT,nullptr},{1,VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,1,VK_SHADER_STAGE_COMPUTE_BIT,nullptr},
            {2,st,1,VK_SHADER_STAGE_COMPUTE_BIT,nullptr},{3,VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,1,VK_SHADER_STAGE_COMPUTE_BIT,nullptr},
            {4,VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,1,VK_SHADER_STAGE_COMPUTE_BIT,nullptr},{5,VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,1,VK_SHADER_STAGE_COMPUTE_BIT,nullptr},
            {6,VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,1,VK_SHADER_STAGE_COMPUTE_BIT,nullptr}};
        VkDescriptorSetLayoutCreateInfo li{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO}; li.bindingCount=7; li.pBindings=b;
        VkDescriptorSetLayout dsl; CHECK(vkCreateDescriptorSetLayout(c.dev,&li,nullptr,&dsl));
        VkPipelineLayoutCreateInfo pi{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO}; pi.setLayoutCount=1; pi.pSetLayouts=&dsl;
        CHECK(vkCreatePipelineLayout(c.dev,&pi,nullptr,&pl));
        VkComputePipelineCreateInfo ci{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO}; ci.stage.sType=VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        ci.stage.stage=VK_SHADER_STAGE_COMPUTE_BIT; ci.stage.module=SHADER(c,spv_probe_comp); ci.stage.pName="main"; ci.layout=pl;
        CHECK(vkCreateComputePipelines(c.dev,VK_NULL_HANDLE,1,&ci,nullptr,&pipe));
        VkDescriptorPoolSize ps[]={{VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,3},{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,2},{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER_DYNAMIC,1},
                                   {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,1},{VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,1}};
        VkDescriptorPoolCreateInfo dp{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO}; dp.maxSets=1; dp.poolSizeCount=5; dp.pPoolSizes=ps;
        VkDescriptorPool pool; CHECK(vkCreateDescriptorPool(c.dev,&dp,nullptr,&pool));
        VkDescriptorSetAllocateInfo ai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO}; ai.descriptorPool=pool; ai.descriptorSetCount=1; ai.pSetLayouts=&dsl;
        CHECK(vkAllocateDescriptorSets(c.dev,&ai,&set));
        // The storage buffer under test: NORMAL = offset 4096, range 256. DYNAMIC = offset 0, range 256, dynamic offset 4096.
        // DYNAMIC_WHOLE = offset 0, whole size, dynamic offset 4096 (outside the specification; kept to see where the window ends).
        VkDescriptorBufferInfo bi[]={{ctl.b,0,sizeof(Ctl)},{out.b,0,32},
            {s.b,var==NORMAL?OFF:0,var==DYNAMIC_WHOLE?VK_WHOLE_SIZE:RANGE},{u.b,OFF,RANGE},{big.b,0,bigRange}};
        VkDescriptorImageInfo ti{samp,tex.v,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL}, ii{VK_NULL_HANDLE,img.v,VK_IMAGE_LAYOUT_GENERAL};
        VkWriteDescriptorSet w[7]{};
        for(int i=0;i<7;++i) { w[i].sType=VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET; w[i].dstSet=set; w[i].dstBinding=i; w[i].descriptorCount=1; w[i].descriptorType=b[i].descriptorType; }
        w[0].pBufferInfo=&bi[0]; w[1].pBufferInfo=&bi[1]; w[2].pBufferInfo=&bi[2]; w[3].pBufferInfo=&bi[3]; w[4].pImageInfo=&ti; w[5].pImageInfo=&ii; w[6].pBufferInfo=&bi[4];
        vkUpdateDescriptorSets(c.dev,7,w,0,nullptr);
    }
    // One dispatch. Returns "" or a failure text; out.map then holds v[0..2].
    std::string go(Ctl k) {
        memcpy(ctl.map,&k,sizeof k); memset(out.map,0,32);
        VkCommandBuffer cb=beginCmd(c);
        uint32_t dyn=OFF;
        vkCmdBindPipeline(cb,VK_PIPELINE_BIND_POINT_COMPUTE,pipe);
        vkCmdBindDescriptorSets(cb,VK_PIPELINE_BIND_POINT_COMPUTE,pl,0,1,&set,var==NORMAL?0:1,&dyn);
        vkCmdDispatch(cb,1,1,1);
        VkResult r=submitWait(c,cb);
        return r==VK_SUCCESS?"":fmt("submit_or_wait=%d",(int)r);
    }
    std::string ran() { auto *o=static_cast<uint32_t *>(out.map); return fmt("ran=%d end=%d",o[1]==0x600DF00Du,o[2]==0xD0D0D0D0u); }
    uint32_t v0() { return *static_cast<uint32_t *>(out.map); }
};

static std::string readCase(bool robust,Var var,uint32_t op,uint32_t index) {
    Probe p; p.init(robust,var);
    if(op==8 && p.bigRange<65536) return fmt("skipped maxUniformBufferRange=%u",p.bigRange);
    std::string e=p.go({op,index,0,0,0,0}); if(!e.empty()) return e;
    return fmt("value=0x%08x %s | %s",p.v0(),p.ran().c_str(),op==7?fmt("length in words (range is %u)",RANGE/4).c_str():where(p.v0()).c_str());
}
static std::string writeCase(bool robust,Var var,uint32_t index) {
    Probe p; p.init(robust,var);
    const uint32_t mark=0x5EED5EED;
    std::string e=p.go({2,index,0,0,0,mark}); if(!e.empty()) return e;
    std::string found;
    struct { Buf *b; const char *n; } all[]={{&p.pre,"buffer allocated before"},{&p.s,"storage buffer"},{&p.post,"buffer allocated after"},{&p.u,"uniform buffer"},{&p.big,"64K uniform buffer"}};
    for(auto &x:all) { auto *w=static_cast<uint32_t *>(x.b->map); for(uint32_t i=0;i<x.b->size/4;++i) if(w[i]==mark) found+=fmt(" %s word %u",x.n,i); }
    uint32_t first=OFF/4;
    return fmt("%s | wrote to:%s (range is storage buffer words %u..%u)",p.ran().c_str(),found.empty()?" nowhere visible":found.c_str(),first,first+RANGE/4-1);
}
static std::string texCase(bool robust,uint32_t op,int x,int y,int lod) {
    Probe p; p.init(robust,NORMAL);
    std::string e=p.go({op,0,x,y,lod,0}); if(!e.empty()) return e;
    uint32_t v=p.v0();
    return fmt("rgba=%02x%02x%02x%02x %s | %s",v&255,v>>8&255,v>>16&255,v>>24,p.ran().c_str(),
               op==4?"texture mip m is (11*(m+1)),22,33,ff in hex":"storage image is 10203040");
}
static std::string storeCase(bool robust,int x,int y) {
    Probe p; p.init(robust,NORMAL);
    std::string e=p.go({6,0,x,y,0,0}); if(!e.empty()) return e;
    Buf rb=makeBuf(p.c,64,VK_BUFFER_USAGE_TRANSFER_DST_BIT);
    VkCommandBuffer cb=beginCmd(p.c);
    VkBufferImageCopy reg{}; reg.imageSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1}; reg.imageExtent={4,4,1};
    vkCmdCopyImageToBuffer(cb,p.img.i,VK_IMAGE_LAYOUT_GENERAL,rb.b,1,&reg);
    CHECK(submitWait(p.c,cb));
    std::string changed; auto *px=static_cast<uint8_t *>(rb.map);
    for(int i=0;i<16;++i) if(px[i*4]!=0x10) changed+=fmt(" (%d,%d)",i%4,i/4);
    return fmt("%s | texels changed:%s",p.ran().c_str(),changed.empty()?" none":changed.c_str());
}
// Indexed draw of vertices index, index+1, index+2; the attribute fetched for the first is the pixel.
static std::string vertexCase(bool robust,uint32_t index) {
    Ctx c; initCtx(c,robust);
    Img target=makeImg(c,VK_FORMAT_R32G32B32A32_UINT,4,4,VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT|VK_IMAGE_USAGE_TRANSFER_SRC_BIT);
    VkAttachmentDescription at{}; at.format=target.fmt; at.samples=VK_SAMPLE_COUNT_1_BIT; at.loadOp=VK_ATTACHMENT_LOAD_OP_CLEAR; at.storeOp=VK_ATTACHMENT_STORE_OP_STORE;
    at.stencilLoadOp=VK_ATTACHMENT_LOAD_OP_DONT_CARE; at.stencilStoreOp=VK_ATTACHMENT_STORE_OP_DONT_CARE; at.finalLayout=VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    VkAttachmentReference ref{0,VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
    VkSubpassDescription sp{}; sp.colorAttachmentCount=1; sp.pColorAttachments=&ref;
    VkRenderPassCreateInfo ri{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO}; ri.attachmentCount=1; ri.pAttachments=&at; ri.subpassCount=1; ri.pSubpasses=&sp;
    VkRenderPass rp; CHECK(vkCreateRenderPass(c.dev,&ri,nullptr,&rp));
    VkFramebufferCreateInfo fi{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO}; fi.renderPass=rp; fi.attachmentCount=1; fi.pAttachments=&target.v; fi.width=fi.height=4; fi.layers=1;
    VkFramebuffer fb; CHECK(vkCreateFramebuffer(c.dev,&fi,nullptr,&fb));
    Buf pre=makeBuf(c,4096,VK_BUFFER_USAGE_VERTEX_BUFFER_BIT), vb=makeBuf(c,64,VK_BUFFER_USAGE_VERTEX_BUFFER_BIT), post=makeBuf(c,4096,VK_BUFFER_USAGE_VERTEX_BUFFER_BIT);
    fill(pre,P_PRE); fill(vb,P_V); fill(post,P_POST);          // 4 vertices of 16 bytes
    Buf ib=makeBuf(c,64,VK_BUFFER_USAGE_INDEX_BUFFER_BIT); uint32_t ix[3]={index,index+1,index+2}; memcpy(ib.map,ix,sizeof ix);
    Buf rb=makeBuf(c,256,VK_BUFFER_USAGE_TRANSFER_DST_BIT);
    VkPushConstantRange pcr{VK_SHADER_STAGE_VERTEX_BIT,0,4};
    VkPipelineLayoutCreateInfo pli{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO}; pli.pushConstantRangeCount=1; pli.pPushConstantRanges=&pcr; VkPipelineLayout pl; CHECK(vkCreatePipelineLayout(c.dev,&pli,nullptr,&pl));
    VkPipelineShaderStageCreateInfo st[2]{}; st[0].sType=st[1].sType=VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    st[0].stage=VK_SHADER_STAGE_VERTEX_BIT; st[0].module=SHADER(c,spv_vfetch_vert); st[0].pName="main"; st[1].stage=VK_SHADER_STAGE_FRAGMENT_BIT; st[1].module=SHADER(c,spv_vfetch_frag); st[1].pName="main";
    VkVertexInputBindingDescription vbd{0,16,VK_VERTEX_INPUT_RATE_VERTEX}; VkVertexInputAttributeDescription vad{0,0,VK_FORMAT_R32G32B32A32_UINT,0};
    VkPipelineVertexInputStateCreateInfo vi{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO}; vi.vertexBindingDescriptionCount=1; vi.pVertexBindingDescriptions=&vbd; vi.vertexAttributeDescriptionCount=1; vi.pVertexAttributeDescriptions=&vad;
    VkPipelineInputAssemblyStateCreateInfo ia{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO}; ia.topology=VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    VkViewport vp{0,0,4,4,0,1}; VkRect2D sc{{0,0},{4,4}};
    VkPipelineViewportStateCreateInfo vps{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO}; vps.viewportCount=1; vps.pViewports=&vp; vps.scissorCount=1; vps.pScissors=&sc;
    VkPipelineRasterizationStateCreateInfo rs{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO}; rs.cullMode=VK_CULL_MODE_NONE; rs.lineWidth=1;
    VkPipelineMultisampleStateCreateInfo ms{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO}; ms.rasterizationSamples=VK_SAMPLE_COUNT_1_BIT;
    VkPipelineColorBlendAttachmentState ba{}; ba.colorWriteMask=0xf;
    VkPipelineColorBlendStateCreateInfo bs{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO}; bs.attachmentCount=1; bs.pAttachments=&ba;
    VkGraphicsPipelineCreateInfo ci{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO}; ci.stageCount=2; ci.pStages=st; ci.pVertexInputState=&vi; ci.pInputAssemblyState=&ia;
    ci.pViewportState=&vps; ci.pRasterizationState=&rs; ci.pMultisampleState=&ms; ci.pColorBlendState=&bs; ci.layout=pl; ci.renderPass=rp;
    VkPipeline pipe; CHECK(vkCreateGraphicsPipelines(c.dev,VK_NULL_HANDLE,1,&ci,nullptr,&pipe));
    VkCommandBuffer cb=beginCmd(c);
    VkClearValue cv{}; VkRenderPassBeginInfo bi{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO}; bi.renderPass=rp; bi.framebuffer=fb; bi.renderArea={{0,0},{4,4}}; bi.clearValueCount=1; bi.pClearValues=&cv;
    vkCmdBeginRenderPass(cb,&bi,VK_SUBPASS_CONTENTS_INLINE);
    vkCmdBindPipeline(cb,VK_PIPELINE_BIND_POINT_GRAPHICS,pipe);
    VkDeviceSize zero=0; vkCmdBindVertexBuffers(cb,0,1,&vb.b,&zero); vkCmdBindIndexBuffer(cb,ib.b,0,VK_INDEX_TYPE_UINT32);
    vkCmdPushConstants(cb,pl,VK_SHADER_STAGE_VERTEX_BIT,0,4,&index);
    vkCmdDrawIndexed(cb,3,1,0,0,0);
    vkCmdEndRenderPass(cb);
    VkBufferImageCopy reg{}; reg.imageSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1}; reg.imageExtent={4,4,1};
    vkCmdCopyImageToBuffer(cb,target.i,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,rb.b,1,&reg);
    VkResult r=submitWait(c,cb); if(r!=VK_SUCCESS) return fmt("submit_or_wait=%d",(int)r);
    auto *w=static_cast<uint32_t *>(rb.map)+5*4;      // pixel (1,1)
    return fmt("value=0x%08x,0x%08x,0x%08x,0x%08x | first word: %s (the buffer holds vertices 0..3, words 0..15)",w[0],w[1],w[2],w[3],where(w[0]).c_str());
}

struct Case { std::string name; std::string (*run)(bool,const Case &); Var var; uint32_t op,index; int x,y,lod; };
static std::string runRead(bool r,const Case &k) { return readCase(r,k.var,k.op,k.index); }
static std::string runWrite(bool r,const Case &k) { return writeCase(r,k.var,k.index); }
static std::string runTex(bool r,const Case &k) { return texCase(r,k.op,k.x,k.y,k.lod); }
static std::string runStore(bool r,const Case &k) { return storeCase(r,k.x,k.y); }
static std::string runVertex(bool r,const Case &k) { return vertexCase(r,k.index); }

int main(int argc,char **argv) {
    const char *only=nullptr; int robustArg=-1;
    for(int i=1;i<argc;++i) {
        if(!strcmp(argv[i],"--only") && i+1<argc) only=argv[++i];
        else if(!strcmp(argv[i],"--robust") && i+1<argc) robustArg=atoi(argv[++i]);
        else { fprintf(stderr,"usage: boundsprobe [--robust 0|1] [--only NAME]\n"); return 2; }
    }
    const uint32_t words=RANGE/4, toEnd=(SB-OFF)/4;      // 64 words in range; 15360 words from the range start to the buffer end
    // Index of the storage or uniform array, in 4-byte words from the start of the descriptor's range.
    struct { const char *n; uint32_t i; } idx[]={
        {"in",5},{"last",words-1},{"range_end",words},{"x2_minus1",2*words-1},{"x2",2*words},{"x4_minus1",4*words-1},{"x4",4*words},{"x5",5*words},
        {"buffer_last",toEnd-1},{"buffer_end",toEnd},{"buffer_end_plus_4k",toEnd+1024},{"1GiB",0x10000000},{"minus1",0xFFFFFFFF}};
    std::vector<Case> cases;
    cases.push_back({"storage_length",runRead,NORMAL,7,0,0,0,0});
    for(auto &x:idx) cases.push_back({std::string("storage_read_")+x.n,runRead,NORMAL,1,x.i,0,0,0});
    for(auto &x:idx) cases.push_back({std::string("storage_write_")+x.n,runWrite,NORMAL,2,x.i,0,0,0});
    for(const char *n:{"in","range_end","x4","buffer_end"}) for(auto &x:idx) if(!strcmp(x.n,n)) {
        cases.push_back({std::string("dynamic_read_")+n,runRead,DYNAMIC,1,x.i,0,0,0});
        cases.push_back({std::string("dynamic_write_")+n,runWrite,DYNAMIC,2,x.i,0,0,0});
    }
    cases.push_back({"dynamic_length",runRead,DYNAMIC,7,0,0,0,0});
    // Whole-size descriptor plus a dynamic offset: the window should end at the buffer end (word 16383 of the buffer = index 15359).
    cases.push_back({"dynwhole_length",runRead,DYNAMIC_WHOLE,7,0,0,0,0});
    cases.push_back({"dynwhole_read_buffer_last",runRead,DYNAMIC_WHOLE,1,toEnd-1,0,0,0});
    cases.push_back({"dynwhole_read_buffer_end",runRead,DYNAMIC_WHOLE,1,toEnd,0,0,0});
    cases.push_back({"dynwhole_read_end_plus_offset",runRead,DYNAMIC_WHOLE,1,toEnd+OFF/4-1,0,0,0});
    for(auto &x:idx) if(strcmp(x.n,"x2_minus1") && strcmp(x.n,"x4_minus1") && strcmp(x.n,"x5")) cases.push_back({std::string("uniform_read_")+x.n,runRead,NORMAL,3,x.i,0,0,0});
    // 65,536-byte uniform range: every index here is in range and must read its own word.
    for(uint32_t i:{0u,8191u,8192u,16383u}) cases.push_back({"uniform64k_read_"+std::to_string(i),runRead,NORMAL,8,i,0,0,0});
    struct { const char *n; int x,y,lod; } xy[]={{"in",1,1,0},{"mip1",0,0,1},{"x_end",4,0,0},{"x_minus1",-1,0,0},{"y_end",0,4,0},{"far",100000,5,0},{"mip_end",0,0,3},{"mip_far",0,0,100}};
    for(auto &t:xy) cases.push_back({std::string("texel_fetch_")+t.n,runTex,NORMAL,4,0,t.x,t.y,t.lod});
    for(auto &t:xy) if(!t.lod) cases.push_back({std::string("image_load_")+t.n,runTex,NORMAL,5,0,t.x,t.y,0});
    for(auto &t:xy) if(!t.lod) cases.push_back({std::string("image_store_")+t.n,runStore,NORMAL,6,0,t.x,t.y,0});
    for(uint32_t i:{0u,1u,3u,4u,5u,260u,1028u,0x10000000u,0xFFFFFFF0u}) cases.push_back({"vertex_index_"+std::to_string(i),runVertex,NORMAL,0,i,0,0,0});

    printf("boundsprobe 1 range=%u bytes at offset %u of a %u-byte buffer\n",RANGE,OFF,SB);
    for(int robust=1;robust>=0;--robust) {
        if(robustArg>=0 && robustArg!=robust) continue;
        printf("%s\n",deviceLine(robust).c_str());
        for(auto &k:cases) {
            if(only && k.name!=only) continue;
            printf("case %-30s robust=%d result=%s\n",k.name.c_str(),robust,runCase([&]{return k.run(robust,k);}).c_str());
            fflush(stdout);
        }
    }
    return 0;
}
