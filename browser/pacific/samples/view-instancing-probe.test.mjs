// SPDX-License-Identifier: BSD-3-Clause
import {test} from 'node:test';
import assert from 'node:assert/strict';
import {readFileSync} from 'node:fs';
import vm from 'node:vm';

const probe=readFileSync(new URL('./view-instancing-probe.js',import.meta.url),'utf8');
async function trial({feature=true,parser=true,idls=true,colors=true,pipeline=idls,
  granted=true,limit=2,deviceReject=false,methods=true,exposeXR=true}={}){
  const features=new Set(feature?['view-instancing','multisampled-array-textures']:[]);
  let lost=false,problem;
  const adapter={features,limits:{maxViewInstanceCount:feature?2:undefined},
    info:{backend:'vulkan',description:'Adreno (TM) 530',isFallbackAdapter:false,subgroupMatrixConfigs:[]},
    async requestDevice({requiredFeatures,requiredLimits}){
      assert.deepEqual([...requiredFeatures],[...features]);
      assert.equal(requiredLimits.maxViewInstanceCount,adapter.limits.maxViewInstanceCount);
      if(deviceReject)throw Error('Feature unavailable');
      return {
        features:granted?features:new Set(),limits:{maxViewInstanceCount:limit},
        pushErrorScope(){problem=undefined;},
        async popErrorScope(){return problem;},
        createShaderModule({code}){return {async getCompilationInfo(){
          const fail=code.includes('chromium_experimental')||
            !parser&&code.includes('view_index');
          return {messages:fail?[{type:'error',message:'disabled'}]:[]};
        }};},
        createTexture(desc){
          if(!feature&&desc.sampleCount===4&&desc.size[2]===2)problem={message:'array MSAA'};
          return {createView(){return desc;},destroy(){}};
        },
        createCommandEncoder(){return {
          beginRenderPass(desc){
            const count=idls?desc.viewCount:1;
            if(desc.colorAttachments[0].view.size[2]>count)problem??={message:'layers'};
            return {setPipeline(){},draw(){},end(){}};
          },
          copyTextureToBuffer(){},finish(){}
        };},
        createRenderPipeline(desc){
          if(pipeline)assert.ok([1,2].includes(desc.viewCount));
        },
        createBuffer({size}){return {
          mapAsync(){},getMappedRange(){
            const pixels=new Uint8Array(size);
            pixels.set([255,0,0,255],520);
            if(size>1024&&colors)pixels.set([0,255,0,255],1544);
            return pixels.buffer;
          },destroy(){}
        };},
        queue:{submit(){}},destroy(){lost=true;}
      };
    }};
  const result=await vm.runInNewContext(probe,{
    navigator:{xr:{},gpu:{requestAdapter:opts=>{
      if(exposeXR)assert.equal(opts.xrCompatible,true);
      return adapter;
    }}},isSecureContext:true,
    XRGPUBinding:methods?class{createProjectionLayer(){} getViewSubImage(){}}:class{},
    GPUTextureUsage:{},GPUBufferUsage:{},GPUMapMode:{}});
  assert.equal(lost,!deviceReject);
  return result;
}

test('unknown viewCount remains observable even when ordinary controls work',async()=>{
  const state=await trial({feature:false,idls:false,parser:false});
  assert.ok(state.passes['1view1x'].passed&&state.passes['1view4x'].passed);
  assert.equal(state.passes['2view1x'].viewCountReads,0);
  assert.equal(state.passes['2view1x'].error,'layers');
  assert.equal(state.passes['2view4x'].error,'array MSAA');
  assert.equal(state.shader['view-instancing'].errors,1);
});
test('one wrong eye or a rejected shader cannot pass',async()=>{
  const a=await trial({colors:false});
  const b=await trial({parser:false});
  assert.equal(a.passes['2view1x'].passed,false);
  assert.equal(b.passes['2view4x'].passed,false);
});
test('two independent view-indexed colors in both sample modes',async()=>{
  const state=await trial();
  assert.ok(state.passes['2view1x'].passed&&state.passes['2view4x'].passed);
});

test('distinguishes the XR option, constructor and separately gated layer methods',async()=>{
  const a=await trial({exposeXR:false,methods:false});
  assert.equal(a.xr.optionReads,0);
  assert.ok(a.xr.binding&&!a.xr.projection&&!a.xr.subImage);
  const b=await trial();
  assert.equal(b.xr.optionReads,1);
  assert.ok(b.xr.projection&&b.xr.subImage&&b.xr.secure);
  assert.equal(b.adapter.backend,'vulkan');
  assert.equal(b.adapter.isFallbackAdapter,false);
  assert.equal(b.adapter.experimentalIDL,true);
});
test('an ignored pipeline descriptor, missing device grant or low limit cannot pass stereo',async()=>{
  for(const options of [{pipeline:false},{granted:false},{limit:1}]){
    const state=await trial(options);
    assert.equal(state.passes['2view1x'].passed,false);
    assert.equal(state.passes['2view4x'].passed,false);
    assert.equal(state.passes['1view1x'].passed,true);
  }
});
test('requestDevice rejection still reports advertised features and attempted limits',async()=>{
  const state=await trial({deviceReject:true});
  assert.ok(state.features.includes('view-instancing'));
  assert.equal(state.requested.requiredLimits.maxViewInstanceCount,2);
  assert.match(state.deviceError,/Feature unavailable/);
  assert.equal(state.device,undefined);
});
