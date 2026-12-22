// SPDX-License-Identifier: BSD-3-Clause
// The preparation script inserts the actual changed methods and Vulkan mask helper.
#include <dawn/wire/client/webgpu_cpp.h>
#include <cassert>
#define DAWN_ASSERT assert
/*VIEW_MASK*/
struct GPUSupportedLimits {
  /*COMBO_HEADER*/
};
/*COMBO_BODY*/
struct Input {
  uint32_t count;
  uint32_t viewCount() const { return count; }
};
#ifdef REAL_DESCRIPTORS
using Pass = wgpu::RenderPassDescriptor;
using Bundle = wgpu::RenderBundleEncoderDescriptor;
using Pipeline = wgpu::RenderPipelineDescriptor;
#else
// Resource-owning wrappers need Dawn linkage. For execution only, retain just
// the descriptor head. Use generated wire types for every chained node.
struct Head { const wgpu::ChainedStruct* nextInChain = nullptr; };
using Pass = Head;
using Bundle = Head;
using Pipeline = Head;
#endif
struct Owner {
  Pipeline dawn_desc = {};
  wgpu::RenderPipelineDescriptorViewCount view_count = {};
};
void setPipeline(Owner* dawn_desc_info, Input* webgpu_desc) {
  /*PIPELINE*/
}
void setPass(Input* descriptor) {
  Pass dawn_desc = {};
  wgpu::RenderPassMaxDrawCount count;
  dawn_desc.nextInChain = &count;
  /*PASS*/
  if (descriptor->count != 1) {
    assert(dawn_desc.nextInChain == &views);
    assert(views.viewCount == descriptor->count);
    assert(views.nextInChain == &count);
  } else {
    assert(dawn_desc.nextInChain == &count);
  }
}
void setBundle(Input* webgpu_desc) {
  Bundle dawn_desc = {};
  wgpu::RenderBundleEncoderResourceTable table;
  dawn_desc.nextInChain = &table;
  /*BUNDLE*/
  if (webgpu_desc->count != 1) {
    assert(dawn_desc.nextInChain == &views);
    assert(views.viewCount == webgpu_desc->count);
    assert(views.nextInChain == &table);
  } else {
    assert(dawn_desc.nextInChain == &table);
  }
}
// Exercise the exact limit predicate against the pinned FeaturesSet signature.
struct Features {
  bool enabled;
  bool IsEnabled(wgpu::FeatureName feature) const {
    assert(feature == wgpu::FeatureName::ViewInstancing);
    return enabled;
  }
};
bool invalidRequiredLimit(const Features& supportedFeatures) {
  return /*LIMIT_TEST*/;
}
int main() {
  assert(invalidRequiredLimit({false}));
  assert(!invalidRequiredLimit({true}));
  GPUSupportedLimits::ComboLimits limits, copy;
  assert(limits.GetLinked(false)->nextInChain->nextInChain == nullptr);
  assert(limits.GetLinked()->nextInChain->nextInChain->sType ==
         wgpu::SType::ViewInstancingLimits);
  limits.maxViewInstanceCount = 2;
  limits.UnlinkedCopyTo(&copy);
  assert(copy.maxViewInstanceCount == 2);
  assert(copy.GetLinked(false)->nextInChain->nextInChain ==
         static_cast<wgpu::ViewInstancingLimits*>(&copy));
  for (uint32_t n : {0u, 1u, 2u, 3u}) {
    Input input{n};
    Owner owner;
    setPipeline(&owner, &input);
    if (n == 1) {
      assert(owner.dawn_desc.nextInChain == nullptr);
    } else {
      assert(owner.dawn_desc.nextInChain == &owner.view_count);
      assert(owner.view_count.viewCount == n);
    }
    setPass(&input);
    setBundle(&input);
  }
  assert(ViewMaskForViewCount(1) == 0);
  assert(ViewMaskForViewCount(2) == 3);
  assert(ViewMaskForViewCount(32) == 0xffffffffu);
}
