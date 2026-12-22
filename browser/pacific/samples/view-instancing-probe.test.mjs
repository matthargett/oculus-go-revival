// SPDX-License-Identifier: BSD-3-Clause
import {test} from 'node:test';
import assert from 'node:assert/strict';
import {readFileSync} from 'node:fs';
import vm from 'node:vm';

const probe=readFileSync(new URL('./view-instancing-probe.js',import.meta.url),'utf8');
async function trial({feature=true,parser=true,idls=true,colors=true}={}){
  const features=new Set(feature?['view-instancing','multisampled-array-textures']:[]);
  let lost=false,problem;
  const adapter={features,limits:{maxViewInstanceCount:feature?2:undefined},
    async requestDevice({requiredFeatures,requiredLimits}){
      assert.deepEqual([...requiredFeatures],[...features]);
      assert.equal(requiredLimits.maxViewInstanceCount,adapter.limits.maxViewInstanceCount);
      return {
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
        createRenderPipeline({viewCount}){assert.ok(viewCount===1||viewCount===2);},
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
    navigator:{gpu:{requestAdapter:()=>adapter}},GPUTextureUsage:{},GPUBufferUsage:{},GPUMapMode:{}});
  assert.equal(lost,true);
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
