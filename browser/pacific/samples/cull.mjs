// SPDX-License-Identifier: BSD-3-Clause
// Keep the knot double-sided. Its 58 mm ripple can invert the 29–41 mm tube.
// The sphere's positive radial displacement preserves outward winding.
export function configureCull(run){
  const page=run.catalog[run.assets[0]],prior=page.quality;
  if(!run.quality||!prior)throw Error('Culling needs an explicit grid');
  const [sphere,knot]=run.quality.meshes.map(m=>3*m.triangles);
  if(sphere===knot)throw Error('Choose distinct sphere and knot index counts');
  page.quality=source=>{
    const s=prior(source),key='shapeMaterial.state.cullFace = false;';
    if(s.split(key).length!==2)throw Error('Unexpected shape material');
    return s.replace(key,'shapeMaterial.state.cullFace = shapeDefinition.primitive === 0;');
  };
  run.variant+='-cull-sphere';
  const edited=run.observer
    .replace('  const recorded=',`  const cullModes=new WeakMap(),currentCull=new WeakMap();
  observe(self.GPUDevice?.prototype,'createRenderPipeline',(device,native,args)=>{
    const pipeline=native.apply(device,args);
    cullModes.set(pipeline,args[0].primitive?.cullMode??'none');
    return pipeline;
  });
  observe(self.GPURenderBundleEncoder?.prototype,'setPipeline',(enc,native,args)=>{
    currentCull.set(enc,cullModes.get(args[0]));
    return native.apply(enc,args);
  });
  const recorded=`)
    .replace('        const counts=r.gridCounts',`        if(args[0]===${sphere} && currentCull.get(ctx)==='back')r.culledSphere=true;
        if(args[0]===${knot} && currentCull.get(ctx)==='none')r.twoSidedKnot=true;
        const counts=r.gridCounts`)
    .replace('      ++now.bundles;',`      ++now.bundles;
      if(r?.culledSphere&&r?.twoSidedKnot)p.cullBundles=(p.cullBundles||0)+1;`);
  if(!edited.includes('r.culledSphere=true')||!edited.includes('const cullModes=')||
     !edited.includes('p.cullBundles='))throw Error('Missing culling observer hooks');
  run.observer=edited;
}
