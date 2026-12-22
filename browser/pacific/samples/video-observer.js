// SPDX-License-Identifier: BSD-3-Clause
// Observe the actual source supplied to a media layer or video upload.
// Preserve native calls and leave page state, input and UI alone.
(() => {
  if(self!==top||location.origin!=='http://127.0.0.1:37919'||
     !/\/(webgpu|layers-samples)\/(media-layer-sample|eqrt-video)\.html$/.test(location.pathname))return;
  let video,initial,uploads=0,initialFrames,first,layer;
  let playingMs,firstPresentedMs,lastPTS,lastPresented,callbacks=0,decodeTotal=0,decodeSamples=0;
  const active=()=>!!layer&&!!self.__xrSession?.renderState?.layers?.includes(layer.obj);
  function frame(now,meta) {
    firstPresentedMs??=meta.presentationTime-first;
    lastPTS=meta.mediaTime;
    lastPresented=meta.presentedFrames;
    callbacks++;
    if(active()&&meta.presentationTime>=layer.start&&meta.presentedFrames>layer.index){
      // Count observed callbacks only. Gaps may include inline video frames.
      layer.index=meta.presentedFrames;
      ++layer.presented;
      layer.firstMs??=meta.presentationTime-layer.start;
    }
    if(meta.processingDuration>0){
      decodeTotal+=meta.processingDuration*1000;
      decodeSamples++;
    }
    video.requestVideoFrameCallback(frame);
  }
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
          video.addEventListener('playing',()=>{playingMs=performance.now()-first;},{once:true});
          video.requestVideoFrameCallback?.(frame);
        }
        if(video===source&&index!==null)++uploads;
        if(video===source&&name==='createEquirectLayer'&&!layer){
          const q=video.getVideoPlaybackQuality?.();
          layer={obj,start:performance.now(),pts:video.currentTime,frames:q?.totalVideoFrames,
            index:lastPresented||0,presented:0,
            dropped:q?.droppedVideoFrames,decoded:video.webkitDecodedFrameCount};
        }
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
    return {source:new URL(video.currentSrc||video.src||location.href).pathname.split('/').pop(),
      width:video.videoWidth,height:video.videoHeight,duration:video.duration,
      initial,current:video.currentTime,elapsed:performance.now()-first,uploads,readyState:video.readyState,
      network:video.networkState,paused:video.paused,initialFrames,frames:quality?.totalVideoFrames,dropped:quality?.droppedVideoFrames,
      layer:layer&&{active:active(),presented:layer.presented,firstMs:layer.firstMs,
        afterPlayMs:layer.start-first,elapsed:performance.now()-layer.start,
        mediaSeconds:video.currentTime-layer.pts,frames:quality?.totalVideoFrames-layer.frames,
        dropped:quality?.droppedVideoFrames-layer.dropped,decoded:video.webkitDecodedFrameCount-layer.decoded},
      playingMs,firstPresentedMs,lastPTS,lastPresented,callbacks,decodeSamples,
      meanProcessingMs:decodeSamples?decodeTotal/decodeSamples:undefined,
      decoded:video.webkitDecodedFrameCount,error:video.error?.code};
  };
})();
