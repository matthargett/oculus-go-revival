// SPDX-License-Identifier: GPL-3.0-only
// Host check for the effect ladder. Draws one stereo frame of Prism with the Vulkan
// shaders built by shaders.py, using the same passes, targets and constants as
// vulkan.cpp, and writes both eyes as raw RGBA. Runs on any desktop Vulkan driver.
//   render BUILD_DIR INNER OUT.rgba      (eyes are 1280x1440, as on the headset)
#include <vulkan/vulkan.h>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#define VK(x) do { VkResult r_=(x); if(r_!=VK_SUCCESS) { fprintf(stderr,"%s = %d\n",#x,int(r_)); exit(1); } } while(0)
struct Frame { float eye[2][4], rot[2][4], tan[2][4], anim[4], opts[4]; };
static VkDevice d; static VkPhysicalDevice gpu;
static const VkFormat format=VK_FORMAT_R8G8B8A8_UNORM;

static std::vector<uint32_t> words(const std::string &path) {
    FILE *f=fopen(path.c_str(),"rb"); if(!f) { perror(path.c_str()); exit(1); }
    std::vector<uint32_t> w; uint32_t x; while(fread(&x,4,1,f)==1) w.push_back(x); fclose(f); return w;
}
static uint32_t memoryType(uint32_t bits,VkMemoryPropertyFlags want) {
    VkPhysicalDeviceMemoryProperties p; vkGetPhysicalDeviceMemoryProperties(gpu,&p);
    for(uint32_t i=0;i<p.memoryTypeCount;++i) if((bits>>i&1) && (p.memoryTypes[i].propertyFlags&want)==want) return i;
    exit(1);
}
struct Image { VkImage image; VkImageView view; VkFramebuffer fb; };
static Image image(uint32_t w,uint32_t h,uint32_t layers,VkImageUsageFlags usage,VkRenderPass pass) {
    Image out{};
    VkImageCreateInfo im{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO}; im.imageType=VK_IMAGE_TYPE_2D; im.format=format;
    im.extent={w,h,1}; im.mipLevels=1; im.arrayLayers=layers; im.samples=VK_SAMPLE_COUNT_1_BIT; im.usage=usage;
    VK(vkCreateImage(d,&im,nullptr,&out.image));
    VkMemoryRequirements req; vkGetImageMemoryRequirements(d,out.image,&req);
    VkMemoryAllocateInfo mem{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO}; mem.allocationSize=req.size;
    mem.memoryTypeIndex=memoryType(req.memoryTypeBits,VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    VkDeviceMemory m; VK(vkAllocateMemory(d,&mem,nullptr,&m)); VK(vkBindImageMemory(d,out.image,m,0));
    VkImageViewCreateInfo view{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO}; view.image=out.image; view.format=format;
    view.viewType=layers>1?VK_IMAGE_VIEW_TYPE_2D_ARRAY:VK_IMAGE_VIEW_TYPE_2D;
    view.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,layers};
    VK(vkCreateImageView(d,&view,nullptr,&out.view));
    VkFramebufferCreateInfo fb{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO}; fb.renderPass=pass; fb.attachmentCount=1;
    fb.pAttachments=&out.view; fb.width=w; fb.height=h; fb.layers=1;
    VK(vkCreateFramebuffer(d,&fb,nullptr,&out.fb));
    return out;
}
static VkRenderPass renderPass(bool multi) {
    VkAttachmentDescription color{}; color.format=format; color.samples=VK_SAMPLE_COUNT_1_BIT;
    color.loadOp=VK_ATTACHMENT_LOAD_OP_DONT_CARE; color.storeOp=VK_ATTACHMENT_STORE_OP_STORE;
    color.stencilLoadOp=VK_ATTACHMENT_LOAD_OP_DONT_CARE; color.stencilStoreOp=VK_ATTACHMENT_STORE_OP_DONT_CARE;
    color.initialLayout=color.finalLayout=VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    VkAttachmentReference ref{0,VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
    VkSubpassDescription sub{}; sub.pipelineBindPoint=VK_PIPELINE_BIND_POINT_GRAPHICS; sub.colorAttachmentCount=1; sub.pColorAttachments=&ref;
    uint32_t mask=3;
    VkRenderPassMultiviewCreateInfo views{VK_STRUCTURE_TYPE_RENDER_PASS_MULTIVIEW_CREATE_INFO};
    views.subpassCount=views.correlationMaskCount=1; views.pViewMasks=views.pCorrelationMasks=&mask;
    VkRenderPassCreateInfo rp{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO}; rp.pNext=multi?&views:nullptr;
    rp.subpassCount=rp.attachmentCount=1; rp.pAttachments=&color; rp.pSubpasses=&sub;
    VkRenderPass pass; VK(vkCreateRenderPass(d,&rp,nullptr,&pass)); return pass;
}
static VkPipeline pipeline(const std::string &dir,const char *vert,const char *frag,VkRenderPass pass,VkPipelineLayout layout,uint32_t w,uint32_t h) {
    VkPipelineShaderStageCreateInfo stages[2]{};
    const char *names[2]={vert,frag};
    for(int i=0;i<2;++i) {
        auto code=words(dir+"/"+names[i]);
        VkShaderModuleCreateInfo info{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO}; info.codeSize=code.size()*4; info.pCode=code.data();
        stages[i].sType=VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO; stages[i].pName="main";
        stages[i].stage=i?VK_SHADER_STAGE_FRAGMENT_BIT:VK_SHADER_STAGE_VERTEX_BIT;
        VK(vkCreateShaderModule(d,&info,nullptr,&stages[i].module));
    }
    VkPipelineVertexInputStateCreateInfo vertex{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    VkPipelineInputAssemblyStateCreateInfo assembly{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
    assembly.topology=VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    VkViewport port{0,0,float(w),float(h),0,1}; VkRect2D rect{{0,0},{w,h}};
    VkPipelineViewportStateCreateInfo viewport{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
    viewport.viewportCount=viewport.scissorCount=1; viewport.pViewports=&port; viewport.pScissors=&rect;
    VkPipelineRasterizationStateCreateInfo raster{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
    raster.polygonMode=VK_POLYGON_MODE_FILL; raster.lineWidth=1;
    VkPipelineMultisampleStateCreateInfo samples{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
    samples.rasterizationSamples=VK_SAMPLE_COUNT_1_BIT;
    VkPipelineColorBlendAttachmentState attachment{}; attachment.colorWriteMask=0xf;
    VkPipelineColorBlendStateCreateInfo blend{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
    blend.attachmentCount=1; blend.pAttachments=&attachment;
    VkGraphicsPipelineCreateInfo ci{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO}; ci.renderPass=pass; ci.layout=layout;
    ci.stageCount=2; ci.pStages=stages; ci.pVertexInputState=&vertex; ci.pInputAssemblyState=&assembly;
    ci.pViewportState=&viewport; ci.pRasterizationState=&raster; ci.pMultisampleState=&samples; ci.pColorBlendState=&blend;
    VkPipeline p; VK(vkCreateGraphicsPipelines(d,VK_NULL_HANDLE,1,&ci,nullptr,&p)); return p;
}

int main(int argc,char **argv) {
    if(argc!=4) { fprintf(stderr,"usage: render BUILD_DIR INNER OUT.rgba\n"); return 2; }
    const std::string dir=argv[1]; const uint32_t width=1280,height=1440,inner=atoi(argv[2]),innerHeight=inner*9/8;
    VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO}; app.apiVersion=VK_API_VERSION_1_1;
    VkInstanceCreateInfo ici{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO}; ici.pApplicationInfo=&app;
    VkInstance inst; VK(vkCreateInstance(&ici,nullptr,&inst));
    uint32_t n=1; vkEnumeratePhysicalDevices(inst,&n,&gpu); if(!n) return 1;
    float priority=1; VkDeviceQueueCreateInfo qi{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO}; qi.queueCount=1; qi.pQueuePriorities=&priority;
    VkPhysicalDeviceMultiviewFeatures multi{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MULTIVIEW_FEATURES}; multi.multiview=VK_TRUE;
    VkDeviceCreateInfo di{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO}; di.pNext=&multi; di.queueCreateInfoCount=1; di.pQueueCreateInfos=&qi;
    VK(vkCreateDevice(gpu,&di,nullptr,&d));
    VkQueue queue; vkGetDeviceQueue(d,0,0,&queue);

    VkDescriptorSetLayoutBinding slot{0,VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,1,VK_SHADER_STAGE_FRAGMENT_BIT,nullptr};
    VkDescriptorSetLayoutCreateInfo sl{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO}; sl.bindingCount=1; sl.pBindings=&slot;
    VkDescriptorSetLayout setLayout; VK(vkCreateDescriptorSetLayout(d,&sl,nullptr,&setLayout));
    VkPushConstantRange push{VK_SHADER_STAGE_FRAGMENT_BIT,0,sizeof(Frame)};
    VkPipelineLayoutCreateInfo pl{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO}; pl.setLayoutCount=pl.pushConstantRangeCount=1;
    pl.pSetLayouts=&setLayout; pl.pPushConstantRanges=&push;
    VkPipelineLayout layout; VK(vkCreatePipelineLayout(d,&pl,nullptr,&layout));
    VkSamplerCreateInfo samp{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO}; samp.magFilter=samp.minFilter=VK_FILTER_LINEAR;
    samp.addressModeU=samp.addressModeV=samp.addressModeW=VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    VkSampler sampler; VK(vkCreateSampler(d,&samp,nullptr,&sampler));
    VkDescriptorPoolSize size{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,2};
    VkDescriptorPoolCreateInfo dp{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO}; dp.maxSets=2; dp.poolSizeCount=1; dp.pPoolSizes=&size;
    VkDescriptorPool pool; VK(vkCreateDescriptorPool(d,&dp,nullptr,&pool));

    VkRenderPass stereoPass=renderPass(true), eyePass=renderPass(false);
    VkPipeline scene=pipeline(dir,"vk_scene_vert.vert.spv","vk_scene_frag.frag.spv",stereoPass,layout,inner,innerHeight);
    VkPipeline bounce=pipeline(dir,"vk_bounce_vert.vert.spv","vk_bounce_frag.frag.spv",stereoPass,layout,inner,innerHeight);
    VkPipeline resolve=pipeline(dir,"vk_resolve_vert.vert.spv","vk_resolve_frag.frag.spv",eyePass,layout,width,height);
    Image stereo[2], eyes[2]; VkDescriptorSet sets[2];
    for(int i=0;i<2;++i) {
        stereo[i]=image(inner,innerHeight,2,VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT|VK_IMAGE_USAGE_SAMPLED_BIT,stereoPass);
        eyes[i]=image(width,height,1,VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT|VK_IMAGE_USAGE_TRANSFER_SRC_BIT,eyePass);
        VkDescriptorSetAllocateInfo sa{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO}; sa.descriptorPool=pool; sa.descriptorSetCount=1; sa.pSetLayouts=&setLayout;
        VK(vkAllocateDescriptorSets(d,&sa,&sets[i]));
        VkDescriptorImageInfo info{sampler,stereo[i].view,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET}; write.dstSet=sets[i]; write.descriptorCount=1;
        write.descriptorType=VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER; write.pImageInfo=&info;
        vkUpdateDescriptorSets(d,1,&write,0,nullptr);
    }
    VkBufferCreateInfo bc{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO}; bc.size=VkDeviceSize(width)*height*8; bc.usage=VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    VkBuffer buffer; VK(vkCreateBuffer(d,&bc,nullptr,&buffer));
    VkMemoryRequirements req; vkGetBufferMemoryRequirements(d,buffer,&req);
    VkMemoryAllocateInfo mem{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO}; mem.allocationSize=req.size;
    mem.memoryTypeIndex=memoryType(req.memoryTypeBits,VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    VkDeviceMemory bm; VK(vkAllocateMemory(d,&mem,nullptr,&bm)); VK(vkBindBufferMemory(d,buffer,bm,0));

    // One fixed frame: eyes 64 mm apart looking down -z, asymmetric frusta, one second into the animation.
    // The same numbers are in render.mjs, with up and down exchanged for WebGPU's top-left origin.
    Frame f{}; const float t=1.f, c=.107f;
    for(int i=0;i<2;++i) {
        f.eye[i][0]=i?.032f:-.032f; f.rot[i][3]=1;
        f.tan[i][0]=-1.f+(i?c:-c); f.tan[i][1]=1.f+(i?c:-c); f.tan[i][2]=-1.05f; f.tan[i][3]=.95f;
    }
    f.anim[0]=cosf(.66f*t); f.anim[1]=sinf(.66f*t); f.anim[2]=cosf(.95f*t); f.anim[3]=sinf(.95f*t);
    f.opts[0]=float(inner)/width; f.opts[1]=float(innerHeight)/height; f.opts[2]=fminf(.5f,.10f*width/inner);

    VkCommandPoolCreateInfo cp{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO}; VkCommandPool cmdPool; VK(vkCreateCommandPool(d,&cp,nullptr,&cmdPool));
    VkCommandBufferAllocateInfo ca{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO}; ca.commandPool=cmdPool; ca.commandBufferCount=1;
    VkCommandBuffer cmd; VK(vkAllocateCommandBuffers(d,&ca,&cmd));
    VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO}; VK(vkBeginCommandBuffer(cmd,&bi));
    auto move=[&](VkImage im,uint32_t layers,VkImageLayout from,VkImageLayout to) {
        VkImageMemoryBarrier b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER}; b.image=im; b.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,layers};
        b.srcQueueFamilyIndex=b.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED; b.oldLayout=from; b.newLayout=to;
        b.srcAccessMask=VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT; b.dstAccessMask=VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT|VK_ACCESS_SHADER_READ_BIT|VK_ACCESS_TRANSFER_READ_BIT;
        vkCmdPipelineBarrier(cmd,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,0,0,nullptr,0,nullptr,1,&b);
    };
    auto pass=[&](VkPipeline p,VkRenderPass rp,const Image &target,uint32_t w,uint32_t h,int eye) {
        VkRenderPassBeginInfo begin{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO}; begin.renderPass=rp; begin.framebuffer=target.fb; begin.renderArea.extent={w,h};
        vkCmdBeginRenderPass(cmd,&begin,VK_SUBPASS_CONTENTS_INLINE);
        vkCmdBindPipeline(cmd,VK_PIPELINE_BIND_POINT_GRAPHICS,p);
        Frame constants=f;
        if(p!=scene) {
            constants.opts[3]=float(eye);
            vkCmdBindDescriptorSets(cmd,VK_PIPELINE_BIND_POINT_GRAPHICS,layout,0,1,&sets[eye>=0?1:0],0,nullptr);
        }
        vkCmdPushConstants(cmd,layout,VK_SHADER_STAGE_FRAGMENT_BIT,0,sizeof constants,&constants);
        vkCmdDraw(cmd,3,1,0,0);
        vkCmdEndRenderPass(cmd);
    };
    for(int i=0;i<2;++i) {
        move(stereo[i].image,2,VK_IMAGE_LAYOUT_UNDEFINED,VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
        pass(i?bounce:scene,stereoPass,stereo[i],inner,innerHeight,-1);
        move(stereo[i].image,2,VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    }
    for(int i=0;i<2;++i) {
        move(eyes[i].image,1,VK_IMAGE_LAYOUT_UNDEFINED,VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
        pass(resolve,eyePass,eyes[i],width,height,i);
        move(eyes[i].image,1,VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
        VkBufferImageCopy region{}; region.bufferOffset=VkDeviceSize(i)*width*height*4;
        region.imageSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1}; region.imageExtent={width,height,1};
        vkCmdCopyImageToBuffer(cmd,eyes[i].image,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,buffer,1,&region);
    }
    VK(vkEndCommandBuffer(cmd));
    VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO}; submit.commandBufferCount=1; submit.pCommandBuffers=&cmd;
    VK(vkQueueSubmit(queue,1,&submit,VK_NULL_HANDLE)); VK(vkQueueWaitIdle(queue));
    void *map; VK(vkMapMemory(d,bm,0,VK_WHOLE_SIZE,0,&map));
    FILE *out=fopen(argv[3],"wb"); if(!out || fwrite(map,1,size_t(width)*height*8,out)!=size_t(width)*height*8) return 1;
    fclose(out);
    return 0;
}
