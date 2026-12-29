// SPDX-License-Identifier: Apache-2.0
// A libvulkan.so for the off-device rig that loads one layer, the way Android's loader does.
//
// The rig's own stand-in (../../driver-tests/offdevice/src/vkshim.cpp) forwards every call
// straight to the driver. This one puts a layer between the program and the driver:
//   - it opens the layer library and looks up the names Android's loader looks up
//     (vkEnumerateInstanceLayerProperties, vkGetInstanceProcAddr, vkGetDeviceProcAddr);
//   - vkCreateInstance and vkCreateDevice pass the layer a link structure whose next element is
//     the driver, as VkLayerInstanceCreateInfo / VkLayerDeviceCreateInfo describe;
//   - every other exported command jumps to what the layer's vkGetInstanceProcAddr, then its
//     vkGetDeviceProcAddr, returned for that name;
//   - as Android's loader does at the bottom of the chain, it writes its own pointer at the start
//     of every dispatchable object the driver returns (instance, physical device, device, queue,
//     command buffer), so a layer can key its tables on that pointer.
// With CHAIN_LAYER unset the same code runs with no layer, which is the baseline for a comparison.
//
//   CHAIN_LAYER   layer library to load (soname or path); unset = none
//   CHAIN_FIND    layer library the loader finds and does not use unless the application asks for it, as
//                 Android's loader does with a file in /data/local/debug/vulkan: its layers are listed by
//                 vkEnumerateInstanceLayerProperties, and the library is put in the chain when
//                 ppEnabledLayerNames of vkCreateInstance names one of them. A name that no library has
//                 fails vkCreateInstance with VK_ERROR_LAYER_NOT_PRESENT, as it does on Android.
//   CHAIN_MAP     library to map and not use, so that a run without the layer has the same address
//                 space as a run with it and the two command streams can be compared byte for byte
//   CHAIN_TRACE   file that gets one line per traced command as the driver receives it
//   VKSHIM_HAL    driver module (default vulkan.msm8996.so)
#include <vulkan/vulkan.h>
#include <vulkan/vk_layer.h>
#include <dlfcn.h>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

// LP64 prefixes of hardware/hardware.h and hardware/hwvulkan.h
struct Module; struct Device;
struct Methods { int (*open)(const Module *,const char *,Device **); };
struct Module { uint32_t tag; uint16_t api,hal; const char *id,*name,*author; Methods *methods; void *dso; uint64_t reserved[25]; };
struct Device { uint32_t tag,version; Module *module; uint64_t reserved[12]; int (*close)(Device *);
    PFN_vkEnumerateInstanceExtensionProperties enumerate; PFN_vkCreateInstance create; PFN_vkGetInstanceProcAddr proc; };
static_assert(sizeof(Module)==248 && offsetof(Device,enumerate)==120,"hal layout");

static const char *const names[]={
#include "vk_names.inc"
};
enum { COUNT=sizeof names/sizeof names[0] };
extern "C" { __attribute__((visibility("hidden"))) void *vkshim_slots[COUNT]; }

static Device *hal; static VkInstance g_inst; static PFN_vkGetDeviceProcAddr g_gdpa;
static PFN_vkGetInstanceProcAddr g_topGipa; static PFN_vkGetDeviceProcAddr g_topGdpa;   // the layer's, or the bottom's
static bool g_layer; static FILE *g_trace;
static PFN_vkGetInstanceProcAddr g_foundGipa; static PFN_vkGetDeviceProcAddr g_foundGdpa;      // of the CHAIN_FIND library
static VkLayerProperties g_found[4]; static uint32_t g_foundCount; static char g_loaded[VK_MAX_EXTENSION_NAME_SIZE];
static uintptr_t g_instKey, g_devKey;      // what the loader writes over the driver's dispatch magic

extern "C" __attribute__((visibility("hidden"))) void vkshim_missing_c(unsigned idx) {
    fprintf(stderr,"[chainvk] call to unresolved entry point %s\n",idx<COUNT?names[idx]:"?"); abort();
}
__asm__(".text\n.type vkshim_missing,%function\nvkshim_missing:\n mov w0,w17\n b vkshim_missing_c\n");
extern "C" void vkshim_missing();
__attribute__((constructor)) static void fill() { for(auto &s:vkshim_slots) s=reinterpret_cast<void *>(vkshim_missing); }

static bool openHal() {
    if(hal) return true;
    const char *path=getenv("VKSHIM_HAL"); if(!path) path="vulkan.msm8996.so";
    void *lib=dlopen(path,RTLD_NOW|RTLD_LOCAL);
    if(!lib) { fprintf(stderr,"[chainvk] dlopen %s failed: %s\n",path,dlerror()); return false; }
    auto *m=static_cast<Module *>(dlsym(lib,"HMI"));
    if(!m) { fprintf(stderr,"[chainvk] no HMI symbol\n"); return false; }
    m->dso=lib;
    int err=m->methods->open(m,"vk0",&hal);
    if(err||!hal) { fprintf(stderr,"[chainvk] HAL open failed: %d\n",err); hal=nullptr; return false; }
    if(const char *t=getenv("CHAIN_TRACE")) if(*t) g_trace=fopen(t,"w");
    return true;
}
static void mark(void *handle,uintptr_t *key) {
    auto *first=static_cast<uintptr_t *>(handle);
    if(*first!=0x01CDC0DE && *first!=reinterpret_cast<uintptr_t>(key)) fprintf(stderr,"[chainvk] handle %p starts with 0x%lx, not the dispatch magic\n",handle,(unsigned long)*first);
    *first=reinterpret_cast<uintptr_t>(key);
}

// ---- the bottom of the chain: the driver, with the loader's marks and the optional trace ----
#define D(name) reinterpret_cast<PFN_vk##name>(g_gdpa(dev_,"vk" #name))
static VkDevice dev_;
#define TRACE(...) do { if(g_trace) { fprintf(g_trace,__VA_ARGS__); fputc('\n',g_trace); fflush(g_trace); } } while(0)

static VKAPI_ATTR VkResult VKAPI_CALL bEnumeratePhysicalDevices(VkInstance i,uint32_t *n,VkPhysicalDevice *p) {
    VkResult r=reinterpret_cast<PFN_vkEnumeratePhysicalDevices>(hal->proc(g_inst,"vkEnumeratePhysicalDevices"))(i,n,p);
    if(p && (r==VK_SUCCESS||r==VK_INCOMPLETE)) for(uint32_t k=0;k<*n;++k) mark(p[k],&g_instKey);
    return r;
}
static VKAPI_ATTR void VKAPI_CALL bGetDeviceQueue(VkDevice d,uint32_t family,uint32_t index,VkQueue *q) {
    static auto f=D(GetDeviceQueue); f(d,family,index,q); if(*q) mark(*q,&g_devKey);
}
static VKAPI_ATTR VkResult VKAPI_CALL bAllocateCommandBuffers(VkDevice d,const VkCommandBufferAllocateInfo *ai,VkCommandBuffer *out) {
    static auto f=D(AllocateCommandBuffers); VkResult r=f(d,ai,out);
    if(r==VK_SUCCESS) for(uint32_t k=0;k<ai->commandBufferCount;++k) mark(out[k],&g_devKey);
    return r;
}
static VKAPI_ATTR VkResult VKAPI_CALL bBeginCommandBuffer(VkCommandBuffer cb,const VkCommandBufferBeginInfo *bi) {
    static auto f=D(BeginCommandBuffer); TRACE("begin cb=%p",(void *)cb); return f(cb,bi);
}
static VKAPI_ATTR void VKAPI_CALL bCmdBeginRenderPass(VkCommandBuffer cb,const VkRenderPassBeginInfo *bi,VkSubpassContents c) {
    static auto f=D(CmdBeginRenderPass);
    TRACE(" beginpass area=%d,%d %ux%u contents=%d",bi->renderArea.offset.x,bi->renderArea.offset.y,bi->renderArea.extent.width,bi->renderArea.extent.height,(int)c);
    f(cb,bi,c);
}
static VKAPI_ATTR void VKAPI_CALL bCmdEndRenderPass(VkCommandBuffer cb) { static auto f=D(CmdEndRenderPass); TRACE(" endpass"); f(cb); }
static VKAPI_ATTR void VKAPI_CALL bCmdNextSubpass(VkCommandBuffer cb,VkSubpassContents c) { static auto f=D(CmdNextSubpass); TRACE(" nextsubpass contents=%d",(int)c); f(cb,c); }
static VKAPI_ATTR void VKAPI_CALL bCmdBindPipeline(VkCommandBuffer cb,VkPipelineBindPoint bp,VkPipeline p) {
    static auto f=D(CmdBindPipeline); TRACE("  bind cb=%p",(void *)cb); f(cb,bp,p);
}
static VKAPI_ATTR void VKAPI_CALL bCmdSetScissor(VkCommandBuffer cb,uint32_t first,uint32_t n,const VkRect2D *r) {
    static auto f=D(CmdSetScissor); TRACE("  scissor %d,%d %ux%u",r->offset.x,r->offset.y,r->extent.width,r->extent.height); f(cb,first,n,r);
}
static VKAPI_ATTR void VKAPI_CALL bCmdDraw(VkCommandBuffer cb,uint32_t vc,uint32_t ic,uint32_t fv,uint32_t fi) {
    static auto f=D(CmdDraw); TRACE("  draw vertices=%u instances=%u",vc,ic); f(cb,vc,ic,fv,fi);
}
static VKAPI_ATTR void VKAPI_CALL bCmdDrawIndexed(VkCommandBuffer cb,uint32_t n,uint32_t ic,uint32_t fi,int32_t vo,uint32_t fin) {
    static auto f=D(CmdDrawIndexed); TRACE("  drawindexed indices=%u instances=%u",n,ic); f(cb,n,ic,fi,vo,fin);
}
static VKAPI_ATTR void VKAPI_CALL bCmdWriteTimestamp(VkCommandBuffer cb,VkPipelineStageFlagBits st,VkQueryPool p,uint32_t q) {
    static auto f=D(CmdWriteTimestamp); TRACE("  timestamp query=%u stage=0x%x",q,(unsigned)st); f(cb,st,p,q);
}
static VKAPI_ATTR void VKAPI_CALL bCmdResetQueryPool(VkCommandBuffer cb,VkQueryPool p,uint32_t first,uint32_t n) {
    static auto f=D(CmdResetQueryPool); TRACE(" resetqueries first=%u count=%u",first,n); f(cb,p,first,n);
}
static VKAPI_ATTR void VKAPI_CALL bCmdExecuteCommands(VkCommandBuffer cb,uint32_t n,const VkCommandBuffer *c) {
    static auto f=D(CmdExecuteCommands); TRACE("  execute count=%u first=%p",n,(void *)c[0]); f(cb,n,c);
}
static VKAPI_ATTR VkResult VKAPI_CALL bCreateQueryPool(VkDevice d,const VkQueryPoolCreateInfo *ci,const VkAllocationCallbacks *a,VkQueryPool *out) {
    static auto f=D(CreateQueryPool); VkResult r=f(d,ci,a,out); TRACE("createquerypool type=%d count=%u -> %d",(int)ci->queryType,ci->queryCount,(int)r); return r;
}
static VKAPI_ATTR void VKAPI_CALL bDestroyQueryPool(VkDevice d,VkQueryPool p,const VkAllocationCallbacks *a) {
    static auto f=D(DestroyQueryPool); TRACE("destroyquerypool"); f(d,p,a);
}
static VKAPI_ATTR VkResult VKAPI_CALL bCreateGraphicsPipelines(VkDevice d,VkPipelineCache c,uint32_t n,const VkGraphicsPipelineCreateInfo *ci,const VkAllocationCallbacks *a,VkPipeline *out) {
    static auto f=D(CreateGraphicsPipelines);
    for(uint32_t i=0;i<n;++i) {
        bool dyn=false; uint32_t count=ci[i].pDynamicState?ci[i].pDynamicState->dynamicStateCount:0;
        for(uint32_t k=0;k<count;++k) dyn=dyn||ci[i].pDynamicState->pDynamicStates[k]==VK_DYNAMIC_STATE_SCISSOR;
        TRACE("createpipeline dynamic_states=%u dynamic_scissor=%d",count,(int)dyn);
    }
    return f(d,c,n,ci,a,out);
}
static VKAPI_ATTR VkResult VKAPI_CALL bQueueSubmit(VkQueue q,uint32_t n,const VkSubmitInfo *si,VkFence fence) {
    static auto f=D(QueueSubmit); TRACE("submit cbs=%u",n?si[0].commandBufferCount:0); return f(q,n,si,fence);
}

static VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL bottomGdpa(VkDevice dev,const char *name) {
    struct { const char *name; PFN_vkVoidFunction fn; bool traceOnly; } own[]={
#define B(n,t) {"vk" #n,reinterpret_cast<PFN_vkVoidFunction>(b##n),t}
        B(GetDeviceQueue,false),B(AllocateCommandBuffers,false),
        B(BeginCommandBuffer,true),B(CmdBeginRenderPass,true),B(CmdEndRenderPass,true),B(CmdNextSubpass,true),B(CmdBindPipeline,true),
        B(CmdSetScissor,true),B(CmdDraw,true),B(CmdDrawIndexed,true),B(CmdWriteTimestamp,true),B(CmdResetQueryPool,true),
        B(CmdExecuteCommands,true),B(CreateQueryPool,true),B(DestroyQueryPool,true),B(CreateGraphicsPipelines,true),B(QueueSubmit,true),
#undef B
    };
    if(!strcmp(name,"vkGetDeviceProcAddr")) return reinterpret_cast<PFN_vkVoidFunction>(bottomGdpa);
    PFN_vkVoidFunction below=g_gdpa?g_gdpa(dev,name):nullptr;
    if(below) for(auto &o:own) if(!strcmp(o.name,name) && (!o.traceOnly||g_trace)) return o.fn;
    return below;
}
static VKAPI_ATTR VkResult VKAPI_CALL bCreateInstance(const VkInstanceCreateInfo *ci,const VkAllocationCallbacks *a,VkInstance *out) {
    VkInstanceCreateInfo mine=*ci; mine.enabledLayerCount=0; mine.ppEnabledLayerNames=nullptr;      // layers are the loader's business
    VkResult r=hal->create(&mine,a,out);
    if(r!=VK_SUCCESS) return r;
    mark(*out,&g_instKey); g_inst=*out;
    g_gdpa=reinterpret_cast<PFN_vkGetDeviceProcAddr>(hal->proc(g_inst,"vkGetDeviceProcAddr"));
    return r;
}
static VKAPI_ATTR VkResult VKAPI_CALL bCreateDevice(VkPhysicalDevice gpu,const VkDeviceCreateInfo *ci,const VkAllocationCallbacks *a,VkDevice *out) {
    auto f=reinterpret_cast<PFN_vkCreateDevice>(hal->proc(g_inst,"vkCreateDevice"));
    if(!f) return VK_ERROR_INITIALIZATION_FAILED;
    VkResult r=f(gpu,ci,a,out);
    if(r!=VK_SUCCESS) return r;
    mark(*out,&g_devKey); dev_=*out;
    return r;
}
static VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL bottomGipa(VkInstance inst,const char *name) {
    if(!strcmp(name,"vkCreateInstance")) return reinterpret_cast<PFN_vkVoidFunction>(bCreateInstance);
    if(!strcmp(name,"vkCreateDevice")) return reinterpret_cast<PFN_vkVoidFunction>(bCreateDevice);
    if(!strcmp(name,"vkGetInstanceProcAddr")) return reinterpret_cast<PFN_vkVoidFunction>(bottomGipa);
    if(!strcmp(name,"vkEnumeratePhysicalDevices")) return reinterpret_cast<PFN_vkVoidFunction>(bEnumeratePhysicalDevices);
    return hal->proc(inst?inst:g_inst,name);
}

// Open a layer library and look up the names Android's loader looks up. lp gets its layers (at most four).
static bool openLibrary(const char *path,PFN_vkGetInstanceProcAddr *gipa,PFN_vkGetDeviceProcAddr *gdpa,VkLayerProperties *lp,uint32_t *count) {
    void *lib=dlopen(path,RTLD_NOW|RTLD_LOCAL);
    if(!lib) { fprintf(stderr,"[chainvk] dlopen %s failed: %s\n",path,dlerror()); return false; }
    auto layers=reinterpret_cast<PFN_vkEnumerateInstanceLayerProperties>(dlsym(lib,"vkEnumerateInstanceLayerProperties"));
    auto exts=reinterpret_cast<PFN_vkEnumerateInstanceExtensionProperties>(dlsym(lib,"vkEnumerateInstanceExtensionProperties"));
    *gipa=reinterpret_cast<PFN_vkGetInstanceProcAddr>(dlsym(lib,"vkGetInstanceProcAddr"));
    *gdpa=reinterpret_cast<PFN_vkGetDeviceProcAddr>(dlsym(lib,"vkGetDeviceProcAddr"));
    if(!layers||!exts||!*gipa||!*gdpa) { fprintf(stderr,"[chainvk] %s lacks a name Android's loader needs\n",path); return false; }
    uint32_t n=0; layers(&n,nullptr); if(n>4) n=4; layers(&n,lp);
    uint32_t en=1; VkResult er=n?exts(lp[0].layerName,&en,nullptr):VK_ERROR_LAYER_NOT_PRESENT;
    fprintf(stderr,"[chainvk] layer %s: %u layer(s), first \"%s\", its instance extensions: result %d count %u\n",path,n,n?lp[0].layerName:"",(int)er,en);
    if(!n||er!=VK_SUCCESS) return false;
    *count=n;
    return true;
}
static bool openLayer() {
    static bool tried; if(tried) return true; tried=true;
    g_topGipa=bottomGipa; g_topGdpa=bottomGdpa;
    if(const char *only=getenv("CHAIN_MAP")) if(*only && !dlopen(only,RTLD_NOW|RTLD_LOCAL)) fprintf(stderr,"[chainvk] dlopen %s failed: %s\n",only,dlerror());
    if(const char *find=getenv("CHAIN_FIND")) if(*find && !openLibrary(find,&g_foundGipa,&g_foundGdpa,g_found,&g_foundCount)) g_foundCount=0;
    const char *path=getenv("CHAIN_LAYER"); if(!path||!*path) return true;
    VkLayerProperties lp[4]; uint32_t n=0; PFN_vkGetInstanceProcAddr gipa; PFN_vkGetDeviceProcAddr gdpa;
    if(!openLibrary(path,&gipa,&gdpa,lp,&n)) return false;
    snprintf(g_loaded,sizeof g_loaded,"%s",lp[0].layerName);
    g_topGipa=gipa; g_topGdpa=gdpa; g_layer=true;
    return true;
}
// The layers the application named: one of the CHAIN_FIND library goes into the chain, the CHAIN_LAYER one is there already.
static VkResult enableNamed(const VkInstanceCreateInfo *ci) {
    for(uint32_t i=0;i<ci->enabledLayerCount;++i) {
        const char *name=ci->ppEnabledLayerNames[i]; bool known=g_layer && !strcmp(name,g_loaded);
        for(uint32_t k=0;k<g_foundCount && !known;++k) if(!strcmp(name,g_found[k].layerName)) {
            if(g_layer) { fprintf(stderr,"[chainvk] one layer at a time: %s is loaded, %s was asked for\n",g_loaded,name); return VK_ERROR_LAYER_NOT_PRESENT; }
            g_topGipa=g_foundGipa; g_topGdpa=g_foundGdpa; g_layer=true; snprintf(g_loaded,sizeof g_loaded,"%s",name); known=true;
            fprintf(stderr,"[chainvk] loaded layer %s at the application's request\n",name);
        }
        if(!known) { fprintf(stderr,"[chainvk] failed to find layer %s\n",name); return VK_ERROR_LAYER_NOT_PRESENT; }
    }
    return VK_SUCCESS;
}

extern "C" {
#define EXPORT __attribute__((visibility("default")))
EXPORT VKAPI_ATTR VkResult VKAPI_CALL vkEnumerateInstanceExtensionProperties(const char *layer,uint32_t *n,VkExtensionProperties *p) {
    if(!openHal()) return VK_ERROR_INITIALIZATION_FAILED;
    return hal->enumerate(layer,n,p);
}
EXPORT VKAPI_ATTR VkResult VKAPI_CALL vkEnumerateInstanceLayerProperties(uint32_t *n,VkLayerProperties *p) {
    if(!openHal()||!openLayer()) return VK_ERROR_INITIALIZATION_FAILED;
    if(!p) { *n=g_foundCount; return VK_SUCCESS; }
    uint32_t give=*n<g_foundCount?*n:g_foundCount;
    for(uint32_t i=0;i<give;++i) p[i]=g_found[i];
    *n=give;
    return give<g_foundCount?VK_INCOMPLETE:VK_SUCCESS;
}
EXPORT VKAPI_ATTR VkResult VKAPI_CALL vkEnumerateInstanceVersion(uint32_t *v) {
    if(!openHal()) return VK_ERROR_INITIALIZATION_FAILED;
    auto f=reinterpret_cast<PFN_vkEnumerateInstanceVersion>(hal->proc(VK_NULL_HANDLE,"vkEnumerateInstanceVersion"));
    if(f) return f(v);
    *v=VK_API_VERSION_1_0; return VK_SUCCESS;
}
EXPORT VKAPI_ATTR VkResult VKAPI_CALL vkCreateInstance(const VkInstanceCreateInfo *ci,const VkAllocationCallbacks *a,VkInstance *out) {
    if(!openHal()||!openLayer()) return VK_ERROR_INITIALIZATION_FAILED;
    if(VkResult named=enableNamed(ci)) return named;
    VkLayerInstanceLink link{nullptr,bottomGipa,nullptr};
    VkLayerInstanceCreateInfo li{}; li.sType=VK_STRUCTURE_TYPE_LOADER_INSTANCE_CREATE_INFO; li.pNext=ci->pNext; li.function=VK_LAYER_LINK_INFO; li.u.pLayerInfo=&link;
    VkInstanceCreateInfo mine=*ci; if(g_layer) mine.pNext=&li;
    auto create=reinterpret_cast<PFN_vkCreateInstance>(g_topGipa(VK_NULL_HANDLE,"vkCreateInstance"));
    VkResult r=create(&mine,a,out);
    if(r!=VK_SUCCESS) return r;
    for(unsigned i=0;i<COUNT;++i) { auto f=g_topGipa(*out,names[i]); if(f) vkshim_slots[i]=reinterpret_cast<void *>(f); }
    return r;
}
EXPORT VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL vkGetInstanceProcAddr(VkInstance inst,const char *name) {
    if(!openHal()||!openLayer()) return nullptr;
    return g_topGipa(inst,name);
}
EXPORT VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL vkGetDeviceProcAddr(VkDevice dev,const char *name) { return g_topGdpa?g_topGdpa(dev,name):nullptr; }
EXPORT VKAPI_ATTR VkResult VKAPI_CALL vkCreateDevice(VkPhysicalDevice gpu,const VkDeviceCreateInfo *ci,const VkAllocationCallbacks *a,VkDevice *out) {
    VkLayerDeviceLink link{nullptr,bottomGipa,bottomGdpa};
    VkLayerDeviceCreateInfo li{}; li.sType=VK_STRUCTURE_TYPE_LOADER_DEVICE_CREATE_INFO; li.pNext=ci->pNext; li.function=VK_LAYER_LINK_INFO; li.u.pLayerInfo=&link;
    VkDeviceCreateInfo mine=*ci; if(g_layer) mine.pNext=&li;
    auto create=reinterpret_cast<PFN_vkCreateDevice>(g_topGipa(g_inst,"vkCreateDevice"));
    if(!create) return VK_ERROR_INITIALIZATION_FAILED;
    VkResult r=create(gpu,&mine,a,out);
    if(r!=VK_SUCCESS) return r;
    unsigned got=0,layered=0;
    for(unsigned i=0;i<COUNT;++i) {
        auto p=g_topGdpa(*out,names[i]); if(!p) continue;
        vkshim_slots[i]=reinterpret_cast<void *>(p); ++got;
        if(p!=bottomGdpa(*out,names[i])) ++layered;
    }
    fprintf(stderr,"[chainvk] device: %u commands, %u of them answered by the layer\n",got,layered);
    return r;
}
}
