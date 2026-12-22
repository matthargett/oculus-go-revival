// SPDX-License-Identifier: BSD-3-Clause
// Compare against the last submitted draw before allocating a record.
// Never retain an XRView, sub-image, texture view or pose.
function unchangedDraw(entry,p,material,model) {
  const n=p._oneBinding?1:p._attributeBuffers.length;
  if(!entry||entry.length!==7+n||
      entry[0]!==p._pipeline||entry[1]!==material||entry[2]!==model.bindGroup||
      entry[3]!==p._elementCount||entry[4]!==p._indexBuffer?._buffer||
      entry[5]!==p._indexType||entry[6]!==p._indexByteOffset)return false;
  for(let i=0;i<n;i++)
    if(entry[7+i]!==p._attributeBuffers[i].buffer?._buffer)return false;
  return true;
}

function changedFloats(last,current) {
  if(!last||last.length!==current.length)return true;
  for(let i=0;i<current.length;i++)if(!Object.is(last[i],current[i]))return true;
  return false;
}

export function configureDrawReuse(run) {
  const renderer=run.catalog[run.assets[1]];
  if(renderer.after!=='c110fcd9668e7de77b7824cdd7a4003d93ce25c758d9b7d352ebca98af58ee52')
    throw Error('Expected the pinned lean renderer');
  renderer.edits.push(
    ['  _prepareStereo() {\n    const list = [];',`  ${unchangedDraw.toString().slice(9)}
  ${changedFloats.toString().slice(9)}

  _prepareStereo() {
    const list = this._list ??= [];
    let count=0,changed=false;`],
    ['!model._lastWorld || model._lastWorld.some((x,i) => !Object.is(x,world[i]))',
     'this.changedFloats(model._lastWorld,world)'],
    ['!last || last.some((x, i) => !Object.is(x, materialData[i]))',
     'this.changedFloats(last,materialData)'],
    [`          list.push([p._pipeline, material, model.bindGroup, p._elementCount,
              p._indexBuffer?._buffer, p._indexType, p._indexByteOffset,
              ...(p._oneBinding ? [p._attributeBuffers[0].buffer._buffer] :
                  p._attributeBuffers.map(a => a.buffer?._buffer))]);`,
     `          if (!this.unchangedDraw(list[count],p,material,model)) {
            const entry=[p._pipeline,material,model.bindGroup,p._elementCount,
                p._indexBuffer?._buffer,p._indexType,p._indexByteOffset];
            const n=p._oneBinding?1:p._attributeBuffers.length;
            for(let j=0;j<n;j++)entry.push(p._attributeBuffers[j].buffer?._buffer);
            list[count]=entry;
            changed=true;
          }
          count++;`],
    [`    if (this._list?.length !== list.length || list.some((v, i) =>
        v.length !== this._list[i].length || v.some((val,j) => val !== this._list[i][j]))) {
      this._stereoBundles = [];
      this._list = list;
    }`,
     `    if(changed||list.length!==count||!this._stereoBundles){
      this._stereoBundles=[];
      list.length=count;
    }`],
    ['      pass.executeBundles([cached.bundle]);','      pass.executeBundles(cached.bundles);'],
    [`      this._stereoBundles[eye] = {frame, bundle};
      pass.executeBundles([bundle]);`,
     `      const bundles=[bundle];
      this._stereoBundles[eye] = {frame, bundles};
      pass.executeBundles(bundles);`]);
  renderer.after='65c1957298e9cb68d2185451ae7d0acbd99cd985f068bd4293f531ba2a5724b6';
  run.variant+='-reuse-draws';
}
