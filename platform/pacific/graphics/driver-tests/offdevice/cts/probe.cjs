// SPDX-License-Identifier: Apache-2.0
const {create,globals}=require(process.argv[2]);Object.assign(globalThis,globals);
(async()=>{
  const gpu=globalThis.__gpu=create(['backend=vulkan','enable-dawn-features=allow_unsafe_apis']);
  for(const featureLevel of ['core','compatibility']){
    const a=await gpu.requestAdapter({featureLevel});
    console.log(featureLevel, a?JSON.stringify({info:{vendor:a.info.vendor,architecture:a.info.architecture,device:a.info.device,description:a.info.description},features:[...a.features].sort()}):'no adapter');
    if(!a)continue;
    const d=await a.requestDevice();
    d.pushErrorScope('validation');d.pushErrorScope('internal');
    const m=d.createShaderModule({code:'@compute @workgroup_size(1) fn c(){} @vertex fn v(@builtin(vertex_index) i:u32)->@builtin(position) vec4f{return vec4f(f32(i));} @fragment fn f()->@location(0) vec4f{return vec4f(1);}'});
    const t0=Date.now();d.createComputePipeline({layout:'auto',compute:{module:m}});
    const t1=Date.now();d.createRenderPipeline({layout:'auto',vertex:{module:m},fragment:{module:m,targets:[{format:'rgba8unorm'}]}});
    const t2=Date.now();
    console.log(' pipelines ms',t1-t0,t2-t1,'internal',String((await d.popErrorScope())?.message).slice(0,200),'validation',String((await d.popErrorScope())?.message).slice(0,200));
    console.log(' limits',JSON.stringify({maxTextureDimension2D:a.limits.maxTextureDimension2D,maxBindGroups:a.limits.maxBindGroups,maxStorageBuffersPerShaderStage:a.limits.maxStorageBuffersPerShaderStage,maxColorAttachments:a.limits.maxColorAttachments,maxComputeWorkgroupStorageSize:a.limits.maxComputeWorkgroupStorageSize}));
    d.destroy();
  }
  process.exit(0);
})().catch(e=>{console.log('ERR',e?.stack??e);process.exit(1);});
