// SPDX-License-Identifier: BSD-3-Clause
import {readFileSync} from 'node:fs';
import {packedEdits} from './packed-edits.mjs';

const gpu='webgpu/input-selection-benchmark.html';
const sponza='tests/sponza.html';
const gl='js/render/core/renderer.js';
const sceneModules={
  'layers-samples/proj-multiview.html':[gl],
  'layers-samples/input-selection-spacewarp.html':[gl],
  [sponza]:[gl,'js/webxr-sample-app.js'],
  [gpu]:['js/render/core/renderer-gpu.js'],
};
const diagnostics=JSON.parse(readFileSync(new URL('./benchmark-edits.json',import.meta.url)));

export function setup(config,mode,selector){
  const {page}=config;
  if(page===gpu && Object.hasOwn(diagnostics,mode)){
    return {assets:[page],catalog:{[page]:diagnostics[mode]}};
  }
  if(!Object.hasOwn(sceneModules,page)||
      !(mode==='scene'||(mode==='benchmark'&&config.bench)))
    throw Error('Unknown stereo control or unsupported page');
  if(mode==='scene'){
    config.bench=false;
    config.selector=selector;
  }
  const assets=[page,...sceneModules[page]];
  return {assets,catalog:Object.fromEntries(assets.map(key=>[key,packedEdits[key]]))};
}

// The inline preview can be starved while decoding the textures.
// Check resources directly before requesting immersive mode.
export async function warmup(evaluate,wait,out){
  const start=performance.now();
  while(performance.now()-start<75000){
    const names=new Set(await evaluate("performance.getEntriesByType('resource').filter(f=>f.name.includes('/gltf/sponza/')).map(f=>f.name)"));
    const images=[...names].filter(n=>/\.(png|jpg)$/i.test(n)).length;
    const data=[...names].filter(n=>/\.(bin|gltf)$/i.test(n)).length;
    if(images>=69&&data>=2){out('Sponza loaded',images,data);return;}
    await wait(500);
  }
  throw Error('Sponza assets unavailable');
}

export function assess(sample,modules,mode){
  const xr=sample.sessions?.find(s=>s.mode==='immersive-vr');
  const p=sample.packed;
  const checks={
    stereo:xr?.completed>=15 && xr?.stereo>=15,
    clean:!!p&&!sample.cutoff&&!sample.polyfill&&!sample.errors?.length&&!p.errors.length,
    verified:!!(sample.correction||sample.fork)&&modules.every(key=>sample.modules.includes(key)),
  };
  if(mode==='scene'||mode==='benchmark'){
    checks.drawn=p?.frames>=15&&p.draws>=p.frames;
    if(p?.nativeDraws)checks.native=p.nativeFrames===p.frames&&p.readSource==='XR multiview array layers';
    if(sample.fork&&p?.target){
      checks.copies=p.verifiedCopies>=15;
      if(mode==='benchmark')checks.active=p.firstDispatch===2&&p.firstWorkgroups===793;
    }
    const rows=p?.reads||[];
    checks.readback=rows.length>=2&&rows.every(r=>!r.err&&r.eyeSize[0]===1280&&r.eyeSize[1]===1440);
    checks.detail=rows.some(r=>r.detail.every(count=>count>8));
    // The benchmark deliberately fixes the camera for both eyes. Test
    // disparity in the interactive scene using the actual XRView matrices.
    if(mode==='scene')checks.disparity=rows.some(r=>r.distinct>8);
  }else{
    const factor=mode==='half' ? 0.5 : mode==='three-quarter' ? 0.75 : 1;
    checks.resolution=p?.target?.[0]===1280*factor&&p.target[1]===1440*factor;
    checks.compute=p?.firstDispatch===(mode==='active'?2:9);
  }
  return {...checks,ok:Object.values(checks).every(Boolean)};
}
