// SPDX-License-Identifier: BSD-3-Clause
import {test} from 'node:test';
import assert from 'node:assert/strict';
import vm from 'node:vm';
import {configurePage,endSession,finished,inspect,sampleRoot,snapshot,spec} from './controls.mjs';
const root='http://127.0.0.1:37919/ab56ab56-ab56-4744-ab56-ab56a926abc0/';
const report={sessions:[{mode:'immersive-vr',status:'started',stereo:45,completed:45}]};
function run(scope,fn,...args){
  return vm.runInNewContext('('+fn.toString()+')(...args)',{...scope,args});
}
test('origin, random route, page and protocol are restricted',()=>{
  const ok=url=>sampleRoot({type:'page',url},new Set(['probe.html']))?.href;
  assert.equal(ok(root+'probe.html'),root);
  for(const bad of [root+'other.html',root+'probe.html?x',root.replace('127.0.0.1','localhost')+'probe.html',
    root.replace('ab56ab56','abcd')+'probe.html',root.replace('37919','37920')+'probe.html',
    root.replace('127.0.0.1','a@127.0.0.1')+'probe.html'])
    assert.equal(ok(bad),undefined);
});
test('choose the benchmark control and leave ordinary entry available',()=>{
  assert.equal(spec('webgpu/input-selection-benchmark.html').selector,'#benchmark_button');
  assert.equal(spec('layers-samples/input-selection-spacewarp.html').selector,'#benchmark_button');
  assert.equal(spec('inline-stereo.html').selector,'');
  assert.equal(spec('webgpu/vr-barebones.html').bench,false);
});
test('unavailable immersive controls are never activated',()=>{
  const page='layers-samples/proj-multiview.html',href=root+page;
  const button={disabled:true,innerText:'VR NOT FOUND',scrollIntoView(){},
    getBoundingClientRect(){return {x:0,y:0,left:0,top:0,width:100,height:30};},contains(){return true;}};
  const status={textContent:'Multiview Unsupported'};
  const context={location:{href},document:{visibilityState:'visible',elementFromPoint(){return button;},
    querySelector(q){return q.includes('#mv-status')?status:button;}}};
  const read=()=>run(context,inspect,spec(page),href);
  assert.equal(read().ready,false);
  assert.equal(read().status,'Multiview Unsupported');
  button.innerText='Cannot play video';
  button.disabled=false;
  assert.equal(read().ready,false);
  button.innerText='Enter VR';
  assert.equal(read().ready,true);
  context.document.visibilityState='hidden';
  assert.equal(read().hidden,true);
});
test('variants are restricted and retain each sample’s own change event',()=>{
  assert.throws(()=>spec('webgpu/input-selection-benchmark.html','bunny'));
  assert.throws(()=>spec('layers-samples/eqrt-video.html','stereo'));
  const box={checked:true,click(){this.checked=!this.checked;}};
  const context={document:{readyState:'complete',getElementById(){return box;}}};
  const control=spec('layers-samples/input-selection-spacewarp.html','no-spacewarp');
  assert.equal(run(context,configurePage,control),true);
  assert.equal(box.checked,false);
  box.disabled=true;
  assert.equal(run(context,configurePage,control),false);
  const select={options:[{dataset:{}}],dispatchEvent(e){this.event=e.type;}};
  context.document.querySelector=()=>select;
  context.location={href:root+'webgpu/media-layer-sample.html'};
  context.URL=URL;
  context.Event=Event;
  const movie=spec('webgpu/media-layer-sample.html','bunny');
  assert.equal(run(context,configurePage,movie),true);
  assert.equal(select.event,'change');
  assert.equal(select.options[0].value,root+'media/video/bbb-sunflower-540p2-1min.webm');
  assert.equal(select.options[0].dataset.layout,'stereo-top-bottom');
  const vp9=spec('webgpu/media-layer-sample.html','everest-vp9');
  assert.equal(run(context,configurePage,vp9),true);
  assert.equal(select.options[0].value,root+'deps/everest-vp9.webm');
  assert.match(select.options[0].textContent,/TRANSCODE/);
  assert.throws(()=>spec('webgpu/vr-barebones.html','everest-vp9'));
});
test('callbacks alone never finish the benchmark, destroy or redraw checks',()=>{
  for(const [page,text] of [['webgpu/input-selection-benchmark.html','Benchmark result: few shapes'],
      ['layers-samples/destroy-layer.html','Destroy test complete: 10 passed, 0 failed'],
      ['webgpu/quad-layer.html','Pass: quad layer rendered and needsRedraw cleared.']]){
    assert.equal(finished(spec(page),report,1100,true),false);
    assert.equal(finished(spec(page),{...report,text},1100,true),true);
  }
});
test('capture substituted media and detect native binding availability',()=>{
  const document={querySelector(q){return q==='summary'?{textContent:'SUBSTITUTE'}:{innerText:'ready'};}};
  const s=run({window:{__xrprobe:report},document},snapshot,spec('layers-samples/eqrt-video.html'));
  assert.equal(s.variant,'bunny');
  assert.equal(s.mediaBinding,false);
});
test('tracking retry ignores the initial unactivated inline request',()=>{
  const config=spec('inline-stereo.html','tracking');
  assert.equal(config.selector,'#requestTracking');
  const sessions=[{mode:'inline',required:['inline-stereo'],status:'rejected'}];
  assert.equal(finished(config,{sessions},150,true),false);
  sessions.push({mode:'inline',required:['inline-stereo','local'],status:'started',completed:2});
  assert.equal(finished(config,{sessions},400,true),true);
});
test('space warp status cannot mask a completed benchmark',()=>{
  const config=spec('layers-samples/input-selection-spacewarp.html');
  const document={querySelector(q){
    return q.includes('#spacewarp-status')?{textContent:'unavailable'}:{innerText:'Benchmark result: fewer than 4 shapes held 68.4 fps.'};
  }};
  const result=run({window:{__xrprobe:report,__xrSession:{frameRate:72}},document},snapshot,config);
  assert.equal(result.frameRate,72);
  assert.equal(result.spacewarp,'unavailable');
  assert.equal(finished(config,result,15500,true),true);
  assert.equal(finished(config,{...report,text:'Benchmark: measuring 17 shapes.'},155000,true),false);
});
test('self-ending probes do not abort the batch, other failures propagate',async()=>{
  const error=new Error('session already ended');
  const context={window:{__xrSession:{async end(){throw error;}}}};
  await assert.rejects(run(context,endSession),/session already ended/);
  error.name='InvalidStateError';
  await run(context,endSession);
});

test('projection controls require validation and sustained draws',()=>{
  const config={...spec('webgpu/quad-layer.html'),projection:true};
  const s={...report,text:'Pass: Quad layer rendered and needsRedraw cleared.',
    compatibility:{validated:0,submitted:15,errors:[]}};
  assert.equal(finished(config,s,2000,true),false);
  s.compatibility.validated=1;
  assert.equal(finished(config,s,2000,true),true);
  s.compatibility.submitted=1;
  assert.equal(finished(config,s,2000,true),false);
});

test('WebGPU controls use the checkboxes and refuse other pages',()=>{
  for(const variant of ['no-msaa','no-ripple','neither']){
    assert.throws(()=>spec('input-selection.html',variant));
    const config=spec('webgpu/input-selection-benchmark.html',variant);
    const make=()=>({checked:true,click(){this.checked=!this.checked;}});
    const state={do_antialias:make(),use_ripple:make()};
    const document={readyState:'complete',getElementById:id=>state[id]};
    state.do_antialias.disabled=true;
    assert.equal(run({document},configurePage,config),false);
    state.do_antialias.disabled=false;
    for(let i=0;i<2;i++)run({document},configurePage,config);
    assert.equal(run({document},configurePage,config),true);
    assert.equal(state.do_antialias.checked,variant==='no-ripple');
    assert.equal(state.use_ripple.checked,variant==='no-msaa');
  }
});

test('VP9 needs an observation window after layer creation, not just video preroll',()=>{
  const c={...spec('webgpu/media-layer-sample.html','everest-vp9'),videoStats:true};
  const s={sessions:[{mode:'immersive-vr',completed:15}],video:{elapsed:11000}};
  assert.equal(finished(c,s,11000,true),false);
  s.video.layer={elapsed:200};
  assert.equal(finished(c,s,11200,true),false);
  s.video.layer.elapsed=3000;
  assert.equal(finished(c,s,14000,true),false);
  s.video.layer.presented=1;
  assert.equal(finished(c,s,14000,true),true);
  delete s.video.layer;
  assert.equal(finished(c,s,18000,true),true);
});
