// SPDX-License-Identifier: BSD-3-Clause
const test=require('node:test');
const assert=require('node:assert/strict');
const fs=require('node:fs');
const vm=require('node:vm');
const script=fs.readFileSync(__dirname+'/observe.js','utf8');
function install(hostname='127.0.0.1') {
  class XRSession extends EventTarget {
    inputSources=[];
    renderState={layers:[{},{}]};
    requestAnimationFrame(cb){this.cb=cb;return 23;}
    end(){this.dispatchEvent(new Event('end'));}
  }
  class XRFrame {
    constructor(session,views){this.session=session;this.views=views;}
    getViewerPose(){return this.views?{views:this.views}:null;}
  }
  class XRSystem {
    requestSession(mode,params){return this.pending;}
  }
  class XRGPUBinding {
    createQuadLayer(arg){if(arg===false)throw Error('layer');return arg;}
  }
  const context={XRSession,XRFrame,XRSystem,XRGPUBinding,location:{hostname},addEventListener(){}};
  context.self=context.top=context;
  vm.runInNewContext(script,context);
  return context;
}

test('no instrumentation on other hosts',()=>assert.equal(install('example.com').__xrprobe,undefined));
test('original rejected request and reason are preserved',async()=>{
  const c=install(),sys=new c.XRSystem();
  const err=Error('unsupported');
  sys.pending=Promise.reject(err);
  const actual=sys.requestSession('immersive-vr');
  assert.equal(actual,sys.pending);
  await assert.rejects(actual,err);
  assert.equal(c.__xrprobe.sessions[0].status,'rejected');
  assert.equal(c.__xrSession,undefined);
});
test('count callback, stereo viewer pose, input and end independently',async()=>{
  const c=install(),sys=new c.XRSystem(),s=new c.XRSession();
  sys.pending=Promise.resolve(s);
  assert.equal(await sys.requestSession('immersive-vr'),s);
  assert.equal(c.__xrSession,s);
  const log=c.__xrprobe.sessions[0];
  assert.equal(s.requestAnimationFrame((t,f)=>{f.getViewerPose();f.getViewerPose();}),23);
  for (const eyes of [null,[{eye:'left'}],[{eye:'left'},{eye:'right'}]])
    s.cb(14,new c.XRFrame(s,eyes));
  assert.equal(log.completed,3);
  assert.equal(log.stereo,1);
  assert.equal(log.maxLayers,2);
  assert.equal(log.select,0);
  s.dispatchEvent(new Event('select'));
  assert.equal(log.select,1);
  s.end();
  assert.equal(log.status,'ended');
  assert.equal(c.__xrSession,null);
});
test('failed layer creation is recorded without masking exceptions',()=>{
  const c=install(),b=new c.XRGPUBinding();
  assert.throws(()=>b.createQuadLayer(false),/layer/);
  assert.equal(c.__xrprobe.layers.length,0);
  const value={};
  assert.equal(b.createQuadLayer(value),value);
  assert.equal(c.__xrprobe.layers.length,1);
  assert.equal(c.__xrprobe.errors.length,1);
});

test('measure only the first ten-second window starting after warmup',async()=>{
  const c=install(),sys=new c.XRSystem(),s=new c.XRSession();
  c.location.pathname='/test/webgpu/input-selection-benchmark.html';
  sys.pending=Promise.resolve(s);
  await sys.requestSession('immersive-vr');
  s.requestAnimationFrame(()=>{});
  for(let i=0;i<=1200;i++)s.cb(i*25,new c.XRFrame(s,null));
  const w=c.__xrprobe.sessions[0].firstLoad;
  assert.equal(w.start,5000);
  assert.equal(w.ms,10000);
  assert.equal(w.frames,400);
  assert.equal(w.fps,40);
});
