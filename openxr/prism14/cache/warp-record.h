// SPDX-License-Identifier: GPL-3.0-only
// Included from the private Pacific warp diagnostic. The render pass and
// descriptor views are immutable until the matching fence signals.
static bool replayRecord(Replay &r,uint32_t key,uint32_t index,const HxComposeView *v) {
    auto &s=screen;
    auto &target=s.images[index];
    if(!r.cmd) {
        VkCommandBufferAllocateInfo ai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
        ai.commandPool=d.pool;ai.commandBufferCount=1;
        CHECK(vkAllocateCommandBuffers(d.vk,&ai,&r.cmd));
        VkDescriptorSetLayout layouts[2]={d.dsl,d.dsl};
        VkDescriptorSetAllocateInfo ds{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
        ds.descriptorPool=d.descriptors;ds.descriptorSetCount=2;ds.pSetLayouts=layouts;
        CHECK(vkAllocateDescriptorSets(d.vk,&ds,r.eye));
    }
    auto cmd=r.cmd;
    CHECK(vkResetCommandBuffer(cmd,0));
    VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    CHECK(vkBeginCommandBuffer(cmd,&begin));
    VkImage eye[2]{};
    for(int e=0;e<2;++e) {
        auto *sc=v[e].swapchain;
        uint32_t i=v[e].imageIndex;
        eye[e]=sc->images[i];
        r.view[e]=sc->views[i];
        VkDescriptorImageInfo image{d.sampler,r.view[e],Read};
        VkWriteDescriptorSet ds{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        ds.dstSet=r.eye[e];ds.descriptorCount=1;
        ds.descriptorType=VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;ds.pImageInfo=&image;
        vkUpdateDescriptorSets(d.vk,1,&ds,0,nullptr);
        if(!e || eye[0]!=eye[1])change(cmd,eye[e],Color,Read);
    }
    VkRenderPassBeginInfo pass{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
    pass.renderPass=s.pass;pass.framebuffer=target.fb;pass.renderArea.extent=s.size;
    vkCmdBeginRenderPass(cmd,&pass,VK_SUBPASS_CONTENTS_INLINE);
    vkCmdBindPipeline(cmd,VK_PIPELINE_BIND_POINT_GRAPHICS,s.pipeline);
    vkCmdBindIndexBuffer(cmd,d.mesh,sizeof(optics::mesh),VK_INDEX_TYPE_UINT16);
    int width=s.size.width,height=s.size.height;
    bool portrait=width<height;
    for(int e=0;e<2;++e) {
        int x=portrait?0:e*width/2, y=portrait?e*height/2:0;
        uint32_t ew=portrait?width:(e?width-width/2:width/2),eh=portrait?(e?height-height/2:height/2):height;
        VkViewport vp{float(x),float(y),float(ew),float(eh),0,1};
        VkRect2D rect{{x,y},{ew,eh}};
        vkCmdSetViewport(cmd,0,1,&vp);
        vkCmdSetScissor(cmd,0,1,&rect);
        vkCmdBindDescriptorSets(cmd,VK_PIPELINE_BIND_POINT_GRAPHICS,d.layout,0,1,&r.eye[e],0,nullptr);
        d.uniforms.bind(cmd,d.layout,2*key+e);
        VkDeviceSize offset=e*sizeof(optics::mesh[0]);
        vkCmdBindVertexBuffers(cmd,0,1,&d.mesh,&offset);
        vkCmdDrawIndexed(cmd,6144,1,0,0,0);
    }
    vkCmdEndRenderPass(cmd);
    for(int e=0;e<2;++e)if(!e || eye[0]!=eye[1])change(cmd,eye[e],Read,Color);
    Capture::barrier(cmd,target.image,Color,VK_IMAGE_LAYOUT_PRESENT_SRC_KHR);
    CHECK(vkEndCommandBuffer(cmd));
    r.valid=true;
    ++d.recorded;
    return true;
}

static bool replaySubmit(Frame &f,uint32_t index,const HxComposeView *v) {
    auto &s=screen;
    if(index>=MaxImages || v[0].imageIndex>=EyeBuffers || v[1].imageIndex>=EyeBuffers)return false;
    uint32_t key=EyeBuffers*index+v[0].imageIndex;
    auto &r=d.replay[key];
    // The Android window image can be reacquired before its fence signals.
    // A live slot still owns the UBO range, descriptors and command buffer.
    if(r.owner && !warp::retired(d.cursor,r.serial,sizeof(d.frames)/sizeof(*d.frames)))
        CHECK(vkWaitForFences(d.vk,1,&r.owner,VK_TRUE,TimeoutNs));
    if(!r.valid || r.view[0]!=v[0].swapchain->views[v[0].imageIndex] ||
                   r.view[1]!=v[1].swapchain->views[v[1].imageIndex])
        if(!replayRecord(r,key,index,v))return false;

    // Sample after CPU waits and any cold recordings, even for reused eyes.
    warp::late(v);
    for(int e=0;e<2;++e) {
        const auto &rect=v[e].rect;
        const auto *sc=v[e].swapchain;
        Params p{float(rect.offset.x)/sc->width,float(rect.offset.y)/sc->height,
                 float(rect.extent.width)/sc->width,float(rect.extent.height)/sc->height,
                 warp::rotation(e),s.size.width<s.size.height?1:0,warp::gain()};
#ifdef PACIFIC_WARP_UNIFORMS
        // The fragment shader needs the crop center and half extents.
        // Reserve negative half-width for the validated fast projection.
#ifdef PACIFIC_UNIFORM_PROJECTION
        const auto &q=p.q;
        const bool full=p.x==0 && p.y==0 && p.w==1 && p.h==1;
        const bool fast=full && q.x*q.x + q.y*q.y + q.z*q.z <= 0.000036f;
#endif
        p.w*=.5f;p.h*=.5f;p.x+=p.w;p.y+=p.h;
#ifdef PACIFIC_UNIFORM_PROJECTION
        if(fast)p.w=-1.0f;
#endif
#endif
        d.uniforms.write(2*key+e,p);
    }
    if(!submit(f,s.images[index].ready,r.cmd))return false;
    r.owner=f.fence;
    r.serial=d.cursor+1;
    if(r.serial%256==0)LOG("XR_REPLAY api=warp recorded=%u submitted=%llu",
                           d.recorded,(unsigned long long)r.serial);
    return true;
}
