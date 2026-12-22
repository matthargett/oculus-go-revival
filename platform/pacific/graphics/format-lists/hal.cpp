// SPDX-License-Identifier: Apache-2.0
// Pixel 2016 arm64 vendor HAL adapter for the temporary Pacific Android 14 guest.
#include <android/log.h>
#include <vulkan/vulkan.h>
#include <dlfcn.h>
#include <atomic>
#include <cerrno>
#include <cstddef>
#include <cstdlib>
#include <cstring>
#ifdef PACIFIC_PROVOKING_VERTEX
#include "provoking-state.h"
#ifdef PACIFIC_BRESENHAM_TEST
#include "line-state.h"
#endif
#endif

// The NDK omits libhardware. Mirror the LP64 prefixes in hardware/{hardware,hwvulkan}.h.
struct Module;
struct Device;
struct Methods { int (*open)(const Module *,const char *,Device **); };
struct Module {
    uint32_t tag;
    uint16_t api,hal;
    const char *id,*name,*author;
    Methods *methods;
    void *dso;
    uint64_t reserved[25];
};
struct Device {
    uint32_t tag,version;
    Module *module;
    uint64_t reserved[12];
    int (*close)(Device *);
    PFN_vkEnumerateInstanceExtensionProperties enumerate;
    PFN_vkCreateInstance create;
    PFN_vkGetInstanceProcAddr proc;
};
static_assert(sizeof(Module)==248 && offsetof(Device,enumerate)==120);

namespace {
#include "query.h"
constexpr auto list=VK_KHR_IMAGE_FORMAT_LIST_EXTENSION_NAME;
Device *real;
Device wrapped;
// Only one pinned Qualcomm ICD, with one implementation of each entry point.
std::atomic<PFN_vkEnumerateDeviceExtensionProperties> enumerate;
std::atomic<PFN_vkCreateDevice> create;
#ifdef PACIFIC_PROVOKING_VERTEX
#include "provoking.h"
#endif

VkResult VKAPI_CALL extensions(VkPhysicalDevice gpu,const char *layer,uint32_t *count,
                                VkExtensionProperties *out) {
    auto original=enumerate.load();
    if (layer) return original(gpu,layer,count,out);
    uint32_t room=out ? *count : 0;
    VkResult status=original(gpu,layer,count,out);
    if (status!=VK_SUCCESS) return status;
    if (out) {
        if (*count>=room) return VK_INCOMPLETE;
        auto &e=out[*count];
        e={};
        strcpy(e.extensionName,list);
        e.specVersion=VK_KHR_IMAGE_FORMAT_LIST_SPEC_VERSION;
    }
    ++*count;
#ifdef PACIFIC_PROVOKING_VERTEX
    if(ready(gpu)) {
        if(out) {
            if(*count>=room) return VK_INCOMPLETE;
            auto &e=out[*count];
            e={};
            strcpy(e.extensionName,provoking);
            e.specVersion=VK_EXT_PROVOKING_VERTEX_SPEC_VERSION;
        }
        ++*count;
#ifdef PACIFIC_BRESENHAM_TEST
        if(out) {
            if(*count>=room) return VK_INCOMPLETE;
            auto &e=out[*count];
            e={};
            strcpy(e.extensionName,lineExt);
            e.specVersion=VK_EXT_LINE_RASTERIZATION_SPEC_VERSION;
        }
        ++*count;
#endif
    }
#endif
    return VK_SUCCESS;
}

// No new commands or feature bit. Keep the application's pNext chain intact.
// The pinned ICD already parses the format-list structure, and Vulkan allows
// an implementation to allocate conservatively for the full compatibility class.
VkResult VKAPI_CALL make(VkPhysicalDevice gpu,const VkDeviceCreateInfo *ci,
                         const VkAllocationCallbacks *allocator,VkDevice *out) {
    auto original=create.load();
#ifdef PACIFIC_PROVOKING_VERTEX
    bool requested=false;
    for(uint32_t i=0;i<ci->enabledExtensionCount;++i)
        if(!strcmp(ci->ppEnabledExtensionNames[i],provoking)) requested=true;
#ifdef PACIFIC_BRESENHAM_TEST
    for(uint32_t i=0;i<ci->enabledExtensionCount;++i)
        if(!strcmp(ci->ppEnabledExtensionNames[i],lineExt)) requested=true;
#endif
    if(requested) {
        if(!ready(gpu))return VK_ERROR_EXTENSION_NOT_PRESENT;
        auto *pv=findIn<VkPhysicalDeviceProvokingVertexFeaturesEXT>(
            ci->pNext,VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROVOKING_VERTEX_FEATURES_EXT);
        if(pv && pv->transformFeedbackPreservesProvokingVertex)return VK_ERROR_FEATURE_NOT_PRESENT;
#ifdef PACIFIC_BRESENHAM_TEST
        auto *line=findIn<VkPhysicalDeviceLineRasterizationFeaturesEXT>(
            ci->pNext,VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_LINE_RASTERIZATION_FEATURES_EXT);
        if(line && (line->rectangularLines || line->smoothLines || line->stippledRectangularLines ||
                   line->stippledBresenhamLines || line->stippledSmoothLines))
            return VK_ERROR_FEATURE_NOT_PRESENT;
#endif
        auto copy=*ci;
        copy.enabledExtensionCount=0;
        auto names=static_cast<const char **>(calloc(ci->enabledExtensionCount,sizeof(char *)));
        if(!names)return VK_ERROR_OUT_OF_HOST_MEMORY;
        for(uint32_t i=0;i<ci->enabledExtensionCount;++i) {
            auto *name=ci->ppEnabledExtensionNames[i];
#ifdef PACIFIC_BRESENHAM_TEST
            if(!strcmp(name,lineExt))continue;
#endif
            if(strcmp(name,list)&&strcmp(name,provoking))names[copy.enabledExtensionCount++]=name;
        }
        copy.ppEnabledExtensionNames=names;
        auto status=original(gpu,&copy,allocator,out);
        free(names);
        __android_log_print(ANDROID_LOG_INFO,"PacificProvoking","device last=%u status=%d",
                            pv?pv->provokingVertexLast:0,status);
        return status;
    }
#endif
    for(uint32_t i=0;i<ci->enabledExtensionCount;++i) {
        if(strcmp(ci->ppEnabledExtensionNames[i],list)) continue;
        auto copy=*ci;
        auto n=--copy.enabledExtensionCount;
        auto names=static_cast<const char **>(calloc(n,sizeof(char *)));
        if(n && !names) return VK_ERROR_OUT_OF_HOST_MEMORY;
        for(uint32_t j=0;j<n;++j) names[j]=ci->ppEnabledExtensionNames[j+(j>=i)];
        copy.ppEnabledExtensionNames=names;
        auto status=original(gpu,&copy,allocator,out);
        free(names);
        return status;
    }
    return original(gpu,ci,allocator,out);
}

PFN_vkVoidFunction VKAPI_CALL proc(VkInstance instance,const char *name) {
    auto fn=real->proc(instance,name);
#ifdef PACIFIC_BRESENHAM_TEST
    if(instance && pinnedBase.load() && gdpa.load() && !strcmp(name,"vkCmdSetLineStippleEXT"))
        return reinterpret_cast<PFN_vkVoidFunction>(stipple);
#endif
    if (!fn || !instance) return fn;
#ifdef PACIFIC_PROVOKING_VERTEX
    fn=customProc(instance,name,fn);
#endif
    if (!strcmp(name,"vkEnumerateDeviceExtensionProperties")) {
        enumerate.store(reinterpret_cast<PFN_vkEnumerateDeviceExtensionProperties>(fn));
        return reinterpret_cast<PFN_vkVoidFunction>(extensions);
    }
    if (!strcmp(name,"vkGetPhysicalDeviceImageFormatProperties2")) {
        queries[0].store(reinterpret_cast<ImageQuery>(fn));
        return reinterpret_cast<PFN_vkVoidFunction>(getFormats<0>);
    }
    if (!strcmp(name,"vkGetPhysicalDeviceImageFormatProperties2KHR")) {
        queries[1].store(reinterpret_cast<ImageQuery>(fn));
        return reinterpret_cast<PFN_vkVoidFunction>(getFormats<1>);
    }
    if (!strcmp(name,"vkCreateDevice")) {
        create.store(reinterpret_cast<PFN_vkCreateDevice>(fn));
        return reinterpret_cast<PFN_vkVoidFunction>(make);
    }
    return fn;
}
int closeDevice(Device *) { return real->close(real); }
int openDevice(const Module *module,const char *id,Device **out) {
    static void *lib=dlopen("/vendor/lib64/hw/vulkan.pacific-original.so",RTLD_NOW|RTLD_LOCAL);
    if (!lib) {
        __android_log_print(ANDROID_LOG_ERROR,"PacificFmt","load failed %s",dlerror());
        return -ENOENT;
    }
    auto *hal=static_cast<Module *>(dlsym(lib,"HMI"));
    if (!hal || hal==module || hal->tag!=module->tag || strcmp(hal->id,"vulkan")) return -EINVAL;
#ifdef PACIFIC_PROVOKING_VERTEX
    identify(hal);
#endif
    hal->dso=lib;
    int err=hal->methods->open(hal,id,&real);
    if(err) return err;
    wrapped=*real;
    wrapped.proc=proc;
    wrapped.close=closeDevice;
    *out=&wrapped;
    return 0;
}
Methods methods{openDevice};
}
extern "C" {
__attribute__((visibility("default"))) Module HMI{
    0x48574d54,1,0x100,"vulkan","Pacific format lists","Pacific",&methods,nullptr,{}};
}
