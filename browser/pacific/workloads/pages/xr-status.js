// SPDX-License-Identifier: BSD-3-Clause
// What a page was actually given by the browser's WebXR, as opposed to what its
// address asked for. Classic script, loaded by every workload page before its
// own code and injected by the trainer into pages that do not load it (the
// Immersive Web samples, external apps). Loading it twice does nothing.
//
// It only watches calls the page makes anyway and reads their results. It
// makes no XR call of its own except reading session.inputSources, and each
// source's profiles and gamepad, on every fourth frame.
//
//   __pacificXR.status     running totals and the latest values, see below
//   __pacificXR.window()   what was seen since the last call, then starts a
//                          new window; window(false) reads without restarting
//   __pacificXR.pads(on)   arms or disarms watching the Gamepad API. Off by
//                          default, because armed is the one case in which the
//                          observer acts: it calls navigator.getGamepads() once
//                          per tick, which starts the browser's gamepad
//                          provider and its polling and makes the browser
//                          consume pad keys. A record made while armed has to
//                          say so (pads.armed).
//   __pacificXR.models(l)  a page that draws its own controller models says
//                          which: [{kind: 'pad'|'source', index, drawn, from:
//                          'registry'|'own', key}], the whole list each time
//
// The trainer starts a window when it switches the input state and reads it
// when the state has drawn its frames. A state counts only if the window
// shows what the state asked for.
//
// A window, and status as running totals, also hold (all JSON, so that they
// survive Runtime.evaluate by value):
//   ms, clock, ticks   time covered; 'xr' when the ticks were XR frames (the page is hidden in a
//                      session, so only those run), 'raf' when they were the observer's own
//                      requestAnimationFrame loop (outside a session, only while armed), else 'none'
//   pads.armed         whether pads(true) held at any time counted here. Every other pads field stays
//                      empty while it is false
//   pads.seen[]        per Gamepad.index: {index, id, vendor, product (four hex digits from the id, or
//                      null), mapping, buttons, axes (counts), present (ticks it was listed as
//                      connected, never 0), advanced (ticks in which its timestamp was later than at
//                      the tick before; the first tick after arming, and the first on a new clock,
//                      only set the mark, so a value left over from before the session is not an advance)}
//   pads.events        {gamepadconnected, gamepaddisconnected (counts), at: [{tick, type, index}]}
//   pads.changed[]     per pad, in the order of seen: {index, axes (indices whose value ranged over
//                      more than 0.1), pressed (button indices seen pressed), between (button indices
//                      seen with a value strictly between 0 and 1)}. Read once per tick, as a page
//                      reads a pad once per frame: a press shorter than the time between two ticks
//                      can be missed (ticks and ms give the rate)
//   pads.touches       {api: 'touches'|'touchEvents'|null, samples (ticks with a contact), max (contacts)}
//   pads.pointer       {moves, distance}: pointermove events on the page and CSS pixels moved
//   pads.sensors       {api, samples}: api is null in every browser without a gamepad motion attribute
//   pads.haptics       {actuator, effects, calls, complete, preempted, rejected, other}: the page's own
//                      playEffect calls while armed, and how their promises settled. A call that
//                      settles after its window was read is not counted in the next one. Counting a
//                      rejection handles it: an armed observer keeps a rejected call that the page
//                      itself does not catch from reaching the page's unhandledrejection event
//   pads.inSession     'live' (a pad's timestamp advanced from one XR tick to a later one), 'stale' (a
//                      connected entry whose timestamp did not) or 'absent', over the armed XR ticks;
//                      null when there were none. One late sample makes a window live: how many ticks
//                      advanced is in seen[].advanced
//   pads.keys          keydown events while armed, {key: count}
//   sources            one entry per XRInputSource under '0', '1', ... with length, and changes. Not
//                      an array: an array cannot carry `changes` through Runtime.evaluate by value.
//                      sources[i] and sources.length work; Array.from(sources) gives the array.
//                      Each: {handedness, targetRayMode, profiles, hand, mapping, buttons, axes,
//                      changed: {axes, pressed, between}, hapticActuators (their number, or null),
//                      pose: {gripMoved (metres), emulatedPosition, angularVelocityMax (rad/s)}}; the
//                      pose is from the grip poses the page itself asked for, null where it asked
//                      for none or the browser gives no velocity
//   sources.changes    inputsourceschange events: [{tick, added, removed}], each a list of profile lists
//   models[]           what the page said through models(): its list as it stood when the window
//                      started, and every model it listed during the window. drawn is true when the
//                      page said so at either time. A model that left during a window is therefore
//                      still in it, and so is one that the page had not yet dropped when the window
//                      started: look for the key and index that are expected, not for any model.
//                      For a page that never called models(): one entry per profile whose profile.json
//                      or .glb the page fetched from a .../profiles/<id>/ path with success,
//                      {drawn: null, from: 'registry', key, files, inWindow}
(() => {
  'use strict';
  const g = globalThis;
  if (g.__pacificXR) return;
  const status = {
    session: false,        // an immersive session is running
    request: null,         // {mode, required, optional} of the last immersive request
    granted: null,         // its enabledFeatures; null when the browser does not list them
    referenceSpaces: [],   // reference space types the page was given, in order
    refused: [],           // types it asked for and did not get
    frames: 0,             // XR frames in which the page got a viewer pose
    views: 0,              // views in the latest viewer pose
    controllers: 0,        // input sources that are controllers, at the latest look (see look() below)
    hands: 0,              // input sources with a hand, at the latest look
    joints: 0,             // hand joint poses the page was given in the latest frame in which it asked for any
    output: null,          // {binding: 'webgl'|'webgpu', kind: 'base-layer'|'projection', textureType, textureArrayLength}
    multiviewCalls: 0,     // framebufferTextureMultiviewOVR calls, plain and multisampled
    webglMultiview: [],    // multiview extensions the page's WebGL contexts were given
    webgpuMultiview: [],   // adapter features that carry multiview or view instancing
    webgpuMaxViews: null,  // adapter.limits.maxViewInstanceCount, where the browser has it
    multiviewPipelines: 0, // WebGPU render pipelines created with viewCount of 2 or more
    errors: [],
  };
  const now = () => g.performance ? g.performance.now() : Date.now();
  // One account of pads, input sources and models. Two are kept, and every sighting goes into both:
  // `total` since the script loaded (status) and win.acc since the last window().
  let armed = false;
  const account = () => ({t0: now(), ticks: 0, clock: 'none', armed, xr: {ticks: 0, connected: 0, advanced: 0},
    pads: new Map(), events: {gamepadconnected: 0, gamepaddisconnected: 0, at: []}, touches: {api: null, samples: 0, max: 0},
    pointer: {moves: 0, distance: 0}, sensors: {api: null, samples: 0}, effects: [], actuator: false,
    haptics: {calls: 0, complete: 0, preempted: 0, rejected: 0, other: 0}, keys: {},
    sources: new Map(), changes: [], models: new Map(live.map(m => [modelKey(m), {...m}]))});
  const modelKey = m => [m.kind, m.index, m.from, m.key].join(':');
  let live = [], wrote = false;        // the page's latest models() list, and whether it ever gave one
  const total = account();
  const each = f => { f(total); f(win.acc); };
  const fresh = () => ({frames: 0, views: 0, controllers: 0, hands: 0, joints: 0, headMoved: 0, origin: null, acc: account()});
  let win = fresh(), lastFrame = null, jointFrame = null, raf = 0, lastPointer = null;
  const immersive = new WeakSet();
  const fail = e => { if (status.errors.length < 8) status.errors.push(String(e && e.message || e).slice(0, 160)); };
  const wrap = (proto, name, around) => {
    const real = proto && proto[name];
    if (typeof real === 'function') proto[name] = function (...a) { return around.call(this, real, a); };
  };
  const add = (list, value) => { if (value && !list.includes(value)) list.push(value); };

  g.__pacificXR = {status, window(restart = true) {
    const {origin, acc, ...seen} = win;
    seen.headMoved = +seen.headMoved.toFixed(4);
    // Height of the first viewer pose of the window in the page's reference space. A 3DoF head should be
    // near 0 in 'local' and near eye height in 'local-floor'.
    seen.headY = origin ? +origin[1].toFixed(3) : null;
    Object.assign(seen, report(acc));
    if (restart) win = fresh();
    return seen;
  }, pads(on) {
    if (armed === !!on) return armed;
    armed = !!on;
    if (armed) each(acc => { acc.armed = true; });
    lastClock = null;
    for (const [type, handler] of listeners) g[armed ? 'addEventListener' : 'removeEventListener']?.(type, handler, {capture: true});
    lastPointer = null;
    if (armed && !raf && g.requestAnimationFrame) raf = g.requestAnimationFrame(own);
    return armed;
  }, models(list) {
    wrote = true;
    live = Array.from(list ?? [], m => ({kind: String(m.kind), index: m.index ?? null, drawn: !!m.drawn, from: String(m.from), key: String(m.key)}));
    each(acc => { for (const m of live) { const had = acc.models.get(modelKey(m)); acc.models.set(modelKey(m), {...m, drawn: m.drawn || !!had?.drawn}); } });
  }};
  // The same account as status fields. Getters, so that reading status costs nothing until someone does.
  for (const name of ['ms', 'clock', 'ticks', 'pads', 'sources', 'models'])
    Object.defineProperty(status, name, {enumerable: true, get: () => report(total)[name]});

  wrap(g.XRSystem && g.XRSystem.prototype, 'requestSession', function (real, a) {
    const p = real.apply(this, a);
    if (a[0] === 'inline') return p;
    const request = {mode: a[0], required: [...(a[1]?.requiredFeatures ?? [])], optional: [...(a[1]?.optionalFeatures ?? [])]};
    status.request = request;
    p.then(s => {
      immersive.add(s);
      Object.assign(status, {session: true, granted: s.enabledFeatures ? [...s.enabledFeatures] : null, referenceSpaces: [], refused: [], output: null});
      s.addEventListener('end', () => { status.session = false; status.controllers = status.hands = status.joints = 0; });
      const lists = sources => Array.from(sources ?? [], source => [...(source.profiles ?? [])]);
      s.addEventListener('inputsourceschange', e => each(acc => {
        if (acc.changes.length < 32) acc.changes.push({tick: acc.ticks, added: lists(e.added), removed: lists(e.removed)});
      }));
    }, e => { request.error = String(e && e.message || e).slice(0, 160); });
    return p;
  });
  wrap(g.XRSession && g.XRSession.prototype, 'requestReferenceSpace', function (real, a) {
    const p = real.apply(this, a);
    if (immersive.has(this)) p.then(() => add(status.referenceSpaces, a[0]), () => add(status.refused, a[0]));
    return p;
  });
  wrap(g.XRSession && g.XRSession.prototype, 'updateRenderState', function (real, a) {
    const init = a[0] || {};
    if (immersive.has(this) && init.baseLayer) status.output = {binding: 'webgl', kind: 'base-layer'};
    return real.apply(this, a);
  });
  for (const [name, binding] of [['XRWebGLBinding', 'webgl'], ['XRGPUBinding', 'webgpu']])
    wrap(g[name] && g[name].prototype, 'createProjectionLayer', function (real, a) {
      const layer = real.apply(this, a);
      status.output = {binding, kind: 'projection', textureType: a[0]?.textureType ?? 'texture', textureArrayLength: layer?.textureArrayLength ?? null};
      return layer;
    });

  // One look at the inputs: cheap, and not on every frame. A source with a hand is a hand. A source with
  // a gamepad is a controller, unless it has a hand and no controller's profile: a bare hand has a gamepad
  // too, for its pinch. A browser on a runtime that tracks the hand holding a controller gives one source
  // with the controller's profiles, its gamepad and the hand (read: Chromium at the pin,
  // device/vr/openxr/openxr_input_helper.cc:181-182, blink xr_input_source.cc:262-271), and that source is both.
  function look(session) {
    let controllers = 0, hands = 0;
    for (const source of session.inputSources) {
      const first = source.hand && source.profiles && source.profiles[0];
      if (source.hand) hands++;
      if (source.gamepad && (!source.hand || (first && !/hand/.test(first)))) controllers++;
      try { each(acc => seeSource(acc, source)); } catch (e) { fail(e); }
    }
    status.controllers = controllers; status.hands = hands;
    win.controllers = Math.max(win.controllers, controllers); win.hands = Math.max(win.hands, hands);
  }
  wrap(g.XRFrame && g.XRFrame.prototype, 'getViewerPose', function (real, a) {
    const pose = real.apply(this, a);
    try {
      if (!pose || this === lastFrame || !immersive.has(this.session)) return pose;
      lastFrame = this;
      status.frames++; win.frames++;
      status.views = pose.views.length; win.views = Math.max(win.views, status.views);
      const p = pose.transform.position;
      if (!win.origin) win.origin = [p.x, p.y, p.z];
      win.headMoved = Math.max(win.headMoved, Math.hypot(p.x - win.origin[0], p.y - win.origin[1], p.z - win.origin[2]));
      tick('xr');
      if (status.frames % 4 === 1) look(this.session);
    } catch (e) { fail(e); }
    return pose;
  });
  // Joint poses are counted within one frame, so the number is that of the hands the page read in it.
  const joints = (frame, n) => {
    if (frame !== jointFrame) { jointFrame = frame; status.joints = 0; }
    status.joints += n; win.joints = Math.max(win.joints, status.joints);
  };
  wrap(g.XRFrame && g.XRFrame.prototype, 'getJointPose', function (real, a) {
    const pose = real.apply(this, a);
    if (pose) joints(this, 1);
    return pose;
  });
  wrap(g.XRFrame && g.XRFrame.prototype, 'fillPoses', function (real, a) {
    // Engines pass an array; an iterator would be used up by counting it here.
    if (!Array.isArray(a[0])) a[0] = Array.from(a[0]);
    const ok = real.apply(this, a);
    // Babylon also fills its body-tracking joints this way; only hand joints are counted.
    if (ok && a[0].length && (!g.XRJointSpace || a[0][0] instanceof g.XRJointSpace || 'jointName' in a[0][0])) joints(this, a[0].length);
    return ok;
  });

  // ----- game pads, input sources and their models -----
  // A tick is one XR frame, or one frame of the loop below. Only an armed observer touches the Gamepad API.
  function tick(clock) {
    each(acc => { acc.ticks++; acc.clock = clock; });
    if (armed) try { poll(clock); } catch (e) { fail(e); }
  }
  // Outside a session nothing calls getViewerPose, so an armed observer keeps a frame loop of its own. Inside
  // one the page is hidden and this loop stands still, or (an emulator on a desktop) runs and is not counted.
  function own() {
    raf = armed && g.requestAnimationFrame ? g.requestAnimationFrame(own) : 0;
    if (armed && !status.session) tick('raf');
  }
  // Chromium writes "name (STANDARD GAMEPAD Vendor: 054c Product: 0ce6)", Firefox "054c-0ce6-name".
  const ids = id => {
    const m = /Vendor:\s*([0-9a-f]{4})\s+Product:\s*([0-9a-f]{4})/i.exec(id) || /^([0-9a-f]{4})-([0-9a-f]{4})-/i.exec(id);
    return {vendor: m ? m[1].toLowerCase() : null, product: m ? m[2].toLowerCase() : null};
  };
  // What moved on a Gamepad, of either API: the range of each axis and the buttons seen pressed or part-way.
  const motion = () => ({lo: [], hi: [], pressed: new Set(), between: new Set()});
  function move(m, pad) {
    for (let i = 0; i < pad.axes.length; i++) { const v = pad.axes[i]; m.lo[i] = Math.min(m.lo[i] ?? v, v); m.hi[i] = Math.max(m.hi[i] ?? v, v); }
    for (let i = 0; i < pad.buttons.length; i++) { const b = pad.buttons[i]; if (b.pressed) m.pressed.add(i); if (b.value > 0 && b.value < 1) m.between.add(i); }
  }
  const order = set => [...set].sort((a, b) => a - b);
  const changed = m => ({axes: m.lo.flatMap((lo, i) => m.hi[i] - lo > 0.1 ? [i] : []), pressed: order(m.pressed), between: order(m.between)});

  // One look at one pad. Returns 0 for an entry that is not connected, 2 when its timestamp advanced, else 1.
  // An entry that says it is not connected is not listed: seen[] holds pads that were there.
  function seePad(acc, pad, key, advanced) {
    if (pad.connected === false) return 0;
    let p = acc.pads.get(key);
    if (!p && acc.pads.size < 8) acc.pads.set(key, p = {index: pad.index, id: String(pad.id), ...ids(pad.id), mapping: pad.mapping ?? '', buttons: pad.buttons.length,
      axes: pad.axes.length, present: 0, advanced: 0, ...motion()});
    if (!p) return 0;
    Object.assign(p, {mapping: pad.mapping ?? '', buttons: pad.buttons.length, axes: pad.axes.length});
    p.present++;
    if (advanced) p.advanced++;
    move(p, pad);
    // Touch surfaces: `touches` is the specification's name, `touchEvents` Chromium's behind GamepadMultitouch.
    const touch = 'touches' in pad ? 'touches' : 'touchEvents' in pad ? 'touchEvents' : null, contacts = touch && pad[touch] ? pad[touch].length : 0;
    acc.touches.api ??= touch;
    if (contacts) { acc.touches.samples++; acc.touches.max = Math.max(acc.touches.max, contacts); }
    // Motion sensors have no attribute in any specification text. The names tried are the retired
    // GamepadPose (`pose`, still in Firefox) and the ones w3c/gamepad#211 talks about; a browser build
    // that adds another has to add its name here.
    const sensor = ['pose', 'angularVelocity', 'linearAcceleration', 'motion'].find(name => name in pad) ?? null;
    acc.sensors.api ??= sensor;
    if (sensor && (sensor === 'pose' ? pad.pose && (pad.pose.angularVelocity || pad.pose.linearAcceleration) : pad[sensor])) acc.sensors.samples++;
    const actuator = pad.vibrationActuator;
    if (actuator) {
      acc.actuator = true;
      for (const effect of actuator.effects ?? (actuator.type ? [actuator.type] : [])) add(acc.effects, effect);
      watch(actuator);
    }
    return advanced ? 2 : 1;
  }
  // pad -> {t: its timestamp at the last poll, run}, kept across windows. A run is an unbroken row of armed
  // ticks on one clock. A timestamp is compared only with one of the same run: what a pad was sampled at
  // before the observer was armed again, or on the page before the session hid it, is a mark to start from
  // and not an advance. Without that, one stale entry reads 'live' for a whole window.
  const stamps = new Map();
  let run = 0, lastClock = null;
  function poll(clock) {
    if (clock !== lastClock) { run++; lastClock = clock; }
    const list = Array.from(g.navigator && g.navigator.getGamepads ? g.navigator.getGamepads() : []).filter(Boolean).map(pad => {
      const key = pad.index + '|' + pad.id, was = stamps.get(key), advanced = !!was && was.run === run && pad.timestamp > was.t;
      if (was || stamps.size < 16) stamps.set(key, {t: pad.timestamp, run});
      return [pad, key, advanced];
    });
    each(acc => {
      let best = 0;
      for (const [pad, key, advanced] of list) best = Math.max(best, seePad(acc, pad, key, advanced));
      if (clock === 'xr') { acc.xr.ticks++; if (best > 0) acc.xr.connected++; if (best > 1) acc.xr.advanced++; }
    });
  }
  // Haptics: the calls are the page's; only how each one settled is counted, and only for a call made
  // while armed. Unarmed, the page's promise is handed back untouched.
  const settle = p => {
    if (!armed) return p;
    // The outcome goes to the accounts that counted the call, not to a window that began after it.
    const accounts = [total, win.acc], count = name => { for (const acc of accounts) acc.haptics[name]++; };
    count('calls');
    Promise.resolve(p).then(r => count(r === 'complete' || r === 'preempted' ? r : 'other'), () => count('rejected'));
    return p;
  };
  wrap(g.GamepadHapticActuator && g.GamepadHapticActuator.prototype, 'playEffect', function (real, a) { return settle(real.apply(this, a)); });
  const watching = new WeakSet(), wrapped = g.GamepadHapticActuator && g.GamepadHapticActuator.prototype.playEffect;
  // A stand-in actuator (pages/fixtures) is a plain object with a method of its own, which the line above misses.
  function watch(actuator) {
    if (watching.has(actuator) || actuator.playEffect === wrapped || typeof actuator.playEffect !== 'function') return;
    watching.add(actuator);
    const real = actuator.playEffect;
    try { actuator.playEffect = function (...a) { return settle(real.apply(this, a)); }; } catch { /* frozen: its calls go uncounted */ }
  }
  // Listened to only while armed. The DualShock 4 touchpad is a mouse to Android, so pointer movement is
  // how its contacts show; Back, Enter and arrow keys are pad buttons the browser did not take as such.
  const padEvent = e => each(acc => {
    acc.events[e.type]++;
    if (acc.events.at.length < 32) acc.events.at.push({tick: acc.ticks, type: e.type, index: e.gamepad ? e.gamepad.index : null});
  });
  const listeners = [['gamepadconnected', padEvent], ['gamepaddisconnected', padEvent],
    ['pointermove', e => {
      const d = e.movementX || e.movementY ? Math.hypot(e.movementX, e.movementY) : lastPointer ? Math.hypot(e.clientX - lastPointer[0], e.clientY - lastPointer[1]) : 0;
      lastPointer = [e.clientX, e.clientY];
      each(acc => { acc.pointer.moves++; acc.pointer.distance += d || 0; });
    }],
    ['keydown', e => each(acc => { if (e.key in acc.keys || Object.keys(acc.keys).length < 32) acc.keys[e.key] = (acc.keys[e.key] ?? 0) + 1; })]];

  // Input sources: what look() finds, and the grip poses the page asks for anyway.
  const grips = new WeakMap();   // gripSpace -> its input source
  function seeSource(acc, source) {
    let s = acc.sources.get(source);
    if (!s) {
      if (acc.sources.size >= 16) acc.sources.delete(acc.sources.keys().next().value);
      acc.sources.set(source, s = {handedness: source.handedness ?? null, targetRayMode: source.targetRayMode ?? null, profiles: [...(source.profiles ?? [])],
        hand: !!source.hand, mapping: null, buttons: 0, axes: 0, haptics: null, grip: null, gripMoved: null, emulated: null, angular: null, ...motion()});
    }
    const pad = source.gamepad;
    if (pad && pad.buttons && pad.axes) {
      Object.assign(s, {mapping: pad.mapping ?? '', buttons: pad.buttons.length, axes: pad.axes.length, haptics: pad.hapticActuators ? pad.hapticActuators.length : null});
      move(s, pad);
    }
    if (source.gripSpace) grips.set(source.gripSpace, source);
  }
  function gripPose(s, pose) {
    if (!s) return;
    // angularVelocity is there only with the WebXRPoseMotionData feature (experimental in Chromium).
    const p = pose.transform.position, spin = pose.angularVelocity;
    s.grip ??= [p.x, p.y, p.z];
    s.gripMoved = Math.max(s.gripMoved ?? 0, Math.hypot(p.x - s.grip[0], p.y - s.grip[1], p.z - s.grip[2]));
    s.emulated = !!pose.emulatedPosition;
    if (spin) s.angular = Math.max(s.angular ?? 0, Math.hypot(spin.x, spin.y, spin.z));
  }
  wrap(g.XRFrame && g.XRFrame.prototype, 'getPose', function (real, a) {
    const pose = real.apply(this, a), source = pose && grips.get(a[0]);
    if (source) try { each(acc => gripPose(acc.sources.get(source), pose)); } catch (e) { fail(e); }
    return pose;
  });

  // Models of a page that says nothing about them: what it fetched from an input-profile repository
  // (.../profiles/<id>/profile.json and .glb), from Resource Timing. An observer rather than the
  // buffer, which is full after 250 entries on a page that loads many files.
  const fetched = new Map();   // profile id -> {files, ends}
  const resource = e => {
    const m = /\/profiles\/([\w-]+)\/(profile\.json|[\w-]+\.glb)(?:[?#]|$)/.exec(e.name);
    if (!m || !(e.responseStatus ? e.responseStatus < 400 : e.decodedBodySize > 0) || !fetched.has(m[1]) && fetched.size >= 16) return;
    const f = fetched.get(m[1]) ?? fetched.set(m[1], {files: [], ends: []}).get(m[1]);
    add(f.files, m[2]);
    if (f.ends.length < 64) f.ends.push(e.responseEnd);
  };
  try { new g.PerformanceObserver(list => list.getEntries().forEach(resource)).observe({type: 'resource', buffered: true}); } catch { /* no Resource Timing here */ }

  // An account as plain JSON.
  function report(acc) {
    const round = (v, n) => v === null ? null : +v.toFixed(n), pads = [...acc.pads.values()], sources = {}, x = acc.xr;
    [...acc.sources.values()].forEach((s, i) => {
      sources[i] = {handedness: s.handedness, targetRayMode: s.targetRayMode, profiles: s.profiles, hand: s.hand, mapping: s.mapping, buttons: s.buttons, axes: s.axes,
        changed: changed(s), hapticActuators: s.haptics, pose: {gripMoved: round(s.gripMoved, 4), emulatedPosition: s.emulated, angularVelocityMax: round(s.angular, 3)}};
    });
    sources.length = acc.sources.size;
    sources.changes = acc.changes.map(c => ({...c}));
    return {ms: Math.round(now() - acc.t0), clock: acc.clock, ticks: acc.ticks,
      pads: {armed: acc.armed,
        seen: pads.map(({index, id, vendor, product, mapping, buttons, axes, present, advanced}) => ({index, id, vendor, product, mapping, buttons, axes, present, advanced})),
        events: {...acc.events, at: [...acc.events.at]}, changed: pads.map(p => ({index: p.index, ...changed(p)})),
        touches: {...acc.touches}, pointer: {moves: acc.pointer.moves, distance: +acc.pointer.distance.toFixed(1)}, sensors: {...acc.sensors},
        haptics: {actuator: acc.actuator, effects: [...acc.effects], ...acc.haptics},
        inSession: !x.ticks ? null : !x.connected ? 'absent' : x.advanced ? 'live' : 'stale', keys: {...acc.keys}},
      sources,
      models: wrote ? [...acc.models.values()].map(m => ({...m})) :
        [...fetched].map(([key, f]) => ({drawn: null, from: 'registry', key, files: [...f.files], inWindow: f.ends.filter(t => t >= acc.t0).length}))};
  }

  // Multiview, WebGL: which extension the page got, and whether it attached anything with it.
  const hooked = new WeakSet();
  for (const C of [g.WebGL2RenderingContext, g.WebGLRenderingContext]) wrap(C && C.prototype, 'getExtension', function (real, a) {
    const ext = real.apply(this, a);
    if (ext && /multiview/i.test(String(a[0]))) {
      add(status.webglMultiview, String(a[0]));
      if (!hooked.has(ext)) {
        hooked.add(ext);
        for (const name of ['framebufferTextureMultiviewOVR', 'framebufferTextureMultisampleMultiviewOVR']) {
          const call = ext[name];
          if (typeof call === 'function') ext[name] = function (...b) { status.multiviewCalls++; return call.apply(this, b); };
        }
      }
    }
    return ext;
  });
  // Multiview, WebGPU: the feature names are the two the lab's view-instancing work uses
  // (../samples/view-instancing-probe.js); viewCount is how its pipelines ask for two views.
  wrap(g.GPU && g.GPU.prototype, 'requestAdapter', function (real, a) {
    const p = real.apply(this, a);
    p.then(adapter => {
      if (!adapter) return;
      for (const f of adapter.features) if (/multiview|view-instancing/.test(f)) add(status.webgpuMultiview, f);
      status.webgpuMaxViews = adapter.limits?.maxViewInstanceCount ?? null;
    }, () => {});
    return p;
  });
  for (const name of ['createRenderPipeline', 'createRenderPipelineAsync'])
    wrap(g.GPUDevice && g.GPUDevice.prototype, name, function (real, a) {
      if (a[0]?.viewCount >= 2) status.multiviewPipelines++;
      return real.apply(this, a);
    });
})();
