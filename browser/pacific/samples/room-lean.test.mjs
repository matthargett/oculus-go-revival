// SPDX-License-Identifier: BSD-3-Clause
import {test} from 'node:test';
import assert from 'node:assert/strict';
import {readFileSync as read} from 'node:fs';
import {join} from 'node:path';
import {configureRoom,analytic} from './room.mjs';
import {streamline} from './room-lean.mjs';
import {configureGPU} from './gpu-workload.mjs';
import {configureQuality} from './quality.mjs';
import {correction} from './fixes.mjs';
import {setup} from './lod.mjs';
import {spec} from './controls.mjs';

test('reject non-constant light transport changes',()=>{
  assert.throws(()=>streamline(analytic),/Unexpected lit shader/);
});
if(process.env.SAMPLE_RESPONSES){
  test('lean updates positions, preserves CPU-initialized normal and UV, and uses current light',()=>{
    const run=setup(spec('webgpu/input-selection-benchmark.html'),'lod-benchmark','#xr-button','1','bundle','original','two');
    configureGPU(run,'combined');
    configureQuality(run,'48','6','combined');
    configureRoom(run,'lean');
    const dir=process.env.SAMPLE_RESPONSES;
    const [page,body]=run.assets.map(name=>correction(name,read(join(dir,'base'),'utf8'),
      read(join(dir,name.split('/').at(-1))),run.catalog).body.toString());
    assert.match(page,/animatedVertices\[offset\] = vec4f\(animatedPosition, base0.w\);/);
    assert.doesNotMatch(page,/animatedVertices\[offset \+ 1u\]/);
    const stress=page.split('const FRAGMENT_STRESS_WGSL = `')[1].split('`')[0];
    const Renderer=new Function('return class GPURenderer'+body.split('export class GPURenderer')[1])();
    const renderer=Object.assign(Object.create(Renderer.prototype),{
      _device:{createShaderModule:x=>x,queue:{writeBuffer(){}}},
      _shaderCache:{},_viewInstancing:false,_frameData:new Float32Array(44),
      _cameraPositions:[[0,0,0]],_globalLightDir:[0,0,-2],_globalLightColor:[3,3,3]});
    const mat={getProgramDefines:()=>({USE_BASE_COLOR_MAP:1}),wgslSource:stress};
    const room=renderer._getShaderModule({...mat,materialName:'PBR_GPU',
      metallicRoughnessFactor:{value:[0,1]}},{_elementCount:16092});
    const object=renderer._getShaderModule({...mat,materialName:'FRAGMENT_STRESS_GPU'},{});
    assert.match(room.code,/textureSample/);
    assert.match(object.code,/pattern = pattern \/ 6.0;/);
    for(const s of [room,object]){
      assert.doesNotMatch(s.code,/vLight/);
      assert.match(s.code,/let l = \(-frame.lightDirection\)/);
      assert.match(s.code,/\(frame.viewMatrix \* modelPos\)/);
    }
    const frame={};
    const send=()=>renderer._writeFrameUniformForView({projectionMatrix:[],viewMatrix:[]},0,frame);
    send();
    assert.deepEqual([...frame._lastUpload.slice(36,39)],[0,0,-1]);
    renderer._globalLightDir=[0,3,0];send();
    assert.deepEqual([...frame._lastUpload.slice(36,39)],[0,1,0]);
  });
}
