// SPDX-License-Identifier: BSD-3-Clause
// Measure grouped stereo rendering. Sample one row in each eye before
// returning from an immersive XR callback while the XR image is still valid.
(() => {
  if (self !== top || !self.__xrprobe) return;
  performance.setResourceTimingBufferSize(1024);
  const p=self.__xrprobe.packed={draws:0,frames:0,reads:[],errors:[]};
  const compact=typeof pacificCompactObserver!=='undefined'&&pacificCompactObserver;
  const clock=typeof pacificQueueTiming==='undefined'?null:pacificQueueTiming;
  if(clock)self.__xrQueueTiming=clock.report;
  const wrappers=compact?new WeakMap():null;
  const issue=e=>{ if(p.errors.length<5)p.errors.push(String(e).slice(0,220)); };
  const observe=(proto,name,fn)=>{
    const native=proto?.[name];
    if(typeof native==='function')proto[name]=function(...args){return fn(this,native,args);};
  };
  // OPTIONAL_MINUTE_SETUP
  // OPTIONAL_GPU_ORIGINALS
  // Timing uses the exact 5 s warmup and first 10 s workload recorded by
  // observe.js. No readback or queue wait occurs unless the page requests it.
  let submitted=0,resolved=0,peak=0,last=0,measure=false;
  const callbackTimes=[],recording=[],reuse=[],interval=[],queue=[];
  function summary(values){
    const n=values.length;
    if(!n)return {n};
    const sorted=[...values].sort((a,b)=>a-b);
    const at=p=>+sorted[Math.ceil(n*p)-1].toFixed(3);
    return {n,mean:+(values.reduce((a,b)=>a+b,0)/n).toFixed(3),
      p50:at(0.5),p95:at(0.95),p99:at(0.99),max:at(1)};
  }
  self.__xrTiming=()=>({
    submitted,resolved,peak,queueMs:summary(queue),callbackMs:summary(callbackTimes),
    recordMs:summary(recording),otherMs:summary(reuse),intervalMs:summary(interval),
  });
  observe(self.GPUQueue?.prototype,'onSubmittedWorkDone',(ctx,native,args)=>{
    const done=native.apply(ctx,args);
    if(now){
      const start=performance.now(),include=measure;
      const ticket=include&&clock?clock.promise(start,done):null;
      ++submitted;
      peak=Math.max(peak,submitted-resolved);
      done.then(()=>{
        ++resolved;
        if(include){
          const end=performance.now();
          queue.push(end-start);
          if(clock)clock.done(ticket,end);
        }
      },issue);
    }
    return done;
  });
  const readback=READ_BACK_TOKEN;
  const recorded=new WeakMap(), templates=new WeakMap();
  const empty=()=>({passes:0,dispatches:0,groups:0,draws:0,elements:0,submits:0,bundles:0,records:0,writes:0});
  let device,color,now,mask;
  p.totals=empty();p.both=0;
  const totals=p.totals;
  // Rotate two rows so a callback without draws never resets the last report.
  const keys=compact?Object.keys(totals):null;
  const first=compact?empty():null,second=compact?empty():null;
  const immersive=s=>s.mode==='immersive-vr';
  function count(cls,fn,key){
    observe(self[cls]?.prototype,fn,(ctx,native,args)=>{
      if(now)now[key]++;
      if(clock&&now&&measure&&fn==='submit'){
        clock.submit(performance.now());
        const value=native.apply(ctx,args);
        clock.returned(performance.now());
        return value;
      }
      return native.apply(ctx,args);
    });
  }
  count('GPUCommandEncoder','beginRenderPass','passes');
  count('GPUQueue','submit','submits');
  count('GPUQueue','writeBuffer','writes');
  observe(self.GPUComputePassEncoder?.prototype,'dispatchWorkgroups',(ctx,native,args)=>{
    if(now){
      ++now.dispatches;
      now.groups+=args[0]*(args[1]??1)*(args[2]??1);
    }
    return native.apply(ctx,args);
  });
  observe(self.XRGPUBinding?.prototype,'getViewSubImage',(ctx,native,args)=>{
    const sub=native.apply(ctx,args);
    color=sub.colorTexture;
    mask|=1<<sub.getViewDescriptor().baseArrayLayer;
    p.target??=[color.width,color.height,color.depthOrArrayLayers];
    p.format??=color.format;
    return sub;
  });
  for(const fn of ['draw','drawIndexed']){
    observe(self.GPURenderPassEncoder?.prototype,fn,(ctx,native,args)=>{
      if(now){now.draws++;now.elements+=args[0]*(args[1]??1);}
      return native.apply(ctx,args);
    });
    observe(self.GPURenderBundleEncoder?.prototype,fn,(ctx,native,args)=>{
      let r=recorded.get(ctx);
      if(!r)recorded.set(ctx,r={draws:0,elements:0});
      // OPTIONAL_GRID_DRAW
      ++r.draws;r.elements+=args[0]*(args[1]??1);
      return native.apply(ctx,args);
    });
  }
  observe(self.GPURenderBundleEncoder?.prototype,'finish',(ctx,native,args)=>{
    const bundle=native.apply(ctx,args);
    if(now)++now.records;
    templates.set(bundle,recorded.get(ctx));
    return bundle;
  });
  observe(self.GPURenderPassEncoder?.prototype,'executeBundles',(ctx,native,args)=>{
    if(now)for(const bundle of args[0]){
      const r=templates.get(bundle);
      ++now.bundles;
      // OPTIONAL_GRID_BUNDLE
      if(r){now.draws+=r.draws;now.elements+=r.elements;}
    }
    return native.apply(ctx,args);
  });
  observe(self.XRSession?.prototype,'requestAnimationFrame',(session,native,args)=>{
    if(session===self.__xrSession && typeof args[0]==='function'){
      if(clock)clock.request(performance.now());
      const callback=args[0];
      const cached=wrappers?.get(session);
      if(cached?.callback===callback)args[0]=cached.wrapper;
      else args[0]=function(...params){
        if(compact){
          now=p.last===first?second:first;
          for(let i=0;i<keys.length;i++)now[keys[i]]=0;
        }else{
          now=empty();
        }
        mask=0;
        const load=self.__xrprobe.sessions.find(immersive)?.firstLoad;
        measure=load?.start!==undefined&&load.fps===undefined;
        const start=performance.now();
        if(clock&&measure)clock.enter(start);
        // OPTIONAL_MINUTE_MARK
        if(measure&&last)interval.push(start-last);
        last=start;
        const result=callback.apply(this,params);
        // OPTIONAL_MINUTE_RETURN
        const ms=performance.now()-start, frame=now;
        now=null;
        if(frame.draws>0){
          if(measure){
            callbackTimes.push(ms);
            (frame.records?recording:reuse).push(ms);
          }
          p.frames++;p.draws+=frame.draws;
          if(mask===3)p.both++;
          p.firstDispatch??=frame.dispatches;
          p.firstWorkgroups??=frame.groups;
          p.first??=compact?{...frame}:frame;
          p.last=frame;
          for(const k of keys??Object.keys(frame))totals[k]+=frame[k];
          if(p.frames>10){
            p.callbackMs=(p.callbackMs||0)+ms;
            p.maxMs=Math.max(ms,p.maxMs||0);
          }
          if(readback && device && color && [7,14,20].includes(p.frames)){
            readGpu(p.frames,Math.floor(color.height*(p.frames===14?0.35:0.52))).catch(issue);
          }
        }
        return result;
      };
      if(wrappers&&cached?.callback!==callback)wrappers.set(session,{callback,wrapper:args[0]});
    }
    const id=native.apply(session,args);
    // OPTIONAL_MINUTE_REQUEST
    return id;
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
      for(let i=0;i<2;i++)encoder.copyTextureToBuffer(
        {texture:color,origin:[0,row,i]}, {buffer:buf,offset:i*w*4}, [w,1,1]);
      device.queue.submit([encoder.finish()]);
      await buf.mapAsync(GPUMapMode.READ);
      inspectRow(new Uint8Array(buf.getMappedRange()),w,h,row,frame,null);
      buf.unmap();
    } finally {buf.destroy();}
  }
  observe(self.GPUAdapter?.prototype,'requestDevice',(a,native,args)=>{
    const result=native.apply(a,args);
    result.then(d=>{device=d;d.addEventListener('uncapturederror',e=>issue(e.error.message))},issue);
    return result;
  });
  // OPTIONAL_GPU_OBSERVER
})();
