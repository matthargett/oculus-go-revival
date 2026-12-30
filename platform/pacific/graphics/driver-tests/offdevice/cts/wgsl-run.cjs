// SPDX-License-Identifier: Apache-2.0
// Feed one WGSL file through Dawn to the Vulkan driver: one pipeline per entry point.
//   node wgsl-run.cjs PROVIDER.cjs FILE.wgsl      prints one JSON line
// Entry points and their interfaces are found with regular expressions, not a parser, so
// some pipelines fail WebGPU validation before reaching the driver; those are reported as
// "validation" and are not driver results.
'use strict';
const fs=require('fs');
const [provider,file]=process.argv.slice(2);
const out={file:file.split('/').slice(-2).join('/'),stages:[]};
const done=()=>{console.log('WGSLRESULT '+JSON.stringify(out));process.exit(0);};
const strip=s=>s.replace(/\/\*[\s\S]*?\*\//g,' ').replace(/\/\/[^\n]*/g,' ');
const base=t=>{t=t.replace(/\s/g,'');
  let m=/^vec([234])(?:<(\w+)>|([fiuh]))$/.exec(t);
  if(m)return {n:+m[1],k:m[2]??{f:'f32',i:'i32',u:'u32',h:'f16'}[m[3]]};
  if(/^(f32|i32|u32|f16)$/.test(t))return {n:1,k:t};
  return null;};
// "@location(n) [@interpolate(..)] name: type" entries of a parameter list or struct body.
const located=text=>{const r=[];
  for(const m of text.matchAll(/((?:@\w+(?:\s*\([^)]*\))?\s*)+)(\w+)\s*:\s*([\w<>\s,]+?)\s*(?=,|\)|\}|$)/g)){
    const loc=/@location\s*\(\s*(\d+)\s*\)/.exec(m[1]);if(!loc)continue;
    const interp=/@interpolate\s*\([^)]*\)/.exec(m[1]);
    r.push({loc:+loc[1],interp:interp?.[0]??'',type:m[3].trim()});}
  return r;};
const structBody=(src,name)=>{const m=new RegExp('struct\\s+'+name+'\\s*\\{([\\s\\S]*?)\\}').exec(src);return m?.[1];};
const interface_=(src,text)=>{let r=located(text);
  for(const m of text.matchAll(/:\s*(\w+)\s*(?=,|\)|$)/g)){const b=structBody(src,m[1]);if(b)r=r.concat(located(b));}
  return r;};
(async()=>{
  const code=fs.readFileSync(file,'utf8'),src=strip(code);
  const gpu=globalThis.__gpu=require(provider).create(['backend='+(process.env.WGSL_BACKEND||'vulkan'),'enable-dawn-features=allow_unsafe_apis']);
  let adapter=await gpu.requestAdapter();
  out.level='core';
  if(!adapter){adapter=await gpu.requestAdapter({featureLevel:'compatibility'});out.level='compatibility';}
  if(!adapter){out.error='no adapter';return done();}
  // A driver failure in a synchronous pipeline creation reaches the page as a lost device, not
  // as an error in a scope. Watch for it, and take a new device for the next stage.
  let device,lost;
  const fresh=async()=>{lost=undefined;if(device)adapter=await gpu.requestAdapter(out.level==='core'?{}:{featureLevel:'compatibility'});
    device=await adapter.requestDevice({requiredFeatures:[...adapter.features]});
    device.lost.then(i=>{lost=String(i.message).split('\n')[0].slice(0,240)||i.reason;});};
  await fresh();
  const scoped=async fn=>{device.pushErrorScope('validation');device.pushErrorScope('internal');device.pushErrorScope('out-of-memory');
    let thrown;const t=Date.now();try{fn();}catch(e){thrown=String(e).slice(0,200);}
    const oom=await device.popErrorScope(),internal=await device.popErrorScope(),validation=await device.popErrorScope();
    const first=e=>e?String(e.message).split('\n')[0].slice(0,240):undefined;
    const ms=Date.now()-t;
    await new Promise(r=>setTimeout(r,20));
    return {ms,thrown,oom:first(oom),internal:first(internal),validation:first(validation),lost};};
  device.pushErrorScope('validation');
  let module=device.createShaderModule({code});
  const info=await module.getCompilationInfo();
  await device.popErrorScope();
  const errors=info.messages.filter(m=>m.type==='error');
  if(errors.length){out.rejected=errors[0].message.split('\n')[0].slice(0,200);return done();}
  const entries=[];
  for(const m of src.matchAll(/\bfn\s+(\w+)\s*\(/g)){
    const before=/((?:@\w+(?:\s*\((?:[^()]|\([^()]*\))*\))?\s*)+)$/.exec(src.slice(Math.max(0,m.index-400),m.index));
    const stage=before&&/@(vertex|fragment|compute)\b/.exec(before[1]);
    if(!stage)continue;
    let at=m.index+m[0].length,depth=1;const from=at;
    for(;at<src.length&&depth;at++){if(src[at]==='(')depth++;else if(src[at]===')')depth--;}
    const brace=src.indexOf('{',at),arrow=src.slice(at,brace).indexOf('->');
    entries.push({stage:stage[1],name:m[1],params:src.slice(from,at-1),ret:arrow<0?'':src.slice(at+arrow+2,brace).trim()});}
  out.entries=entries.length;
  for(const e of entries){
    let r;
    if(e.stage==='compute'){
      r=await scoped(()=>device.createComputePipeline({layout:'auto',compute:{module,entryPoint:e.name}}));
    }else if(e.stage==='vertex'){
      const seen=new Set(),attributes=[];let offset=0;
      for(const a of interface_(src,e.params)){const b=base(a.type);if(!b||seen.has(a.loc))continue;seen.add(a.loc);
        const kind={f32:'float32',i32:'sint32',u32:'uint32',f16:'float32'}[b.k];
        attributes.push({shaderLocation:a.loc,offset,format:kind+(b.n>1?'x'+b.n:'')});offset+=16;}
      r=await scoped(()=>device.createRenderPipeline({layout:'auto',
        vertex:{module,entryPoint:e.name,buffers:attributes.length?[{arrayStride:Math.max(offset,16),attributes}]:[]},
        depthStencil:{format:'depth32float',depthWriteEnabled:true,depthCompare:'always'}}));
    }else{
      const inputs=interface_(src,e.params).filter(a=>base(a.type));
      const fields=inputs.map(a=>{const b=base(a.type);
        const flat=a.interp||(b.k==='i32'||b.k==='u32'?'@interpolate(flat, either)':'');
        return `@location(${a.loc}) ${flat} v${a.loc}: ${a.type},`;}).join('\n');
      const vs=device.createShaderModule({code:`${/enable\s+f16/.test(src)?'enable f16;':''}
        struct O{@builtin(position) p: vec4f,\n${fields}}
        @vertex fn v(@builtin(vertex_index) i:u32)->O{var o:O;o.p=vec4f(f32(i));return o;}`});
      let outs=located('x: '+e.ret.replace(/^@/,' @'));
      const direct=/@location\s*\(\s*(\d+)\s*\)\s*([\w<>\s,]+)$/.exec(e.ret);
      if(direct)outs=[{loc:+direct[1],type:direct[2].trim()}];
      else{const b=structBody(src,e.ret.replace(/\s/g,''));outs=b?located(b):[];}
      const targets=[];
      for(const o of outs){const b=base(o.type);if(!b)continue;
        const f={f32:['r8unorm','rg8unorm','rg8unorm','rgba8unorm'],f16:['r8unorm','rg8unorm','rg8unorm','rgba8unorm'],
          i32:['r32sint','rg32sint','rg32sint','rgba32sint'],u32:['r32uint','rg32uint','rg32uint','rgba32uint']}[b.k][b.n-1];
        targets[o.loc]={format:f};}
      for(let i=0;i<targets.length;i++)targets[i]??=null;
      const desc={layout:'auto',vertex:{module:vs,entryPoint:'v'},fragment:{module,entryPoint:e.name,targets}};
      if(!targets.some(t=>t))desc.depthStencil={format:'depth32float',depthWriteEnabled:true,depthCompare:'always'};
      r=await scoped(()=>device.createRenderPipeline(desc));
      if(r.validation&&!desc.depthStencil){
        desc.depthStencil={format:'depth32float',depthWriteEnabled:true,depthCompare:'always'};
        const again=await scoped(()=>device.createRenderPipeline(desc));
        if(!again.validation)r=again;}
    }
    out.stages.push({stage:e.stage,name:e.name,...r});
    if(r.lost){await fresh();module=device.createShaderModule({code});}
  }
  done();
})().catch(e=>{out.error=String(e?.stack??e).slice(0,400);done();});
