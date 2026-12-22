// SPDX-License-Identifier: BSD-3-Clause
import {test} from 'node:test';
import assert from 'node:assert/strict';
import {readFileSync} from 'node:fs';
import {runInNewContext} from 'node:vm';
import {configureMinute,minute} from './gpu-sustain.mjs';
import {configureGPU} from './gpu-workload.mjs';
import {correction} from './fixes.mjs';
import {spec} from './controls.mjs';
import {setup} from './lod.mjs';

const page='webgpu/input-selection-benchmark.html';
const native=()=>setup(spec(page),'lod-benchmark','', '1','bundle','original','two');

test('report one matched minute and six windows with jitter and two clocks',()=>{
  const m=minute();
  for(let i=0;i<100;i++)m.mark(101+i*25,1000+i*25,101);
  for(let i=0;i<=2400;i++){
    m.mark(5101+i*25,8000+i*25+(i<400?0:1000),101);
    if(i===2399)assert.equal(m.report().complete,false);
  }
  const r=m.report();
  assert.equal(r.total.frames,2400);
  assert.equal(r.total.fps,40);
  assert.equal(r.total.wallMs,61000);
  assert.equal(r.total.maxGap,1025);
  assert.equal(r.total.p95Gap,25);
  assert.equal(r.windows.length,6);
  assert.equal(r.complete,true);
  assert.equal(r.all37,false);
});

test('ignore a later workload and refuse incomplete or out-of-order samples',()=>{
  const m=minute();
  assert(!m.report().complete);
  for(let i=0;i<=2600;i++)m.mark(5100+i*25,1000+i*25,100);
  assert.equal(m.report().total.frames,2400);
  assert(m.report().all37);
  const bad=minute();
  for(let i=0;i<=2400;i++)bad.mark(5100+i*25,i===4?0:i*25,100);
  assert(!bad.report().complete);
  assert(!bad.report().all37);
  for(const mode of ['profile','no-ripple','no-msaa','profile-resolve']){
    assert.throws(()=>configureMinute(native(),mode));
  }
});

test('observe the identical initial benchmark sample and count every scored interval',async()=>{
  class XRSession {
    requestAnimationFrame(fn){this.cb=fn;}
    addEventListener(){}
    inputSources=[];
    renderState={};
  }
  const s=new XRSession();
  class XRSystem{requestSession(){return Promise.resolve(s);}}
  let t=2;
  const sandbox={XRSession,XRSystem,performance:{now:()=>t,setResourceTimingBufferSize(){}},addEventListener(){},
    location:{hostname:'127.0.0.1',pathname:'/'+page}};
  sandbox.self=sandbox.top=sandbox;
  const run=native();
  configureMinute(run);
  const observer=readFileSync(new URL('./observe.js',import.meta.url),'utf8')+'\n'+run.observer;
  runInNewContext(observer,sandbox);
  await new XRSystem().requestSession('immersive-vr');
  for(let i=0;i<=2400;i++){
    t+=27.42;
    s.requestAnimationFrame(()=>{});
    s.cb(t,{});
  }
  const r=sandbox.__xrSustain(),initial=sandbox.__xrprobe.sessions[0].firstLoad;
  const f=sandbox.__xrFlight();
  assert.deepEqual([f.requested,f.entered,f.returned],[2401,2401,2401]);
  assert.equal(r.windows[0].frames,initial.frames);
  assert.equal(r.windows[0].ms,initial.ms);
  assert.equal(r.total.frames,r.windows.reduce((n,w)=>n+w.frames,0));
  assert(r.complete);
  assert(!r.all37);
});

if(process.env.SAMPLE_RESPONSES){
  test('minute control changes only the measurement duration',()=>{
    const read=name=>readFileSync(process.env.SAMPLE_RESPONSES+'/'+name);
    for(const mode of [undefined,'tile','reuse','compact','combined','clustered','strip','strip-combined','split-strip']){
      const run=native();
      if(mode)configureGPU(run,mode);
      const body=()=>correction(page,read('base').toString(),read('input-selection-benchmark.html'),run.catalog).body.toString();
      const before=body();
      configureMinute(run,mode);
      assert.equal(body(),before.replace('BENCHMARK_MEASURE_MS = 10000','BENCHMARK_MEASURE_MS = 60000'));
    }
  });
}

test('distinguish page visibility, XR visibility and queue progress during a stall',async()=>{
  const {progress,watch}=await import('./gpu-sustain.mjs');
  let t=15;
  const session={visibilityState:'visible',addEventListener(type,fn){
    assert.equal(type,'visibilitychange');this.change=fn;
  }};
  const events={};
  const document={visibilityState:'hidden',addEventListener(type,cb){events[type]=cb;}};
  const context={performance:{now:()=>t},self:{document,__xrSession:session}};
  const flight=runInNewContext('('+progress.toString()+')',context)(()=>({submitted:2,resolved:1}));
  const stalled=watch();
  flight.request({});
  flight.request(session);
  assert.equal(stalled(flight.sample()),undefined);
  flight.enter();flight.leave();
  flight.request(session);
  events.freeze();
  t+=1499;assert.equal(stalled(flight.sample()),undefined);
  t++;const gap=stalled(flight.sample());
  assert.deepEqual([gap.requested,gap.entered,gap.returned,gap.submitted,gap.resolved],[2,1,1,2,1]);
  assert.deepEqual([gap.document,gap.session,gap.changes],['hidden','visible',0]);
  assert.equal(gap.lifecycle[0].event,'freeze');
  assert.equal(gap.lifecycle[0].session,'visible');
  assert.equal(gap.lifecycle[0].entered,1);
  events.resume();
  assert.equal(gap.lifecycle.length,1);
  assert.equal(flight.sample().lifecycle[1].event,'resume');
  t+=4000;assert.equal(stalled(flight.sample()),undefined);
  session.visibilityState='hidden';session.change();
  flight.enter();t+=2000;
  const second=stalled(flight.sample());
  assert.deepEqual([second.entered,second.returned,second.changes,second.changedTo],[2,1,1,'hidden']);
});
