// SPDX-License-Identifier: BSD-3-Clause
// A diagnostic with both source meshes, native stereo and the original camera.
// Keep the pinned base document and its correction proof intact. Apply numeric
// grid and fragment loop edits only after verifying the base correction.
const input='webgpu/input-selection-benchmark.html';
const shapes=[['RuffledSphere',320,160],['TorusKnot',512,96]];

export function quality(grid='100',alu='6'){
  if(!/^(?:2[5-9]|[3-9]\d|100)$/.test(grid)||!/^[1-6]$/.test(alu))
    throw Error('PACIFIC_GRID must be 25..100 and PACIFIC_ALU 1..6');
  const scale=n=>Math.round(n*Number(grid)/100);
  const meshes=shapes.map(([name,x,y])=>{
    const columns=scale(x),rows=scale(y);
    const vertices=(columns+1)*(rows+1),triangles=2*columns*rows;
    return {name,columns,rows,vertices,triangles,workgroups:Math.ceil(vertices/128)};
  });
  const triangles=meshes[0].triangles+meshes[1].triangles;
  return {grid:Number(grid),iterations:Number(alu),meshes,trianglesPerEye:triangles,
    workgroups:meshes[0].workgroups+meshes[1].workgroups,
    triangleReduction:1-triangles/200704,loopReduction:1-Number(alu)/6};
}

function patch(text,settings){
  function anchor(name,x,y){
    return 'function create'+name+'Primitive(targetRenderer) {\n'+
      '        const stream = new PrimitiveStream();\n'+
      '        const columns = '+x+';\n        const rows = '+y+';';
  }
  const edits=settings.meshes.map(({name,columns,rows},i)=>
    [anchor(...shapes[i]),anchor(name,columns,rows)]);
  const loop=n=>'for (var i = 0; i < '+n+'; i = i + 1) {';
  const mean=n=>'pattern = pattern / '+n+'.0;';
  edits.push([loop(6),loop(settings.iterations)],[mean(6),mean(settings.iterations)]);
  function replace(s,from,to){
    if(s.split(from).length!==2)throw Error('Non-unique quality anchor');
    return s.replace(from,()=>to);
  }
  const body=edits.reduce((s,[a,b])=>replace(s,a,b),text);
  if(edits.reduceRight((s,[a,b])=>replace(s,b,a),body)!==text)
    throw Error('Quality edits not reversible');
  return body;
}

export function configureQuality(run,grid,alu,pass){
  if(run.variant!=='diagnostic-lod-benchmark-1-bundle-original-two'||
      run.assets[0]!==input||pass?.includes('strip'))
    throw Error('Use native two-slot indexed-list benchmark with quality controls');
  const settings=quality(grid,alu);
  run.catalog[input].quality=text=>patch(text,settings);
  run.variant+='-grid'+settings.grid+'-alu'+settings.iterations;
  run.quality=settings;
  const counts=settings.meshes.map(m=>3*m.triangles);
  // Record both indexed draws when the bundle is built. On replay require
  // the same two meshes in each eye and every frame, independent of UI draws.
  run.observer=run.observer.replace('// OPTIONAL_GRID_DRAW',`
      if (fn==='drawIndexed') {
        const counts=r.gridCounts??=(new Map());
        counts.set(args[0],(counts.get(args[0])||0)+(args[1]??1));
      }`).replace('// OPTIONAL_GRID_BUNDLE',`
      if (r && ${JSON.stringify(counts)}.every((n,i,a)=>
          r.gridCounts?.get(n)>=(a[0]===a[1]?2:1))) p.gridBundles=(p.gridBundles||0)+1;`);
}
