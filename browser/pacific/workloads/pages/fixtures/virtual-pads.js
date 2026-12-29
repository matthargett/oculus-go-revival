// SPDX-License-Identifier: BSD-3-Clause
// TEST ONLY. Page-script stand-ins for the five controller families the lab simulates: DualShock 4,
// DualSense, Xbox, Steam Controller (2026) and PS VR2 Sense. For machines without the hardware and
// without the lab's own simulator (the kernel devices and the runtime's scripted controllers). Classic
// script; pad-models.html loads it for ?fake=, a test harness injects it.
//
// Everything here is page script behind navigator.getGamepads() and session.inputSources. It shows
// what a page does with a pad. It runs none of the browser's input code (no gamepad provider, no
// mapping, no OpenXR action), so a record made with it is not training of that code and must say so:
// __pacificPads.log names the mode, and every id carries "(page script)" unless the mode asks for
// realname. A record made with realname has to take the mark from the log.
//
// What a stand-in looks like to a page is what the lab expects of Chromium on the Android 14 guest,
// read from device/gamepad/android/java/.../GamepadMappings.java and gamepad_data_fetcher.cc at
// Chromium b8b3d567: the id form "name (STANDARD GAMEPAD Vendor: xxxx Product: xxxx)", 17 buttons
// and 4 axes for the Sony pads, 18 for the Xbox Series pad over Bluetooth (Share at 17), and for the
// Steam Controller mapping "" with two grip buttons at 17 and 18, the two trigger mirrors at axes 4
// and 5 and the two pads at axes 6 to 9. The Steam and Xbox One S layouts are predictions that no
// device has confirmed. A Sense pair appears as the browser would report it on a runtime that
// presents it as an Oculus Touch: profiles oculus-touch, generic-trigger-squeeze-thumbstick.
//
// The timelines are those of the lab simulator, compared with its source as it stood in this working
// copy (input/padsim/timeline.c: full_at, axes_at, timeline_at, touch_one, touch_two, button_order;
// pack.c: ev_value, for the Steam pads): the same phases at the same times, sticks clockwise from up,
// the buttons phase in the same order without the south button, a contact down for 960 ms of each
// touch second. Three things differ. Values here are floating point, not the simulator's integer
// tables. A button of the simulator that a page cannot see (mute, the Edge's paddles, the Steam
// Controller's lower grips and quick access) takes no place in the buttons phase here, so sys and
// click can come up to a second earlier. And the y axis of a touch surface points down here for every
// pad, where the simulator's Steam pads point up. In both, a full pass of the Steam Controller moves
// axes 6, 7 and 8 and never axis 9: one finger crosses the left pad both ways, and the two-finger
// phase moves each pad along x only.
//
// A mode is one line in the form the lab simulator's pad-mode file has:
//   off  |  <device>[:<timeline>[:<option>,...]] [<device>...]      up to four pads and one Sense pair
// devices    ds4-bt ds4v2-bt ds4-usb dualsense-bt dualsense-usb edge-bt xbox-bt xboxone-bt xbox-usb
//            steam-usb, or the trainer's short names ds4 dualsense dualsenseusb edge xbox xboxone
//            xboxusb steam
//            sense      the tracked Sense pair: two input sources of the immersive session
//            sense-l sense-r   HYPOTHETICAL: one Sense as a plain Bluetooth game pad (054c:0e45, 0e46),
//                       unmapped, with the 17 positions and 4 axes Android gives an unknown pad. No
//                       browser lists these ids
// timelines  full (default; one 20 s pass: press, sticks, d-pad, triggers, every button, touch,
//            motion, unplug at 17 s, back at 19 s), loop (full again and again), axes (6 s: right
//            stick and triggers only), hold (connect, one press, rest), replug (2 s in with one
//            press, 2 s out).
//            A Sense is periodic and has no timeline; replug takes it away every other 2 s.
// options    sys       also press the system button (index 16)
//            click     also press the touchpad click (a button only in the desktop layout)
//            realname  drop "(page script)" from the id, for a page that compares the whole id. The
//                      mode in __pacificPads.log is then the only mark of a stand-in
//            desktop   desktop Chromium's layout for the Sony pads: 18 buttons, touchpad click at 17
//            rumble    vibrationActuator with "dual-rumble" (none without: the guest's kernel has no
//                      force feedback for these pads)
//            triggers  the actuator also lists "trigger-rumble", as desktop Chromium does for Xbox pads
//            touch     the pad's contacts in `touchEvents`, Chromium's attribute behind GamepadMultitouch
//            touches   the same under the specification's name `touches`
//            motion    HYPOTHETICAL: `angularVelocity` (rad/s) and `linearAcceleration` (m/s2). No
//                      browser and no specification text has a gamepad motion attribute; these names
//                      are the ones w3c/gamepad#211 talks about. It only exercises a page's drawing
//            one       sense: the right hand only, as a runtime with one tracked controller presents it
//            velocity  sense: poses carry angularVelocity, as with Chromium's WebXRPoseMotionData
//            sony      sense: HYPOTHETICAL first profile "sony-psvr2-sense". No browser reports it
// Without touch or touches a DualShock 4 moves the mouse pointer instead, as it does on Android,
// where its touchpad is a pointer device: the stand-in sends pointermove events to the window.
//
// How to set it: ?fake=<mode> in the address (spaces as + or %20), or globalThis.__pacificPadMode
// before this script runs, or __pacificPads.mode('<mode>') at any time. Setting a mode starts its
// timeline at zero, also when the text is the same.
//   __pacificPads.at(mode, ms)   what the first pad of a mode shows ms into its timeline; pure
//   __pacificPads.log            {mode, connects, disconnects, polls, effects, rejected, lastEffect, errors}
(() => {
  'use strict';
  const g = globalThis;
  if (g.__pacificPads) return;
  const TAU = 2 * Math.PI;
  const sony = {vendor: '054c', mapping: 'standard', buttons: 17, axes: 4};
  const xbox = {name: 'Xbox Wireless Controller', vendor: '045e', mapping: 'standard', buttons: 17, axes: 4};
  // surfaces: [width, height] of each touch surface. extras: buttons beyond the 17 standard ones.
  const DEVICES = {
    'ds4-bt': {...sony, name: 'Wireless Controller', product: '05c4', surfaces: [[1920, 942]], motion: true, mouse: true},
    'ds4v2-bt': {...sony, name: 'Wireless Controller', product: '09cc', surfaces: [[1920, 942]], motion: true, mouse: true},
    'ds4-usb': {...sony, name: 'Wireless Controller', product: '05c4', surfaces: [[1920, 942]], motion: true, mouse: true},
    // Over Bluetooth a DualSense on the guest's kernel stays on its short report: no touch, no motion.
    'dualsense-bt': {...sony, name: 'DualSense Wireless Controller', product: '0ce6'},
    'edge-bt': {...sony, name: 'DualSense Edge Wireless Controller', product: '0df2'},
    'dualsense-usb': {...sony, name: 'DualSense Wireless Controller', product: '0ce6', surfaces: [[1920, 1080]], motion: true},
    'xbox-bt': {...xbox, product: '0b13', buttons: 18, extras: [17]},
    'xboxone-bt': {...xbox, product: '02fd'},
    'xbox-usb': {...xbox, name: 'Microsoft Xbox Series S|X Controller', product: '0b12'},
    'steam-usb': {name: 'Steam Controller', vendor: '28de', product: '1302', mapping: '', buttons: 19, axes: 10, extras: [17, 18],
      surfaces: [[1, 1], [1, 1]], motion: true, steam: true},
    'sense-l': {name: 'PS VR2 Sense Controller (L)', vendor: '054c', product: '0e45', mapping: '', buttons: 17, axes: 4, motion: true},
    'sense-r': {name: 'PS VR2 Sense Controller (R)', vendor: '054c', product: '0e46', mapping: '', buttons: 17, axes: 4, motion: true},
  };
  const SHORT = {ds4: 'ds4-bt', dualsense: 'dualsense-bt', dualsenseusb: 'dualsense-usb', edge: 'edge-bt', xbox: 'xbox-bt', xboxone: 'xboxone-bt',
    xboxusb: 'xbox-usb', steam: 'steam-usb'};
  const SENSE = {sense: ['left', 'right']};
  const TIMELINES = ['full', 'loop', 'axes', 'hold', 'replug'];
  const log = {mode: 'off', connects: 0, disconnects: 0, polls: 0, effects: {}, rejected: 0, lastEffect: null, errors: []};
  const fail = e => { if (log.errors.length < 8) log.errors.push(String(e && e.message || e).slice(0, 160)); };
  const now = () => g.performance.now();

  // 'off' or a list of {device, d (its description, or the Sense hands), timeline, options}. Throws on anything else.
  function parse(line) {
    const text = String(line ?? '').trim();
    if (text === '' || text === 'off') return [];
    if (text.length > 127 || !/^[a-z0-9:,.= -]+$/.test(text)) throw Error(`bad pad mode ${text.slice(0, 40)}`);
    const list = text.split(/ +/).map(part => {
      const [name, time = '', options = ''] = part.split(':'), device = SHORT[name] ?? name, timeline = time || 'full';
      if (!(device in DEVICES) && !(device in SENSE) || !TIMELINES.includes(timeline)) throw Error(`no pad ${part}`);
      return {device, d: DEVICES[device] ?? null, hands: SENSE[device] ?? null, timeline, options: new Set(options.split(',').filter(Boolean))};
    });
    if (list.filter(e => e.d).length > 4 || list.filter(e => e.hands).length > 1) throw Error('at most four pads and one Sense pair');
    return list;
  }

  // ----- the timeline: what a pad shows ms after its mode was set. Pure. -----
  // null while it is unplugged; else {axes, buttons (values 0..1), contacts ([surface, x, y] with x and y
  // in -1..1), gyro (rad/s), accel (m/s2)}. The phases and their times are those of the lab simulator.
  function show(entry, ms) {
    const {d, timeline, options} = entry, desktop = options.has('desktop') && d.vendor === '054c';
    const count = desktop ? 18 : d.buttons;
    const s = {axes: Array(d.axes).fill(0), buttons: Array(count).fill(0), contacts: [], gyro: [0, 0, 0], accel: [0, 9.81, 0]};
    const within = (from, to) => ms >= from && ms < to;
    const press = (i, value = 1) => { if (i < count) s.buttons[i] = value; };
    // 64 steps in 1500 ms, clockwise from up (up is -1 on a pad's y axis).
    const circle = (axis, from) => {
      const a = TAU * Math.floor((ms - from) / 1500 * 64) / 64;
      s.axes[axis] = +Math.sin(a).toFixed(4); s.axes[axis + 1] = +(-Math.cos(a)).toFixed(4);
    };
    // Left then right, each 0 to full to 0 in a second. The Steam pad's triggers are mirrored into axes 4 and 5.
    const triggers = from => {
      const t = (ms - from) % 1000 / 1000, value = +(t < 0.5 ? 2 * t : 2 - 2 * t).toFixed(4), side = ms - from < 1000 ? 0 : 1;
      press(6 + side, value);
      if (d.steam) s.axes[4 + side] = value;
    };
    if (ms < 0) return null;
    if (timeline === 'replug') {
      const t = ms % 4000;
      if (t >= 2000) return null;
      if (t >= 1000 && t < 1100) press(0);
      return s;
    }
    if (timeline === 'hold') { if (within(1000, 1100)) press(0); return s; }
    if (timeline === 'axes') {
      if (ms >= 5000) return null;
      if (within(1000, 2500)) circle(2, 1000);
      if (within(2500, 4500)) triggers(2500);
      return s;
    }
    if (timeline === 'loop' && ms >= 20000) ms = 1200 + (ms - 20000) % 18800;
    if (within(17000, 19000)) return null;
    if (within(1000, 1100) || within(19200, 19300)) press(0);            // the press that lets a page see the pad
    if (within(1200, 2700)) circle(0, 1200);
    if (within(2700, 4200)) circle(2, 2700);
    if (within(4200, 5800)) for (const i of [[12], [12, 15], [15], [13, 15], [13], [13, 14], [14], [12, 14]][Math.floor((ms - 4200) / 200)]) press(i);
    if (within(5800, 7800)) triggers(5800);
    if (within(7800, 11000) && (ms - 7800) % 200 < 150) {
      // Every button the earlier phases left out: the other three face buttons (the press that shows the
      // pad was the south one), shoulders, stick clicks, the two centre buttons, then what only this device has.
      const order = [1, 2, 3, 4, 5, 10, 11, 8, 9, ...(d.extras ?? []), ...(options.has('sys') ? [16] : []), ...(options.has('click') && desktop ? [17] : [])];
      const i = order[Math.floor((ms - 7800) / 200)];
      if (i !== undefined) press(i);
    }
    // A contact is down for the first 960 ms of each of the two seconds and lifted for the last 40.
    if (d.surfaces && within(11000, 13000) && (ms - 11000) % 1000 < 960) {
      const t = (ms - 11000) % 1000 / 960, two = ms >= 12000, apart = 0.5 * (t < 0.5 ? 2 * t : 2 - 2 * t);
      // One finger: 10 % to 90 % across at half height, then up to 10 %. Two: from the centre to a quarter
      // and three quarters of the width and back; on the Steam Controller the two are its two pads.
      const one = t < 0.5 ? [-0.8 + 3.2 * t, 0] : [0.8, -1.6 * (t - 0.5)];
      if (d.steam) s.contacts = two ? [[0, -apart, 0], [1, apart, 0]] : [[0, one[0], one[1]]];
      else s.contacts = two ? [[0, -apart, 0], [0, apart, 0]] : [[0, one[0], one[1]]];
      s.contacts = s.contacts.map(([surface, x, y]) => [surface, +x.toFixed(4), +y.toFixed(4)]);
      // The Steam pads are axes to a page: 6 and 7 the left pad, 8 and 9 the right.
      if (d.steam) for (const [surface, x, y] of s.contacts) { s.axes[6 + 2 * surface] = x; s.axes[7 + 2 * surface] = y; }
    }
    if (d.motion && within(13000, 16000)) {
      // A second each of yaw, pitch and roll: one sine period of the gyro, peak 90 degrees a second,
      // and gravity turned by the angle that rate adds up to.
      const t = (ms - 13000) % 1000 / 1000, axis = [1, 0, 2][Math.floor((ms - 13000) / 1000)], angle = 0.25 * (1 - Math.cos(TAU * t));
      s.gyro[axis] = +(Math.PI / 2 * Math.sin(TAU * t)).toFixed(4);
      if (axis === 0) s.accel = [0, +(9.81 * Math.cos(angle)).toFixed(4), +(9.81 * Math.sin(angle)).toFixed(4)];
      if (axis === 2) s.accel = [+(-9.81 * Math.sin(angle)).toFixed(4), +(9.81 * Math.cos(angle)).toFixed(4), 0];
    }
    return s;
  }

  // ----- Gamepad API pads -----
  let mode = [], since = 0, seenPress = false, lastMouse = null;
  const slots = [null, null, null, null];     // per Gamepad.index: {entry, plugged, stamp, key, actuator, id}
  const button = value => ({pressed: value > 0.5, touched: value > 0, value});
  const idOf = ({d, options}) => `${d.name}${options.has('realname') ? '' : ' (page script)'} (${d.mapping ? 'STANDARD GAMEPAD ' : ''}Vendor: ${d.vendor} Product: ${d.product})`;
  function actuatorOf({options}) {
    if (!options.has('rumble') && !options.has('triggers')) return null;
    const effects = Object.freeze(['dual-rumble', ...(options.has('triggers') ? ['trigger-rumble'] : [])]);
    return {type: 'dual-rumble', effects,
      playEffect(type, params) {
        if (!['dual-rumble', 'trigger-rumble'].includes(type)) {
          log.rejected++;                                     // an unknown enum value rejects with a TypeError
          return Promise.reject(new TypeError(`'${type}' is not a valid enum value of type GamepadHapticEffectType`));
        }
        if (!effects.includes(type)) return Promise.resolve('not-supported');
        log.effects[type] = (log.effects[type] ?? 0) + 1;
        log.lastEffect = {type, ...params};
        return Promise.resolve('complete');
      },
      reset() { return Promise.resolve('complete'); }};
  }
  // A Gamepad as the page gets it, for the slot's state now.
  function snapshot(slot, index, s) {
    const {entry} = slot, {d, options} = entry, key = JSON.stringify(s);
    if (key !== slot.key) { slot.key = key; slot.stamp = now(); }
    const pad = {id: slot.id, index, connected: true, mapping: d.mapping, timestamp: slot.stamp, axes: Object.freeze([...s.axes]),
      buttons: Object.freeze(s.buttons.map(button)), vibrationActuator: slot.actuator};
    const touch = options.has('touches') ? 'touches' : options.has('touch') ? 'touchEvents' : null;
    if (touch) {
      const contacts = s.contacts.map(([surface, x, y], touchId) => ({touchId, surfaceId: surface, position: Float32Array.of(x, y), surfaceDimensions: Uint32Array.from(d.surfaces[surface])}));
      // Chromium's attribute is null without a contact; the specification's is an empty array.
      pad[touch] = contacts.length || touch === 'touches' ? contacts : null;
    }
    if (options.has('motion') && d.motion) { pad.angularVelocity = Float32Array.from(s.gyro); pad.linearAcceleration = Float32Array.from(s.accel); }
    return pad;
  }
  const announce = (type, index, slot, s) => {
    log[type === 'gamepadconnected' ? 'connects' : 'disconnects']++;
    const event = new Event(type);                            // GamepadEvent's constructor insists on a real Gamepad
    Object.defineProperty(event, 'gamepad', {value: s ? snapshot(slot, index, s) : {id: slot.id, index, connected: false}});
    g.dispatchEvent(event);
  };
  // Bring the slots up to date. A pad is shown to the page from its first button press on, as Chromium
  // shows a pad only after a press on some pad; once the page has seen one, later pads show at once.
  function refresh() {
    const t = now() - since, pads = mode.filter(e => e.d), list = [null, null, null, null];
    pads.forEach((entry, index) => {
      const s = show(entry, t);
      if (s && s.buttons.some(v => v > 0.5)) seenPress = true;
      let slot = slots[index];
      // Another device, or the same mode set again, is a new pad in this place: the old one leaves first.
      if (slot && slot.entry !== entry) { if (slot.plugged) announce('gamepaddisconnected', index, slot, null); slot = slots[index] = null; }
      const plugged = !!s && seenPress;
      if (!plugged && !slot?.plugged) return;
      if (plugged && !slot?.plugged) {
        slot = slots[index] = {entry, plugged: true, stamp: now(), key: '', actuator: actuatorOf(entry), id: idOf(entry)};
        announce('gamepadconnected', index, slot, s);
      } else if (!plugged) { slot.plugged = false; announce('gamepaddisconnected', index, slot, null); return; }
      list[index] = snapshot(slot, index, s);
      // The DualShock 4 touchpad as Android's mouse: the first contact moves the pointer.
      if (entry.d.mouse && !entry.options.has('touch') && !entry.options.has('touches')) {
        const c = s.contacts[0], at = c ? [Math.round((c[1] + 1) / 2 * g.innerWidth), Math.round((c[2] + 1) / 2 * g.innerHeight)] : null;
        if (at && lastMouse && (at[0] !== lastMouse[0] || at[1] !== lastMouse[1]) && g.PointerEvent)
          g.dispatchEvent(new g.PointerEvent('pointermove', {clientX: at[0], clientY: at[1], movementX: at[0] - lastMouse[0], movementY: at[1] - lastMouse[1], pointerType: 'mouse', bubbles: true}));
        lastMouse = at;
      }
    });
    // A pad whose mode is gone leaves.
    slots.forEach((slot, index) => {
      if (slot?.plugged && !pads.includes(slot.entry)) { slots[index] = null; announce('gamepaddisconnected', index, slot, null); }
    });
    return list;
  }
  const real = g.navigator.getGamepads?.bind(g.navigator);
  Object.defineProperty(g.navigator, 'getGamepads', {configurable: true, value() {
    log.polls++;
    const list = refresh();
    // The machine's own pads keep a place after the stand-ins.
    for (const pad of real?.() ?? []) if (pad) { const free = list.indexOf(null, mode.filter(e => e.d).length); if (free >= 0) list[free] = pad; }
    return list;
  }});
  // Connect and disconnect are events, so they must not wait for the page to poll.
  g.setInterval(() => { try { refresh(); } catch (e) { fail(e); } }, 20);

  // ----- PS VR2 Sense: scripted input sources of an immersive session -----
  // Periodic in time, the two hands half a period apart: thumbstick circle 2 s, trigger 4 s, squeeze 6 s,
  // two face buttons 10 s (pressed 15 % of it), wrist roll of half a radian either way 5 s, as the
  // runtime's script. The stand-in has no haptic actuator. The left hand's menu button is never pressed:
  // Chromium ends the session on it.
  const sessions = new Map();   // immersive session -> {local, devices, live}
  const wave = phase => phase < 0.5 ? 2 * phase : 2 - 2 * phase;
  function senseAt(ms, hand) {
    const p = period => ((ms / period + (hand === 'left' ? 0.5 : 0)) % 1 + 1) % 1, side = hand === 'left' ? -1 : 1;
    const stick = TAU * p(2000), roll = 0.5 * Math.sin(TAU * p(5000)), face = p(10000);
    return {axes: [0, 0, Math.cos(stick), Math.sin(stick)], trigger: wave(p(4000)), squeeze: wave(p(6000)),
      lower: face < 0.15, upper: face >= 0.5 && face < 0.65, lowerTouch: face < 0.3, upperTouch: face >= 0.5 && face < 0.8,
      // Held in front of the chest, swaying a few centimetres; the roll is about the controller's own forward axis.
      position: {x: side * 0.2, y: -0.25 + 0.04 * Math.sin(TAU * p(5000)), z: -0.35},
      orientation: {x: 0, y: 0, z: Math.sin(roll / 2), w: Math.cos(roll / 2)},
      spin: {x: 0, y: 0, z: 0.5 * TAU / 5 * Math.cos(TAU * p(5000)), w: 0}};
  }
  const mul = (a, b) => ({x: a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y, y: a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
    z: a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w, w: a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z});
  const turn = (q, v) => { const r = mul(mul(q, {...v, w: 0}), {x: -q.x, y: -q.y, z: -q.z, w: q.w}); return {x: r.x, y: r.y, z: r.z}; };
  // An object the page's instanceof checks accept. Its values are defined, not assigned, and every getter of
  // the real interface that it does not fill is hidden: called on a stand-in, a real getter throws.
  const own = (type, props) => {
    const object = Object.create(type ? type.prototype : Object.prototype);
    for (let p = type && type.prototype; p && p !== Object.prototype; p = Object.getPrototypeOf(p))
      for (const [name, d] of Object.entries(Object.getOwnPropertyDescriptors(p)))
        if (d.get && !(name in props) && !Object.hasOwn(object, name)) Object.defineProperty(object, name, {value: undefined, writable: true, configurable: true});
    return Object.defineProperties(object, Object.getOwnPropertyDescriptors(props));
  };

  function installXR() {
    const {XRSession, XRFrame, XRSystem, XRRigidTransform} = g;
    if (!XRSession || !XRFrame || !XRSystem || !XRRigidTransform) return;
    const spaces = new WeakMap();   // scripted space -> its device
    const request = XRSystem.prototype.requestSession, space = XRSession.prototype.requestReferenceSpace;
    XRSystem.prototype.requestSession = function (kind, ...rest) {
      const p = request.call(this, kind, ...rest);
      if (kind !== 'inline') p.then(session => {
        const state = {local: null, devices: new Map(), live: []};
        sessions.set(session, state);
        session.addEventListener('end', () => sessions.delete(session));
        // Asked for below any observer loaded later: this is not a request of the page's.
        space.call(session, 'local').then(local => { state.local = local; }, fail);
      }, () => {});
      return p;
    };
    function device(hand, options) {
      const d = {hand, at: null, down: {select: false, squeeze: false}, ray: own(g.XRSpace, {}), grip: own(g.XRSpace, {})};
      spaces.set(d.ray, d); spaces.set(d.grip, d);
      // Chromium's layout for a Touch: trigger, squeeze, an empty touchpad slot, thumbstick, two face buttons, thumb rest.
      d.gamepad = own(g.Gamepad, {id: '', index: -1, connected: true, mapping: 'xr-standard', timestamp: 0, axes: [0, 0, 0, 0],
        buttons: Array.from({length: 7}, () => own(g.GamepadButton, button(0))), vibrationActuator: null, hapticActuators: Object.freeze([])});
      d.source = own(g.XRInputSource, {handedness: hand, targetRayMode: 'tracked-pointer', targetRaySpace: d.ray, gripSpace: d.grip, gamepad: d.gamepad, hand: null,
        skipRendering: false, profiles: Object.freeze([...(options.has('sony') ? ['sony-psvr2-sense'] : ['oculus-touch']), 'generic-trigger-squeeze-thumbstick'])});
      return d;
    }
    const emit = (session, type, frame, more) => {
      const event = Object.assign(new Event(type), {session, ...(frame ? {frame} : {}), ...more});
      try { session.dispatchEvent(event); } catch (e) { fail(e); }
    };
    // Once per frame, before the page's callback: who is there, what they hold down, and the events for it.
    function step(session, state, frame) {
      const entry = mode.find(e => e.hands), t = now(), there = entry && !(entry.timeline === 'replug' && (t - since) % 4000 >= 2000);
      const wanted = there && state.local ? entry.hands.filter(hand => hand === 'right' || !entry.options.has('one')).map(hand => {
        const key = hand + [...entry.options].sort().join();
        return state.devices.get(key) ?? state.devices.set(key, device(hand, entry.options)).get(key);
      }) : [];
      const added = wanted.filter(d => !state.live.includes(d)), removed = state.live.filter(d => !wanted.includes(d));
      state.live = wanted;
      if (added.length || removed.length) emit(session, 'inputsourceschange', null, {added: added.map(d => d.source), removed: removed.map(d => d.source)});
      for (const d of wanted) {
        const at = d.at = senseAt(t, d.hand), b = d.gamepad.buttons, set = (i, value, touched = value > 0) => Object.assign(b[i], {pressed: value > 0.5, touched, value});
        d.velocity = entry.options.has('velocity');
        d.gamepad.timestamp = t; d.gamepad.axes = at.axes;
        set(0, at.trigger); set(1, at.squeeze); set(3, 0, true);
        set(4, at.lower ? 1 : 0, at.lowerTouch); set(5, at.upper ? 1 : 0, at.upperTouch);
        for (const [name, value] of [['select', at.trigger], ['squeeze', at.squeeze]]) {
          const down = value > 0.5, e = {inputSource: d.source};
          if (down && !d.down[name]) emit(session, name + 'start', frame, e);
          if (!down && d.down[name]) { emit(session, name, frame, e); emit(session, name + 'end', frame, e); }
          d.down[name] = down;
        }
      }
    }
    const raf = XRSession.prototype.requestAnimationFrame;
    XRSession.prototype.requestAnimationFrame = function (callback) {
      const session = this, state = sessions.get(this);
      if (!state) return raf.call(this, callback);
      return raf.call(this, function (time, frame) {
        try { step(session, state, frame); } catch (e) { fail(e); }
        return callback.call(this, time, frame);
      });
    };
    const sources = Object.getOwnPropertyDescriptor(XRSession.prototype, 'inputSources');
    Object.defineProperty(XRSession.prototype, 'inputSources', {...sources, get() {
      const inner = sources.get.call(this), state = sessions.get(this);
      return state && state.live.length ? [...inner, ...state.live.map(d => d.source)] : inner;
    }});
    const getPose = XRFrame.prototype.getPose;
    XRFrame.prototype.getPose = function (what, base) {
      const d = spaces.get(what), state = sessions.get(this.session);
      if (!d) return spaces.has(base) ? null : getPose.call(this, what, base);
      if (!state || !state.live.includes(d) || !d.at) return null;
      // The scripted pose is in `local`; the browser says where `local` is in the space that was asked for.
      const local = getPose.call(this, state.local, base);
      if (!local) return null;
      const p = turn(local.transform.orientation, d.at.position), o = local.transform.position, q = mul(local.transform.orientation, d.at.orientation);
      return own(g.XRPose, {transform: new XRRigidTransform({x: o.x + p.x, y: o.y + p.y, z: o.z + p.z, w: 1}, q), emulatedPosition: false,
        ...(d.velocity ? {linearVelocity: {x: 0, y: 0, z: 0, w: 0}, angularVelocity: d.at.spin} : {})});
    };
  }
  try { installXR(); } catch (e) { fail(e); }

  const api = g.__pacificPads = {log, devices: [...Object.keys(DEVICES), ...Object.keys(SENSE)], timelines: TIMELINES,
    mode(line) {
      mode = parse(line);
      log.mode = mode.length ? String(line).trim() : 'off';
      since = now(); lastMouse = null;
      try { refresh(); } catch (e) { fail(e); }
      return log.mode;
    },
    at(line, ms) {
      const entry = parse(line).find(e => e.d);
      return entry ? show(entry, ms) : null;
    }};
  const asked = g.__pacificPadMode ?? new URLSearchParams(g.location ? g.location.search : '').get('fake');
  if (asked) try { api.mode(asked); } catch (e) { fail(e); }
})();
