// SPDX-License-Identifier: BSD-3-Clause
// Host test: a stand-in WebXR session checks that the scripted controller is
// announced, posed and clicked the way pages expect. Run: node --test
import assert from 'node:assert/strict';
import fs from 'node:fs';
import test from 'node:test';
import vm from 'node:vm';

// more: {features} gives the session an enabledFeatures list; {viewer: true} gives frames a viewer pose
// (the viewer stands at x = 5) and spaces getOffsetReferenceSpace.
function world(config, more = {}) {
  class XRRigidTransform { constructor(p = {}, q = {}) {
    this.position = {x: p.x ?? 0, y: p.y ?? 0, z: p.z ?? 0, w: 1};
    this.orientation = {x: q.x ?? 0, y: q.y ?? 0, z: q.z ?? 0, w: q.w ?? 1}; } }
  class XRSpace { constructor(offset) { this.offset = offset; } }
  if (more.viewer) XRSpace.prototype.getOffsetReferenceSpace = function (t) { return new XRSpace(this.offset + t.position.x); };
  class XRPose {} class XRInputSource {} class Gamepad {} class GamepadButton {}
  class XRFrame { getPose(space, base) {
    // Real spaces here differ only by a translation along x.
    return {transform: new XRRigidTransform({x: space.offset - base.offset})}; } }
  class XRSession extends EventTarget {
    constructor() { super(); this.queue = []; this.real = [{handedness: 'none', profiles: ['real']}];
      if (more.features) this.enabledFeatures = more.features; }
    get inputSources() { return this.real; }
    requestAnimationFrame(cb) { this.queue.push(cb); return this.queue.length; }
    requestReferenceSpace(type) { this.asked = [...(this.asked || []), type];
      return type === 'local' ? Promise.resolve(new XRSpace(0)) : Promise.reject(Error('no')); }
    end() { this.ended = true; this.dispatchEvent(new Event('end')); return Promise.resolve(); }
    step(t) { const q = this.queue; this.queue = []; for (const cb of q) cb.call(this, t, Object.assign(new XRFrame(), {session: this})); }
  }
  if (more.viewer) XRFrame.prototype.getViewerPose = function (space) { return {transform: new XRRigidTransform({x: 5 - space.offset}), views: [{}, {}]}; };
  class XRSystem { requestSession() { return Promise.resolve(new XRSession()); } }
  const g = {XRRigidTransform, XRSpace, XRPose, XRInputSource, Gamepad, GamepadButton, XRFrame, XRSession, XRSystem,
    Event, EventTarget, Object, Math, Promise, WeakSet, WeakMap, String, Map, Array, Symbol, Number, __pacificInputConfig: config};
  g.globalThis = g;
  vm.runInNewContext(fs.readFileSync(new URL('xr-input.js', import.meta.url), 'utf8'), g);
  return g;
}

async function run(config, ms, onFrame, step = 14, more) {
  const g = world(config, more), session = await new g.XRSystem().requestSession('immersive-vr');
  const events = [];
  for (const type of ['inputsourceschange', 'selectstart', 'select', 'selectend'])
    session.addEventListener(type, e => events.push({type, e}));
  const base = await session.requestReferenceSpace('local');
  const loop = (t, frame) => { onFrame?.(t, frame, session, base, g); session.requestAnimationFrame(loop); };
  session.requestAnimationFrame(loop);
  await null; await null;
  for (let t = 1000; t <= 1000 + ms; t += step) { session.step(t); await null; }
  return {g, session, events, base};
}

test('announces one Go controller and hides real sources', async () => {
  const {session, events, g} = await run({}, 200);
  const change = events.find(x => x.type === 'inputsourceschange').e;
  assert.equal(change.added.length, 1);
  assert.equal(change.removed.length, 1);
  const [source] = session.inputSources;
  assert.equal(session.inputSources.length, 1);
  assert.deepEqual([...source.profiles], ['oculus-go', 'generic-trigger-touchpad']);
  assert.equal(source.targetRayMode, 'tracked-pointer');
  assert.equal(source.gamepad.mapping, 'xr-standard');
  assert.equal(source.gamepad.buttons.length, 3);
  assert.ok(source instanceof g.XRInputSource && source.gamepad instanceof g.Gamepad);
  assert.equal(g.__pacificInput.stats.errors.length, 0);
});

test('add mode keeps real sources', async () => {
  const {session, events} = await run({mode: 'add'}, 200);
  assert.equal(session.inputSources.length, 2);
  assert.equal(events.find(x => x.type === 'inputsourceschange').e.removed.length, 0);
});

test('trigger timeline produces ordered select events with a frame', async () => {
  const {events, g} = await run({}, 5000);
  const order = events.filter(x => x.type !== 'inputsourceschange').map(x => x.type);
  assert.ok(order.length >= 9);
  for (let i = 0; i + 2 < order.length; i += 3) assert.deepEqual(order.slice(i, i + 3), ['selectstart', 'select', 'selectend']);
  const select = events.find(x => x.type === 'select').e;
  assert.ok(select.frame && select.inputSource.gamepad);
  assert.equal(g.__pacificInput.stats.select, order.filter(t => t === 'select').length);
});

test('gamepad shows trigger, touch and touchpad click', async () => {
  const seen = {trigger: 0, touched: 0, pad: 0, axes: 0};
  await run({}, 9000, (t, frame, session) => {
    const pad = session.inputSources[0]?.gamepad; if (!pad?.buttons) return;
    seen.trigger += pad.buttons[0].pressed; seen.touched += pad.buttons[2].touched;
    seen.pad += pad.buttons[2].pressed; seen.axes += Math.hypot(pad.axes[0], pad.axes[1]) > 0.5;
    assert.equal(pad.buttons[1].pressed, false);
  });
  assert.ok(seen.trigger > 5 && seen.touched > 50 && seen.pad > 5 && seen.axes > 50, JSON.stringify(seen));
});

test('poses are unit rotations placed relative to the requested base', async () => {
  let checked = 0;
  const {g} = await run({}, 3000, (t, frame, session, base) => {
    const source = session.inputSources[0]; if (!source?.targetRaySpace) return;
    const pose = frame.getPose(source.targetRaySpace, base); if (!pose) return;
    const q = pose.transform.orientation, p = pose.transform.position;
    assert.ok(Math.abs(Math.hypot(q.x, q.y, q.z, q.w) - 1) < 1e-9);
    assert.ok(Math.abs(p.x - 0.2) < 1e-9 && Math.abs(p.y + 0.3) < 1e-9 && Math.abs(p.z + 0.25) < 1e-9);
    const shifted = frame.getPose(source.gripSpace, new base.constructor(1));
    assert.ok(Math.abs(shifted.transform.position.x - (0.2 - 1)) < 1e-9);
    const inverse = frame.getPose(base, source.targetRaySpace);
    const back = frame.getPose(source.targetRaySpace, source.gripSpace);
    assert.ok(inverse && Math.abs(back.transform.orientation.w - 1) < 1e-9);
    assert.equal(pose.emulatedPosition, true);
    checked++;
  });
  assert.ok(checked > 100);
  // The ray sweeps: forward (-Z rotated) must cover both sides of centre.
  const a = g.__pacificInput.timeline(500 + 1750).orientation, b = g.__pacificInput.timeline(500 + 5250).orientation;
  assert.ok(a.y > 0.2 && b.y < -0.2);
});

test('inline sessions and unrelated spaces are left alone', async () => {
  const g = world({});
  const frame = new g.XRFrame();
  assert.equal(frame.getPose(new g.XRSpace(3), new g.XRSpace(1)).transform.position.x, 2);
  assert.equal(g.__pacificInput.stats.poses, 0);
});

test('slow frames still get every press, each followed by a release', async () => {
  for (const step of [333, 700, 1600]) {
    let pressed = 0, clicks = 0, last = false;
    const {events, g} = await run({}, 30000, (t, frame, session) => {
      const pad = session.inputSources[0]?.gamepad; if (!pad?.buttons) return;
      if (pad.buttons[0].pressed && !last) pressed++;
      last = pad.buttons[0].pressed;
    }, step);
    const order = events.filter(x => x.type !== 'inputsourceschange').map(x => x.type);
    const selects = order.filter(t => t === 'select').length;
    // 30 s of 1.5 s cycles is 20 presses at full rate; a frame longer than a cycle halves that.
    assert.ok(selects >= (step > 1500 ? 6 : 18), `${step} ms frames: ${selects} selects`);
    assert.ok(Math.abs(pressed - selects) <= 1);
    for (let i = 0; i + 2 < order.length; i += 3) assert.deepEqual(order.slice(i, i + 3), ['selectstart', 'select', 'selectend']);
    assert.ok(g.__pacificInput.stats.padClicks >= (step > 1500 ? 4 : 6), `${step} ms frames: ${g.__pacificInput.stats.padClicks} pad clicks`);
  }
});

test('manual mode: no timed presses, press() gives exactly one select, end() ends the session', async () => {
  const g = world({triggerEveryMs: 0, padEveryMs: 0, space: 'local-floor', yawDeg: 0, pitchDeg: 0, pitchBiasDeg: 0});
  const session = await new g.XRSystem().requestSession('immersive-vr');
  const seen = [];
  for (const type of ['selectstart', 'select', 'selectend']) session.addEventListener(type, () => seen.push(type));
  const loop = () => session.requestAnimationFrame(loop);
  session.requestAnimationFrame(loop);
  await null; await null; await null;
  let t = 1000;
  const run = async ms => { for (const end = t + ms; t < end; t += 400) { session.step(t); await null; } };
  await run(6000);
  assert.deepEqual(seen, []);
  assert.deepEqual(session.asked.slice(0, 2), ['local-floor', 'local']);
  g.__pacificInput.press(100);
  await run(2000);
  assert.deepEqual(seen, ['selectstart', 'select', 'selectend']);
  g.__pacificInput.config.yawBiasDeg = 90;
  assert.ok(Math.abs(g.__pacificInput.timeline(5000).orientation.y - Math.SQRT1_2) < 1e-9);
  await g.__pacificInput.end();
  assert.equal(session.ended, true);
  assert.equal(g.__pacificInput.stats.padClicks, 0);
});

test('two controllers and two hands: four sources, 25 joints a hand, read one by one or filled', async () => {
  let single = null, filled = null, radii = null;
  const {session, g} = await run({controllers: 2, hands: true}, 400, (t, frame, s, base) => {
    const hand = s.inputSources.find(x => x.hand)?.hand;
    if (!hand || single) return;
    single = frame.getJointPose(hand.get('index-finger-tip'), base);
    const out = new Float32Array(16 * hand.size), r = new Float32Array(hand.size);
    filled = frame.fillPoses(hand.values(), base, out) && out;
    radii = frame.fillJointRadii(hand.values(), r) && r;
  });
  const kinds = session.inputSources.map(x => `${x.hand ? 'hand' : 'controller'}:${x.handedness}`);
  assert.equal(kinds.join(' '), 'controller:right controller:left hand:left hand:right');
  const hand = session.inputSources[2].hand;
  assert.equal(hand.size, 25);
  assert.deepEqual([...hand.keys()].slice(0, 2), ['wrist', 'thumb-metacarpal']);
  assert.ok(hand.get('pinky-finger-tip') && [...hand].length === 25);
  assert.equal(session.inputSources[2].profiles[0], 'generic-hand-select-grasp');
  assert.ok(single.radius > 0.003 && single.radius < 0.03);
  const q = single.transform.orientation;
  assert.ok(Math.abs(Math.hypot(q.x, q.y, q.z, q.w) - 1) < 1e-9);
  // Column-major matrices: the last column is a position, within arm's reach of the origin.
  assert.equal(filled[15], 1);
  assert.ok(Math.hypot(filled[12], filled[13], filled[14]) < 1.5 && filled.some((v, i) => i % 16 === 12 && v !== filled[12]));
  assert.ok([...radii].every(v => v > 0));
  // The two controllers are mirror images: opposite sides of the head.
  let a, b;
  const frame = Object.assign(new g.XRFrame(), {session}), base = await session.requestReferenceSpace('local');
  session.step(2000);
  a = frame.getPose(session.inputSources[0].gripSpace, base).transform.position.x;
  b = frame.getPose(session.inputSources[1].gripSpace, base).transform.position.x;
  assert.ok(a > 0 && Math.abs(a + b) < 1e-9);
  assert.ok(g.__pacificInput.stats.jointPoses >= 26);
  assert.equal(g.__pacificInput.stats.errors.length, 0);
});

test('no controllers and no hands: no sources and no presses', async () => {
  const {session, events, g} = await run({controllers: 0}, 4000);
  assert.equal(session.inputSources.length, 0);
  assert.deepEqual(events.filter(x => x.type !== 'inputsourceschange'), []);
  assert.equal(events[0].e.removed.length, 1);
  assert.equal(g.__pacificInput.stats.errors.length, 0);
});

test('hands only come with the hand-tracking feature, unless told otherwise', async () => {
  const refused = await run({controllers: 0, hands: true}, 300, null, 14, {features: ['local', 'viewer']});
  assert.equal(refused.session.inputSources.length, 0);
  assert.equal(refused.g.__pacificInput.handsRefused, true);
  const granted = await run({controllers: 0, hands: true}, 300, null, 14, {features: ['local', 'hand-tracking']});
  assert.equal(granted.session.inputSources.length, 2);
  assert.equal(granted.g.__pacificInput.handsRefused, false);
  const forced = await run({controllers: 0, hands: true, handsNeedFeature: false}, 300, null, 14, {features: ['local']});
  assert.equal(forced.session.inputSources.length, 2);
});

test('a state change during a session swaps the sources and ends a press with its source and frame', async () => {
  let switched = false;
  const {session, events, g} = await run({triggerEveryMs: 1500, triggerHoldMs: 600}, 4000, (t, frame, s, base, world) => {
    // 500 ms start delay, so the first press runs from about 1500 to 2100; switch in the middle of it.
    if (!switched && t >= 1000 + 700) { switched = true; Object.assign(world.__pacificInput.config, {controllers: 0, hands: true}); }
  });
  const at = events.findIndex((x, i) => i > 0 && x.type === 'inputsourceschange');
  assert.ok(at > 0);
  const before = events.slice(0, at).map(x => x.type), change = events[at].e;
  assert.deepEqual(before.slice(-2), ['selectstart', 'selectend']);
  assert.ok(events[at - 1].e.frame && !events[at - 1].e.inputSource.hand);
  assert.deepEqual([change.removed.length, change.added.length, change.added.every(x => x.hand)], [1, 2, true]);
  // Later presses are the right hand's pinch.
  const later = events.slice(at + 1).filter(x => x.type === 'select');
  assert.ok(later.length >= 1 && later.every(x => x.e.inputSource.hand && x.e.inputSource.handedness === 'right'));
  assert.equal(session.inputSources.map(x => x.handedness).join(' '), 'left right');
  assert.equal(g.__pacificInput.stats.sourceChanges, 1);
  assert.equal(g.__pacificInput.stats.errors.length, 0);
});

test('6dof moves the viewer along a closed path; 3dof leaves viewer poses alone', async () => {
  const xs = [];
  const moving = await run({head: '6dof'}, 9600, (t, frame, s, base) => xs.push(frame.getViewerPose(base).transform.position.x), 14, {viewer: true});
  const still = [];
  await run({head: '3dof'}, 2000, (t, frame, s, base) => still.push(frame.getViewerPose(base).transform.position.x), 14, {viewer: true});
  assert.ok(still.every(x => x === 5));
  const lo = Math.min(...xs), hi = Math.max(...xs);
  assert.ok(Math.abs(hi - 5.25) < 0.01 && Math.abs(lo - 4.75) < 0.01, `${lo}..${hi}`);
  assert.ok(moving.g.__pacificInput.stats.headPoses > 600);
  const o = moving.g.__pacificInput.headOffset(9000, moving.g.__pacificInput.config);
  assert.ok(Math.hypot(o.x, o.y, o.z) < 1e-9);
  // Never still for long: at least 5 cm in any 0.7 s, which the trainer's settle check relies on.
  const c = moving.g.__pacificInput.config, d = (a, b) => Math.hypot(a.x - b.x, a.y - b.y, a.z - b.z);
  for (let ms = 0; ms < 9000; ms += 50) {
    let far = 0;
    for (let k = 50; k <= 700; k += 50) far = Math.max(far, d(moving.g.__pacificInput.headOffset(ms + k, c), moving.g.__pacificInput.headOffset(ms, c)));
    assert.ok(far >= 0.05, `${ms}: ${far}`);
  }
});
