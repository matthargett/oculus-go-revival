// SPDX-License-Identifier: BSD-3-Clause
// WebGPU scene with optional lower tessellation. All edits are hash checked.
import {readFileSync} from 'node:fs';

const {active}=JSON.parse(readFileSync(new URL('./benchmark-edits.json',import.meta.url)));
const page='webgpu/input-selection-benchmark.html';
const script='js/render/core/renderer-gpu.js';
const pageHashes={
  '1': 'd734dee0c96416a37b60f0cff8942b61309177504495f42507434ca286b74ed6',
  '0.75': '9d77df1a99f724360d3a456aadb9c25902da9a46b3303b073d052d76a7eadf2a',
  '0.5': '0bf40b7b32e4d088f480458faefdfb6155bfd355e56a27d54dfc2ad22a602622',
  '0.375': '847608111876590550f8b5bf296d0d0ac5230b67962f3966e7b42cfebeed7333',
  '0.25': '5cd1827641978711f33b2618a9f41514bfcc2eec728d4b043be325639bced125',
};
const scriptHashes={
  bundle: '01bf7f4e16a92b13f938ef64cc407f5f19fa19a9ef837d926539e47c5d8165aa',
  direct: 'bbcea1e69cb391c3564f3309d4f96d614ab8349a0140aac4c331776ca604d321',
};

function meshes(){
  const specs=[
    ['RuffledSphere',320,160],
    ['TorusKnot',512,96],
    ['RidgedGear',320,112],
    ['TwistedSuperquadric',320,160],
    ['SpikySphere',320,160],
    ['WavyTorus',320,160],
    ['HelicalTube',512,96],
    ['CorrugatedShell',320,160],
    ['LobedCrystal',320,160],
  ];
  const surface=(name,x,y)=>`function create${name}Primitive(targetRenderer) {
        const stream = new PrimitiveStream();
        const columns = ${x};
        const rows = ${y};`;
  return specs.map(([name,x,y])=>[
    surface(name,x,y),surface(name,x===320?112:176,y===160?56:y===96?32:40),
  ]);
}

// Schedule a *new* XR callback only once a queue slot is available.
// No pose or texture survives the callback. The browser still owns frame
// delivery and the exact benchmark measurement windows.
export function afterSubmit(session,device,request,limit,pending){
  const done=device.queue.onSubmittedWorkDone();
  pending.add(done);
  done.then(()=>pending.delete(done));
  if(pending.size<limit)request(session);
  else pending.values().next().value.then(()=>request(session));
}

function schedule(queue){
  if(queue==='normal')return [];
  const end='        updateBenchmark(time, session);';
  if(queue==='timed')return [[end,'        device.queue.onSubmittedWorkDone();\n'+end]];
  const callback='      function onXRFrame(time, frame) {';
  return [
    [callback,`      const outstanding = new WeakMap();
      ${afterSubmit.toString()}
      function next(session) {
        if (xrButton.session === session) session.requestAnimationFrame(onXRFrame);
      }

${callback}`],
    ['        session.requestAnimationFrame(onXRFrame);\n\n        updateInputSources(frame);',
     '        updateInputSources(frame);'],
    [end,`        if (!outstanding.has(session)) outstanding.set(session, new Set());
        afterSubmit(session,device,next,${queue==='one'?1:2},outstanding.get(session));
${end}`],
  ];
}

const nativeHashes={
  "lod": {
    "normal": "d734dee0c96416a37b60f0cff8942b61309177504495f42507434ca286b74ed6",
    "timed": "c97044d258fdfe5ccc9b12cad3bdff8070c183680e7de91209fb127ef26be2ce",
    "one": "d3fe0281c76b52f6d4d527ca554ef000e2f61543f44a6cf5589995d40ac0831d",
    "two": "33d33335f8f47434ffa128042783874a99994fa0f3ba689b4b9e907152724e66"
  },
  "original": {
    "normal": "b6a63e67fcf8de633e3339295d688f28d2949c9bf884c0467823615f769d50a2",
    "timed": "38df58f80d47b6ed965d6d92926ec5b10014a8a51b39a690af1ede1dc2c6c177",
    "one": "20d1ba03001cd4282a41b182b9f085b8c55ffe165b7e2b8afa3e5f49e2d8f81e",
    "two": "913954d1f8e768b491dabcfc8edc4add452c5e60bf56de557287f090e6391588"
  }
};
export function setup(config,mode,selector,scale='0.75',encoder='bundle',mesh='lod',queue='normal'){
  if(!['lod','original'].includes(mesh)||!['normal','timed','one','two'].includes(queue)
      ||((mesh!=='lod'||queue!=='normal')&&scale!=='1')||(queue!=='normal'&&mode!=='lod-benchmark'))
    throw Error('Use queue controls only with a native-size WebGPU benchmark');
  if(config.page!==page||!['lod-scene','lod-benchmark'].includes(mode)
      ||!Object.hasOwn(pageHashes,scale)||!Object.hasOwn(scriptHashes,encoder))
    throw Error('Unsupported LOD diagnostic');
  if(mode==='lod-scene'){config.bench=false;config.selector=selector;}
  const pageEdits=[
    ...active.edits,...schedule(queue),
    ...(mesh==='original'?[]:[...meshes(),['const rings = 32;','const rings = 12;']]),
    [`        update() {
          if (!this.activePrimitives.length)`,
     `        update(sharedEncoder) {
          if (!this.activePrimitives.length)`],
    [`          const commandEncoder = this.device.createCommandEncoder();`,
     `          const commandEncoder = sharedEncoder || this.device.createCommandEncoder();`],
    [`          this.device.queue.submit([commandEncoder.finish()]);`,
     `          if (!sharedEncoder) this.device.queue.submit([commandEncoder.finish()]);`],
    [`        updateInputSources(frame);
        updateShapeMatrices(time);
        if (rippleAnimator) {
          rippleAnimator.update();`,
     `        updateInputSources(frame);
        updateShapeMatrices(time);
        renderer._xrEncoder = pose && !spaceWarpEnabled && !viewInstancingEnabled
            ? device.createCommandEncoder() : null;
        if (rippleAnimator) {
          rippleAnimator.update(renderer._xrEncoder);`],
    [`        layer = binding.createProjectionLayer(layerInit);`,
     `        layerInit.scaleFactor = ${scale};
        if (!benchmarkSession) layerInit.textureUsage = GPUTextureUsage.RENDER_ATTACHMENT | GPUTextureUsage.COPY_SRC;
        layer = binding.createProjectionLayer(layerInit);`],
  ];
  const scriptEdits=[
    [`      this._device.queue.writeBuffer(renderMaterial._uniformBuffer, 0, materialData);`,
     `      const last = renderMaterial._lastData;
      if (!last || last.some((x, i) => !Object.is(x, materialData[i]))) {
        this._device.queue.writeBuffer(renderMaterial._uniformBuffer, 0, materialData);
        if (last) last.set(materialData);
        else renderMaterial._lastData = materialData.slice();
      }`],
    [`  _drawViewsOneByOne(views) {
    let commandEncoder = this._device.createCommandEncoder();
    let encodedPass = false;`,
     `  // Prepare shared model/material uniforms once. Reuse executable lists only
  // while every binding, pipeline, count, buffer, and offset is unchanged.
  _prepareStereo() {
    const list = [];
    for (const primitives of this._renderPrimitives) {
      if (!primitives) continue;
      for (const p of primitives) {
        if (p._activeFrameId !== this._frameId || !p._pipeline || !p._elementCount) continue;
        const material = this._createMaterialBindGroup(p._material);
        for (const instance of p._instances) {
          if (instance._activeFrameId !== this._frameId) continue;
          const model = this._getModelUniform();
          const world = instance.worldMatrix;
          if (!model._lastWorld || model._lastWorld.some((x,i) => !Object.is(x,world[i]))) {
            this._device.queue.writeBuffer(model.buffer, 0, world);
            if (model._lastWorld) model._lastWorld.set(world);
            else model._lastWorld = new Float32Array(world);
          }
          list.push([p._pipeline, material, model.bindGroup, p._elementCount,
              p._indexBuffer?._buffer, p._indexType, p._indexByteOffset,
              ...p._attributeBuffers.map(a => a.buffer?._buffer)]);
        }
      }
    }
    if (this._list?.length !== list.length || list.some((v, i) =>
        v.length !== this._list[i].length || v.some((val,j) => val !== this._list[i][j]))) {
      this._stereoBundles = [];
      this._list = list;
    }
  }

  _encodeStereo(pass, frame, eye) {
    const useBundle = ${encoder==='bundle'};
    const cached = this._stereoBundles[eye];
    if (useBundle && cached?.frame === frame) {
      pass.executeBundles([cached.bundle]);
      return;
    }
    const enc = useBundle ? this._device.createRenderBundleEncoder({
      colorFormats: [this._colorFormat], depthStencilFormat: this._depthFormat,
      sampleCount: this._sampleCount,
    }) : pass;
    enc.setBindGroup(0, frame);
    for (const [pipeline, material, model, count, ib, type, offset, ...vb] of this._list) {
      enc.setPipeline(pipeline);
      for (let i = 0; i < vb.length; ++i) if (vb[i]) enc.setVertexBuffer(i, vb[i]);
      enc.setBindGroup(1, model);
      enc.setBindGroup(2, material);
      if (ib) {
        enc.setIndexBuffer(ib, type === 5125 ? 'uint32' : 'uint16', offset);
        enc.drawIndexed(count);
      } else enc.draw(count);
    }
    if (useBundle) {
      const bundle = enc.finish();
      this._stereoBundles[eye] = {frame, bundle};
      pass.executeBundles([bundle]);
    }
  }

  _drawViewsOneByOne(views) {
    let commandEncoder = this._xrEncoder || this._device.createCommandEncoder();
    this._xrEncoder = null;
    const stereo = views.length === 2;
    if (stereo) this._prepareStereo();
    else for (const m of this._modelUniforms) m._lastWorld = null;
    let encodedPass = false;`],
    [`      passEncoder.setBindGroup(0, frameUniform.bindGroup);
      this._encodeRenderPrimitives(passEncoder);`,
     `      if (stereo) this._encodeStereo(passEncoder, frameUniform.bindGroup, vi);
      else {
        passEncoder.setBindGroup(0, frameUniform.bindGroup);
        this._encodeRenderPrimitives(passEncoder);
      }`],
  ];
  return {
    assets:[page,script],
    variant:`diagnostic-${mode}-${scale}-${encoder}`+
        (mesh==='lod'&&queue==='normal'?'':`-${mesh}-${queue}`),
    observer:readFileSync(new URL('./lod-observer.js',import.meta.url),'utf8')
        .replace('READ_BACK_TOKEN',String(mode==='lod-scene')),
    catalog:{
      [page]:{before:active.before,after:scale==='1'?nativeHashes[mesh][queue]:pageHashes[scale],edits:pageEdits},
      [script]:{before:'af25321a9b22de9ee2a5e0dfd639cf365f52a880d8e1422160540af80be4fe8d',after:scriptHashes[encoder],edits:scriptEdits},
    },
  };
}

export function assess(sample,modules,mode,scale='0.75',variant='bundle',mesh='lod',queue='normal',gpuPass,quality,aa){
  const xr=sample.sessions?.find(s=>s.mode==='immersive-vr'),p=sample.packed;
  const checks={
    stereo:xr?.completed>=15&&xr?.stereo===xr?.completed,
    clean:!!p&&!sample.cutoff&&!sample.polyfill&&!sample.errors?.length&&!p.errors.length,
    verified:!!sample.correction&&modules.every(key=>sample.modules.includes(key)),
    resolution:p?.target?.[0]===1280*scale&&p.target[1]===1440*scale&&p.target[2]===2,
    drawn:p?.frames>=15&&p.both===p.frames&&p.frames===xr?.completed&&p.draws>=p.frames*4,
    commands:p?.frames>=15&&p.totals.submits===(gpuPass?.startsWith('split')?2:1)*p.frames&&p.totals.passes===2*p.frames&&
      p.totals.bundles===(variant==='bundle'?2*p.frames:0),
    ripples:p?.firstDispatch===(mode==='lod-scene'?9:2)&&p.firstWorkgroups===(mode==='lod-scene'?(mesh==='lod'?456:3646):(mesh==='lod'?97:793)),
  };
  if(quality){
    if(gpuPass!=='no-ripple')checks.ripples=p?.firstDispatch===2&&p.firstWorkgroups===quality.workgroups;
    checks.meshes=p?.frames>0&&p.gridBundles===2*p.frames;
  }
  if(mode==='lod-scene'){
    checks.readback=p?.reads?.length>=2&&p.reads.every(r=>!r.err&&r.eyeSize[0]===1280*scale&&r.eyeSize[1]===1440*scale);
    checks.disparity=p?.reads?.some(r=>r.distinct>8&&r.detail.every(x=>x>8))||false;
  }else{
    if(gpuPass==='no-ripple')checks.ripples=p?.firstDispatch===0&&p?.totals.dispatches===0&&p?.totals.groups===0;
    if(gpuPass?.endsWith('bgra-combined'))checks.format=p?.format==='bgra8unorm';
    checks.scored=sample.ripple===(gpuPass!=='no-ripple')&&sample.msaa===(aa!==1&&gpuPass!=='no-msaa')&&
        xr?.firstLoad?.fps>0&&/Benchmark result/.test(sample.text);
    if(gpuPass?.startsWith('profile')){
      const g=sample.gpuPass;
      checks.timestamps=g?.enabled===true&&g.samples>0&&g.invalid===0&&
          (aa===1?gpuPass==='profile-queue'&&g.resolvePasses===0&&g.directPasses===p?.frames*2:
            g.resolvePasses===p?.frames*2&&!g.directPasses)&&g.ms?.firstToLast?.n===g.samples&&
          (gpuPass!=='profile-queue'||!g.backwards&&!g.overlaps&&
            g.samples===g.attempts&&g.samples===xr?.firstLoad?.frames&&
            g.trace?.length===g.samples&&g.ms?.gpuStartInterval?.n===g.samples-1)&&
          (gpuPass!=='profile-layers'||g.ms.pairedLayerWithMarkerDelta?.n===g.samples)&&
          (!gpuPass.endsWith('-resolve')||g.ms.pairedResolveDelta?.n===g.samples);
    }
  }
  if(queue!=='normal'){
    const t=p?.timing;
    checks.queue=t?.submitted===p?.frames&&t?.resolved>0&&t?.queueMs?.n>0&&
      Number.isInteger(t?.peak)&&t.peak>0&&t.peak<=({one:1,two:2,three:3,timed:Infinity})[queue];
  }
  const metrics=mode==='lod-benchmark'?{firstWindowFps:xr?.firstLoad?.fps??null,holds68p4:xr?.firstLoad?.fps>=68.4,holds37:xr?.firstLoad?.fps>=37}:{};
  return {...checks,ok:Object.values(checks).every(Boolean),...metrics};
}
