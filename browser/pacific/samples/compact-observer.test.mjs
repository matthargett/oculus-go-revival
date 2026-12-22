// SPDX-License-Identifier: BSD-3-Clause
import {test} from 'node:test';
import assert from 'node:assert/strict';
import {readFileSync} from 'node:fs';
import {runInNewContext} from 'node:vm';
import {install} from './queue-timing.mjs';
import {delay,scope} from './compact-observer.mjs';
import {setup,assess} from './lod.mjs';
import {spec} from './controls.mjs';
import {configureGPU} from './gpu-workload.mjs';
import {configureMinute} from './gpu-sustain.mjs';
import {configureThird} from './gpu-three.mjs';
import {configureQuality} from './quality.mjs';
import {configureRoom} from './room.mjs';
import {configureCull} from './cull.mjs';

const page='webgpu/input-selection-benchmark.html';
async function trial(compact,minute,depth,timing=false){
  class XRSession {
    addEventListener(){}
    inputSources=[];
    renderState={layers:[{}]};
    requestAnimationFrame(fn){this.next=fn;return ++this.requests;}
    requests=0;
  }
  const s=new XRSession(),pose={views:[{eye:'left'},{eye:'right'}]};
  class XRSystem { requestSession(){return Promise.resolve(s);} }
  class XRFrame {session=s;getViewerPose(){return pose;}}
  class GPUDevice {createRenderPipeline(){return {};}}
  class GPURenderBundleEncoder {setPipeline(){} drawIndexed(){} finish(){return {};}}
  class GPURenderPassEncoder {executeBundles(){}}
  class GPUCommandEncoder {beginRenderPass(){return pass;}}
  class GPUComputePassEncoder {dispatchWorkgroups(){}}
  class GPUQueue {submit(){} writeBuffer(){} onSubmittedWorkDone(){return Promise.resolve();}}
  const eyes=[0,1].map(baseArrayLayer=>({
    colorTexture:{width:1280,height:1440,depthOrArrayLayers:2,format:'rgba8unorm'},
    getViewDescriptor:()=>({baseArrayLayer}),
  }));
  class XRGPUBinding {getViewSubImage(layer,index){return eyes[index];}}
  let at=0;
  const sandbox={XRSystem,XRSession,XRFrame,XRGPUBinding,GPUDevice,GPUQueue,GPUCommandEncoder,
    GPUComputePassEncoder,GPURenderBundleEncoder,GPURenderPassEncoder,addEventListener(){},
    document:{addEventListener(){}},performance:{setResourceTimingBufferSize(){},now:()=>at},
    location:{hostname:'127.0.0.1',pathname:'/'+page}};
  sandbox.self=sandbox.top=sandbox;
  const run=setup(spec(page),'lod-benchmark','','1','bundle','original','two');
  configureGPU(run,'combined');
  if(minute)configureMinute(run,'combined');
  configureQuality(run,'45','3','combined','balanced');
  configureRoom(run,'lean');
  configureCull(run);
  if(depth==='three')configureThird(run,'combined');
  const script=readFileSync(new URL('./observe.js',import.meta.url),'utf8')+'\n'+run.observer;
  const context=compact?scope(script):script;
  runInNewContext(timing?install(context):context,sandbox);
  await new XRSystem().requestSession('immersive-vr');
  const pass=new GPURenderPassEncoder(),enc=new GPUCommandEncoder(),queue=new GPUQueue();
  const binding=new XRGPUBinding(),compute=new GPUComputePassEncoder(),device=new GPUDevice();
  const commands=[{}],bundle=new GPURenderBundleEncoder();
  for(const [i,m] of run.quality.meshes.entries()){
    bundle.setPipeline(device.createRenderPipeline({primitive:{cullMode:i?'none':'back'}}));
    bundle.drawIndexed(3*m.triangles);
  }
  const list=[bundle.finish()];
  function draw(timestamp,frame){
    frame.getViewerPose();frame.getViewerPose();
    for(let i=0;i<4;i++)queue.writeBuffer(null,i,null);
    for(const shape of run.quality.meshes)compute.dispatchWorkgroups(shape.workgroups);
    for(let i=0;i<2;i++){
      binding.getViewSubImage(null,i);
      enc.beginRenderPass({}).executeBundles(list);
    }
    queue.submit(commands);
    queue.onSubmittedWorkDone();
    s.requestAnimationFrame(draw);
  }
  s.requestAnimationFrame(draw);
  const firstWrapper=s.next, count=1+(minute?650:150);
  let changed=0, prev=firstWrapper;
  for(let j=0;j<count;j++){
    at=100+j*100;
    s.next(at,new XRFrame());
    if(s.next!==prev)changed++;
    prev=s.next;
    await Promise.resolve();
  }
  const report=sandbox.__xrprobe;
  const p=report.packed;
  if(timing){
    const q=await sandbox.__xrQueueTiming();
    assert.equal(q.invalid,0);
    assert.equal(q.trace.length,100);
    assert.deepEqual(Array.from(q.trace[0]),[1,5100,5200,5200,5200,5200,5200]);
    assert.deepEqual(Array.from(q.trace.at(-1)),[100,15000,15100,15100,15100,15100,15100]);
  }
  assert.equal(changed,compact?0:count);
  assert.equal(p.gridBundles,count*2);
  assert.equal(p.cullBundles,count*2);
  assert.equal(s.requests,count+1);
  assert.equal(p.frames,count);
  assert.equal(p.both,count);
  assert.equal(report.sessions[0].stereo,count);
  assert.equal(report.sessions[0].firstLoad.frames,100);
  p.timing=sandbox.__xrTiming();
  const checks=assess({...report,correction:{},modules:[],msaa:true,ripple:true,text:'Benchmark result'},
    [],'lod-benchmark','1','bundle','original',depth,'combined',run.quality);
  assert.equal(checks.ok,true);
  const trialReport=JSON.parse(JSON.stringify({report,minute:sandbox.__xrSustain?.()}));
  // A different callback, including one without a draw, must take effect.
  const saved=JSON.stringify([p.first,p.last]);
  let invoked=false;
  s.requestAnimationFrame(()=>{invoked=true;});
  s.next(at+10,new XRFrame());
  assert(invoked);
  assert.equal(JSON.stringify([p.first,p.last]),saved);
  return trialReport;
}

for(const minute of [false,true])for(const depth of ['two','three']){
  test('identical callbacks, draws, slots and score, '+depth+' slots, '+(minute?60:10)+' s',async()=>{
    assert.deepEqual(await trial(true,minute,depth),await trial(false,minute,depth));
  });
}

test('slow polling inside active windows, fast near boundaries or errors',()=>{
  const x={mode:'immersive-vr',status:'started',firstLoad:{warmup:0},last:100};
  const sample={sessions:[x]};
  assert.equal(delay(),300);
  assert.equal(delay(sample),2500);
  x.last=4800;
  assert.equal(delay(sample),300);
  x.firstLoad.start=5000;
  assert.equal(delay(sample),2500);
  assert.equal(delay(sample,true),750);
  x.last=14900;
  assert.equal(delay(sample),300);
  assert.equal(delay(sample,true),750);
  x.last=64900;
  assert.equal(delay(sample,true),300);
  x.last=6600;
  sample.errors=['early failure'];
  assert.equal(delay(sample),300);
});

test('JS-only queue probe preserves sampled frames and queue counts',async()=>{
  for(const compact of [true,false])for(const depth of ['two','three']){
    const expected=await trial(compact,false,depth);
    assert.deepEqual(await trial(compact,false,depth,true),expected);
  }
});
