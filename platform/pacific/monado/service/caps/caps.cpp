// SPDX-License-Identifier: MIT
// Isolate the Vulkan features needed by the Monado IPC client.
#include <android/log.h>
#include <android/hardware_buffer.h>
#include <jni.h>
#include <vulkan/vulkan.h>
#include <vulkan/vulkan_android.h>
#include <algorithm>
#include <cstring>
#include <string>
#include <vector>
#define LOG(...) __android_log_print(ANDROID_LOG_INFO, "PacificVkCaps", __VA_ARGS__)
namespace {
using Names=std::vector<const char*>;
using Props=std::vector<VkExtensionProperties>;
bool has(const Props &p,const char *n) {
    return std::any_of(p.begin(),p.end(),[&](const auto &v){return !strcmp(n,v.extensionName);});
}
#include "formats.h"
void exercise(unsigned minor, bool surface) {
    LOG("begin instance=1.%u surface=%d",minor,surface);
    VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
    app.apiVersion=VK_MAKE_VERSION(1,minor,0);
    app.pApplicationName="hello_xr";
    app.pEngineName="hello_xr";
    Names names{"VK_KHR_external_fence_capabilities","VK_KHR_external_memory_capabilities",
                "VK_KHR_external_semaphore_capabilities","VK_KHR_get_physical_device_properties2"};
    if(surface){names.push_back("VK_KHR_surface");names.push_back("VK_KHR_android_surface");}
    VkInstanceCreateInfo ci{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    ci.pApplicationInfo=&app;
    ci.enabledExtensionCount=names.size();
    ci.ppEnabledExtensionNames=names.data();
    VkInstance instance{};
    VkResult r=vkCreateInstance(&ci,nullptr,&instance);
    if(r!=VK_SUCCESS){ LOG("instance result=%d",r); return; }
    uint32_t count=1;
    VkPhysicalDevice gpu{};
    if(vkEnumeratePhysicalDevices(instance,&count,&gpu)<0 || !count){vkDestroyInstance(instance,nullptr);return;}
    VkPhysicalDeviceProperties properties{};
    vkGetPhysicalDeviceProperties(gpu,&properties);
    LOG("gpu=%s version=%u driver=%u",properties.deviceName,properties.apiVersion,properties.driverVersion);
    vkEnumerateDeviceExtensionProperties(gpu,nullptr,&count,nullptr);
    Props deviceProps(count);
    vkEnumerateDeviceExtensionProperties(gpu,nullptr,&count,deviceProps.data());
    std::string extensions;
    for(auto &e:deviceProps){extensions+=" ";extensions+=e.extensionName;}
    LOG("reported n=%u%s",count,extensions.c_str());
    vkGetPhysicalDeviceQueueFamilyProperties(gpu,&count,nullptr);
    std::vector<VkQueueFamilyProperties> family(count);
    vkGetPhysicalDeviceQueueFamilyProperties(gpu,&count,family.data());
    VkDeviceQueueCreateInfo q{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
    while(q.queueFamilyIndex<count && !(family[q.queueFamilyIndex].queueFlags&VK_QUEUE_GRAPHICS_BIT)) ++q.queueFamilyIndex;
    float priority=0.f;
    q.queueCount=1; q.pQueuePriorities=&priority;
    if (minor==1 && surface) exerciseLists(gpu,q,deviceProps);
    VkPhysicalDeviceFeatures features{};
    auto create=reinterpret_cast<PFN_vkCreateDevice>(vkGetInstanceProcAddr(instance,"vkCreateDevice"));
    auto test=[&](const char *tag,const Names &list) {
        VkDeviceCreateInfo d{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
        d.queueCreateInfoCount=1; d.pQueueCreateInfos=&q; d.pEnabledFeatures=&features;
        d.enabledExtensionCount=list.size(); d.ppEnabledExtensionNames=list.data();
        VkDevice device{};
        auto result=create(gpu,&d,nullptr,&device);
        int ahb=0;
        if(result==VK_SUCCESS){
            ahb=vkGetDeviceProcAddr(device,"vkGetAndroidHardwareBufferPropertiesANDROID")!=nullptr;
            vkDestroyDevice(device,nullptr);
        }
        LOG("instance=1.%u surface=%d test=%s n=%zu result=%d ahb=%d",minor,surface,tag,list.size(),result,ahb);
        return result;
    };
    Names required{"VK_KHR_dedicated_allocation","VK_KHR_external_fence","VK_KHR_external_memory",
                   "VK_KHR_external_semaphore","VK_KHR_get_memory_requirements2",
                   "VK_ANDROID_external_memory_android_hardware_buffer","VK_KHR_sampler_ycbcr_conversion",
                   "VK_KHR_maintenance1","VK_KHR_bind_memory2","VK_EXT_queue_family_foreign"};
    Names all=required;
    for(auto n:{"VK_KHR_external_semaphore_fd","VK_KHR_external_fence_fd","VK_KHR_image_format_list",
                "VK_KHR_timeline_semaphore","VK_EXT_image_tiling_control"}) if(has(deviceProps,n)) all.push_back(n);
    if (!surface && minor==0 && !has(deviceProps,"VK_KHR_image_format_list")) {
        auto old=all;
        old.push_back("VK_KHR_image_format_list");
        test("legacy-required-image-format-list", old);
    }
    Names reported;
    for(auto n:all) {
        if(has(deviceProps,n)) reported.push_back(n);
        else LOG("required but absent %s",n);
    }
    if(test("monado",all)!=VK_SUCCESS) {
        if(reported.size()!=all.size()) test("reported",reported);
        if(test("mandatory",required)!=VK_SUCCESS) {
            Names minimal{"VK_ANDROID_external_memory_android_hardware_buffer","VK_EXT_queue_family_foreign"};
            if(minor==1) test("core-1.1",minimal);
        }
    }
    if(surface) {
        all.push_back("VK_KHR_swapchain");
        test("with-wsi",all);
    }
    vkDestroyInstance(instance,nullptr);
}
}
extern "C" JNIEXPORT jboolean JNICALL Java_org_gorevival_xr14_monadocaps_Probe_probe(JNIEnv *,jclass) {
    for (unsigned n : {1u,2u,6u}) {
        for (unsigned flags : {0x100u, 0x200u, 0x300u, 0x2000100u, 0x2000300u}) {
            if (n!=6 && (flags & AHARDWAREBUFFER_USAGE_GPU_CUBE_MAP)) continue;
            AHardwareBuffer_Desc d{}, got{};
            d.width=d.height=256;
            d.layers=n;
            d.format=AHARDWAREBUFFER_FORMAT_R8G8B8A8_UNORM;
            d.usage=flags;
            int support=AHardwareBuffer_isSupported(&d);
            AHardwareBuffer *buffer=nullptr;
            int result=AHardwareBuffer_allocate(&d,&buffer);
            if (result==0 && buffer) {
                AHardwareBuffer_describe(buffer,&got);
                AHardwareBuffer_release(buffer);
            }
            LOG("AHB requestedLayers=%u flags=0x%x supported=%d result=%d actualLayers=%u stride=%u", n,flags,support,result,got.layers,got.stride);
        }
    }
    for (auto surface:{false,true}) for (unsigned minor:{0u,1u}) exercise(minor,surface);
    LOG("finished");
    return JNI_TRUE;
}
