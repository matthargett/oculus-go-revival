// SPDX-License-Identifier: BSD-3-Clause
import {test} from 'node:test';
import assert from 'node:assert/strict';
import {readFileSync} from 'node:fs';
import {runInNewContext} from 'node:vm';
import {configureGPU,clusteredGrid,interleaved,stripGrid} from './gpu-workload.mjs';
import {correction} from './fixes.mjs';
import {spec} from './controls.mjs';
import {setup} from './lod.mjs';

const page='webgpu/input-selection-benchmark.html';
const setupNative=(encoder='bundle')=>setup(spec(page),'lod-benchmark','', '1',encoder,'original','two');

test('expand restart strips to every original triangle in exact row order',()=>{
  for(const [w,h] of [[320,160],[512,96],[320,112],[5,3]]){
    const data=stripGrid(w,h), stride=w+1;
    assert.equal(data.length,(2*stride+1)*h);
    let cursor=0;
    for(let y=0;y<h;++y){
      for(let x=0;x<w;++x){
        const i=y*stride+x;
        const a=data[cursor],b=data[cursor+1],c=data[cursor+2],d=data[cursor+3];
        // Even triple, then odd triple with the first two vertices swapped.
        assert.deepEqual([a,b,c,c,b,d],[i,i+stride,i+1,i+1,i+stride,i+stride+1]);
        cursor+=2;
      }
      cursor+=2;
      assert.equal(data[cursor++],65535);
    }
    assert.equal(cursor,data.length);
  }
  assert.throws(()=>stripGrid(255,255));
});

test('tile reorders complete triangles and preserves winding',()=>{
  for(const [w,h] of [[320,160],[512,96],[320,112],[5,3]]){
    const seen=new Set();
    clusteredGrid({pushTriangle(i,j,k){
      const second=j===i+w;
      assert.equal(j,i+w+(second?0:1));
      assert.equal(k,i+(second?w+1:1));
      const start=i-(second?1:0);
      assert(start>=0&&Math.floor(start/(w+1))<h&&start%(w+1)<w);
      const id=2*start+(second?1:0);
      assert(!seen.has(id));
      seen.add(id);
    }},w,h);
    assert.equal(seen.size,2*w*h);
  }
});

test('coalesce identical interleaved buffer bindings only',()=>{
  const buffer={_buffer:{}};
  const a=[0,12,20].map(offset=>({buffer,attrib:{_stride:32,_byteOffset:offset}}));
  assert(interleaved(a));
  assert(!interleaved(a.slice(1)));
  assert(!interleaved([a[0],a[1],{...a[2],buffer:{_buffer:{}}}]));
  assert(!interleaved([a[0],a[1],{...a[2],attrib:{_stride:64}}]));
  assert(!interleaved(a.map(a=>({...a,buffer:null}))));
  assert(!interleaved(a.map(a=>({...a,buffer:{}}))));
});

test('refuse mismatched source, direct encoding and unknown controls',()=>{
  const bad=setupNative();
  bad.catalog[page].after='not a pinned diagnostic';
  assert.throws(()=>configureGPU(bad,'tile'));
  assert.throws(()=>configureGPU(setupNative('direct'),'reuse'));
  assert.throws(()=>configureGPU(setupNative(),'other'));
  assert.throws(()=>configureGPU(setupNative(),'profile-split'));
});

if(process.env.SAMPLE_RESPONSES){
  const read=key=>readFileSync(process.env.SAMPLE_RESPONSES+'/'+key.split('/').at(-1));
  const root=read('base').toString();
  function apply(mode){
    const run=setupNative();
    configureGPU(run,mode);
    return run.assets.map(key=>correction(key,root,read(key),run.catalog).body.toString());
  }
  test('BGRA changes only the requested XR color format',()=>{
    const [base,gpu]=apply('combined');
    for(const mode of ['bgra-combined','profile-bgra-combined']){
      const [html,renderer]=apply(mode);
      assert.equal(html,base.replace('let colorFormat = binding.getPreferredColorFormat();',
                                    "let colorFormat = 'bgra8unorm';"));
      assert.equal(renderer,gpu);
    }
  });
  test('digest-pinned controls leave shaders and view matrices intact',()=>{
    const [basePage,baseRenderer]=apply('profile');
    for(const mode of ['split','split-combined','split-clustered','tile','profile-tile','profile-resolve','reuse','compact','combined','clustered',
                       'profile-combined','profile-clustered','no-msaa','no-ripple']){
      const [html,renderer]=apply(mode);
      assert.equal(html.slice(0,html.indexOf('function pushParametricSurface')),
                   basePage.slice(0,basePage.indexOf('function pushParametricSurface')));
      assert.equal(html.slice(html.indexOf('function createRuffledSpherePrimitive')),
                   basePage.slice(basePage.indexOf('function createRuffledSpherePrimitive')));
      assert.equal(renderer.slice(0,renderer.indexOf('_vertexBufferLayoutForPrimitive')),
                   baseRenderer.slice(0,baseRenderer.indexOf('_vertexBufferLayoutForPrimitive')));
    }
  });
  test('strip changes only ripple indexing, keeping shader source and benchmark updates',()=>{
    const [base]=apply('profile');
    for(const mode of ['strip','strip-combined','split-strip','profile-strip-combined']){
      const [html,renderer]=apply(mode);
      assert.equal(html.slice(0,html.indexOf('const indices = stream._gridShape')),
                   base.slice(0,base.indexOf('const indices = new Uint16Array(stream._indices)')));
      assert.equal(html.slice(html.indexOf('function createRuffledSpherePrimitive')),
                   base.slice(base.indexOf('function createRuffledSpherePrimitive')));
      assert(renderer.includes("stripIndexFormat: renderPrimitive._strip ? 'uint16' : undefined"));
      assert(renderer.includes("key = 'strip:' + key;"));
    }
  });

  test('submit both full-resolution eyes in order within a single synchronous call',()=>{
    for(const mode of ['split','split-combined','split-clustered']){
      const [,src]=apply(mode);
      const draw=runInNewContext('({'+src.slice(src.indexOf('  _drawViewsOneByOne(views) {'),
          src.indexOf('  _drawViewInstanced(views) {'))+'})._drawViewsOneByOne');
      const events=[],dest=[{index:0},{index:1}];
      const views=dest.map(v=>({_colorView:v,viewport:{x:0,y:0,width:1280,height:1440}}));
      const encode=id=>({
        beginRenderPass(d){
          events.push('resolve '+d.colorAttachments[0].resolveTarget.index);
          return {setViewport(){},end(){events.push('end '+id);}};
        },
        finish(){return id;},
      });
      const ctx={_sampleCount:4,_prepareStereo(){events.push('prepare');},
        _getFrameUniform:i=>({bindGroup:views[i]}),
        _writeFrameUniformForView(v,i){assert.equal(v,views[i]);},
        _getViewAttachmentSize:v=>v.viewport,
        _msaaDepthAttachments:[],_msaaColorAttachments:[],_getMsaaAttachment:()=>({view:{}}),_xrEncoder:encode(0),
        _encodeStereo(p,frame,i){assert.equal(frame,views[i]);events.push('draw '+i);},
        _device:{createCommandEncoder:()=>encode(1),queue:{submit([id]){events.push('submit '+id);}}}};
      assert.equal(draw.call(ctx,views),undefined);
      assert.deepEqual(events,['prepare','resolve 0','draw 0','end 0','submit 0',
                              'resolve 1','draw 1','end 1','submit 1']);
    }
  });
  test('reuse clears both passes and resolves to distinct views, even for changing extents',()=>{
    const [,src]=apply('reuse');
    const draw=runInNewContext('({'+src.slice(src.indexOf('  _drawViewsOneByOne(views) {'),
        src.indexOf('  _drawViewInstanced(views) {'))+'})._drawViewsOneByOne');
    for(const width of [1280,1200]){
      const passes=[],colors=[],depths=[],dest=[{},{}];
      const views=dest.map((v,i)=>({_colorView:v,viewport:{x:0,y:0,width:i?width:1280,height:1440}}));
      const ctx={_sampleCount:4,_prepareStereo(){},_getFrameUniform(){return {};},_writeFrameUniformForView(){},
        _getViewAttachmentSize:v=>v.viewport,_msaaColorAttachments:colors,_msaaDepthAttachments:depths,
        _getMsaaAttachment:(set,slot,width,height)=>set[slot]??={width,height,view:{}},
        _xrEncoder:{beginRenderPass(d){passes.push(d);return {setViewport(){},end(){}};},finish(){}},
        _encodeStereo(){},_device:{queue:{submit(){}}}};
      draw.call(ctx,views);
      assert.equal(passes.length,2);
      assert.equal(colors.length,width===1280?1:2);
      assert.equal(depths.length,colors.length);
      for(const [i,p] of passes.entries()){
        const a=p.colorAttachments[0];
        assert.equal(a.loadOp,'clear');assert.equal(a.storeOp,'discard');
        assert.equal(a.resolveTarget,dest[i]);assert.equal(a.view,colors[i%colors.length].view);
        assert.equal(p.depthStencilAttachment.depthStoreOp,'discard');
        assert.equal(p.depthStencilAttachment.depthLoadOp,'clear');
      }
    }
  });
  test('frame uploads are elided only for identical content on the same destination',()=>{
    const [,src]=apply('compact');
    const write=runInNewContext('({'+src.slice(src.indexOf('  _writeFrameUniformForView(view, viewIndex, frameUniform) {'),
        src.indexOf('  _writeViewInstancingFrameUniform(views, frameUniform) {'))+'})._writeFrameUniformForView');
    const sent=[];
    const ctx={_device:{queue:{writeBuffer(buffer){sent.push(buffer);}}},_frameData:new Float32Array(44),
      _cameraPositions:[[1,2,3],[1,2,3]],_globalLightDir:[1,2,3],_globalLightColor:[1,1,1]};
    const view={projectionMatrix:new Float32Array(16),viewMatrix:new Float32Array(16)};
    const a={buffer:1},b={buffer:2};
    write.call(ctx,view,0,a);write.call(ctx,view,1,b);
    write.call(ctx,view,0,a);write.call(ctx,view,1,b);
    view.viewMatrix[5]=1;
    write.call(ctx,view,0,a);write.call(ctx,view,1,b);
    assert.deepEqual(sent,[1,2,1,2]);
  });
}
