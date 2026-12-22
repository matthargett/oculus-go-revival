// SPDX-License-Identifier: BSD-3-Clause
// Scope to native, separate-eye, depth-discard rendering. No compositor depth.
function startLocalDepth(binding,spaceWarp,instanced,samples){
  const uses=binding.usesDepthValues;
  if(spaceWarp||instanced||(uses!==undefined&&uses!==false))
    throw Error('This binding or session may consume projection depth');
  self.__localDepth={samples,views:0,format:'depth24plus'};
}

function localDepthView(renderer,subImage){
  const state=self.__localDepth;
  const color=subImage.colorTexture;
  if(subImage.depthStencilTexture||color.width!==1280||color.height!==1440||
     color.depthOrArrayLayers!==2||renderer.sampleCount!==state.samples||
     renderer._depthFormat!==state.format)
    throw Error('Unexpected local depth target');
  // The two passes execute in order. Each clears its depth and discards it
  // before the next eye. The pinned 4x path uses this same slot internally.
  const depth=renderer._getMsaaAttachment(renderer._msaaDepthAttachments,0,
      color.width,color.height,state.format);
  if(!depth.view||depth.sampleCount!==state.samples||depth.format!==state.format||
     depth.width!==1280||depth.height!==1440)throw Error('Incomplete local depth');
  ++state.views;
  return depth.view;
}

export function validDepth(state,samples,frames){
  return !!state&&state.format==='depth24plus'&&state.samples===samples&&
    Number.isInteger(frames)&&frames>0&&Number.isInteger(state.views)&&
    state.views>=frames*2&&state.views%2===0;
}

export function configureLocalDepth(run){
  const page=run.catalog[run.assets[0]],prior=page.quality;
  if(!prior||run.assets[0]!=='webgpu/input-selection-benchmark.html')
    throw Error('Use a native benchmark with a grid');
  const samples=run.aa===1?1:4;
  page.quality=source=>{
    let s=prior(source);
    const edits=[
      [`        if (spaceWarpEnabled || projectionLayerUsesDepthValues()) {
          layerInit.depthStencilFormat = 'depth24plus';
        }`,`        (${startLocalDepth})(binding,spaceWarpEnabled,viewInstancingEnabled,${samples});`],
      [`          let colorView = subImage.colorTexture.createView(viewDesc);
          let depthView = null;
          if (colorPassUsesAppDepth()) {
            depthView = getXRColorDepthView(subImage, viewDesc);
          } else if (colorPassUsesLayerDepth() && subImage.depthStencilTexture) {
            depthView = subImage.depthStencilTexture.createView(viewDesc);
          }`,`          let colorView = subImage.colorTexture.createView(viewDesc);
          let depthView = localDepthView(renderer,subImage);`],
      ['      function drawXRFrame(frame, pose) {',
       `      ${localDepthView}\n      function drawXRFrame(frame, pose) {`]
    ];
    for(const [a,b] of edits){
      if(s.split(a).length!==2)throw Error('Local depth anchor mismatch');
      s=s.replace(a,()=>b);
    }
    return s;
  };
  run.variant+='-depth-local';
}
