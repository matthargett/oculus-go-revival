// SPDX-License-Identifier: BSD-3-Clause
import {test} from 'node:test';
import assert from 'node:assert/strict';
import fs from 'node:fs';
import vm from 'node:vm';
import {correction,intercept} from './fixes.mjs';
import {setup,assess} from './packed.mjs';
import {spec} from './controls.mjs';

const page='webgpu/input-selection-benchmark.html';
const root='http://127.0.0.1:37919/12345678-1234-1234-1234-123456789abc/';
test('select only the matching document and scripts',()=>{
  for (const name of ['layers-samples/proj-multiview.html','tests/sponza.html',
      'layers-samples/input-selection-spacewarp.html',page]){
    const config=spec(name);
    const {assets,catalog}=setup(config,'scene','#xr-button');
    assert.deepEqual(assets,Object.keys(catalog));
    assert.equal(assets[0],name);
    assert.equal(config.bench,false);
    assert.equal(config.selector,'#xr-button');
    assert.throws(()=>correction(name,root,Buffer.from('unexpected'),catalog));
  }
  assert.throws(()=>setup(spec('vr-barebones.html'),'scene'));
  assert.throws(()=>setup(spec('tests/sponza.html'),'benchmark'));
  assert.throws(()=>setup(spec(page),'unknown'));
  assert.throws(()=>setup(spec('layers-samples/input-selection-spacewarp.html'),'half'));
});
test('distinguish disparities from single-eye, fixed-camera and readback failures',()=>{
  const row={err:0,detail:[120,80],eyeSize:[1280,1440],distinct:200};
  const report={correction:{},modules:['renderer'],sessions:[{mode:'immersive-vr',completed:20,stereo:20}],
    packed:{frames:18,draws:36,errors:[],reads:[row,{...row}]}};
  const check=(mode='scene')=>assess(report,['renderer'],mode).ok;
  assert(check());
  report.packed.reads.forEach(r=>r.distinct=0);
  assert(!check());
  assert(check('benchmark'));
  row.err=1282;
  assert(!check('benchmark'));
  row.err=0;
  row.distinct=32;
  report.packed.reads.forEach(r=>r.detail=[80,0]);
  assert(!check());
});
test('a reduced viewport cannot be counted as a native-size experiment',()=>{
  const sample={correction:{},sessions:[{mode:'immersive-vr',completed:80,stereo:80}],
    packed:{target:[640,720,2],firstDispatch:9,errors:[]}};
  assert(assess(sample,[],'half').ok);
  assert(!assess(sample,[],'reference').ok);
  sample.packed.target=[1280,1440,2];
  assert(!assess(sample,[],'active').ok);
  sample.packed.firstDispatch=2;
  assert(assess(sample,[],'active').ok);
});
test('absent multiview results never report a successful native draw',async()=>{
  const gl={RENDERER:1,getExtension(){return null},getSupportedExtensions(){return []},getParameter(){return 'gpu'}};
  const script=fs.readFileSync(new URL('./multiview-probe.js',import.meta.url),'utf8');
  const result=await vm.runInNewContext(script,{navigator:{},document:{createElement:()=>({getContext:()=>gl})}});
  assert.equal(result.glExtensions.length,0);
  assert(!result.passed);
  assert.equal(result.gpuError,'No WebGPU');
});

// Optional archive-backed checks. Only execute the reviewed, pinned snippets.
if(process.env.SAMPLE_RESPONSES){
  const read=key=>fs.readFileSync(process.env.SAMPLE_RESPONSES+'/'+key.split('/').at(-1));
  const root=read('base').toString();
  test('validate all edits and reject altered bytes, origins and wrong resource types',async()=>{
    for (const mode of ['scene','active','half','three-quarter','reference']){
      const names=mode==='scene'?['tests/sponza.html','layers-samples/proj-multiview.html',
        'layers-samples/input-selection-spacewarp.html',page]:[page];
      for (const name of names){
        const {assets,catalog}=setup(spec(name),mode,'#xr-button');
        for (const key of assets){
          const bytes=read(key);
          const result=correction(key,root,bytes,catalog);
          assert.equal(result.proof.corrected,catalog[key].after);
          if(key===page){
            assert(result.body.includes(root+'deps/motion.js'));
            assert(result.body.includes(root+'deps/profiles'));
            assert(!result.body.includes('https://cdn.jsdelivr.net/'));
          }
          assert.throws(()=>correction(key,root,Buffer.concat([bytes,Buffer.from(' ')]),catalog));
          const request={url:root+key,method:'GET'};
          const params={request,requestId:'1',responseStatusCode:200,responseHeaders:[],
            resourceType:key.endsWith('.js')?'Script':'Document'};
          const call=async method=>method==='Fetch.getResponseBody'?{body:bytes.toString()}:null;
          await intercept(call,params,key,root,catalog);
          await assert.rejects(intercept(call,{...params,resourceType:'XHR'},key,root,catalog));
          await assert.rejects(intercept(call,{...params,request:{...request,url:'https://example.org/'}},key,root,catalog));
        }
      }
    }
  });
  test('dispatch each visible ripple mesh once, even across repeated shape definitions',()=>{
    const {catalog}=setup(spec(page),'active');
    const text=correction(page,root,read(page),catalog).body.toString();
    const definitions=text.match(/const SHAPE_DEFINITIONS = (\[[\s\S]*?\]);/)[1];
    const animator=text.slice(text.indexOf('class RippleAnimator'),text.indexOf('function orthoZO'));
    const [shapes,klass]=vm.runInNewContext(`const RIPPLE_WORKGROUP_SIZE=128,RIPPLE_AMPLITUDE=.04;
      ${animator}; [${definitions},RippleAnimator]`,{performance});
    const writes=[],dispatches=[];
    const pass={setPipeline(){},setBindGroup(i,id){dispatches.push(id)},dispatchWorkgroups(){},end(){}};
    const device={createCommandEncoder:()=>({beginComputePass:()=>pass,finish(){}}),
      queue:{writeBuffer:id=>writes.push(id),submit(){}}};
    const a=Object.create(klass.prototype);
    Object.assign(a,{device,paramData:new Float32Array(8),elapsedTime:0,lastUpdateTimestamp:0,
      primitives:Array.from({length:9},(_,i)=>({bindGroup:i,paramBuffer:i,vertexCount:100}))});
    for (const count of [2,3,9,10,20,2]){
      a.setActiveShapes(shapes,count);
      writes.length=dispatches.length=0;
      a.update();
      const visible=[...new Set(shapes.slice(0,count).map(s=>s.primitive))];
      assert.deepEqual(dispatches,visible);
      assert.deepEqual(writes,visible);
    }
  });
}
test('the gate-only observer requires actual two-layer drawing',()=>{
  const row={err:0,detail:[120,80],eyeSize:[1280,1440],distinct:200};
  const report={correction:{},sessions:[{mode:'immersive-vr',completed:20,stereo:20}],
    packed:{frames:18,draws:36,errors:[],reads:[row,{...row}],nativeDraws:36,
      nativeFrames:18,readSource:'XR multiview array layers'}};
  const valid=()=>{
    const checks=assess(report,[],'scene');
    return checks.ok&&checks.native===true;
  };
  assert(valid());
  report.packed.nativeFrames=17; assert(!valid());
  report.packed.nativeFrames=18;
  report.packed.readSource='XR slice copy'; assert(!valid());
  report.packed.nativeDraws=0; assert(!valid());
});
