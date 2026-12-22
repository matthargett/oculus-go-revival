// SPDX-License-Identifier: BSD-3-Clause
// Motion-safe combined variant. Only position.xyz is animated; the mapped
// data already contains texcoord.y and normal.xyz and is never discarded.
// The single light direction is normalized in the per-view upload. Every
// fragment still computes its own normal, specular and textured lighting.
export function streamline(source) {
  for (const [from,to] of [
    ['  @location(1) vLight: vec3f,\n',''],
    ['  output.vLight = -frame.lightDirection;\n',''],
    ['frame.projectionMatrix * frame.viewMatrix * modelPos;',
     'frame.projectionMatrix * (frame.viewMatrix * modelPos);'],
    ['normalize(input.vLight)','(-frame.lightDirection)'],
  ]) {
    if(source.split(from).length!==2)throw Error('Unexpected lit shader');
    source=source.replace(from,to);
  }
  return source;
}

export function configureLean(run){
  const page=run.catalog[run.assets[0]],renderer=run.catalog[run.assets[1]];
  const prior=page.quality;
  if(!prior)throw Error('Use PACIFIC_GRID with lean');
  page.quality=source=>{
    const result=prior(source);
    const redundant='  animatedVertices[offset + 1u] = base1;\n';
    if(result.split(redundant).length!==2||
       !result.includes('const animatedBuffer = this.createBuffer(\n              vertices,')||
       !result.includes('animatedVertices[offset] = vec4f(animatedPosition, base0.w);'))
      throw Error('Unexpected ripple vertex layout');
    return result.replace(redundant,'');
  };
  renderer.edits.push(
    ["    let module = this._device.createShaderModule({",
     "    if (renderPrimitive._room || (!this._viewInstancing && material.materialName==='FRAGMENT_STRESS_GPU'))\n"+
     "      wgslSource=("+streamline.toString()+")(wgslSource);\n"+
     "    let module = this._device.createShaderModule({"],
    ["    frameData.set(this._globalLightDir, 36);",
     `    const dir=this._globalLightDir;
    const invLength=1/Math.hypot(dir[0],dir[1],dir[2]);
    if(!Number.isFinite(invLength)) throw Error('Undefined light direction');
    for(let j=0;j<3;j++)frameData[36+j]=dir[j]*invLength;`]);
  renderer.after='c110fcd9668e7de77b7824cdd7a4003d93ce25c758d9b7d352ebca98af58ee52';
}
