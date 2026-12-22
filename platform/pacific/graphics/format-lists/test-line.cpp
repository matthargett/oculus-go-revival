// SPDX-License-Identifier: Apache-2.0
// Synthetic CPU-side state. No real submission.
#include <cassert>
#include <cstdio>
#include "hal.cpp"

using namespace pacific_pc;
namespace {
constexpr uintptr_t imageBase=0x1000000;
constexpr uintptr_t owner=0x7000;
uint64_t dispatch[2]={0,owner};
auto device=reinterpret_cast<VkDevice>(dispatch);
VkPipeline slots[2]{};
unsigned rejected=0;
template<class T> void put(void *ptr,unsigned off,T x) {
    memcpy(static_cast<unsigned char *>(ptr)+off,&x,sizeof(x));
}
struct Fixture {
    alignas(8) unsigned char p[0x1010]{},bo[0x120]{};
    uint32_t words[2][60]{};
    unsigned su;
    explicit Fixture(bool prefixed):su(prefixed?18:14) {
        put(p,0,imageBase+0x188630);
        put(p,8,12u);
        put(p,0x58,owner);
        put(p,0xaa0,bo);
        put(bo,0,imageBase+0x1890f0);
        put(bo,0xe0,sizeof(words));
        put(bo,0x100,words);
        put(p,0x568,0x2012u);
        for(unsigned i=0;i<2;++i) {
            put(p,i?0xa64:0x570,8u);
            put(p,i?0xbe8:0xab0,words[i]);
            put(p,i?0xbf0:0xab8,60u);
            auto w=words[i];
            w[0]=0x40e0a001;
            w[2]=0x40e1b001;
            w[4]=0x48e09401;
            w[6]=0x40e38401;
            w[7]=8;
            if(prefixed)w[8]=0x48e7c083;
            w[su-6]=0x70dc001c;
            w[su-5]=0xe000;
            w[su-3]=0xe005;
            w[su-1]=0xe090;
            w[su]=0x2012;
            w[su+1]=0xe0a2;
        }
    }
    VkPipeline handle(){return reinterpret_cast<VkPipeline>(p);}
};
VkResult VKAPI_CALL createGraphics(VkDevice,VkPipelineCache,uint32_t count,
        const VkGraphicsPipelineCreateInfo *,const VkAllocationCallbacks *,VkPipeline *out) {
    assert(count==2);
    memcpy(out,slots,sizeof(slots));
    return VK_SUCCESS;
}
void VKAPI_CALL discard(VkDevice,VkPipeline p,const VkAllocationCallbacks *) {
    assert(p==slots[1]);
    ++rejected;
}
PFN_vkVoidFunction VKAPI_CALL lookup(VkDevice,const char *name) {
    if(!strcmp(name,"vkCreateGraphicsPipelines"))return reinterpret_cast<PFN_vkVoidFunction>(createGraphics);
    if(!strcmp(name,"vkDestroyPipeline"))return reinterpret_cast<PFN_vkVoidFunction>(discard);
    return nullptr;
}
void trial(bool prefixed,bool last,bool corrupt,unsigned samples=1,bool lines=true) {
    Fixture a(prefixed),b(prefixed);
    slots[0]=a.handle(); slots[1]=b.handle();
    VkPipelineRasterizationProvokingVertexStateCreateInfoEXT pv{
        VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_PROVOKING_VERTEX_STATE_CREATE_INFO_EXT,nullptr,
        VK_PROVOKING_VERTEX_MODE_LAST_VERTEX_EXT};
    VkPipelineRasterizationLineStateCreateInfoEXT line{
        VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_LINE_STATE_CREATE_INFO_EXT,last?&pv:nullptr,
        VK_LINE_RASTERIZATION_MODE_BRESENHAM_EXT};
    VkPipelineRasterizationStateCreateInfo rs[2]{};
    VkGraphicsPipelineCreateInfo infos[2]{};
    for(unsigned i=0;i<2;++i) {
        rs[i].sType=VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
        rs[i].pNext=i?&line:nullptr;
        infos[i].pRasterizationState=&rs[i];
    }
    if(corrupt)b.words[1][b.su-1]^=1;
    VkPipelineInputAssemblyStateCreateInfo ia{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
    ia.topology=lines?VK_PRIMITIVE_TOPOLOGY_LINE_LIST:VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    VkPipelineMultisampleStateCreateInfo ms{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
    ms.rasterizationSamples=VkSampleCountFlagBits(samples);
    infos[1].pInputAssemblyState=&ia;
    infos[1].pMultisampleState=&ms;
    const auto off=b.su-6;
    uint32_t code=samples>>1;
    unsigned mirrors[]={0x564,0x5dc,0x5e4};
    unsigned ras[]={8,18,37},dest[]={10,20,38};
    for(unsigned offset:mirrors)put(b.p,offset,code);
    for(auto &packet:b.words) {
        auto *w=packet+off;
        w[9]=0xe0a3;
        w[17]=0xe704;
        w[19]=0xe705;
        w[36]=0x48e14285;
        for(unsigned i=0;i<3;++i)w[ras[i]]=w[dest[i]]=code;
    }
    if(corrupt && samples>1) {
        b.words[1][b.su-1]=0xe090;
        b.words[1][off+38]^=4;
    }
    VkPipeline out[2]{};
    rejected=0;
    assert(graphics(device,nullptr,2,infos,nullptr,out)==(corrupt?VK_ERROR_UNKNOWN:VK_SUCCESS));
    assert(rejected==unsigned(corrupt) && out[0]==slots[0] && out[1]==(corrupt?nullptr:slots[1]));
    for(unsigned i=0;i<2;++i) {
        assert(a.words[i][a.su]==0x2012 && a.words[i][7]==8);
        assert(b.words[i][b.su]==(corrupt?0x2012u:0x12u));
        assert(b.words[i][7]==(last && !corrupt?0x408u:8u));
    }
    auto expected=(!corrupt && samples>1 && lines)?code|4:code;
    for(unsigned i=0;i<3;++i) {
        assert(load<uint32_t>(reinterpret_cast<Address>(b.p),mirrors[i])==expected);
        assert(b.words[0][off+ras[i]]==code && b.words[1][off+ras[i]]==code);
        assert(b.words[0][off+dest[i]]==expected);
        assert(b.words[1][off+dest[i]]==(corrupt && samples>1 && i==2?code^4:expected));
    }
    assert(load<uint32_t>(reinterpret_cast<Address>(b.p),0x568)==(corrupt?0x2012u:0x12u));
}
}
int main(){
    gdpa.store(lookup);
    pinnedBase.store(imageBase);
    for(unsigned samples=1;samples<=4;samples*=2) {
        for(unsigned i=0;i<8;++i)trial(i&1,i&2,i&4,samples);
        trial(true,true,false,samples,false);
    }
    std::puts("Bresenham guard and simultaneous LAST tests passed");
}
