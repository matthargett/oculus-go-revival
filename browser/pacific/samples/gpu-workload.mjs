// SPDX-License-Identifier: BSD-3-Clause
// Additional controls on the native mesh. The input, old transform hashes
// and all options are checked in setup() and configureGPU respectively.
import fs from 'node:fs';

export function clusteredGrid(stream,columns,rows){
  const stride=columns+1;
  for(let y=0;y<rows;y+=16){
    for(let x=0;x<columns;x+=7){
      for(let r=y;r<Math.min(rows,y+16);++r){
        for(let c=x;c<Math.min(columns,x+7);++c){
          const i=r*stride+c;
          stream.pushTriangle(i,i+stride,i+1);
          stream.pushTriangle(i+1,i+stride,i+stride+1);
        }
      }
    }
  }
}
const oldGrid=`        for (let row = 0; row < rows; ++row) {
          for (let column = 0; column < columns; ++column) {
            const index = row * rowStride + column;
            stream.pushTriangle(index, index + rowStride, index + 1);
            stream.pushTriangle(index + 1, index + rowStride, index + rowStride + 1);
          }
        }`;
const tile=[oldGrid,'        ('+clusteredGrid.toString()+')(stream,columns,rows);'];

// Only share discardable MSAA surfaces within two ordered passes on the
// same encoder. The single-sample resolve and uniform bindings stay per-eye.
const reuse=[
  [`      if (this._sampleCount > 1) {
        colorView =
            this._getMsaaAttachment(
                this._msaaColorAttachments,
                vi,`,
   `      if (this._sampleCount > 1) {
        const matches = a => a?.width === attachmentSize.width && a?.height === attachmentSize.height;
        const slot = stereo && vi === 1 && matches(this._msaaColorAttachments[0]) &&
            matches(this._msaaDepthAttachments[0]) ? 0 : vi;
        colorView =
            this._getMsaaAttachment(
                this._msaaColorAttachments,
                slot,`],
  [`                this._colorFormat).view;
        depthView =
            this._getMsaaAttachment(
                this._msaaDepthAttachments,
                vi,`,
   `                this._colorFormat).view;
        depthView =
            this._getMsaaAttachment(
                this._msaaDepthAttachments,
                slot,`],
];

// A sample primitive stores position, UV and normal in the same
// interleaved vertex buffer. Preserve the layout when any field differs.
export function interleaved(attributes){
  const buffer=attributes[0]?.buffer;
  return attributes.length===3&&!!buffer?._buffer&&
    attributes.every(a=>a.buffer===buffer&&a.attrib._stride===32);
}
const compact=[
  [`    let vertexLayoutKey = this._vertexBufferLayoutKeyForPrimitive(renderPrimitive);`,
   `    renderPrimitive._oneBinding = (${interleaved.toString()})(renderPrimitive._attributeBuffers);
    let vertexLayoutKey = (renderPrimitive._oneBinding ? 'one:' : 'slots:') +
        this._vertexBufferLayoutKeyForPrimitive(renderPrimitive);`],
  [`    return layouts;
  }

  _vertexBufferLayoutKeyForPrimitive`,
   `    return renderPrimitive._oneBinding ?
        [{arrayStride:32, attributes:layouts.map(layout=>layout.attributes[0])}] : layouts;
  }

  _vertexBufferLayoutKeyForPrimitive`],
  [`              ...p._attributeBuffers.map(a => a.buffer?._buffer)`,
   `              ...(p._oneBinding ? [p._attributeBuffers[0].buffer._buffer] :
                  p._attributeBuffers.map(a => a.buffer?._buffer))`],
  [`      for (let i = 0; i < primitive._attributeBuffers.length; i++) {`,
   `      for (let i = 0; i < (primitive._oneBinding ? 1 : primitive._attributeBuffers.length); i++) {`],
  [`    this._device.queue.writeBuffer(frameUniform.buffer, 0, frameData);
  }

  _writeViewInstancingFrameUniform`,
   `    const previous=frameUniform._lastUpload;
    if (previous) {
      let unchanged=true;
      for (let i=0; i<frameData.length; ++i) {
        if (!Object.is(previous[i],frameData[i])) {unchanged=false; break;}
      }
      if (unchanged) return;
      previous.set(frameData);
    } else {
      frameUniform._lastUpload=frameData.slice();
    }
    this._device.queue.writeBuffer(frameUniform.buffer, 0, frameData);
  }

  _writeViewInstancingFrameUniform`],
];

// Keep both queue submissions inside one synchronous XR callback. No
// second pose sample, async pause or intermediate image handoff.
const split=[
  [`      passEncoder.end();
      encodedPass = true;`,
   `      passEncoder.end();
      if (stereo && vi === 0) {
        this._device.queue.submit([commandEncoder.finish()]);
        commandEncoder = this._device.createCommandEncoder();
        encodedPass = false;
      } else {
        encodedPass = true;
      }`],
];

const tiled={after:'3ed07b3b1ee0b005e34e96824cb5990e1c2d00470685362eab1f219f3238f60a',edits:[tile]};
const shared={after:'e9e8d3dbb48aadcd8e2535a3b75208adeaac9cbd97a45b75bb3c344c913b6c3b',edits:reuse};
const reduced={after:'bafb7169a7f78518e9a0bad0a4b4261a42737e1dc27c7b01fabb66920fa1d01e',edits:compact};
const combined={after:'1c04688779a58c723c26da334093d34188e6ea35b1debddb5901eea568aac87d',edits:[...reuse,...compact]};
// Alternate top and bottom vertices along each row. The alternating
// triangle-strip winding exactly matches the two triangles of each cell.
export function stripGrid(columns,rows){
  const stride=columns+1;
  if((rows+1)*stride>65535)throw Error('Grid collides with uint16 restart');
  const indices=new Uint16Array((2*stride+1)*rows);
  let n=0;
  for(let y=0;y<rows;++y){
    for(let x=0;x<=columns;++x){
      const i=y*stride+x;
      indices[n++]=i;
      indices[n++]=i+stride;
    }
    indices[n++]=65535;
  }
  return indices;
}
const stripPage={after:'a9840f92bb21d82ac8fc3e74a6c4f39670f126b271b163a68233351db22c539a',edits:[
  [oldGrid,`        if (useRipple.checked) stream._gridShape = [columns,rows];
        else {
`+oldGrid+`
        }`],
  ['          const indices = new Uint16Array(stream._indices);',
   '          const indices = stream._gridShape ? ('+stripGrid.toString()+')(...stream._gridShape) : new Uint16Array(stream._indices);'],
  ['          const primitive = new Primitive(attribs, indices.length);',
   `          const primitive = new Primitive(attribs, indices.length);
          primitive._strip = !!stream._gridShape;`],
]};
const stripRenderer=[
  ['    renderPrimitive._mode = primitive.mode;',
   `    renderPrimitive._mode = primitive.mode;
    renderPrimitive._strip = primitive._strip === true;`],
  ['    if (key in this._pipelineCache) {',
   `    if (renderPrimitive._strip) {
      if (renderPrimitive._indexType !== 5123) throw Error('Expected uint16 strip');
      key = 'strip:' + key;
    }
    if (key in this._pipelineCache) {`],
  ["        topology: 'triangle-list',",
   `        topology: renderPrimitive._strip ? 'triangle-strip' : 'triangle-list',
        stripIndexFormat: renderPrimitive._strip ? 'uint16' : undefined,`],
];
const bgraPage={
  after:'949802e44cf6912d1642448b74e20fa17547198345b1b8c2cb0ffb3fffa88bb9',
  edits:[['let colorFormat = binding.getPreferredColorFormat();',"let colorFormat = 'bgra8unorm';"]]
};
const transforms={
  'bgra-combined':[bgraPage,combined],
  strip:[stripPage,{after:'0a6605f397dc57f6885d19c0ca36f5a8871b8b5f0a7532ab6bc60ad28d3c5f50',edits:stripRenderer}],
  'strip-combined':[stripPage,{after:'a7161f9eee3162cddb4b9518b69683703f954705bf7eede2d2f4cfe1508724cd',edits:[...combined.edits,...stripRenderer]}],
  'split-strip':[stripPage,{after:'ba8f5639ccf0f725de1b452cf7e62e12a47b4ce086eb5cae54239e5d149b128d',edits:[...combined.edits,...stripRenderer,...split]}],
  tile:[tiled],
  split:[null,{after:'fd2fa86f547c4f91c69afbdf67bc9fd85a3b67f66d15c3a42c4607fafcdc2c6e',edits:split}],
  'split-combined':[null,{after:'bd96ed049750255137d3ca9ce0f29457b0e627c47c908c71b976ca3023cca485',edits:[...combined.edits,...split]}],
  'split-clustered':[tiled,{after:'bd96ed049750255137d3ca9ce0f29457b0e627c47c908c71b976ca3023cca485',edits:[...combined.edits,...split]}],
  reuse:[null,shared],
  compact:[null,reduced], combined:[null,combined], clustered:[tiled,combined],
};
export function configureGPU(run,mode){
  const page=run.catalog[run.assets[0]],renderer=run.catalog[run.assets[1]];
  if(page.after!=='913954d1f8e768b491dabcfc8edc4add452c5e60bf56de557287f090e6391588'||
      renderer.after!=='01bf7f4e16a92b13f938ef64cc407f5f19fa19a9ef837d926539e47c5d8165aa'||
      run.variant!=='diagnostic-lod-benchmark-1-bundle-original-two')throw Error('Expected pinned native controls');
  const key=['profile-queue','profile-combined-resolve'].includes(mode)?'combined':mode.replace(/^profile-/,'');
  if(key.startsWith('split')&&key!==mode)throw Error('Use unsplit timestamp mode');
  if(Object.hasOwn(transforms,key)){
    transforms[key].forEach((patch,index)=>{
      if(!patch)return;
      const target=run.catalog[run.assets[index]];
      target.after=patch.after;
      target.edits.push(...patch.edits);
    });
  }else if(!['profile','profile-resolve','profile-layers','no-msaa','no-ripple'].includes(mode)){
    throw Error('Unknown pass control');
  }
  if(mode?.startsWith('profile')){
    const hooks=fs.readFileSync(new URL(mode==='profile-queue'?'./gpu-queue.js':'./gpu-pass.js',import.meta.url),'utf8');
    run.observer=run.observer.replace('// OPTIONAL_GPU_ORIGINALS',
      'const raw={compute:self.GPUCommandEncoder?.prototype.beginComputePass,begin:self.GPUCommandEncoder?.prototype.beginRenderPass,bundles:self.GPURenderPassEncoder?.prototype.executeBundles};')
      .replace('// OPTIONAL_GPU_OBSERVER',
      ' ('+hooks+'\n)({mode:'+JSON.stringify(mode)+',raw,observe,issue,summary,active:()=>!!now,measuring:()=>measure});');
  }
}
