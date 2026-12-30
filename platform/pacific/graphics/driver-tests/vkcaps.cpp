// SPDX-License-Identifier: Apache-2.0
// Print what the Vulkan driver reports, one "key=value" per line in a fixed order, so two
// runs can be compared with diff. Queries only; creates an instance and no device.
#include <vulkan/vulkan.h>
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#define F(s,field) printf(#s "." #field "=%u\n",(unsigned)s.field)

int main() {
    uint32_t iv=VK_API_VERSION_1_0; vkEnumerateInstanceVersion(&iv);
    printf("instance.version=%u.%u.%u\n",VK_VERSION_MAJOR(iv),VK_VERSION_MINOR(iv),VK_VERSION_PATCH(iv));
    VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO}; app.apiVersion=VK_API_VERSION_1_1; app.pApplicationName="pacific-vkcaps";
    VkInstanceCreateInfo ici{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO}; ici.pApplicationInfo=&app;
    VkInstance inst; if(vkCreateInstance(&ici,nullptr,&inst)!=VK_SUCCESS) { printf("error=vkCreateInstance\n"); return 1; }
    uint32_t n=0; vkEnumeratePhysicalDevices(inst,&n,nullptr);
    std::vector<VkPhysicalDevice> g(n); vkEnumeratePhysicalDevices(inst,&n,g.data());
    if(!n) { printf("error=no device\n"); return 1; }
    VkPhysicalDevice gpu=g[0];
    VkPhysicalDeviceProperties p; vkGetPhysicalDeviceProperties(gpu,&p);
    printf("device.name=%s\ndevice.api=%u.%u.%u\ndevice.driverVersion=0x%x\ndevice.vendor=0x%x\ndevice.id=0x%x\n",p.deviceName,
           VK_VERSION_MAJOR(p.apiVersion),VK_VERSION_MINOR(p.apiVersion),VK_VERSION_PATCH(p.apiVersion),p.driverVersion,p.vendorID,p.deviceID);
    uint32_t en=0; vkEnumerateDeviceExtensionProperties(gpu,nullptr,&en,nullptr);
    std::vector<VkExtensionProperties> e(en); vkEnumerateDeviceExtensionProperties(gpu,nullptr,&en,e.data());
    std::sort(e.begin(),e.end(),[](auto &a,auto &b){return strcmp(a.extensionName,b.extensionName)<0;});
    printf("extensions.count=%u\n",en);
    for(auto &x:e) printf("extension.%s=%u\n",x.extensionName,x.specVersion);
    if(p.apiVersion<VK_API_VERSION_1_1) { printf("note=device is Vulkan 1.0, no features2 query\n"); return 0; }

    // Feature structures. A driver ignores the ones it does not know and leaves them zero.
    VkPhysicalDeviceMultiviewFeatures multiview{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MULTIVIEW_FEATURES};
    VkPhysicalDevice16BitStorageFeatures storage16{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_16BIT_STORAGE_FEATURES,&multiview};
    VkPhysicalDeviceShaderFloat16Int8Features float16{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_FLOAT16_INT8_FEATURES,&storage16};
    VkPhysicalDeviceDescriptorIndexingFeatures indexing{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DESCRIPTOR_INDEXING_FEATURES,&float16};
    VkPhysicalDeviceFragmentDensityMapFeaturesEXT fdm{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FRAGMENT_DENSITY_MAP_FEATURES_EXT,&indexing};
    VkPhysicalDeviceRobustness2FeaturesEXT robust2{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ROBUSTNESS_2_FEATURES_EXT,&fdm};
    VkPhysicalDeviceImagelessFramebufferFeatures imageless{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_IMAGELESS_FRAMEBUFFER_FEATURES,&robust2};
    VkPhysicalDeviceTimelineSemaphoreFeatures timeline{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_TIMELINE_SEMAPHORE_FEATURES,&imageless};
    VkPhysicalDeviceSubgroupSizeControlFeaturesEXT subgroup{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SUBGROUP_SIZE_CONTROL_FEATURES_EXT,&timeline};
    VkPhysicalDeviceProvokingVertexFeaturesEXT provoking{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROVOKING_VERTEX_FEATURES_EXT,&subgroup};
    VkPhysicalDeviceLineRasterizationFeaturesEXT line{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_LINE_RASTERIZATION_FEATURES_EXT,&provoking};
    VkPhysicalDeviceSamplerYcbcrConversionFeatures ycbcr{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SAMPLER_YCBCR_CONVERSION_FEATURES,&line};
    VkPhysicalDeviceProtectedMemoryFeatures prot{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROTECTED_MEMORY_FEATURES,&ycbcr};
    VkPhysicalDeviceFeatures2 f{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2,&prot};
    vkGetPhysicalDeviceFeatures2(gpu,&f);
    auto &core=f.features;
    F(core,robustBufferAccess); F(core,fullDrawIndexUint32); F(core,imageCubeArray); F(core,independentBlend); F(core,sampleRateShading);
    F(core,multiDrawIndirect); F(core,drawIndirectFirstInstance); F(core,depthClamp); F(core,depthBiasClamp); F(core,samplerAnisotropy);
    F(core,textureCompressionETC2); F(core,textureCompressionASTC_LDR); F(core,textureCompressionBC); F(core,occlusionQueryPrecise);
    F(core,fragmentStoresAndAtomics); F(core,shaderStorageImageExtendedFormats); F(core,shaderUniformBufferArrayDynamicIndexing);
    F(core,shaderSampledImageArrayDynamicIndexing); F(core,shaderStorageBufferArrayDynamicIndexing); F(core,shaderStorageImageArrayDynamicIndexing);
    F(core,shaderClipDistance); F(core,shaderCullDistance); F(core,shaderFloat64); F(core,shaderInt64); F(core,shaderInt16);
    F(core,sparseBinding); F(core,sparseResidencyBuffer); F(core,sparseResidencyImage2D); F(core,variableMultisampleRate); F(core,inheritedQueries);
    F(multiview,multiview); F(multiview,multiviewGeometryShader); F(multiview,multiviewTessellationShader);
    F(storage16,storageBuffer16BitAccess); F(storage16,uniformAndStorageBuffer16BitAccess); F(storage16,storagePushConstant16); F(storage16,storageInputOutput16);
    F(float16,shaderFloat16); F(float16,shaderInt8);
    F(indexing,shaderSampledImageArrayNonUniformIndexing); F(indexing,shaderStorageBufferArrayNonUniformIndexing); F(indexing,descriptorBindingPartiallyBound);
    F(indexing,descriptorBindingUpdateUnusedWhilePending); F(indexing,descriptorBindingVariableDescriptorCount); F(indexing,runtimeDescriptorArray);
    F(indexing,descriptorBindingSampledImageUpdateAfterBind); F(indexing,descriptorBindingStorageBufferUpdateAfterBind);
    F(fdm,fragmentDensityMap); F(fdm,fragmentDensityMapDynamic); F(fdm,fragmentDensityMapNonSubsampledImages);
    F(robust2,robustBufferAccess2); F(robust2,robustImageAccess2); F(robust2,nullDescriptor);
    F(imageless,imagelessFramebuffer); F(timeline,timelineSemaphore);
    F(subgroup,subgroupSizeControl); F(subgroup,computeFullSubgroups);
    F(provoking,provokingVertexLast); F(provoking,transformFeedbackPreservesProvokingVertex);
    F(line,rectangularLines); F(line,bresenhamLines); F(line,smoothLines);
    F(ycbcr,samplerYcbcrConversion); F(prot,protectedMemory);

    VkPhysicalDeviceMultiviewProperties mvp{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MULTIVIEW_PROPERTIES};
    VkPhysicalDeviceRobustness2PropertiesEXT r2p{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ROBUSTNESS_2_PROPERTIES_EXT,&mvp};
    VkPhysicalDeviceFragmentDensityMapPropertiesEXT fdmp{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FRAGMENT_DENSITY_MAP_PROPERTIES_EXT,&r2p};
    VkPhysicalDeviceDepthStencilResolveProperties dsr{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DEPTH_STENCIL_RESOLVE_PROPERTIES,&fdmp};
    VkPhysicalDeviceSubgroupProperties sgp{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SUBGROUP_PROPERTIES,&dsr};
    VkPhysicalDevicePushDescriptorPropertiesKHR pdp{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PUSH_DESCRIPTOR_PROPERTIES_KHR,&sgp};
    VkPhysicalDeviceProperties2 p2{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2,&pdp};
    vkGetPhysicalDeviceProperties2(gpu,&p2);
    auto &limits=p2.properties.limits;
    F(limits,maxImageDimension2D); F(limits,maxImageArrayLayers); F(limits,maxUniformBufferRange); F(limits,maxStorageBufferRange);
    F(limits,maxPushConstantsSize); F(limits,maxBoundDescriptorSets); F(limits,maxPerStageDescriptorSamplers); F(limits,maxPerStageDescriptorUniformBuffers);
    F(limits,maxPerStageDescriptorStorageBuffers); F(limits,maxPerStageDescriptorSampledImages); F(limits,maxPerStageDescriptorStorageImages);
    F(limits,maxDescriptorSetUniformBuffersDynamic); F(limits,maxDescriptorSetStorageBuffersDynamic); F(limits,maxVertexInputAttributes);
    F(limits,maxColorAttachments); F(limits,maxComputeWorkGroupInvocations); F(limits,minUniformBufferOffsetAlignment); F(limits,minStorageBufferOffsetAlignment);
    F(limits,framebufferColorSampleCounts); F(limits,framebufferDepthSampleCounts); F(limits,maxDrawIndirectCount); F(limits,maxSamplerAnisotropy);
    F(limits,timestampComputeAndGraphics); F(limits,strictLines); F(limits,standardSampleLocations);
    F(mvp,maxMultiviewViewCount); F(mvp,maxMultiviewInstanceIndex);
    F(r2p,robustStorageBufferAccessSizeAlignment); F(r2p,robustUniformBufferAccessSizeAlignment);
    printf("fdmp.minFragmentDensityTexelSize=%ux%u\nfdmp.maxFragmentDensityTexelSize=%ux%u\n",fdmp.minFragmentDensityTexelSize.width,fdmp.minFragmentDensityTexelSize.height,
           fdmp.maxFragmentDensityTexelSize.width,fdmp.maxFragmentDensityTexelSize.height);
    F(fdmp,fragmentDensityInvocations);
    F(dsr,supportedDepthResolveModes); F(dsr,supportedStencilResolveModes); F(dsr,independentResolveNone); F(dsr,independentResolve);
    F(sgp,subgroupSize); F(sgp,supportedStages); F(sgp,supportedOperations);
    F(pdp,maxPushDescriptors);
    // Formats that decide what content can use.
    struct { const char *n; VkFormat f; } fm[]={{"R8G8B8A8_UNORM",VK_FORMAT_R8G8B8A8_UNORM},{"R8G8B8A8_SRGB",VK_FORMAT_R8G8B8A8_SRGB},{"B8G8R8A8_UNORM",VK_FORMAT_B8G8R8A8_UNORM},
        {"A2B10G10R10_UNORM",VK_FORMAT_A2B10G10R10_UNORM_PACK32},{"R16G16B16A16_SFLOAT",VK_FORMAT_R16G16B16A16_SFLOAT},{"B10G11R11_UFLOAT",VK_FORMAT_B10G11R11_UFLOAT_PACK32},
        {"R32_SFLOAT",VK_FORMAT_R32_SFLOAT},{"R32G32B32A32_SFLOAT",VK_FORMAT_R32G32B32A32_SFLOAT},{"R8G8_UNORM",VK_FORMAT_R8G8_UNORM},{"D16_UNORM",VK_FORMAT_D16_UNORM},
        {"D24_UNORM_S8_UINT",VK_FORMAT_D24_UNORM_S8_UINT},{"D32_SFLOAT",VK_FORMAT_D32_SFLOAT},{"D32_SFLOAT_S8_UINT",VK_FORMAT_D32_SFLOAT_S8_UINT},
        {"ASTC_4x4_UNORM",VK_FORMAT_ASTC_4x4_UNORM_BLOCK},{"ETC2_R8G8B8A8_UNORM",VK_FORMAT_ETC2_R8G8B8A8_UNORM_BLOCK},{"BC1_RGBA_UNORM",VK_FORMAT_BC1_RGBA_UNORM_BLOCK}};
    for(auto &x:fm) { VkFormatProperties fp; vkGetPhysicalDeviceFormatProperties(gpu,x.f,&fp); printf("format.%s=linear:0x%x,optimal:0x%x,buffer:0x%x\n",x.n,fp.linearTilingFeatures,fp.optimalTilingFeatures,fp.bufferFeatures); }
    return 0;
}
