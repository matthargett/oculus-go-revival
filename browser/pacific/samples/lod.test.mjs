// SPDX-License-Identifier: BSD-3-Clause
import {test} from 'node:test';
import assert from 'node:assert/strict';
import {readFileSync as read} from 'node:fs';
import {runInNewContext as vm} from 'node:vm';
import {setup,assess} from './lod.mjs';
import {correction} from './fixes.mjs';
import {spec} from './controls.mjs';
const page='webgpu/input-selection-benchmark.html',renderer='js/render/core/renderer-gpu.js';

test('restrict the workload change to isolated stock WebGPU diagnostics',()=>{
  for (const [mode,scale,encoder] of [['scene'],['lod-scene','0.48'],['lod-benchmark','1','other']])
    assert.throws(()=>setup(spec(page),mode,'#xr-button',scale,encoder));
  assert.throws(()=>setup(spec('tests/sponza.html'),'lod-scene'));
  const scene=spec(page), bench=spec(page);
  const a=setup(scene,'lod-scene','#xr-button');
  const b=setup(bench,'lod-benchmark','#xr-button');
  assert(!scene.bench&&scene.selector==='#xr-button');
  assert(bench.bench&&bench.selector==='#benchmark_button');
  assert.match(a.observer,/const readback=true;/);
  assert.match(b.observer,/const readback=false;/);
});
test('a valid diagnostic can fail the benchmark target',()=>{
  const sample={sessions:[{mode:'immersive-vr',completed:50,stereo:50,firstLoad:{fps:33}}],
    correction:{},modules:[renderer],msaa:true,ripple:true,text:'Benchmark result: fewer than 2 shapes held 68.4 fps.',
    packed:{target:[960,1080,2],frames:50,both:50,draws:500,firstDispatch:2,firstWorkgroups:97,
      totals:{submits:50,passes:100,bundles:100},errors:[]}};
  const check=()=>assess(sample,[renderer],'lod-benchmark');
  assert(check().ok&&!check().holds68p4);
  sample.packed.totals.submits++;
  assert(!check().ok);
  sample.packed.totals.submits--;
  sample.packed.both--;
  assert(!check().ok);
  sample.packed.both++;
  sample.packed.firstWorkgroups=793;
  assert(!check().ok);
});

if(process.env.SAMPLE_RESPONSES){
  const input=path=>read(process.env.SAMPLE_RESPONSES+'/'+path.split('/').at(-1),'utf8');
  const raw=input(page),root=input('base');
  const {catalog}=setup(spec(page),'lod-scene','#xr-button');
  const html=correction(page,root,Buffer.from(raw),catalog).body.toString();
  test('hash-check each calibrated scale and draw strategy',()=>{
    for (const scale of ['0.25','0.375','0.5','0.75','1']) for (const encoder of ['direct','bundle']){
      const {catalog}=setup(spec(page),'lod-benchmark','#xr-button',scale,encoder);
      for(const key of [page,renderer]){
        const data=Buffer.from(input(key));
        const result=correction(key,root,data,catalog);
        assert.equal(result.proof.corrected,catalog[key].after);
        if(key===page)assert(result.body.includes('layerInit.scaleFactor = '+scale+';'));
        else assert(result.body.includes('const useBundle = '+(encoder==='bundle')+';'));
      }
    }
  });
  test('preserve score functions, camera overrides, shader program and shape positions',()=>{
    for(const [a,b] of [['function evaluateBenchmarkWindow','function createLaserMesh'],['function applyBenchmarkViewOverrides','function renderMotionAndDepth'],['const SHAPE_DEFINITIONS','class RippleAnimator']]){
      const i=raw.indexOf(a),j=raw.indexOf(b,i+1);
      assert(i>=0&&j>i,a+' '+b);
      assert.ok(html.includes(raw.slice(i,j)));
    }
    assert.throws(()=>correction(page,root,Buffer.from(raw+' '),catalog),/Unverified/);
  });
  test('lower LOD index range, finite geometry, and expected ripple workload',()=>{
    const code=input('js/render/geometry/primitive-stream.js').split('export class PrimitiveStream')[1].split('export class GeometryBuilderBase')[0];
    const create=html.slice(html.indexOf('function normalizeVector'),html.indexOf('function createSelectionScene'));
    const shapes=html.split('const shapePrimitives = ')[1].split(';')[0];
    const result=vm('class PrimitiveStream'+code+'\n'+create+'\n'+shapes,{vec3:{fromValues:(...x)=>x},targetRenderer:{},createRipplePrimitive:(r,s)=>s});
    const stats=Array.from(result,s=>{
      assert(s._vertices.every(Number.isFinite));
      assert(s._indices.every(i=>i>=0&&i<s._vertices.length/8));
      return [s._vertices.length/8,s._indices.length/3,Math.ceil(s._vertices.length/1024)];
    });
    assert.equal(stats.slice(0,2).reduce((x,s)=>x+s[1],0),23808);
    assert.equal(stats.length,9);
    assert.equal(stats.slice(0,2).reduce((x,s)=>x+s[2],0),97);
    assert.equal(stats.reduce((x,s)=>x+s[2],0),456);
  });
  for (const encoderName of ['bundle','direct']){
  test(encoderName+' two passes reuse shared uniforms and one submission, invalidate on mesh substitution',()=>{
    const {catalog}=setup(spec(page),'lod-scene','#xr-button','0.75',encoderName);
    const script=correction(renderer,root,Buffer.from(input(renderer)),catalog).body.toString();
    const C=vm('class GPURenderer'+script.split('export class GPURenderer')[1]+'\nGPURenderer');
    const r=Object.create(C.prototype);
    const model={bindGroup:{}}, material={}, frames=[{bindGroup:'left'},{bindGroup:'right'}];
    const events=[], drawCommands=()=>({setPipeline(){},setBindGroup(i,g){if(i===0)events.push(g)},setVertexBuffer(){},setIndexBuffer(){},drawIndexed(n){events.push('draw'+n)}});
    const encoder={beginRenderPass(d){events.push(d.colorAttachments[0].resolveTarget);return {...drawCommands(),setViewport(){},executeBundles(){events.push('execute')},end(){}}},finish(){return {}}};
    const obj={_activeFrameId:1,worldMatrix:new Float32Array(16)};
    const geo={_activeFrameId:1,_pipeline:{},_instances:[obj],_elementCount:27,_indexBuffer:{_buffer:{}},_attributeBuffers:[]};
    Object.assign(r,{_device:{
      queue:{submit(){events.push('submit')},writeBuffer(){events.push('write')}},
      createRenderBundleEncoder(d){assert.equal(d.sampleCount,4);return {...drawCommands(),finish(){return {}}}}
    },_getFrameUniform:i=>frames[i],_getModelUniform:()=>model,_sampleCount:4,_frameId:1,
    _writeFrameUniformForView(){},_renderPrimitives:[[geo]],_getMsaaAttachment:()=>({view:{}}),
    _createMaterialBindGroup:()=>material,_getViewAttachmentSize:()=>({width:960,height:1080})});
    function run(){
      events.length=0;
      r._xrEncoder=encoder;
      r._drawViewsOneByOne([{_colorView:'L'},{_colorView:'R'}]);
      assert.equal(events.filter(x=>x==='submit').length,1);
      assert.equal(events.filter(x=>x==='L'||x==='R').join(''),'LR');
      assert.equal(r._xrEncoder,null);
    }
    run();
    assert.deepEqual(events.filter(e=>['write','left','right','draw27'].includes(e)),['write','left','draw27','right','draw27']);
    run();
    const bundle=encoderName!=='direct';
    assert.equal(events.includes('write'),false);
    assert.equal(events.includes('execute'),bundle);
    assert.equal(events.includes('left'),!bundle);
    obj.worldMatrix[1]=1;
    geo._indexBuffer._buffer={};
    run();
    assert.equal(events.includes('write'),true);
    assert.equal(events.includes('left'),true);
  });
  }
}
