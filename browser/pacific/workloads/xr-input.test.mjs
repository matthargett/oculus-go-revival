// SPDX-License-Identifier: BSD-3-Clause
// Host test: a stand-in WebXR session checks that the scripted controller is
// announced, posed and clicked the way pages expect. Run: node --test
import assert from 'node:assert/strict';
import fs from 'node:fs';
import test from 'node:test';
import vm from 'node:vm';

function world(config) {
  class XRRigidTransform { constructor(p = {}, q = {}) {
    this.position = {x: p.x ?? 0, y: p.y ?? 0, z: p.z ?? 0, w: 1};
    this.orientation = {x: q.x ?? 0, y: q.y ?? 0, z: q.z ?? 0, w: q.w ?? 1}; } }
  class XRSpace { constructor(offset) { this.offset = offset; } }
  class XRPose {} class XRInputSource {} class Gamepad {} class GamepadButton {}
  class XRFrame { getPose(space, base) {
    // Real spaces here differ only by a translation along x.
    return {transform: new XRRigidTransform({x: space.offset - base.offset})}; } }
  class XRSession extends EventTarget {
    constructor() { super(); this.queue = []; this.real = [{handedness: 'none', profiles: ['real']}]; }
    get inputSources() { return this.real; }
    requestAnimationFrame(cb) { this.queue.push(cb); return this.queue.length; }
    requestReferenceSpace(type) { this.asked = [...(this.asked || []), type];
      return type === 'local' ? Promise.resolve(new XRSpace(0)) : Promise.reject(Error('no')); }
    end() { this.ended = true; this.dispatchEvent(new Event('end')); return Promise.resolve(); }
    step(t) { const q = this.queue; this.queue = []; for (const cb of q) cb.call(this, t, new XRFrame()); }
  }
  class XRSystem { requestSession() { return Promise.resolve(new XRSession()); } }
  const g = {XRRigidTransform, XRSpace, XRPose, XRInputSource, Gamepad, GamepadButton, XRFrame, XRSession, XRSystem,
    Event, EventTarget, Object, Math, Promise, WeakSet, WeakMap, String, __pacificInputConfig: config};
  g.globalThis = g;
  vm.runInNewContext(fs.readFileSync(new URL('xr-input.js', import.meta.url), 'utf8'), g);
  return g;
}

async function run(config, ms, onFrame, step = 14) {
  const g = world(config), session = await new g.XRSystem().requestSession('immersive-vr');
  const events = [];
  for (const type of ['inputsourceschange', 'selectstart', 'select', 'selectend'])
    session.addEventListener(type, e => events.push({type, e}));
  const base = await session.requestReferenceSpace('local');
  const loop = (t, frame) => { onFrame?.(t, frame, session, base); session.requestAnimationFrame(loop); };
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
