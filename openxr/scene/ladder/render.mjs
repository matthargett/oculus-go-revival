// SPDX-License-Identifier: GPL-3.0-only
// Host check for the effect ladder: the same frame as render.cpp, drawn from JavaScript
// through WebGPU with the browser sample's own renderer() and the WGSL for one rung.
//   node render.mjs PRISM.wgsl INNER OUT.rgba [dawn.node options, default backend=vulkan]
// Needs the "webgpu" package (Dawn's Node binding) in NODE_PATH or beside this file.
import {readFileSync,writeFileSync} from 'node:fs';
import {createRequire} from 'node:module';
import {renderer} from '../../../browser/pacific/samples/prism.mjs';

const [file,innerText,out,...flags]=process.argv.slice(2);
const {create,globals}=createRequire(import.meta.url)('webgpu');
Object.assign(globalThis,globals);
const inner=Number(innerText),width=1280,height=1440;
// The browser and the native Dawn client make this same change for a top-left origin.
const code=readFileSync(file,'utf8').replace('let stepUV:vec2f=1./deriv;','let stepUV:vec2f=vec2f(1.,-1.)/deriv;');

// Keep the instance referenced: the binding's event pump uses it after every submit.
const gpu=globalThis.gpu=create(flags.length?flags:['backend=vulkan']);
const adapter=await gpu.requestAdapter();
const device=await adapter.requestDevice();
const errors=[];
device.addEventListener('uncapturederror',e=>errors.push(e.error.message));
const module=device.createShaderModule({code});
for(const m of (await module.getCompilationInfo()).messages)
  if(m.type==='error')errors.push(`${m.lineNum}:${m.linePos} ${m.message}`);
const encode=renderer(device,code,'rgba8unorm',{inner});

const data=new Float32Array(32),t=1,c=.107;
for(let i=0;i<2;i++){
  data.set([i?.032:-.032,0,0,0],4*i);
  data.set([0,0,0,1],8+4*i);
  data.set([-1+(i?c:-c),1+(i?c:-c),.95,-1.05],16+4*i);    // left, right, up, down
}
const s=inner/width;
data.set([Math.cos(.66*t),Math.sin(.66*t),Math.cos(.95*t),Math.sin(.95*t),s,s,Math.min(.5,.10/s),0],24);

const eyes=device.createTexture({size:[width,height,2],format:'rgba8unorm',
  usage:GPUTextureUsage.RENDER_ATTACHMENT|GPUTextureUsage.COPY_SRC});
const views=[0,1].map(i=>eyes.createView({dimension:'2d',baseArrayLayer:i,arrayLayerCount:1}));
const buffer=device.createBuffer({size:width*height*8,usage:GPUBufferUsage.MAP_READ|GPUBufferUsage.COPY_DST});
const enc=device.createCommandEncoder();
encode(enc,views,data);
for(let i=0;i<2;i++)enc.copyTextureToBuffer({texture:eyes,origin:[0,0,i]},
  {buffer,offset:i*width*height*4,bytesPerRow:width*4,rowsPerImage:height},[width,height,1]);
device.queue.submit([enc.finish()]);
await buffer.mapAsync(GPUMapMode.READ);
writeFileSync(out,new Uint8Array(buffer.getMappedRange()));
if(errors.length){console.error(errors.join('\n'));process.exit(1);}
console.log(`${adapter.info.description} rendered ${file}`);
process.exit(0);
