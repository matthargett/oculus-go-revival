// SPDX-License-Identifier: BSD-3-Clause
// Reuse the same WGSL as the native Dawn application. Adapt the six SSGI offsets to a top-left origin.
import {readFileSync} from 'node:fs';
import {createHash} from 'node:crypto';
import {execFileSync} from 'node:child_process';
import {fileURLToPath} from 'node:url';

export const path='webgpu/vr-barebones.html';
const before='f0fc822cc561d31ddd245c22ee53065efd1cac712bb853aab2cfeae410966944';
const hash=data=>createHash('sha256').update(data).digest('hex');
const source=readFileSync(new URL('../../../openxr/scene/dawn/prism.wgsl',import.meta.url),'utf8');

if(hash(source)!=='1ab45b262d68ffedad4da2124b39abb5791cc4a169ecd5a3820f50ddd554c5ad')
  throw Error('Review the new Prism shader against the Vulkan coordinate mapping');
// Match PRISM_VK in bounce.glsl. frameData already orients the tangent
// pair and therefore the foveation center for top-left WebGPU textures.
const adapt=text=>text.replace('let stepUV:vec2f=1./deriv;','let stepUV:vec2f=vec2f(1.,-1.)/deriv;');
const shader=adapt(source);
// PACIFIC_PRISM_RUNG=0..5 serves the scene with fewer effects; see openxr/scene/ladder.
const ladder=fileURLToPath(new URL('../../../openxr/scene/ladder/ladder.py',import.meta.url));
const rungs=new Map();
export function shaderFor(opt) {
  if(opt.rung===undefined)return shader;
  if(!rungs.has(opt.rung))rungs.set(opt.rung,adapt(execFileSync('python3',
    ['-B',ladder,'--stdout',String(opt.rung),'prism.wgsl'],{input:source,encoding:'utf8'})));
  return rungs.get(opt.rung);
}

export function options(env) {
  const inner=Number(env.PACIFIC_PRISM), center=Number(env.PACIFIC_CENTER??10);
  if(!Number.isInteger(inner)||inner%16||inner<320||inner>1280||
     !Number.isInteger(center)||center<0||center>80)throw Error('Invalid Prism quality');
  const opt={inner,center,ffr:inner<1280&&env.PACIFIC_PRISM_LINEAR!=='1',check:env.PACIFIC_PRISM_CHECK==='1'};
  if(env.PACIFIC_PRISM_RUNG){
    if(!/^[0-5]$/.test(env.PACIFIC_PRISM_RUNG))throw Error('PACIFIC_PRISM_RUNG must be 0..5');
    opt.rung=Number(env.PACIFIC_PRISM_RUNG);
  }
  return opt;
}

export function frameData(a,views,t,opt) {
  for(let i=0;i<2;i++){
    const {position:p,orientation:q}=views[i].transform;
    a.set([p.x,p.y,p.z,0],4*i);
    a.set([q.x,q.y,q.z,q.w],8+4*i);
    const m=views[i].projectionMatrix;
    // WebGPU row zero is the top of the eye. Reconstruct asymmetric
    // left/right and top/bottom tangents from the actual XR projection.
    a.set([(m[8]-1)/m[0],(m[8]+1)/m[0],(m[9]+1)/m[5],(m[9]-1)/m[5]],16+4*i);
  }
  const s=opt.ffr ? opt.inner/1280 : 1;
  a.set([Math.cos(.66*t),Math.sin(.66*t),Math.cos(.95*t),Math.sin(.95*t),
         s,s,s===1?1:Math.min(.5,opt.center*.01/s),0],24);
}

export function renderer(device,code,format,opt){
  const module=device.createShaderModule({code});
  const make=(entryPoint,output='rgba8unorm')=>device.createRenderPipeline({
    layout:'auto',vertex:{module,entryPoint:'warp'},
    fragment:{module,entryPoint,targets:[{format:output}]}});
  // All three programs use the same flat eye varying supplied by the
  // shader's uniform-driven vertex entry. No firstInstance dependency.
  const pipelines=[make('shade'),make('bounceAt'),make('resolve',format)];
  const inputs=[0,1].map(()=>device.createTexture({size:[opt.inner,opt.inner*9/8,2],
    format:'rgba8unorm',usage:GPUTextureUsage.RENDER_ATTACHMENT|GPUTextureUsage.TEXTURE_BINDING}));
  const sampler=device.createSampler({minFilter:'linear',magFilter:'linear'});
  const uniforms=[0,1].map(()=>device.createBuffer({size:128,usage:GPUBufferUsage.UNIFORM|GPUBufferUsage.COPY_DST}));
  const passes=pipelines.map((pipeline,k)=>uniforms.map((buffer,eye)=>{
    const entries=[{binding:0,resource:{buffer}}];
    if(k)entries.push({binding:1,resource:inputs[k-1].createView({dimension:'2d-array'})},
                      {binding:2,resource:sampler});
    const group=device.createBindGroup({layout:pipeline.getBindGroupLayout(0),entries});
    const target=inputs[k]?.createView({dimension:'2d',baseArrayLayer:eye,arrayLayerCount:1});
    return {pipeline,group,target};
  }));
  return function encode(enc,outputs,data) {
    for(const i of [0,1]){
      data[31]=i;
      device.queue.writeBuffer(uniforms[i],0,data);
    }
    for(const pass of passes)for(let i=0;i<2;i++){
      const {pipeline,group,target}=pass[i];
      const p=enc.beginRenderPass({colorAttachments:[{view:target??outputs[i],loadOp:'clear',storeOp:'store',
        clearValue:[0,0,0,1]}]});
      p.setPipeline(pipeline);p.setBindGroup(0,group);p.draw(3);p.end();
    }
  };
}

export function capture(device,enc,color,frame){
  const {width:w}=color,y=frame===14?720:820;
  const buf=device.createBuffer({size:w*8,usage:GPUBufferUsage.MAP_READ|GPUBufferUsage.COPY_DST});
  for(let i=0;i<2;i++)enc.copyTextureToBuffer({texture:color,origin:[0,y,i]},
    {buffer:buf,offset:i*w*4},[w,1,1]);
  return async function read(){
    try{
      await buf.mapAsync(GPUMapMode.READ);
      const rgb=new Uint32Array(buf.getMappedRange());
      const detail=[0,0],hash=[0,0];
      let distinct=0;
      for(let x=0;x<w;x++){
        if((rgb[x]^rgb[x+w])&0xffffff)distinct++;
        for(let i=0;i<2;i++){
          const v=rgb[x+i*w]&0xffffff;
          hash[i]=(Math.imul(hash[i],16777619)^v)>>>0;
          if(v!==(rgb[i*w]&0xffffff))detail[i]++;
        }
      }
      return {frame,y,detail,distinct,hash};
    }finally{buf.destroy();}
  };
}

async function run(code,opt) {
  const button=document.querySelector('button'),status=document.getElementById('status');
  const state=self.__prism={...opt,frames:0,resolved:0,peak:0,reads:[]};
  const fail=e=>{
    state.error??=String(e?.message||e).slice(0,512);
    status.textContent=state.error;
    console.error(state.error);
  };
  try{
    const adapter=await navigator.gpu.requestAdapter({xrCompatible:true});
    if(!adapter)throw Error('No XR-compatible WebGPU adapter');
    state.gpu=adapter.info?.description;
    const device=await adapter.requestDevice();
    device.addEventListener('uncapturederror',ev=>fail(ev.error));
    device.lost.then(info=>fail(info.message||'Device lost'));
    status.textContent='Ready';
    button.disabled=false;
    button.onclick=async()=>{
      button.disabled=true;
      try{
        const session=await navigator.xr.requestSession('immersive-vr',{requiredFeatures:['webgpu']});
        let live=true;
        session.addEventListener('end',()=>{live=false;});
        const binding=new XRGPUBinding(session,device);
        const colorFormat=binding.getPreferredColorFormat();
        const layer=binding.createProjectionLayer({colorFormat,textureUsage:
          GPUTextureUsage.RENDER_ATTACHMENT|(opt.check?GPUTextureUsage.COPY_SRC:0)});
        const space=await session.requestReferenceSpace('local');
        const encode=renderer(device,code,colorFormat,opt);
        const data=new Float32Array(32);
        const pending=[],jobs=[],intervals=[],cpu=[],queue=[];
        const stats=values=>{
          const n=values.length;
          if(!n)return {n};
          const s=[...values].sort((x,y)=>x-y);
          return {n,mean:values.reduce((a,b)=>a+b)/n,p50:s[Math.ceil(n*.5)-1],p95:s[Math.ceil(n*.95)-1],max:s[n-1]};
        };
        let epoch,start,last,started;
        function next(){if(live&&!state.error)session.requestAnimationFrame(draw);}
        function draw(timestamp,frame) {
          try{
            const pose=frame.getViewerPose(space);
            if(!pose){next();return;}
            if(pose.views.length!==2||pose.views[0].eye!=='left'||pose.views[1].eye!=='right')
              throw Error('Expected a stereo viewer');
            const now=performance.now();
            epoch??=timestamp;
            if(timestamp-epoch>=5000)start??=timestamp;
            const measured=start!==undefined;
            if(measured&&last!==undefined)intervals.push(timestamp-last);
            if(measured)last=timestamp;
            frameData(data,pose.views,(timestamp-epoch)*.001,opt);
            const outputs=[];
            let color;
            for(const view of pose.views){
              const sub=binding.getViewSubImage(layer,view);
              const image=sub.colorTexture;
              const desc=sub.getViewDescriptor();
              const vp=sub.viewport;
              if(image.width!==1280||image.height!==1440||image.depthOrArrayLayers!==2||
                 vp.x||vp.y||vp.width!==image.width||vp.height!==image.height||
                 (color&&color!==image)||(desc.baseArrayLayer??0)!==outputs.length)
                throw Error('Unexpected eye '+JSON.stringify([image.width,image.height,image.depthOrArrayLayers,desc,vp]));
              color=image;
              outputs.push(image.createView(desc));
            }
            state.target??=[color.width,color.height,color.depthOrArrayLayers,color.format];
            state.view??=Array.from(data);
            const enc=device.createCommandEncoder();
            encode(enc,outputs,data);
            const sample=opt.check&&[7,14,20].includes(state.frames+1)&&capture(device,enc,color,state.frames+1);
            device.queue.submit([enc.finish()]);
            const sent=performance.now();
            if(measured){
              started??=sent;
              cpu.push(sent-now);
            }
            state.frames++;
            const done=device.queue.onSubmittedWorkDone().then(()=>{
              if(measured)queue.push(performance.now()-sent);
              state.resolved++;
              pending.shift();
            });
            done.catch(fail);
            pending.push(done);state.peak=Math.max(state.peak,pending.length);
            if(sample)jobs.push(sample().then(r=>state.reads.push(r)).catch(fail));
            if(opt.check?state.frames>=30:measured&&timestamp-start>=10000){
              Promise.all([...jobs,...pending]).then(()=>{
                if(!opt.check){
                  state.fps=intervals.length*1000/(timestamp-start);
                  state.elapsed=timestamp-start;
                  state.submitSpanMs=sent-started;
                  state.submitFps=intervals.length*1000/state.submitSpanMs;
                  state.intervalMs=stats(intervals);
                  state.callbackMs=stats(cpu);
                  state.queueMs=stats(queue);
                }
                state.done=true;
              }).catch(fail);
            }else if(pending.length>=2)pending[0].then(next).catch(fail);
            else next();
          }catch(e){fail(e);}
        }
        session.updateRenderState({layers:[layer]});
        next();
      }catch(e){fail(e);}
    };
  }catch(e){fail(e);}
}

export function page(opt){
  return '<!doctype html><meta name="viewport" content="width=device-width"><title>Prism WebXR</title>'+
    '<h1>Prism</h1><p id="status">Initializing</p><button disabled id="xr-button">Enter VR</button><script>\n'+
    [frameData,renderer,capture,run].join('\n')+'\nrun('+JSON.stringify(shaderFor(opt)).replaceAll('<','\\u003c')+','+
    JSON.stringify(opt)+');</script>';
}

export async function replace(call,params,root,opt){
  const {requestId,request,responseStatusCode,responseHeaders,resourceType}=params;
  if(request.method!=='GET'||resourceType!=='Document'||request.url!==root+path||responseStatusCode!==200)
    throw Error('Unexpected Prism host page');
  const {body,base64Encoded}=await call('Fetch.getResponseBody',{requestId});
  if(hash(Buffer.from(body,base64Encoded?'base64':'utf8'))!==before)throw Error('Unknown barebones sample');
  const bytes=Buffer.from(page(opt));
  const headers=responseHeaders.filter(h=>!(/^(content-length|transfer-encoding|content-encoding)$/i.test(h.name)));
  headers.push({name:'Content-Length',value:String(bytes.length)});
  await call('Fetch.fulfillRequest',{requestId,responseCode:200,responseHeaders:headers,body:bytes.toString('base64')});
  return {original:before,source:hash(source),shader:hash(shaderFor(opt)),served:hash(bytes)};
}

export function assess(sample,opt) {
  const r=sample.prism;
  const s=sample.sessions?.find(x=>x.mode==='immersive-vr');
  const checks={
    complete:!!r?.done&&sample.correction?.original===before&&!sample.cutoff,
    clean:!r?.error&&!sample.errors?.length&&!sample.polyfill,
    stereo:s?.status==='started'&&s.completed===s.callbacks&&s.stereo===r?.frames&&
      s.stereo>=2&&sample.layers?.includes('XRGPUBinding.createProjectionLayer'),
    shape:r?.target?.slice(0,3).join(',')==='1280,1440,2'&&r.inner===opt.inner&&r.center===opt.center&&r.ffr===opt.ffr,
    queue:r?.peak>0&&r.peak<=2&&r.resolved===r.frames,
  };
  if(opt.check){
    const first=r?.reads.find(x=>x.frame===7),last=r?.reads.find(x=>x.frame===20);
    checks.disparity=r?.reads.length===3&&[7,14,20].every(n=>
      r.reads.some(x=>x.frame===n&&x.detail.every(v=>v>100)&&x.distinct>8));
    checks.motion=!!first&&!!last&&first.hash.every((v,i)=>v!==last.hash[i]);
  }else checks.timed=r?.elapsed>=10000&&r.fps>0&&!r.reads.length;
  return {...checks,ok:Object.values(checks).every(Boolean)};
}
