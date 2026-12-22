// SPDX-License-Identifier: Apache-2.0
// Host-only. Fake Vulkan state is never submitted to a driver or GPU.
#include <cassert>
#include <cstdio>
#include "hal.cpp"

namespace {
using namespace pacific_pc;
constexpr uintptr_t imageBase=0x1000000;
constexpr uintptr_t owner=0x7000;
uint64_t dispatch[2]={0,owner};
auto device=reinterpret_cast<VkDevice>(dispatch);
VkAllocationCallbacks callbacks{};
VkResult driverStatus;
VkPipeline slots[4];
unsigned freed,issued;
bool matched=true;

template<class T> void put(void *ptr,unsigned off,T x) {
    memcpy(static_cast<unsigned char *>(ptr)+off,&x,sizeof(x));
}

struct Fixture {
    alignas(8) unsigned char p[0x1010]{},bo[0x120]{};
    uint32_t words[2][16]{};
    static constexpr uint32_t before=0x31c;
    Fixture(bool two=true) {
        put(p,0,imageBase+0x188630);
        put(p,8,12u);
        put(p,0x58,owner);
        put(p,0xaa0,bo);
        put(bo,0,imageBase+0x1890f0);
        put(bo,0xe0,sizeof(words));
        put(bo,0x100,words);
        for(unsigned i=0;i<(two?2u:1u);++i) {
            put(p,i?0xa64:0x570,before+i);
            put(p,i?0xbe8:0xab0,words[i]);
            put(p,i?0xbf0:0xab8,16u);
            words[i][0]=0x40e0a001;
            words[i][2]=0x40e1b001;
            words[i][4]=0x48e09401;
            words[i][6]=0x40e38401;
            words[i][7]=before+i;
        }
    }
    VkPipeline handle(){return reinterpret_cast<VkPipeline>(p);}
    Result inspectState(Plan &plan){return inspect(imageBase,owner,reinterpret_cast<Address>(p),plan);}
};

VkResult VKAPI_CALL createGraphics(VkDevice dev,VkPipelineCache,uint32_t count,
        const VkGraphicsPipelineCreateInfo *,const VkAllocationCallbacks *a,VkPipeline *out) {
    assert(dev==device && a==&callbacks && count<=4);
    ++issued;
    memcpy(out,slots,sizeof(VkPipeline)*count);
    return driverStatus;
}
void VKAPI_CALL discard(VkDevice dev,VkPipeline p,const VkAllocationCallbacks *a) {
    assert(dev==device && p==slots[1] && a==&callbacks);
    ++freed;
}
PFN_vkVoidFunction VKAPI_CALL lookup(VkDevice dev,const char *name) {
    assert(dev==device);
    if(!strcmp(name,"vkGetDeviceProcAddr"))return reinterpret_cast<PFN_vkVoidFunction>(lookup);
    if(!strcmp(name,"vkCreateGraphicsPipelines"))return reinterpret_cast<PFN_vkVoidFunction>(createGraphics);
    if(!strcmp(name,"vkDestroyPipeline"))return reinterpret_cast<PFN_vkVoidFunction>(discard);
    return nullptr;
}
void VKAPI_CALL info(VkPhysicalDevice,VkPhysicalDeviceProperties *out) {
    out->vendorID=0x5143;
    out->deviceID=matched?0x05030004:0x05040000;
    out->driverVersion=0x80180000;
}
VkResult VKAPI_CALL enumerateMock(VkPhysicalDevice,const char *,uint32_t *count,VkExtensionProperties *out) {
    if(!out){*count=1;return VK_SUCCESS;}
    if(!*count)return VK_INCOMPLETE;
    *count=1;
    strcpy(out[0].extensionName,"VK_native");
    return VK_SUCCESS;
}
void VKAPI_CALL featuresMock(VkPhysicalDevice,VkPhysicalDeviceFeatures2 *f) {f->features.geometryShader=1;}
void VKAPI_CALL propertiesMock(VkPhysicalDevice gpu,VkPhysicalDeviceProperties2 *p) {info(gpu,&p->properties);}
const void *next;
VkResult VKAPI_CALL createDevice(VkPhysicalDevice,const VkDeviceCreateInfo *ci,
                                  const VkAllocationCallbacks *a,VkDevice *out) {
    assert(ci->enabledExtensionCount==1 && !strcmp(ci->ppEnabledExtensionNames[0],"VK_native"));
    assert(ci->pNext==next && a==&callbacks);
    *out=device;
    return driverStatus;
}

void testDevice() {
    properties.store(info);
    gdpa.store(lookup);
    create.store(createDevice);
    enumerate.store(enumerateMock);
    uint32_t n=0;
    assert(extensions(nullptr,nullptr,&n,nullptr)==VK_SUCCESS && n==2);
    pinnedBase.store(imageBase);
    assert(extensions(nullptr,nullptr,&n,nullptr)==VK_SUCCESS && n==3);
    VkExtensionProperties e[3]{};
    for(uint32_t room=0;room<3;++room){
        n=room;
        assert(extensions(nullptr,nullptr,&n,e)==VK_INCOMPLETE && n==room);
    }
    n=3;
    assert(extensions(nullptr,nullptr,&n,e)==VK_SUCCESS && n==3);
    assert(!strcmp(e[1].extensionName,list) && !strcmp(e[2].extensionName,provoking));
    assert(e[2].specVersion==1);
    for(unsigned i=0;i<2;++i) {
        features2[i].store(featuresMock);
        properties2[i].store(propertiesMock);
        VkPhysicalDeviceProvokingVertexFeaturesEXT f{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROVOKING_VERTEX_FEATURES_EXT};
        VkPhysicalDeviceFeatures2 fs{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2,&f};
        VkPhysicalDeviceProvokingVertexPropertiesEXT p{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROVOKING_VERTEX_PROPERTIES_EXT};
        VkPhysicalDeviceProperties2 ps{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2,&p};
        (i?getFeatures<1>:getFeatures<0>)(nullptr,&fs);
        (i?getProperties<1>:getProperties<0>)(nullptr,&ps);
        assert(f.provokingVertexLast && !f.transformFeedbackPreservesProvokingVertex && fs.features.geometryShader);
        assert(p.provokingVertexModePerPipeline && !p.transformFeedbackPreservesTriangleFanProvokingVertex);
        assert(ps.properties.vendorID==0x5143);
        const char *names[]={list,"VK_native",provoking};
        VkDeviceCreateInfo ci{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
        ci.enabledExtensionCount=3;
        ci.ppEnabledExtensionNames=names;
        ci.pNext=&fs;
        next=ci.pNext;
        VkDevice out{};
        driverStatus=VK_SUCCESS;
        assert(make(nullptr,&ci,&callbacks,&out)==VK_SUCCESS && out==device);
        assert(ci.pNext==&fs && fs.pNext==&f && ci.enabledExtensionCount==3 && names[0]==list);
        driverStatus=VK_ERROR_OUT_OF_DEVICE_MEMORY;
        assert(make(nullptr,&ci,&callbacks,&out)==driverStatus);
        f.transformFeedbackPreservesProvokingVertex=1;
        assert(make(nullptr,&ci,&callbacks,&out)==VK_ERROR_FEATURE_NOT_PRESENT);
        matched=false;
        assert(make(nullptr,&ci,&callbacks,&out)==VK_ERROR_EXTENSION_NOT_PRESENT);
        assert(extensions(nullptr,nullptr,&n,nullptr)==VK_SUCCESS && n==2);
        matched=true;
    }
}

void testPipelines(bool two) {
    Fixture first(two),last(two),normal(two);
    VkPipelineRasterizationProvokingVertexStateCreateInfoEXT mode[2]{};
    VkPipelineRasterizationStateCreateInfo rs[3]{};
    VkGraphicsPipelineCreateInfo infos[4]{};
    for(int i=0;i<3;++i) {
        rs[i].sType=VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
        if(i<2) {
            mode[i].sType=VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_PROVOKING_VERTEX_STATE_CREATE_INFO_EXT;
            mode[i].provokingVertexMode=i?VK_PROVOKING_VERTEX_MODE_LAST_VERTEX_EXT:VK_PROVOKING_VERTEX_MODE_FIRST_VERTEX_EXT;
            rs[i].pNext=&mode[i];
        }
        infos[i].pRasterizationState=&rs[i];
    }
    slots[0]=first.handle();slots[1]=last.handle();slots[2]=normal.handle();slots[3]=nullptr;
    VkPipeline out[4]{};
    issued=freed=0;
    driverStatus=VK_SUCCESS;
    auto getDevice=reinterpret_cast<PFN_vkGetDeviceProcAddr>(customProc(nullptr,"vkGetDeviceProcAddr",
        reinterpret_cast<PFN_vkVoidFunction>(lookup)));
    assert(getDevice==deviceProc);
    auto table=reinterpret_cast<PFN_vkGetDeviceProcAddr>(getDevice(device,"vkGetDeviceProcAddr"));
    assert(table==getDevice);
    auto entry=reinterpret_cast<PFN_vkCreateGraphicsPipelines>(table(device,"vkCreateGraphicsPipelines"));
    assert(entry==graphics);
    assert(entry(device,nullptr,3,infos,&callbacks,out)==VK_SUCCESS);
    assert(!freed && issued==1 && out[1]==slots[1]);
    for(unsigned i=0;i<(two?2u:1u);++i) {
        assert(first.words[i][7]==Fixture::before+i);
        assert(last.words[i][7]==((Fixture::before+i)|lastBit));
        assert(normal.words[i][7]==Fixture::before+i);
        assert(load<uint32_t>(reinterpret_cast<Address>(last.p),i?0xa64:0x570)==last.words[i][7]);
    }
    Fixture bad(two);
    bad.words[two?1:0][6]^=1;
    slots[1]=bad.handle();
    assert(entry(device,nullptr,3,infos,&callbacks,out)==VK_ERROR_UNKNOWN);
    assert(freed==1 && issued==2 && out[0]==slots[0] && !out[1] && out[2]==slots[2]);
    assert(bad.words[0][7]==Fixture::before);
    Fixture partial(two);
    slots[1]=partial.handle();
    driverStatus=VK_ERROR_OUT_OF_HOST_MEMORY;
    assert(entry(device,nullptr,4,infos,&callbacks,out)==driverStatus);
    assert(out[1]==slots[1] && !out[3] && partial.words[0][7]==(Fixture::before|lastBit));
}

void testGuards() {
    Fixture x;
    Plan plan;
    x.words[1][7]^=1;
    assert(x.inspectState(plan)==Result::state && !plan.count);
    put(x.p,0xbe8,x.words[0]);
    assert(x.inspectState(plan)==Result::stream);
    put(x.bo,0xe0,uintptr_t(16));
    assert(x.inspectState(plan)==Result::extent);
    put(x.bo,0,uintptr_t(0));
    assert(x.inspectState(plan)==Result::buffer);
    put(x.p,0x58,uintptr_t(0));
    assert(x.inspectState(plan)==Result::owner);
    put(x.p,8,11u);
    assert(x.inspectState(plan)==Result::object);
}
}

int main() {
    testDevice();
    testGuards();
    testPipelines(false);
    testPipelines(true);
    puts("Provoking vertex dispatch, creation, stream and refusal tests passed");
}
