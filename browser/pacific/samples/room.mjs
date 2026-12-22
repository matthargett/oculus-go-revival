// SPDX-License-Identifier: BSD-3-Clause
import {configureLean} from './room-lean.mjs';
// Specialize the pinned cube-room shader for a dielectric at roughness one.
// Keep the texture, geometry, emissive, lighting and per-fragment normal.
export const analytic=`@fragment
fn fs_main(input: VertexOutput) -> @location(0) vec4f {
  let base = material.baseColorFactor *
      textureSample(baseColorTexture, materialSampler, input.vTex);
  let n = normalize(input.vNormal);
  let v = normalize(input.vView);
  let l = normalize(input.vLight);
  let nl = dot(n,l);
  let halfLambert = nl * 0.5 + 0.5;
  let diffuse = (halfLambert * halfLambert) * frame.lightColor * (base.rgb * (0.96 / M_PI));
  let vDotH = sqrt(clamp((1.0 + dot(v,l)) * 0.5, 0.0, 1.0));
  let fresnel = 0.04 + 0.96 * exp2((-5.55473 * vDotH - 6.98316) * vDotH);
  let specular = fresnel / (M_PI * (1.0 + clamp(nl,0.001,1.0)) *
                                      (1.001 + abs(dot(n,v))));
  return vec4f(diffuse + vec3f(specular) + material.emissive.xyz,base.a);
}`;

export function configureRoom(run,mode){
  const renderer=run.catalog[run.assets[1]];
  if(!['analytic','lean'].includes(mode)||renderer.after!=='1c04688779a58c723c26da334093d34188e6ea35b1debddb5901eea568aac87d')
    throw Error('Use PACIFIC_ROOM=analytic with the combined renderer');
  renderer.edits.push(
    ['    let key = `${material.materialName}:${JSON.stringify(defines)}`;',
     `    const pair=material.metallicRoughnessFactor?.value;
    renderPrimitive._room = !this._viewInstancing && material.materialName==='PBR_GPU' &&
       renderPrimitive._elementCount===16092 && !!defines.USE_BASE_COLOR_MAP &&
       pair?.length===2 && pair[0]===0 && pair[1]===1;
    const key=(renderPrimitive._room?'room:':'')+material.materialName+':'+JSON.stringify(defines);`],
    ['    let module = this._device.createShaderModule({',
     `    if (renderPrimitive._room) {
      if (wgslSource.split('@fragment').length!==2) throw Error('Expected PBR fragment');
      wgslSource=wgslSource.split('@fragment')[0]+\n${JSON.stringify(analytic)};
    }
    let module = this._device.createShaderModule({`],
    ['    if (key in this._pipelineCache) {',
     `    if (renderPrimitive._room) key='room:'+key;
    if (key in this._pipelineCache) {`],
    ['        const material = this._createMaterialBindGroup(p._material);',
     `        const material = this._createMaterialBindGroup(p._material);
        if (p._room) {
          const u=p._material._uniformData;
          if (!u || u[4]!==0 || u[5]!==1) throw Error('Unexpected room uniforms');
          self.__roomFrames=(self.__roomFrames||0)+1;
        }`]);
  renderer.after='e1af7374f3ac6aaf41786a3b879da65c6804f86a97bcf7849fbe4c219391eac8';
  if(mode==='lean')configureLean(run);
}
