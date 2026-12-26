// SPDX-License-Identifier: BSD-3-Clause
// WebGPU call recorder, with switches for cutting a page down to the draw
// that takes the GPU process with it. Inject it ahead of the page's scripts:
//
//   node train.mjs --only playcanvas-webgpu --inject diag/gpu-trace.js \
//     --inject-config '{"fillEmptyGroups": true}' --report '__gpuTrace.report()'
//
// The renderer outlives a GPU process crash, so the report is still readable
// afterwards. WebGPU commands run in the GPU process some time after the page
// issues them: the last draw recorded is near the fault, not at it. Use the
// switches to find it.
//
//   fillEmptyGroups   a bind group layout made with no entries gets one unused
//                     uniform buffer entry, so no empty descriptor set exists
//   skipSignatures    [ids] draws with these signatures are dropped
//   onlySignatures    [ids] every other draw is dropped
//   drawRange         [from, to) of draw ordinals that run; the rest are dropped
//   full              how many draws to list one by one (default 300)
(() => {
  'use strict';
  const g = globalThis;
  if (!g.GPUDevice || g.__gpuTrace) return;
  const cfg = {full: 300, fillEmptyGroups: false, skipSignatures: [], onlySignatures: null, drawRange: null, ...g.__injectConfig};
  const trace = g.__gpuTrace = {config: cfg, layouts: [], pipelineLayouts: [], pipelines: [], signatures: [], draws: [], tail: [],
    counts: {bindGroups: 0, emptyBindGroups: 0, filledLayouts: 0, passes: 0, submits: 0, draws: 0, dropped: 0, bundles: 0, computePasses: 0}, lost: null, errors: []};
  const ids = new WeakMap(), filled = new WeakSet(), groupInfo = new WeakMap(), passState = new WeakMap(), placeholders = new WeakMap(), sigIds = new Map();
  const list = v => (v ? [...v] : []);
  const wrap = (proto, name, make) => { const real = proto?.[name]; if (real) proto[name] = make(real); };
  const guard = (what, f) => { try { return f(); } catch (e) { if (trace.errors.length < 20) trace.errors.push(`${what}: ${e.message}`); return undefined; } };

  const entryKind = e => e.buffer ? `buffer:${e.buffer.type ?? 'uniform'}${e.buffer.hasDynamicOffset ? ':dynamic' : ''}` :
    e.sampler ? `sampler:${e.sampler.type ?? 'filtering'}` : e.texture ? `texture:${e.texture.sampleType ?? 'float'}:${e.texture.viewDimension ?? '2d'}` :
    e.storageTexture ? `storageTexture:${e.storageTexture.format}` : e.externalTexture ? 'externalTexture' : 'other';

  wrap(g.GPUAdapter?.prototype, 'requestDevice', real => function (...a) {
    return real.apply(this, a).then(device => {
      device.lost.then(info => { trace.lost = {reason: info.reason, message: String(info.message).slice(0, 200), afterDraws: trace.counts.draws, afterSubmits: trace.counts.submits}; });
      return device;
    });
  });
  wrap(g.GPUDevice.prototype, 'createBindGroupLayout', real => function (desc) {
    let entries = list(desc?.entries), fill = false;
    if (!entries.length && cfg.fillEmptyGroups) {
      fill = true; trace.counts.filledLayouts++;
      desc = {...desc, entries: [{binding: 0, visibility: g.GPUShaderStage.VERTEX, buffer: {type: 'uniform'}}]};
    }
    const layout = real.call(this, desc);
    guard('layout', () => {
      ids.set(layout, trace.layouts.length);
      trace.layouts.push({label: desc?.label || undefined, entries: entries.map(e => `${e.binding}:${entryKind(e)}:v${e.visibility}`), filled: fill || undefined});
      if (fill) filled.add(layout);
    });
    return layout;
  });
  wrap(g.GPUDevice.prototype, 'createPipelineLayout', real => function (desc) {
    const layout = real.call(this, desc);
    guard('pipelineLayout', () => { ids.set(layout, trace.pipelineLayouts.length); trace.pipelineLayouts.push(list(desc?.bindGroupLayouts).map(l => l ? ids.get(l) ?? 'unknown' : null)); });
    return layout;
  });
  wrap(g.GPUDevice.prototype, 'createBindGroup', real => function (desc) {
    let entries = list(desc?.entries);
    if (filled.has(desc?.layout)) {
      let buffer = placeholders.get(this);
      if (!buffer) placeholders.set(this, buffer = this.createBuffer({label: 'gpu-trace placeholder', size: 16, usage: g.GPUBufferUsage.UNIFORM}));
      desc = {...desc, entries: [...entries, {binding: 0, resource: {buffer}}]};
    }
    const group = real.call(this, desc);
    guard('bindGroup', () => {
      trace.counts.bindGroups++;
      if (!entries.length) trace.counts.emptyBindGroups++;
      groupInfo.set(group, {layout: ids.get(desc.layout) ?? 'auto', entries: list(desc.entries).length});
    });
    return group;
  });
  const describePipeline = desc => ({
    label: desc.label || undefined,
    layout: desc.layout === 'auto' ? 'auto' : ids.get(desc.layout) ?? 'unknown',
    vertexBuffers: list(desc.vertex?.buffers).map(b => b ? `${b.stepMode ?? 'vertex'}:${b.arrayStride}:${list(b.attributes).map(a => `${a.shaderLocation}=${a.format}@${a.offset}`).join(',')}` : null),
    topology: desc.primitive?.topology ?? 'triangle-list', strip: desc.primitive?.stripIndexFormat, cull: desc.primitive?.cullMode,
    depth: desc.depthStencil ? `${desc.depthStencil.format}${desc.depthStencil.depthBias ? ':bias' : ''}${desc.depthStencil.stencilFront || desc.depthStencil.stencilBack ? ':stencil' : ''}` : undefined,
    samples: desc.multisample?.count ?? 1, alphaToCoverage: desc.multisample?.alphaToCoverageEnabled || undefined,
    targets: desc.fragment ? list(desc.fragment.targets).map(t => t ? `${t.format}${t.blend ? ':blend' : ''}${t.writeMask === 0 ? ':nowrite' : ''}` : null) : 'no fragment stage'});
  const notePipeline = (pipeline, desc) => guard('pipeline', () => { ids.set(pipeline, trace.pipelines.length); trace.pipelines.push(describePipeline(desc)); });
  wrap(g.GPUDevice.prototype, 'createRenderPipeline', real => function (desc) { const p = real.call(this, desc); notePipeline(p, desc); return p; });
  wrap(g.GPUDevice.prototype, 'createRenderPipelineAsync', real => function (desc) { return real.call(this, desc).then(p => { notePipeline(p, desc); return p; }); });
  wrap(g.GPUDevice.prototype, 'createRenderBundleEncoder', real => function (...a) { trace.counts.bundles++; return real.apply(this, a); });
  wrap(g.GPUCommandEncoder?.prototype, 'beginComputePass', real => function (...a) { trace.counts.computePasses++; return real.apply(this, a); });
  wrap(g.GPUQueue?.prototype, 'submit', real => function (...a) { trace.counts.submits++; return real.apply(this, a); });

  wrap(g.GPUCommandEncoder?.prototype, 'beginRenderPass', real => function (desc) {
    const pass = real.call(this, desc);
    guard('pass', () => {
      const colors = list(desc?.colorAttachments);
      passState.set(pass, {id: trace.counts.passes++, pipeline: null, groups: new Map(), slots: new Set(), index: null, everDynamic: new Set(),
        shape: `${colors.length}c${colors.some(c => c?.resolveTarget) ? '+resolve' : ''}${desc?.depthStencilAttachment ? '+d' : ''}`});
    });
    return pass;
  });
  const P = g.GPURenderPassEncoder?.prototype;
  wrap(P, 'setPipeline', real => function (p) { const s = passState.get(this); if (s) s.pipeline = ids.get(p) ?? 'unknown'; return real.call(this, p); });
  wrap(P, 'setBindGroup', real => function (index, group, offsets, start, length) {
    const s = passState.get(this);
    if (s) guard('setBindGroup', () => {
      const dynamic = offsets ? (length ?? offsets.length ?? 0) : 0, info = group ? groupInfo.get(group) : null;
      s.groups.set(index, group ? {layout: info?.layout ?? 'unknown', entries: info?.entries ?? -1, dynamic} : null);
      if (dynamic) s.everDynamic.add(index);
    });
    return arguments.length > 3 ? real.call(this, index, group, offsets, start, length) : arguments.length > 2 ? real.call(this, index, group, offsets) : real.call(this, index, group);
  });
  wrap(P, 'setVertexBuffer', real => function (slot, buffer, ...rest) { const s = passState.get(this); if (s) buffer ? s.slots.add(slot) : s.slots.delete(slot); return real.call(this, slot, buffer, ...rest); });
  wrap(P, 'setIndexBuffer', real => function (buffer, format, ...rest) { const s = passState.get(this); if (s) s.index = format; return real.call(this, buffer, format, ...rest); });
  for (const call of ['draw', 'drawIndexed', 'drawIndirect', 'drawIndexedIndirect']) wrap(P, call, real => function (...a) {
    const s = passState.get(this);
    let run = true;
    if (s) guard(call, () => {
      const ordinal = trace.counts.draws++, pipeline = trace.pipelines[s.pipeline], layout = trace.pipelineLayouts[pipeline?.layout];
      const groups = [...s.groups].sort((x, y) => x[0] - y[0]).map(([i, v]) => v ? `${i}:L${v.layout}:e${v.entries}:d${v.dynamic}` : `${i}:null`);
      const indexed = call.startsWith('drawIndexed'), instances = call.endsWith('Indirect') ? null : a[1] ?? 1;
      // A set that carried dynamic offsets earlier in this pass and carries none now, or is not in this pipeline's layout at all.
      const stale = [...s.everDynamic].filter(i => !(s.groups.get(i)?.dynamic) || (layout && i >= layout.length)).sort();
      const key = JSON.stringify({call, pipeline: s.pipeline, pass: s.shape, groups, vertexSlots: [...s.slots].sort(), index: indexed ? s.index : undefined,
        instanced: instances === null ? 'indirect' : instances > 1, firstInstance: (indexed ? a[4] : a[3]) ? true : undefined, baseVertex: indexed && a[3] ? true : undefined,
        dynamicDropped: stale.length ? stale : undefined});
      let id = sigIds.get(key);
      if (id === undefined) { sigIds.set(key, id = trace.signatures.length); trace.signatures.push({id, n: 0, first: ordinal, ...JSON.parse(key)}); }
      trace.signatures[id].n++;
      run = !cfg.skipSignatures.includes(id) && (!cfg.onlySignatures || cfg.onlySignatures.includes(id)) &&
        (!cfg.drawRange || (ordinal >= cfg.drawRange[0] && ordinal < cfg.drawRange[1]));
      const row = [ordinal, trace.counts.submits, s.id, id, run ? 1 : 0, ...a.map(Number)];
      if (trace.draws.length < cfg.full) trace.draws.push(row); else { trace.tail.push(row); if (trace.tail.length > 40) trace.tail.shift(); }
      if (!run) trace.counts.dropped++;
    });
    return run ? real.apply(this, a) : undefined;
  });

  trace.report = () => ({config: cfg, lost: trace.lost, counts: {...trace.counts, layouts: trace.layouts.length, emptyLayouts: trace.layouts.filter(l => !l.entries.length).length,
    pipelineLayouts: trace.pipelineLayouts.length, pipelines: trace.pipelines.length, signatures: trace.signatures.length},
    signatures: trace.signatures, pipelines: trace.pipelines.slice(0, 80), pipelineLayouts: trace.pipelineLayouts.slice(0, 80), layouts: trace.layouts.slice(0, 80),
    // [draw ordinal, submits so far, pass, signature, ran, ...arguments]
    draws: trace.draws, tail: trace.tail, errors: trace.errors});
})();
