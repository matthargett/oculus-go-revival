// SPDX-License-Identifier: BSD-3-Clause
import {test} from 'node:test';
import assert from 'node:assert/strict';
import {readFileSync as read,mkdtempSync,rmSync} from 'node:fs';
import {tmpdir} from 'node:os';
import {join} from 'node:path';
import {configureLocalDepth,validDepth} from './local-depth.mjs';
import {configureDrawReuse} from './reuse-draws.mjs';
import {configureQuality} from './quality.mjs';
import {configureCapture} from './quality-capture.mjs';
import {configureMinute} from './gpu-sustain.mjs';
import {configureGPU} from './gpu-workload.mjs';
import {configureRoom} from './room.mjs';
import {configureCull} from './cull.mjs';
import {correction} from './fixes.mjs';
import {setup} from './lod.mjs';
import {spec} from './controls.mjs';

const page='webgpu/input-selection-benchmark.html';
const setupRun=()=>setup(spec(page),'lod-benchmark','#xr-button','1','bundle','original','two');
test('depth diagnostics need native grid, paired views and expected samples',()=>{
  assert.throws(()=>configureLocalDepth(setupRun()));
  const ok={views:48,format:'depth24plus',samples:4};
  assert(validDepth(ok,4,24));
  assert(!validDepth(ok,1,24));
  assert(!validDepth(ok,4,25));
  assert(!validDepth({...ok,views:49},4,24));
  assert(!validDepth({...ok,format:'depth16unorm'},4,24));
});

function build(samples,mode){
  const run=setupRun(),pass=mode==='profile'? 'profile-queue':'combined';
  configureGPU(run,pass);
  if(mode==='minute')configureMinute(run,pass);
  configureQuality(run,'47','6',pass,'balanced');
  if(samples===1)run.aa=1;
  if(mode==='capture'){
    const dir=mkdtempSync(join(tmpdir(),'pacific-depth-'));
    try{configureCapture(run,join(dir,'samples'));}finally{rmSync(dir,{recursive:true});}
  }
  configureRoom(run,'lean');
  configureDrawReuse(run);
  configureCull(run);
  const fixture=name=>read(join(process.env.SAMPLE_RESPONSES,name));
  const transform=name=>correction(name,fixture('base').toString(),fixture(name.split('/').at(-1)),run.catalog).body.toString();
  const renderer=transform(run.assets[1]);
  const source=transform(page);
  assert.match(source,/layerInit.depthStencilFormat = 'depth24plus'/);
  configureLocalDepth(run);
  assert.equal(renderer,transform(run.assets[1]));
  const html=transform(page);
  assert.doesNotMatch(html,/layerInit.depthStencilFormat/);
  assert.match(html,/let depthView = localDepthView\(renderer,subImage\)/);
  assert.equal(html.includes('if (!benchmarkSession) layerInit.textureUsage'),mode!=='capture');
  return {html,renderer};
}

if(process.env.SAMPLE_RESPONSES)for(const samples of [1,4]){
  test('use a local '+samples+'x depth attachment with distinct stereo output',()=>{
    for(const mode of ['score','capture','minute','profile']){
      const {html,renderer}=build(samples,mode),self={};
      const init=html.slice(html.indexOf('(function startLocalDepth'),html.indexOf('if (spaceWarpEnabled || viewInstancingEnabled)'));
      const start=new Function('self','binding','spaceWarpEnabled','viewInstancingEnabled',init);
      for(const args of [[{usesDepthValues:true},false,false],[{},true,false],[{},false,true]])
        assert.throws(()=>start(self,...args));
      start(self,{usesDepthValues:false},false,false);
      start(self,{},false,false);
      assert.equal(self.__localDepth.samples,samples);
      const depth=new Function('self',html.slice(html.indexOf('function localDepthView'),html.indexOf('function drawXRFrame'))+';return localDepthView;')(self);
      const Renderer=new Function('GPUTextureUsage','return class GPURenderer'+renderer.split('export class GPURenderer')[1])({RENDER_ATTACHMENT:1});
      const passes=[],textures=[];
      const r=Object.assign(Object.create(Renderer.prototype),{
        _sampleCount:samples,_depthFormat:'depth24plus',_colorFormat:'rgba8unorm',
        _prepareStereo(){},_getFrameUniform(){return {};},_writeFrameUniformForView(){},
        _msaaDepthAttachments:[],_msaaColorAttachments:[],_encodeStereo(){},
        _device:{createTexture(d){textures.push(d);return {createView:()=>({format:d.format})};},queue:{submit(){}}}
      });
      const sub={colorTexture:{width:1280,height:1440,depthOrArrayLayers:2}};
      assert.throws(()=>depth(r,{...sub,depthStencilTexture:{}}));
      assert.throws(()=>depth(r,{colorTexture:{width:640,height:720,depthOrArrayLayers:2}}));
      const dest=[{},{}];
      for(let i=0;i<2;i++){
        const views=dest.map(v=>({_colorView:v,_depthView:depth(r,sub),viewport:{x:0,y:0,width:1280,height:1440}}));
        r._xrEncoder={beginRenderPass(d){passes.push(d);return {setViewport(){},end(){}};},finish(){}};
        r._drawViewsOneByOne(views);
      }
      assert(validDepth(self.__localDepth,samples,2));
      assert.equal(passes.length,4);
      const depths=textures.filter(d=>d.format==='depth24plus');
      assert.equal(depths.length,1);
      assert.equal(depths[0].sampleCount,samples);
      assert.deepEqual(depths[0].size,[1280,1440,1]);
      for(const [i,p] of passes.entries()){
        const a=p.colorAttachments[0],d=p.depthStencilAttachment;
        assert.equal(samples===4?a.resolveTarget:a.view,dest[i%2]);
        assert.equal(d.view,r._msaaDepthAttachments[0].view);
        assert.equal(d.depthLoadOp,'clear');
        assert.equal(d.depthStoreOp,'discard');
        assert.equal(d.depthClearValue,1);
      }
    }
  });
}
