// SPDX-License-Identifier: Apache-2.0
// Test the real Android Vulkan loader with two differently ordered vertex streams.
#include <android/log.h>
#include <jni.h>
#include <vulkan/vulkan.h>
#include <cstdint>
#include <cstring>
#include <vector>

#ifdef PACIFIC_LINE_TEST
constexpr auto tag="PacificLineTest";
#else
constexpr auto tag="PacificPVTest";
#endif
#define LOG(...) __android_log_print(ANDROID_LOG_INFO,tag,__VA_ARGS__)
#define TRY(call) do {auto result=(call); if(result!=VK_SUCCESS){LOG("%s: %d",#call,result);return false;}}while(0)
namespace {
constexpr uint32_t vs[]=
#include "vert.inc"
;
constexpr uint32_t fs[]=
#include "frag.inc"
;
constexpr uint32_t cols=6,rows=4,tile=32,width=cols*tile,height=rows*tile,bytes=width*height*4;
#ifdef PACIFIC_LINE_TEST
constexpr uint16_t indices[]={1,0};
#else
constexpr uint16_t indices[]={0,1,0xffff,2,0,1};
#endif
constexpr uint32_t modes[]={0,2,1,2,0,1}; // omitted, explicit first, explicit last
constexpr auto format=VK_FORMAT_R8G8B8A8_UNORM;
constexpr auto name=VK_EXT_PROVOKING_VERTEX_EXTENSION_NAME;

struct Probe {
    VkInstance instance{};
    VkPhysicalDevice gpu{};
    VkPhysicalDeviceMemoryProperties memory{};
    uint32_t family=0;
    VkDevice device{};
    VkQueue queue{};
#ifdef PACIFIC_LINE_TEST
    VkSampleCountFlagBits samples{};
    VkImage multi{};
    VkImageView multiView{};
    VkDeviceMemory multiMemory{};
#endif
    VkImage image{};
    VkImageView view{};
    VkDeviceMemory imageMemory{},staging{};
    VkBuffer buffer{};
    void *mapped=nullptr;
    VkRenderPass pass{};
    VkFramebuffer fb{};
    VkPipelineLayout layout{};
    VkPipelineCache cache{};
    VkShaderModule vertex{},fragment{};
    VkCommandPool pool{};
    VkPipeline pipelines[3]{};
    VkFence fence{};
    bool pending=false;
    ~Probe(){
        if(pending)return; // A hung GPU remains isolated in this disposable test process.
        if(device) {
            vkDestroyFence(device,fence,nullptr);
            vkDestroyCommandPool(device,pool,nullptr);
            for(auto p:pipelines)vkDestroyPipeline(device,p,nullptr);
            vkDestroyPipelineCache(device,cache,nullptr);
            vkDestroyPipelineLayout(device,layout,nullptr);
            vkDestroyShaderModule(device,vertex,nullptr);
            vkDestroyShaderModule(device,fragment,nullptr);
            vkDestroyFramebuffer(device,fb,nullptr);
            vkDestroyRenderPass(device,pass,nullptr);
#ifdef PACIFIC_LINE_TEST
            vkDestroyImageView(device,multiView,nullptr);
            vkDestroyImage(device,multi,nullptr);
            vkFreeMemory(device,multiMemory,nullptr);
#endif
            vkDestroyImageView(device,view,nullptr);
            vkDestroyImage(device,image,nullptr);
            vkFreeMemory(device,imageMemory,nullptr);
            if(mapped)vkUnmapMemory(device,staging);
            vkDestroyBuffer(device,buffer,nullptr);
            vkFreeMemory(device,staging,nullptr);
            vkDestroyDevice(device,nullptr);
        }
        if(instance)vkDestroyInstance(instance,nullptr);
    }

    bool init() {
        VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
        app.pApplicationName=tag;app.apiVersion=VK_API_VERSION_1_1;
        VkInstanceCreateInfo ci{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
        ci.pApplicationInfo=&app;
        const char *ext=VK_KHR_GET_PHYSICAL_DEVICE_PROPERTIES_2_EXTENSION_NAME;
        ci.enabledExtensionCount=1;ci.ppEnabledExtensionNames=&ext;
        TRY(vkCreateInstance(&ci,nullptr,&instance));
        uint32_t n=1;
        TRY(vkEnumeratePhysicalDevices(instance,&n,&gpu));
        if(!gpu)return false;
        TRY(vkEnumerateDeviceExtensionProperties(gpu,nullptr,&n,nullptr));
        std::vector<VkExtensionProperties> list(n);
        TRY(vkEnumerateDeviceExtensionProperties(gpu,nullptr,&n,list.data()));
#ifdef PACIFIC_LINE_TEST
        bool hasLines=false;
        for(const auto &entry:list)
            if(!strcmp(entry.extensionName,VK_EXT_LINE_RASTERIZATION_EXTENSION_NAME))hasLines=true;
        if(!hasLines){LOG("line extension missing");return false;}
#endif
        unsigned found=0;
        for(const auto &entry:list) if(!strcmp(name,entry.extensionName)&&entry.specVersion==1)++found;
        LOG("reported=%u matched=%u",n,found);
        if(found!=1)return false;
        VkPhysicalDeviceProvokingVertexFeaturesEXT pv{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROVOKING_VERTEX_FEATURES_EXT};
        VkPhysicalDeviceProvokingVertexPropertiesEXT pp{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROVOKING_VERTEX_PROPERTIES_EXT};
#ifdef PACIFIC_LINE_TEST
        VkPhysicalDeviceLineRasterizationFeaturesEXT lf{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_LINE_RASTERIZATION_FEATURES_EXT};
        VkPhysicalDeviceLineRasterizationPropertiesEXT lp{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_LINE_RASTERIZATION_PROPERTIES_EXT};
        pv.pNext=&lf;
        pp.pNext=&lp;
#endif
        VkPhysicalDeviceFeatures2 f{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2,&pv};
        VkPhysicalDeviceProperties2 p{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2,&pp};
        auto khrF=reinterpret_cast<PFN_vkGetPhysicalDeviceFeatures2KHR>(
            vkGetInstanceProcAddr(instance,"vkGetPhysicalDeviceFeatures2KHR"));
        auto khrP=reinterpret_cast<PFN_vkGetPhysicalDeviceProperties2KHR>(
            vkGetInstanceProcAddr(instance,"vkGetPhysicalDeviceProperties2KHR"));
        if(!khrF||!khrP)return false;
        for(unsigned khr=0;khr<2;++khr){
            pv.provokingVertexLast=pp.provokingVertexModePerPipeline=VK_FALSE;
#ifdef PACIFIC_LINE_TEST
            lf.bresenhamLines=lp.lineSubPixelPrecisionBits=0;
#endif
            (khr?khrF:vkGetPhysicalDeviceFeatures2)(gpu,&f);
            (khr?khrP:vkGetPhysicalDeviceProperties2)(gpu,&p);
            LOG("khr=%u gpu=%s last=%u perPipeline=%u xfb=%u fanXfb=%u",khr,p.properties.deviceName,
                pv.provokingVertexLast,pp.provokingVertexModePerPipeline,pv.transformFeedbackPreservesProvokingVertex,
                pp.transformFeedbackPreservesTriangleFanProvokingVertex);
#ifdef PACIFIC_LINE_TEST
            LOG("bresenham=%u bits=%u strict=%u wide=%u",lf.bresenhamLines,lp.lineSubPixelPrecisionBits,p.properties.limits.strictLines,f.features.wideLines);
            if(!lf.bresenhamLines||!lp.lineSubPixelPrecisionBits)return false;
#endif
            if(!pv.provokingVertexLast||!pp.provokingVertexModePerPipeline)return false;
        }
        vkGetPhysicalDeviceMemoryProperties(gpu,&memory);
        vkGetPhysicalDeviceQueueFamilyProperties(gpu,&n,nullptr);
        std::vector<VkQueueFamilyProperties> families(n);
        vkGetPhysicalDeviceQueueFamilyProperties(gpu,&n,families.data());
        while(family<n && !(families[family].queueFlags&VK_QUEUE_GRAPHICS_BIT))++family;
        if(family==n)return false;
        float priority=1;
        VkDeviceQueueCreateInfo q{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
        q.queueFamilyIndex=family;q.queueCount=1;q.pQueuePriorities=&priority;
        pv.transformFeedbackPreservesProvokingVertex=VK_FALSE;
        VkDeviceCreateInfo dc{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,&pv};
#ifdef PACIFIC_LINE_TEST
        const char *names[]={name,VK_EXT_LINE_RASTERIZATION_EXTENSION_NAME};
        dc.queueCreateInfoCount=1;dc.pQueueCreateInfos=&q;dc.enabledExtensionCount=2;dc.ppEnabledExtensionNames=names;
        TRY(vkCreateDevice(gpu,&dc,nullptr,&device));
        if(!vkGetDeviceProcAddr(device,"vkCmdSetLineStippleEXT")){LOG("missing line dispatch");return false;}
#else
        dc.queueCreateInfoCount=1;dc.pQueueCreateInfos=&q;dc.enabledExtensionCount=1;dc.ppEnabledExtensionNames=&name;
        TRY(vkCreateDevice(gpu,&dc,nullptr,&device));
#endif
        vkGetDeviceQueue(device,family,0,&queue);
        return true;
    }

    bool allocate(VkMemoryRequirements req,VkMemoryPropertyFlags flags,VkDeviceMemory &out){
        VkMemoryAllocateInfo a{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
        a.allocationSize=req.size;
        for(uint32_t i=0;i<memory.memoryTypeCount;++i)
            if((req.memoryTypeBits&(1u<<i)) && (memory.memoryTypes[i].propertyFlags&flags)==flags){
                a.memoryTypeIndex=i;
                TRY(vkAllocateMemory(device,&a,nullptr,&out));
                return true;
            }
        return false;
    }
    bool setup(){
        VkImageCreateInfo ic{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
        ic.imageType=VK_IMAGE_TYPE_2D;ic.format=format;ic.extent={width,height,1};
        ic.mipLevels=1;ic.arrayLayers=1;ic.samples=VK_SAMPLE_COUNT_1_BIT;
        ic.usage=VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT|VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
        TRY(vkCreateImage(device,&ic,nullptr,&image));
        VkMemoryRequirements req{};
        vkGetImageMemoryRequirements(device,image,&req);
        if(!allocate(req,VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT,imageMemory))return false;
        TRY(vkBindImageMemory(device,image,imageMemory,0));
        VkImageViewCreateInfo vi{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        vi.image=image;vi.viewType=VK_IMAGE_VIEW_TYPE_2D;vi.format=format;
        vi.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
        TRY(vkCreateImageView(device,&vi,nullptr,&view));
#ifdef PACIFIC_LINE_TEST
        if(samples!=VK_SAMPLE_COUNT_1_BIT){
            ic.samples=samples;
            ic.usage=VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
            TRY(vkCreateImage(device,&ic,nullptr,&multi));
            vkGetImageMemoryRequirements(device,multi,&req);
            if(!allocate(req,VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT,multiMemory))return false;
            TRY(vkBindImageMemory(device,multi,multiMemory,0));
            vi.image=multi;
            TRY(vkCreateImageView(device,&vi,nullptr,&multiView));
        }
#endif
        VkBufferCreateInfo bc{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
        bc.usage=VK_BUFFER_USAGE_TRANSFER_DST_BIT|VK_BUFFER_USAGE_INDEX_BUFFER_BIT;
        bc.size=bytes+sizeof(indices);
        TRY(vkCreateBuffer(device,&bc,nullptr,&buffer));
        vkGetBufferMemoryRequirements(device,buffer,&req);
        if(!allocate(req,VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,staging))return false;
        TRY(vkBindBufferMemory(device,buffer,staging,0));
        TRY(vkMapMemory(device,staging,0,bc.size,0,&mapped));
        memcpy(static_cast<uint8_t *>(mapped)+bytes,indices,sizeof(indices));
        VkAttachmentDescription a{};
        a.format=format;a.samples=VK_SAMPLE_COUNT_1_BIT;
        a.loadOp=VK_ATTACHMENT_LOAD_OP_CLEAR;a.storeOp=VK_ATTACHMENT_STORE_OP_STORE;
        a.stencilLoadOp=VK_ATTACHMENT_LOAD_OP_DONT_CARE;a.stencilStoreOp=VK_ATTACHMENT_STORE_OP_DONT_CARE;
        a.finalLayout=VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
        VkAttachmentReference ref{0,VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
        VkSubpassDescription sub{};
        sub.pipelineBindPoint=VK_PIPELINE_BIND_POINT_GRAPHICS;
        sub.colorAttachmentCount=1;sub.pColorAttachments=&ref;
        VkSubpassDependency dep{0,VK_SUBPASS_EXTERNAL,VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
              VK_PIPELINE_STAGE_TRANSFER_BIT,VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,VK_ACCESS_TRANSFER_READ_BIT,0};
        VkRenderPassCreateInfo rc{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
#ifdef PACIFIC_LINE_TEST
        VkAttachmentDescription descriptions[]={a,a};
        VkAttachmentReference resolve{1,VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
        if(multi){
            sub.pResolveAttachments=&resolve;
            descriptions[0].samples=samples;
            descriptions[0].storeOp=VK_ATTACHMENT_STORE_OP_DONT_CARE;
            descriptions[0].finalLayout=VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
            descriptions[1].loadOp=VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        }
        rc.attachmentCount=multi?2:1;rc.pAttachments=descriptions;
#else
        rc.attachmentCount=1;rc.pAttachments=&a;
#endif
        rc.subpassCount=1;rc.pSubpasses=&sub;
        rc.dependencyCount=1;rc.pDependencies=&dep;
        TRY(vkCreateRenderPass(device,&rc,nullptr,&pass));
        VkFramebufferCreateInfo fc{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
#ifdef PACIFIC_LINE_TEST
        VkImageView views[]={multiView,view};
        fc.renderPass=pass;fc.attachmentCount=rc.attachmentCount;fc.pAttachments=multi?views:&view;
#else
        fc.renderPass=pass;fc.attachmentCount=1;fc.pAttachments=&view;
#endif
        fc.width=width;fc.height=height;fc.layers=1;
        TRY(vkCreateFramebuffer(device,&fc,nullptr,&fb));
        VkCommandPoolCreateInfo pc{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
        pc.queueFamilyIndex=family;
        TRY(vkCreateCommandPool(device,&pc,nullptr,&pool));
        VkShaderModuleCreateInfo sc{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
        sc.pCode=vs;sc.codeSize=sizeof(vs);
        TRY(vkCreateShaderModule(device,&sc,nullptr,&vertex));
        sc.pCode=fs;sc.codeSize=sizeof(fs);
        TRY(vkCreateShaderModule(device,&sc,nullptr,&fragment));
        VkPipelineLayoutCreateInfo lc{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
        TRY(vkCreatePipelineLayout(device,&lc,nullptr,&layout));
        VkPipelineCacheCreateInfo cc{VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO};
        TRY(vkCreatePipelineCache(device,&cc,nullptr,&cache));
        VkFenceCreateInfo f{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
        TRY(vkCreateFence(device,&f,nullptr,&fence));
        return true;
    }

    bool build(PFN_vkCreateGraphicsPipelines create,bool strip){
        VkPipelineShaderStageCreateInfo shaders[]={
            {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,nullptr,0,VK_SHADER_STAGE_VERTEX_BIT,vertex,"main"},
            {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,nullptr,0,VK_SHADER_STAGE_FRAGMENT_BIT,fragment,"main"}};
        VkPipelineVertexInputStateCreateInfo vi{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
        VkPipelineInputAssemblyStateCreateInfo ia{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
#ifdef PACIFIC_LINE_TEST
        ia.topology=strip?VK_PRIMITIVE_TOPOLOGY_LINE_STRIP:VK_PRIMITIVE_TOPOLOGY_LINE_LIST;
#else
        ia.topology=strip?VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP:VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
#endif
        ia.primitiveRestartEnable=strip;
        VkPipelineViewportStateCreateInfo vp{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
        vp.viewportCount=vp.scissorCount=1;
        VkPipelineMultisampleStateCreateInfo ms{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
#ifdef PACIFIC_LINE_TEST
        ms.rasterizationSamples=samples;
#else
        ms.rasterizationSamples=VK_SAMPLE_COUNT_1_BIT;
#endif
        VkPipelineColorBlendAttachmentState at{};
        at.colorWriteMask=0xf;
        VkPipelineColorBlendStateCreateInfo blend{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
        blend.attachmentCount=1;blend.pAttachments=&at;
#ifdef PACIFIC_LINE_TEST
        const VkDynamicState states[]={VK_DYNAMIC_STATE_VIEWPORT,VK_DYNAMIC_STATE_SCISSOR,VK_DYNAMIC_STATE_LINE_WIDTH};
        VkPipelineDynamicStateCreateInfo dyn{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
        dyn.dynamicStateCount=strip?3:2;dyn.pDynamicStates=states;
        VkPipelineRasterizationProvokingVertexStateCreateInfoEXT mode[3]{};
        VkPipelineRasterizationLineStateCreateInfoEXT lines[3]{};
#else
        const VkDynamicState states[]={VK_DYNAMIC_STATE_VIEWPORT,VK_DYNAMIC_STATE_SCISSOR};
        VkPipelineDynamicStateCreateInfo dyn{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
        dyn.dynamicStateCount=2;dyn.pDynamicStates=states;
        VkPipelineRasterizationProvokingVertexStateCreateInfoEXT mode[3]{};
#endif
        VkPipelineRasterizationStateCreateInfo rs[3]{};
        VkGraphicsPipelineCreateInfo info[3]{};
        for(unsigned i=0;i<3;++i){
            mode[i].sType=VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_PROVOKING_VERTEX_STATE_CREATE_INFO_EXT;
            mode[i].provokingVertexMode=i==2?VK_PROVOKING_VERTEX_MODE_LAST_VERTEX_EXT:VK_PROVOKING_VERTEX_MODE_FIRST_VERTEX_EXT;
            rs[i].sType=VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
#ifdef PACIFIC_LINE_TEST
            lines[i].sType=VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_LINE_STATE_CREATE_INFO_EXT;
            lines[i].lineRasterizationMode=VK_LINE_RASTERIZATION_MODE_BRESENHAM_EXT;
            lines[i].pNext=&mode[i];
            rs[i].pNext=i?&lines[i]:nullptr;
#else
            rs[i].pNext=i?&mode[i]:nullptr;
#endif
            rs[i].lineWidth=1;
            auto &p=info[i];
            p.sType=VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
            p.stageCount=2;p.pStages=shaders;p.pVertexInputState=&vi;p.pInputAssemblyState=&ia;
            p.pViewportState=&vp;p.pRasterizationState=&rs[i];p.pMultisampleState=&ms;
            p.pColorBlendState=&blend;p.pDynamicState=&dyn;p.layout=layout;p.renderPass=pass;
        }
        TRY(create(device,cache,3,info,nullptr,pipelines));
        return true;
    }

    bool render(unsigned entry,bool strip){
        VkCommandBufferAllocateInfo ac{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
        ac.commandPool=pool;ac.commandBufferCount=1;
        VkCommandBuffer cmd{};
        TRY(vkAllocateCommandBuffers(device,&ac,&cmd));
        VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        TRY(vkBeginCommandBuffer(cmd,&begin));
        VkClearValue clear{};
        clear.color.float32[3]=1;
        VkRenderPassBeginInfo rp{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
        rp.renderPass=pass;rp.framebuffer=fb;rp.renderArea.extent={width,height};
        rp.clearValueCount=1;rp.pClearValues=&clear;
        vkCmdBeginRenderPass(cmd,&rp,VK_SUBPASS_CONTENTS_INLINE);
        vkCmdBindIndexBuffer(cmd,buffer,bytes,VK_INDEX_TYPE_UINT16);
        for(unsigned i=0;i<cols*rows;++i){
            uint32_t x=i%cols*tile,y=i/cols*tile;
            VkViewport vp{float(x),float(y),tile,tile,0,1};
            VkRect2D rect{{int32_t(x),int32_t(y)},{tile,tile}};
            vkCmdBindPipeline(cmd,VK_PIPELINE_BIND_POINT_GRAPHICS,pipelines[modes[(i+i/cols+entry)%cols]]);
            vkCmdSetViewport(cmd,0,1,&vp);
            vkCmdSetScissor(cmd,0,1,&rect);
#ifdef PACIFIC_LINE_TEST
            if(strip)vkCmdSetLineWidth(cmd,1.0f);
            if(i/cols%2)vkCmdDrawIndexed(cmd,2,1,0,0,0);
            else vkCmdDraw(cmd,2,1,0,0);
#else
            if(i/cols%2)vkCmdDrawIndexed(cmd,strip?6:3,1,strip?0:3,0,0);
            else vkCmdDraw(cmd,3,1,0,0);
#endif
        }
        vkCmdEndRenderPass(cmd);
        VkBufferImageCopy copy{};
        copy.imageSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1};copy.imageExtent={width,height,1};
        vkCmdCopyImageToBuffer(cmd,image,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,buffer,1,&copy);
        VkMemoryBarrier barrier{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
        barrier.srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;barrier.dstAccessMask=VK_ACCESS_HOST_READ_BIT;
        vkCmdPipelineBarrier(cmd,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_HOST_BIT,0,1,&barrier,0,nullptr,0,nullptr);
        TRY(vkEndCommandBuffer(cmd));
        VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
        submit.commandBufferCount=1;submit.pCommandBuffers=&cmd;
        TRY(vkResetFences(device,1,&fence));
        memset(mapped,0x55,bytes);
        TRY(vkQueueSubmit(queue,1,&submit,fence));
        pending=true;
        TRY(vkWaitForFences(device,1,&fence,VK_TRUE,3000000000ull));
        pending=false;
        vkFreeCommandBuffers(device,pool,1,&cmd);
#ifdef PACIFIC_LINE_TEST
        unsigned bad[2][3]{},total=0,lit[3]{},partial[3]{};
#else
        unsigned bad[2][3]{},total=0;
#endif
        for(int y=0;y<int(height);++y)for(int x=0;x<int(width);++x){
            unsigned row=y/tile,mode=modes[(x/tile+row+entry)%cols];
            int u=2*(x%tile)+1,v=2*(y%tile)+1;
#ifdef PACIFIC_LINE_TEST
            // 24 pixels in X and 14 in Y. A diamond hit is equivalent to
            // vertical offset below half a pixel on this shallow line.
            int dx=u-8,dy=v-10;
            int cross=24*dy-14*dx,dot=24*dx+14*dy;
            bool inside=mode?(dx>0&&dx<48&&abs(cross)<24):
                (dot>0&&dot<1544&&cross*cross<772);
            unsigned index=row%2?(mode==2?0:1):(mode==2?1:0);
            const uint8_t *pixel=static_cast<uint8_t *>(mapped)+(y*width+x)*4;
            if(pixel[0]||pixel[1]||pixel[2])++lit[mode];
#else
            bool inside=v>=8 && v<=56 && 2*abs(u-32)<56-v;
            unsigned index=row%2?(mode==2?1:2):(mode==2?2:0);
            const uint8_t *pixel=static_cast<uint8_t *>(mapped)+(y*width+x)*4;
#endif
            uint8_t expected[4]={0,0,0,255};
            if(inside)expected[index]=255;
#ifdef PACIFIC_LINE_TEST
            if(!mode && multi) {
                // Vulkan standard sample locations in eighths of a pixel.
                constexpr int locations[][2]={{6,6},{2,2},{3,1},{7,3},{1,5},{5,7}};
                unsigned covered=0;
                for(unsigned j=0;j<unsigned(samples);++j){
                    const auto &pt=locations[j+(samples==VK_SAMPLE_COUNT_4_BIT?2:0)];
                    int sx=8*(x%tile)-32+pt[0],sy=8*(y%tile)-40+pt[1];
                    int dist=24*sy-14*sx,along=24*sx+14*sy;
                    if(along>0 && along<8*772 && dist*dist<16*772)++covered;
                }
                expected[index]=(255*covered+unsigned(samples)/2)/unsigned(samples);
            }
            if(pixel[index]>0 && pixel[index]<255)++partial[mode];
            bool valid=true;
            for(unsigned c=0;c<4;++c) {
                int tolerance=(expected[c]>0 && expected[c]<255)?1:0;
                if(abs(int(pixel[c])-int(expected[c]))>tolerance)valid=false;
            }
            if(!valid){
#else
            if(memcmp(pixel,expected,4)) {
#endif
                ++bad[row%2][mode];
                if(total++==0)LOG("first mismatch %d,%d mode=%u actual=%02x%02x%02x%02x",x,y,mode,pixel[0],pixel[1],pixel[2],pixel[3]);
            }
        }
#ifdef PACIFIC_LINE_TEST
        LOG("samples=%u partial=%u/%u/%u",unsigned(samples),partial[0],partial[1],partial[2]);
        LOG("lit default=%u first=%u last=%u",lit[0],lit[1],lit[2]);
#endif
        LOG("entry=%u strip=%d mismatches default/first/last direct=%u/%u/%u indexed=%u/%u/%u total=%u/%u",
            entry,strip,bad[0][0],bad[0][1],bad[0][2],bad[1][0],bad[1][1],bad[1][2],total,width*height);
        return !total;
    }

    bool run(){
        if(!init()||!setup())return false;
        PFN_vkCreateGraphicsPipelines paths[]={vkCreateGraphicsPipelines,
            reinterpret_cast<PFN_vkCreateGraphicsPipelines>(vkGetInstanceProcAddr(instance,"vkCreateGraphicsPipelines")),
            reinterpret_cast<PFN_vkCreateGraphicsPipelines>(vkGetDeviceProcAddr(device,"vkCreateGraphicsPipelines"))};
        unsigned passed=0;
        for(unsigned i=0;i<3;++i)for(unsigned strip=0;strip<2;++strip){
            if(!paths[i])return false;
            if(build(paths[i],strip)&&render(i,strip))++passed;
            if(pending)return false;
            for(auto &p:pipelines){vkDestroyPipeline(device,p,nullptr);p=VK_NULL_HANDLE;}
        }
        LOG("passed=%u/6",passed);
        return passed==6;
    }
};
}

#ifdef PACIFIC_LINE_TEST
extern "C" JNIEXPORT jboolean JNICALL Java_org_gorevival_xr14_linesample_Probe_probe(JNIEnv *,jclass) {
    bool ok=true;
    const VkSampleCountFlagBits sizes[]={VK_SAMPLE_COUNT_1_BIT,VK_SAMPLE_COUNT_2_BIT,VK_SAMPLE_COUNT_4_BIT};
    for(auto count:sizes){
        Probe test;
        test.samples=count;
        if(!test.run())ok=false;
        if(test.pending)break;
    }
#else
extern "C" JNIEXPORT jboolean JNICALL Java_org_gorevival_xr14_provoking_Probe_probe(JNIEnv *,jclass) {
    Probe test;
    bool ok=test.run();
#endif
    LOG("result=%s",ok?"PASS":"FAIL");
    return ok;
}
