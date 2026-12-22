// SPDX-License-Identifier: BSD-3-Clause
// Diagnostic only. Keep feature, shader, pass and pixel successes distinct.
(async () => {
  const result = {passes:{},shader:{}};
  if(!navigator.gpu)return {gpuError:'No WebGPU'};
  const adapter=await navigator.gpu.requestAdapter({xrCompatible:true});
  if(!adapter)return {gpuError:'No XR adapter'};
  result.features=[...adapter.features].sort();
  result.language=[...navigator.gpu.wgslLanguageFeatures||[]].sort();
  result.maxViewInstanceCount=adapter.limits.maxViewInstanceCount??null;
  const names={'view-instancing':'view_instancing',
    'chromium-experimental-multiview':'chromium_experimental_multiview'};
  const chosen=Object.keys(names).find(name=>adapter.features.has(name));
  const array=['multisampled-array-textures','chromium-experimental-multisampled-array-textures']
    .find(name=>adapter.features.has(name));
  const requiredFeatures=[chosen,array].filter(Boolean);
  const requiredLimits=chosen&&result.maxViewInstanceCount>=2?{maxViewInstanceCount:2}:{};
  const d=await adapter.requestDevice({requiredFeatures,requiredLimits});
  const format='rgba8unorm';
  async function scoped(body) {
    d.pushErrorScope('validation');
    let res;
    try { res=await body(); }
    catch(e){res={exception:String(e).slice(0,220)};}
    const error=await d.popErrorScope();
    if(error)res.error=error.message.slice(0,320);
    return res;
  }
  try {
    const modules={};
    for(const [key,enable] of Object.entries({ordinary:'',...names})){
      const code=`${enable?'enable '+enable+';':''}
struct Out { @builtin(position) p:vec4f, @location(0) c:vec4f }
@vertex fn v(@builtin(vertex_index) i:u32${enable?', @builtin(view_index) eye:u32':''})->Out {
 let p=array(vec2f(-1,-1),vec2f(3,-1),vec2f(-1,3));
 return Out(vec4f(p[i],0,1),select(vec4f(1,0,0,1),vec4f(0,1,0,1),${enable?'eye==1u':'false'}));
}
@fragment fn f(it:Out)->@location(0) vec4f{return it.c;}`;
      result.shader[key]=await scoped(async()=>{
        const module=d.createShaderModule({code});
        const info=await module.getCompilationInfo();
        const errors=info.messages.filter(x=>x.type==='error');
        if(!errors.length)modules[key]=module;
        return {errors:errors.length,first:errors[0]?.message.slice(0,180)};
      });
    }

    async function draw(views,samples) {
      let reads=0,buffer,target,color;
      const module=modules[views===2&&chosen?chosen:'ordinary'];
      try {
        const state=await scoped(()=>{
          const size=[4,4,views], usage=GPUTextureUsage.RENDER_ATTACHMENT;
          target=d.createTexture({size,format,usage:usage|GPUTextureUsage.COPY_SRC});
          if(samples>1)color=d.createTexture({size,format,sampleCount:samples,usage});
          const view=t=>t.createView({dimension:views>1?'2d-array':'2d'});
          const enc=d.createCommandEncoder();
          const pass=enc.beginRenderPass({
            get viewCount(){++reads;return views;},
            colorAttachments:[{view:view(color||target),loadOp:'clear',clearValue:[0,0,0,1],
              storeOp:color?'discard':'store',resolveTarget:color?view(target):undefined}]
          });
          pass.setPipeline(d.createRenderPipeline({layout:'auto',viewCount:views,vertex:{module,entryPoint:'v'},
            fragment:{module,entryPoint:'f',targets:[{format}]},multisample:{count:samples}}));
          pass.draw(3);
          pass.end();
          buffer=d.createBuffer({size:1024*views,usage:GPUBufferUsage.COPY_DST|GPUBufferUsage.MAP_READ});
          enc.copyTextureToBuffer({texture:target},{buffer,bytesPerRow:256,rowsPerImage:4},size);
          d.queue.submit([enc.finish()]);
          return {};
        });
        state.viewCountReads=reads;
        if(!state.error&&!state.exception){
          await buffer.mapAsync(GPUMapMode.READ);
          const pixels=new Uint8Array(buffer.getMappedRange());
          state.eyes=Array.from({length:views},(_,eye)=>[...pixels.slice(eye*1024+520,eye*1024+524)]);
          const want=views===1?'255,0,0,255':'255,0,0,255,0,255,0,255';
          state.passed=(views===1||!!(chosen&&reads&&modules[chosen]))&&state.eyes.join()===want;
        }
        return state;
      } finally {buffer?.destroy();target?.destroy();color?.destroy();}
    }
    if(modules.ordinary)for(const views of [1,2])for(const samples of [1,4]){
      result.passes[views+'view'+samples+'x']=await draw(views,samples);
    }
    return result;
  } finally {d.destroy();}
})()
