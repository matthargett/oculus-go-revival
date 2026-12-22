// SPDX-License-Identifier: BSD-3-Clause
// Injected inside lod-observer.js in the hash-checked, two-eye benchmark only.
({mode,raw,observe,issue,summary,active,measuring})=>{
  const state={mode,features:[],enabled:false,attempts:0,samples:0,invalid:0,overlaps:0,missed:0};
  const times={};
  const record=(name,nanos)=>(times[name]??=[]).push(Number(nanos)/1e6);
  self.__xrGPU=()=>({...state,ms:Object.fromEntries(
      Object.entries(times).map(([name,values])=>[name,summary(values)]))});
  const layers=mode==='profile-layers';
  const replay=mode.endsWith('-resolve')||layers;
  const count=layers?14:replay?8:6, size=count*8;
  const targets=new WeakMap(),replays=new WeakMap();
  let querySet,result,buffer,busy=false,frame=0;
  let device,color,views,probe,reverse;
  function scratch(){
    if(views)return views;
    if(!color||color.width!==1280||color.height!==1440)throw Error('Unexpected MSAA texture');
    const texture=device.createTexture({
      size:[color.width,color.height,2],format:color.format,
      usage:GPUTextureUsage.RENDER_ATTACHMENT|GPUTextureUsage.COPY_SRC,
    });
    probe=device.createBuffer({size:4,usage:GPUBufferUsage.COPY_DST});
    views=[0,1].map(i=>({texture,view:texture.createView({
      dimension:'2d',baseArrayLayer:i,arrayLayerCount:1})}));
    return views;
  }
  const pending=new WeakMap(),finished=new WeakSet();
  observe(self.GPUAdapter?.prototype,'requestDevice',(adapter,native,args)=>{
    state.features=[...adapter.features].sort();
    if(adapter.features.has('timestamp-query')){
      const d=args[0]||{};
      args[0]={...d,requiredFeatures:[...new Set([...(d.requiredFeatures||[]),'timestamp-query'])]};
    }
    const promise=native.apply(adapter,args);
    promise.then(d=>{
      state.enabled=d.features.has('timestamp-query');
      progress({mode,enabled:state.enabled});
      if(!state.enabled)return;
      if(layers)device=d;
      querySet=d.createQuerySet({type:'timestamp',count});
      result=d.createBuffer({size,usage:GPUBufferUsage.QUERY_RESOLVE|GPUBufferUsage.COPY_SRC});
      buffer=d.createBuffer({size,usage:GPUBufferUsage.MAP_READ|GPUBufferUsage.COPY_DST});
    }).catch(issue);
    return promise;
  });
  observe(self.GPUDevice?.prototype,'createTexture',(ctx,native,args)=>{
    const d=args[0];
    if(d.sampleCount===4) (state.msaa??={})[d.format]=d.usage;
    const texture=native.apply(ctx,args);
    if(layers&&d.sampleCount===4&&/^(rgba|bgra)8unorm(-srgb)?$/.test(d.format))color=texture;
    return texture;
  });
  const progress=data=>console.log('XRWEB GPU '+JSON.stringify(data));
  const writes=index=>({querySet,beginningOfPassWriteIndex:index,endOfPassWriteIndex:index+1});
  observe(self.GPUCommandEncoder?.prototype,'beginComputePass',(ctx,native,args)=>{
    if(active()&&measuring()&&state.enabled&&frame++%8===0){
      if(busy)++state.missed;
      else if(!args[0]?.timestampWrites){
        ++state.attempts;
        pending.set(ctx,0);
        args[0]={...args[0],timestampWrites:writes(0)};
      }
    }
    return native.apply(ctx,args);
  });
  observe(self.GPUCommandEncoder?.prototype,'beginRenderPass',(ctx,native,args)=>{
    const d=args[0],c=d.colorAttachments[0];
    if(active()&&c?.resolveTarget){
      state.resolvePasses=(state.resolvePasses||0)+1;
      state.store=[c.storeOp,d.depthStencilAttachment?.depthStoreOp];
      const eye=pending.get(ctx);
      if(eye<2&&!d.timestampWrites){
        pending.set(ctx,eye+1);
        args[0]={...d,timestampWrites:writes(2+2*eye)};
      }
    }
    const encoder=native.apply(ctx,args);
    if(replay&&pending.get(ctx)===2&&args[0].timestampWrites?.beginningOfPassWriteIndex===4){
      const copy={descriptor:d};
      targets.set(encoder,copy);
      replays.set(ctx,copy);
    }
    return encoder;
  });
  if(replay){
    for(const method of ['setViewport','executeBundles']){
      observe(self.GPURenderPassEncoder.prototype,method,(ctx,native,args)=>{
        const copy=targets.get(ctx);
        if(copy)copy[method]=args;
        return native.apply(ctx,args);
      });
    }
  }
  observe(self.GPUCommandEncoder?.prototype,'finish',(ctx,native,args)=>{
    if(pending.get(ctx)!==2)return native.apply(ctx,args);
    if(replay){
      // Keep the real image. Repeat only the right-eye bundle on its
      // discarded MSAA surfaces. Never target either live XR layer.
      const copy=replays.get(ctx),d=copy?.descriptor,c=d?.colorAttachments[0];
      if(c?.loadOp!=='clear'||c.storeOp!=='discard'||d.depthStencilAttachment?.depthLoadOp!=='clear'||
         d.depthStencilAttachment.depthStoreOp!=='discard'||!copy.executeBundles){
        issue('Unrecognized replay configuration');
        return native.apply(ctx,args);
      }
      const render=(index,resolveTarget)=>{
        const pass=raw.begin.call(ctx,{...d,timestampWrites:writes(index),
            colorAttachments:[{...c,resolveTarget}]});
        if(copy.setViewport)pass.setViewport(...copy.setViewport);
        raw.bundles.apply(pass,copy.executeBundles);
        pass.end();
      };
      if(layers){
        const dest=scratch();
        reverse=!!(state.samples%2);
        for(const i of [0,1]){
          const layer=reverse?1-i:i, index=6+i*4;
          render(index,dest[layer].view);
          // Consume one pixel after the resolve, then bracket a marker
          // pass. The marker includes copy and synchronization overhead.
          ctx.copyTextureToBuffer({texture:dest[layer].texture,origin:[0,0,layer]},
              {buffer:probe},[1,1,1]);
          raw.compute.call(ctx,{timestampWrites:writes(index+2)}).end();
        }
      }else render(6);
    }
    ctx.resolveQuerySet(querySet,0,count,result,0);
    ctx.copyBufferToBuffer(result,0,buffer,0,size);
    const command=native.apply(ctx,args);
    finished.add(command);busy=true;
    return command;
  });
  async function read(){
    try{
      await buffer.mapAsync(GPUMapMode.READ);
      const v=new BigUint64Array(buffer.getMappedRange());
      if(v.length!==count||v[5]<v[0]||v.some((n,i)=>!n||i%2===1&&n<v[i-1])){
        if(++state.invalid===1)progress({invalid:true,mode});
        return;
      }
      if(v[2]<v[1]||v[4]<v[3])++state.overlaps;
      ++state.samples;
      if(layers){
        const [a,b]=reverse?[10,6]:[6,10];
        const elapsed=i=>v[i+1]-v[i], total=i=>v[i+3]-v[i];
        record('layer0Draw',elapsed(a));record('layer1Draw',elapsed(b));
        record('layer0ToMarker',total(a));record('layer1ToMarker',total(b));
        record('pairedLayerDelta',elapsed(b)-elapsed(a));
        record('pairedLayerWithMarkerDelta',total(b)-total(a));
        record(reverse?'layer1FirstDelta':'layer0FirstDelta',total(b)-total(a));
        record('rightEndToReplayBegin',v[6]-v[5]);
      }else if(replay){
        record('rightEndToReplayBegin',v[6]-v[5]);
        record('rightWithoutResolve',v[7]-v[6]);
        record('pairedResolveDelta',(v[5]-v[4])-(v[7]-v[6]));
      }
      record('ripple',v[1]-v[0]);record('leftResolveAndDraw',v[3]-v[2]);
      record('rightResolveAndDraw',v[5]-v[4]);record('bothEyes',v[3]-v[2]+v[5]-v[4]);
      record('interPass',v[2]-v[1]+v[4]-v[3]);record('firstToLast',v[5]-v[0]);
      if(state.samples===1||state.samples%4===0)progress({mode,n:state.samples,
        p50:Object.fromEntries(Object.entries(times).map(([name,values])=>[name,summary(values).p50]))});
    }finally{
      if(buffer.mapState==='mapped')buffer.unmap();
      busy=false;
    }
  }
  observe(self.GPUQueue?.prototype,'submit',(ctx,native,args)=>{
    const value=native.apply(ctx,args);
    if(busy&&Array.isArray(args[0])&&args[0].some(b=>finished.has(b)))read().catch(issue);
    return value;
  });
}
