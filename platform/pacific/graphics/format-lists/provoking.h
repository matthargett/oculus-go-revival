// SPDX-License-Identifier: Apache-2.0
// No extension commands. Interpose queries, creation and both Vulkan dispatch paths.
#ifdef PACIFIC_BRESENHAM_TEST
constexpr auto lineExt=VK_EXT_LINE_RASTERIZATION_EXTENSION_NAME;
// The dispatch slot is required. No valid pipeline on this profile can
// consume dynamic stipple state. All three stipple features stay false.
static void VKAPI_CALL stipple(VkCommandBuffer,uint32_t,uint16_t) {}
#endif
constexpr auto provoking=VK_EXT_PROVOKING_VERTEX_EXTENSION_NAME;
static std::atomic<uintptr_t> pinnedBase;
static std::atomic<PFN_vkGetDeviceProcAddr> gdpa;
static std::atomic<PFN_vkGetPhysicalDeviceProperties> properties;
static std::atomic<PFN_vkGetPhysicalDeviceFeatures2> features2[2];
static std::atomic<PFN_vkGetPhysicalDeviceProperties2> properties2[2];

static void identify(const Module *module) {
    Dl_info info{};
    constexpr unsigned char id[]={0x6d,0x49,0xc7,0xcf,0x25,0x44,0xf5,0x3b,
                                  0x9d,0xba,0x66,0xb0,0x54,0xc1,0x16,0x68};
    if(!dladdr(module,&info) || !info.dli_fbase) return;
    auto base=reinterpret_cast<uintptr_t>(info.dli_fbase);
    if(reinterpret_cast<uintptr_t>(module)!=base+0x176010 ||
       memcmp(reinterpret_cast<const void *>(base+0x139a0),id,sizeof(id))) return;
    pinnedBase.store(base);
}

static bool ready(VkPhysicalDevice gpu) {
    auto get=properties.load();
    if(!get || !gdpa.load() || !pinnedBase.load()) return false;
    VkPhysicalDeviceProperties p{};
    get(gpu,&p);
    return p.vendorID==0x5143 && p.deviceID==0x05030004 && p.driverVersion==0x80180000;
}

template<typename T> static T *findOut(void *next,VkStructureType type) {
    auto *node=static_cast<VkBaseOutStructure *>(next);
    while(node && node->sType!=type) node=node->pNext;
    return reinterpret_cast<T *>(node);
}
template<typename T> static const T *findIn(const void *next,VkStructureType type) {
    auto *node=static_cast<const VkBaseInStructure *>(next);
    while(node && node->sType!=type) node=node->pNext;
    return reinterpret_cast<const T *>(node);
}
template<int KHR> static void VKAPI_CALL getFeatures(VkPhysicalDevice gpu,VkPhysicalDeviceFeatures2 *f) {
    features2[KHR].load()(gpu,f);
#ifdef PACIFIC_BRESENHAM_TEST
    auto *line=findOut<VkPhysicalDeviceLineRasterizationFeaturesEXT>(
        f->pNext,VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_LINE_RASTERIZATION_FEATURES_EXT);
    if(line) {
        line->bresenhamLines=ready(gpu);
        line->rectangularLines=line->smoothLines=VK_FALSE;
        line->stippledRectangularLines=line->stippledBresenhamLines=line->stippledSmoothLines=VK_FALSE;
    }
#endif
    auto *p=findOut<VkPhysicalDeviceProvokingVertexFeaturesEXT>(
        f->pNext,VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROVOKING_VERTEX_FEATURES_EXT);
    if(p) {
        p->provokingVertexLast=ready(gpu);
        p->transformFeedbackPreservesProvokingVertex=VK_FALSE;
    }
}
template<int KHR> static void VKAPI_CALL getProperties(VkPhysicalDevice gpu,VkPhysicalDeviceProperties2 *f) {
    properties2[KHR].load()(gpu,f);
#ifdef PACIFIC_BRESENHAM_TEST
    auto *line=findOut<VkPhysicalDeviceLineRasterizationPropertiesEXT>(
        f->pNext,VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_LINE_RASTERIZATION_PROPERTIES_EXT);
    if(line)line->lineSubPixelPrecisionBits=f->properties.limits.subPixelPrecisionBits;
#endif
    auto *p=findOut<VkPhysicalDeviceProvokingVertexPropertiesEXT>(
        f->pNext,VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROVOKING_VERTEX_PROPERTIES_EXT);
    if(p) {
        p->provokingVertexModePerPipeline=ready(gpu);
        p->transformFeedbackPreservesTriangleFanProvokingVertex=VK_FALSE;
    }
}

static VkResult VKAPI_CALL graphics(VkDevice device,VkPipelineCache cache,uint32_t count,
        const VkGraphicsPipelineCreateInfo *infos,const VkAllocationCallbacks *alloc,VkPipeline *out) {
    auto lookup=gdpa.load();
    auto createFn=reinterpret_cast<PFN_vkCreateGraphicsPipelines>(lookup(device,"vkCreateGraphicsPipelines"));
    auto destroyFn=reinterpret_cast<PFN_vkDestroyPipeline>(lookup(device,"vkDestroyPipeline"));
    if(!createFn || !destroyFn) return VK_ERROR_INITIALIZATION_FAILED;
    // Keep one call for batched, derivative, cached and partially successful pipelines.
    auto result=createFn(device,cache,count,infos,alloc,out);
    for(uint32_t i=0;i<count;++i) {
        auto *rs=infos[i].pRasterizationState;
        if(!out[i] || !rs) continue;
        auto *pv=findIn<VkPipelineRasterizationProvokingVertexStateCreateInfoEXT>(
            rs->pNext,VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_PROVOKING_VERTEX_STATE_CREATE_INFO_EXT);
        bool last=pv && pv->provokingVertexMode==VK_PROVOKING_VERTEX_MODE_LAST_VERTEX_EXT;
#ifdef PACIFIC_BRESENHAM_TEST
        auto *line=findIn<VkPipelineRasterizationLineStateCreateInfoEXT>(
            rs->pNext,VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_LINE_STATE_CREATE_INFO_EXT);
        bool bres=line && line->lineRasterizationMode==VK_LINE_RASTERIZATION_MODE_BRESENHAM_EXT;
        if(!last && !bres) continue;
#else
        if(!last) continue;
#endif
        uintptr_t base=pinnedBase.load();
        auto owner=pacific_pc::load<uintptr_t>(reinterpret_cast<uintptr_t>(device),8);
        pacific_pc::Plan plan;
        auto check=pacific_pc::inspect(base,owner,reinterpret_cast<uintptr_t>(out[i]),plan);
        if(check!=pacific_pc::Result::ok) {
            __android_log_print(ANDROID_LOG_ERROR,"PacificProvoking","LAST refused index=%u stage=%d",i,int(check));
            destroyFn(device,out[i],alloc);
            out[i]=VK_NULL_HANDLE;
            if(result==VK_SUCCESS) result=VK_ERROR_UNKNOWN;
            continue;
        }
#ifdef PACIFIC_BRESENHAM_TEST
        if(bres) {
            pacific_pc::LinePlan state;
            auto *ia=infos[i].pInputAssemblyState;
            auto *ms=infos[i].pMultisampleState;
            bool lineTopology=ia && (ia->topology==VK_PRIMITIVE_TOPOLOGY_LINE_LIST ||
                                     ia->topology==VK_PRIMITIVE_TOPOLOGY_LINE_STRIP);
            unsigned samples=lineTopology && ms?unsigned(ms->rasterizationSamples):1u;
            auto failure=pacific_pc::inspectLine(reinterpret_cast<uintptr_t>(out[i]),plan,state,samples);
            if(failure) {
                __android_log_print(ANDROID_LOG_ERROR,"PacificLine","refused stage=%u",failure);
                destroyFn(device,out[i],alloc);
                out[i]=VK_NULL_HANDLE;
                if(result==VK_SUCCESS) result=VK_ERROR_UNKNOWN;
                continue;
            }
            state.commit();
            static std::atomic<unsigned> seen;
            static std::atomic<unsigned> counts;
            auto prior=counts.fetch_or(samples);
            if(seen.fetch_add(1)<10 || !(prior&samples))
                __android_log_print(ANDROID_LOG_INFO,"PacificLine","streams=%u su=%x to %x last=%d samples=%u",
                    state.count,state.word,state.word&~pacific_pc::rectangularBit,int(last),samples);
        }
        if(!last) continue;
#endif
        plan.commit();
        static std::atomic<unsigned> logged;
        if(logged.fetch_add(1)<8)
            __android_log_print(ANDROID_LOG_INFO,"PacificProvoking","LAST streams=%u pc=%x,%x",
                plan.count,plan.words[0]|pacific_pc::lastBit,
                plan.count==2?plan.words[1]|pacific_pc::lastBit:0);
    }
    return result;
}
static PFN_vkVoidFunction VKAPI_CALL deviceProc(VkDevice device,const char *name) {
#ifdef PACIFIC_BRESENHAM_TEST
    if(!strcmp(name,"vkCmdSetLineStippleEXT"))
        return reinterpret_cast<PFN_vkVoidFunction>(stipple);
#endif
    auto fn=gdpa.load()(device,name);
    // AOSP builds DeviceDriverTable by querying GDPA for GDPA itself.
    // Preserve this adapter through that extra lookup as well.
    if(fn && !strcmp(name,"vkGetDeviceProcAddr"))
        return reinterpret_cast<PFN_vkVoidFunction>(deviceProc);
    if(fn && !strcmp(name,"vkCreateGraphicsPipelines"))
        return reinterpret_cast<PFN_vkVoidFunction>(graphics);
    return fn;
}

// Collect dispatch slots for the one digest-pinned ICD. Both a lookup
// through the instance and the device must route to the same implementation.
static PFN_vkVoidFunction customProc(VkInstance instance,const char *name,PFN_vkVoidFunction fn) {
    if(!pinnedBase.load()) return fn;
    if(!properties.load()) {
        auto get=reinterpret_cast<PFN_vkGetPhysicalDeviceProperties>(
            real->proc(instance,"vkGetPhysicalDeviceProperties"));
        auto getDevice=reinterpret_cast<PFN_vkGetDeviceProcAddr>(
            real->proc(instance,"vkGetDeviceProcAddr"));
        auto base=pinnedBase.load();
        if(reinterpret_cast<uintptr_t>(get)!=base+0x958e0 ||
           reinterpret_cast<uintptr_t>(getDevice)!=base+0xaaf68) return fn;
        gdpa.store(getDevice);
        properties.store(get);
    }
    if(!strcmp(name,"vkGetDeviceProcAddr")) return reinterpret_cast<PFN_vkVoidFunction>(deviceProc);
    if(!strcmp(name,"vkCreateGraphicsPipelines")) return reinterpret_cast<PFN_vkVoidFunction>(graphics);
#define PV_QUERY(suffix,i) \
    if(!strcmp(name,"vkGetPhysicalDeviceFeatures2" suffix)) { \
        features2[i].store(reinterpret_cast<PFN_vkGetPhysicalDeviceFeatures2>(fn)); \
        return reinterpret_cast<PFN_vkVoidFunction>(getFeatures<i>); \
    } \
    if(!strcmp(name,"vkGetPhysicalDeviceProperties2" suffix)) { \
        properties2[i].store(reinterpret_cast<PFN_vkGetPhysicalDeviceProperties2>(fn)); \
        return reinterpret_cast<PFN_vkVoidFunction>(getProperties<i>); \
    }
    PV_QUERY("",0)
    PV_QUERY("KHR",1)
#undef PV_QUERY
    return fn;
}
