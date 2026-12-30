// SPDX-License-Identifier: Apache-2.0
// Draw once with a fragment shader given as a SPIR-V file, so that a command-stream dump
// (offdevice, FAKE_KGSL_DUMP) shows the program the driver compiled from it.
//
// Used to compare what the driver makes of the same shading equations arriving as SPIR-V
// from different front ends. The vertex shader is fixed: it gives location 0 a vec2 and
// location 1 a flat int, which is the interface both Prism fragment shaders read.
//
//   shaderlen FRAG.spv ENTRY --push BYTES     the shader reads a push-constant block
//   shaderlen FRAG.spv ENTRY --ubo BYTES      the shader reads a uniform buffer at set 0 binding 0
#include "common.h"
#include "shaders/pair_vert.h"
#include <fstream>

int main(int argc,char **argv) {
    if(argc!=5) fail("usage: shaderlen FRAG.spv ENTRY --push|--ubo BYTES");
    std::ifstream in(argv[1],std::ios::binary); if(!in) fail("cannot read %s",argv[1]);
    std::vector<char> bytes((std::istreambuf_iterator<char>(in)),{});
    if(bytes.size()<20 || bytes.size()%4) fail("%s is not SPIR-V",argv[1]);
    std::vector<uint32_t> code(bytes.size()/4); memcpy(code.data(),bytes.data(),bytes.size());
    const bool ubo=std::string(argv[3])=="--ubo"; const uint32_t size=atoi(argv[4]);
    if(!ubo && std::string(argv[3])!="--push") fail("--push or --ubo");
    if(size<4 || size>4096 || size%4) fail("bad size");
    Ctx c; initCtx(c,false);
    const uint32_t w=256,h=256;
    Img target=makeImg(c,VK_FORMAT_R8G8B8A8_UNORM,w,h,VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT|VK_IMAGE_USAGE_TRANSFER_SRC_BIT);
    VkAttachmentDescription a{}; a.format=target.fmt; a.samples=VK_SAMPLE_COUNT_1_BIT;
    a.loadOp=VK_ATTACHMENT_LOAD_OP_DONT_CARE; a.storeOp=VK_ATTACHMENT_STORE_OP_STORE;
    a.stencilLoadOp=VK_ATTACHMENT_LOAD_OP_DONT_CARE; a.stencilStoreOp=VK_ATTACHMENT_STORE_OP_DONT_CARE;
    a.initialLayout=a.finalLayout=VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    VkAttachmentReference ref{0,VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
    VkSubpassDescription sp{}; sp.pipelineBindPoint=VK_PIPELINE_BIND_POINT_GRAPHICS; sp.colorAttachmentCount=1; sp.pColorAttachments=&ref;
    VkRenderPassCreateInfo rp{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO}; rp.attachmentCount=1; rp.pAttachments=&a; rp.subpassCount=1; rp.pSubpasses=&sp;
    VkRenderPass pass; CHECK(vkCreateRenderPass(c.dev,&rp,nullptr,&pass));
    VkFramebufferCreateInfo fi{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO}; fi.renderPass=pass; fi.attachmentCount=1; fi.pAttachments=&target.v;
    fi.width=w; fi.height=h; fi.layers=1;
    VkFramebuffer fb; CHECK(vkCreateFramebuffer(c.dev,&fi,nullptr,&fb));

    VkDescriptorSetLayout setLayout{}; VkDescriptorPool pool{}; VkDescriptorSet set{}; Buf uniform;
    VkPipelineLayoutCreateInfo li{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    VkPushConstantRange pc{VK_SHADER_STAGE_FRAGMENT_BIT,0,size};
    std::vector<uint32_t> zero(size/4);
    if(ubo) {
        VkDescriptorSetLayoutBinding b{0,VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,1,VK_SHADER_STAGE_FRAGMENT_BIT,nullptr};
        VkDescriptorSetLayoutCreateInfo si{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO}; si.bindingCount=1; si.pBindings=&b;
        CHECK(vkCreateDescriptorSetLayout(c.dev,&si,nullptr,&setLayout));
        VkDescriptorPoolSize ps{VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,1};
        VkDescriptorPoolCreateInfo pi{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO}; pi.maxSets=1; pi.poolSizeCount=1; pi.pPoolSizes=&ps;
        CHECK(vkCreateDescriptorPool(c.dev,&pi,nullptr,&pool));
        VkDescriptorSetAllocateInfo ai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO}; ai.descriptorPool=pool; ai.descriptorSetCount=1; ai.pSetLayouts=&setLayout;
        CHECK(vkAllocateDescriptorSets(c.dev,&ai,&set));
        uniform=makeBuf(c,size,VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT);
        VkDescriptorBufferInfo bi{uniform.b,0,size};
        VkWriteDescriptorSet wr{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET}; wr.dstSet=set; wr.descriptorCount=1;
        wr.descriptorType=VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER; wr.pBufferInfo=&bi;
        vkUpdateDescriptorSets(c.dev,1,&wr,0,nullptr);
        li.setLayoutCount=1; li.pSetLayouts=&setLayout;
    } else { li.pushConstantRangeCount=1; li.pPushConstantRanges=&pc; }
    VkPipelineLayout layout; CHECK(vkCreatePipelineLayout(c.dev,&li,nullptr,&layout));

    VkPipelineShaderStageCreateInfo st[2]{};
    st[0].sType=st[1].sType=VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    st[0].stage=VK_SHADER_STAGE_VERTEX_BIT; st[0].module=SHADER(c,spv_pair_vert); st[0].pName="main";
    st[1].stage=VK_SHADER_STAGE_FRAGMENT_BIT; st[1].module=shader(c,code.data(),bytes.size()); st[1].pName=argv[2];
    VkPipelineVertexInputStateCreateInfo vi{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    VkPipelineInputAssemblyStateCreateInfo ia{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO}; ia.topology=VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    VkViewport view{0,0,(float)w,(float)h,0,1}; VkRect2D all{{0,0},{w,h}};
    VkPipelineViewportStateCreateInfo vp{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO}; vp.viewportCount=1; vp.pViewports=&view; vp.scissorCount=1; vp.pScissors=&all;
    VkPipelineRasterizationStateCreateInfo rs{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO}; rs.polygonMode=VK_POLYGON_MODE_FILL; rs.cullMode=VK_CULL_MODE_NONE; rs.lineWidth=1;
    VkPipelineMultisampleStateCreateInfo ms{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO}; ms.rasterizationSamples=VK_SAMPLE_COUNT_1_BIT;
    VkPipelineColorBlendAttachmentState ba{}; ba.colorWriteMask=0xf;
    VkPipelineColorBlendStateCreateInfo bl{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO}; bl.attachmentCount=1; bl.pAttachments=&ba;
    VkGraphicsPipelineCreateInfo gi{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO}; gi.stageCount=2; gi.pStages=st; gi.pVertexInputState=&vi;
    gi.pInputAssemblyState=&ia; gi.pViewportState=&vp; gi.pRasterizationState=&rs; gi.pMultisampleState=&ms; gi.pColorBlendState=&bl;
    gi.layout=layout; gi.renderPass=pass;
    VkPipeline pipe; CHECK(vkCreateGraphicsPipelines(c.dev,VK_NULL_HANDLE,1,&gi,nullptr,&pipe));
    printf("%s\npipeline created frag=%s entry=%s words=%zu\n",deviceLine(false).c_str(),argv[1],argv[2],code.size());

    VkCommandBuffer cb=beginCmd(c);
    barrier(cb,target,VK_IMAGE_LAYOUT_UNDEFINED,VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
    VkRenderPassBeginInfo bi{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO}; bi.renderPass=pass; bi.framebuffer=fb; bi.renderArea=all;
    vkCmdBeginRenderPass(cb,&bi,VK_SUBPASS_CONTENTS_INLINE);
    vkCmdBindPipeline(cb,VK_PIPELINE_BIND_POINT_GRAPHICS,pipe);
    if(ubo) vkCmdBindDescriptorSets(cb,VK_PIPELINE_BIND_POINT_GRAPHICS,layout,0,1,&set,0,nullptr);
    else vkCmdPushConstants(cb,layout,VK_SHADER_STAGE_FRAGMENT_BIT,0,size,zero.data());
    vkCmdDraw(cb,3,1,0,0);
    vkCmdEndRenderPass(cb);
    CHECK(submitWait(c,cb));
    printf("drawn\n");
    return 0;
}
