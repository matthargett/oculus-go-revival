// SPDX-License-Identifier: GPL-2.0-only
#include <vulkan/vulkan.h>
#include <stdio.h>
#include <string.h>
int main(void){
    setbuf(stdout,NULL);
    VkApplicationInfo a={.sType=VK_STRUCTURE_TYPE_APPLICATION_INFO,.pApplicationName="Pacific",.apiVersion=VK_API_VERSION_1_1};
    VkInstanceCreateInfo i={.sType=VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO,.pApplicationInfo=&a};
    VkInstance instance;
    VkResult r=vkCreateInstance(&i,NULL,&instance);
    printf("vkCreateInstance=%d\n",r);
    if(r)return 1;
    VkPhysicalDevice gpu;
    uint32_t count=1;
    r=vkEnumeratePhysicalDevices(instance,&count,&gpu);
    printf("vkEnumeratePhysicalDevices=%d count=%u\n",r,count);
    if(r||!count)return 2;
    VkPhysicalDeviceMultiviewFeatures m={.sType=VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MULTIVIEW_FEATURES};
    VkPhysicalDeviceFeatures2 f={.sType=VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2,.pNext=&m};
    VkPhysicalDeviceProperties p;
    vkGetPhysicalDeviceProperties(gpu,&p);
    vkGetPhysicalDeviceFeatures2(gpu,&f);
    printf("%s Vulkan %d.%d.%d multiview=%d\n",p.deviceName,VK_VERSION_MAJOR(p.apiVersion),VK_VERSION_MINOR(p.apiVersion),VK_VERSION_PATCH(p.apiVersion),m.multiview);
    VkExtensionProperties e[256];
    count=256;
    if(!vkEnumerateDeviceExtensionProperties(gpu,NULL,&count,e))
        for(uint32_t j=0;j<count;j++)if(strstr(e[j].extensionName,"external_memory_android")||strstr(e[j].extensionName,"multiview"))puts(e[j].extensionName);
    vkDestroyInstance(instance,NULL);
    return m.multiview?0:3;
}
