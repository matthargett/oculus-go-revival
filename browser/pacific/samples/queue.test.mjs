// SPDX-License-Identifier: BSD-3-Clause
import {test} from 'node:test';
import assert from 'node:assert/strict';
import {readFileSync} from 'node:fs';
import {runInNewContext} from 'node:vm';
import {setImmediate as tick} from 'node:timers/promises';
import {setup,assess,afterSubmit} from './lod.mjs';
import {correction} from './fixes.mjs';
import {spec} from './controls.mjs';
import {configureThird} from './gpu-three.mjs';
import {configureMinute} from './gpu-sustain.mjs';
import {configureGPU} from './gpu-workload.mjs';

const page='webgpu/input-selection-benchmark.html';
const configure=(mesh,queue,encoder='bundle',mode='lod-benchmark',scale='1')=>
  setup(spec(page),mode,'#xr-button',scale,encoder,mesh,queue);

test('bounded draws schedule exactly one fresh callback after a queue slot opens',async()=>{
  for (const limit of [1,2,3]){
    const pending=new Set(),submitted=[],issued=[];
    const device={queue:{onSubmittedWorkDone(){
      return new Promise(resolve=>submitted.push(resolve));
    }}};
    const session={};
    const request=s=>{assert.equal(s,session);issued.push(1);};
    const submit=()=>afterSubmit(session,device,request,limit,pending);
    for(let i=0;i<limit;++i)submit();
    assert.equal(issued.length,limit-1);
    assert.equal(pending.size,limit);
    submitted.shift()();
    await tick();
    assert.equal(issued.length,limit);
    assert.equal(pending.size,limit-1);
    submit();
    assert.equal(issued.length,limit);
    submitted.forEach(resolve=>resolve());
    await tick();
    assert.equal(issued.length,limit+1);
    assert.equal(pending.size,0);
  }
});

test('explicit native-size controls and observed queue bounds',()=>{
  assert.throws(()=>configure('original','none'));
  assert.throws(()=>configure('lod','one','bundle','lod-scene'));
  assert.throws(()=>configure('original','timed','bundle','lod-benchmark','0.5'));
  const sample={sessions:[{mode:'immersive-vr',completed:400,stereo:400,firstLoad:{fps:38}}],
    correction:{},modules:[],msaa:true,ripple:true,text:'Benchmark result: fewer than 2 shapes held 68.4 fps.',
    packed:{target:[1280,1440,2],frames:400,both:400,draws:3200,firstDispatch:2,firstWorkgroups:793,
      totals:{submits:400,passes:800,bundles:800},errors:[],
      timing:{submitted:400,resolved:399,peak:2,queueMs:{n:350}}}};
  const check=q=>assess(sample,[],'lod-benchmark','1','bundle','original',q);
  assert(check('two').ok&&check('two').holds37&&!check('two').holds68p4);
  assert(!check('one').ok);
  sample.packed.timing.peak=3;
  assert(!check('two').ok&&check('three').ok);
  sample.packed.timing.peak=4;
  assert(!check('three').ok);
  sample.packed.timing.peak=2;
  sample.packed.firstWorkgroups=97;
  assert(!check('two').ok);
});

test('third slot only changes the combined scheduler for either duration',()=>{
  for(const minute of [false,true]){
    const run=configure('original','two');
    configureGPU(run,'combined');
    if(minute)configureMinute(run,'combined');
    const edits=run.catalog[page].edits;
    const count=edits.length;
    assert.throws(()=>configureThird(run,'profile-resolve'));
    configureThird(run,'combined');
    assert(run.variant.endsWith('-original-three'));
    assert.equal(edits.length,count+1);
    assert.equal(edits.at(-1)[1],edits.at(-1)[0].replace('next,2','next,3'));
    assert.throws(()=>configureThird(run,'combined'));
    if(process.env.SAMPLE_RESPONSES){
      const read=name=>readFileSync(process.env.SAMPLE_RESPONSES+'/'+name);
      const result=correction(page,read('base').toString(),read('input-selection-benchmark.html'),run.catalog);
      assert(result.body.toString().includes(edits.at(-1)[1]));
    }
  }
});

if(process.env.SAMPLE_RESPONSES){
  const read=name=>readFileSync(process.env.SAMPLE_RESPONSES+'/'+name);
  test('native quality and pacing edits preserve score, poses, shading and grid size',()=>{
    const bytes=read('input-selection-benchmark.html'),raw=bytes.toString();
    const root=read('base').toString();
    for (const mesh of ['original','lod']) for (const queue of ['normal','timed','one','two']){
      const {catalog}=configure(mesh,queue);
      const edited=correction(page,root,bytes,catalog).body.toString();
      for(const [a,b] of [['function evaluateBenchmarkWindow','function createLaserMesh'],
                        ['function applyBenchmarkViewOverrides','function renderMotionAndDepth'],
                        ['const SHAPE_DEFINITIONS','class RippleAnimator'],
                        ['function drawXRFrame','function onXRFrame']]){
        const from=raw.indexOf(a),to=raw.indexOf(b,from);
        assert(from>=0&&to>from);
        assert(edited.includes(raw.slice(from,to).trimEnd()));
      }
      assert.equal(edited.includes('const columns = 320;'),mesh==='original');
      assert.equal(edited.includes('const columns = 512;'),mesh==='original');
      assert.equal(edited.includes('const rings = 32;'),mesh==='original');
      assert.equal(edited.includes('device.queue.onSubmittedWorkDone()'),queue!=='normal');
      assert.equal(edited.includes('let pose = frame.getViewerPose(xrRefSpace);'),true);
      if(['one','two'].includes(queue)){
        const before=edited.indexOf('function afterSubmit(');
        const after=edited.indexOf('function onXRFrame(',before);
        const obj={},calls=[];
        const next=runInNewContext(edited.slice(before,after)+'\nnext',{xrButton:{session:obj},onXRFrame:()=>{}});
        obj.requestAnimationFrame=()=>calls.push(1);
        next(obj);next({});
        assert.equal(calls.length,1);
      }
    }
  });
}

test('measure actual callback lifecycles through the first scored window',async()=>{
  for (const limit of [1,2,3]) {
    class GPUQueue {
      submit(){}
      onSubmittedWorkDone(){return Promise.resolve();}
    }
    class XRSession {
      requestAnimationFrame(fn){this.cb=fn;}
      addEventListener(){}
      inputSources=[];
      renderState={};
    }
    const s=new XRSession();
    class XRSystem{requestSession(){return Promise.resolve(s);}}
    class GPURenderPassEncoder{draw(){}}
    const sandbox={XRSession,XRSystem,GPUQueue,GPURenderPassEncoder,performance,addEventListener(){},
      location:{hostname:'127.0.0.1',pathname:'/'+page}};
    sandbox.self=sandbox.top=sandbox;
    const {observer}=configure('original',limit===1?'one':'two');
    runInNewContext(readFileSync(new URL('./observe.js',import.meta.url),'utf8')+'\n'+observer,sandbox);
    await new XRSystem().requestSession('immersive-vr');
    const queue=new GPUQueue(),pass=new GPURenderPassEncoder(),pending=new Set();
    const request=session=>session.requestAnimationFrame(frame);
    function frame(){
      pass.draw(3);
      queue.submit([]);
      afterSubmit(s,{queue},request,limit,pending);
    }
    request(s);
    for(let i=0;i<=16;i++){s.cb(i*1000,{});await tick();}
    const report=sandbox.__xrTiming();
    assert.equal(report.submitted,17);
    assert.equal(report.resolved,17);
    assert.equal(report.callbackMs.n,10);
    assert.equal(report.queueMs.n,10);
    assert.equal(report.intervalMs.n,10);
    assert.equal(sandbox.__xrprobe.sessions[0].firstLoad.fps,1);
  }
});
