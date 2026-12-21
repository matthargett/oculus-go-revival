// SPDX-License-Identifier: BSD-3-Clause
// Optional Dawn readback check using synthetic stereo targets, no browser.
// Run with a trusted local Dawn Node module. See PROJECTION.md.
const path=require('node:path');
const binary=process.argv[2];
if(!binary||!path.isAbsolute(binary)||path.basename(binary)!=='dawn.node')
  throw Error('Supply an absolute path to a local dawn.node');
const {create,globals}=require(binary);
const assert=require('node:assert/strict');
const vm=require('node:vm');
const fs=require('node:fs');
Object.assign(global,globals);
const size=64;
const U=GPUTextureUsage;
const units=new Float32Array([1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1]);
class XRRigidTransform {
  constructor(z=0){
    this.matrix=units.slice();
    this.inverse={matrix:units.slice()};this.inverse.matrix[14]=-z;
  }
}
const views=['left','right'].map(eye=>({eye,transform:new XRRigidTransform(),projectionMatrix:units}));
const script=fs.readFileSync(path.join(__dirname,'compose.js'),'utf8');
const RED=[255,0,0,255],GREEN=[0,255,0,255],BLUE=[0,0,255,255];
function upload(queue,texture,z,width,height,rgba,y=0){
  const data=new Uint8Array(width*height*4);
  for(let i=0;i<width*height;i++)data.set(rgba,4*i);
  queue.writeTexture({texture,origin:[0,y,z]},data,{bytesPerRow:width*4},[width,height,1]);
}
async function run(device,kind,custom=false){
  const scope={console,location:{origin:'http://127.0.0.1:37919',pathname:'/'+('0'.repeat(36))+'/webgpu/'+kind+'-layer.html'},XRRigidTransform,GPUTextureUsage,GPUBufferUsage};
  const colorFormat='rgba8unorm';
  const texture=device.createTexture({size:[size,size,2],format:colorFormat,usage:U.RENDER_ATTACHMENT|U.COPY_DST|U.COPY_SRC});
  for(let i=0;i<2;i++){
    upload(device.queue,texture,i,size,size,[0,0,0,0]);
    upload(device.queue,texture,i,size,1,BLUE,size/2+1);
    upload(device.queue,texture,i,size,1,[0,0,128,128],size/2+2);
  }
  class Binding{
    createProjectionLayer(){return this.projection={destroy(){}};}
    getViewSubImage(proj,view){
      assert.equal(proj,this.projection);
      return {viewport:{x:0,y:0,width:size,height:size},colorTexture:texture,
          getViewDescriptor:()=>({dimension:'2d',baseArrayLayer:view.eye==='left'?0:1,arrayLayerCount:1})};
    }
  }
  class Session extends EventTarget{
    requestAnimationFrame(cb){this.cb=cb;}
    updateRenderState(options){this.state=options;}
    async end(){this.dispatchEvent(new Event('end'));}
  }
  device.queue.copyExternalImageToTexture=(src,dst,extent)=>upload(device.queue,dst.texture,dst.origin.z,extent.width,extent.height,src.rgba);
  scope.XRGPUBinding=Binding;
  scope.self=scope.top=scope.window=scope;
  vm.runInNewContext(script,scope);
  const session=new Session();
  const binding=new scope.XRGPUBinding(session,device);
  const projection=custom?null:binding.createProjectionLayer();
  const cube=kind==='cube';
  const init={space:{},viewPixelWidth:16,viewPixelHeight:16,textureUsage:U.RENDER_ATTACHMENT|U.COPY_DST,
    colorFormat,isStatic:true,transform:new XRRigidTransform(kind==='quad'?-2:0),orientation:{w:1},
    layout:cube?'stereo':'stereo-top-bottom'};
  if(kind==='quad')Object.assign(init,{width:2,height:1});
  if(kind==='cylinder')Object.assign(init,{radius:2,centralAngle:Math.PI/3,aspectRatio:2});
  if(kind==='equirect')Object.assign(init,{radius:10,centralHorizontalAngle:2*Math.PI,upperVerticalAngle:Math.PI/2,lowerVerticalAngle:-Math.PI/2});
  const layer=binding['create'+kind[0].toUpperCase()+kind.slice(1)+'Layer'](init);
  assert.ok(layer.needsRedraw);
  session.updateRenderState({layers:custom?[layer]:[layer,projection]});
  assert.equal(session.state.layers.length,1);
  const frame={session,getViewerPose:()=>({views})};
  const draw=()=>{
    if(!layer.needsRedraw)return;
    for(const {eye} of views){
      const sub=binding.getSubImage(layer,frame,eye);
      for(let i=0;i<(cube?6:1);i++){
        const rgba=cube&&i!==5?BLUE:eye==='left'?RED:GREEN;
        device.queue.copyExternalImageToTexture({rgba},{texture:sub.colorTexture,origin:{z:sub.getViewDescriptor().baseArrayLayer+i}},{width:16,height:16});
      }
    }
  };
  session.requestAnimationFrame(draw);session.cb(0,frame);
  await device.queue.onSubmittedWorkDone();
  for(let i=0;i<100&&layer.needsRedraw;i++)await new Promise(r=>setTimeout(r,10));
  assert.equal(scope.__pacificProjection.errors.length,0);
  assert.equal(layer.needsRedraw,false);
  assert.equal(scope.__pacificProjection.validated,1);
  const rows=device.createBuffer({size:2*size*256,usage:GPUBufferUsage.MAP_READ|GPUBufferUsage.COPY_DST});
  const enc=device.createCommandEncoder();
  enc.copyTextureToBuffer({texture},{buffer:rows,bytesPerRow:256,rowsPerImage:size},[size,size,2]);
  device.queue.submit([enc.finish()]);await rows.mapAsync(GPUMapMode.READ);
  const pixels=new Uint8Array(rows.getMappedRange());
  for(let i=0;i<2;i++){
    const sample=(x,y)=>Array.from(pixels.slice(4*x+256*(i*size+y),4*x+256*(i*size+y)+4));
    const color=i===0?RED:GREEN;
    assert.deepEqual(sample(32,32),color);
    assert.deepEqual(sample(32,33),custom?color:BLUE);
    assert.deepEqual(sample(32,34),custom?color:i===0?[127,0,128,255]:[0,127,128,255]);
    if(kind==='quad'||kind==='cylinder')assert.deepEqual(sample(4,32),[0,0,0,0]);
  }
  session.requestAnimationFrame(draw);session.cb(16,frame);
  await device.queue.onSubmittedWorkDone();
  assert.equal(scope.__pacificProjection.copies,cube?12:2);
  assert.equal(scope.__pacificProjection.submitted,2);
  rows.unmap();rows.destroy();texture.destroy();await session.end();
  console.log(kind,custom?'no-grid':'grid','OK',JSON.stringify(scope.__pacificProjection));
}
(async()=>{
  const gpu=create([]);
  const adapter=await gpu.requestAdapter();
  console.log(adapter.info.vendor,adapter.info.architecture,adapter.info.device,adapter.info.description);
  const d=await adapter.requestDevice();
  for(const kind of ['quad','cylinder','equirect','cube'])for(const custom of [false,true])await run(d,kind,custom);
  d.destroy();
})().catch(e=>{console.error(e);process.exitCode=1});
