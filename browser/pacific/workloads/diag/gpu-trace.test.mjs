// SPDX-License-Identifier: BSD-3-Clause
// The recorder against a stand-in WebGPU: signatures, the fill switch and the drop switches.
import assert from 'node:assert/strict';
import fs from 'node:fs';
import test from 'node:test';
import vm from 'node:vm';

const source = fs.readFileSync(new URL('gpu-trace.js', import.meta.url), 'utf8');

function world(config) {
  const drawn = [];
  class GPUAdapter { requestDevice() { return Promise.resolve(new GPUDevice()); } }
  class GPUQueue { submit() {} }
  class GPURenderPassEncoder {
    setPipeline() {} setBindGroup() {} setVertexBuffer() {} setIndexBuffer() {}
    draw(...a) { drawn.push(['draw', ...a]); } drawIndexed(...a) { drawn.push(['drawIndexed', ...a]); }
    drawIndirect() {} drawIndexedIndirect() {}
  }
  class GPUCommandEncoder { beginRenderPass() { return new GPURenderPassEncoder(); } beginComputePass() { return {}; } }
  class GPUDevice {
    lost = new Promise(() => {});
    createBindGroupLayout(d) { return {entries: [...d.entries]}; }
    createPipelineLayout() { return {}; }
    createBindGroup(d) { return {entries: [...d.entries]}; }
    createRenderPipeline() { return {}; }
    createRenderPipelineAsync() { return Promise.resolve({}); }
    createRenderBundleEncoder() { return {}; }
    createBuffer(d) { return {buffer: d.label}; }
  }
  const g = {GPUAdapter, GPUQueue, GPURenderPassEncoder, GPUCommandEncoder, GPUDevice, GPUShaderStage: {VERTEX: 1}, GPUBufferUsage: {UNIFORM: 64},
    __injectConfig: config};
  g.globalThis = g;
  vm.runInNewContext(source, g);
  // Reports cross from the script's realm: copy them before comparing.
  const report = () => JSON.parse(JSON.stringify(g.__gpuTrace.report()));
  return {g, drawn, report, device: new GPUDevice(), encoder: new GPUCommandEncoder()};
}

function frame({device, encoder}) {
  const empty = device.createBindGroupLayout({entries: []});
  const dynamic = device.createBindGroupLayout({entries: [{binding: 0, visibility: 3, buffer: {hasDynamicOffset: true}}]});
  const layout = device.createPipelineLayout({bindGroupLayouts: [dynamic, empty]});
  const pipeline = device.createRenderPipeline({layout, vertex: {buffers: [{arrayStride: 12, attributes: [{shaderLocation: 0, format: 'float32x3', offset: 0}]}]},
    fragment: {targets: [{format: 'rgba8unorm'}]}});
  const withOffset = device.createBindGroup({layout: dynamic, entries: [{binding: 0, resource: {}}]});
  const none = device.createBindGroup({layout: empty, entries: []});
  const pass = encoder.beginRenderPass({colorAttachments: [{}]});
  pass.setPipeline(pipeline);
  pass.setVertexBuffer(0, {});
  pass.setIndexBuffer({}, 'uint16');
  pass.setBindGroup(0, withOffset, [0]);
  pass.setBindGroup(1, withOffset, [256]);
  pass.drawIndexed(6, 1, 0, 0, 0);
  pass.setBindGroup(1, none);
  pass.drawIndexed(36, 1, 0, 0, 5);
  return {none};
}

test('draws are grouped by the state that reaches the driver', () => {
  const w = world();
  frame(w);
  const report = w.report();
  assert.equal(report.counts.draws, 2);
  assert.equal(report.counts.emptyLayouts, 1);
  assert.equal(report.counts.emptyBindGroups, 1);
  assert.deepEqual(report.signatures[0].groups, ['0:L1:e1:d1', '1:L1:e1:d1']);
  assert.deepEqual(report.signatures[1].groups, ['0:L1:e1:d1', '1:L0:e0:d0']);
  assert.deepEqual(report.signatures[1].dynamicDropped, [1]);
  assert.equal(report.signatures[1].firstInstance, true);
  assert.equal('firstInstance' in report.signatures[0], false);
  assert.deepEqual(report.pipelineLayouts, [[1, 0]]);
  assert.equal(w.drawn.length, 2);
});

test('the fill switch leaves no empty bind group', () => {
  const w = world({fillEmptyGroups: true});
  const {none} = frame(w);
  assert.equal(none.entries.length, 1);
  assert.deepEqual(w.report().signatures[1].groups, ['0:L1:e1:d1', '1:L0:e1:d0']);
});

test('draws are dropped by signature or by ordinal, and still counted', () => {
  let w = world({skipSignatures: [1]});
  frame(w);
  assert.deepEqual(w.drawn.map(d => d[1]), [6]);
  assert.equal(w.report().counts.dropped, 1);
  w = world({drawRange: [1, 2]});
  frame(w);
  assert.deepEqual(w.drawn.map(d => d[1]), [36]);
  w = world({onlySignatures: [0]});
  frame(w);
  assert.deepEqual(w.drawn.map(d => d[1]), [6]);
});
