// SPDX-License-Identifier: BSD-3-Clause
import {test} from 'node:test';
import assert from 'node:assert/strict';
import {readFileSync as read,mkdtempSync,rmSync} from 'node:fs';
import {tmpdir} from 'node:os';
import {join} from 'node:path';
import {runInNewContext as vm} from 'node:vm';
import {configureQuality,quality} from './quality.mjs';
import {configureGPU} from './gpu-workload.mjs';
import {configureMinute} from './gpu-sustain.mjs';
import {correction} from './fixes.mjs';
import {setup,assess} from './lod.mjs';
import {spec} from './controls.mjs';
import {configureCapture} from './quality-capture.mjs';

const page='webgpu/input-selection-benchmark.html';
const make=(grid='75',alu='6',pass='combined',minute=false)=>{
  const run=setup(spec(page),'lod-benchmark','#xr-button','1','bundle','original','two');
  configureGPU(run,pass);
  if(minute)configureMinute(run,pass);
  configureQuality(run,grid,alu,pass);
  return run;
};

test('grid count uses two actual dimensions and two rounded compute dispatches',()=>{
  const original=quality(),half=quality('50');
  assert.equal(original.trianglesPerEye,200704);
  assert.equal(original.workgroups,793);
  assert.equal(half.trianglesPerEye,50176);
  assert.equal(half.workgroups,201);
  assert.equal(half.triangleReduction,0.75);
  assert.equal(quality('60').trianglesPerEye,72476);
  for(const grid of ['','1','24','101','5.2','0x50','50\n','80;'])assert.throws(()=>quality(grid));
  for(const alu of ['','00','0','+4','7','4.0'])assert.throws(()=>quality('50',alu));
  assert.throws(()=>make('65','6','strip-combined'));
  assert.throws(()=>configureQuality(setup(spec(page),'lod-scene'),'50','6'));
});

test('a valid performance check requires every bundle to draw both shapes',()=>{
  const q=quality('50');
  const p={target:[1280,1440,2],frames:20,both:20,draws:120,gridBundles:40,
    firstDispatch:2,firstWorkgroups:q.workgroups,totals:{submits:20,passes:40,bundles:40},
    timing:{submitted:20,resolved:19,peak:2,queueMs:{n:16}},errors:[]};
  const sample={sessions:[{mode:'immersive-vr',completed:20,stereo:20,firstLoad:{fps:43}}],
    correction:{},modules:[],msaa:true,ripple:true,text:'Benchmark result',packed:p};
  const checks=aa=>assess(sample,[],'lod-benchmark','1','bundle','original','two','combined',q,aa);
  assert.equal(checks().ok,true);
  assert.equal(checks(1).ok,false);
  sample.msaa=false;
  assert.equal(checks().ok,false);
  assert.equal(checks(1).ok,true);
  sample.msaa=true;
  --p.gridBundles;
  assert.equal(checks().ok,false);
  ++p.gridBundles;--p.firstWorkgroups;
  assert.equal(checks().ok,false);
});

test('capture copies both XR slices in the callback, once per static pose',async t=>{
  const root=mkdtempSync(join(tmpdir(),'capture-'));
  t.after(()=>rmSync(root,{recursive:true}));
  const run=make();
  configureCapture(run,join(root,'test'));
  assert.throws(()=>configureCapture(make(),join(root,'test')));
  const calls=[];
  class GPUAdapter{async requestDevice(){return device;}}
  class XRGPUBinding{getViewSubImage(_,i){return {colorTexture:{width:1280,height:1440,depthOrArrayLayers:2,
    format:'rgba8unorm',usage:1},getViewDescriptor:()=>({baseArrayLayer:i})};}}
  class GPURenderBundleEncoder{drawIndexed(){}finish(){return {};}}
  class GPURenderPassEncoder{executeBundles(){}}
  class XRSession{requestAnimationFrame(fn){this.next=fn;}}
  const copies=[],session=new XRSession(),binding=new XRGPUBinding();
  const device={
    addEventListener(){},queue:{submit(){}},
    createBuffer:({size})=>({mapAsync:async()=>{},getMappedRange:()=>new ArrayBuffer(size),unmap(){},destroy(){}}),
    createCommandEncoder:()=>({copyTextureToBuffer:(a,b,c)=>copies.push([a.origin,b.offset,c]),finish(){return {};}}),
  };
  const self={__xrSession:session,__xrprobe:{sessions:[]},GPUAdapter,XRGPUBinding,GPURenderBundleEncoder,
    GPURenderPassEncoder,XRSession};
  vm(run.observer,{self,top:self,GPUTextureUsage:{COPY_SRC:1},GPUMapMode:{READ:1},GPUBufferUsage:{COPY_DST:1,MAP_READ:2},
    performance:{setResourceTimingBufferSize(){},now:()=>0}});
  await new GPUAdapter().requestDevice();
  const bundle=new GPURenderBundleEncoder();
  for(const shape of run.quality.meshes)bundle.drawIndexed(shape.triangles*3);
  const contents=bundle.finish();
  session.requestAnimationFrame(()=>{
    calls.push(self.__gridClock);
    for(const i of [0,1]){
      binding.getViewSubImage(null,i);
      new GPURenderPassEncoder().executeBundles([contents]);
    }
  });
  for(let i=0;i<24;i++)session.next();
  await new Promise(resolve=>setImmediate(resolve));
  assert.equal(self.__xrprobe.packed.gridBundles,48);
  assert.equal(self.__gridReads,3);
  assert.deepEqual([...new Set(calls)],[0,1.25,3.5]);
  assert.deepEqual(copies.map(x=>x[0][2]),[0,1,0,1,0,1]);
  assert.equal(copies[1][1],640*384*4);
});

if(process.env.SAMPLE_RESPONSES){
  const fixture=name=>read(join(process.env.SAMPLE_RESPONSES,name),'utf8');
  const root=fixture('base'),input=Buffer.from(fixture('input-selection-benchmark.html'));
  const result=run=>correction(page,root,input,run.catalog);
  test('apply numeric controls after pinned validation and separately hash final bytes',()=>{
    const original=result(make('100'));
    assert.equal(original.proof.base,original.proof.corrected);
    for(const [pass,minute] of [['profile',false],['profile-combined',false],['combined',true]]){
      const changed=result(make('75','4',pass,minute));
      assert.notEqual(changed.proof.corrected,changed.proof.base);
      const html=changed.body.toString();
      assert.match(html,/const columns = 240;\s+const rows = 120;/);
      assert.match(html,/const columns = 384;\s+const rows = 72;/);
      assert.match(html,/for \(var i = 0; i < 4;/);
      assert.match(html,/pattern = pattern \/ 4.0;/);
      assert.ok(html.includes('const BENCHMARK_MEASURE_MS = '+(minute?60000:10000)+';'));
      assert.match(html,/updateShapeMatrices\(time\)/);
    }
    const run=make();
    run.catalog[page].edits.push(['let xrButton = null;', 'let xrButton = 1;']);
    assert.throws(()=>result(run),/Unverified correction/);
  });
  test('pinned meshes retain finite normals, complete UVs, indices and original winding',()=>{
    const stream=fixture('primitive-stream.js').split('export class PrimitiveStream')[1].split('export class GeometryBuilderBase')[0];
    for(const percent of ['25','52','100']){
      const run=make(percent);
      const html=result(run).body.toString();
      const create=html.slice(html.indexOf('function normalizeVector'),html.indexOf('function createSelectionScene'));
      const bodies=vm('class PrimitiveStream'+stream+'\n'+create+'\n[createRuffledSpherePrimitive({}),createTorusKnotPrimitive({})]',
        {vec3:{fromValues:(...x)=>x},createRipplePrimitive:(r,s)=>s});
      for(const [i,s] of bodies.entries()){
        const shape=run.quality.meshes[i];
        assert.equal(s._vertices.length,shape.vertices*8);
        assert.equal(s._indices.length,shape.triangles*3);
        assert(s._vertices.every(Number.isFinite));
        assert(s._indices.every(x=>x>=0&&x<shape.vertices));
        const stride=shape.columns+1;
        assert.deepEqual(Array.from(s._indices.slice(0,6)),[0,stride,1,1,stride,stride+1]);
        assert.deepEqual(Array.from(s._vertices.slice(-5,-3)),[1,1]);
      }
    }
  });
}

test('object-only comparisons ignore black padding and detect silhouette drift',async()=>{
  const {compareShape}=await import('./quality-compare.mjs');
  const pixels=(x,channel)=>{
    const data=Buffer.alloc(16*16*4);
    for(let row=4;row<12;row++)for(let j=x;j<x+5;j++)data[(row*16+j)*4+channel]=220;
    return data;
  };
  const a=pixels(3,0),b=pixels(4,0);
  assert.deepEqual(compareShape(a,a,16,16,0),{unionPixels:40,iou:1,mae:0,rmse:0,edgeP95:0,edgeMax:0});
  const shifted=compareShape(a,b,16,16,0);
  assert.equal(shifted.edgeP95,1);
  assert.equal(shifted.iou,0.6667);
  assert.equal(shifted.mae,24.4444);
  assert.throws(()=>compareShape(a,b,16,16,1),/No visible/);
  assert.throws(()=>compareShape(a,pixels(0,0),16,16,0),/crop boundary/);
});

test('exclude only the opaque stats panel and preserve boundary checks',async()=>{
  const {compareShape}=await import('./quality-compare.mjs');
  const w=640,h=384;
  const panel={x:411,y:330,width:74,height:54};
  const a=Buffer.alloc(w*h*4);
  const green=(buf,x,y)=>{buf[(y*w+x)*4+1]=255;};
  green(a,410,334);
  green(a,485,334);
  green(a,434,329);
  const b=Buffer.from(a);
  green(b,435,383);
  green(b,452,337);
  assert.throws(()=>compareShape(a,b,w,h,1),/crop boundary/);
  const shape=compareShape(a,b,w,h,1,panel);
  assert.equal(shape.unionPixels,3);
  assert.equal(shape.iou,1);
  assert.equal(shape.mae,0);
  green(b,410,383);
  assert.throws(()=>compareShape(a,b,w,h,1,panel),/crop boundary/);
});
