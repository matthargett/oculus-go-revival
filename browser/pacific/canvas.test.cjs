// SPDX-License-Identifier: BSD-3-Clause
const fs = require('node:fs');
const test = require('node:test');
const assert = require('node:assert/strict');
const vm = require('node:vm');

async function exercise(format, stale = false) {
  const html = fs.readFileSync(require('node:path').join(__dirname,'index.html'),'utf8');
  const code = html.slice(html.indexOf('async function canvasReadback'),html.indexOf('async function adapter('));
  let result, green;
  const pixels = f => {
    const a = new Uint8Array(128*64*4);
    for(const x of [32,96]) {
      const i=4*(32*128+x);
      const inScissor = x>=green && x<green+64;
      a[i+(inScissor?1:(f==='bgra8unorm'?2:0))]=255;
      a[i+3]=255;
    }
    return a;
  };
  const ctx = {configure(){},unconfigure(){},getCurrentTexture:()=>({createView(){}})};
  const copy = {drawImage(){},getImageData:()=>({data:pixels('rgba8unorm')})};
  const d = {
    createShaderModule(){}, pushErrorScope(){}, popErrorScope:async()=>null,
    createRenderPipelineAsync(){}, queue:{submit(){}},
    createBuffer:()=>({mapAsync:async()=>{},getMappedRange:()=>pixels(format).buffer,unmap(){},destroy(){}}),
    createCommandEncoder:()=>({finish(){},copyTextureToBuffer(){},beginRenderPass:()=>({
      setPipeline(){},setScissorRect(x){green=stale?0:x;},draw(){},end(){}
    })})
  };
  const sandbox = {d,note:(...report)=>{result=report;},output:{},
    navigator:{gpu:{getPreferredCanvasFormat:()=>format}},
    document:{body:{insertBefore(){}},createElement:()=>({getContext:t=>t==='2d'?copy:ctx})},
    GPUTextureUsage:{RENDER_ATTACHMENT:1,COPY_SRC:2},GPUBufferUsage:{COPY_DST:1,MAP_READ:2},
    GPUMapMode:{READ:1},requestAnimationFrame:f=>setImmediate(f)};
  await vm.runInNewContext(code+'\ncanvasReadback("test",d);',sandbox);
  return result.join(':');
}
for(const format of ['bgra8unorm','rgba8unorm']) {
  test('texture and 2D readbacks agree on alternating halves for '+format,async()=>{
    assert.equal(await exercise(format),'test:canvas:'+format+':texture:true,true:2d:true,true:validation:clean');
  });
  test('a frozen second frame fails for '+format,async()=>{
    assert.equal(await exercise(format,true),'test:canvas:'+format+':texture:true,false:2d:true,false:validation:clean');
  });
}
