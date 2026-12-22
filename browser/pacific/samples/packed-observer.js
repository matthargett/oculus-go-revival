// SPDX-License-Identifier: BSD-3-Clause
// Observe the actual two-instance calls. Sample one row in each eye before
// returning from an immersive XR callback while the XR image is still valid.
(() => {
  if (self !== top || !self.__xrprobe) return;
  performance.setResourceTimingBufferSize(1024);
  const p=self.__xrprobe.packed={draws:0,frames:0,reads:[],errors:[]};
  const issue=e=>{ if(p.errors.length<5)p.errors.push(String(e).slice(0,220)); };
  const observe=(proto,name,fn)=>{
    const native=proto?.[name];
    if(typeof native==='function')proto[name]=function(...args){return fn(this,native,args);};
  };
  let gl, device, color, dispatches=0, groups=0;
  let copyMask=0;
  p.verifiedCopies=0;
  observe(self.GPUCommandEncoder?.prototype,'copyTextureToTexture',(ctx,native,args)=>{
    const [source,dest,size]=args;
    if(color&&dest.texture===color && source.texture.width===2*color.width &&
       size[0]===color.width && size[1]===color.height &&
       source.origin[0]===color.width*dest.origin[2] && dest.origin[2]<2){
      copyMask|=1<<dest.origin[2];
    }
    return native.apply(ctx,args);
  });
  observe(self.GPUComputePassEncoder?.prototype,'dispatchWorkgroups',(ctx,native,args)=>{
    ++dispatches;
    groups+=args[0] * (args[1]??1) * (args[2]??1);
    return native.apply(ctx,args);
  });
  observe(self.XRGPUBinding?.prototype,'getViewSubImage',(ctx,native,args)=>{
    const sub=native.apply(ctx,args);
    color=sub.colorTexture;
    p.target??=[color.width,color.height,color.depthOrArrayLayers];
    p.format??=color.format;
    return sub;
  });
  function inspectRow(data,w,h,row,frame,err) {
    let distinct=0,detail=[0,0],n=w*4;
    for(let i=0;i<n;i+=4) {
      if(data[i]!==data[n+i]||data[i+1]!==data[n+i+1]||data[i+2]!==data[n+i+2])++distinct;
      for (let j=0;j<2;j++) {
        const b=j*n;
        if(data[b+i]!==data[b]||data[b+i+1]!==data[b+1]||data[b+i+2]!==data[b+2])++detail[j];
      }
    }
    p.reads.push({frame,eyeSize:[w,h],row,distinct,detail,err});
  }
  async function readGpu(frame,row) {
    const {width:w,height:h}=color;
    const buf=device.createBuffer({size:w*8,usage:GPUBufferUsage.COPY_DST|GPUBufferUsage.MAP_READ});
    try {
      const encoder=device.createCommandEncoder();
      let staging;
      p.usage=color.usage;
      if(color.usage & GPUTextureUsage.COPY_SRC){
        p.readSource='XR slice copy';
        for(let i=0;i<2;i++)encoder.copyTextureToBuffer(
          {texture:color,origin:[0,row,i]}, {buffer:buf,offset:i*w*4}, [w,1,1]);
      }else if(color.usage & GPUTextureUsage.TEXTURE_BINDING){
        // The optional fork does not request COPY_SRC. Sample its XR slices
        // directly without changing the sample's requested texture usage.
        p.readSource='XR slice textureLoad';
        const shader=device.createShaderModule({code:`
          @group(0) @binding(0) var eyes: texture_2d_array<f32>;
          @group(0) @binding(1) var<storage,read_write> pixels: array<u32>;
          @compute @workgroup_size(64)
          fn readRow(@builtin(global_invocation_id) id:vec3u){
            let width=textureDimensions(eyes).x;
            if(id.x>=width){return;}
            let rgb=textureLoad(eyes,vec2i(i32(id.x),${row}),i32(id.y),0);
            pixels[id.x+id.y*width]=pack4x8unorm(rgb);
          }`});
        const pipe=device.createComputePipeline({layout:'auto',compute:{module:shader,entryPoint:'readRow'}});
        staging=device.createBuffer({size:w*8,usage:GPUBufferUsage.COPY_SRC|GPUBufferUsage.STORAGE});
        const bind=device.createBindGroup({layout:pipe.getBindGroupLayout(0),entries:[
          {binding:0,resource:color.createView({dimension:'2d-array',arrayLayerCount:2})},
          {binding:1,resource:{buffer:staging}}]});
        const pass=encoder.beginComputePass();
        pass.setPipeline(pipe);pass.setBindGroup(0,bind);pass.dispatchWorkgroups(Math.ceil(w/64),2);pass.end();
        encoder.copyBufferToBuffer(staging,0,buf,0,w*8);
      }else throw Error('XR color texture cannot be read back');
      device.queue.submit([encoder.finish()]);
      staging?.destroy();
      await buf.mapAsync(GPUMapMode.READ);
      inspectRow(new Uint8Array(buf.getMappedRange()),w,h,row,frame,null);
      buf.unmap();
    } finally {buf.destroy();}
  }
  // Associate the actual color image returned to the app with a two-view
  // framebuffer. Count draws only while that framebuffer is bound. Merely
  // listing an extension says nothing about the sample's rendering path.
  const tracked=new WeakSet(),colors=new WeakMap(),bindings=new WeakMap();
  const attachments=new WeakMap();
  let nativeLayer=null;
  p.nativeDraws=p.nativeFrames=0;
  function bind(ctx,target,fb){
    if(target===ctx.FRAMEBUFFER||target===ctx.DRAW_FRAMEBUFFER)bindings.set(ctx,fb);
  }
  const gl2=self.WebGL2RenderingContext?.prototype;
  observe(self.XRWebGLBinding?.prototype,'getViewSubImage',(ctx,native,args)=>{
    const sub=native.apply(ctx,args);
    if(sub.colorTexture)colors.set(sub.colorTexture,sub.viewport);
    return sub;
  });
  observe(gl2,'bindFramebuffer',(ctx,native,args)=>{
    const result=native.apply(ctx,args);
    bind(ctx,...args);
    return result;
  });
  observe(gl2,'getExtension',(ctx,native,args)=>{
    const ext=native.apply(ctx,args);
    if(ext&&!tracked.has(ext)&&/^(OCULUS_multiview|OVR_multiview2)$/i.test(args[0])){
      tracked.add(ext);
      for(const op of ['framebufferTextureMultiviewOVR','framebufferTextureMultisampleMultiviewOVR']){
        observe(ext,op,(object,call,params)=>{
          const result=call.apply(object,params);
          const [target,attachment,texture,level]=params;
          const fb=bindings.get(ctx);
          if(fb&&attachment===ctx.COLOR_ATTACHMENT0&&target!==ctx.READ_FRAMEBUFFER){
            attachments.delete(fb);
            if(level===0&&params.at(-2)===0&&params.at(-1)===2&&colors.has(texture)){
              attachments.set(fb,{texture,viewport:colors.get(texture),ctx});
            }
          }
          return result;
        });
      }
    }
    return ext;
  });
  for (const op of ['framebufferTexture2D','framebufferTextureLayer']){
    observe(gl2,op,(ctx,native,args)=>{
      if(args[0]!==ctx.READ_FRAMEBUFFER&&args[1]===ctx.COLOR_ATTACHMENT0)attachments.delete(bindings.get(ctx));
      return native.apply(ctx,args);
    });
  }
  for(const op of ['drawArrays','drawElements']){
    observe(gl2,op,(ctx,native,args)=>{
      const result=native.apply(ctx,args);
      const layer=attachments.get(bindings.get(ctx));
      if(self.__xrSession&&layer){
        ++p.draws;++p.nativeDraws;
        nativeLayer=layer;
      }
      return result;
    });
  }
  function readArray({ctx:g,texture,viewport},frame){
    const {width:w,height:h,x,y}=viewport;
    const row=Math.floor(h*(frame===14?0.35:0.52));
    const bytes=new Uint8Array(w*8);
    const save=g.getParameter(g.READ_FRAMEBUFFER_BINDING);
    const read=g.createFramebuffer();
    try{
      g.bindFramebuffer(g.READ_FRAMEBUFFER,read);
      for(let eye=0;eye<2;++eye){
        g.framebufferTextureLayer(g.READ_FRAMEBUFFER,g.COLOR_ATTACHMENT0,texture,0,eye);
        if(g.checkFramebufferStatus(g.READ_FRAMEBUFFER)!==g.FRAMEBUFFER_COMPLETE)
          throw Error('Incomplete multiview read framebuffer');
        g.readPixels(x,y+row,w,1,g.RGBA,g.UNSIGNED_BYTE,bytes.subarray(eye*w*4,(eye+1)*w*4));
      }
      p.readSource='XR multiview array layers';
      inspectRow(bytes,w,h,row,frame,g.getError());
    }finally{
      g.bindFramebuffer(g.READ_FRAMEBUFFER,save);
      g.deleteFramebuffer(read);
    }
  }
  for (const method of ['drawElementsInstanced','drawArraysInstanced']) {
    observe(self.WebGL2RenderingContext?.prototype,method,(ctx,native,args)=>{
      if(args.at(-1)===2 && self.__xrSession){gl=ctx;++p.draws;}
      return native.apply(ctx,args);
    });
  }
  for (const method of ['drawIndexed','draw']) {
    observe(self.GPURenderPassEncoder?.prototype,method,(ctx,native,args)=>{
      if(args[1]===2 && self.__xrSession)++p.draws;
      return native.apply(ctx,args);
    });
  }
  observe(self.XRSession?.prototype,'requestAnimationFrame',(session,native,args)=>{
    if(session===self.__xrSession && typeof args[0]==='function'){
      const callback=args[0];
      args[0]=function(...params){
        const before=p.draws;
        nativeLayer=null;
        dispatches=groups=copyMask=0;
        const result=callback.apply(this,params);
        if(copyMask===3)++p.verifiedCopies;
        if(dispatches>0){
          p.firstDispatch??=dispatches;
          p.firstWorkgroups??=groups;
        }
        if(p.draws>before) {
          ++p.frames;
          if(nativeLayer){
            ++p.nativeFrames;
            if([7,14,20].includes(p.frames))try {readArray(nativeLayer,p.frames);} catch(e){issue(e);}
          }else if(gl && [7,14,60].includes(p.frames)){
            try {
              const [x,y,w,h]=gl.getParameter(gl.VIEWPORT);
              const data=new Uint8Array(w*4);
              const row=Math.floor(h*(p.frames===14 ? 0.35 : 0.52));
              gl.readPixels(x,y+row,w,1,gl.RGBA,gl.UNSIGNED_BYTE,data);
              inspectRow(data,w/2,h,row,p.frames,gl.getError());
            } catch (e) {issue(e);}
          } else if(device && color && [7,14,20].includes(p.frames)){
            readGpu(p.frames,Math.floor(color.height*(p.frames===14 ? 0.35 : 0.52))).catch(issue);
          }
        }
        return result;
      };
    }
    return native.apply(session,args);
  });
  observe(self.GPUAdapter?.prototype,'requestDevice',(a,native,args)=>{
    const result=native.apply(a,args);
    result.then(d=>{device=d;d.addEventListener('uncapturederror',e=>issue(e.error.message))},issue);
    return result;
  });
})();
