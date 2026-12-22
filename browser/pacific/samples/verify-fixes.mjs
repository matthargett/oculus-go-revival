// SPDX-License-Identifier: BSD-3-Clause
// responses/ contains temporary input and expected output of SampleServer.localize.
import {test} from 'node:test';
import assert from 'node:assert/strict';
import fs from 'node:fs';
import vm from 'node:vm';
import {correction,intercept,pages} from './fixes.mjs';
const read=name=>fs.readFileSync(process.env.SAMPLE_RESPONSES+'/'+name);
const base=read('base').toString();
const original=name=>read(name+'.html').toString();
const corrected=name=>correction('layers-samples/'+name+'.html',base,read(name+'.html')).body.toString();
for(const page of pages){
  const name=page.split('/').at(-1);
  test(page+' byte-verified original, exact output and rejection of drift',()=>{
    const raw=read(name);
    const result=correction(page,base,raw);
    assert.deepEqual(result.body,read('after-'+name));
    assert.notEqual(result.proof.received,result.proof.served);
    assert.throws(()=>correction(page,base,Buffer.concat([raw,Buffer.from(' ')])));
    assert.throws(()=>correction(page,'http://localhost:37919/',raw));
    assert.throws(()=>correction('test.html',base,raw));
    assert.throws(()=>correction(page,base,result.body));
  });
  test(page+' CDP replies preserve security headers',async()=>{
    for(const binary of [true,false]){
      const params={requestId:'a',resourceType:page.endsWith('.js')?'Script':'Document',request:{url:base+page,method:'GET'},responseStatusCode:200,
        responseHeaders:[{name:'Content-Security-Policy',value:"script-src 'self'"},{name:'Content-Length',value:'1'}]};
      const calls=[];
      const call=async(method,args)=>{
        calls.push(method);
        assert.equal(args.requestId,'a');
        if(method==='Fetch.getResponseBody')return {body:read(name).toString(binary?'base64':'utf8'),base64Encoded:binary};
        assert.equal(method,'Fetch.fulfillRequest');
        const expected=read('after-'+name);
        assert.deepEqual(Buffer.from(args.body,'base64'),expected);
        assert.deepEqual(args.responseHeaders,[params.responseHeaders[0],{name:'Content-Length',value:String(expected.length)}]);
      };
      await intercept(call,params,page,base);
      const reject=overrides=>assert.rejects(intercept(call,{...params,...overrides},page,base));
      await reject({resourceType:page.endsWith('.js')?'Document':'Script'});
      await reject({responseStatusCode:404});
      await reject({request:{url:base+page+'?unverified',method:'GET'}});
      await reject({request:{url:base+page,method:'POST'}});
      assert.deepEqual(calls,['Fetch.getResponseBody','Fetch.fulfillRequest']);
    }
  });
}
test('only enable multiview if one extension is present',()=>{
  function tryGate(code,extension){
    const context={createWebGLContext(){return {getExtension(name){return name===extension?{}:null;}};}};
    const run=code.slice(code.indexOf('function testMultiViewCompatibility'),code.indexOf('function initGL'));
    return vm.runInNewContext(run+'\ntestMultiViewCompatibility()',context);
  }
  const code=corrected('proj-multiview');
  assert.equal(tryGate(original('proj-multiview'),'OVR_multiview2'),false);
  assert.equal(tryGate(code,'OVR_multiview2'),true);
  assert.equal(tryGate(code,'OCULUS_multiview'),true);
  assert.equal(tryGate(code,'neither'),false);
});
function frame(code,globals={}){
  const context={xrSession:{inputSources:[],requestAnimationFrame(){}},xrRefSpace:{},scene:{endFrame(){}},...globals};
  const button=code.slice(code.indexOf('function buttonPressedThisFrame'));
  const buttonEnd=button.indexOf('\n    }');
  vm.runInNewContext(button.slice(0,buttonEnd+6)+'\n'+code.slice(code.indexOf('function onXRFrame'),code.lastIndexOf('initXR();')),context);
  return {context,draw:()=>context.onXRFrame(0,{getViewerPose(){return null;}})};
}
test('cylinder startup race and gamepad toggles',()=>{
  assert.throws(frame(original('cyld-layer'),{cyldLayer:null}).draw,/Cannot set properties of null/);
  const {context,draw}=frame(corrected('cyld-layer'),{cyldLayer:null});
  draw();
  context.cyldLayer={needsRedraw:false};
  draw();
  assert.equal(context.cyldLayer.forceMonoPresentation,false);
  context.xrSession.inputSources=[{gamepad:null},{gamepad:{buttons:[{pressed:true}]}}];
  draw();assert.equal(context.cyldLayer.forceMonoPresentation,true);
  context.xrSession.inputSources[1].gamepad.buttons[0].pressed=false;
  draw();assert.equal(context.cyldLayer.forceMonoPresentation,false);
});
test('packed video uploads one full frame to the shared texture after data is ready',()=>{
  for(const layout of ['stereo-top-bottom','stereo-left-right','mono']){
    const eyes=[],uploads=[],video={HAVE_CURRENT_DATA:2,readyState:1},texture={};
    const width=layout==='stereo-top-bottom'?960:3840,height=layout==='stereo-top-bottom'?1080:1920;
    const args={eqrtLayer:{layout,needsRedraw:true},eqrtVideoElement:video,eqrtVideoNeedsUpdate:true,
      eqrtVideoWidth:width,eqrtVideoHeight:height,xrGLFactory:{getSubImage(_layer,_frame,eye='none'){
        if(layout!=='mono'&&eye==='none')throw TypeError('missing eye');
        eyes.push(eye);
        return {colorTexture:texture};
      }},
      gl:{TEXTURE_2D:1,RGBA:2,UNSIGNED_BYTE:3,pixelStorei(){},bindTexture(_t,v){this.bound=v;},
        texSubImage2D(...p){assert.equal(this.bound,texture);uploads.push(p);}}};
    if(layout!=='mono')assert.throws(frame(original('eqrt-video'),args).draw,/missing eye/);
    const {draw,context}=frame(corrected('eqrt-video'),args);
    context.xrSession.inputSources=[{gamepad:null}];
    draw();assert.deepEqual(eyes,[]);
    video.readyState=2;
    draw();
    assert.deepEqual(eyes,[layout==='mono'?'none':'left']);
    assert.deepEqual(uploads,[[1,0,0,0,width,height,2,3,video]]);
    assert.equal(context.eqrtVideoNeedsUpdate,false);
  }
});
test('video evidence is read from the actual supplied source and does not mask exceptions',()=>{
  class HTMLVideoElement extends EventTarget {
    currentSrc='http://127.0.0.1:37919/test/deps/movie.webm';
    currentTime=1; videoWidth=960; videoHeight=1080;
    getVideoPlaybackQuality(){return {totalVideoFrames:21,droppedVideoFrames:3};}
  }
  class XRMediaBinding {
    createEquirectLayer(video){if(!video)throw Error('bad media');return video;}
  }
  const context={performance,URL,HTMLVideoElement,XRMediaBinding,location:{
    origin:'http://127.0.0.1:37919',pathname:'/test/webgpu/media-layer-sample.html'}};
  context.self=context.top=context;
  vm.runInNewContext(fs.readFileSync(new URL('./video-observer.js',import.meta.url),'utf8'),context);
  const video=new HTMLVideoElement(),binding=new XRMediaBinding();
  assert.equal(context.__xrVideoStats(),null);
  assert.throws(()=>binding.createEquirectLayer(null),/bad media/);
  assert.equal(binding.createEquirectLayer(video),video);
  video.dispatchEvent(new Event('playing'));
  video.currentTime=1.9;
  const info=context.__xrVideoStats();
  assert.equal(info.initial,1);
  assert.equal(info.current,1.9);
  assert.equal(info.frames,21);
  assert.equal(info.dropped,3);
  assert.equal(info.uploads,1);
  assert.equal(info.source,'movie.webm');
  assert.equal(info.layer.active,false);
  assert.equal(info.layer.presented,0);
  assert.ok(info.playingMs>=0);
});
test('one-button controllers do not require a menu button or grip pose',()=>{
  const makeMenu=name=>{
    const code=read(name+'menu-system.js').toString().replace(/^import .*$/gm,'').replace('export class','class');
    return vm.runInNewContext(code+'\nnew MenuSystem()');
  };
  const gamepad={buttons:[{pressed:true}]},gripSpace={},source={gamepad,gripSpace,targetRaySpace:{}};
  const frame={session:{inputSources:[source]},getPose(space){
    if(space===gripSpace)return {transform:{position:{x:1,y:2,z:3},orientation:{x:0,y:0,z:0,w:1}}};
    assert.equal(space,source.targetRaySpace);
    return null;
  }};
  assert.throws(()=>makeMenu('').processInput(frame,{},{}),/pressed/);
  const menu=makeMenu('after-');
  menu.menuBarNode={};
  menu.processInput(frame,{},{});
  source.gripSpace=null;
  menu.processInput(frame,{},{});
  assert.equal(menu.menuBarNode.translation,undefined);
  source.gripSpace=gripSpace;
  gamepad.buttons[4]={pressed:true};
  menu.processInput(frame,{},{});
  assert.deepEqual([...menu.menuBarNode.translation],[1,2,3]);
});
