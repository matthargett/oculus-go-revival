// SPDX-License-Identifier: BSD-3-Clause
// Observe the actual source supplied to a media layer or video upload.
// Preserve native calls and leave page state, input and UI alone.
(() => {
  if(self!==top||location.origin!=='http://127.0.0.1:37919'||
     !/\/(webgpu|layers-samples)\/(media-layer-sample|eqrt-video)\.html$/.test(location.pathname))return;
  let video,initial,uploads=0,initialFrames,first;
  function watch(proto,name,index){
    const fn=proto?.[name];
    if(typeof fn!=='function')return;
    proto[name]=function(...args){
      const obj=fn.apply(this,args);
      const source=index===null?this:args.at(index);
      if(source instanceof HTMLVideoElement){
        if(!video){
          video=source;
          initial=video.currentTime;
          initialFrames=video.getVideoPlaybackQuality?.()?.totalVideoFrames;
          first=performance.now();
        }
        if(video===source&&index!==null)++uploads;
      }
      return obj;
    };
  }
  watch(self.HTMLMediaElement?.prototype,'play',null);
  watch(self.XRMediaBinding?.prototype,'createEquirectLayer',0);
  watch(self.WebGL2RenderingContext?.prototype,'texSubImage2D',-1);
  self.__xrVideoStats=()=>{
    if(!video)return null;
    const quality=video.getVideoPlaybackQuality?.();
    return {width:video.videoWidth,height:video.videoHeight,duration:video.duration,
      initial,current:video.currentTime,elapsed:performance.now()-first,uploads,readyState:video.readyState,
      network:video.networkState,paused:video.paused,initialFrames,frames:quality?.totalVideoFrames,dropped:quality?.droppedVideoFrames,
      decoded:video.webkitDecodedFrameCount,error:video.error?.code};
  };
})();
