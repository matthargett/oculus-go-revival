// SPDX-License-Identifier: Apache-2.0
// Descriptor-set rebinding shim.
//
// Vulkan lets an application bind descriptor sets with one pipeline layout and draw with a
// pipeline created from another, as long as the sets the pipeline uses are compatible. Some
// drivers assume the layout given to the most recent bind call is the bound pipeline's layout.
// This shim removes that assumption from what the driver sees:
//   - bind calls are recorded, not forwarded;
//   - before each draw or dispatch the driver is given binds that use the bound pipeline's own
//     layout, for every set index of that layout: the application's set where its set layout is
//     identical to the pipeline layout's at that index, otherwise a shim-owned placeholder set.
// Nothing is sent when the driver already holds exactly that state.
//
// The caller supplies the next layer's functions in bindfix::Real and routes the listed entry
// points here. One mutex guards all state; that is adequate for tests, not for shipping.
#pragma once
#include <vulkan/vulkan.h>
#include <algorithm>
#include <cstring>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace bindfix {

struct Real {
    PFN_vkGetPhysicalDeviceMemoryProperties GetPhysicalDeviceMemoryProperties;
    PFN_vkCreateDescriptorSetLayout CreateDescriptorSetLayout;
    PFN_vkDestroyDescriptorSetLayout DestroyDescriptorSetLayout;
    PFN_vkCreatePipelineLayout CreatePipelineLayout;
    PFN_vkDestroyPipelineLayout DestroyPipelineLayout;
    PFN_vkCreateGraphicsPipelines CreateGraphicsPipelines;
    PFN_vkCreateComputePipelines CreateComputePipelines;
    PFN_vkDestroyPipeline DestroyPipeline;
    PFN_vkCreateDescriptorPool CreateDescriptorPool;
    PFN_vkDestroyDescriptorPool DestroyDescriptorPool;
    PFN_vkResetDescriptorPool ResetDescriptorPool;
    PFN_vkAllocateDescriptorSets AllocateDescriptorSets;
    PFN_vkFreeDescriptorSets FreeDescriptorSets;
    PFN_vkUpdateDescriptorSets UpdateDescriptorSets;
    PFN_vkBeginCommandBuffer BeginCommandBuffer;
    PFN_vkResetCommandBuffer ResetCommandBuffer;
    PFN_vkCmdBindPipeline CmdBindPipeline;
    PFN_vkCmdBindDescriptorSets CmdBindDescriptorSets;
    PFN_vkCmdPushDescriptorSetKHR CmdPushDescriptorSetKHR;   // may be null
    PFN_vkCmdExecuteCommands CmdExecuteCommands;
    PFN_vkCmdDraw CmdDraw;
    PFN_vkCmdDrawIndexed CmdDrawIndexed;
    PFN_vkCmdDrawIndirect CmdDrawIndirect;
    PFN_vkCmdDrawIndexedIndirect CmdDrawIndexedIndirect;
    PFN_vkCmdDispatch CmdDispatch;
    PFN_vkCmdDispatchIndirect CmdDispatchIndirect;
    PFN_vkCreateBuffer CreateBuffer;
    PFN_vkGetBufferMemoryRequirements GetBufferMemoryRequirements;
    PFN_vkBindBufferMemory BindBufferMemory;
    PFN_vkCreateBufferView CreateBufferView;
    PFN_vkCreateImage CreateImage;
    PFN_vkGetImageMemoryRequirements GetImageMemoryRequirements;
    PFN_vkBindImageMemory BindImageMemory;
    PFN_vkCreateImageView CreateImageView;
    PFN_vkCreateSampler CreateSampler;
    PFN_vkAllocateMemory AllocateMemory;
};

struct Options { bool placeholders=true; };   // false: only rebind the application's own sets
inline Options &options() { static Options o; return o; }

struct Stats { uint64_t draws=0, rebinds=0, setsSent=0, placeholders=0, appBinds=0, unfixable=0; };

namespace detail {
constexpr uint32_t MAXSETS=8;

struct SetLayout {                       // one VkDescriptorSetLayout
    VkDescriptorSetLayout handle{};
    std::vector<VkDescriptorSetLayoutBinding> bindings;   // pImmutableSamplers not kept
    std::string key;                     // identical key <=> identically defined
    uint32_t dynamic=0, total=0;
    bool pushLayout=false, supported=true, appDestroyed=false;
    uint32_t users=0;                    // pipeline layouts holding it
};
struct PipeLayout {                      // one VkPipelineLayout
    VkPipelineLayout handle{};
    std::vector<std::shared_ptr<SetLayout>> sets;
    bool appDestroyed=false;
    uint32_t users=0;                    // pipelines holding it
};
struct Bound {                           // what the application bound at one index
    VkDescriptorSet set{};
    std::shared_ptr<SetLayout> layout;
    std::vector<uint32_t> offsets;
    bool pushed=false;                   // pushed descriptors: forwarded at once, cannot be replayed
};
struct Point {                           // one bind point of one command buffer
    VkPipeline pipeline{};
    std::shared_ptr<PipeLayout> layout;
    Bound app[MAXSETS];
    VkDescriptorSet sent[MAXSETS]{};     // what the driver holds
    VkPipelineLayout sentWith[MAXSETS]{};
    std::vector<uint32_t> sentOffsets[MAXSETS];
};
struct Cmd { Point p[2]; VkPipelineLayout last{}; };

struct State {
    std::mutex mu;
    Real r{};
    VkPhysicalDevice gpu{};
    VkDevice dev{};
    Stats stats;
    std::unordered_map<VkDescriptorSetLayout,std::shared_ptr<SetLayout>> setLayouts;
    std::unordered_map<VkPipelineLayout,std::shared_ptr<PipeLayout>> pipeLayouts;
    std::unordered_map<VkPipeline,std::shared_ptr<PipeLayout>> pipelines;
    std::unordered_map<VkDescriptorSet,std::shared_ptr<SetLayout>> sets;
    std::unordered_map<VkDescriptorPool,std::vector<VkDescriptorSet>> pools;
    std::unordered_map<VkCommandBuffer,Cmd> cmds;
    std::unordered_map<std::string,VkDescriptorSet> placeholders;   // by set layout key
    VkBuffer dummyBuffer{}; VkBufferView dummyView{}; VkImageView dummyImage{}; VkSampler dummySampler{};
    bool dummyTried=false;
};
inline State &S() { static State s; return s; }

inline int point(VkPipelineBindPoint bp) { return bp==VK_PIPELINE_BIND_POINT_COMPUTE ? 1 : 0; }

inline void releaseSetLayout(State &s,const std::shared_ptr<SetLayout> &l) {
    if(l->appDestroyed && l->users==0 && l->handle) { s.r.DestroyDescriptorSetLayout(s.dev,l->handle,nullptr); l->handle=VK_NULL_HANDLE; }
}
inline void releasePipeLayout(State &s,const std::shared_ptr<PipeLayout> &l) {
    if(!(l->appDestroyed && l->users==0 && l->handle)) return;
    s.r.DestroyPipelineLayout(s.dev,l->handle,nullptr); l->handle=VK_NULL_HANDLE;
    for(auto &x:l->sets) { --x->users; releaseSetLayout(s,x); }
}

inline uint32_t memoryType(State &s,uint32_t bits) {
    VkPhysicalDeviceMemoryProperties mp; s.r.GetPhysicalDeviceMemoryProperties(s.gpu,&mp);
    for(uint32_t i=0;i<mp.memoryTypeCount;++i) if(bits>>i&1) return i;
    return 0;
}
// Small resources that placeholder sets point at. They are never read by a valid application.
inline bool dummies(State &s) {
    if(s.dummyTried) return s.dummyBuffer && s.dummyImage && s.dummySampler;
    s.dummyTried=true;
    VkBufferCreateInfo bi{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO}; bi.size=256;
    bi.usage=VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT|VK_BUFFER_USAGE_STORAGE_BUFFER_BIT|VK_BUFFER_USAGE_UNIFORM_TEXEL_BUFFER_BIT|VK_BUFFER_USAGE_STORAGE_TEXEL_BUFFER_BIT;
    VkBuffer b; if(s.r.CreateBuffer(s.dev,&bi,nullptr,&b)!=VK_SUCCESS) return false;
    VkMemoryRequirements mr; s.r.GetBufferMemoryRequirements(s.dev,b,&mr);
    VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO}; ai.allocationSize=mr.size; ai.memoryTypeIndex=memoryType(s,mr.memoryTypeBits);
    VkDeviceMemory m; if(s.r.AllocateMemory(s.dev,&ai,nullptr,&m)!=VK_SUCCESS || s.r.BindBufferMemory(s.dev,b,m,0)!=VK_SUCCESS) return false;
    s.dummyBuffer=b;
    VkBufferViewCreateInfo vi{VK_STRUCTURE_TYPE_BUFFER_VIEW_CREATE_INFO}; vi.buffer=b; vi.format=VK_FORMAT_R8G8B8A8_UNORM; vi.range=VK_WHOLE_SIZE;
    if(s.r.CreateBufferView(s.dev,&vi,nullptr,&s.dummyView)!=VK_SUCCESS) s.dummyView=VK_NULL_HANDLE;
    VkImageCreateInfo ii{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO}; ii.imageType=VK_IMAGE_TYPE_2D; ii.format=VK_FORMAT_R8G8B8A8_UNORM; ii.extent={1,1,1};
    ii.mipLevels=1; ii.arrayLayers=1; ii.samples=VK_SAMPLE_COUNT_1_BIT; ii.usage=VK_IMAGE_USAGE_SAMPLED_BIT|VK_IMAGE_USAGE_STORAGE_BIT|VK_IMAGE_USAGE_INPUT_ATTACHMENT_BIT;
    VkImage im; if(s.r.CreateImage(s.dev,&ii,nullptr,&im)!=VK_SUCCESS) return false;
    s.r.GetImageMemoryRequirements(s.dev,im,&mr);
    ai.allocationSize=mr.size; ai.memoryTypeIndex=memoryType(s,mr.memoryTypeBits);
    if(s.r.AllocateMemory(s.dev,&ai,nullptr,&m)!=VK_SUCCESS || s.r.BindImageMemory(s.dev,im,m,0)!=VK_SUCCESS) return false;
    VkImageViewCreateInfo iv{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO}; iv.image=im; iv.viewType=VK_IMAGE_VIEW_TYPE_2D; iv.format=ii.format;
    iv.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
    if(s.r.CreateImageView(s.dev,&iv,nullptr,&s.dummyImage)!=VK_SUCCESS) return false;
    VkSamplerCreateInfo si{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    if(s.r.CreateSampler(s.dev,&si,nullptr,&s.dummySampler)!=VK_SUCCESS) return false;
    return true;
}

// A set allocated from an identical layout, every descriptor pointing at a dummy resource.
inline VkDescriptorSet placeholder(State &s,const std::shared_ptr<SetLayout> &l) {
    if(!l->supported || l->pushLayout || !l->handle || l->total>4096) return VK_NULL_HANDLE;
    auto it=s.placeholders.find(l->key);
    if(it!=s.placeholders.end()) return it->second;
    VkDescriptorSet set=VK_NULL_HANDLE;
    if(dummies(s)) {
        std::vector<VkDescriptorPoolSize> sizes;
        for(auto &b:l->bindings) if(b.descriptorCount) sizes.push_back({b.descriptorType,b.descriptorCount});
        if(sizes.empty()) sizes.push_back({VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,1});
        VkDescriptorPoolCreateInfo pi{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO}; pi.maxSets=1; pi.poolSizeCount=sizes.size(); pi.pPoolSizes=sizes.data();
        VkDescriptorPool pool;
        if(s.r.CreateDescriptorPool(s.dev,&pi,nullptr,&pool)==VK_SUCCESS) {
            VkDescriptorSetAllocateInfo ai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO}; ai.descriptorPool=pool; ai.descriptorSetCount=1; ai.pSetLayouts=&l->handle;
            if(s.r.AllocateDescriptorSets(s.dev,&ai,&set)!=VK_SUCCESS) set=VK_NULL_HANDLE;
        }
        for(auto &b:l->bindings) {
            if(!set || !b.descriptorCount) continue;
            std::vector<VkDescriptorImageInfo> img(b.descriptorCount); std::vector<VkDescriptorBufferInfo> buf(b.descriptorCount);
            std::vector<VkBufferView> view(b.descriptorCount,s.dummyView);
            VkWriteDescriptorSet w{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET}; w.dstSet=set; w.dstBinding=b.binding; w.descriptorCount=b.descriptorCount; w.descriptorType=b.descriptorType;
            for(auto &x:img) x={s.dummySampler,s.dummyImage,b.descriptorType==VK_DESCRIPTOR_TYPE_STORAGE_IMAGE?VK_IMAGE_LAYOUT_GENERAL:VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
            for(auto &x:buf) x={s.dummyBuffer,0,VK_WHOLE_SIZE};
            switch(b.descriptorType) {
            case VK_DESCRIPTOR_TYPE_SAMPLER: case VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER: case VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE:
            case VK_DESCRIPTOR_TYPE_STORAGE_IMAGE: case VK_DESCRIPTOR_TYPE_INPUT_ATTACHMENT: w.pImageInfo=img.data(); break;
            case VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER: case VK_DESCRIPTOR_TYPE_STORAGE_BUFFER:
            case VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC: case VK_DESCRIPTOR_TYPE_STORAGE_BUFFER_DYNAMIC: w.pBufferInfo=buf.data(); break;
            case VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER: case VK_DESCRIPTOR_TYPE_STORAGE_TEXEL_BUFFER:
                if(!s.dummyView) { set=VK_NULL_HANDLE; continue; }
                w.pTexelBufferView=view.data(); break;
            default: set=VK_NULL_HANDLE; continue;
            }
            s.r.UpdateDescriptorSets(s.dev,1,&w,0,nullptr);
        }
    }
    s.placeholders[l->key]=set;
    return set;
}

// Give the driver the state the bound pipeline needs. Called with the mutex held.
inline void flush(State &s,VkCommandBuffer cb,int bp) {
    ++s.stats.draws;
    auto it=s.cmds.find(cb); if(it==s.cmds.end()) return;
    Cmd &c=it->second; Point &p=c.p[bp];
    if(!p.layout || !p.layout->handle) return;
    VkPipelineLayout pl=p.layout->handle;
    uint32_t n=std::min<uint32_t>(p.layout->sets.size(),MAXSETS);
    VkDescriptorSet want[MAXSETS]{}; const std::vector<uint32_t> *off[MAXSETS]{}; std::vector<uint32_t> zero[MAXSETS];
    bool dirty[MAXSETS]{}; bool change=false, any=false;
    for(uint32_t i=0;i<n;++i) {
        auto &l=p.layout->sets[i]; Bound &a=p.app[i];
        if(l->pushLayout) continue;                           // pushed descriptors were forwarded as they came
        if(a.set && !a.pushed && a.layout && a.layout->key==l->key) { want[i]=a.set; off[i]=&a.offsets; }
        else if(options().placeholders) {
            want[i]=placeholder(s,l);
            if(want[i]) { zero[i].assign(l->dynamic,0); off[i]=&zero[i]; }
        }
        if(!want[i]) continue;
        any=true;
        dirty[i]=!(p.sent[i]==want[i] && p.sentWith[i]==pl && p.sentOffsets[i]==*off[i]);
        change|=dirty[i];
    }
    if(!any) { if(c.last!=pl) ++s.stats.unfixable; return; }
    if(!change && c.last==pl) return;
    // Another bind point or a push named a different layout last: name this one again.
    if(!change) for(uint32_t i=0;i<n;++i) if(want[i]) { dirty[i]=true; break; }
    ++s.stats.rebinds;
    for(uint32_t i=0;i<n;++i) {
        if(!dirty[i]) continue;
        if(want[i]!=p.app[i].set) ++s.stats.placeholders;
        ++s.stats.setsSent;
        s.r.CmdBindDescriptorSets(cb,bp?VK_PIPELINE_BIND_POINT_COMPUTE:VK_PIPELINE_BIND_POINT_GRAPHICS,pl,i,1,&want[i],off[i]->size(),off[i]->data());
        p.sent[i]=want[i]; p.sentWith[i]=pl; p.sentOffsets[i]=*off[i];
    }
    c.last=pl;
}
}  // namespace detail

inline void init(const Real &real,VkPhysicalDevice gpu,VkDevice dev) {
    auto &s=detail::S(); std::lock_guard<std::mutex> g(s.mu); s.r=real; s.gpu=gpu; s.dev=dev;
}
inline Stats stats() { auto &s=detail::S(); std::lock_guard<std::mutex> g(s.mu); return s.stats; }

inline VKAPI_ATTR VkResult VKAPI_CALL CreateDescriptorSetLayout(VkDevice d,const VkDescriptorSetLayoutCreateInfo *ci,const VkAllocationCallbacks *a,VkDescriptorSetLayout *out) {
    auto &s=detail::S();
    VkResult r=s.r.CreateDescriptorSetLayout(d,ci,a,out);
    if(r!=VK_SUCCESS) return r;
    auto l=std::make_shared<detail::SetLayout>(); l->handle=*out;
    l->pushLayout=ci->flags&VK_DESCRIPTOR_SET_LAYOUT_CREATE_PUSH_DESCRIPTOR_BIT_KHR;
    l->bindings.assign(ci->pBindings,ci->pBindings+ci->bindingCount);
    std::sort(l->bindings.begin(),l->bindings.end(),[](auto &x,auto &y){return x.binding<y.binding;});
    l->key="f"+std::to_string(ci->flags);
    for(auto &b:l->bindings) {
        l->key+=";"+std::to_string(b.binding)+","+std::to_string(b.descriptorType)+","+std::to_string(b.descriptorCount)+","+std::to_string(b.stageFlags);
        if(b.pImmutableSamplers && (b.descriptorType==VK_DESCRIPTOR_TYPE_SAMPLER || b.descriptorType==VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER))
            for(uint32_t i=0;i<b.descriptorCount;++i) l->key+=":"+std::to_string((uint64_t)b.pImmutableSamplers[i]);
        b.pImmutableSamplers=nullptr;
        l->total+=b.descriptorCount;
        if(b.descriptorType==VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC || b.descriptorType==VK_DESCRIPTOR_TYPE_STORAGE_BUFFER_DYNAMIC) l->dynamic+=b.descriptorCount;
    }
    for(auto *n=static_cast<const VkBaseInStructure *>(ci->pNext);n;n=n->pNext) l->supported=false;   // binding flags and the like: leave such layouts alone
    std::lock_guard<std::mutex> g(s.mu); s.setLayouts[*out]=l;
    return r;
}
inline VKAPI_ATTR void VKAPI_CALL DestroyDescriptorSetLayout(VkDevice d,VkDescriptorSetLayout h,const VkAllocationCallbacks *a) {
    auto &s=detail::S(); std::lock_guard<std::mutex> g(s.mu);
    auto it=s.setLayouts.find(h);
    if(it==s.setLayouts.end()) { if(h) s.r.DestroyDescriptorSetLayout(d,h,a); return; }
    auto l=it->second; s.setLayouts.erase(it); l->appDestroyed=true; detail::releaseSetLayout(s,l);
}
inline VKAPI_ATTR VkResult VKAPI_CALL CreatePipelineLayout(VkDevice d,const VkPipelineLayoutCreateInfo *ci,const VkAllocationCallbacks *a,VkPipelineLayout *out) {
    auto &s=detail::S();
    VkResult r=s.r.CreatePipelineLayout(d,ci,a,out);
    if(r!=VK_SUCCESS) return r;
    auto l=std::make_shared<detail::PipeLayout>(); l->handle=*out;
    std::lock_guard<std::mutex> g(s.mu);
    for(uint32_t i=0;i<ci->setLayoutCount;++i) {
        auto it=s.setLayouts.find(ci->pSetLayouts[i]);
        std::shared_ptr<detail::SetLayout> x;
        if(it!=s.setLayouts.end()) x=it->second; else { x=std::make_shared<detail::SetLayout>(); x->supported=false; x->key="?"+std::to_string((uint64_t)ci->pSetLayouts[i]); }
        ++x->users; l->sets.push_back(x);
    }
    s.pipeLayouts[*out]=l;
    return r;
}
inline VKAPI_ATTR void VKAPI_CALL DestroyPipelineLayout(VkDevice d,VkPipelineLayout h,const VkAllocationCallbacks *a) {
    auto &s=detail::S(); std::lock_guard<std::mutex> g(s.mu);
    auto it=s.pipeLayouts.find(h);
    if(it==s.pipeLayouts.end()) { if(h) s.r.DestroyPipelineLayout(d,h,a); return; }
    auto l=it->second; s.pipeLayouts.erase(it); l->appDestroyed=true; detail::releasePipeLayout(s,l);
}
namespace detail {
inline void notePipelines(State &s,uint32_t n,const VkPipelineLayout *layouts,const VkPipeline *out) {
    std::lock_guard<std::mutex> g(s.mu);
    for(uint32_t i=0;i<n;++i) {
        if(!out[i]) continue;
        auto it=s.pipeLayouts.find(layouts[i]); if(it==s.pipeLayouts.end()) continue;
        ++it->second->users; s.pipelines[out[i]]=it->second;
    }
}
}
inline VKAPI_ATTR VkResult VKAPI_CALL CreateGraphicsPipelines(VkDevice d,VkPipelineCache c,uint32_t n,const VkGraphicsPipelineCreateInfo *ci,const VkAllocationCallbacks *a,VkPipeline *out) {
    auto &s=detail::S(); VkResult r=s.r.CreateGraphicsPipelines(d,c,n,ci,a,out);
    std::vector<VkPipelineLayout> l(n); for(uint32_t i=0;i<n;++i) l[i]=ci[i].layout;
    detail::notePipelines(s,n,l.data(),out); return r;
}
inline VKAPI_ATTR VkResult VKAPI_CALL CreateComputePipelines(VkDevice d,VkPipelineCache c,uint32_t n,const VkComputePipelineCreateInfo *ci,const VkAllocationCallbacks *a,VkPipeline *out) {
    auto &s=detail::S(); VkResult r=s.r.CreateComputePipelines(d,c,n,ci,a,out);
    std::vector<VkPipelineLayout> l(n); for(uint32_t i=0;i<n;++i) l[i]=ci[i].layout;
    detail::notePipelines(s,n,l.data(),out); return r;
}
inline VKAPI_ATTR void VKAPI_CALL DestroyPipeline(VkDevice d,VkPipeline h,const VkAllocationCallbacks *a) {
    auto &s=detail::S();
    { std::lock_guard<std::mutex> g(s.mu);
      auto it=s.pipelines.find(h);
      if(it!=s.pipelines.end()) { auto l=it->second; s.pipelines.erase(it); --l->users; detail::releasePipeLayout(s,l); } }
    s.r.DestroyPipeline(d,h,a);
}
inline VKAPI_ATTR VkResult VKAPI_CALL AllocateDescriptorSets(VkDevice d,const VkDescriptorSetAllocateInfo *ai,VkDescriptorSet *out) {
    auto &s=detail::S(); VkResult r=s.r.AllocateDescriptorSets(d,ai,out);
    if(r!=VK_SUCCESS) return r;
    std::lock_guard<std::mutex> g(s.mu);
    for(uint32_t i=0;i<ai->descriptorSetCount;++i) {
        auto it=s.setLayouts.find(ai->pSetLayouts[i]);
        if(it!=s.setLayouts.end()) s.sets[out[i]]=it->second;
        s.pools[ai->descriptorPool].push_back(out[i]);
    }
    return r;
}
inline VKAPI_ATTR VkResult VKAPI_CALL FreeDescriptorSets(VkDevice d,VkDescriptorPool pool,uint32_t n,const VkDescriptorSet *sets) {
    auto &s=detail::S();
    { std::lock_guard<std::mutex> g(s.mu);
      auto &v=s.pools[pool];
      for(uint32_t i=0;i<n;++i) { s.sets.erase(sets[i]); v.erase(std::remove(v.begin(),v.end(),sets[i]),v.end()); } }
    return s.r.FreeDescriptorSets(d,pool,n,sets);
}
inline VKAPI_ATTR VkResult VKAPI_CALL ResetDescriptorPool(VkDevice d,VkDescriptorPool pool,VkDescriptorPoolResetFlags f) {
    auto &s=detail::S();
    { std::lock_guard<std::mutex> g(s.mu); for(auto x:s.pools[pool]) s.sets.erase(x); s.pools[pool].clear(); }
    return s.r.ResetDescriptorPool(d,pool,f);
}
inline VKAPI_ATTR void VKAPI_CALL DestroyDescriptorPool(VkDevice d,VkDescriptorPool pool,const VkAllocationCallbacks *a) {
    auto &s=detail::S();
    { std::lock_guard<std::mutex> g(s.mu); for(auto x:s.pools[pool]) s.sets.erase(x); s.pools.erase(pool); }
    s.r.DestroyDescriptorPool(d,pool,a);
}
inline VKAPI_ATTR VkResult VKAPI_CALL BeginCommandBuffer(VkCommandBuffer cb,const VkCommandBufferBeginInfo *bi) {
    auto &s=detail::S(); { std::lock_guard<std::mutex> g(s.mu); s.cmds[cb]=detail::Cmd{}; }
    return s.r.BeginCommandBuffer(cb,bi);
}
inline VKAPI_ATTR VkResult VKAPI_CALL ResetCommandBuffer(VkCommandBuffer cb,VkCommandBufferResetFlags f) {
    auto &s=detail::S(); { std::lock_guard<std::mutex> g(s.mu); s.cmds.erase(cb); }
    return s.r.ResetCommandBuffer(cb,f);
}
inline VKAPI_ATTR void VKAPI_CALL CmdBindPipeline(VkCommandBuffer cb,VkPipelineBindPoint bp,VkPipeline pipe) {
    auto &s=detail::S();
    { std::lock_guard<std::mutex> g(s.mu);
      auto &p=s.cmds[cb].p[detail::point(bp)]; p.pipeline=pipe;
      auto it=s.pipelines.find(pipe); p.layout=it==s.pipelines.end()?nullptr:it->second; }
    s.r.CmdBindPipeline(cb,bp,pipe);
}
inline VKAPI_ATTR void VKAPI_CALL CmdBindDescriptorSets(VkCommandBuffer cb,VkPipelineBindPoint bp,VkPipelineLayout layout,uint32_t first,uint32_t n,const VkDescriptorSet *sets,uint32_t offsetCount,const uint32_t *offsets) {
    auto &s=detail::S(); std::lock_guard<std::mutex> g(s.mu);
    ++s.stats.appBinds;
    auto &p=s.cmds[cb].p[detail::point(bp)];
    for(uint32_t i=0;i<n;++i) {
        auto it=s.sets.find(sets[i]);
        uint32_t dyn=it==s.sets.end()?0:it->second->dynamic;
        if(first+i<detail::MAXSETS) {
            auto &a=p.app[first+i]; a.set=sets[i]; a.pushed=false; a.layout=it==s.sets.end()?nullptr:it->second;
            a.offsets.assign(offsets,offsets+std::min(dyn,offsetCount));
        }
        offsets+=std::min(dyn,offsetCount); offsetCount-=std::min(dyn,offsetCount);
    }
}
inline VKAPI_ATTR void VKAPI_CALL CmdPushDescriptorSetKHR(VkCommandBuffer cb,VkPipelineBindPoint bp,VkPipelineLayout layout,uint32_t set,uint32_t n,const VkWriteDescriptorSet *w) {
    auto &s=detail::S();
    { std::lock_guard<std::mutex> g(s.mu);
      auto &c=s.cmds[cb]; c.last=layout;
      if(set<detail::MAXSETS) { auto &p=c.p[detail::point(bp)]; p.app[set]=detail::Bound{}; p.app[set].pushed=true; p.sent[set]=VK_NULL_HANDLE; p.sentWith[set]=layout; } }
    s.r.CmdPushDescriptorSetKHR(cb,bp,layout,set,n,w);
}
inline VKAPI_ATTR void VKAPI_CALL CmdExecuteCommands(VkCommandBuffer cb,uint32_t n,const VkCommandBuffer *list) {
    auto &s=detail::S(); { std::lock_guard<std::mutex> g(s.mu); s.cmds[cb]=detail::Cmd{}; }   // all state is undefined afterwards
    s.r.CmdExecuteCommands(cb,n,list);
}
#define BINDFIX_FLUSH(bp) { auto &s=detail::S(); std::lock_guard<std::mutex> g(s.mu); detail::flush(s,cb,bp); }
inline VKAPI_ATTR void VKAPI_CALL CmdDraw(VkCommandBuffer cb,uint32_t a,uint32_t b,uint32_t c,uint32_t d) { BINDFIX_FLUSH(0) detail::S().r.CmdDraw(cb,a,b,c,d); }
inline VKAPI_ATTR void VKAPI_CALL CmdDrawIndexed(VkCommandBuffer cb,uint32_t a,uint32_t b,uint32_t c,int32_t d,uint32_t e) { BINDFIX_FLUSH(0) detail::S().r.CmdDrawIndexed(cb,a,b,c,d,e); }
inline VKAPI_ATTR void VKAPI_CALL CmdDrawIndirect(VkCommandBuffer cb,VkBuffer a,VkDeviceSize b,uint32_t c,uint32_t d) { BINDFIX_FLUSH(0) detail::S().r.CmdDrawIndirect(cb,a,b,c,d); }
inline VKAPI_ATTR void VKAPI_CALL CmdDrawIndexedIndirect(VkCommandBuffer cb,VkBuffer a,VkDeviceSize b,uint32_t c,uint32_t d) { BINDFIX_FLUSH(0) detail::S().r.CmdDrawIndexedIndirect(cb,a,b,c,d); }
inline VKAPI_ATTR void VKAPI_CALL CmdDispatch(VkCommandBuffer cb,uint32_t a,uint32_t b,uint32_t c) { BINDFIX_FLUSH(1) detail::S().r.CmdDispatch(cb,a,b,c); }
inline VKAPI_ATTR void VKAPI_CALL CmdDispatchIndirect(VkCommandBuffer cb,VkBuffer a,VkDeviceSize b) { BINDFIX_FLUSH(1) detail::S().r.CmdDispatchIndirect(cb,a,b); }
#undef BINDFIX_FLUSH

}  // namespace bindfix
