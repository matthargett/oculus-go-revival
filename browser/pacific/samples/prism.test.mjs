// SPDX-License-Identifier: BSD-3-Clause
import {test} from 'node:test';
import assert from 'node:assert/strict';
import {readFileSync} from 'node:fs';
import {options,frameData,assess,replace,path,page} from './prism.mjs';

const config=options({PACIFIC_PRISM:'768',PACIFIC_PRISM_CHECK:'1'});
const root='http://127.0.0.1:37919/ab56ab56-ab56-4744-ab56-ab56a926abc0/';
const fixture={request:{method:'GET',url:root+path},requestId:'123',responseStatusCode:200,
  responseHeaders:[{name:'Content-Length',value:'1'}],resourceType:'Document'};

test('asymmetric eye slopes, upper image first, and native quality mapping',()=>{
  const views=[-1,1].map(sign=>({
    transform:{position:{x:sign/32,y:0,z:0},orientation:{x:0,y:0,z:0,w:1}},
    projectionMatrix:[2,0,0,0,0,4,0,0,.5*sign,-.25],
  }));
  const a=new Float32Array(32);
  frameData(a,views,0,config);
  assert.deepEqual(Array.from(a.slice(16,24)),[-.75,.25,.1875,-.3125,-.25,.75,.1875,-.3125]);
  assert.equal(a[0],-1/32); assert.equal(a[4],1/32);
  assert.deepEqual(Array.from(a.slice(24,28)),[1,0,1,0]);
  assert.equal(a[28],Math.fround(.6));assert.equal(a[30],Math.fround(1/6));
  frameData(a,views,1,{...config,ffr:false});
  assert.deepEqual(Array.from(a.slice(28)),[1,1,1,0]);
  assert.throws(()=>options({PACIFIC_PRISM:'767'}));
  assert.throws(()=>options({PACIFIC_PRISM:'1280',PACIFIC_CENTER:'95'}));
});

test('time and readback modes reject stalls, identical eyes and frozen layers',()=>{
  const sample={
    prism:{...config,done:true,target:[1280,1440,2,'rgba8unorm'],frames:30,resolved:30,peak:2,
      reads:[7,14,20].map(frame=>({frame,distinct:150,detail:[700,550],hash:[frame,frame+1]}))},
    correction:{original:'f0fc822cc561d31ddd245c22ee53065efd1cac712bb853aab2cfeae410966944'},
    sessions:[{mode:'immersive-vr',status:'started',stereo:30,callbacks:30,completed:30}],
    layers:['XRGPUBinding.createProjectionLayer']};
  assert.equal(assess(sample,config).ok,true);
  for(const breakIt of [s=>s.prism.reads[2].hash[0]=7,s=>s.prism.reads[1].distinct=0,
      s=>s.prism.target[2]=1,s=>s.prism.error='lost',s=>s.cutoff=true,
      s=>s.prism.resolved--,s=>s.prism.peak=3,s=>s.sessions[0].stereo--]){
    const broken=structuredClone(sample);
    breakIt(broken);
    assert.equal(assess(broken,config).ok,false);
  }
  const timing={...config,check:false};
  Object.assign(sample.prism,{check:false,elapsed:10000,fps:33,reads:[]});
  assert.equal(assess(sample,timing).ok,true);
  sample.prism.elapsed=9999;
  assert.equal(assess(sample,timing).ok,false);
});

test('render page uses the original scene with a single top-left offset correction',()=>{
  const html=page(config);
  const js=html.slice(html.indexOf('<script>')+8,html.indexOf('</script>'));
  assert.doesNotThrow(()=>new Function(js));
  assert.ok(html.includes('fn shade(')&&html.includes('fn bounceAt(')&&html.includes('fn resolve('));
  assert.ok(html.includes('let stepUV:vec2f=vec2f(1.,-1.)/deriv;'));
});

test('an unexpected page or unverified response can never be substituted',async()=>{
  const calls=[];
  async function call(method){
    calls.push(method);
    return {body:'<html/>'};
  }
  await assert.rejects(replace(call,{...fixture,responseStatusCode:302},root,config),/Unexpected/);
  await assert.rejects(replace(call,fixture,root,config),/Unknown barebones/);
  assert.deepEqual(calls,['Fetch.getResponseBody']);
});

if(process.env.PRISM_HOST_PAGE)test('verified loopback document gets only the standalone Prism page',async()=>{
  const bytes=readFileSync(process.env.PRISM_HOST_PAGE);
  let served;
  const proof=await replace(async(method,p)=>{
    if(method==='Fetch.getResponseBody')return {body:bytes.toString('base64'),base64Encoded:true};
    assert.equal(method,'Fetch.fulfillRequest');
    served=Buffer.from(p.body,'base64');
    assert.deepEqual(p.responseHeaders,[{name:'Content-Length',value:String(served.length)}]);
  },fixture,root,config);
  assert.equal(served.toString(),page(config));
  assert.notEqual(proof.source,proof.shader);
});
