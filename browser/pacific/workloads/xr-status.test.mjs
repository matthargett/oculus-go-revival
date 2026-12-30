// SPDX-License-Identifier: BSD-3-Clause
// Host test for pages/xr-status.js: a stand-in WebXR, WebGL, WebGPU and Gamepad
// API check that the observer reports what the page was given, per window, and
// that it leaves the Gamepad API alone until it is armed. Below that, the
// page-script stand-ins (pages/fixtures/virtual-pads.js) as the observer sees
// them, and the shape tables of the test page (pages/pad-shapes.js).
// Run: node --test
import assert from 'node:assert/strict';
import fs from 'node:fs';
import test from 'node:test';
import vm from 'node:vm';

const source = fs.readFileSync(new URL('pages/xr-status.js', import.meta.url), 'utf8');

// `host` is the test's side of the stand-in page: the pads navigator.getGamepads() returns and how often
// it was asked, a clock, the frame callbacks waiting, the window's listeners and Resource Timing.
function world(host = {}) {
  Object.assign(host, {pads: [], polls: 0, now: 0, frames: [], listeners: new Map(), bus: new EventTarget(), resources: null, ...host});
  const navigator = {getGamepads() { host.polls++; return host.pads; }};
  const performance = {now: () => host.now};
  const requestAnimationFrame = f => host.frames.push(f);
  const listen = sign => (type, handler, capture) => {
    host.listeners.set(type, (host.listeners.get(type) ?? 0) + sign);
    host.bus[sign > 0 ? 'addEventListener' : 'removeEventListener'](type, handler, capture);
  };
  class PerformanceObserver { constructor(f) { host.resources = entries => f({getEntries: () => entries}); } observe() {} }
  // host.effect is the promise the browser's own method gave for the latest call.
  class GamepadHapticActuator { playEffect(type) { return host.effect = type === 'dual-rumble' ? Promise.resolve('complete') : Promise.reject(new TypeError('no')); } }
  class XRJointSpace {}
  class XRSession extends EventTarget {
    constructor(features) { super(); this.enabledFeatures = features; this.inputSources = []; this.head = {x: 0, y: 1.6, z: 0}; }
    requestReferenceSpace(type) { return type === 'bounded-floor' ? Promise.reject(Error('no')) : Promise.resolve({type}); }
    updateRenderState() {}
    frame() { return Object.assign(new XRFrame(), {session: this}); }
  }
  class XRFrame {
    getViewerPose() { return {transform: {position: {...this.session.head}}, views: [{}, {}]}; }
    getPose(space) { return space.pose ?? null; }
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
    navigator, performance, requestAnimationFrame, PerformanceObserver, GamepadHapticActuator,
    addEventListener: listen(1), removeEventListener: listen(-1),
    Event, EventTarget, Object, Math, Promise, WeakSet, Set, Array, String};
  g.globalThis = g;
  if (!host.bare) vm.runInNewContext(source, g);
  return g;
}
// The same page before any script of ours has run.
world.bare = host => world(Object.assign(host, {bare: true}));
const controller = {gamepad: {}}, hand = side => ({hand: {size: 25}, gamepad: {}, handedness: side});
// The fields a window had before pads and sources were added, as the JSON they have always been.
const frames = ({frames, views, controllers, hands, joints, headMoved, headY}) => JSON.stringify({frames, views, controllers, hands, joints, headMoved, headY});
const button = value => ({pressed: value > 0.5, touched: value > 0, value});
const pad = (id, more = {}) => ({id, index: 0, connected: true, mapping: 'standard', timestamp: 1, axes: [0, 0, 0, 0],
  buttons: Array.from({length: 17}, () => button(0)), vibrationActuator: null, ...more});
// One frame of the page outside a session: every callback that was waiting runs once.
const paint = host => { for (const f of host.frames.splice(0)) f(host.now); };
const settled = () => new Promise(resolve => setTimeout(resolve, 0));
const emit = (host, type, more) => host.bus.dispatchEvent(Object.assign(new Event(type), more));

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
  assert.equal(frames(api.window()), '{"frames":8,"views":2,"controllers":1,"hands":0,"joints":0,"headMoved":0,"headY":1.6}');
  // Hands appear, the page reads both of them, and the head moves 0.3 m.
  session.inputSources = [hand('left'), hand('right')];
  const joint = new g.XRJointSpace();
  draw(12, (f, i) => { for (let j = 0; j < 50; j++) f.getJointPose(joint); session.head.x = 0.025 * (i + 1); });
  const seen = api.window(false);
  assert.equal(frames(seen), '{"frames":12,"views":2,"controllers":0,"hands":2,"joints":50,"headMoved":0.275,"headY":1.6}');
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

// ----- game pads, input sources and models -----
// A window as the trainer gets it: by value through Runtime.evaluate, which keeps what JSON keeps.
const json = value => JSON.parse(JSON.stringify(value));
const unarmedPads = '{"armed":false,"seen":[],"events":{"gamepadconnected":0,"gamepaddisconnected":0,"at":[]},"changed":[],' +
  '"touches":{"api":null,"samples":0,"max":0},"pointer":{"moves":0,"distance":0},"sensors":{"api":null,"samples":0},' +
  '"haptics":{"actuator":false,"effects":[],"calls":0,"complete":0,"preempted":0,"rejected":0,"other":0},"inSession":null,"keys":{}}';
const listening = host => [...host.listeners.values()].reduce((a, b) => a + b, 0);

test('unarmed, the default: no Gamepad API call, no listener and no frame loop of its own', async () => {
  const host = {}, g = world(host), api = g.__pacificXR;
  host.pads = [pad('Wireless Controller (STANDARD GAMEPAD Vendor: 054c Product: 05c4)')];
  // Outside a session nothing ticks.
  host.now = 500;
  let seen = api.window();
  assert.deepEqual([seen.ms, seen.clock, seen.ticks], [500, 'none', 0]);
  assert.equal(JSON.stringify(seen.pads), unarmedPads);
  assert.equal(JSON.stringify(seen.sources), '{"length":0,"changes":[]}');
  assert.equal(JSON.stringify(seen.models), '[]');
  // In a session the XR frames tick. The pad is there, its events fire, and none of it is looked at.
  const session = await new g.XRSystem().requestSession('immersive-vr');
  await null;
  for (let i = 0; i < 6; i++) session.frame().getViewerPose();
  emit(host, 'gamepadconnected', {gamepad: host.pads[0]});
  emit(host, 'keydown', {key: 'Enter'});
  emit(host, 'pointermove', {clientX: 5, clientY: 5});
  // The page's own haptic calls are not counted either, and the page gets the browser's promise itself:
  // a rejection the page does not catch stays the page's.
  const actuator = new g.GamepadHapticActuator();
  assert.equal(actuator.playEffect('dual-rumble'), host.effect);
  const refused = actuator.playEffect('trigger-resistance');
  assert.equal(refused, host.effect);
  await assert.rejects(refused);
  await settled();
  host.now = 800;
  seen = api.window();
  assert.deepEqual([seen.ms, seen.clock, seen.ticks, seen.frames], [300, 'xr', 6, 6]);
  assert.equal(JSON.stringify(seen.pads), unarmedPads);
  assert.equal(JSON.stringify(api.status.pads), unarmedPads);
  assert.deepEqual([host.polls, host.frames.length, listening(host)], [0, 0, 0]);
  // Disarming what was never armed changes nothing either.
  assert.equal(api.pads(false), false);
  assert.deepEqual([host.polls, host.frames.length, listening(host)], [0, 0, 0]);
});

test('armed outside a session: the observer\'s own frame loop is the clock, and every pad field is filled', async () => {
  const host = {}, g = world(host), api = g.__pacificXR;
  const actuator = Object.assign(new g.GamepadHapticActuator(), {effects: ['dual-rumble', 'trigger-rumble']});
  const ds4 = pad('Wireless Controller (STANDARD GAMEPAD Vendor: 054c Product: 05C4)', {index: 1, vibrationActuator: actuator, touchEvents: null});
  assert.equal(api.pads(true), true);
  assert.equal(api.pads(true), true);
  assert.equal(host.frames.length, 1);
  assert.deepEqual(Object.fromEntries(host.listeners), {gamepadconnected: 1, gamepaddisconnected: 1, pointermove: 1, keydown: 1});
  const step = change => { host.now += 16; ds4.timestamp = host.now; change?.(); paint(host); };
  paint(host);                                                 // tick 1: nothing connected yet
  host.pads = [null, ds4];
  emit(host, 'gamepadconnected', {gamepad: ds4});
  step();                                                      // tick 2: first sight
  step(() => { ds4.axes = [0.5, -0.05, 0, 1]; });              // axes 0 and 3 move; 0.05 on axis 1 is noise
  step(() => { ds4.buttons[0] = button(1); ds4.buttons[6] = button(1); ds4.buttons[7] = button(0.4); });
  step(() => { ds4.buttons[0] = button(0); ds4.touchEvents = [{touchId: 0}, {touchId: 1}]; });
  host.now += 16; ds4.touchEvents = [{touchId: 0}]; paint(host);  // tick 6: listed, but its timestamp stood still
  emit(host, 'pointermove', {clientX: 10, clientY: 10});
  emit(host, 'pointermove', {clientX: 13, clientY: 14});      // 5 px from the last position
  emit(host, 'pointermove', {clientX: 13, clientY: 14, movementX: 6, movementY: 8});   // pointer lock: 10 px by movement
  for (const key of ['Enter', 'GoBack', 'Enter']) emit(host, 'keydown', {key});
  // The page's own haptic calls: one that completes, one the browser refuses.
  assert.equal(await ds4.vibrationActuator.playEffect('dual-rumble', {duration: 50}), 'complete');
  await assert.rejects(ds4.vibrationActuator.playEffect('trigger-resistance'));
  // Unplug and plug: one disconnect, a second connect.
  emit(host, 'gamepaddisconnected', {gamepad: ds4});
  host.pads = [null, null];
  host.now += 16; paint(host);                                 // tick 7
  host.pads = [null, ds4];
  emit(host, 'gamepadconnected', {gamepad: ds4});
  step();                                                      // tick 8
  await settled();
  const seen = json(api.window());
  assert.deepEqual([seen.clock, seen.ticks, seen.ms, seen.frames], ['raf', 8, 112, 0]);
  assert.deepEqual(seen.pads.seen, [{index: 1, id: ds4.id, vendor: '054c', product: '05c4', mapping: 'standard', buttons: 17, axes: 4, present: 6, advanced: 4}]);
  assert.deepEqual(seen.pads.events, {gamepadconnected: 2, gamepaddisconnected: 1, at: [{tick: 1, type: 'gamepadconnected', index: 1},
    {tick: 6, type: 'gamepaddisconnected', index: 1}, {tick: 7, type: 'gamepadconnected', index: 1}]});
  assert.deepEqual(seen.pads.changed, [{index: 1, axes: [0, 3], pressed: [0, 6], between: [7]}]);
  assert.deepEqual(seen.pads.touches, {api: 'touchEvents', samples: 3, max: 2});
  assert.deepEqual(seen.pads.pointer, {moves: 3, distance: 15});
  assert.deepEqual(seen.pads.sensors, {api: null, samples: 0});
  assert.deepEqual(seen.pads.haptics, {actuator: true, effects: ['dual-rumble', 'trigger-rumble'], calls: 2, complete: 1, preempted: 0, rejected: 1, other: 0});
  assert.deepEqual(seen.pads.keys, {Enter: 2, GoBack: 1});
  assert.deepEqual([seen.pads.armed, seen.pads.inSession], [true, null]);
  assert.equal(host.polls, 8);
  // Disarmed: the listeners are gone, the loop runs out, the Gamepad API is left alone again.
  assert.equal(api.pads(false), false);
  assert.equal(listening(host), 0);
  paint(host); paint(host);
  emit(host, 'keydown', {key: 'Enter'});
  assert.deepEqual([host.polls, host.frames.length], [8, 0]);
  // The window that was running when the observer was disarmed says it was armed; the next one does not.
  assert.equal(api.window().pads.armed, true);
  // A haptic call after that is the page's alone again.
  assert.equal(await ds4.vibrationActuator.playEffect('dual-rumble', {duration: 50}), 'complete');
  await settled();
  const after = json(api.window());
  assert.deepEqual([after.clock, after.ticks, after.pads.armed, after.pads.seen.length, after.pads.keys], ['none', 0, false, 0, {}]);
  assert.equal(JSON.stringify(after.pads), unarmedPads);
  // Armed again, the loop starts again, once.
  api.pads(true);
  assert.equal(host.frames.length, 1);
});

test('armed pads: the touch attribute by either name, a motion attribute, a stand-in actuator, other id forms', async () => {
  const host = {}, g = world(host), api = g.__pacificXR;
  const results = ['preempted', 'invalid-parameter'];
  const plain = {effects: ['dual-rumble'], playEffect() { return Promise.resolve(results.shift()); }};
  // Firefox's id form, the specification's touch attribute, and the retired GamepadPose for motion.
  host.pads = [pad('054c-0ce6-DualSense Wireless Controller', {touches: [{touchId: 3}], pose: {angularVelocity: [0, 0, 1], linearAcceleration: null}, vibrationActuator: plain}),
    pad('Unmapped pad', {index: 1, mapping: '', pose: null})];
  api.pads(true);
  paint(host); paint(host);
  // A plain object's method is found on the first look, and counted from then on.
  assert.equal(await plain.playEffect('dual-rumble'), 'preempted');
  assert.equal(await plain.playEffect('dual-rumble'), 'invalid-parameter');
  await settled();
  const seen = json(api.window());
  assert.deepEqual(seen.pads.seen.map(p => [p.vendor, p.product, p.mapping]), [['054c', '0ce6', 'standard'], [null, null, '']]);
  assert.deepEqual(seen.pads.touches, {api: 'touches', samples: 2, max: 1});
  assert.deepEqual(seen.pads.sensors, {api: 'pose', samples: 2});
  assert.deepEqual(seen.pads.haptics, {actuator: true, effects: ['dual-rumble'], calls: 2, complete: 0, preempted: 1, rejected: 0, other: 1});
  // The method that was put on the plain object stays there after disarming, and counts nothing then.
  api.pads(false);
  api.window();
  results.push('complete');
  assert.equal(await plain.playEffect('dual-rumble'), 'complete');
  await settled();
  assert.equal(JSON.stringify(api.window().pads), unarmedPads);
  // A call made while armed is counted when it settles, also if the observer was disarmed in between.
  api.pads(true);
  results.push('complete');
  const late = plain.playEffect('dual-rumble');
  api.pads(false);
  await late;
  await settled();
  assert.deepEqual((({armed, haptics: {calls, complete}}) => [armed, calls, complete])(api.window().pads), [true, 1, 1]);
  // A call that settles after its window was read belongs to that window and to the totals, not to the next
  // window: one that was never armed stays empty.
  api.pads(true);
  let finish;
  results.push(new Promise(resolve => { finish = resolve; }));
  const slow = plain.playEffect('dual-rumble');
  api.pads(false);
  assert.deepEqual((({calls, complete}) => [calls, complete])(api.window().pads.haptics), [1, 0]);
  const before = api.status.pads.haptics.complete;
  finish('complete');
  await slow;
  await settled();
  assert.equal(JSON.stringify(api.window().pads), unarmedPads);
  assert.equal(api.status.pads.haptics.complete, before + 1);
});

test('armed inside a session: XR frames are the clock, and a pad there is live, stale or absent', async () => {
  const host = {}, g = world(host), api = g.__pacificXR;
  const xbox = pad('Xbox Wireless Controller (STANDARD GAMEPAD Vendor: 045e Product: 0b13)', {buttons: Array.from({length: 18}, () => button(0))});
  host.pads = [xbox];
  const session = await new g.XRSystem().requestSession('immersive-vr');
  await null;
  api.pads(true);
  const draw = (n, each) => { for (let i = 0; i < n; i++) { each?.(i); session.frame().getViewerPose(); } };
  // The page's frame loop does not tick in a session: on the headset it stands still, under an emulator it runs.
  paint(host); paint(host);
  draw(5);
  let seen = json(api.window());
  assert.deepEqual([seen.clock, seen.ticks, seen.frames, seen.pads.inSession], ['xr', 5, 5, 'stale']);
  assert.deepEqual(seen.pads.seen, [{index: 0, id: xbox.id, vendor: '045e', product: '0b13', mapping: 'standard', buttons: 18, axes: 4, present: 5, advanced: 0}]);
  draw(5, i => { xbox.timestamp += 4; xbox.axes = [0, 0, i / 4, 0]; });
  seen = json(api.window());
  assert.deepEqual([seen.pads.inSession, seen.pads.seen[0].advanced, seen.pads.changed[0].axes], ['live', 5, [2]]);
  // An empty slot, and an entry that says it is not connected, are both absent, and neither is listed.
  host.pads = [null];
  draw(3);
  assert.equal(api.window().pads.inSession, 'absent');
  host.pads = [{...xbox, connected: false}];
  draw(2);
  seen = json(api.window());
  assert.deepEqual([seen.pads.inSession, seen.pads.seen, seen.pads.changed], ['absent', [], []]);
  assert.equal(host.polls, 15);
  // A sample that arrived while nobody looked is not an advance. Disarmed and armed again, the first look
  // only marks where the pad stands: an entry that stands still from then on is stale, however much later
  // its timestamp is than at the last armed look.
  host.pads = [xbox];
  api.pads(false);
  xbox.timestamp += 100;
  draw(2);
  api.pads(true);
  api.window();
  draw(6);
  seen = json(api.window());
  assert.deepEqual([seen.pads.inSession, seen.pads.seen[0].present, seen.pads.seen[0].advanced], ['stale', 6, 0]);
  // From that mark on an advance counts, and one is enough for the window to be live.
  draw(3, i => { if (i === 1) xbox.timestamp += 4; });
  seen = json(api.window());
  assert.deepEqual([seen.pads.inSession, seen.pads.seen[0].advanced], ['live', 1]);
  assert.equal(host.polls, 24);
  // After the session the frame loop is the clock again, and inSession has nothing to say.
  session.dispatchEvent(new Event('end'));
  paint(host);
  seen = api.window();
  assert.deepEqual([seen.clock, seen.ticks, seen.pads.inSession], ['raf', 1, null]);
  // The other way round, armed all along: the pad is sampled on the page, a last sample arrives as the
  // session hides the page, and inside the session nothing more does. The first XR look is a new mark.
  const again = await new g.XRSystem().requestSession('immersive-vr');
  await null;
  for (let i = 0; i < 3; i++) { xbox.timestamp += 4; paint(host); }
  xbox.timestamp += 4;
  api.window();
  for (let i = 0; i < 5; i++) again.frame().getViewerPose();
  seen = json(api.window());
  assert.deepEqual([seen.clock, seen.pads.inSession, seen.pads.seen[0].advanced], ['xr', 'stale', 0]);
});

test('input sources: profiles, the gamepad and what changed on it, haptic actuators, the grip pose, source changes', async () => {
  const g = world(), session = await new g.XRSystem().requestSession('immersive-vr'), api = g.__pacificXR;
  await null;
  const touch = handedness => ({handedness, targetRayMode: 'tracked-pointer', profiles: ['oculus-touch', 'generic-trigger-squeeze-thumbstick'], gripSpace: {pose: null},
    gamepad: {mapping: 'xr-standard', axes: [0, 0, 0, 0], buttons: Array.from({length: 7}, () => button(0)), hapticActuators: []}});
  const at = (x, more) => ({transform: {position: {x, y: 1, z: -0.3}}, emulatedPosition: false, ...more});
  const left = touch('left'), right = touch('right');
  const change = (added, removed) => session.dispatchEvent(Object.assign(new Event('inputsourceschange'), {added, removed}));
  session.inputSources = [left, right];
  change([left, right], []);
  // The page reads the right grip every frame and never the left one. Sources are looked at on frames 1 and 5.
  for (let i = 0; i < 8; i++) {
    if (i === 4) { right.gamepad.buttons[0] = button(0.5); right.gamepad.buttons[4] = button(1); right.gamepad.axes = [0, 0, 0.8, 0.05]; }
    const frame = session.frame();
    frame.getViewerPose();
    right.gripSpace.pose = at(0.01 * Math.min(i, 5), i === 6 ? {angularVelocity: {x: 0, y: 3, z: 4}} : {});
    assert.equal(frame.getPose(right.gripSpace), right.gripSpace.pose);
    assert.equal(frame.getPose({pose: at(9)}).transform.position.x, 9);    // some other space: passed through, not counted
    assert.equal(frame.getPose(left.targetRaySpace ?? {}), null);
  }
  let seen = json(api.window());
  assert.equal(Array.isArray(seen.sources), false);
  assert.deepEqual(Array.from(seen.sources), [
    {handedness: 'left', targetRayMode: 'tracked-pointer', profiles: ['oculus-touch', 'generic-trigger-squeeze-thumbstick'], hand: false, mapping: 'xr-standard', buttons: 7, axes: 4,
      changed: {axes: [], pressed: [], between: []}, hapticActuators: 0, pose: {gripMoved: null, emulatedPosition: null, angularVelocityMax: null}},
    {handedness: 'right', targetRayMode: 'tracked-pointer', profiles: ['oculus-touch', 'generic-trigger-squeeze-thumbstick'], hand: false, mapping: 'xr-standard', buttons: 7, axes: 4,
      changed: {axes: [2], pressed: [4], between: [0]}, hapticActuators: 0, pose: {gripMoved: 0.05, emulatedPosition: false, angularVelocityMax: 5}}]);
  assert.deepEqual([seen.sources.length, seen.sources[1].profiles[0], seen.controllers], [2, 'oculus-touch', 2]);
  assert.deepEqual(seen.sources.changes, [{tick: 0, added: [left.profiles, right.profiles], removed: []}]);
  // Both go: the next window has the change and no source. A hand that comes is a source too.
  session.inputSources = [];
  change([], [left, right]);
  for (let i = 0; i < 4; i++) session.frame().getViewerPose();
  seen = json(api.window());
  assert.deepEqual([seen.sources.length, seen.controllers], [0, 0]);
  assert.deepEqual(seen.sources.changes, [{tick: 0, added: [], removed: [left.profiles, right.profiles]}]);
  session.inputSources = [{...hand('left'), targetRayMode: 'tracked-pointer', profiles: ['generic-hand']}];
  for (let i = 0; i < 4; i++) session.frame().getViewerPose();
  seen = json(api.window());
  assert.deepEqual([seen.sources.length, seen.sources[0].hand, seen.sources[0].mapping, seen.sources[0].hapticActuators], [1, true, null, null]);
});

test('models: the page\'s own list per window, or the profile files it fetched when it says nothing', () => {
  const host = {}, g = world(host), api = g.__pacificXR;
  const fetchOf = (name, more) => ({name: 'http://127.0.0.1:8000/vendor/webxr-samples/6d548461/deps/profiles/' + name, responseStatus: 200, decodedBodySize: 10, responseEnd: host.now, ...more});
  host.now = 100;
  host.resources([fetchOf('profilesList.json'), fetchOf('oculus-touch/profile.json'), fetchOf('oculus-touch/left.glb'), fetchOf('oculus-touch/left.glb'),
    fetchOf('oculus-go/profile.json', {responseStatus: 404}), fetchOf('generic-hand/right.glb', {responseStatus: 0, decodedBodySize: 0}),
    {name: 'http://127.0.0.1:8000/pages/xr-status.js', responseStatus: 200, decodedBodySize: 10, responseEnd: 100}]);
  host.now = 150;
  assert.deepEqual(json(api.window()).models, [{drawn: null, from: 'registry', key: 'oculus-touch', files: ['profile.json', 'left.glb'], inWindow: 3}]);
  // Still the model of a later window, in which nothing was fetched.
  assert.deepEqual(json(api.window()).models, [{drawn: null, from: 'registry', key: 'oculus-touch', files: ['profile.json', 'left.glb'], inWindow: 0}]);
  // A page that speaks is believed instead.
  const ds4 = {kind: 'pad', index: 0, drawn: false, from: 'own', key: 'ds4'}, touch = {kind: 'source', index: 1, drawn: true, from: 'registry', key: 'oculus-touch'};
  api.models([ds4]);
  api.models([{...ds4, drawn: true}, touch]);
  assert.deepEqual(json(api.window()).models, [{...ds4, drawn: true}, touch]);
  // A model that goes was still drawn in the window in which it went, and is not in the next.
  api.models([touch]);
  assert.deepEqual(json(api.window()).models, [{...ds4, drawn: true}, touch]);
  assert.deepEqual(json(api.window()).models, [touch]);
  assert.deepEqual(json(api.status.models), [{...ds4, drawn: true}, touch]);
});

test('status holds the same fields as running totals', async () => {
  const host = {}, g = world(host), api = g.__pacificXR;
  host.pads = [pad('Xbox Wireless Controller (STANDARD GAMEPAD Vendor: 045e Product: 0b13)')];
  api.pads(true);
  for (let i = 0; i < 3; i++) { host.now += 10; host.pads[0].timestamp = host.now; paint(host); }
  assert.equal(api.window().ticks, 3);
  const session = await new g.XRSystem().requestSession('immersive-vr');
  await null;
  session.inputSources = [controller];
  for (let i = 0; i < 4; i++) session.frame().getViewerPose();
  const seen = json(api.window()), status = json({...api.status});
  assert.deepEqual([seen.ticks, seen.clock, seen.pads.seen[0].present, seen.pads.inSession, seen.sources.length], [4, 'xr', 4, 'stale', 1]);
  assert.deepEqual([status.ticks, status.clock, status.ms, status.frames, status.pads.seen[0].present, status.pads.seen[0].advanced, status.pads.inSession, status.sources.length],
    [7, 'xr', 30, 4, 7, 2, 'stale', 1]);
  assert.equal(status.pads.armed, true);
});

// ----- the page-script stand-ins (pages/fixtures/virtual-pads.js), seen through the observer -----
const fixture = fs.readFileSync(new URL('pages/fixtures/virtual-pads.js', import.meta.url), 'utf8');
// A page with the stand-ins loaded below the observer, as pad-models.html and an injecting harness load them.
function fakes(mode) {
  const host = {now: 0, timers: []}, g = world.bare(host);
  Object.assign(g, {setInterval: f => host.timers.push(f), dispatchEvent: e => host.bus.dispatchEvent(e), location: {search: ''}, URLSearchParams,
    JSON, Float32Array, Uint32Array, Map, WeakMap, Error, innerWidth: 800, innerHeight: 600, __pacificPadMode: mode});
  vm.runInNewContext(fixture, g);
  vm.runInNewContext(source, g);
  // One page frame every `step` ms until `ms`: the stand-ins' own timer, then the observer's frame loop.
  host.run = (ms, step = 10) => { for (const end = host.now + ms; host.now < end;) { host.now += step; for (const f of host.timers) f(); paint(host); } };
  return [g, host];
}

test('stand-ins: the timeline is a pure function of the time, with the simulator\'s phases', () => {
  const [g] = fakes(), at = (mode, ms) => json(g.__pacificPads.at(mode, ms));
  assert.deepEqual(json(g.__pacificPads.devices), ['ds4-bt', 'ds4v2-bt', 'ds4-usb', 'dualsense-bt', 'edge-bt', 'dualsense-usb', 'xbox-bt', 'xboxone-bt', 'xbox-usb', 'steam-usb',
    'sense-l', 'sense-r', 'sense']);
  assert.deepEqual(at('ds4-bt', 500), {axes: [0, 0, 0, 0], buttons: Array(17).fill(0), contacts: [], gyro: [0, 0, 0], accel: [0, 9.81, 0]});
  assert.deepEqual(at('ds4-bt', 500), at('ds4:full', 500));
  const pressed = (mode, ms) => at(mode, ms).buttons.flatMap((v, i) => v > 0.5 ? [i] : []);
  assert.deepEqual([pressed('xbox', 1050), pressed('xbox', 1150), pressed('xbox', 4250), pressed('xbox', 4450), pressed('xbox', 5750)], [[0], [], [12], [12, 15], [12, 14]]);
  // Sticks: clockwise from up, as the simulator turns them.
  assert.deepEqual([at('xbox', 1200).axes, at('xbox', 1575).axes, at('xbox', 1950).axes, at('xbox', 2700).axes], [[0, -1, 0, 0], [1, 0, 0, 0], [0, 1, 0, 0], [0, 0, 0, -1]]);
  assert.deepEqual([at('xbox', 6050).buttons[6], at('xbox', 6300).buttons[6], at('xbox', 7300).buttons[7], at('xbox', 7300).buttons[6]], [0.5, 1, 1, 0]);
  // Every remaining button in turn, 150 ms down and 50 up: not the south one, which the first press was;
  // what only one device has comes last.
  assert.deepEqual([7800, 8000, 8200, 8400, 8600, 8800, 9000, 9200, 9400, 9600, 9800].map(ms => pressed('xbox', ms)), [[1], [2], [3], [4], [5], [10], [11], [8], [9], [17], []]);
  assert.deepEqual([pressed('xbox', 7960), pressed('xbox:full:sys', 9800), pressed('dualsense', 9600), pressed('steam', 9600), pressed('steam', 9800)], [[], [16], [], [17], [18]]);
  // Touch and motion, for the devices whose report has them; unplugged from 17 s to 19 s.
  // A contact is down for 960 ms of each touch second, then lifted.
  assert.deepEqual([at('ds4', 11240).contacts, at('ds4', 11720).contacts, at('ds4', 11960).contacts, at('ds4', 12240).contacts, at('ds4', 12480).contacts, at('dualsense', 11240).contacts],
    [[[0, 0, 0]], [[0, 0.8, -0.4]], [], [[0, -0.25, 0], [0, 0.25, 0]], [[0, -0.5, 0], [0, 0.5, 0]], []]);
  assert.deepEqual([at('steam', 12240).contacts, at('steam', 12240).axes.slice(4), at('steam', 11720).axes.slice(4)], [[[0, -0.25, 0], [1, 0.25, 0]], [0, 0, -0.25, 0, 0.25, 0], [0, 0, 0.8, -0.4, 0, 0]]);
  // The right pad's y, axis 9, is the one Steam axis that no phase moves: the simulator's timeline does not either.
  assert.deepEqual(Array.from({length: 2000}, (_, i) => at('steam', 11000 + i).axes[9]).filter(v => v !== 0), []);
  assert.deepEqual([at('steam', 6300).axes[4], at('steam', 7300).axes[5]], [1, 1]);
  assert.deepEqual([at('ds4', 13250).gyro, at('ds4', 14250).accel, at('dualsense', 13250).gyro], [[0, 1.5708, 0], [0, 9.505, 2.427], [0, 0, 0]]);
  assert.deepEqual([at('ds4', 16999) === null, at('ds4', 17000), at('ds4', 18999), pressed('ds4', 19250), at('ds4', 25000) === null], [false, null, null, [0], false]);
  assert.deepEqual([pressed('ds4:loop', 20000 + 4250 - 1200), at('ds4:axes', 1000).axes, at('ds4:axes', 5000), pressed('ds4:hold', 1050), pressed('ds4:replug', 1050), pressed('ds4:replug', 250), at('ds4:replug', 2100)],
    [[12], [0, 0, 0, -1], null, [0], [0], [], null]);
  for (const bad of ['ds5', 'ds4:fast', 'DS4', 'ds4;x', 'ds4 xbox steam edge dualsense', 'sense sense']) assert.throws(() => g.__pacificPads.at(bad, 0), /pad/);
});

test('stand-ins: one full pass of each pad, seen through the armed observer', () => {
  // [mode, vendor, product, mapping, buttons, axes, buttons pressed beyond 0 to 15, axes that move]
  for (const [mode, vendor, product, mapping, buttons, axes, more, moving] of [
    ['ds4-bt', '054c', '05c4', 'standard', 17, 4, [], [0, 1, 2, 3]], ['ds4v2-bt', '054c', '09cc', 'standard', 17, 4, [], [0, 1, 2, 3]],
    ['ds4-usb:full:sys', '054c', '05c4', 'standard', 17, 4, [16], [0, 1, 2, 3]], ['dualsense-bt', '054c', '0ce6', 'standard', 17, 4, [], [0, 1, 2, 3]],
    ['dualsense-usb', '054c', '0ce6', 'standard', 17, 4, [], [0, 1, 2, 3]], ['edge-bt', '054c', '0df2', 'standard', 17, 4, [], [0, 1, 2, 3]],
    ['xbox-bt', '045e', '0b13', 'standard', 18, 4, [17], [0, 1, 2, 3]], ['xboxone-bt', '045e', '02fd', 'standard', 17, 4, [], [0, 1, 2, 3]],
    ['xbox-usb', '045e', '0b12', 'standard', 17, 4, [], [0, 1, 2, 3]], ['steam-usb', '28de', '1302', '', 19, 10, [17, 18], [0, 1, 2, 3, 4, 5, 6, 7, 8]],
    ['ds4-bt:full:desktop,click', '054c', '05c4', 'standard', 18, 4, [17], [0, 1, 2, 3]],
    // Hypothetical: a Sense as a plain game pad.
    ['sense-l', '054c', '0e45', '', 17, 4, [], [0, 1, 2, 3]], ['sense-r', '054c', '0e46', '', 17, 4, [], [0, 1, 2, 3]]]) {
    const [g, host] = fakes(), api = g.__pacificXR;
    api.pads(true);
    g.__pacificPads.mode(mode);
    host.run(22000);
    const seen = json(api.window()), [first] = seen.pads.seen;
    assert.equal(seen.pads.seen.length, 1, mode);
    assert.match(first.id, mapping ? /^[\w |]+ \(page script\) \(STANDARD GAMEPAD Vendor: [0-9a-f]{4} Product: [0-9a-f]{4}\)$/ : /^[\w ()]+ \(page script\) \(Vendor: [0-9a-f]{4} Product: [0-9a-f]{4}\)$/);
    assert.deepEqual([first.vendor, first.product, first.mapping, first.buttons, first.axes], [vendor, product, mapping, buttons, axes], mode);
    assert.deepEqual(seen.pads.changed[0], {index: 0, axes: moving, pressed: [...Array(16).keys(), ...more], between: [6, 7]}, mode);
    // Shown from its first press on, gone at 17 s, back at 19 s. Each event comes before the tick of its frame.
    assert.deepEqual(seen.pads.events.at.map(e => [e.type, e.tick]), [['gamepadconnected', 99], ['gamepaddisconnected', 1699], ['gamepadconnected', 1899]], mode);
    assert.deepEqual([seen.clock, seen.pads.haptics.actuator, seen.pads.touches.api, seen.pads.sensors.api, g.__pacificPads.log.errors.length], ['raf', false, null, null, 0], mode);
    assert.equal(first.present, 1600 + 301, mode);   // listed from 1 s to 17 s and from 19 s to 22 s, one look every 10 ms
  }
});

test('stand-ins: touch contacts, the hypothetical motion attribute, haptics, the mouse pointer and a mode change', async () => {
  const [g, host] = fakes('ds4-bt:full:touch,motion,rumble,triggers'), api = g.__pacificXR;
  api.pads(true);
  host.run(1500);
  const [pad] = g.navigator.getGamepads();
  assert.deepEqual(json(pad.vibrationActuator.effects), ['dual-rumble', 'trigger-rumble']);
  assert.equal(await pad.vibrationActuator.playEffect('trigger-rumble', {duration: 40, leftTrigger: 1}), 'complete');
  await assert.rejects(pad.vibrationActuator.playEffect('trigger-resistance'), /valid enum value/);
  host.run(15000);
  await settled();
  let seen = json(api.window());
  assert.deepEqual(seen.pads.touches, {api: 'touchEvents', samples: 192, max: 2});   // 96 looks in each of the two touch seconds
  assert.deepEqual(seen.pads.sensors, {api: 'angularVelocity', samples: 1551});
  assert.deepEqual(seen.pads.haptics, {actuator: true, effects: ['dual-rumble', 'trigger-rumble'], calls: 2, complete: 1, preempted: 0, rejected: 1, other: 0});
  assert.equal(seen.pads.pointer.moves, 0);
  assert.equal(json(g.__pacificPads.log.effects)['trigger-rumble'], 1);
  // Without a touch attribute the DualShock 4 moves the pointer, as its touchpad does on Android. The same
  // place taken by another mode is a disconnect and, the page having seen a press already, a connect at once.
  g.PointerEvent = class extends Event { constructor(type, {bubbles, ...init}) { super(type, {bubbles}); Object.assign(this, init); } };
  assert.equal(g.__pacificPads.mode('ds4-bt'), 'ds4-bt');
  host.run(13500);
  seen = json(api.window());
  assert.deepEqual([seen.pads.events.gamepaddisconnected, seen.pads.events.gamepadconnected, seen.pads.touches.api, seen.pads.sensors.api, seen.pads.haptics.actuator], [1, 1, null, null, false]);
  assert.ok(seen.pads.pointer.moves > 100 && seen.pads.pointer.distance > 800, JSON.stringify(seen.pads.pointer));
  // realname takes the mark out of the id; the log still names the mode, which is then the only mark.
  g.__pacificPads.mode('dualsense-bt:hold:realname');
  host.run(1500);
  assert.equal(g.navigator.getGamepads()[0].id, 'DualSense Wireless Controller (STANDARD GAMEPAD Vendor: 054c Product: 0ce6)');
  assert.equal(g.__pacificPads.log.mode, 'dualsense-bt:hold:realname');
  api.window();
  // Two pads, then none.
  g.__pacificPads.mode('xbox:hold steam:hold');
  host.run(1500);
  assert.deepEqual(json(api.window(false)).pads.seen.map(p => [p.index, p.product]).slice(-2), [[0, '0b13'], [1, '1302']]);
  assert.equal(g.__pacificPads.mode('off'), 'off');
  host.run(100);
  assert.deepEqual(json(g.navigator.getGamepads()), [null, null, null, null]);
  assert.deepEqual([g.__pacificPads.log.connects, g.__pacificPads.log.disconnects, json(g.__pacificPads.log.errors)], [5, 5, []]);
});

// ----- the shapes of the test page (pages/pad-shapes.js): plain tables, read without a renderer -----
// Imported from its text, so that the test does not depend on how this Node version takes a .js file.
const shapes = await import('data:text/javascript;base64,' + fs.readFileSync(new URL('pages/pad-shapes.js', import.meta.url)).toString('base64'));
// The Gamepad a page gets from a stand-in, a moment after its first press.
function standIn(device) {
  const [g, host] = fakes(device + ':hold');
  host.run(1200);
  return g.navigator.getGamepads()[0];
}
// Every index a shape shows: buttons by a part that sinks, swings, rocks or clicks; axes by a stick or a surface.
const shown = shape => ({
  buttons: new Set(shape.parts.flatMap(p => [p.button, p.trigger, ...(p.rocker ?? [])]).filter(Number.isInteger)),
  axes: new Set(shape.parts.flatMap(p => [...(p.stick ?? []), ...(p.axes ?? [])]))});
const wellFormed = (shape, label) => {
  for (const part of shape.parts) {
    const primitives = ['box', 'cyl', 'ball', 'ring'].filter(name => name in part);
    assert.equal(primitives.length, 1, `${label} ${part.id}`);
    assert.ok([...part[primitives[0]], ...part.at, ...(part.turn ?? [])].every(Number.isFinite) && part.at.length === 3 && part[primitives[0]].every(v => v > 0), `${label} ${part.id}`);
    assert.ok(Number.isInteger(part.colour) && typeof part.id === 'string', `${label} ${part.id}`);
    assert.ok(['button' in part && !('stick' in part) && !('surface' in part), 'trigger' in part, 'stick' in part, 'rocker' in part, 'surface' in part].filter(Boolean).length <= 1, `${label} ${part.id}`);
  }
  assert.equal(new Set(shape.parts.map(p => p.id)).size, shape.parts.length, label);
};

test('pad shapes: a family for every simulated pad, with a part for every control the pad reports', () => {
  const family = {'ds4-bt': 'ds4', 'ds4v2-bt': 'ds4', 'ds4-usb': 'ds4', 'dualsense-bt': 'dualsense', 'edge-bt': 'dualsense', 'dualsense-usb': 'dualsense',
    'xbox-bt': 'xbox', 'xboxone-bt': 'xbox', 'xbox-usb': 'xbox', 'steam-usb': 'steam', 'sense-l': 'sense', 'sense-r': 'sense'};
  const [g] = fakes();
  // Every stand-in pad is in the table above; `sense` is the tracked pair, which is not a game pad.
  assert.deepEqual(json(g.__pacificPads.devices).filter(d => d !== 'sense'), Object.keys(family));
  const byDevice = {};
  for (const [device, expected] of Object.entries(family)) {
    const pad = standIn(device), shape = byDevice[device] = shapes.padShape(pad), {buttons, axes} = shown(shape);
    assert.deepEqual([shapes.padFamily(pad.id), shape.family], [expected, expected], device);
    wellFormed(shape, device);
    // No control of the pad goes undrawn: every button index and every axis it reports moves some part.
    assert.deepEqual([...Array(pad.buttons.length).keys()].filter(i => !buttons.has(i)), [], device);
    assert.deepEqual([...Array(pad.axes.length).keys()].filter(i => !axes.has(i)), device === 'steam-usb' ? [4, 5] : [], device);   // 4 and 5 mirror the triggers, which buttons 6 and 7 show
  }
  // The five families are five shapes, and one family is one shape whatever the product.
  const outline = device => JSON.stringify(byDevice[device].parts.map(({id, at}) => [id, at]));
  assert.equal(new Set(['ds4-bt', 'dualsense-bt', 'xbox-bt', 'steam-usb', 'sense-l'].map(outline)).size, 5);
  assert.deepEqual([outline('ds4-bt') === outline('ds4v2-bt'), outline('dualsense-bt') === outline('edge-bt'), outline('xbox-usb') === outline('xboxone-bt')], [true, true, true]);
  // What sets a family apart: touch surfaces, the Share button, the Steam pads and grips.
  const surfaces = device => byDevice[device].parts.filter(p => 'surface' in p).map(p => [p.surface, p.axes ?? null]);
  assert.deepEqual([surfaces('ds4-bt'), surfaces('dualsense-usb'), surfaces('xbox-bt'), surfaces('steam-usb')], [[[0, null]], [[0, null]], [], [[0, [6, 7]], [1, [8, 9]]]]);
  assert.deepEqual(['xbox-bt', 'steam-usb'].map(d => [...shown(byDevice[d]).buttons].filter(i => i > 16)), [[17], [17, 18]]);
});

test('pad shapes: a Sense as a game pad is a left and a right shape, and a pad nobody knows is drawn by index', () => {
  const left = shapes.padShape(standIn('sense-l')), right = shapes.padShape(standIn('sense-r'));
  assert.deepEqual([left.name, right.name], ['PS VR2 Sense left (as a game pad)', 'PS VR2 Sense right (as a game pad)']);
  // The same studs and sticks; the hoop round the hand is on the outer side of each, mirrored.
  const hoop = shape => shape.parts.filter(p => p.id.startsWith('hoop')), rest = shape => shape.parts.filter(p => !p.id.startsWith('hoop'));
  assert.deepEqual(rest(left), rest(right));
  assert.deepEqual(hoop(left).map(p => p.id), ['hoop', 'hoop-band']);
  assert.ok('ring' in hoop(left)[0] && hoop(left)[0].at[0] < 0 && hoop(right)[0].at[0] > 0);
  assert.deepEqual(hoop(left).map(p => [-p.at[0], p.at[1], p.at[2], -p.turn[2]]), hoop(right).map(p => [p.at[0], p.at[1], p.at[2], p.turn[2]]));
  // The hoop is what the unknown pad does not have.
  const unknown = shapes.padShape({id: 'Some pad (Vendor: 1234 Product: abcd)', buttons: Array(17), axes: Array(4)});
  assert.deepEqual([unknown.family, unknown.parts.some(p => 'ring' in p), JSON.stringify(rest(left).map(p => p.id)) === JSON.stringify(unknown.parts.map(p => p.id))], ['unknown', false, true]);
  wellFormed(left, 'sense-l'); wellFormed(right, 'sense-r');
  // Ids: Chromium's form, Firefox's form, and one that carries neither. Every Microsoft pad is an Xbox shape.
  assert.deepEqual([shapes.ids('Wireless Controller (STANDARD GAMEPAD Vendor: 054c Product: 09CC)'), shapes.ids('054c-0e46-PS VR2 Sense'), shapes.ids('Unknown Gamepad')],
    [{vendor: '054c', product: '09cc'}, {vendor: '054c', product: '0e46'}, {vendor: null, product: null}]);
  assert.deepEqual(['045e-02ea-Xbox', '28de-1305-Steam', '054c-0e45-Sense', '054c-ffff-x', 'x'].map(shapes.padFamily), ['xbox', 'steam', 'sense', 'unknown', 'unknown']);
  // A pad with many controls: a stud for each of the first 32 buttons, a stick for each of the first four pairs of axes.
  const big = shapes.padShape({id: 'x', buttons: Array(40), axes: Array(11)});
  assert.deepEqual([[...shown(big).buttons].length, [...shown(big).axes].length], [32, 8]);
  wellFormed(big, 'big');
  assert.deepEqual(shapes.families, {pads: ['ds4', 'dualsense', 'xbox', 'steam', 'sense', 'unknown'], sources: ['touch', 'sense', 'hand', 'generic']});
});

test('held shapes: the family of an input source, the xr-standard layout, a registry layout, left and right', () => {
  const family = profiles => shapes.sourceFamily({profiles});
  assert.deepEqual([family(['oculus-touch', 'generic-trigger-squeeze-thumbstick']), family(['sony-psvr2-sense', 'generic-trigger-squeeze-thumbstick']),
    family(['oculus-go', 'generic-trigger-touchpad']), family([]), shapes.sourceFamily({hand: {}, profiles: ['oculus-touch']})], ['touch', 'sense', 'generic', 'generic', 'hand']);
  // A Touch as Chromium reports it: 7 buttons, 4 axes, an empty touchpad slot at 2.
  assert.deepEqual(shapes.xrStandard(7, 4).map(c => [c.type, c.button]), [['trigger', 0], ['squeeze', 1], ['touchpad', 2], ['thumbstick', 3], ['button', 4], ['button', 5], ['button', 6]]);
  assert.deepEqual([shapes.xrStandard(1, 0).length, shapes.xrStandard(3, 2).map(c => c.type), shapes.xrStandard(0, 0)], [1, ['trigger', 'squeeze', 'touchpad'], []]);
  // The registry's form: per hand, components with gamepad indices; one without a button index is left out.
  const profile = {profileId: 'oculus-touch', layouts: {right: {components: {
    'xr-standard-trigger': {type: 'trigger', gamepadIndices: {button: 0}}, 'xr-standard-thumbstick': {type: 'thumbstick', gamepadIndices: {button: 3, xAxis: 2, yAxis: 3}},
    'a-button': {type: 'button', gamepadIndices: {button: 4}}, 'no-index': {type: 'button', gamepadIndices: {}}}}}};
  const layout = shapes.registryLayout(profile, 'right');
  assert.deepEqual(layout, [{id: 'xr-standard-trigger', type: 'trigger', button: 0, x: undefined, y: undefined}, {id: 'xr-standard-thumbstick', type: 'thumbstick', button: 3, x: 2, y: 3},
    {id: 'a-button', type: 'button', button: 4, x: undefined, y: undefined}]);
  assert.deepEqual([shapes.registryLayout(profile, 'left'), shapes.registryLayout(null, 'right')], [null, null]);
  for (const name of ['touch', 'sense', 'generic', 'never-heard-of']) {
    const left = shapes.held(name, shapes.xrStandard(7, 4), 'left'), right = shapes.held(name, shapes.xrStandard(7, 4), 'right');
    wellFormed(left, name); wellFormed(right, name);
    assert.deepEqual([[...shown(left).buttons].sort(), [...shown(left).axes].sort()], [[0, 1, 2, 3, 4, 5, 6], [0, 1, 2, 3]], name);
    // The thumbstick leans inwards: left and right are mirror images.
    const stick = shape => shape.parts.find(p => p.id === 'thumbstick').at[0];
    assert.ok(stick(left) > 0 && stick(right) === -stick(left), name);
    assert.equal(left.parts.some(p => 'ring' in p), name === 'touch' || name === 'sense', name);
  }
  assert.equal(shapes.held('sense', layout, 'right').parts.find(p => p.id === 'a-button').button, 4);
});
