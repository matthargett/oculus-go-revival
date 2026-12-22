// SPDX-License-Identifier: BSD-3-Clause
// Read the actual benchmark textures at known animation phases, never for timing.
import fs from 'node:fs';
import {join} from 'node:path';
import {createHash} from 'node:crypto';

const crop=[192,672,640,384];
const times=[0,1.25,3.5];

// Runs inside the frame callback, before Chromium takes back the XR image.
async function capture(device,color,phase,[x,y,w,h]){
  if(color.width!==1280||color.height!==1440||color.depthOrArrayLayers!==2||
     color.format!=='rgba8unorm'||!(color.usage&GPUTextureUsage.COPY_SRC))
    throw Error('Expected copyable native RGBA8 XR array');
  const bytes=4*w*h;
  const buf=device.createBuffer({size:2*bytes,usage:GPUBufferUsage.COPY_DST|GPUBufferUsage.MAP_READ});
  try{
    const encoder=device.createCommandEncoder();
    for(let eye=0;eye<2;eye++)
      encoder.copyTextureToBuffer({texture:color,origin:[x,y,eye]},
        {buffer:buf,offset:eye*bytes,bytesPerRow:w*4},[w,h,1]);
    device.queue.submit([encoder.finish()]);
    await buf.mapAsync(GPUMapMode.READ);
    const pixels=new Uint8Array(buf.getMappedRange()).slice();
    buf.unmap();
    self.__gridPixels[phase]=pixels;
    ++self.__gridReads;
  }finally{buf.destroy();}
}

export function configureCapture(run,folder){
  if(!folder||!run.quality)throw Error('Provide a fresh capture directory and grid');
  const page=run.catalog[run.assets[0]],prior=page.quality;
  page.quality=source=>{
    let result=prior(source);
    for(const [a,b] of [
      ['if (!benchmarkSession) layerInit.textureUsage =','layerInit.textureUsage ='],
      ['this.paramData[0] = this.elapsedTime;', 'this.paramData[0] = self.__gridClock;'],
      ['updateInputSources(frame);\n        updateShapeMatrices(time);',
       'updateInputSources(frame);\n        updateShapeMatrices(1000*self.__gridClock);'],
    ]){
      if(result.split(a).length!==2)throw Error('Capture anchor mismatch');
      result=result.replace(a,b);
    }
    return result;
  };
  run.observer=run.observer
    .replace('const readback=false;',`const readback=false;
  self.__gridPixels=[];
  self.__gridClock=0;
  self.__gridReads=0;
  self.__xrGridEye=(phase,eye)=>{
    const pixels=self.__gridPixels[phase];
    const n=pixels.length/2;
    let binary='';
    for(let i=eye*n;i<(eye+1)*n;i+=8192)
      binary+=String.fromCharCode(...pixels.subarray(i,i+8192));
    return btoa(binary);
  };`)
    .replace('        now=empty();',`        now=empty();
        self.__gridClock=${JSON.stringify(times)}[Math.min(2,Math.floor(p.frames/8))];`)
    .replace('          p.frames++;',`          p.frames++;
          if(p.frames<=24&&p.frames%8===0&&mask===3)
            (${capture.toString()})(device,color,p.frames/8-1,${JSON.stringify(crop)}).catch(issue);`);
  if(!run.observer.includes('self.__gridReads=0')||!run.observer.includes(')(device,color,p.frames/8-1,'))
    throw Error('Missing capture taps');
  fs.mkdirSync(folder,{mode:0o700});
}

export async function saveCapture(folder,run,sample,proof,evaluate,modules){
  const state=sample.sessions.find(s=>s.mode==='immersive-vr'),p=sample.packed;
  if(!state||state.status!=='started'||sample.msaa!==(run.aa!==1)||!sample.ripple||sample.errors?.length||
     sample.polyfill||!proof||!p||p.errors.length||p.frames<24||p.both!==p.frames||
     p.firstWorkgroups!==run.quality.workgroups||p.gridBundles!==2*p.frames||
     p.format!=='rgba8unorm'||p.target.join(',')!=='1280,1440,2')
    throw Error('Capture validation failed '+JSON.stringify(p?.errors));
  const summary={quality:run.quality,proof,modules,samples:sample.msaa?4:1,crop,times,frames:p.frames,target:p.target,format:p.format,images:[]};
  if(sample.depth)summary.depth=sample.depth;
  for(let phase=0;phase<times.length;phase++)for(let eye=0;eye<2;eye++){
    const body=await evaluate('self.__xrGridEye('+phase+','+eye+')',false,9000);
    const bytes=Buffer.from(body,'base64');
    if(bytes.length!==crop[2]*crop[3]*4)throw Error('Capture truncated');
    const name='phase'+phase+'-eye'+eye+'.rgba';
    fs.writeFileSync(join(folder,name),bytes,{flag:'wx'});
    summary.images.push({name,sha256:createHash('sha256').update(bytes).digest('hex')});
  }
  fs.writeFileSync(join(folder,'capture.json'),JSON.stringify(summary,null,2),{flag:'wx'});
  return summary;
}
