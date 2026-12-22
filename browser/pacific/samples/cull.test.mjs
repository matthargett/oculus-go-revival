// SPDX-License-Identifier: BSD-3-Clause
import {test} from 'node:test';
import assert from 'node:assert/strict';
import {readFileSync as read} from 'node:fs';
import {join} from 'node:path';
import {runInNewContext as vm} from 'node:vm';
import {configureQuality,quality} from './quality.mjs';
import {configureGPU} from './gpu-workload.mjs';
import {configureRoom} from './room.mjs';
import {configureCull} from './cull.mjs';
import {correction} from './fixes.mjs';
import {setup} from './lod.mjs';
import {spec} from './controls.mjs';

const page='webgpu/input-selection-benchmark.html';
const balanced=(grid='41')=>{
  const run=setup(spec(page),'lod-benchmark','#xr-button','1','bundle','original','two');
  configureGPU(run,'combined');
  configureQuality(run,grid,'6','combined','balanced');
  configureRoom(run,'lean');
  configureCull(run);
  return run;
};

test('balanced grids stay inside the original mesh and index limits',()=>{
  assert.throws(()=>quality('41','6','wrong'));
  for(let i=25;i<=100;i++){
    const q=quality(String(i),'6','balanced');
    const [s,k]=q.meshes;
    assert(s.vertices<=321*161&&k.vertices<=513*97);
    assert(s.vertices>0&&k.vertices>0);
    assert.notEqual(s.triangles,k.triangles);
    assert(Math.abs(q.trianglesPerEye-200704*(i/100)**2)<=k.columns);
  }
  assert.deepEqual(balanced().quality.meshes.map(s=>[s.columns,s.rows]),[[134,66],[344,23]]);
  assert.equal(balanced().quality.trianglesPerEye,33512);
  assert.equal(balanced('45').quality.trianglesPerEye,40864);
});

test('only the sphere may be culled, including cached stereo bundle replays',()=>{
  const run=balanced();
  const record=modes=>{
    const e=new Bundle();
    for(const [i,m] of run.quality.meshes.entries()){
      const pipeline=gpu.createRenderPipeline({primitive:{cullMode:modes[i]}});
      e.setPipeline(pipeline);
      e.drawIndexed(m.triangles*3);
    }
    return e.finish();
  };
  // Simulate the two passes in an active XR frame with a fresh observer.
  class XRSession{requestAnimationFrame(fn){this.run=fn;}}
  class Device{createRenderPipeline(){return {};}}
  class Bundle{setPipeline(){}drawIndexed(){}finish(){return {};}}
  class Pass{executeBundles(){}}
  const session=new XRSession();
  const ctx={XRSession,__xrSession:session,__xrprobe:{sessions:[]},GPUDevice:Device,
    GPURenderBundleEncoder:Bundle,GPURenderPassEncoder:Pass};
  vm(run.observer,{self:ctx,top:ctx,performance:{setResourceTimingBufferSize(){},now:()=>0}});
  const gpu=new Device(),pass=new Pass();
  const good=record(['back','none']),wrong=record(['none','back']);
  session.requestAnimationFrame(()=>{
    pass.executeBundles([good]);pass.executeBundles([good]);pass.executeBundles([wrong]);
  });
  session.run();
  assert.equal(ctx.__xrprobe.packed.cullBundles,2);
  assert.equal(ctx.__xrprobe.packed.gridBundles,3);
});

if(process.env.SAMPLE_RESPONSES){
  test('only shape primitive zero changes the pinned culling state',()=>{
    const dir=process.env.SAMPLE_RESPONSES;
    const run=balanced();
    const html=correction(page,read(join(dir,'base'),'utf8'),
      read(join(dir,'input-selection-benchmark.html')),run.catalog).body.toString();
    assert.match(html,/shapeMaterial.state.cullFace = shapeDefinition.primitive === 0;/);
    assert.match(html,/const columns = 134;\s+const rows = 66;/);
    assert.match(html,/const columns = 344;\s+const rows = 23;/);
  });
}
