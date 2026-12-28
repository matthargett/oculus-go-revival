// SPDX-License-Identifier: GPL-3.0-only
// Host test of the V8 client's script. Node is V8 and the "webgpu" package is the same Dawn
// binding the headset host links, so this runs the generated script as the headset would,
// minus OpenXR: it stands in for the native host, feeds one frame, and compares the result
// with the frame ../ladder/render.mjs draws for the same rung.
//   NODE_PATH=/dir/node_modules node test.mjs
import {createRequire} from 'node:module';
import {execFileSync} from 'node:child_process';
import {mkdtempSync,readFileSync,writeFileSync,rmSync} from 'node:fs';
import {tmpdir} from 'node:os';
import {join} from 'node:path';
import {fileURLToPath} from 'node:url';
import vm from 'node:vm';
import {bundle} from './bundle.mjs';

const require=createRequire(import.meta.url);
const webgpu=require('webgpu');
Object.assign(globalThis,webgpu.globals);
const ladder=fileURLToPath(new URL('../ladder/',import.meta.url));
const tmp=mkdtempSync(join(tmpdir(),'prism-js-'));
const width=1280,height=1440,inner=768;

// The fixed frame of ../ladder/render.cpp, in native order: left, right, down, up.
const frame=new Float32Array(32),c=.107,s=inner/width;
for(let i=0;i<2;i++){
  frame.set([i?.032:-.032,0,0,0],4*i);
  frame.set([0,0,0,1],8+4*i);
  frame.set([-1+(i?c:-c),1+(i?c:-c),-1.05,.95],16+4*i);
}
frame.set([Math.cos(.66),Math.sin(.66),Math.cos(.95),Math.sin(.95),s,s,Math.min(.5,.10/s),0],24);

try{
  for(const rung of [0,2,5]){
    globalThis._webgpu_module=webgpu;
    delete globalThis.__prism;
    vm.runInThisContext(bundle(inner,rung,true),{filename:`prism-r${rung}.js`});
    const state=globalThis.__prism;
    for(let i=0;i<2000&&!state.ready&&!state.error;i++)await new Promise(r=>setImmediate(r));
    if(!state.ready)throw Error(state.error??'script never became ready');
    if(state.frame(frame)!==1||state.frame(frame)!==2)throw Error('frame count');
    // The second resolve wrote the right eye over the left in the shared texture.
    const {device,eye}=state;
    const buffer=device.createBuffer({size:width*height*4,usage:GPUBufferUsage.MAP_READ|GPUBufferUsage.COPY_DST});
    const enc=device.createCommandEncoder();
    enc.copyTextureToBuffer({texture:eye},{buffer,bytesPerRow:width*4,rowsPerImage:height},[width,height,1]);
    device.queue.submit([enc.finish()]);
    await buffer.mapAsync(GPUMapMode.READ);
    const got=new Uint8Array(buffer.getMappedRange());
    if(state.error)throw Error(state.error);

    const wgsl=join(tmp,'prism.wgsl'),out=join(tmp,'expect.rgba');
    writeFileSync(wgsl,execFileSync('python3',['-B',ladder+'ladder.py','--stdout',String(rung),'prism.wgsl'],
      {input:readFileSync(new URL('../dawn/prism.wgsl',import.meta.url)),encoding:'utf8'}));
    execFileSync('node',[ladder+'render.mjs',wgsl,String(inner),out],{stdio:'ignore'});
    const right=readFileSync(out).subarray(width*height*4);
    let worst=0;
    for(let i=0;i<got.length;i++)worst=Math.max(worst,Math.abs(got[i]-right[i]));
    if(worst>1)throw Error(`rung ${rung}: script output differs from the reference by ${worst}/255`);
    console.log(`rung ${rung}: ${state.adapter}, 2 frames, right eye matches the reference (max ${worst}/255)`);
    buffer.destroy();device.destroy();
  }
  console.log('prism js ok');
}finally{rmSync(tmp,{recursive:true,force:true});}
process.exit(0);
