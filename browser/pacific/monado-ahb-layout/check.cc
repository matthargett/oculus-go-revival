// SPDX-License-Identifier: BSD-3-Clause
// Compile selected source methods against actual Dawn and Vulkan types.
#include <cassert>
#include <cstdint>
#include <functional>
#include <string_view>
#include <unordered_set>
#include <vector>
#include <vulkan/vulkan_core.h>
#include <dawn/webgpu_cpp.h>
#include "gpu/command_buffer/common/shared_image_usage.h"
using namespace gpu;
using U = wgpu::TextureUsage;
constexpr auto mask = SHARED_IMAGE_USAGE_GLES2_READ | SHARED_IMAGE_USAGE_WEBGPU_READ |
                      SHARED_IMAGE_USAGE_WEBGPU_WRITE;
constexpr auto rgba = wgpu::TextureFormat::RGBA8Unorm;
constexpr auto foreign = VK_QUEUE_FAMILY_FOREIGN_EXT;
constexpr auto ignored = VK_QUEUE_FAMILY_IGNORED;
constexpr uint32_t local = 3;
constexpr auto general = VK_IMAGE_LAYOUT_GENERAL;
constexpr auto copy = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
constexpr auto color = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
constexpr auto undef = VK_IMAGE_LAYOUT_UNDEFINED;

/*LABEL*/
struct Probe {
  wgpu::TextureFormat format_ = rgba;
  wgpu::BackendType backend_type_ = wgpu::BackendType::Vulkan;
  wgpu::SharedTextureMemoryVkImageLayoutBeginState begin_layout{};
  std::string_view name = "OpenXrMonadoAtlas_Pid:1891";
  bool cleared = true;
  bool IsCleared() const {return cleared;}
  auto debug_label() const {return name;}
  auto usage() const {return mask;}
  uint32_t array_layers() const {return 1;}
  Probe* begin(U usage, U internal_usage) {
    /*GATE*/
    wgpu::SharedTextureMemoryBeginAccessDescriptor begin_access_desc{};
    /*LAYOUT*/
    return this;
  }
};
void CheckTransport() {
  wgpu::TextureDescriptor descriptor_{};
  descriptor_.usage = U::StorageBinding | U::RenderAttachment;
  wgpu::DawnTextureInternalUsageDescriptor usage{};
  usage.internalUsage = U::CopyDst;
  descriptor_.nextInChain = &usage;
  /*TRANSPORT*/
  assert(transport.usage == U::RenderAttachment && transport.nextInChain == &usage);
  assert(descriptor_.usage & U::StorageBinding);
}

#define DAWN_INVALID_IF(v, ...) if(v) return false
#define DAWN_ASSERT assert
#define DAWN_TRY(call) assert((call) == 0)
using MaybeError = int;
using ExternalSemaphoreHandle = int;
constexpr auto kNullExternalSemaphoreHandle = 0;
struct CommandRecordingContext {
  VkCommandBuffer commandBuffer = VK_NULL_HANDLE;
  std::unordered_set<void*> specialSyncTextures;
};
struct Queue {
  std::function<void()> pending;
  int submits = 0;
  int last = 1;
  CommandRecordingContext context;
  int GetPendingCommandSerial() const {return last + 1;}
  int GetLastSubmittedCommandSerial() const {return last;}
  auto* GetPendingRecordingContext() {return &context;}
  int SubmitPendingCommands() {if(pending)pending(); ++submits; ++last; return 0;}
};
struct Device {
  Queue queue;
  Queue* GetQueue() {return &queue;}
  bool IsLost() {return false;}
  auto GetGraphicsQueueFamily() {return local;}
  struct Fn {
    std::vector<VkImageMemoryBarrier> calls;
    void CmdPipelineBarrier(VkCommandBuffer, VkPipelineStageFlags src,
                            VkPipelineStageFlags dst, VkDependencyFlags,
                            uint32_t, const VkMemoryBarrier*, uint32_t,
                            const VkBufferMemoryBarrier*, uint32_t count,
                            const VkImageMemoryBarrier* b) {
      assert(src && dst && count == 1);
      calls.push_back(*b);
    }
  } fn;
};
template<typename T> T* ToBackend(T* d) {return d;}
struct SubresourceRange {int aspects; struct Pair {int a, b;} layers, mips;};
struct TextureSyncInfo {int usage = 0; int shaderStages = 0;};
struct ImportedTextureBase {
  Device dev;
  Device* GetDevice() {return &dev;}
  struct Sync {
    TextureSyncInfo Get(int,int,int) {return {};}
  } mSubresourceLastSyncInfos;
  enum class ExternalState {PendingAcquire,Acquired,EagerlyTransitioned,Released};
  ExternalState mExternalState = ExternalState::Released;
  VkImageLayout mDesiredExportLayout = undef, mPendingAcquireOldLayout = undef,
                mPendingAcquireNewLayout = undef, current = undef;
  bool mUseForeignGeneralLayout = false, destroyed = false;
  uint32_t mExportQueueFamilyIndex = foreign;
  int mLastSharedTextureMemoryUsageSerial = 0;
  VkSemaphore mPendingSemaphore = VK_NULL_HANDLE;
  int mExternalSemaphoreHandle = 0;
  bool IsDestroyed() {return destroyed;}
  int GetNumMipLevels(){return 1;}
  int GetArrayLayers(){return 1;}
  int GetAllSubresources(){return 0;}
  int GetDisjointVulkanAspects(){return 0;}
  VkImage GetHandle(){return VK_NULL_HANDLE;}
  VkImageLayout GetCurrentLayout(int){return current;}
  bool IsSubresourceContentInitialized(int){return true;}
  void TransitionUsageAndGetResourceBarrier(int, int, SubresourceRange,
      std::vector<VkImageMemoryBarrier>* bs, VkPipelineStageFlags* src,
      VkPipelineStageFlags* dst) {
    *src = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
    *dst = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
    VkImageMemoryBarrier b{};
    b.oldLayout = b.newLayout = current;
    b.srcAccessMask = b.dstAccessMask = VK_ACCESS_MEMORY_WRITE_BIT;
    b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = ignored;
    bs->push_back(b);
  }
  void TransitionEagerlyForExport(CommandRecordingContext*);
  void TweakTransition(CommandRecordingContext*, std::vector<VkImageMemoryBarrier>*, size_t);
  MaybeError EndAccess(int*, VkImageLayout*, VkImageLayout*);
};
struct SharedTexture : ImportedTextureBase {
  void* GetSharedResourceMemoryContents(){return this;}
  /*DECL*/
  bool begin(wgpu::SharedTextureMemoryVkImageLayoutBeginState* vkLayoutBeginState,
             bool initialized = true) {
    struct Desc {bool initialized;} value{initialized};
    auto* descriptor = &value;
    auto GetQueueFamilyIndex = [this]{return mExportQueueFamilyIndex;};
    auto* texture = this;
    /*VALIDATE*/
    /*PENDING*/
    return true;
  }
  void submit(VkImageLayout mode, bool direct) {
    std::vector<VkImageMemoryBarrier> bs(1);
    auto& calls = dev.fn.calls;
    calls.clear();
    bs[0].newLayout = mode;
    bs[0].oldLayout = current;
    bs[0].dstAccessMask = VK_ACCESS_MEMORY_WRITE_BIT;
    auto* context = dev.queue.GetPendingRecordingContext();
    TweakTransition(context,&bs,0);
    calls.insert(calls.end(),bs.begin(),bs.end());
    current = mode;
    TransitionEagerlyForExport(context);
    if(direct){
      assert(calls.size() == (mode == general ? 2u : 4u));
      auto& acq=calls.front(); auto& rel=calls.back();
      assert(acq.oldLayout == general && acq.newLayout == general);
      assert(acq.srcQueueFamilyIndex == foreign && acq.dstQueueFamilyIndex == local);
      assert(rel.oldLayout == general && rel.newLayout == general);
      assert(rel.srcQueueFamilyIndex == local && rel.dstQueueFamilyIndex == foreign);
      assert(acq.srcAccessMask == 0 && rel.dstAccessMask == 0);
      if(mode != general){
        assert(calls[1].oldLayout == general && calls[1].newLayout == mode);
        assert(calls[2].oldLayout == mode && calls[2].newLayout == general);
        for(int i:{1,2})assert(calls[i].srcQueueFamilyIndex == ignored &&
                               calls[i].dstQueueFamilyIndex == ignored);
      }
    } else {
      assert(calls.size()==2 && calls[0].oldLayout==undef && calls[1].newLayout==mode);
    }
    mExternalSemaphoreHandle=9;
    ++dev.queue.last;
  }
  void finish(VkImageLayout expected) {
    VkImageLayout old=undef,fresh=undef;
    int sem=0;
    assert(EndAccess(&sem,&old,&fresh)==0);
    assert(sem==9 && old==expected && fresh==expected && dev.queue.submits==0);
  }
};
/*SET*/
/*RELEASE*/
/*ACQUIRE*/
/*END*/
int main() {
  assert(IsMonadoAtlas("OpenXrMonadoAtlas",mask,1,rgba));
  assert(IsMonadoAtlas("OpenXrMonadoAtlas_Pid:1",mask,1,rgba));
  for(auto bad:{"OpenXrMonadoAtlas_Pid:", "OpenXrMonadoAtlas_Pid:3x", "OpenXrMonadoAtlasQQ", "WebXR"})
    assert(!IsMonadoAtlas(bad,mask,1,rgba));
  assert(!IsMonadoAtlas("OpenXrMonadoAtlas",mask|SHARED_IMAGE_USAGE_DISPLAY_READ,1,rgba));
  assert(!IsMonadoAtlas("OpenXrMonadoAtlas",mask,2,rgba));
  assert(!IsMonadoAtlas("OpenXrMonadoAtlas",mask,1,wgpu::TextureFormat::BGRA8Unorm));
  CheckTransport();
  Probe p;
  assert(!p.begin(U::StorageBinding,U::CopyDst));
  assert(!p.begin(U::RenderAttachment,U::StorageBinding));
  p.cleared=false;
  assert(!p.begin(U::RenderAttachment,U::CopyDst));
  p.cleared=true;
  assert(p.begin(U::RenderAttachment,U::CopyDst));
  auto& b=p.begin_layout;
  assert(b.useForeignGeneralLayout && b.oldLayout==general && b.newLayout==general);
  SharedTexture t;
  assert(!t.begin(&b,false));
  t.mExportQueueFamilyIndex=VK_QUEUE_FAMILY_EXTERNAL;
  assert(!t.begin(&b));
  t.mExportQueueFamilyIndex=foreign;
  b.newLayout=undef;
  assert(!t.begin(&b));
  b.newLayout=general;
  assert(t.begin(&b));
  t.submit(copy,true);
  t.submit(color,true);
  t.finish(general);
  assert(t.begin(&b));
  t.submit(general,true);
  t.finish(general);
  SharedTexture pending;
  assert(pending.begin(&b));
  std::vector<VkImageMemoryBarrier> bs(1);
  bs[0].newLayout=copy;
  pending.current=copy;
  auto& queue=pending.dev.queue;
  pending.TweakTransition(&queue.context,&bs,0);
  queue.pending=[&]{
    pending.TransitionEagerlyForExport(&queue.context);
    pending.mExternalSemaphoreHandle=7;
  };
  VkImageLayout a=undef,z=undef;
  int handle=0;
  assert(pending.EndAccess(&handle,&a,&z)==0);
  assert(a==general && z==general && handle==7 && queue.submits==1);
  const auto& end=pending.dev.fn.calls.back();
  assert(end.oldLayout==general && end.newLayout==general);
  assert(end.dstQueueFamilyIndex==foreign);
  Probe normal;
  normal.name="OpenXrGraphicsBinding";
  assert(normal.begin(U::StorageBinding,U::CopyDst));
  assert(!normal.begin_layout.useForeignGeneralLayout);
  assert(pending.begin(&normal.begin_layout));
  assert(pending.mDesiredExportLayout==undef);
  assert(t.begin(&normal.begin_layout));
  t.submit(copy,false);t.finish(copy);
  Probe gl;
  gl.backend_type_ = wgpu::BackendType::OpenGLES;
  assert(gl.begin(U::RenderAttachment,U::CopyDst));
  assert(!gl.begin_layout.useForeignGeneralLayout);
}
