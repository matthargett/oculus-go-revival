// SPDX-License-Identifier: BSD-3-Clause
const vm = require('node:vm');
const test = require('node:test');
const assert = require('node:assert/strict');
const path = require('node:path');
const html = require('node:fs').readFileSync(path.join(__dirname, 'index.html'), 'utf8');
const script = html.split('<script>')[1].split('</script>')[0];

async function run({gpu,xr,XRGPUBinding} = {}) {
  const result = [], text = {textContent:''}, button = {disabled:true};
  const context = {
    navigator: {userAgent:'Chrome/162.0.0.0',gpu,xr},
    location: new URL('http://127.0.0.1:8081/page/'),
    document: {body:{insertBefore(){}},querySelector:s=>s==='pre'?text:button,
               createElement:()=>({getContext:()=>null})},
    isSecureContext:true, XRGPUBinding,
    console:{log:()=>{}},fetch:async url=>result.push(url.replace('record/','')),
    setTimeout:(f,t)=>setTimeout(f,t).unref(), clearTimeout,
    GPUBufferUsage:{STORAGE:1,COPY_SRC:2,COPY_DST:4,MAP_READ:8}, GPUMapMode:{READ:1}
  };
  await vm.runInNewContext(script+'\n',context);
  await new Promise(resolve=>setImmediate(resolve));
  assert.equal(result.at(-1),'complete');
  return {result,button};
}

test('secure origin with no APIs cannot pass', async () => {
  const {button,result}=await run();
  assert.ok(button.disabled);
  assert.ok(result.includes('secure:true:gpu:false:xr:false:binding:undefined'));
});

test('WebXR and a binding with no adapter cannot pass', async () => {
  const {button,result}=await run({
    gpu:{requestAdapter:async()=>null},xr:{isSessionSupported:async()=>true},
    XRGPUBinding:class Binding{}
  });
  assert.ok(button.disabled);
  for(const name of ['default','compatibility','xr'])assert.ok(result.includes(name+':null'));
});

test('denied adapter does not suppress remaining checks',async () => {
  const {button,result}=await run({gpu:{requestAdapter:async opts=>{
    if(!opts.featureLevel) throw Error('denied');
    return null;
  }}});
  assert.ok(button.disabled);
  assert.ok(result.includes('default:Error:denied'));
  assert.ok(result.includes('compatibility:null'));
});

function syntheticGPU(word, rendered=[]) {
  return {getPreferredCanvasFormat:()=>"rgba8unorm",requestAdapter:async () => ({
    info:{vendor:'mock'}, limits:{maxTextureDimension2D:8192},
    requestDevice:async()=>({
      createBuffer:()=>({unmap(){},destroy(){},mapAsync:async()=>{},
        getMappedRange:()=>new Uint32Array([word]).buffer}),
      pushErrorScope(){},popErrorScope:async()=>null,
      createShaderModule(){},createBindGroup(){},
      createComputePipelineAsync:async()=>({getBindGroupLayout(){}}),
      createCommandEncoder:()=>({beginRenderPass:({colorAttachments})=>({
        end:()=>rendered.push(colorAttachments[0].view)
      }),beginComputePass:()=>({
        setPipeline(){},setBindGroup(){},dispatchWorkgroups(){},end(){}
      }),copyBufferToBuffer(){},finish(){}}),
      queue:{submit(){}},destroy(){}
    })
  })};
}

test('wrong WGSL result keeps immersive entry disabled',async()=>{
  const {button,result}=await run({gpu:syntheticGPU(0),xr:{isSessionSupported:async()=>true},
    XRGPUBinding:class Binding{}});
  assert.ok(button.disabled);
  assert.ok(result.includes('default:wgsl-readback:false:'));
});

test('a successful readback never auto-starts or reports a session',async()=>{
  let entered=false;
  const {button,result}=await run({gpu:syntheticGPU(0x46525852),
    xr:{isSessionSupported:async()=>true,requestSession:()=>{entered=true;}},
    XRGPUBinding:class Binding{}});
  assert.ok(!button.disabled);
  assert.equal(entered,false);
  assert.ok(result.includes('xr:wgsl-readback:true:'));
  assert.ok(result.includes('session:requires-user-gesture'));
  assert.ok(!result.includes('session:created'));
});

test('permission denial stays a distinct session result',async()=>{
  const {button,result}=await run({gpu:syntheticGPU(0x46525852),xr:{
    isSessionSupported:async()=>true,
    requestSession:async()=>{throw Error('denied');}
  },XRGPUBinding:class Binding{}});
  await button.onclick();
  await new Promise(resolve=>setImmediate(resolve));
  assert.ok(result.includes('session:Error:denied'));
  assert.ok(!result.includes('session:created'));
});

test('manual session submits both view descriptors for every stereo frame',async()=>{
  const rendered=[];
  let closes=0;
  const session={
    requestReferenceSpace:async name=>assert.equal(name,'local'),
    updateRenderState:({layers})=>assert.equal(layers.length,1),
    requestAnimationFrame:f=>queueMicrotask(()=>f(0,{
      getViewerPose:()=>({views:[{eye:'left'},{eye:'right'}]})
    })),
    end:async()=>{closes++;}
  };
  class Binding {
    getPreferredColorFormat(){return 'rgba8unorm';}
    createProjectionLayer({colorFormat}){assert.equal(colorFormat,'rgba8unorm');return {};}
    getViewSubImage(layer,view){
      return {getViewDescriptor:()=>view.eye,colorTexture:{createView:d=>d}};
    }
  }
  const {button,result}=await run({gpu:syntheticGPU(0x46525852,rendered),xr:{
    isSessionSupported:async()=>true,
    requestSession:async(mode,init)=>{
      assert.equal(mode,'immersive-vr');
      assert.deepEqual([...init.requiredFeatures],['webgpu']);
      return session;
    }
  },XRGPUBinding:Binding});
  await button.onclick();
  await new Promise(resolve=>setImmediate(resolve));
  assert.equal(closes,1);
  assert.deepEqual(rendered,Array(30).fill(['left','right']).flat());
  assert.ok(result.includes('session:30-stereo-submissions'));
});
