// SPDX-License-Identifier: Apache-2.0
// F frames of P render passes each through Dawn, to count the driver's kernel calls per frame.
const {create,globals}=require(process.argv[2]);Object.assign(globalThis,globals);
(async()=>{
  const P=+process.argv[3],F=+process.argv[4]||40;
  const gpu=globalThis.__gpu=create(['backend=vulkan','enable-dawn-features=allow_unsafe_apis']);
  const adapter=await gpu.requestAdapter();const device=await adapter.requestDevice();
  const module=device.createShaderModule({code:`@vertex fn v(@builtin(vertex_index) i:u32)->@builtin(position) vec4f{return vec4f(f32(i)-1,f32(i&1u),0,1);}
    @fragment fn f()->@location(0) vec4f{return vec4f(1);}`});
  const pipeline=device.createRenderPipeline({layout:'auto',vertex:{module},fragment:{module,targets:[{format:'rgba8unorm'}]}});
  const views=[...Array(P)].map(()=>device.createTexture({size:[64,64],format:'rgba8unorm',usage:GPUTextureUsage.RENDER_ATTACHMENT}).createView());
  for(let f=0;f<F;f++){
    const e=device.createCommandEncoder();
    for(const view of views){const p=e.beginRenderPass({colorAttachments:[{view,loadOp:'clear',storeOp:'store'}]});p.setPipeline(pipeline);p.draw(3);p.end();}
    device.queue.submit([e.finish()]);
    await device.queue.onSubmittedWorkDone();
  }
  console.log('FRAMES done',P,F);process.exit(0);
})();
