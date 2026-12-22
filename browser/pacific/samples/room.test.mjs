// SPDX-License-Identifier: BSD-3-Clause
import {test} from 'node:test';
import assert from 'node:assert/strict';
import {readFileSync as read} from 'node:fs';
import {join} from 'node:path';
import {analytic,configureRoom} from './room.mjs';
import {configureGPU} from './gpu-workload.mjs';
import {configureQuality} from './quality.mjs';
import {configureMinute} from './gpu-sustain.mjs';
import {correction} from './fixes.mjs';
import {setup} from './lod.mjs';
import {spec} from './controls.mjs';

const build=(pass='combined',mode='analytic')=>{
  const run=setup(spec('webgpu/input-selection-benchmark.html'),'lod-benchmark','#xr-button','1','bundle','original','two');
  configureGPU(run,pass);
  if(pass==='combined')configureMinute(run,pass);
  configureQuality(run,'48','6',pass);
  configureRoom(run,mode);
  return run;
};
test('only the pinned combined renderer supports room specialization',()=>{
  assert.throws(()=>build('profile'));
  assert.throws(()=>build('combined','bad'));
  for(const pass of ['combined','profile-combined'])assert.ok(build(pass));
  assert.match(analytic,/textureSample\(baseColorTexture/);
  assert.match(analytic,/let n = normalize\(input\.vNormal\)/);
});
test('roughness-one dielectric specular reduction matches the PBR equations',()=>{
  const dot=(a,b)=>a.reduce((s,x,i)=>s+x*b[i],0);
  const unit=a=>a.map(x=>x/Math.hypot(...a));
  const axis=i=>unit([Math.sin(i),Math.cos(i),Math.sin(i*0.551)]);
  const F=d=>0.04+0.96*2**((-5.55473*d-6.98316)*d);
  const G=d=>d/(d*0.5+0.5);
  for(let i=0;i<2048;i++){
    const v=axis(i),n=axis(i*1.1),l=axis(i*2.1);
    const h=unit(v.map((x,j)=>x+l[j]));
    const nl=Math.max(0.001,Math.min(1,dot(n,l))),nv=Math.abs(dot(n,v))+0.001;
    const before=F(Math.max(0,dot(v,h)))*G(nl)*G(nv)/(4*Math.PI*nl*nv);
    const after=F(Math.sqrt(Math.max(0,Math.min(1,(1+dot(v,l))/2))))/(Math.PI*(1+nl)*(1+nv));
    assert.ok(Math.abs(before-after)<1e-12);
  }
});
if(process.env.SAMPLE_RESPONSES){
  test('shader and pipeline caches isolate the exact room from other PBR draws',()=>{
    const run=build(),name=run.assets[1],dir=process.env.SAMPLE_RESPONSES;
    const body=correction(name,read(join(dir,'base'),'utf8'),read(join(dir,'renderer-gpu.js')),run.catalog).body.toString();
    const Renderer=new Function('return class GPURenderer'+body.split('export class GPURenderer')[1])();
    const renderer=Object.assign(Object.create(Renderer.prototype),{
      _device:{createShaderModule:x=>x,createRenderPipeline:x=>x},
      _shaderCache:{},_pipelineCache:{},_viewInstancing:false,_sampleCount:4});
    const p={_elementCount:16092,_attributeBuffers:[]};
    const material={metallicRoughnessFactor:{value:[0,1]},materialName:'PBR_GPU',
      getProgramDefines:()=>({USE_BASE_COLOR_MAP:1}),wgslSource:'@vertex\n@fragment original'};
    const shader=renderer._getShaderModule(material,p);
    assert.equal(p._room,true);
    assert.equal(shader.code,'@vertex\n'+analytic);
    const pipeline=renderer._getOrCreatePipeline(p,{_shaderModule:shader});
    for(const [count,m,r] of [[16092,0,0.9],[16092,1,1],[999,0,1]]){
      const other={...p,_elementCount:count};
      material.metallicRoughnessFactor.value=[m,r];
      const module=renderer._getShaderModule(material,other);
      assert.equal(other._room,false);
      assert.equal(module.code,material.wgslSource);
      assert.notEqual(pipeline,renderer._getOrCreatePipeline(other,{_shaderModule:module}));
    }
    const self={};
    const prepare=new Function('self','return class GPURenderer'+body.split('export class GPURenderer')[1])(self).prototype._prepareStereo;
    p._material={_uniformData:[1,1,1,1,0,1]};
    p._pipeline=pipeline;
    p._instances=[];
    renderer._renderPrimitives=[[p]];
    renderer._createMaterialBindGroup=()=>({});
    prepare.call(renderer);
    assert.equal(self.__roomFrames,1);
    p._material._uniformData[5]=0.8;
    assert.throws(()=>prepare.call(renderer),/Unexpected room uniforms/);
  });
}
