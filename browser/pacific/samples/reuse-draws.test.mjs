// SPDX-License-Identifier: BSD-3-Clause
import {test} from 'node:test';
import assert from 'node:assert/strict';
import {readFileSync as read} from 'node:fs';
import {join} from 'node:path';
import {getHeapStatistics} from 'node:v8';
import {configureDrawReuse} from './reuse-draws.mjs';
import {configureQuality} from './quality.mjs';
import {configureGPU} from './gpu-workload.mjs';
import {configureRoom} from './room.mjs';
import {configureCull} from './cull.mjs';
import {correction} from './fixes.mjs';
import {setup} from './lod.mjs';
import {spec} from './controls.mjs';

const page='webgpu/input-selection-benchmark.html';
const build=(reuse,pass='combined')=>{
  const run=setup(spec(page),'lod-benchmark','#xr-button','1','bundle','original','two');
  configureGPU(run,pass);
  configureQuality(run,'45','6',pass,'balanced');
  configureRoom(run,'lean');
  if(reuse)configureDrawReuse(run);
  configureCull(run);
  return run;
};
test('draw reuse requires the correct renderer and preserves the benchmark page',()=>{
  assert.throws(()=>configureDrawReuse(setup(spec(page),'lod-benchmark','#xr-button','1','bundle','original','two')));
  for(const pass of ['combined','profile-queue']){
    const a=build(false,pass),b=build(true,pass);
    assert.equal(a.catalog[page].after,b.catalog[page].after);
    assert.deepEqual(a.catalog[page].edits,b.catalog[page].edits);
    assert.notEqual(a.catalog[a.assets[1]].after,b.catalog[b.assets[1]].after);
  }
});

function renderer(reuse){
  const run=build(reuse),fixture=name=>read(join(process.env.SAMPLE_RESPONSES,name));
  const bytes=fixture('renderer-gpu.js');
  const body=correction(run.assets[1],fixture('base').toString(),bytes,run.catalog).body.toString();
  return new Function('self','GPUBufferUsage',
    'const MODEL_UNIFORM_SIZE=64,MATERIAL_UNIFORM_SIZE=64;return class GPURenderer'+body.split('export class GPURenderer')[1])({},{UNIFORM:1,COPY_DST:2});
}

function replay(Renderer){
  const counts={uploads:0,draws:0,bundles:0,passes:0};
  const encoder={
    setBindGroup(){},setPipeline(){},setVertexBuffer(){},setIndexBuffer(){},
    drawIndexed(){counts.draws++;},finish(){return {};}
  };
  const device={
    createBuffer(){return {};},createBindGroup(){return {};},
    queue:{writeBuffer(){counts.uploads++;}},
    createRenderBundleEncoder(){counts.bundles++;return encoder;}
  };
  const pass={executeBundles(){counts.passes++;}};
  const primitive=i=>({
    _activeFrameId:0,_elementCount:i+30,_indexBuffer:{_buffer:{}},_indexType:5123,
    _indexByteOffset:0,_pipeline:{},_oneBinding:i<2,_room:i===2,
    _instances:[{_activeFrameId:0,worldMatrix:new Float32Array(16)}],
    _attributeBuffers:Array.from({length:3},()=>({buffer:{_buffer:{}}})),
    _material:{_samplers:[],_uniforms:[
      {_value:new Float32Array([1,1,1,1])},{_value:new Float32Array([0,1])}]},
  });
  const draws=Array.from({length:9},(_,i)=>primitive(i));
  const frames=[{},{}];
  const r=Object.assign(Object.create(Renderer.prototype),{
    _renderPrimitives:[draws],_device:device,_frameId:0,_sampleCount:1,
    _modelUniforms:[],_whiteTextureView:{},_defaultSampler:{}
  });
  function frame(){
    ++r._frameId;
    r._modelUniformIndex=0;
    for(let i=0;i<draws.length;i++){
      const p=draws[i];
      p._activeFrameId=r._frameId;
      p._instances[0]._activeFrameId=r._frameId;
      if(i<2)p._instances[0].worldMatrix[1]=r._frameId;
    }
    r._prepareStereo();
    for(let i=0;i<2;i++)r._encodeStereo(pass,frames[i],i);
  }
  function step(){
    // Match the approximate numeric overlay change rate in the device log.
    if(r._frameId%9===0)draws[8]._indexByteOffset^=4;
    frame();
  }
  return {r,frame,step,draws,counts,frames};
}

if(process.env.SAMPLE_RESPONSES){
  test('binding changes invalidate both eye bundles, uniform changes only upload',()=>{
    const {r,draws,frame,counts,frames}=replay(renderer(true));
    frame();
    const list=r._list,row=list[0],keys=r._stereoBundles;
    const written=counts.uploads;
    frame();
    assert.equal(counts.uploads-written,2);
    assert.equal(r._list,list);
    assert.equal(list[0],row);
    assert.equal(r._stereoBundles,keys);
    assert.equal(counts.bundles,2);
    draws[0]._material._uniforms[0]._value[1]=-0;
    const before=counts.uploads;
    frame();
    assert.equal(counts.uploads-before,3);
    assert.equal(counts.bundles,2);
    const p=draws[0];
    for(const mutate of [
      ()=>p._pipeline={},()=>p._elementCount++,()=>p._indexBuffer._buffer={},
      ()=>p._indexType=5125,()=>p._indexByteOffset=4,
      ()=>p._attributeBuffers[0].buffer._buffer={},()=>p._oneBinding=false,
      ()=>p._attributeBuffers[2].buffer._buffer={},()=>p._material._bindGroup={},
      ()=>r._modelUniforms[0].bindGroup={},()=>draws.pop(),
    ]){
      const n=counts.bundles;
      mutate();frame();assert.equal(counts.bundles,n+2);
      frame();assert.equal(counts.bundles,n+2);
    }
    frames[1]={};
    const n=counts.bundles;
    frame();assert.equal(counts.bundles,n+1);
  });
  test('record and upload counts match the pinned renderer across overlay changes',()=>{
    function trial(reuse,n){
      const {step,counts}=replay(renderer(reuse));
      for(let i=0;i<1000;i++)step();
      const bytes=getHeapStatistics().total_allocated_bytes,start=performance.now();
      for(let i=0;i<n;i++)step();
      const ms=performance.now()-start;
      return {reuse,n,ms,allocated:getHeapStatistics().total_allocated_bytes-bytes,counts};
    }
    const measure=process.env.PACIFIC_CPU_BENCH==='1';
    for(let round=0;round<(measure?5:1);round++){
      const a=trial(round%2===1,measure?50000:1000);
      const b=trial(!a.reuse,a.n);
      assert.deepEqual(a.counts,b.counts);
      if(measure)console.log(JSON.stringify([a,b]));
    }
  });
}
