// SPDX-License-Identifier: BSD-3-Clause
// Optional CDP observer installed before page scripts in the default world.
// No fake XR APIs, inputs, timings, callbacks or permission responses.
(() => {
  if (self !== top || self.__xrprobe || location.hostname !== '127.0.0.1') return;
  const state = self.__xrprobe = {sessions: [], errors: [], layers: [], activations: 0};
  const desc = e => String(e?.name ? e.name + ': ' + e.message : e).slice(0, 280);
  const report = e => { if (state.errors.length < 10) state.errors.push(desc(e)); };
  addEventListener('error', e => report(e.error || e.message || e.target?.src), true);
  addEventListener('unhandledrejection', e => report(e.reason));
  addEventListener('click', e => {if (e.isTrusted) ++state.activations;}, true);
  // Keep object references outside the JSON report.
  const sessions = new WeakMap(), frames = new WeakSet();
  const compact = typeof pacificCompactObserver !== 'undefined' && pacificCompactObserver;
  const wrappers = compact ? new WeakMap() : null;
  function observe(proto, name, fn) {
    const native = proto?.[name];
    if (typeof native !== 'function') return;
    proto[name] = function(...args) { return fn(this, native, args); };
  }
  observe(self.XRSystem?.prototype, 'requestSession', (system, native, args) => {
    const record = {mode:args[0], required:args[1]?.requiredFeatures, status:'requested',
                    callbacks:0, completed:0, stereo:0, select:0, inputs:0, maxLayers:0};
    state.sessions.push(record);
    let promise;
    try { promise = native.apply(system,args); }
    catch (err) { record.error = desc(err); record.status = 'rejected'; throw err; }
    promise.then(session => {
      sessions.set(session, record);
      if (args[0]==='immersive-vr') self.__xrSession=session;
      record.status='started';
      record.features=Array.from(session.enabledFeatures || []);
      session.addEventListener('select', () => ++record.select);
      session.addEventListener('end', () => {
        record.status='ended';
        if (self.__xrSession === session) self.__xrSession=null;
      });
    }, e => {record.status='rejected';record.error=desc(e);});
    return promise;
  });
  observe(self.XRSession?.prototype,'requestAnimationFrame',(session,native,args)=>{
    const cb=args[0], s=sessions.get(session);
    if (s && typeof cb==='function') {
      const cached=wrappers?.get(session);
      if(cached?.cb===cb)args[0]=cached.wrapper;
      else args[0]=function(timestamp,frame) {
        ++s.callbacks;
        s.inputs=Math.max(s.inputs, session.inputSources.length);
        const layers=session.renderState.layers;
        s.maxLayers=Math.max(s.maxLayers,layers?.length || 0);
        if (!s.first) s.first=timestamp;
        s.last=timestamp;
        const result=cb.call(this,timestamp,frame);
        ++s.completed;
        // Mirror the pinned benchmarks' first load only. Its result
        // string omits measured fps on failure. Do not change the sample.
        if(s.mode==='immersive-vr' && (location.pathname?.endsWith('/webgpu/input-selection-benchmark.html') ||
            location.pathname?.endsWith('/layers-samples/input-selection-spacewarp.html'))){
          const w=s.firstLoad??={warmup:timestamp,frames:0};
          if(w.start===undefined){
            if(timestamp-w.warmup>=5000)w.start=timestamp;
          }else if(w.fps===undefined){
            ++w.frames;
            const elapsed=timestamp-w.start;
            if(elapsed>=10000){w.ms=elapsed;w.fps=w.frames*1000/elapsed;}
          }
        }
        return result;
      };
      if(wrappers&&cached?.cb!==cb)wrappers.set(session,{cb,wrapper:args[0]});
    }
    return native.apply(session,args);
  });
  observe(self.XRFrame?.prototype,'getViewerPose',(frame,native,args)=>{
    const pose=native.apply(frame,args), s=sessions.get(frame.session);
    if (s && pose && !frames.has(frame)) {
      frames.add(frame);
      if (pose.views.length===2 && pose.views[0].eye==='left' && pose.views[1].eye==='right') ++s.stereo;
    }
    return pose;
  });
  for (const cls of ['XRWebGLBinding','XRGPUBinding','XRMediaBinding']) {
    for (const name of ['createProjectionLayer','createQuadLayer','createCylinderLayer',
                        'createEquirectLayer','createCubeLayer']) {
      observe(self[cls]?.prototype,name,(binding,native,args)=>{
        const key=cls+'.'+name;
        try {
          const obj=native.apply(binding,args);
          if (state.layers.length<30) state.layers.push(key);
          return obj;
        } catch (e) {report(key+' '+desc(e));throw e;}
      });
    }
  }
})();
