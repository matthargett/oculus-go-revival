// SPDX-License-Identifier: BSD-3-Clause
// TEST ONLY. A scripted virtual DualSense behind navigator.getGamepads(), for machines without a
// gamepad. Classic script; playcanvas-vat.js loads it for ?test=dualsense, or a test harness injects it.
// Variants, comma separated in ?vpad=:
//   desktop   Chromium desktop id and layout (18 buttons, touchpad click at 17) instead of Android's
//   edge      DualSense Edge (054c:0df2)
//   norumble  vibrationActuator is null, as on Android when the kernel driver has no force feedback
//   impulse   the actuator also lists "trigger-rumble" (no DualSense does; exercises that branch)
//   adaptive  the actuator lists "trigger-resistance". HYPOTHETICAL: no browser or spec defines such
//             an effect; it only exercises the page's capability detection and its effect calls
//   hid       navigator.hid is replaced by a fake that already holds a granted Bluetooth DualSense
//   extra     an unmapped pad sits at index 0 and the DualSense at index 1
//   noevents  no gamepadconnected / gamepaddisconnected events are fired
//   replug    the pad disconnects after 5 s and reconnects 2 s later
// ?vdelay=ms sets when the pad first appears (default 1500 ms after this script ran).
// The id strings follow Chromium's GamepadDataFetcher::UpdateGamepadStrings; the Android name is the
// InputDevice name of a Bluetooth DualSense under the hid-playstation driver.
(() => {
  'use strict';
  const query = new URLSearchParams(location.search);
  const flags = new Set((query.get('vpad') ?? '').split(',').filter(Boolean));
  const delay = Number(query.get('vdelay') ?? 1500);
  const product = flags.has('edge') ? '0df2' : '0ce6';
  const name = `${flags.has('desktop') ? 'Sony Interactive Entertainment ' : ''}DualSense ${flags.has('edge') ? 'Edge ' : ''}Wireless Controller`;
  const id = `${name} (STANDARD GAMEPAD Vendor: 054c Product: ${product})`;
  const buttonCount = flags.has('desktop') ? 18 : 17;
  const effects = flags.has('norumble') ? null : ['dual-rumble', ...(flags.has('impulse') ? ['trigger-rumble'] : []),
    ...(flags.has('adaptive') ? ['trigger-resistance'] : [])];
  const log = globalThis.__virtualDualSense = {id, flags: [...flags], connects: 0, disconnects: 0, polls: 0,
    effects: {}, resets: 0, rejected: 0, lastEffect: null, hid: {opens: 0, prompts: 0, reports: []}};

  const actuator = effects && {
    type: 'dual-rumble', effects: Object.freeze(effects),
    playEffect(type, params) {
      if (!['dual-rumble', 'trigger-rumble', 'trigger-resistance'].includes(type) || type === 'trigger-resistance' && !flags.has('adaptive')) {
        log.rejected++;                                     // an unknown enum value rejects with a TypeError
        return Promise.reject(new TypeError(`'${type}' is not a valid enum value of type GamepadHapticEffectType`));
      }
      if (!effects.includes(type)) return Promise.resolve('not-supported');
      log.effects[type] = (log.effects[type] ?? 0) + 1;
      log.lastEffect = {type, ...params};
      return Promise.resolve('complete');
    },
    reset() { log.resets++; return Promise.resolve('complete'); },
  };

  // Scripted input at `t` ms after the pad appeared: the left stick circles for 60% of every 4 s, R2
  // ramps to a full pull every 3 s, cross is pressed for 150 ms every 3 s, 1.7 s out of step with R2.
  function inputs(t) {
    const phase = t % 4000 / 4000, moving = phase < 0.6, angle = 2 * Math.PI * phase / 0.6;
    const pull = t % 3000;
    const r2 = pull < 600 ? pull / 600 : pull < 900 ? 1 : pull < 1200 ? (1200 - pull) / 300 : 0;
    return {stick: moving ? [0.7 * Math.cos(angle), 0.7 * Math.sin(angle)] : [0, 0], r2, cross: (t + 1300) % 3000 < 150};
  }
  const button = value => ({pressed: value > 0.5, touched: value > 0, value});
  let since = -1, connected = false;
  function snapshot(index) {
    const now = performance.now(), {stick, r2, cross} = inputs(now - since);
    const buttons = Array.from({length: buttonCount}, () => button(0));
    buttons[0] = button(cross ? 1 : 0);
    buttons[7] = button(r2);
    return {id, index, connected: true, mapping: 'standard', timestamp: now, axes: [stick[0], stick[1], 0, 0], buttons,
      vibrationActuator: actuator || null};
  }
  const other = Object.freeze({id: 'Unmapped test pad (Vendor: 1234 Product: 5678)', index: 0, connected: true, mapping: '',
    timestamp: 0, axes: [0, 0], buttons: [button(0), button(0)], vibrationActuator: null});
  const slot = flags.has('extra') ? 1 : 0;

  const real = navigator.getGamepads?.bind(navigator);
  Object.defineProperty(navigator, 'getGamepads', {configurable: true, value() {
    log.polls++;
    const list = [null, null, null, null];
    for (const pad of real?.() ?? []) if (pad && pad.index + 2 < list.length) list[pad.index + 2] = pad;
    if (flags.has('extra')) list[0] = other;
    if (connected) list[slot] = snapshot(slot);
    return list;
  }});
  function announce(type) {
    connected = type === 'gamepadconnected';
    if (connected) { since = performance.now(); log.connects++; } else log.disconnects++;
    if (flags.has('noevents')) return;
    const event = new Event(type);                          // GamepadEvent's constructor insists on a real Gamepad
    Object.defineProperty(event, 'gamepad', {value: connected ? snapshot(slot) : {id, index: slot, connected: false}});
    dispatchEvent(event);
  }
  setTimeout(announce, delay, 'gamepadconnected');
  if (flags.has('replug')) {
    setTimeout(announce, delay + 5000, 'gamepaddisconnected');
    setTimeout(announce, delay + 7000, 'gamepadconnected');
  }

  if (flags.has('hid')) {
    const device = {vendorId: 0x054c, productId: Number.parseInt(product, 16), productName: name, opened: false,
      collections: [{usagePage: 1, usage: 5, outputReports: [{reportId: 0x31}]}],
      async open() { device.opened = true; log.hid.opens++; },
      async close() { device.opened = false; },
      async sendReport(reportId, data) {
        if (log.hid.reports.length < 64) log.hid.reports.push([reportId, ...new Uint8Array(data.buffer ?? data)]);
      }};
    Object.defineProperty(navigator, 'hid', {configurable: true, value: {
      getDevices: async () => [device],
      requestDevice() { log.hid.prompts++; return Promise.reject(new DOMException('no chooser in a test', 'SecurityError')); },
      addEventListener() {}}});
  }
})();
