// dEQP exercises the private Pixel XL HAL directly. Unlike the demo
// shim, preserve the requested API, feature chain and extension lists.
#include <android/log.h>
#include <dlfcn.h>
#include <pthread.h>
#include <stdint.h>
#include <string.h>
#include <vulkan/vulkan.h>
#include "hal.h"

static pthread_once_t once=PTHREAD_ONCE_INIT;
static Driver *driver;
static PFN_vkEnumerateInstanceVersion version;

static void open_hal(void) {
    void *handle=dlopen("libmarlin.so",RTLD_NOW|RTLD_LOCAL);
    if (!handle) {
        __android_log_print(ANDROID_LOG_ERROR,"GoCTS","HAL load failed %s",dlerror());
        return;
    }
    const Module *m=dlsym(handle,"HMI");
    if (!m || m->tag!=0x48574d54 || !m->id || strcmp(m->id,"vulkan") ||
        !m->methods || !m->methods->open) return;
    Device *d=NULL;
    if (m->methods->open(m,"vk0",&d) || !d || d->tag!=0x48574454) return;
    Driver *v=(Driver*)d;
    if (!v->get || !v->create || !v->enumerate) return;
    version=(PFN_vkEnumerateInstanceVersion)v->get(NULL,"vkEnumerateInstanceVersion");
    uint32_t api=0;
    if (!version || version(&api)!=VK_SUCCESS || api!=VK_MAKE_VERSION(1,1,87)) return;
    driver=v;
    __android_log_write(ANDROID_LOG_INFO,"GoCTS","Pixel XL Vulkan HAL ready 1.1.87");
}

VKAPI_ATTR VkResult VKAPI_CALL vkEnumerateInstanceVersion(uint32_t *api) {
    pthread_once(&once,open_hal);
    return driver ? version(api) : VK_ERROR_INITIALIZATION_FAILED;
}
VKAPI_ATTR VkResult VKAPI_CALL vkEnumerateInstanceLayerProperties(uint32_t *count,
        VkLayerProperties *props) {
    (void)props;
    *count=0;
    return VK_SUCCESS;
}
VKAPI_ATTR VkResult VKAPI_CALL vkEnumerateInstanceExtensionProperties(const char *layer,
        uint32_t *count,VkExtensionProperties *props) {
    pthread_once(&once,open_hal);
    return driver ? driver->enumerate(layer,count,props) : VK_ERROR_INITIALIZATION_FAILED;
}
VKAPI_ATTR VkResult VKAPI_CALL vkCreateInstance(const VkInstanceCreateInfo *info,
        const VkAllocationCallbacks *allocator,VkInstance *out) {
    pthread_once(&once,open_hal);
    if (!driver) return VK_ERROR_INITIALIZATION_FAILED;
    if (info->enabledLayerCount) return VK_ERROR_LAYER_NOT_PRESENT;
    VkResult result=driver->create(info,allocator,out);
    __android_log_print(ANDROID_LOG_INFO,"GoCTS","HAL create instance result=%d",result);
    return result;
}
VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL vkGetInstanceProcAddr(VkInstance instance,const char *name) {
    pthread_once(&once,open_hal);
    if (!driver || !name) return NULL;
#define ENTRY(f) if (!strcmp(name,#f)) return (PFN_vkVoidFunction)f
    ENTRY(vkCreateInstance);
    ENTRY(vkEnumerateInstanceVersion);
    ENTRY(vkEnumerateInstanceLayerProperties);
    ENTRY(vkEnumerateInstanceExtensionProperties);
#undef ENTRY
    return driver->get(instance,name);
}
