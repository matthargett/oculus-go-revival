// SPDX-License-Identifier: BSD-3-Clause
import {test} from 'node:test';
import assert from 'node:assert/strict';
import fs from 'node:fs';
import vm from 'node:vm';
import {assessMedia} from './codec-probe.mjs';
const observer=fs.readFileSync(new URL('./video-observer.js',import.meta.url),'utf8');

function fixture() {
  let now=0;
  class Video {
    currentTime=0;
    webkitDecodedFrameCount=0;
    videoWidth=1440;
    videoHeight=1440;
    currentSrc='http://127.0.0.1:37919/path/deps/everest-vp9.webm';
    addEventListener(){}
    play(){}
    requestVideoFrameCallback(cb){this.cb=cb;}
    getVideoPlaybackQuality(){return {totalVideoFrames:this.webkitDecodedFrameCount,droppedVideoFrames:0};}
    present(sequence,time){
      this.webkitDecodedFrameCount++;
      this.currentTime=sequence/30;
      now+=33;
      this.cb(now,{presentedFrames:sequence,presentationTime:time??now,mediaTime:this.currentTime});
    }
  }
  class Binding {createEquirectLayer(){return {};}}
  const ctx={URL,HTMLMediaElement:Video,HTMLVideoElement:Video,XRMediaBinding:Binding,
    location:new URL('http://127.0.0.1:37919/path/webgpu/media-layer-sample.html'),
    performance:{now:()=>now},__xrSession:{renderState:{layers:[]}}};
  ctx.self=ctx.top=ctx;
  vm.runInNewContext(observer,ctx);
  const video=new Video();
  video.play();
  video.present(1);
  const layer=new Binding().createEquirectLayer(video);
  now=3050;
  return {video,layer,render:ctx.__xrSession.renderState,
    sample:()=>({mediaBinding:true,polyfill:false,layers:['XRMediaBinding.createEquirectLayer'],
      video:ctx.__xrVideoStats(),sessions:[{mode:'immersive-vr',status:'started',maxLayers:1,completed:30}]})};
}
test('inline playback, other layers and delayed preroll cannot pass the VP9 control',()=>{
  const {video,layer,render,sample}=fixture();
  video.present(2);
  assert.ok(assessMedia(sample()).failures.includes('no active XR video layer'));
  render.layers=[{}];
  video.present(3);
  assert.equal(sample().video.layer.presented,0);
  render.layers=[layer];
  video.present(4,12);
  assert.equal(sample().video.layer.presented,0);
  assert.match(assessMedia(sample()).failures.join(),/zero observed video presentations/);
});
test('presentation of the source video in the current native layer is required',()=>{
  const {video,layer,render,sample}=fixture();
  render.layers=[layer];
  video.present(2);
  video.present(3);
  assert.equal(sample().video.layer.presented,2);
  assert.deepEqual(assessMedia(sample()),{pass:true,failures:[]});
  assert.equal(assessMedia({...sample(),polyfill:true}).pass,false);
  render.layers=[];
  assert.equal(assessMedia(sample()).pass,false);
});
