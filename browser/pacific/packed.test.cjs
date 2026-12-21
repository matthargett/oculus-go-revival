// SPDX-License-Identifier: BSD-3-Clause
const fs = require('node:fs');
const test = require('node:test');
const assert = require('node:assert/strict');
const vm = require('node:vm');
async function run(fault) {
  const html = fs.readFileSync(require('node:path').join(__dirname,'index.html'),'utf8');
  const code = html.slice(html.indexOf('async function packedEyes('),html.indexOf('async function adapter('));
  let result, frames=0;
  const layers=[], packed=[], read=new Uint8Array(512), canvas=new Uint8Array(8);
  const ctx={configure(){},unconfigure(){},getCurrentTexture(){return {};}};
  function eye(x,y) {
    assert.equal(y,720);
    assert.ok(x===640||x===1920);
    return x===640?0:1;
  }
  const copy={
    drawImage(c,x,y,w,h,i){canvas.set(packed[eye(x,y)],4*i);},
    getImageData:()=>({data:canvas})
  };
  const d = {
    createTexture(desc){
      assert.deepEqual([...desc.size],[1280,1440,2]);
      return {createView:v=>v.baseArrayLayer,destroy(){}};
    },
    pushErrorScope(){},popErrorScope:async()=>null,queue:{submit(){frames++;}},
    createBuffer:()=>({mapAsync:async()=>{},getMappedRange:()=>read.buffer,unmap(){},destroy(){}}),
    createCommandEncoder:()=>({
      finish(){},
      beginRenderPass({colorAttachments:[{view,clearValue:v}]}){
        layers[view]=[255*v.r,255*v.g,255*v.b,255*v.a];
        return {end(){}};
      },
      copyTextureToTexture(src,dst,extent){
        assert.deepEqual([...extent],[1280,1440,1]);
        assert.equal(dst.origin[0],1280*src.origin[2]);
        if(fault==='freeze'&&frames===1&&src.origin[2]===1)return;
        packed[dst.origin[0]/1280]=layers[fault==='duplicate'?0:src.origin[2]];
      },
      copyTextureToBuffer(src,dst){
        read.set(packed[eye(...src.origin)],dst.offset);
      }
    })
  };
  const sandbox={d,output:{},note:(...report)=>{result=report;},
    document:{body:{insertBefore(){}},createElement:()=>({style:{},getContext:t=>t==='2d'?copy:ctx})},
    GPUTextureUsage:{RENDER_ATTACHMENT:1,COPY_SRC:2,COPY_DST:4},GPUBufferUsage:{COPY_DST:1,MAP_READ:2},
    GPUMapMode:{READ:1},requestAnimationFrame:f=>setImmediate(f)};
  await vm.runInNewContext(code+'\npackedEyes(d);',sandbox);
  assert.equal(frames,2);
  return result.join(':');
}
for(const [fault,expected] of [['none','true,true'],['freeze','true,false'],['duplicate','false,false']]){
  test('two-slice copy with '+fault+' fault',async()=>{
    assert.equal(await run(fault),'xr:packed:1280x1440x2:texture:'+expected+':2d:'+expected+':validation:clean');
  });
}
