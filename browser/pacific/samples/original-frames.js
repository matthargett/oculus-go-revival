// SPDX-License-Identifier: BSD-3-Clause
// Opt-in loopback test only. Keep native video playback, readiness events and
// XRMediaBinding. Only change the source of the two pinned videos.
({movie,nativePCM,compact=false,focus=false})=>{
  const element=HTMLMediaElement.prototype;
  const src=Object.getOwnPropertyDescriptor(element,'src');
  const trials=new WeakMap();
  const wait=ms=>new Promise(resolve=>setTimeout(resolve,ms));
  const formats=compact?{everest:[1080,1080],sloths:[1280,640]}:{everest:[1440,1440],sloths:[1536,768]};
  const url=path=>new URL('../'+path,location.href).href;
  function asset(value){
    if(value===url('everest.mp4'))return 'everest';
    if(value==='https://d25a56pc18k0co.cloudfront.net/sloths_binaural_3840_180_3D-injected.mp4')
      return 'sloths';
  }
  async function pump(video,tag,stats,signal){
    const [width,height]=formats[tag],length=width*height*3/2;
    const track=new MediaStreamTrackGenerator({kind:'video'});
    const writer=track.writable.getWriter();
    // Route audio to just one output, even in native-clock trials.
    if(nativePCM)video.muted=true;
    const audio=new MediaStreamTrackGenerator({kind:'audio'});
    const pcm=audio.writable.getWriter();
    signal.addEventListener('abort',()=>{track.stop();audio.stop();},{once:true});
    video.srcObject=new MediaStream([track,audio]);
    const history=[];
    stats.history=history;
    for(const name of ['pause','play','playing','waiting','suspend','stalled','resize','error']){
      video.addEventListener(name,()=>{
        if(history.length<20)history.push([name,Math.round(performance.now()),stats.frames]);
      },{signal});
    }
    const r=await fetch(url('decoded/'+tag+'.frames'),{signal,redirect:'error',cache:'no-store'});
    if(!r.ok)throw Error('HTTP '+r.status);
    const reader=r.body.getReader();
    let tail=new Uint8Array(0);
    async function read(n,eof=false){
      const bytes=new Uint8Array(n);
      for(let i=0;i<n;){
        if(!tail.length){
          const chunk=await reader.read();
          if(chunk.done){
            if(eof&&!i)return null;
            throw Error('Truncated record');
          }
          tail=chunk.value;
        }
        const m=Math.min(n-i,tail.length);
        bytes.set(tail.subarray(0,m),i);i+=m;tail=tail.subarray(m);
      }
      return bytes;
    }
    let origin,wall,previous,liveStart;
    const clock=()=>(performance.now()-wall)/1000;
    try{
      while(!signal.aborted){
        const h=await read(16,true);
        if(!h){stats.eof=true;break;}
        const v=new DataView(h.buffer),type=v.getUint32(0,true),n=v.getUint32(4,true);
        const pts=Number(v.getBigInt64(8,true));
        if(!Number.isSafeInteger(pts)||!n||!(type===1&&n%4===0&&n<=65536||
           type===2&&n===length||type===3&&n<=4096))throw Error('Bad frame header');
        const bytes=await read(n);
        if(type===3)throw Error(new TextDecoder().decode(bytes));
        origin??=pts;
        const t=(pts-origin)/1e6;
        liveStart??=performance.now();
        const stamp=nativePCM||compact?Math.round((performance.now()-liveStart)*1000):pts;
        if(t < -1 || t>7200)throw Error('Bad media timestamp');
        if(type===1){
          if(pcm){
            const chunk=new AudioData({format:'s16',sampleRate:48000,numberOfChannels:2,
              numberOfFrames:n/4,timestamp:stamp,data:bytes});
            try{await pcm.write(chunk);}finally{chunk.close();}
          }
          stats.samples+=n/4;
          stats.audioPts=pts;
          stats.audio=nativePCM&&video.muted?'native-requested':audio.readyState;
        }else{
          if(previous!==undefined&&pts<=previous)throw Error('Out-of-order frame');
          previous=pts;
          if(stats.frames){
            while(video.paused&&!signal.aborted)await wait(20);
            if(signal.aborted)break;
            wall??=performance.now();
            const delay=t-clock();
            if(delay>0)await wait(Math.min(delay*1000,250));
            stats.maxLateMs=Math.max(stats.maxLateMs,Math.round((clock()-t)*1000));
          }
          const frame=new VideoFrame(bytes,{format:'I420',codedWidth:width,codedHeight:height,
            visibleRect:movie==='mono'?{x:0,y:0,width:width/2,height}:undefined,
            timestamp:stamp,colorSpace:{matrix:'bt709',primaries:'bt709',transfer:'bt709',fullRange:false}});
          try{await writer.write(frame);}finally{frame.close();}
          stats.frames++;
          stats.lastPts=pts;
          stats.visibility=document.visibilityState;
          stats.played=video.currentTime;
        }
      }
    }finally{
      reader.cancel().catch(()=>{});
      await Promise.allSettled([writer.close(),pcm.close()]);
    }
  }
  Object.defineProperty(element,'src',{...src,set(value){
    trials.get(this)?.abort();trials.delete(this);
    let tag=asset(String(value));
    if(!tag||!(this instanceof HTMLVideoElement))return src.set.call(this,value);
    if(movie!=='default'&&tag==='everest'){
      const select=document.querySelector('select');
      const option=select?.selectedOptions?.[0];
      if(!option||option.value!==String(value))throw Error('Unexpected video option');
      tag='sloths';
      option.dataset.layout=movie==='mono'?'mono':'stereo-left-right';
      option.dataset.angle='180';
      option.textContent=movie==='mono'?'Sloths 180° left eye only':'Sloths 180° side by side';
    }
    const ctl=new AbortController();
    trials.set(this,ctl);
    const stats=self.__xrOriginal={tag,movie,compact,focus,frames:0,samples:0,maxLateMs:0,audioPts:null};
    addEventListener('pagehide',()=>ctl.abort(),{once:true});
    self.__xrOriginalStop=()=>ctl.abort();
    pump(this,tag,stats,ctl.signal).catch(e=>{
      if(!ctl.signal.aborted){stats.error=String(e);console.error('Original media',String(e));ctl.abort();}
    });
  }});
}
