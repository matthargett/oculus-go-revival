// SPDX-License-Identifier: BSD-3-Clause
// Injected inside lod-observer.js in the hash-checked, two-eye benchmark only.
({mode,raw,observe,issue,summary,active,measuring})=>{
  const state={mode,features:[],enabled:false,attempts:0,samples:0,invalid:0,overlaps:0,missed:0};
  const times={};
  const record=(name,nanos)=>(times[name]??=[]).push(Number(nanos)/1e6);
  self.__xrGPU=()=>({...state,ms:Object.fromEntries(
      Object.entries(times).map(([name,values])=>[name,summary(values)]))});
  const replay=mode==='profile-resolve';
  const count=replay?8:6, size=count*8;
  const targets=new WeakMap(),replays=new WeakMap();
  let querySet,result,buffer,busy=false,frame=0;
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
      querySet=d.createQuerySet({type:'timestamp',count});
      result=d.createBuffer({size,usage:GPUBufferUsage.QUERY_RESOLVE|GPUBufferUsage.COPY_SRC});
      buffer=d.createBuffer({size,usage:GPUBufferUsage.MAP_READ|GPUBufferUsage.COPY_DST});
    }).catch(issue);
    return promise;
  });
  observe(self.GPUDevice?.prototype,'createTexture',(ctx,native,args)=>{
    const d=args[0];
    if(d.sampleCount===4) (state.msaa??={})[d.format]=d.usage;
    return native.apply(ctx,args);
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
      // discarded MSAA surfaces and do not attach a resolve destination.
      const copy=replays.get(ctx),d=copy?.descriptor,c=d?.colorAttachments[0];
      if(c?.loadOp!=='clear'||c.storeOp!=='discard'||d.depthStencilAttachment?.depthLoadOp!=='clear'||
         d.depthStencilAttachment.depthStoreOp!=='discard'||!copy.executeBundles){
        issue('Unrecognized replay configuration');
        return native.apply(ctx,args);
      }
      const pass=raw.begin.call(ctx,{...d,timestampWrites:writes(6),
          colorAttachments:[{...c,resolveTarget:undefined}]});
      if(copy.setViewport)pass.setViewport(...copy.setViewport);
      raw.bundles.apply(pass,copy.executeBundles);
      pass.end();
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
      if(replay){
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
