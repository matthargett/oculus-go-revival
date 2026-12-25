// SPDX-License-Identifier: BSD-3-Clause
// Scripted 3DoF controller for unattended WebXR runs. Injected before page
// scripts. It adds one XRInputSource with the Go profile to a real immersive
// session. Poses, buttons and select events follow a fixed timeline. Nothing
// here creates or replaces the session, views or layers.
(() => {
  'use strict';
  const g = globalThis;
  const defaults = {
    mode: 'replace',            // 'replace' hides real sources, 'add' keeps them
    handedness: 'right',
    profiles: ['oculus-go', 'generic-trigger-touchpad'],
    space: 'local',             // reference space the position is given in
    position: [0.2, -0.3, -0.25], // metres in that space
    yawDeg: 35, pitchDeg: 18, yawBiasDeg: 0, pitchBiasDeg: -5,
    yawPeriodMs: 7000, pitchPeriodMs: 4300,
    startDelayMs: 500,
    triggerEveryMs: 1500, triggerHoldMs: 150, // 0 = no timed presses, use press()
    padEveryMs: 4000, padHoldMs: 200, padOrbitMs: 3000, padTouchDuty: 0.6,
  };
  const sessions = new Set();
  const stats = {installed: 0, sessions: 0, announced: 0, frames: 0, poses: 0,
    selectstart: 0, select: 0, selectend: 0, padClicks: 0, errors: []};
  // config may be changed while a session runs. press() asks for one trigger
  // pull on the next frame. end() ends the immersive sessions seen so far.
  const api = g.__pacificInput = {config: Object.assign({}, defaults, g.__pacificInputConfig), stats, install, timeline,
    press(ms = 250) { api.pending = ms; },
    end() { return Promise.all([...sessions].map(s => s.end().catch(() => {}))); }};

  // State at ms after the controller appears. Pure, so a host test can replay it.
  function timeline(ms, c = api.config) {
    const t = Math.max(0, ms - c.startDelayMs), live = ms >= c.startDelayMs;
    const rad = Math.PI / 180;
    const every = v => v > 0 && isFinite(v);
    const yaw = (c.yawBiasDeg + c.yawDeg * Math.sin(2 * Math.PI * t / c.yawPeriodMs)) * rad;
    const pitch = (c.pitchBiasDeg + c.pitchDeg * Math.sin(2 * Math.PI * t / c.pitchPeriodMs)) * rad;
    const timed = every(c.triggerEveryMs), padTimed = every(c.padEveryMs);
    const trigger = live && timed && t % c.triggerEveryMs < c.triggerHoldMs;
    const padPhase = (t % c.padOrbitMs) / c.padOrbitMs;
    const touched = live && padPhase < c.padTouchDuty;
    const angle = 2 * Math.PI * padPhase / c.padTouchDuty;
    const padPressed = live && padTimed && t % c.padEveryMs >= c.padEveryMs - c.padHoldMs;
    const sy = Math.sin(yaw / 2), cy = Math.cos(yaw / 2), sp = Math.sin(pitch / 2), cp = Math.cos(pitch / 2);
    return {
      // Yaw about +Y, then pitch about the rotated X axis.
      orientation: {x: cy * sp, y: sy * cp, z: -sy * sp, w: cy * cp},
      position: {x: c.position[0], y: c.position[1], z: c.position[2]},
      trigger, touched: touched || padPressed, padPressed, live, timed: live && timed, padTimed: live && padTimed,
      // Press windows open at the start of each cycle. tick() uses the cycle
      // numbers to deliver a press the frame clock stepped over.
      triggerCycle: timed ? Math.floor(t / c.triggerEveryMs) : 0,
      padCycle: padTimed ? Math.floor((t + c.padHoldMs) / c.padEveryMs) : 0,
      axes: touched || padPressed ? [0.8 * Math.cos(angle), 0.8 * Math.sin(angle)] : [0, 0],
    };
  }

  const mul = (a, b) => ({
    x: a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y,
    y: a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
    z: a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w,
    w: a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z});
  const conj = q => ({x: -q.x, y: -q.y, z: -q.z, w: q.w});
  function rotate(q, v) {
    const r = mul(mul(q, {x: v.x, y: v.y, z: v.z, w: 0}), conj(q));
    return {x: r.x, y: r.y, z: r.z};
  }
  // a then b, both {position, orientation}: the result maps b's frame into a's parent.
  function compose(a, b) {
    const p = rotate(a.orientation, b.position);
    return {position: {x: a.position.x + p.x, y: a.position.y + p.y, z: a.position.z + p.z},
      orientation: mul(a.orientation, b.orientation)};
  }
  function invert(a) {
    const q = conj(a.orientation), p = rotate(q, a.position);
    return {position: {x: -p.x, y: -p.y, z: -p.z}, orientation: q};
  }
  const own = (proto, props) => {
    const o = Object.create(proto ? proto.prototype : Object.prototype);
    for (const [k, value] of Object.entries(props)) Object.defineProperty(o, k, {value, enumerable: true, writable: true, configurable: true});
    return o;
  };

  function install() {
    const {XRSession, XRFrame, XRSystem, XRRigidTransform} = g;
    if (!XRSession || !XRFrame || !XRRigidTransform) return false;
    if (XRSession.prototype.__pacificInput) return true;
    Object.defineProperty(XRSession.prototype, '__pacificInput', {value: true});
    stats.installed++;
    const immersive = new WeakSet(), states = new WeakMap(), spaces = new WeakMap();
    const fail = e => { if (stats.errors.length < 8) stats.errors.push(String(e && e.message || e)); };

    const request = XRSystem && XRSystem.prototype.requestSession;
    if (request) XRSystem.prototype.requestSession = function (mode, ...rest) {
      const p = request.call(this, mode, ...rest);
      if (mode !== 'inline') p.then(s => {
        immersive.add(s); sessions.add(s); stats.sessions++;
        s.addEventListener('end', () => sessions.delete(s));
      }, () => {});
      return p;
    };

    function start(session) {
      const button = () => own(g.GamepadButton, {pressed: false, touched: false, value: 0});
      const state = {session, local: null, announced: false, t0: 0, now: null,
        trigger: {on: false, done: -1}, pad: {on: false, done: 0}};
      state.ray = own(g.XRSpace, {}); state.grip = own(g.XRSpace, {});
      spaces.set(state.ray, state); spaces.set(state.grip, state);
      state.gamepad = own(g.Gamepad, {id: '', index: -1, connected: true, mapping: 'xr-standard', timestamp: 0,
        axes: [0, 0], buttons: [button(), button(), button()], hapticActuators: [], vibrationActuator: null});
      state.source = own(g.XRInputSource, {handedness: api.config.handedness, targetRayMode: 'tracked-pointer',
        targetRaySpace: state.ray, gripSpace: state.grip, profiles: Object.freeze([...api.config.profiles]),
        gamepad: state.gamepad, hand: null, skipRendering: false});
      states.set(session, state);
      session.requestReferenceSpace(api.config.space).catch(() => session.requestReferenceSpace('local'))
        .catch(() => session.requestReferenceSpace('viewer'))
        .then(space => { state.local = space; }, fail);
      return state;
    }

    function emit(state, type, frame, extra) {
      const event = new Event(type);
      for (const [k, value] of Object.entries(Object.assign({session: state.session}, extra)))
        Object.defineProperty(event, k, {value, enumerable: true});
      if (frame) Object.defineProperty(event, 'frame', {value: frame, enumerable: true});
      try { state.session.dispatchEvent(event); } catch (e) { fail(e); }
      const handler = state.session['on' + type];
      // A fake session in a host test has no IDL handler attribute to call.
      if (typeof handler === 'function' && !('on' + type in XRSession.prototype)) handler.call(state.session, event);
      if (type in stats) stats[type]++;
    }

    // One press per cycle even when frames are longer than the press window,
    // as they are in an instrumented build: press late rather than never,
    // and always show a released frame between two presses.
    function latch(slot, cycle, wanted, live) {
      if (slot.on) slot.on = wanted && slot.done === cycle;
      else if (live && (wanted || slot.done !== cycle)) { slot.on = true; slot.done = cycle; }
      return slot.on;
    }

    function tick(state, t, frame) {
      stats.frames++;
      if (!state.local) return;
      if (!state.announced) {
        state.announced = true; state.t0 = t; stats.announced++;
        const removed = api.config.mode === 'replace' ? [...sources.call(state.session)] : [];
        emit(state, 'inputsourceschange', null, {added: [state.source], removed});
      }
      const now = state.now = timeline(t - state.t0), pad = state.gamepad, [trigger, , touchpad] = pad.buttons;
      const wasDown = !!state.down, wasPad = state.pad.on;
      if (api.pending) { state.manual = {until: t + api.pending, frames: 0}; api.pending = 0; }
      const manual = !!state.manual && (state.manual.frames++ < 1 || t < state.manual.until);
      if (!manual) state.manual = null;
      const down = latch(state.trigger, now.triggerCycle, now.trigger, now.timed) || manual;
      const click = latch(state.pad, now.padCycle, now.padPressed, now.padTimed);
      state.down = down;
      pad.timestamp = t; pad.axes[0] = now.axes[0]; pad.axes[1] = now.axes[1];
      trigger.pressed = trigger.touched = down; trigger.value = down ? 1 : 0;
      touchpad.pressed = click; touchpad.touched = now.touched || click; touchpad.value = click ? 1 : 0;
      if (click && !wasPad) stats.padClicks++;
      const e = {inputSource: state.source};
      if (down && !wasDown) emit(state, 'selectstart', frame, e);
      if (!down && wasDown) { emit(state, 'select', frame, e); emit(state, 'selectend', frame, e); }
    }

    const raf = XRSession.prototype.requestAnimationFrame;
    XRSession.prototype.requestAnimationFrame = function (callback) {
      if (!immersive.has(this) && request) return raf.call(this, callback);
      const session = this;
      return raf.call(this, function (t, frame) {
        try { tick(states.get(session) || start(session), t, frame); } catch (e) { fail(e); }
        return callback.call(this, t, frame);
      });
    };

    const descriptor = Object.getOwnPropertyDescriptor(XRSession.prototype, 'inputSources');
    const sources = descriptor.get;
    Object.defineProperty(XRSession.prototype, 'inputSources', Object.assign({}, descriptor, {get() {
      const real = sources.call(this), state = states.get(this);
      if (!state || !state.announced) return real;
      return api.config.mode === 'replace' ? [state.source] : [...real, state.source];
    }}));

    const getPose = XRFrame.prototype.getPose;
    const plain = t => ({position: {x: t.position.x, y: t.position.y, z: t.position.z},
      orientation: {x: t.orientation.x, y: t.orientation.y, z: t.orientation.z, w: t.orientation.w}});
    XRFrame.prototype.getPose = function (space, base) {
      const a = spaces.get(space), b = spaces.get(base);
      if (!a && !b) return getPose.call(this, space, base);
      const state = a || b;
      if (!state.local || !state.now) return null;
      const hand = {position: state.now.position, orientation: state.now.orientation};
      let result;
      if (a && b) result = {position: {x: 0, y: 0, z: 0}, orientation: {x: 0, y: 0, z: 0, w: 1}};
      else if (a) {            // controller expressed in a real space
        const local = getPose.call(this, state.local, base);
        if (!local) return null;
        result = compose(plain(local.transform), hand);
      } else {                 // a real space expressed in the controller's frame
        const local = getPose.call(this, space, state.local);
        if (!local) return null;
        result = compose(invert(hand), plain(local.transform));
      }
      stats.poses++;
      const p = result.position, q = result.orientation;
      return own(g.XRPose, {transform: new XRRigidTransform({x: p.x, y: p.y, z: p.z, w: 1}, q),
        emulatedPosition: true, linearVelocity: null, angularVelocity: null});
    };
    return true;
  }
  install();
})();
