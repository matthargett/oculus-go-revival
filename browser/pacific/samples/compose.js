// SPDX-License-Identifier: BSD-3-Clause
// Opt-in compatibility experiment for four pinned samples only. One native
// projection. Never expose virtual layers as native compositor submissions.
(() => {
  const route=location.pathname.match(/^\/[a-f0-9-]{36}\/webgpu\/(quad|cylinder|equirect|cube)-layer\.html$/);
  if(self!==top||!route||location.origin!=='http://127.0.0.1:37919')return;
  const kind=route[1], Native=window.XRGPUBinding;
  const name='create'+kind[0].toUpperCase()+kind.slice(1)+'Layer';
  if(!Native||Native.prototype[name]||window.__pacificProjection)return;
  const info=window.__pacificProjection={kind,mode:'projection-compat',copies:0,submitted:0,validated:0,eyes:0,errors:[]};
  console.warn('Projection compatibility control enabled for '+kind+'. One native projection only.');
  function fail(e){
    const message=String(e?.message||e);
    if(info.errors.length<5)info.errors.push(message.slice(0,240));
    console.error('Projection compatibility: '+message);
  }
  const xyz={
    quad:`
      if (d.z >= -1e-6) {discard;}
      let t=-o.z/d.z;
      if (t <= 0.0) {discard;}
      let p=o+t*d;
      let uv=vec2f(0.5+p.x/c.extent.x,0.5-p.y/c.extent.y);`,
    cylinder:`
      let a=dot(d.xz,d.xz);
      let b=dot(o.xz,d.xz);
      let r=c.extent.z;
      let disc=b*b-a*(dot(o.xz,o.xz)-r*r);
      if (a < 1e-6 || disc<0.0) {discard;}
      let t=(-b+sqrt(disc))/a;
      if (t<=0.0) {discard;}
      let p=o+t*d;
      let uv=vec2f(0.5+atan2(p.x,-p.z)/c.extent.w,0.5-p.y/c.extent.y);`,
    equirect:`
      let b=dot(o,d);
      let r=c.extent.z;
      let disc=b*b-dot(o,o)+r*r;
      if (disc<0.0) {discard;}
      let t=-b+sqrt(disc);
      if (t<=0.0) {discard;}
      let p=normalize(o+t*d);
      let uv=vec2f(0.5+atan2(p.x,-p.z)/c.extent.w,
                   (c.extent.x-asin(clamp(p.y,-1.0,1.0)))/(c.extent.x-c.extent.y));`,
    cube:'let uv=d;'
  };
  const cube=kind==='cube';
  const code=`
    struct Camera { eye: mat4x4f, inv: mat4x4f, frustum: vec4f, extent: vec4f }
    @group(0) @binding(0) var<uniform> c: Camera;
    @group(0) @binding(1) var image: texture_${cube?'cube':'2d'}<f32>;
    @group(0) @binding(2) var filterImage: sampler;
    struct V { @builtin(position) pos: vec4f, @location(0) ndc: vec2f }
    @vertex fn vs(@builtin(vertex_index) i:u32)->V {
      let q=array<vec2f,3>(vec2f(-1,-1),vec2f(3,-1),vec2f(-1,3))[i];
      return V(vec4f(q,0,1),q);
    }
    @fragment fn fs(v:V)->@location(0) vec4f {
      let m=c.inv*c.eye;
      let o=m[3].xyz;
      let xy=(v.ndc+c.frustum.zw)/c.frustum.xy;
      let d=normalize((m*vec4f(xy,-1.0,0.0)).xyz);
      ${xyz[kind]}
      ${cube?'':'if (any(uv<vec2f(0))||any(uv>vec2f(1))) {discard;}'}
      let rgba=textureSampleLevel(image,filterImage,uv,0.0);
      return vec4f(rgba.rgb*rgba.a,rgba.a);
    }`;

  function install(binding,session,device){
    const queue=device.queue;
    const update=session.updateRenderState.bind(session);
    const raf=session.requestAnimationFrame.bind(session);
    const copy=queue.copyExternalImageToTexture.bind(queue);
    let layer,projection,custom,texture,pipeline,sampler,init;
    let count,depth,width,height,dirty=true,destroyed=false,waiting=false;
    const filled=new Set(),cameras=new Map();
    const unsupported=()=>{throw new DOMException('Outside static projection experiment','NotSupportedError');};
    const invalid=()=>{throw new DOMException('Inactive compatibility layer','InvalidStateError');};
    const fatal=e=>{fail(e);session.end().catch(()=>{});};
    device.addEventListener('uncapturederror',e=>fail(e.error));
    function destroy(){
      if(destroyed)return;
      destroyed=true;
      texture?.destroy();
      for(const camera of cameras.values())camera.buffer.destroy();
      if(custom)projection?.destroy();
      delete session.updateRenderState;
      delete session.requestAnimationFrame;
      delete queue.copyExternalImageToTexture;
    }
    session.addEventListener('end',destroy,{once:true});
    binding[name]=opts=>{
      if(layer||!opts.isStatic||!opts.space||!['mono','stereo','stereo-top-bottom'].includes(opts.layout))unsupported();
      if(cube&&(!opts.orientation||opts.orientation.w!==1))unsupported();
      init=opts;
      count=opts.layout==='mono'?1:2;
      depth=count*(cube?6:1);
      width=opts.viewPixelWidth;height=opts.viewPixelHeight;
      Object.assign(info,{width,height,depth,layout:opts.layout});
      texture=device.createTexture({size:[width,height,depth],format:opts.colorFormat,
        usage:opts.textureUsage|GPUTextureUsage.TEXTURE_BINDING});
      sampler=device.createSampler({minFilter:'linear',magFilter:'linear'});
      const module=device.createShaderModule({code});
      const under={srcFactor:'one-minus-dst-alpha',dstFactor:'one',operation:'add'};
      pipeline=device.createRenderPipeline({layout:'auto',vertex:{module,entryPoint:'vs'},
        fragment:{module,entryPoint:'fs',targets:[{format:opts.colorFormat,blend:{color:under,alpha:under}}]}});
      layer={destroy,forceMonoPresentation:false,get needsRedraw(){return dirty&&!destroyed;}};
      return layer;
    };
    binding.getSubImage=(target,frame,eye)=>{
      if(target!==layer||frame.session!==session||destroyed)invalid();
      if(count===1?eye!=='none':!['left','right'].includes(eye))unsupported();
      const baseArrayLayer=eye==='right'?(cube?6:1):0;
      return {viewport:{x:0,y:0,width,height},colorTexture:texture,
        getViewDescriptor:()=>({baseArrayLayer,arrayLayerCount:cube?6:1,dimension:cube?'cube':'2d'})};
    };
    queue.copyExternalImageToTexture=(source,dest,extent)=>{
      const result=copy(source,dest,extent);
      if(dest.texture===texture){
        const z=dest.origin.z;
        if(extent.width!==width||extent.height!==height||z<0||z>=depth)unsupported();
        filled.add(z);
        ++info.copies;
      }
      return result;
    };
    session.updateRenderState=state=>{
      const layers=state.layers;
      if(!layers?.includes(layer))return update(state);
      if(layers[0]!==layer||layers.length>2||projection)unsupported();
      custom=layers.length===1;
      projection=layers[1]||binding.createProjectionLayer({colorFormat:init.colorFormat});
      return update({...state,layers:[projection]});
    };
    function camera(view){
      const index=count===2&&view.eye==='right'&&!layer.forceMonoPresentation?1:0;
      const key=view.eye+index;
      if(cameras.has(key))return cameras.get(key);
      const buffer=device.createBuffer({size:160,usage:GPUBufferUsage.UNIFORM|GPUBufferUsage.COPY_DST});
      const image=texture.createView({dimension:cube?'cube':'2d',baseArrayLayer:index*(cube?6:1),arrayLayerCount:cube?6:1});
      const group=device.createBindGroup({layout:pipeline.getBindGroupLayout(0),
        entries:[{binding:0,resource:{buffer}},{binding:1,resource:image},{binding:2,resource:sampler}]});
      const data=new Float32Array(40);
      data.set(init.transform?.inverse.matrix||new XRRigidTransform().matrix,16);
      data.set([init.upperVerticalAngle??init.width??0,init.lowerVerticalAngle??init.height??
        (init.radius*init.centralAngle/init.aspectRatio||0),init.radius||0,init.centralHorizontalAngle||init.centralAngle||0],36);
      const result={buffer,group,data};
      cameras.set(key,result);
      return result;
    }
    function compose(frame){
      if(filled.size!==depth||destroyed||!projection)return false;
      const pose=frame.getViewerPose(init.space);
      if(!pose||pose.views.length!==2)return false;
      const encoder=device.createCommandEncoder();
      for(const view of pose.views){
        const {buffer,group,data}=camera(view);
        const p=view.projectionMatrix;
        data.set(view.transform.matrix);
        data.set([p[0],p[5],p[8],p[9]],32);
        queue.writeBuffer(buffer,0,data);
        const sub=binding.getViewSubImage(projection,view);
        const {x,y,width:w,height:h}=sub.viewport;
        const pass=encoder.beginRenderPass({colorAttachments:[{
          view:sub.colorTexture.createView(sub.getViewDescriptor()),loadOp:custom?'clear':'load',
          storeOp:'store',clearValue:[0,0,0,0]}]});
        pass.setViewport(x,y,w,h,0,1);pass.setScissorRect(x,y,w,h);
        pass.setPipeline(pipeline);pass.setBindGroup(0,group);pass.draw(3);pass.end();
      }
      queue.submit([encoder.finish()]);
      ++info.submitted;info.eyes+=2;
      return true;
    }
    session.requestAnimationFrame=cb=>raf(function(t,frame){
      if(destroyed)return;
      const check=dirty&&!waiting;
      if(check)device.pushErrorScope('validation');
      let submitted=false;
      try{cb.call(this,t,frame);submitted=compose(frame);}
      catch(e){fatal(e);}
      finally{
        if(check){
          waiting=true;
          Promise.all([device.popErrorScope(),queue.onSubmittedWorkDone()]).then(([error])=>{
            if(error)throw error;
            if(submitted&&!info.errors.length){dirty=false;++info.validated;}
          }).catch(fatal).finally(()=>{waiting=false;});
        }
      }
    });
    return binding;
  }
  window.XRGPUBinding=new Proxy(Native,{construct(Target,args){
    return install(Reflect.construct(Target,args),args[0],args[1]);
  }});
})();
