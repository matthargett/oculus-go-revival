// SPDX-License-Identifier: Apache-2.0
// Minimal stand-in for Android's libvulkan.so: opens the vendor HAL module (symbol HMI,
// hwvulkan_device_t) the way the platform loader does and forwards every Vulkan command to it.
// No layers, no swapchain, one driver.
//   VKSHIM_HAL   path or soname of the HAL module (default vulkan.msm8996.so)
//   VKSHIM_LOG=1 report what was opened
#include <vulkan/vulkan.h>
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
static bool logOn() { static int v=-1; if(v<0){ const char *e=getenv("VKSHIM_LOG"); v=e&&*e&&*e!='0'; } return v; }

extern "C" __attribute__((visibility("hidden"))) void vkshim_missing_c(unsigned idx) {
    fprintf(stderr,"[vkshim] call to unresolved entry point %s\n",idx<COUNT?names[idx]:"?"); abort();
}
__asm__(".text\n.type vkshim_missing,%function\nvkshim_missing:\n mov w0,w17\n b vkshim_missing_c\n");
extern "C" void vkshim_missing();
__attribute__((constructor)) static void fill() { for(auto &s:vkshim_slots) s=reinterpret_cast<void *>(vkshim_missing); }

static bool openHal() {
    if(hal) return true;
    const char *path=getenv("VKSHIM_HAL"); if(!path) path="vulkan.msm8996.so";
    void *lib=dlopen(path,RTLD_NOW|RTLD_LOCAL);
    if(!lib) { fprintf(stderr,"[vkshim] dlopen %s failed: %s\n",path,dlerror()); return false; }
    auto *m=static_cast<Module *>(dlsym(lib,"HMI"));
    if(!m) { fprintf(stderr,"[vkshim] no HMI symbol\n"); return false; }
    if(logOn()) fprintf(stderr,"[vkshim] HMI tag=0x%x api=0x%x hal=0x%x id=%s name=\"%s\" author=\"%s\"\n",m->tag,m->api,m->hal,m->id,m->name,m->author);
    m->dso=lib;
    int err=m->methods->open(m,"vk0",&hal);       // HWVULKAN_DEVICE_0
    if(err||!hal) { fprintf(stderr,"[vkshim] HAL open failed: %d\n",err); hal=nullptr; return false; }
    if(logOn()) fprintf(stderr,"[vkshim] hwvulkan device tag=0x%x version=0x%x\n",hal->tag,hal->version);
    return true;
}
static void checkMagic(const char *what,void *handle) {
    // hwvulkan_dispatch_t: every dispatchable object starts with HWVULKAN_DISPATCH_MAGIC and a slot the loader owns.
    uintptr_t magic=*static_cast<uintptr_t *>(handle);
    if(logOn()||magic!=0x01CDC0DE) fprintf(stderr,"[vkshim] %s handle %p magic=0x%lx%s\n",what,handle,(unsigned long)magic,magic==0x01CDC0DE?"":" (UNEXPECTED)");
}

extern "C" {
#define EXPORT __attribute__((visibility("default")))
EXPORT VKAPI_ATTR VkResult VKAPI_CALL vkEnumerateInstanceExtensionProperties(const char *layer,uint32_t *n,VkExtensionProperties *p) {
    if(!openHal()) return VK_ERROR_INITIALIZATION_FAILED;
    return hal->enumerate(layer,n,p);
}
EXPORT VKAPI_ATTR VkResult VKAPI_CALL vkEnumerateInstanceLayerProperties(uint32_t *n,VkLayerProperties *) { *n=0; return VK_SUCCESS; }
EXPORT VKAPI_ATTR VkResult VKAPI_CALL vkEnumerateInstanceVersion(uint32_t *v) {
    if(!openHal()) return VK_ERROR_INITIALIZATION_FAILED;
    auto f=reinterpret_cast<PFN_vkEnumerateInstanceVersion>(hal->proc(VK_NULL_HANDLE,"vkEnumerateInstanceVersion"));
    if(f) return f(v);
    *v=VK_API_VERSION_1_0; return VK_SUCCESS;
}
EXPORT VKAPI_ATTR VkResult VKAPI_CALL vkCreateInstance(const VkInstanceCreateInfo *ci,const VkAllocationCallbacks *a,VkInstance *out) {
    if(!openHal()) return VK_ERROR_INITIALIZATION_FAILED;
    VkResult r=hal->create(ci,a,out);
    if(logOn()) fprintf(stderr,"[vkshim] driver vkCreateInstance -> %d\n",(int)r);
    if(r!=VK_SUCCESS) return r;
    checkMagic("instance",*out);
    g_inst=*out; unsigned got=0;
    for(unsigned i=0;i<COUNT;++i) { auto f=hal->proc(g_inst,names[i]); if(f) { vkshim_slots[i]=reinterpret_cast<void *>(f); ++got; } }
    g_gdpa=reinterpret_cast<PFN_vkGetDeviceProcAddr>(hal->proc(g_inst,"vkGetDeviceProcAddr"));
    if(logOn()) fprintf(stderr,"[vkshim] resolved %u of %u commands through vkGetInstanceProcAddr\n",got,(unsigned)COUNT);
    return r;
}
EXPORT VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL vkGetInstanceProcAddr(VkInstance inst,const char *name) {
    if(!openHal()) return nullptr;
    return hal->proc(inst,name);
}
EXPORT VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL vkGetDeviceProcAddr(VkDevice dev,const char *name) {
    return g_gdpa?g_gdpa(dev,name):nullptr;
}
EXPORT VKAPI_ATTR VkResult VKAPI_CALL vkCreateDevice(VkPhysicalDevice gpu,const VkDeviceCreateInfo *ci,const VkAllocationCallbacks *a,VkDevice *out) {
    auto f=reinterpret_cast<PFN_vkCreateDevice>(hal->proc(g_inst,"vkCreateDevice"));
    if(!f) return VK_ERROR_INITIALIZATION_FAILED;
    VkResult r=f(gpu,ci,a,out);
    if(logOn()) fprintf(stderr,"[vkshim] driver vkCreateDevice -> %d\n",(int)r);
    if(r!=VK_SUCCESS) return r;
    checkMagic("device",*out);
    unsigned got=0;
    if(g_gdpa) for(unsigned i=0;i<COUNT;++i) { auto p=g_gdpa(*out,names[i]); if(p) { vkshim_slots[i]=reinterpret_cast<void *>(p); ++got; } }
    if(logOn()) fprintf(stderr,"[vkshim] resolved %u device commands through vkGetDeviceProcAddr\n",got);
    return r;
}
}
