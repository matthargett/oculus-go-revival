// SPDX-License-Identifier: BSD-3-Clause
// Observe the existing bounded queue, without scheduling any frames or work.
({mode,observe,issue,summary,active,measuring})=>{
  const state={mode,enabled:false,attempts:0,samples:0,invalid:0,overlaps:0,
    resolvePasses:0,directPasses:0,blocks:0};
  const rows=[],waiting=[],pending=new WeakMap(),finished=new WeakMap();
  const stride=6,capacity=16;
  let device,block,current,serial=0;
  const progress=x=>console.log('XRWEB GPU '+JSON.stringify(x));
  observe(self.GPUAdapter?.prototype,'requestDevice',(ctx,native,args)=>{
    const descriptor=args[0]||{};
    state.features=[...ctx.features].sort();
    if(ctx.features.has('timestamp-query')){
      args[0]={...descriptor,requiredFeatures:[...new Set([...(descriptor.requiredFeatures||[]),'timestamp-query'])]};
    }
    const promise=native.apply(ctx,args);
    promise.then(d=>{
      device=d;
      state.enabled=d.features.has('timestamp-query');
      progress({mode,enabled:state.enabled});
    }).catch(issue);
    return promise;
  });
  observe(self.XRSession?.prototype,'requestAnimationFrame',(session,native,args)=>{
    const cb=args[0];
    if(session===self.__xrSession&&typeof cb==='function'){
      const request=performance.now();
      args[0]=function(stamp,frame){
        const start=performance.now();
        const load=self.__xrprobe.sessions.find(s=>s.mode==='immersive-vr')?.firstLoad;
        const last=load?.start!==undefined&&stamp-load.start>=10000;
        const entry={id:++serial,request,start,stamp,last};
        current=entry;
        try{return cb.call(this,stamp,frame);}
        finally{entry.end=performance.now();current=null;}
      };
    }
    return native.apply(session,args);
  });
  function writes(job,index){
    const i=job.base+index;
    return {querySet:job.block.query,beginningOfPassWriteIndex:i,endOfPassWriteIndex:i+1};
  }
  observe(self.GPUCommandEncoder?.prototype,'beginComputePass',(ctx,native,args)=>{
    if(active()&&measuring()&&state.enabled&&current){
      ++state.attempts;
      if(args[0]?.timestampWrites||current.started||rows.length>=1024){
        ++state.invalid;
      }else{
        if(!block)block={query:device.createQuerySet({type:'timestamp',count:stride*capacity}),rows:[]};
        const job={block,base:block.rows.length*stride,eyes:0,row:current};
        current.started=true;
        block.rows.push(current);rows.push(current);
        pending.set(ctx,job);
        args[0]={...args[0],timestampWrites:writes(job,0)};
      }
    }
    return native.apply(ctx,args);
  });
  observe(self.GPUCommandEncoder?.prototype,'beginRenderPass',(ctx,native,args)=>{
    if(active()){
      const color=args[0]?.colorAttachments?.[0];
      if(color?.resolveTarget)++state.resolvePasses;
      else if(color?.view&&color.storeOp==='store'&&color.loadOp==='clear'&&
              args[0].depthStencilAttachment?.depthStoreOp==='discard')++state.directPasses;
      else ++state.invalid;
      const job=pending.get(ctx);
      if(job){
        if(job.eyes>=2||args[0].timestampWrites)++state.invalid;
        else args[0]={...args[0],timestampWrites:writes(job,2+2*job.eyes++)};
      }
    }
    return native.apply(ctx,args);
  });
  observe(self.GPUCommandEncoder?.prototype,'finish',(ctx,native,args)=>{
    const job=pending.get(ctx);
    if(!job)return native.apply(ctx,args);
    const batch=job.block;
    if(job.eyes!==2||batch!==block)++state.invalid;
    if(batch.rows.length===capacity||job.row.last){
      // Resolve whole blocks, including the partial tail. One query set per
      // block avoids reading an index overwritten by a later submission.
      const count=stride*batch.rows.length,size=count*8;
      batch.result=device.createBuffer({size,usage:GPUBufferUsage.QUERY_RESOLVE|GPUBufferUsage.COPY_SRC});
      batch.buffer=device.createBuffer({size,usage:GPUBufferUsage.MAP_READ|GPUBufferUsage.COPY_DST});
      ctx.resolveQuerySet(batch.query,0,count,batch.result,0);
      ctx.copyBufferToBuffer(batch.result,0,batch.buffer,0,size);
      job.flush=true;
      block=null;
    }
    const command=native.apply(ctx,args);
    finished.set(command,job);
    return command;
  });
  async function read(batch){
    try{
      await batch.buffer.mapAsync(GPUMapMode.READ);
      const data=new BigUint64Array(batch.buffer.getMappedRange());
      for(let i=0;i<batch.rows.length;++i){
        const v=data.slice(i*stride,(i+1)*stride);
        if(v.length!==stride||v[5]<v[0]||v.some((t,k)=>!t||k%2===1&&t<v[k-1])){
          ++state.invalid;continue;
        }
        if(v[2]<v[1]||v[4]<v[3])++state.overlaps;
        batch.rows[i].v=v;
        ++state.samples;
      }
      if(++state.blocks===1||state.blocks%5===0)progress({mode,samples:state.samples,invalid:state.invalid});
    }finally{
      if(batch.buffer.mapState==='mapped')batch.buffer.unmap();
      batch.query.destroy();batch.result.destroy();batch.buffer.destroy();
    }
  }
  observe(self.GPUQueue?.prototype,'submit',(ctx,native,args)=>{
    const job=finished.get(args[0]?.[0]);
    if(job)job.row.submit=performance.now();
    const value=native.apply(ctx,args);
    if(job){
      job.row.returned=performance.now();
      if(job.flush)waiting.push(read(job.block).catch(issue));
    }
    return value;
  });
  observe(self.GPUQueue?.prototype,'onSubmittedWorkDone',(ctx,native,args)=>{
    const done=native.apply(ctx,args),row=current;
    if(row?.returned!==undefined){
      row.promise=performance.now();
      waiting.push(done.then(()=>{row.done=performance.now();},issue));
    }
    return done;
  });
  self.__xrGPU=async()=>{
    await Promise.all(waiting);
    const times={},trace=[];
    const add=(k,v)=>(times[k]??=[]).push(v);
    const ms=n=>Number(n)/1e6;
    let prev,epoch,backwards=0;
    for(const r of rows){
      if(!r.v||r.done===undefined)continue;
      const v=r.v;
      epoch??=v[0];
      add('ripple',ms(v[1]-v[0]));
      add(state.directPasses?'leftDraw':'leftResolveAndDraw',ms(v[3]-v[2]));
      add(state.directPasses?'rightDraw':'rightResolveAndDraw',ms(v[5]-v[4]));
      add('interPass',ms(v[2]-v[1]+v[4]-v[3]));
      add('firstToLast',ms(v[5]-v[0]));
      add('submitToDoneJS',r.done-r.submit);
      add('callbackToSubmitJS',r.submit-r.start);
      add('submitCallJS',r.returned-r.submit);
      add('requestToCallbackJS',r.start-r.request);
      if(prev&&prev.id+1===r.id){
        const gap=ms(v[0]-prev.v[5]);
        if(gap<0)++backwards;
        add('rightEndToNextRipple',gap);
        add('gpuStartInterval',ms(v[0]-prev.v[0]));
        add('submitIntervalJS',r.submit-prev.submit);
        add('submitToNextRequestJS',r.request-prev.submit);
        add('afterPromiseToNextRequestJS',r.request-prev.promise);
      }
      // Keep GPU timestamps relative to the first query, JS on performance.now().
      // Their epochs need not match. Negative gaps are never silently clamped.
      trace.push([r.id,r.request,r.start,r.submit,r.returned,r.promise,r.done,
        ...Array.from(v,t=>ms(t-epoch))]);
      prev=r;
    }
    return {...state,backwards,trace,ms:Object.fromEntries(
      Object.entries(times).map(([k,values])=>[k,summary(values)]))};
  };
}
