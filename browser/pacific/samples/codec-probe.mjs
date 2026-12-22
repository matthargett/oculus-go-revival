// SPDX-License-Identifier: BSD-3-Clause
// Executed in the disposable sample tab. Compare identical origins and
// transport with the original MP4, small AVC/AAC and VP9/Opus in both muxers.
export async function codecProbe(root,item) {
  const v=document.createElement('video');
  if(!item){
    const types=['video/mp4; codecs="avc1.4D401F"','audio/mp4; codecs="mp4a.40.2"',
      'video/mp4; codecs="vp09.00.40.08"','video/webm; codecs="vp09.00.40.08"',
      'audio/webm; codecs="opus"'];
    const support=types.map(mime=>({mime,canPlay:v.canPlayType(mime),mse:self.MediaSource?.isTypeSupported(mime)}));
    const decode=Promise.all([0,3].map(async i=>{
      try{
        return await navigator.mediaCapabilities.decodingInfo({type:'file',video:{
          contentType:types[i],width:i?1440:640,height:i?1440:640,bitrate:i?7424000:293000,framerate:30000/1001}});
      }catch(e){return {error:e.name};}
    }));
    return {support,decode:await Promise.race([decode,new Promise(r=>setTimeout(()=>r('timeout'),1800))])};
  }
  v.muted=true;
  v.playsInline=true;
  const start=performance.now();
  const result=await new Promise(resolve=>{
    const timer=setTimeout(()=>done('timeout'),2800);
    let closed=false;
    function done(status,meta){
      if(closed)return;
      closed=true;
      clearTimeout(timer);
      resolve({item,status,ms:performance.now()-start,width:v.videoWidth,height:v.videoHeight,
        pts:meta?.mediaTime,decodeMs:meta?.processingDuration*1000||undefined,
        decoded:v.webkitDecodedFrameCount,error:v.error?.message});
    }
    v.onerror=()=>done('error');
    v.requestVideoFrameCallback?.((_,meta)=>done('presented',meta));
    if(!v.requestVideoFrameCallback)v.onplaying=()=>done('playing');
    v.src=new URL(item,root).href;
    v.play().catch(e=>done(e.name));
  });
  v.pause();
  v.removeAttribute('src');
  v.load();
  return result;
}

// Browser-side evidence only. This cannot verify physical scanout.
export function assessMedia(sample) {
  const failures=[];
  const xr=sample.sessions?.findLast(x=>x.mode==='immersive-vr');
  const v=sample.video, layer=v?.layer;
  if(sample.cutoff||sample.errors?.length)failures.push('cutoff or page error');
  if(sample.polyfill||!sample.mediaBinding)failures.push('native media binding unavailable');
  if(!v||v.source!=='everest-vp9.webm'||v.width!==1440||v.height!==1440||v.error)
    failures.push('expected 1440x1440 Everest VP9 source');
  if(xr?.status!=='started'||!(xr.completed>=15))failures.push('insufficient immersive callbacks');
  if(!sample.layers?.includes('XRMediaBinding.createEquirectLayer')||
     !(xr?.maxLayers>0)||!layer?.active)failures.push('no active XR video layer');
  if(!(layer?.elapsed>=3000&&layer.mediaSeconds>0&&layer.decoded>0&&layer.frames>layer.dropped))
    failures.push('video did not advance over the XR observation window');
  if(!(layer?.presented>0))failures.push('zero observed video presentations with the XR layer active');
  return {pass:!failures.length,failures};
}
