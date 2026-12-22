// SPDX-License-Identifier: BSD-3-Clause
import {test} from 'node:test';
import assert from 'node:assert/strict';
import {readFileSync} from 'node:fs';
import {runInNewContext} from 'node:vm';
import {setImmediate as tick} from 'node:timers/promises';
import {configureGPU} from './gpu-workload.mjs';
import {setup,assess} from './lod.mjs';
import {spec} from './controls.mjs';

const page='webgpu/input-selection-benchmark.html';
for(const aa of [1,4])for(const support of [true,false]){
  const mode='profile-queue';
  test(mode+' '+aa+'x timestamp support '+support,async()=>{
    let origin=0n;
    const calls=[],writes=[];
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
      resolveQuerySet(q,i,n){assert(q.count>=n);assert.equal(i,0);assert.equal(n%6,0);}
      copyBufferToBuffer(a,i,b,j,n){assert.equal(a.size,n);assert.equal(b.size,n);}
      finish(){return {};}
    }
    class GPUDevice {
      constructor(d){this.queue=new GPUQueue();this.features=new Set(d.requiredFeatures);}
      createQuerySet(d){return {...d,destroy(){}};}
      createTexture(d){return {...d,createView:v=>v};}
      createBuffer(d){return {...d,mapAsync(){this.mapState='mapped';return Promise.resolve();},
        getMappedRange(){
          const v=[1n,2n,3n,30n,31n,62n],out=[];
          for(let i=0;i<this.size/48;++i){
            out.push(...v.map(t=>(origin+t)*1000000n));
            origin+=70n;
          }
          return BigUint64Array.from(out).buffer;
        },
        destroy(){},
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
    device.createTexture({sampleCount:aa,width:1280,height:1440,format:'rgba8unorm'});
    const targets=[{},{}],bundles=[[{}],[{}]];
    function frame(){
      const encoder=new GPUCommandEncoder();
      encoder.beginComputePass().end();
      for(let i=0;i<2;i++){
        const pass=encoder.beginRenderPass({
          colorAttachments:[aa===1?{view:targets[i],loadOp:'clear',storeOp:'store'}:
            {resolveTarget:targets[i],loadOp:'clear',storeOp:'discard'}],
          depthStencilAttachment:{depthLoadOp:'clear',depthStoreOp:'discard'}});
        pass.setViewport(1,2,3,4,0,1);pass.executeBundles(bundles[i]);pass.end();
      }
      device.queue.submit([encoder.finish()]);
      device.queue.onSubmittedWorkDone();
    }
    for(let i=0;i<=60;i++){s.requestAnimationFrame(frame);s.cb(i*250,{});await tick();}
    const report=await sandbox.__xrGPU();
    assert.equal(report.enabled,support);
    assert.equal(report.resolvePasses,aa===4?122:0);
    assert.equal(report.directPasses,aa===1?122:0);
    assert.equal(report.samples,support?40:0);
    assert.equal(calls.length,122);
    assert.equal(writes.filter(Boolean).length,support?40:0);
    if(support){
      assert.equal(report.ms.ripple.p50,1);
      assert.equal(report.ms[aa===1?'leftDraw':'leftResolveAndDraw'].p50,27);
      assert.equal(report.ms[aa===1?'rightDraw':'rightResolveAndDraw'].p50,31);
      assert.equal(report.ms.interPass.p50,2);
      assert.equal(report.ms.firstToLast.p50,61);
      assert.equal(report.ms.gpuStartInterval.n,39);
      assert.equal(report.ms.gpuStartInterval.p50,70);
      assert.equal(report.ms.rightEndToNextRipple.p50,9);
      assert.equal(report.ms.submitToDoneJS.n,40);
      assert.equal(report.ms.afterPromiseToNextRequestJS.n,39);
      assert.equal(report.blocks,3);
      assert.equal(report.invalid,0);
      assert.equal(report.backwards,0);
      assert.equal(report.trace.length,40);
      assert.deepEqual(Array.from(report.trace[0].slice(7)),[0,1,2,29,30,61]);
      assert.equal(report.trace[39][7],2730);
      const timestamps=samples=>assess({
        sessions:[{mode:'immersive-vr',firstLoad:{frames:40}}],gpuPass:report,
        packed:{frames:61,errors:[],totals:{}},
      },[],'lod-benchmark','1','bundle','original','two',mode,null,samples).timestamps;
      assert.equal(timestamps(aa),true);
      assert.equal(timestamps(aa===4?1:4),false);
    }
  });
}
