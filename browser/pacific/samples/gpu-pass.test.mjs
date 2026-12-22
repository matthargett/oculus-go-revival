// SPDX-License-Identifier: BSD-3-Clause
import {test} from 'node:test';
import assert from 'node:assert/strict';
import {readFileSync} from 'node:fs';
import {runInNewContext} from 'node:vm';
import {setImmediate as tick} from 'node:timers/promises';
import {configureGPU} from './gpu-workload.mjs';
import {setup} from './lod.mjs';
import {spec} from './controls.mjs';

const page='webgpu/input-selection-benchmark.html';
for(const [mode,support] of [['profile',false],['profile',true],['profile-resolve',true],['profile-combined-resolve',true],['profile-layers',true]]){
  test(mode+' timestamp support '+support,async()=>{
    const calls=[],writes=[],copied=[];
    class GPUQueue {
      submit(){}
      onSubmittedWorkDone(){return Promise.resolve();}
    }
    class GPURenderPassEncoder {
      setViewport(...v){this.v=v;}
      executeBundles(b){this.b=b;}
      end(){calls.push(this);}
    }
    class GPUCommandEncoder {
      beginRenderPass(d){
        const pass=new GPURenderPassEncoder();pass.d=d;return pass;
      }
      beginComputePass(d){writes.push(d?.timestampWrites);return {end(){}};}
      resolveQuerySet(q,i,n){assert.equal(q.count,n);}
      copyBufferToBuffer(a,i,b,j,n){assert.equal(a.size,n);assert.equal(b.size,n);}
      copyTextureToBuffer(src,dst,extent){
        assert.equal(dst.buffer.size,4);assert.equal(extent.join(','),'1,1,1');
        copied.push(src.origin[2]);
      }
      finish(){return {};}
    }
    class GPUDevice {
      constructor(d){this.queue=new GPUQueue();this.features=new Set(d.requiredFeatures);}
      createQuerySet(d){return d;}
      createTexture(d){return {...d,createView:v=>v};}
      createBuffer(d){return {...d,mapAsync(){this.mapState='mapped';return Promise.resolve();},
        getMappedRange(){return BigUint64Array.from([1n,2n,3n,30n,31n,62n,63n,83n,84n,85n,86n,110n,111n,113n],v=>v*1000000n).buffer.slice(0,this.size);},
        unmap(){this.mapState='unmapped';}};}
    }
    class GPUAdapter {
      features=new Set(support?['timestamp-query']:[]);
      requestDevice(d){return Promise.resolve(new GPUDevice(d));}
    }
    GPUDevice.prototype.addEventListener=()=>{};
    class XRSession {
      requestAnimationFrame(fn){this.cb=fn;}
      addEventListener(){}
      inputSources=[];
      renderState={};
    }
    const s=new XRSession();
    class XRSystem{requestSession(){return Promise.resolve(s);}}
    const sandbox={XRSession,XRSystem,GPUAdapter,GPUQueue,GPUCommandEncoder,GPURenderPassEncoder,
      GPUDevice,GPUTextureUsage:{},GPUBufferUsage:{},GPUMapMode:{},performance,addEventListener(){},
      location:{hostname:'127.0.0.1',pathname:'/'+page}};
    sandbox.self=sandbox.top=sandbox;
    const run=setup(spec(page),'lod-benchmark','', '1','bundle','original','two');
    configureGPU(run,mode);
    const {observer}=run;
    runInNewContext(readFileSync(new URL('./observe.js',import.meta.url),'utf8')+'\n'+observer,sandbox);
    await new XRSystem().requestSession('immersive-vr');
    const device=await new GPUAdapter().requestDevice({requiredFeatures:['x']});
    assert(device.features.has('x'));
    device.createTexture({sampleCount:4,width:1280,height:1440,format:'rgba8unorm'});
    const targets=[{},{}],bundles=[[{}],[{}]];
    function frame(){
      const encoder=new GPUCommandEncoder();
      encoder.beginComputePass().end();
      for(let i=0;i<2;i++){
        const pass=encoder.beginRenderPass({
          colorAttachments:[{resolveTarget:targets[i],loadOp:'clear',storeOp:'discard'}],
          depthStencilAttachment:{depthLoadOp:'clear',depthStoreOp:'discard'}});
        pass.setViewport(1,2,3,4,0,1);pass.executeBundles(bundles[i]);pass.end();
      }
      device.queue.submit([encoder.finish()]);
    }
    for(let i=0;i<=16;i++){s.requestAnimationFrame(frame);s.cb(i*1000,{});await tick();}
    const report=sandbox.__xrGPU();
    assert.equal(report.enabled,support);
    assert.equal(report.resolvePasses,34);
    assert.equal(report.samples,support?2:0);
    assert.equal(calls.length,mode==='profile-layers'?38:mode.endsWith('-resolve')?36:34);
    if(support){
      assert.equal(report.ms.ripple.p50,1);
      assert.equal(report.ms.leftResolveAndDraw.p50,27);
      assert.equal(report.ms.rightResolveAndDraw.p50,31);
      assert.equal(report.ms.interPass.p50,2);
      assert.equal(report.ms.firstToLast.p50,61);
    }
    if(mode==='profile-layers'){
      assert.deepEqual(copied,[0,1,1,0]);
      assert.equal(report.ms.layer0FirstDelta.p50,5);
      assert.equal(report.ms.layer1FirstDelta.p50,-5);
      assert.equal(report.ms.pairedLayerWithMarkerDelta.mean,0);
      const copies=calls.filter(p=>!targets.includes(p.d.colorAttachments[0].resolveTarget));
      assert.deepEqual(copies.map(p=>p.d.colorAttachments[0].resolveTarget.baseArrayLayer),copied);
      assert(copies.every(p=>p.b===bundles[1]));
    }
    if(mode.endsWith('-resolve')){
      assert.equal(report.ms.rightEndToReplayBegin.p50,1);
      assert.equal(report.ms.pairedResolveDelta.p50,11);
      const copies=calls.filter(p=>!p.d.colorAttachments[0].resolveTarget);
      assert.equal(copies.length,2);
      for(const copy of copies){
        assert.equal(copy.b,bundles[1]);assert.deepEqual(copy.v,[1,2,3,4,0,1]);
      }
    }
  });
}
