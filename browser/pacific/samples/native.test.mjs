// SPDX-License-Identifier: BSD-3-Clause
import {test} from 'node:test';
import assert from 'node:assert/strict';
import {readFileSync} from 'node:fs';
import vm from 'node:vm';

function fixture(){
  class XRSession{
    requestAnimationFrame(callback){this.cb=callback;}
  }
  class XRWebGLBinding{
    getViewSubImage(){return {colorTexture:texture,viewport:{x:0,y:0,width:48,height:30}};}
  }
  const ext={framebufferTextureMultiviewOVR(){}};
  class WebGL2RenderingContext{
    FRAMEBUFFER=1; DRAW_FRAMEBUFFER=2; READ_FRAMEBUFFER=3; COLOR_ATTACHMENT0=4;
    FRAMEBUFFER_COMPLETE=5; READ_FRAMEBUFFER_BINDING=6;
    getExtension(){return ext;}
    bindFramebuffer(target,fb){if(target===3)this.read=fb;}
    createFramebuffer(){return {};}
    deleteFramebuffer(){}
    getParameter(){return this.read;}
    checkFramebufferStatus(){return 5;}
    framebufferTextureLayer(target,attachment,t,level,layer){
      if(target===3){assert.equal(t,texture);this.eye=layer;}
    }
    readPixels(x,y,w,h,format,type,data){
      for(let i=0;i<w;i++)data[i*4]=i+this.eye;
    }
    getError(){return 0;}
    drawElements(){}
  }
  const texture={},session=new XRSession(),gl=new WebGL2RenderingContext();
  const sandbox={XRWebGLBinding,WebGL2RenderingContext,XRSession,performance,
    __xrSession:session,__xrprobe:{}};
  sandbox.self=sandbox.top=sandbox;
  vm.runInNewContext(readFileSync(new URL('./packed-observer.js',import.meta.url),'utf8'),sandbox);
  const color=new XRWebGLBinding().getViewSubImage().colorTexture;
  const mv=gl.getExtension('OVR_multiview2');
  const fb=gl.createFramebuffer(),saved=gl.createFramebuffer();
  gl.bindFramebuffer(gl.READ_FRAMEBUFFER,saved);
  gl.bindFramebuffer(gl.DRAW_FRAMEBUFFER,fb);
  const attach=(t=color,n=2)=>mv.framebufferTextureMultiviewOVR(gl.DRAW_FRAMEBUFFER,gl.COLOR_ATTACHMENT0,t,0,0,n);
  const draw=()=>{session.requestAnimationFrame(()=>gl.drawElements());session.cb();};
  return {gl,fb,saved,attach,draw,p:sandbox.__xrprobe.packed};
}

test('count draws on a real two-view XR attachment and read each layer independently',()=>{
  const {gl,saved,attach,draw,p}=fixture();
  attach();
  for(let i=0;i<21;i++)draw();
  assert.equal(p.nativeDraws,21);assert.equal(p.nativeFrames,21);
  assert.equal(p.reads.length,3);
  assert(p.reads.every(r=>r.distinct===48&&r.detail.every(n=>n===47)));
  assert.equal(gl.read,saved);
});

test('ignore detached, single-view, other framebuffer and non-XR textures',()=>{
  const {gl,fb,attach,draw,p}=fixture();
  attach({});draw();
  attach(undefined,1);draw();
  attach();gl.bindFramebuffer(gl.DRAW_FRAMEBUFFER,{});draw();
  gl.bindFramebuffer(gl.DRAW_FRAMEBUFFER,fb);
  gl.framebufferTextureLayer(gl.DRAW_FRAMEBUFFER,gl.COLOR_ATTACHMENT0,{},0,0);draw();
  assert.equal(p.nativeDraws,0);assert.equal(p.frames,0);
});
