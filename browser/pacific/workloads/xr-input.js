// SPDX-License-Identifier: BSD-3-Clause
// Scripted input for unattended WebXR runs. Injected before page scripts. By
// default it adds one XRInputSource with the Go profile to a real immersive
// session. Poses, buttons and select events follow a fixed timeline. Nothing
// here creates or replaces the session, views or layers.
//
// config.controllers (0, 1 or 2), config.hands (two hands of 25 joints) and
// config.head ('3dof' or '6dof') may be changed while a session runs; the
// trainer's page-script device back end does that between input states. All of
// it is page script: the browser's own input code (OpenXR actions, hand joints,
// pose prediction, the mojo input state) does not run for anything made here.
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
    controllers: 1,             // scripted controllers: the second is the other hand, mirrored
    hands: false,               // two scripted hands, 25 joints each
    handsNeedFeature: true,     // only in a session that was granted 'hand-tracking', as the browser's own hands are
    handProfiles: ['generic-hand-select-grasp', 'generic-hand-select', 'generic-hand', 'generic-trigger-squeeze'],
    head: '3dof',               // '6dof' moves the viewer along headPath; '3dof' leaves viewer poses alone
    headPath: [0.25, 0.08, 0.15], headPeriodMs: 9000, // metres each way in x, y, z, and the time of one loop
  };
  const sessions = new Set();
  const stats = {installed: 0, sessions: 0, announced: 0, frames: 0, poses: 0,
    selectstart: 0, select: 0, selectend: 0, padClicks: 0, sourceChanges: 0, jointPoses: 0, headPoses: 0, errors: []};
  // config may be changed while a session runs. press() asks for one trigger
  // pull on the next frame. end() ends the immersive sessions seen so far.
  const api = g.__pacificInput = {config: Object.assign({}, defaults, g.__pacificInputConfig), stats, install, timeline, headOffset, jointLayout,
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

  // Where config.head = '6dof' puts the viewer, in metres from where the runtime
  // has it, ms after the session's first frame. Starts at zero. Pure.
  function headOffset(ms, c = api.config) {
    const a = 2 * Math.PI * Math.max(0, ms) / c.headPeriodMs, [x, y, z] = c.headPath;
    return {x: x * Math.sin(a), y: y * Math.sin(2 * a), z: z * (1 - Math.cos(a))};
  }

  // The 25 joints of WebXR Hand Input, in the order of the specification.
  const fingers = [['thumb', ['metacarpal', 'phalanx-proximal', 'phalanx-distal', 'tip']],
    ...['index', 'middle', 'ring', 'pinky'].map(f => [f + '-finger', ['metacarpal', 'phalanx-proximal', 'phalanx-intermediate', 'phalanx-distal', 'tip']])];
  const jointNames = ['wrist', ...fingers.flatMap(([f, parts]) => parts.map(part => `${f}-${part}`))];
  // Joint positions and radii in the wrist's frame (-Z along the fingers, +Y out of the back of the
  // hand), for curl 0 (open) to 1. side is +1 for the right hand, -1 for the left. Pure.
  function jointLayout(side, curl) {
    const out = [{x: 0, y: 0, z: 0, radius: 0.02}];
    fingers.forEach(([, parts], f) => {
      const x = side * [-0.035, -0.022, 0, 0.02, 0.038][f], reach = [0.62, 1, 1.06, 0.98, 0.8][f], n = parts.length;
      parts.forEach((part, i) => {
        const along = [0.03, 0.09, 0.13, 0.155, 0.175][i + 5 - n] * reach, bend = curl * (i + 5 - n) ** 2 * 0.004;
        out.push({x: f ? x : x - side * along * 0.5, y: -bend, z: -(f ? along : along * 0.7), radius: 0.011 - 0.001 * i});
      });
    });
    return out;
  }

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

    // One scripted source: a controller (index 0 is the configured hand, 1 the other one) or a hand.
    function device(state, kind, index) {
      const c = api.config, other = c.handedness === 'left' ? 'right' : 'left';
      const handedness = kind === 'hand' ? ['left', 'right'][index] : index ? other : c.handedness;
      const button = () => own(g.GamepadButton, {pressed: false, touched: false, value: 0});
      const d = {state, kind, index, handedness, side: handedness === 'left' ? -1 : 1, joints: null};
      d.ray = own(g.XRSpace, {}); d.grip = own(g.XRSpace, {});
      spaces.set(d.ray, {d, joint: -1}); spaces.set(d.grip, {d, joint: -1});
      // A controller has trigger, squeeze slot and touchpad; a hand has the pinch as its one button.
      d.gamepad = own(g.Gamepad, {id: '', index: -1, connected: true, mapping: 'xr-standard', timestamp: 0,
        axes: kind === 'hand' ? [] : [0, 0], buttons: kind === 'hand' ? [button()] : [button(), button(), button()],
        hapticActuators: [], vibrationActuator: null});
      let hand = null;
      if (kind === 'hand') {
        d.joints = jointNames.map((jointName, joint) => {
          const space = own(g.XRJointSpace || g.XRSpace, {jointName});
          spaces.set(space, {d, joint});
          return space;
        });
        const map = new Map(jointNames.map((name, i) => [name, d.joints[i]]));
        hand = own(g.XRHand, {size: map.size, get: k => map.get(k), has: k => map.has(k), keys: () => map.keys(),
          values: () => map.values(), entries: () => map.entries(), forEach: (f, self) => map.forEach(f, self)});
        Object.defineProperty(hand, Symbol.iterator, {value: () => map.entries()});
      }
      d.source = own(g.XRInputSource, {handedness, targetRayMode: 'tracked-pointer', targetRaySpace: d.ray, gripSpace: d.grip,
        profiles: Object.freeze([...(kind === 'hand' ? c.handProfiles : c.profiles)]), gamepad: d.gamepad, hand, skipRendering: false});
      return d;
    }

    const requestSpace = XRSession.prototype.requestReferenceSpace;
    function start(session) {
      const state = {session, local: null, announced: false, t0: 0, t: 0, now: null, key: '', devices: [], primary: null,
        trigger: {on: false, done: -1}, pad: {on: false, done: 0}, basis: null, shifted: null, curl: 0, pool: new Map()};
      states.set(session, state);
      // Asked for below any observer that wraps the method later: this is not a request of the page's.
      const space = type => requestSpace.call(session, type);
      space(api.config.space).catch(() => space('local')).catch(() => space('viewer'))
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

    // Make the scripted sources match config.controllers and config.hands, and tell the page.
    function reconcile(state, frame) {
      // A page that did not ask for hand tracking gets no hands from the browser, so it gets none from here either.
      const features = state.session.enabledFeatures, c = api.config;
      const hands = !!c.hands && !(c.handsNeedFeature && features && !Array.from(features).includes('hand-tracking'));
      api.handsRefused = !!c.hands && !hands;
      const n = Math.max(0, Math.min(2, Number(c.controllers) || 0)), key = `${n}/${hands ? 2 : 0}`;
      if (key === state.key) return;
      const first = state.key === '', before = state.devices;
      const take = (kind, index) => {
        const id = kind + index;
        if (!state.pool.has(id)) state.pool.set(id, device(state, kind, index));
        return state.pool.get(id);
      };
      // A press in progress ends with the source that started it: the page gets its selectend, and no select.
      // Like every input source event it carries the frame; engines read poses from it.
      if (state.down && state.primary) emit(state, 'selectend', frame, {inputSource: state.primary.source});
      state.down = false; state.trigger.on = state.pad.on = false; state.manual = null;
      state.devices = [...Array.from({length: n}, (_, i) => take('controller', i)), ...(hands ? [take('hand', 0), take('hand', 1)] : [])];
      state.key = key;
      // Presses go to the first controller, or to the right hand's pinch when there is none.
      state.primary = state.devices.find(d => d.kind === 'controller') || state.devices.find(d => d.handedness === 'right') || null;
      state.source = state.primary && state.primary.source;
      const added = state.devices.filter(d => !before.includes(d)).map(d => d.source);
      const removed = [...(first && c.mode === 'replace' ? sources.call(state.session) : []), ...before.filter(d => !state.devices.includes(d)).map(d => d.source)];
      if (!first) stats.sourceChanges++;
      if (added.length || removed.length) emit(state, 'inputsourceschange', null, {added, removed});
    }

    function tick(state, t, frame) {
      stats.frames++;
      state.t = t;
      if (!state.local) return;
      if (!state.announced) { state.announced = true; state.t0 = t; stats.announced++; }
      reconcile(state, frame);
      const now = state.now = timeline(t - state.t0);
      state.curl = 0.5 - 0.5 * Math.cos(2 * Math.PI * (t - state.t0) / 2600);
      const wasDown = !!state.down, wasPad = state.pad.on, primary = state.primary;
      if (api.pending) { state.manual = {until: t + api.pending, frames: 0}; api.pending = 0; }
      const manual = !!state.manual && (state.manual.frames++ < 1 || t < state.manual.until);
      if (!manual) state.manual = null;
      const down = !!primary && (latch(state.trigger, now.triggerCycle, now.trigger, now.timed) || manual);
      const click = !!primary && primary.kind === 'controller' && latch(state.pad, now.padCycle, now.padPressed, now.padTimed);
      state.down = down;
      for (const d of state.devices) {
        const pad = d.gamepad, [trigger, , touchpad] = pad.buttons, mine = d === primary;
        pad.timestamp = t;
        trigger.pressed = trigger.touched = mine && down; trigger.value = mine && down ? 1 : 0;
        if (!touchpad) continue;
        pad.axes[0] = mine ? now.axes[0] : 0; pad.axes[1] = mine ? now.axes[1] : 0;
        touchpad.pressed = mine && click; touchpad.touched = mine && (now.touched || click); touchpad.value = mine && click ? 1 : 0;
      }
      if (click && !wasPad) stats.padClicks++;
      if (!primary) return;
      const e = {inputSource: primary.source};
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
      const scripted = state.devices.map(d => d.source);
      return api.config.mode === 'replace' ? scripted : [...real, ...scripted];
    }}));

    // Pose of a scripted space in the session's `local` space.
    function place(entry) {
      const d = entry.d, state = d.state, now = state.now, c = api.config;
      let base;
      if (d.kind === 'controller' && d.index === 0) base = {position: now.position, orientation: now.orientation};
      else if (d.kind === 'controller') {
        // The other hand: the same sweep mirrored left to right.
        const q = now.orientation, p = now.position;
        base = {position: {x: -p.x, y: p.y, z: p.z}, orientation: {x: q.x, y: -q.y, z: -q.z, w: q.w}};
      } else {
        // Hands hover in front of the chest and sway a little, out of step with each other.
        const a = 2 * Math.PI * (state.t - state.t0) / 5200 + (d.side > 0 ? 0 : 1.7), s = Math.sin(0.3 * Math.sin(a) / 2);
        base = {position: {x: d.side * 0.17 + 0.03 * Math.sin(a), y: c.position[1] + 0.05 + 0.03 * Math.cos(a), z: c.position[2] - 0.1},
          orientation: {x: 0, y: d.side * -s, z: 0, w: Math.sqrt(1 - s * s)}};
      }
      if (entry.joint < 1) return base;
      const j = jointLayout(d.side, state.curl)[entry.joint];
      return compose(base, {position: j, orientation: {x: 0, y: 0, z: 0, w: 1}});
    }

    const getPose = XRFrame.prototype.getPose;
    const plain = t => ({position: {x: t.position.x, y: t.position.y, z: t.position.z},
      orientation: {x: t.orientation.x, y: t.orientation.y, z: t.orientation.z, w: t.orientation.w}});
    // `local` in a real base space, asked of the browser once per frame and base however many
    // scripted poses are read, so that 50 joints do not become 50 real getPose calls.
    function basis(frame, state, base) {
      const b = state.basis;
      if (b && b.frame === frame && b.base === base) return b.value;
      const local = getPose.call(frame, state.local, base);
      state.basis = {frame, base, value: local ? plain(local.transform) : null};
      return state.basis.value;
    }
    // A scripted space against any other space, as {position, orientation}, or null.
    function resolve(frame, space, base) {
      const a = spaces.get(space), b = spaces.get(base), state = (a || b).d.state;
      if (!state.local || !state.now) return null;
      if (a && b) return compose(invert(place(b)), place(a));
      if (a) {                 // a scripted space expressed in a real space
        const local = basis(frame, state, base);
        return local && compose(local, place(a));
      }
      const local = getPose.call(frame, space, state.local);   // a real space in a scripted one
      return local && compose(invert(place(b)), plain(local.transform));
    }
    const rigid = r => new XRRigidTransform({x: r.position.x, y: r.position.y, z: r.position.z, w: 1}, r.orientation);
    XRFrame.prototype.getPose = function (space, base) {
      if (!spaces.has(space) && !spaces.has(base)) return getPose.call(this, space, base);
      const result = resolve(this, space, base);
      if (!result) return null;
      stats.poses++;
      return own(g.XRPose, {transform: rigid(result), emulatedPosition: true, linearVelocity: null, angularVelocity: null});
    };

    // WebXR Hand Input, for the scripted joints only. Real joints go to the browser untouched.
    const radius = space => { const e = spaces.get(space); return jointLayout(e.d.side, 0)[Math.max(0, e.joint)].radius; };
    const getJointPose = XRFrame.prototype.getJointPose;
    XRFrame.prototype.getJointPose = function (joint, base) {
      if (!spaces.has(joint)) return getJointPose ? getJointPose.call(this, joint, base) : null;
      const result = resolve(this, joint, base);
      if (!result) return null;
      stats.jointPoses++;
      return own(g.XRJointPose || g.XRPose, {transform: rigid(result), radius: radius(joint), emulatedPosition: false,
        linearVelocity: null, angularVelocity: null});
    };
    const fillPoses = XRFrame.prototype.fillPoses, fillJointRadii = XRFrame.prototype.fillJointRadii;
    XRFrame.prototype.fillPoses = function (list, base, out) {
      const all = Array.from(list);
      if (!all.some(s => spaces.has(s))) return fillPoses ? fillPoses.call(this, all, base, out) : false;
      for (let i = 0; i < all.length; i++) {
        const r = spaces.has(all[i]) && resolve(this, all[i], base);
        if (!r) return false;
        const {x, y, z, w} = r.orientation, p = r.position;
        out.set([1 - 2 * (y * y + z * z), 2 * (x * y + z * w), 2 * (x * z - y * w), 0,
          2 * (x * y - z * w), 1 - 2 * (x * x + z * z), 2 * (y * z + x * w), 0,
          2 * (x * z + y * w), 2 * (y * z - x * w), 1 - 2 * (x * x + y * y), 0, p.x, p.y, p.z, 1], 16 * i);
      }
      stats.jointPoses += all.length;
      return true;
    };
    XRFrame.prototype.fillJointRadii = function (list, out) {
      const all = Array.from(list);
      if (!all.some(s => spaces.has(s))) return fillJointRadii ? fillJointRadii.call(this, all, out) : false;
      for (let i = 0; i < all.length; i++) { if (!spaces.has(all[i])) return false; out[i] = radius(all[i]); }
      return true;
    };

    // config.head = '6dof': the viewer pose is asked for in the page's own reference space moved
    // against headOffset(), so the views the page gets are the browser's own, from a head that moves.
    const viewer = XRFrame.prototype.getViewerPose;
    if (viewer) XRFrame.prototype.getViewerPose = function (space) {
      const state = states.get(this.session);
      if (!state || !state.announced || api.config.head !== '6dof' || !space || typeof space.getOffsetReferenceSpace !== 'function')
        return viewer.call(this, space);
      let s = state.shifted;
      if (!s || s.frame !== this || s.space !== space) {
        const o = headOffset(state.t - state.t0);
        try { s = state.shifted = {frame: this, space, to: space.getOffsetReferenceSpace(new XRRigidTransform({x: -o.x, y: -o.y, z: -o.z, w: 1}))}; }
        catch (e) { fail(e); return viewer.call(this, space); }
      }
      stats.headPoses++;
      return viewer.call(this, s.to);
    };
    return true;
  }
  install();
})();
