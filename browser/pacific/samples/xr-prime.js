// SPDX-License-Identifier: BSD-3-Clause
// Optional cold-start control for the pinned WebGPU benchmark only. Capture
// native requestAnimationFrame before observe.js and the timing observers.
(() => {
  if (self!==top || location.hostname!=='127.0.0.1' ||
      !location.pathname.endsWith('/webgpu/input-selection-benchmark.html')) return;
  const proto=self.XRSession?.prototype;
  const space=proto?.requestReferenceSpace, request=proto?.requestAnimationFrame;
  if (!space || !request) return;
  const stats=self.__xrPrime={requested:2, delivered:0, complete:false};
  proto.requestReferenceSpace=function(...args){
    const result=space.apply(this,args);
    // The page calls this just after installing its projection layer. Leave
    // inline sessions, other reference spaces and the actual app RAF alone.
    if(this!==self.__xrSession || args[0]!=='local-floor' || stats.started) return result;
    stats.started=true;
    return result.then(ref=>new Promise((resolve,reject)=>{
      const abort=()=>{
        stats.aborted=true;
        reject(new DOMException('Session ended before XR bootstrap','AbortError'));
      };
      const next=()=>{
        try {
          if(!request.call(this,step)) abort();
        } catch (error) {
          this.removeEventListener('end',abort);
          reject(error);
        }
      };
      const step=()=>{
        if(stats.aborted) return;
        if(++stats.delivered<stats.requested){ next(); return; }
        this.removeEventListener('end',abort);
        stats.complete=true;
        resolve(ref);
      };
      this.addEventListener('end',abort,{once:true});
      next();
    }));
  };
})();
