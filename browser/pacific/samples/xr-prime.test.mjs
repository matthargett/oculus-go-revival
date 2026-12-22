// SPDX-License-Identifier: BSD-3-Clause
import assert from 'node:assert/strict';
import {readFileSync} from 'node:fs';
import {spawnSync} from 'node:child_process';
import {test} from 'node:test';
import {fileURLToPath} from 'node:url';
import vm from 'node:vm';

const page='webgpu/input-selection-benchmark.html';
const text=name=>readFileSync(new URL(name,import.meta.url),'utf8');
function fixture(path=page){
  const pending=[];
  class XRSession extends EventTarget{
    inputSources=[];
    renderState={layers:[{}]};
    requestAnimationFrame(callback){pending.push(callback);return 1;}
    requestReferenceSpace(which){this.space={which};return Promise.resolve(this.space);}
  }
  class XRSystem{
    requestSession(){return Promise.resolve(new XRSession());}
  }
  const ctx={XRSession,XRSystem,DOMException,addEventListener(){},
    location:{hostname:'127.0.0.1',pathname:'/id/'+path}};
  ctx.self=ctx.top=ctx;
  vm.runInNewContext(text('xr-prime.js')+'\n'+text('observe.js'),ctx);
  return {ctx,pending,system:new XRSystem()};
}

test('Two native no-draw callbacks precede every observed callback and first-load clock',async()=>{
  const {ctx,pending,system}=fixture();
  const s=await system.requestSession('immersive-vr');
  const report=ctx.__xrprobe.sessions[0];
  const started=s.requestReferenceSpace('local-floor').then(ref=>{
    assert.equal(ref,s.space);
    s.requestAnimationFrame(()=>{});
  });
  await Promise.resolve();
  for(const timestamp of [10,25]){
    assert.equal(pending.length,1);
    pending.shift()(timestamp);
    assert.equal(report.callbacks,0);
    assert.equal(report.firstLoad,undefined);
  }
  await started;
  assert.equal(ctx.__xrPrime.complete,true);
  assert.equal(ctx.__xrPrime.delivered,2);
  assert.equal(pending.length,1);
  pending.shift()(50,{session:s});
  assert.equal(report.completed,1);
  assert.equal(report.firstLoad.warmup,50);
  await s.requestReferenceSpace('local-floor');
  assert.equal(pending.length,0);
});

test('Inline sessions, unrelated spaces and other documents stay unchanged',async()=>{
  const {ctx,pending,system}=fixture();
  await (await system.requestSession('inline')).requestReferenceSpace('local-floor');
  await (await system.requestSession('immersive-vr')).requestReferenceSpace('local');
  assert.equal(ctx.__xrPrime.started,undefined);
  assert.equal(pending.length,0);
  assert.equal(fixture('other.html').ctx.__xrPrime,undefined);
});

test('Ending before the second callback cannot start the benchmark',async()=>{
  const {ctx,pending,system}=fixture();
  const s=await system.requestSession('immersive-vr');
  const start=s.requestReferenceSpace('local-floor');
  await Promise.resolve();
  pending.shift()(10);
  s.dispatchEvent(new Event('end'));
  await assert.rejects(start,{name:'AbortError'});
  pending.shift()(25);
  assert.equal(ctx.__xrPrime.complete,false);
  assert.equal(ctx.__xrPrime.delivered,1);
});

test('Bad counts and unmodified sample runs reject before opening ADB or CDP',()=>{
  for(const env of [{PACIFIC_XR_PRIME:'1',PACIFIC_PACKED:'lod-benchmark'},{PACIFIC_XR_PRIME:'2'}]){
    const result=spawnSync(process.execPath,[fileURLToPath(new URL('cdp.mjs',import.meta.url)),page],
      {env:{...env,PATH:''},encoding:'utf8'});
    assert.match(result.stderr,/Use PACIFIC_XR_PRIME=2/);
  }
});
