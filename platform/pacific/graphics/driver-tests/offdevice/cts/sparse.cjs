// SPDX-License-Identifier: Apache-2.0
// One render pipeline whose colour target list has a hole. argv: provider, list such as "n,rgba8unorm"
const {create,globals}=require(process.argv[2]);Object.assign(globalThis,globals);
(async()=>{
  const gpu=globalThis.__gpu=create(['backend=vulkan','enable-dawn-features=allow_unsafe_apis']);
  const adapter=await gpu.requestAdapter();const device=await adapter.requestDevice();
  let lost;device.lost.then(i=>{lost=i.message.split('\n')[0];});
  const targets=process.argv[3].split(',').map(f=>f==='n'?null:{format:f});
  const outs=targets.map((t,i)=>t?`@location(${i}) c${i}: vec4f,`:'').join(' ');
  const module=device.createShaderModule({code:`
    @vertex fn v(@builtin(vertex_index) i:u32)->@builtin(position) vec4f{return vec4f(f32(i));}
    struct O{${outs}}
    @fragment fn f()->O{var o:O;return o;}`});
  device.pushErrorScope('validation');
  const t=Date.now();
  device.createRenderPipeline({layout:'auto',vertex:{module,entryPoint:'v'},fragment:{module,entryPoint:'f',targets}});
  const v=await device.popErrorScope();
  await new Promise(r=>setTimeout(r,20));
  console.log('SPARSE',process.argv[3],'ok ms='+(Date.now()-t),'validation='+(v&&v.message.split('\n')[0]),'lost='+lost);
  process.exit(0);
})();
