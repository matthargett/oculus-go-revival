// SPDX-License-Identifier: BSD-3-Clause
// Host test for pages/xr-status.js: a stand-in WebXR, WebGL and WebGPU check
// that the observer reports what the page was given, per window of frames.
// Run: node --test
import assert from 'node:assert/strict';
import fs from 'node:fs';
import test from 'node:test';
import vm from 'node:vm';

const source = fs.readFileSync(new URL('pages/xr-status.js', import.meta.url), 'utf8');

function world() {
  class XRJointSpace {}
  class XRSession extends EventTarget {
    constructor(features) { super(); this.enabledFeatures = features; this.inputSources = []; this.head = {x: 0, y: 1.6, z: 0}; }
    requestReferenceSpace(type) { return type === 'bounded-floor' ? Promise.reject(Error('no')) : Promise.resolve({type}); }
    updateRenderState() {}
    frame() { return Object.assign(new XRFrame(), {session: this}); }
  }
  class XRFrame {
    getViewerPose() { return {transform: {position: {...this.session.head}}, views: [{}, {}]}; }
    getJointPose(joint) { return joint.lost ? null : {radius: 0.01}; }
    fillPoses(spaces, base, out) { return spaces.length > 0; }
  }
  class XRSystem { requestSession(mode, init = {}) {
    return mode === 'immersive-ar' ? Promise.reject(Error('unsupported')) : Promise.resolve(new XRSession([...(init.requiredFeatures ?? []), 'local', 'viewer'])); } }
  class XRWebGLBinding { createProjectionLayer(init) { return {textureArrayLength: init.textureType === 'texture-array' ? 2 : 1}; } }
  class XRGPUBinding { createProjectionLayer() { return {textureArrayLength: 2}; } }
  const ext = {framebufferTextureMultiviewOVR() { return 'attached'; }};
  class WebGL2RenderingContext { getExtension(name) { return name === 'OVR_multiview2' ? ext : name === 'EXT_float_blend' ? {} : null; } }
  class GPUDevice { createRenderPipeline(d) { return d; } createRenderPipelineAsync(d) { return Promise.resolve(d); } }
  class GPU { requestAdapter() { return Promise.resolve({features: new Set(['texture-compression-etc2', 'chromium-experimental-multiview']), limits: {maxViewInstanceCount: 4}}); } }
  const g = {XRJointSpace, XRSession, XRFrame, XRSystem, XRWebGLBinding, XRGPUBinding, WebGL2RenderingContext, GPUDevice, GPU,
    Event, EventTarget, Object, Math, Promise, WeakSet, Set, Array, String};
  g.globalThis = g;
  vm.runInNewContext(source, g);
  return g;
}
const controller = {gamepad: {}}, hand = side => ({hand: {size: 25}, gamepad: {}, handedness: side});

test('the session request, what was granted, reference spaces and the output are recorded', async () => {
  const g = world(), xr = new g.XRSystem(), status = g.__pacificXR.status;
  await xr.requestSession('inline');
  assert.equal(status.request, null);
  const session = await xr.requestSession('immersive-vr', {requiredFeatures: ['webgpu'], optionalFeatures: ['local-floor', 'hand-tracking']});
  await null;
  assert.equal(JSON.stringify(status.request), '{"mode":"immersive-vr","required":["webgpu"],"optional":["local-floor","hand-tracking"]}');
  // Asked for is not given: hand-tracking was optional and is not in the session's list.
  assert.equal(status.granted.join(), 'webgpu,local,viewer');
  assert.equal(status.session, true);
  await session.requestReferenceSpace('local-floor');
  await session.requestReferenceSpace('bounded-floor').catch(() => {});
  await null;
  assert.equal(status.referenceSpaces.join(), 'local-floor');
  assert.equal(status.refused.join(), 'bounded-floor');
  session.updateRenderState({baseLayer: {}});
  assert.equal(JSON.stringify(status.output), '{"binding":"webgl","kind":"base-layer"}');
  new g.XRGPUBinding().createProjectionLayer({});
  assert.equal(JSON.stringify(status.output), '{"binding":"webgpu","kind":"projection","textureType":"texture","textureArrayLength":2}');
  session.dispatchEvent(new Event('end'));
  assert.equal(status.session, false);
  await xr.requestSession('immersive-ar').catch(() => {});
  await null;
  assert.equal(status.request.error, 'unsupported');
});

test('a window holds the frames, sources, joints and head movement since the last one', async () => {
  const g = world(), session = await new g.XRSystem().requestSession('immersive-vr'), api = g.__pacificXR;
  await null;
  const draw = (n, each) => { for (let i = 0; i < n; i++) { const f = session.frame(); f.getViewerPose(); f.getViewerPose(); each?.(f, i); } };
  session.inputSources = [controller];
  draw(8);
  assert.equal(JSON.stringify(api.window()), '{"frames":8,"views":2,"controllers":1,"hands":0,"joints":0,"headMoved":0,"headY":1.6}');
  // Hands appear, the page reads both of them, and the head moves 0.3 m.
  session.inputSources = [hand('left'), hand('right')];
  const joint = new g.XRJointSpace();
  draw(12, (f, i) => { for (let j = 0; j < 50; j++) f.getJointPose(joint); session.head.x = 0.025 * (i + 1); });
  const seen = api.window(false);
  assert.equal(JSON.stringify(seen), '{"frames":12,"views":2,"controllers":0,"hands":2,"joints":50,"headMoved":0.275,"headY":1.6}');
  assert.equal(api.window().frames, 12);
  // Filled joints count as read ones; a lost joint and a list that is not hand joints do not.
  draw(4, f => { f.fillPoses([joint, joint, joint], null, []); f.getJointPose({lost: true}); f.fillPoses([{}, {}], null, []); });
  assert.equal(api.window().joints, 3);
  assert.equal(api.status.frames, 24);
  // A window that starts while the head is away measures from there, not from the session's first pose.
  draw(4);
  assert.equal(api.window().headMoved, 0);
  // What a browser gives on a runtime that tracks hands and controllers: a bare hand has a gamepad for its
  // pinch and hand profiles; a held controller whose hand is tracked is one source, and counts as both.
  const bare = {...hand('left'), profiles: ['generic-hand-select-grasp', 'generic-hand-select', 'generic-hand', 'generic-trigger-squeeze']};
  const held = {...hand('right'), profiles: ['oculus-touch', 'generic-trigger-squeeze-thumbstick']};
  session.inputSources = [bare, held];
  draw(8);
  assert.deepEqual((({controllers, hands}) => ({controllers, hands}))(api.window()), {controllers: 1, hands: 2});
  session.inputSources = [{...held, handedness: 'left'}, held];
  draw(8);
  assert.deepEqual((({controllers, hands}) => ({controllers, hands}))(api.window()), {controllers: 2, hands: 2});
  session.inputSources = [{gamepad: {}, profiles: ['oculus-touch', 'generic-trigger-squeeze-thumbstick']}];
  draw(8);
  assert.deepEqual((({controllers, hands}) => ({controllers, hands}))(api.window()), {controllers: 1, hands: 0});
  // Frames of a session that is not immersive are not counted.
  const inline = await new g.XRSystem().requestSession('inline');
  Object.assign(new g.XRFrame(), {session: inline}).getViewerPose();
  assert.equal(api.window().frames, 0);
});

test('multiview: the extension a context was given, the calls made with it, and WebGPU view counts', async () => {
  const g = world(), status = g.__pacificXR.status, gl = new g.WebGL2RenderingContext();
  assert.equal(gl.getExtension('OCULUS_multiview'), null);
  gl.getExtension('EXT_float_blend');
  assert.equal(status.webglMultiview.length, 0);
  const ext = gl.getExtension('OVR_multiview2');
  gl.getExtension('OVR_multiview2');
  assert.equal(status.webglMultiview.join(), 'OVR_multiview2');
  assert.equal(status.multiviewCalls, 0);
  assert.equal(ext.framebufferTextureMultiviewOVR(), 'attached');
  assert.equal(status.multiviewCalls, 1);
  new g.XRWebGLBinding().createProjectionLayer({textureType: 'texture-array'});
  assert.equal(JSON.stringify(status.output), '{"binding":"webgl","kind":"projection","textureType":"texture-array","textureArrayLength":2}');
  await new g.GPU().requestAdapter();
  await null;
  assert.equal(status.webgpuMultiview.join(), 'chromium-experimental-multiview');
  assert.equal(status.webgpuMaxViews, 4);
  const device = new g.GPUDevice();
  device.createRenderPipeline({});
  await device.createRenderPipelineAsync({viewCount: 2});
  assert.equal(status.multiviewPipelines, 1);
});

test('loading it twice changes nothing', () => {
  const g = world(), api = g.__pacificXR, request = g.XRSystem.prototype.requestSession;
  vm.runInNewContext(source, g);
  assert.equal(g.__pacificXR, api);
  assert.equal(g.XRSystem.prototype.requestSession, request);
});
