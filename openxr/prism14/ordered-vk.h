// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// Included in wsi's private device namespace. Source and output pairs use
// different lifetimes. Original application images can be released once the
// ordered pass is complete. Reprojected frames read only the completed pair.
#include "build/ordered-shaders.h"

struct OrderedVk {
    struct Push {
        XrQuaternionf rot;
        float offset[4],shape[4],crop[4],tangent[4];
    };
    static_assert(sizeof(Push)==80);
    static constexpr auto stages=VK_SHADER_STAGE_VERTEX_BIT|VK_SHADER_STAGE_FRAGMENT_BIT;
    static constexpr uint32_t count=ovrMaxLayerCount*2;
    static constexpr VkExtent2D size={1280,1440};
    struct Slot {
        Frame frame;
        VkDescriptorSet input[count];
        VkFramebuffer fb[2];
    } slots[EyeBuffers];
    HxSwapchainGfx output[2];
    VkPipeline pipeline,cubePipeline;
    VkPipelineLayout layout;
    VkShaderModule vs,fs,cubeFs;
    VkRenderPass pass;
    VkDescriptorPool pool;
    uint32_t current;
    uint64_t seen;
    bool ready;

    bool init() {
        VkAttachmentDescription ad{};
        ad.format=EyeFormat;ad.samples=VK_SAMPLE_COUNT_1_BIT;
        ad.loadOp=VK_ATTACHMENT_LOAD_OP_CLEAR;ad.storeOp=VK_ATTACHMENT_STORE_OP_STORE;
        ad.stencilLoadOp=VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        ad.stencilStoreOp=VK_ATTACHMENT_STORE_OP_DONT_CARE;
        ad.initialLayout=ad.finalLayout=Color;
        VkAttachmentReference ref{0,Color};
        VkSubpassDescription sub{};
        sub.colorAttachmentCount=1;sub.pColorAttachments=&ref;
        VkRenderPassCreateInfo rp{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
        rp.attachmentCount=1;rp.pAttachments=&ad;rp.subpassCount=1;rp.pSubpasses=&sub;
        CHECK(vkCreateRenderPass(d.vk,&rp,nullptr,&pass));
        VkPushConstantRange push{stages,0,sizeof(Push)};
        VkPipelineLayoutCreateInfo pl{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
        pl.setLayoutCount=1;pl.pSetLayouts=&d.dsl;
        pl.pushConstantRangeCount=1;pl.pPushConstantRanges=&push;
        CHECK(vkCreatePipelineLayout(d.vk,&pl,nullptr,&layout));
        VkShaderModuleCreateInfo sh{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
        sh.codeSize=sizeof(ordered_vert);sh.pCode=ordered_vert;
        CHECK(vkCreateShaderModule(d.vk,&sh,nullptr,&vs));
        sh.codeSize=sizeof(ordered_frag);sh.pCode=ordered_frag;
        CHECK(vkCreateShaderModule(d.vk,&sh,nullptr,&fs));
        VkPipelineShaderStageCreateInfo modules[]={
            {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,nullptr,0,VK_SHADER_STAGE_VERTEX_BIT,vs,"main"},
            {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,nullptr,0,VK_SHADER_STAGE_FRAGMENT_BIT,fs,"main"}};
        VkPipelineVertexInputStateCreateInfo vin{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
        VkPipelineInputAssemblyStateCreateInfo ia{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
        ia.topology=VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP;
        VkViewport viewport{0,0,float(size.width),float(size.height),0,1};
        VkRect2D clip{{0,0},size};
        VkPipelineViewportStateCreateInfo vp{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
        vp.viewportCount=vp.scissorCount=1;vp.pViewports=&viewport;vp.pScissors=&clip;
        VkPipelineRasterizationStateCreateInfo rs{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
        rs.lineWidth=1.f;rs.frontFace=VK_FRONT_FACE_COUNTER_CLOCKWISE;rs.cullMode=VK_CULL_MODE_BACK_BIT;
        VkPipelineMultisampleStateCreateInfo ms{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
        ms.rasterizationSamples=VK_SAMPLE_COUNT_1_BIT;
        VkPipelineColorBlendAttachmentState color{};
        color.colorWriteMask=15;color.blendEnable=VK_TRUE;
        color.srcColorBlendFactor=color.srcAlphaBlendFactor=VK_BLEND_FACTOR_ONE;
        color.dstColorBlendFactor=color.dstAlphaBlendFactor=VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
        VkPipelineColorBlendStateCreateInfo blend{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
        blend.attachmentCount=1;blend.pAttachments=&color;
        VkGraphicsPipelineCreateInfo gp{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
        gp.stageCount=2;gp.pStages=modules;
        gp.pVertexInputState=&vin;gp.pInputAssemblyState=&ia;gp.pViewportState=&vp;
        gp.pRasterizationState=&rs;gp.pMultisampleState=&ms;gp.pColorBlendState=&blend;
        gp.layout=layout;gp.renderPass=pass;
        CHECK(vkCreateGraphicsPipelines(d.vk,VK_NULL_HANDLE,1,&gp,nullptr,&pipeline));

        sh.codeSize=sizeof(ordered_cube);sh.pCode=ordered_cube;
        CHECK(vkCreateShaderModule(d.vk,&sh,nullptr,&cubeFs));
        modules[1].module=cubeFs;
        CHECK(vkCreateGraphicsPipelines(d.vk,VK_NULL_HANDLE,1,&gp,nullptr,&cubePipeline));

        VkDescriptorPoolSize capacity{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,EyeBuffers*count};
        VkDescriptorPoolCreateInfo pi{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
        pi.maxSets=capacity.descriptorCount;pi.poolSizeCount=1;pi.pPoolSizes=&capacity;
        CHECK(vkCreateDescriptorPool(d.vk,&pi,nullptr,&pool));
        VkDescriptorSetLayout layouts[count];
        for(auto &item:layouts)item=d.dsl;
        for(auto &sc:output) {
            sc.width=size.width;sc.height=size.height;
            if(!images(&sc,0))return false;
        }
        for(unsigned i=0;i<EyeBuffers;++i) {
            auto &slot=slots[i];
            VkCommandBufferAllocateInfo ai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
            ai.commandPool=d.pool;ai.commandBufferCount=1;
            CHECK(vkAllocateCommandBuffers(d.vk,&ai,&slot.frame.cmd));
            VkFenceCreateInfo fi{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
            fi.flags=VK_FENCE_CREATE_SIGNALED_BIT;
            CHECK(vkCreateFence(d.vk,&fi,nullptr,&slot.frame.fence));
            VkDescriptorSetAllocateInfo ds{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
            ds.descriptorPool=pool;ds.descriptorSetCount=count;ds.pSetLayouts=layouts;
            CHECK(vkAllocateDescriptorSets(d.vk,&ds,slot.input));
            for(int e=0;e<2;++e) {
                VkFramebufferCreateInfo ci{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
                ci.renderPass=pass;ci.attachmentCount=1;ci.pAttachments=&output[e].views[i];
                ci.width=size.width;ci.height=size.height;ci.layers=1;
                CHECK(vkCreateFramebuffer(d.vk,&ci,nullptr,&slot.fb[e]));
            }
        }
        LOG("XR_ORDERED Vulkan ready slots=%d",EyeBuffers);
        ready=true;
        return true;
    }

    void record(Slot &slot,unsigned index,const PacificLayer &layer,int eye,XrPosef target) {
        Push p{};
        HxSwapchainGfx *sc;
        uint32_t i,slice;
        XrRect2Di rect;
        int blend;
        if(layer.quad) {
            const auto &q=layer.plane;
            if(q.eye!=-1 && q.eye!=eye)return;
            bool curved=q.shape!=HX_SHAPE_QUAD;
            auto pose=curved?hx::compose(hx::inverse(q.pose),target):hx::compose(hx::inverse(target),q.pose);
            if(curved) {
                p.shape[2]=float(q.shape+1);
                p.tangent[0]=q.radius;p.tangent[1]=q.centralAngle;
                p.tangent[2]=q.shape==HX_SHAPE_CYLINDER?q.aspectRatio:q.upperAngle;
                p.tangent[3]=q.lowerAngle;
            }
            p.rot=pose.orientation;
            p.offset[0]=pose.position.x;p.offset[1]=pose.position.y;p.offset[2]=pose.position.z;
            p.shape[0]=q.size.width;p.shape[1]=q.size.height;
            sc=q.swapchain;i=q.imageIndex;slice=q.arraySlice;rect=q.rect;blend=q.blendAlpha;
        } else {
            const auto &v=layer.views[eye];
            p.rot=hx::qmul(hx::qconj(v.pose.orientation),target.orientation);
            float l=tanf(v.fov.angleLeft),r=tanf(v.fov.angleRight);
            float b=tanf(v.fov.angleDown),t=tanf(v.fov.angleUp);
            if(l==r || t==b)return;
            p.shape[2]=1;
            p.tangent[0]=l;p.tangent[1]=b;p.tangent[2]=1.f/(r-l);p.tangent[3]=1.f/(t-b);
            sc=v.swapchain;i=v.imageIndex;slice=v.arraySlice;rect=v.rect;blend=v.blendAlpha;
        }
        p.shape[3]=blend?(layer.straight?2.f:1.f):0.f;
        p.crop[0]=float(rect.offset.x)/sc->width;p.crop[1]=float(rect.offset.y)/sc->height;
        p.crop[2]=float(rect.extent.width)/sc->width;p.crop[3]=float(rect.extent.height)/sc->height;
        auto &set=slot.input[index*2+eye];
        VkDescriptorImageInfo image{d.sampler,slice?sc->second[i]:sc->views[i],Read};
        VkWriteDescriptorSet ds{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        ds.dstSet=set;ds.descriptorCount=1;
        ds.descriptorType=VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;ds.pImageInfo=&image;
        vkUpdateDescriptorSets(d.vk,1,&ds,0,nullptr);
        auto cmd=slot.frame.cmd;
        vkCmdBindPipeline(cmd,VK_PIPELINE_BIND_POINT_GRAPHICS,sc->cube?cubePipeline:pipeline);
        vkCmdBindDescriptorSets(cmd,VK_PIPELINE_BIND_POINT_GRAPHICS,layout,0,1,&set,0,nullptr);
        vkCmdPushConstants(cmd,layout,stages,0,sizeof(p),&p);
        vkCmdDraw(cmd,4,1,0,0);
    }

    bool draw(ANativeWindow *window,const HxComposeView *views,const PacificLayers &batch,uint64_t source) {
        if(!ready && !init())return false;
        bool fresh=source!=seen;
        if(fresh)current=(current+1)%EyeBuffers;
        auto &slot=slots[current];
        HxComposeView v[2]={views[0],views[1]};
        for(int e=0;e<2;++e) {
            v[e].swapchain=&output[e];v[e].imageIndex=current;
            if(fresh && !acquire(&output[e],current))return false;
        }
        if(!fresh)return compose(window,v);
        if(!begin(slot.frame))return false;
        auto cmd=slot.frame.cmd;
        HxSwapchainGfx *chains[count];
        uint32_t indices[count];
        unsigned n=0;
        auto add=[&](HxSwapchainGfx *chain,unsigned index){
            for(unsigned j=0;j<n;++j)if(chains[j]==chain && indices[j]==index)return;
            chains[n]=chain;indices[n]=index;++n;
            change(cmd,chain->images[index],Color,Read,chain->layerCount());
        };
        for(unsigned j=0;j<batch.count;++j) {
            auto &p=batch.items[j];
            if(p.quad)add(p.plane.swapchain,p.plane.imageIndex);
            else for(auto &view:p.views)add(view.swapchain,view.imageIndex);
        }
        for(int e=0;e<2;++e) {
            VkClearValue clear{};
            VkRenderPassBeginInfo rp{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
            rp.renderPass=pass;rp.framebuffer=slot.fb[e];rp.renderArea.extent=size;
            rp.clearValueCount=1;rp.pClearValues=&clear;
            vkCmdBeginRenderPass(cmd,&rp,VK_SUBPASS_CONTENTS_INLINE);
            for(unsigned j=0;j<batch.count;++j)record(slot,j,batch.items[j],e,v[e].pose);
            vkCmdEndRenderPass(cmd);
        }
        for(unsigned j=0;j<n;++j)change(cmd,chains[j]->images[indices[j]],Read,Color,chains[j]->layerCount());
        if(!submit(slot.frame,VK_NULL_HANDLE) || !compose(window,v))return false;
        // Both submits use the same queue. The dependent warp fence also
        // covers all shader reads from the original application images.
        for(unsigned j=0;j<n;++j) {
            chains[j]->owner[indices[j]]=output[0].owner[current];
            chains[j]->serial[indices[j]]=output[0].serial[current];
        }
        seen=source;
        return true;
    }

    void stop() {
        if(!layout && !pass)return;
        for(auto &slot:slots) {
            for(auto fb:slot.fb)vkDestroyFramebuffer(d.vk,fb,nullptr);
            vkDestroyFence(d.vk,slot.frame.fence,nullptr);
        }
        vkDestroyDescriptorPool(d.vk,pool,nullptr);
        vkDestroyPipeline(d.vk,pipeline,nullptr);
        vkDestroyPipeline(d.vk,cubePipeline,nullptr);
        vkDestroyShaderModule(d.vk,cubeFs,nullptr);
        vkDestroyPipelineLayout(d.vk,layout,nullptr);
        vkDestroyShaderModule(d.vk,vs,nullptr);
        vkDestroyShaderModule(d.vk,fs,nullptr);
        vkDestroyRenderPass(d.vk,pass,nullptr);
        for(auto &sc:output)destroyImages(&sc);
        *this={};
    }
};
static OrderedVk layered;
