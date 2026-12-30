// SPDX-License-Identifier: BSD-3-Clause
// Controller shapes for pad-models.js, as tables of boxes, cylinders, spheres and rings with the control
// each part shows. Own work: the proportions are rough and generic, there is no vendor geometry and no
// logo, and a product name here only says what a shape stands for. No engine code: plain data, so the
// tables can be read and tested without a renderer.
//
// What the control indices were checked against:
//   Gamepad API "standard" mapping (buttons 0 to 16, axes 0 to 3): the table of the W3C Gamepad
//     specification's "Remapping" section, written here from knowledge of it; the text was not fetched for
//     this file. What Chromium adds past 16 is as this work's design records it from the Chromium pin
//     b8b3d567 (GamepadMappings.java:74-93; gamepad_standard_mappings_linux.cc:335-339, the touchpad click
//     of a Sony pad at 17 on desktop; Share of the Xbox Series pad over Bluetooth at 17). Not re-read here.
//   Steam Controller (2026): PREDICTED, no device or browser has confirmed it. Unmapped on Android (mapping
//     ""), in the order the lab's simulator gives its keys and axes: the 17 standard positions, two grip
//     buttons at 17 and 18, trigger mirrors at axes 4 and 5, the left pad at axes 6 and 7, the right at 8 and 9.
//   WebXR "xr-standard" mapping (buttons: 0 trigger, 1 squeeze, 2 touchpad, 3 thumbstick; axes: 0 and 1
//     touchpad, 2 and 3 thumbstick): the WebXR Gamepads Module, likewise from knowledge of it, and agreeing
//     with the two files below.
//   oculus-touch and generic-trigger-squeeze-thumbstick: @webxr-input-profiles/assets 1.0.20,
//     dist/profiles/oculus-touch/profile.json lines 12-14, 33-35, 54-58, 101-103, 122-124, 143-145 (trigger 0,
//     squeeze 1, thumbstick 3 with axes 2 and 3, the two face buttons 4 and 5, thumb rest 6), read for this
//     file. pad-models.js takes the layout from the staged profile.json itself; xrStandard() below is what
//     it falls back to.
//
// A shape is {family, name, parts[]}. A part is one primitive:
//   box: [width, height, depth]   cyl: [radius, height] (along y)   ball: [radius]   ring: [radius, tube] (in the xz plane)
//   at: [x, y, z] of its pivot, in metres; the pad lies flat, x to the right, y up, z towards the player
//   lift: how far the primitive sits above its pivot   turn: [x, y, z] rotation in radians   colour: 0xrrggbb
// and what drives it, at most one of:
//   button: i            sinks by its value and lights
//   trigger: i           swings about x by its value and lights
//   stick: [x, y], button: i    tilts with the two axes, sinks on its click
//   rocker: [up, down, left, right]   rocks towards the buttons that are pressed
//   surface: n, axes: [x, y]    a touch surface: a dot per contact of surface n, or one dot from the two axes

const SHELL = {ds4: 0x30343c, dualsense: 0xe6e8ec, xbox: 0x3a3f45, steam: 0x26282c, sense: 0xe6e8ec, touch: 0x4a4f57, generic: 0x6f7a86, unknown: 0x6f7a86};
const KEY = 0x9aa4b0, DARK = 0x17191c, FACE = [0x4a90d9, 0xd9534a, 0xd08ad0, 0x4ab58a];   // south, east, west, north
const TOP = 0.015;   // top face of a 30 mm body

// The parts every standard-mapping pad has, placed where this family has them.
function standard(o) {
  const half = o.width / 2, back = -o.depth / 2, parts = [
    {id: 'body', box: [o.width, 0.03, o.depth], at: [0, 0, 0], colour: o.shell},
    // Handles: towards the player and a little down.
    {id: 'handle-left', box: [0.034, 0.03, o.handle], at: [-half + 0.02, -0.008, o.depth / 2 + o.handle / 2 - 0.012], turn: [0.3, 0.18, 0], colour: o.shell},
    {id: 'handle-right', box: [0.034, 0.03, o.handle], at: [half - 0.02, -0.008, o.depth / 2 + o.handle / 2 - 0.012], turn: [0.3, -0.18, 0], colour: o.shell},
    {id: 'left-stick', cyl: [0.009, 0.012], at: [o.sticks[0][0], TOP, o.sticks[0][1]], lift: 0.006, colour: DARK, stick: [0, 1], button: 10},
    {id: 'right-stick', cyl: [0.009, 0.012], at: [o.sticks[1][0], TOP, o.sticks[1][1]], lift: 0.006, colour: DARK, stick: [2, 3], button: 11},
    {id: 'dpad-bar', box: [0.026, 0.004, 0.009], at: [o.dpad[0], TOP, o.dpad[1]], lift: 0.002, colour: DARK, rocker: [12, 13, 14, 15]},
    {id: 'dpad-post', box: [0.009, 0.004, 0.026], at: [o.dpad[0], TOP, o.dpad[1]], lift: 0.002, colour: DARK, rocker: [12, 13, 14, 15]},
    ...[[0, 0.011], [0.011, 0], [-0.011, 0], [0, -0.011]].map(([x, z], i) =>
      ({id: `face-${i}`, cyl: [0.0052, 0.004], at: [o.face[0] + x, TOP, o.face[1] + z], lift: 0.002, colour: FACE[i], button: i})),
    {id: 'left-shoulder', box: [0.03, 0.008, 0.012], at: [-half + 0.03, 0.009, back - 0.004], colour: KEY, button: 4},
    {id: 'right-shoulder', box: [0.03, 0.008, 0.012], at: [half - 0.03, 0.009, back - 0.004], colour: KEY, button: 5},
    {id: 'left-trigger', box: [0.026, 0.016, 0.012], at: [-half + 0.03, -0.006, back - 0.005], colour: KEY, trigger: 6},
    {id: 'right-trigger', box: [0.026, 0.016, 0.012], at: [half - 0.03, -0.006, back - 0.005], colour: KEY, trigger: 7},
    {id: 'centre-left', box: [0.006, 0.003, 0.01], at: [-o.centre, TOP, o.centreZ], lift: 0.0015, colour: KEY, button: 8},
    {id: 'centre-right', box: [0.006, 0.003, 0.01], at: [o.centre, TOP, o.centreZ], lift: 0.0015, colour: KEY, button: 9},
    {id: 'system', cyl: [0.006, 0.003], at: [0, TOP, o.system], lift: 0.0015, colour: KEY, button: 16},
  ];
  return {family: o.family, name: o.name, parts: [...parts, ...o.more]};
}

const SHAPES = {
  // Sticks level with each other below the centre, a touch surface between d-pad and face buttons, a light at the back.
  ds4: () => standard({family: 'ds4', name: 'DualShock 4', shell: SHELL.ds4, width: 0.155, depth: 0.056, handle: 0.07,
    sticks: [[-0.027, 0.02], [0.027, 0.02]], dpad: [-0.055, -0.004], face: [0.055, -0.004], centre: 0.033, centreZ: -0.02, system: 0.022, more: [
      {id: 'touch', box: [0.052, 0.003, 0.028], at: [0, TOP, -0.012], lift: 0.0015, colour: DARK, surface: 0, button: 17},
      {id: 'light', box: [0.05, 0.008, 0.003], at: [0, 0.004, -0.0295], colour: 0x3355ff, glow: 0.8}]}),
  // The same layout in a longer, two-coloured shell, with a larger surface.
  dualsense: () => standard({family: 'dualsense', name: 'DualSense', shell: SHELL.dualsense, width: 0.16, depth: 0.06, handle: 0.085,
    sticks: [[-0.028, 0.022], [0.028, 0.022]], dpad: [-0.056, -0.004], face: [0.056, -0.004], centre: 0.037, centreZ: -0.022, system: 0.024, more: [
      {id: 'middle', box: [0.07, 0.031, 0.05], at: [0, 0, 0.006], colour: DARK},
      {id: 'touch', box: [0.06, 0.003, 0.03], at: [0, TOP, -0.012], lift: 0.0017, colour: 0xc9ccd2, surface: 0, button: 17}]}),
  // Sticks offset: the left one where the others have the d-pad. No touch surface; a third centre button at 17.
  xbox: () => standard({family: 'xbox', name: 'Xbox', shell: SHELL.xbox, width: 0.153, depth: 0.062, handle: 0.065,
    sticks: [[-0.052, -0.008], [0.026, 0.02]], dpad: [-0.026, 0.02], face: [0.052, -0.008], centre: 0.014, centreZ: -0.008, system: -0.022, more: [
      {id: 'share', box: [0.008, 0.003, 0.005], at: [0, TOP, 0.002], lift: 0.0015, colour: KEY, button: 17}]}),
  // Wide and flat: sticks side by side in the middle, a square pad under each, two grip buttons underneath.
  steam: () => standard({family: 'steam', name: 'Steam Controller (2026)', shell: SHELL.steam, width: 0.2, depth: 0.075, handle: 0.06,
    sticks: [[-0.04, -0.012], [0.04, -0.012]], dpad: [-0.075, -0.012], face: [0.075, -0.012], centre: 0.012, centreZ: -0.024, system: -0.006, more: [
      {id: 'left-pad', box: [0.03, 0.003, 0.03], at: [-0.04, TOP, 0.02], lift: 0.0015, colour: 0x3a3d42, surface: 0, axes: [6, 7]},
      {id: 'right-pad', box: [0.03, 0.003, 0.03], at: [0.04, TOP, 0.02], lift: 0.0015, colour: 0x3a3d42, surface: 1, axes: [8, 9]},
      {id: 'left-grip', box: [0.014, 0.006, 0.036], at: [-0.07, -0.018, 0.04], colour: KEY, button: 17},
      {id: 'right-grip', box: [0.014, 0.006, 0.036], at: [0.07, -0.018, 0.04], colour: KEY, button: 18}]}),
};

// A pad nothing above knows: a slab with a stick per pair of axes and a stud per button, in rows of eight.
function unknown(buttons, axes, name = 'unknown pad', shell = SHELL.unknown) {
  const pairs = Math.min(4, Math.floor(axes / 2)), count = Math.min(32, buttons), rows = Math.ceil(count / 8);
  const depth = 0.03 + 0.014 * rows + (pairs ? 0.03 : 0), parts = [{id: 'body', box: [0.15, 0.03, depth], at: [0, 0, 0], colour: shell}];
  for (let i = 0; i < pairs; i++)
    parts.push({id: `axes-${2 * i}`, cyl: [0.009, 0.012], at: [(i - (pairs - 1) / 2) * 0.034, TOP, depth / 2 - 0.02], lift: 0.006, colour: DARK, stick: [2 * i, 2 * i + 1]});
  for (let i = 0; i < count; i++)
    parts.push({id: `button-${i}`, cyl: [0.0052, 0.004], at: [(i % 8 - 3.5) * 0.016, TOP, -depth / 2 + 0.014 + 0.014 * Math.floor(i / 8)], lift: 0.002, colour: KEY, button: i});
  return {family: 'unknown', name, parts};
}

// A Sense seen as a plain game pad. No source read for this work has its report layout and no browser lists
// its ids, so there is no mapping to place controls by: they are the studs and sticks of the unknown pad, by
// index. What makes it a Sense is the hoop the controller has around the hand. Here it goes round the whole
// slab, so that it covers no stud: low on the outer side (the left of the left controller, the right of the
// right one), rising over the inner edge.
function sense(buttons, axes, hand) {
  const side = hand === 'left' ? -1 : 1, lean = 0.45, radius = 0.12, slab = unknown(buttons, axes, `PS VR2 Sense ${hand} (as a game pad)`, SHELL.sense);
  return {family: 'sense', name: slab.name, parts: [...slab.parts,
    {id: 'hoop', ring: [radius, 0.006], at: [side * 0.02, 0, 0], turn: [0, 0, -side * lean], colour: SHELL.sense},
    {id: 'hoop-band', box: [0.012, 0.014, 0.03], at: [side * (0.02 + radius * Math.cos(lean)), -radius * Math.sin(lean), 0], turn: [0, 0, -side * lean], colour: DARK}]};
}

// ----- held controllers: XRInputSource -----
// The grip space: -z points away from the palm along the handle's top, the handle runs down and back.
// `layout` is a list of {type, button, x, y}: from the registry's profile.json, or xrStandard() below.
const HELD = {
  // A handle with a tracking ring over the thumb plate.
  touch: {name: 'Touch-like controller', shell: SHELL.touch, more: mirror => [
    {id: 'ring', ring: [0.045, 0.006], at: [mirror * 0.012, 0.03, -0.03], turn: [0.5, 0, 0], colour: SHELL.touch}]},
  // A handle inside a large upright ring, the shape the Sense has.
  sense: {name: 'PS VR2 Sense', shell: SHELL.sense, more: mirror => [
    {id: 'ring', ring: [0.07, 0.007], at: [mirror * 0.006, -0.01, 0.01], turn: [0, 0, Math.PI / 2], colour: SHELL.sense},
    {id: 'band', box: [0.012, 0.012, 0.03], at: [0, 0.058, 0.01], colour: DARK}]},
  generic: {name: 'generic controller', shell: SHELL.generic, more: () => []},
};

export function held(family, layout, handedness) {
  const h = HELD[family] ?? HELD.generic, mirror = handedness === 'left' ? 1 : -1;   // the thumb plate leans inwards
  const parts = [
    {id: 'handle', cyl: [0.017, 0.11], at: [0, -0.035, 0.03], turn: [-0.5, 0, 0], colour: h.shell},
    {id: 'plate', cyl: [0.022, 0.008], at: [0, 0.012, -0.012], colour: h.shell},
    ...h.more(mirror)];
  let studs = 0;
  for (const c of layout) {
    if (c.type === 'trigger') parts.push({id: 'trigger', box: [0.014, 0.02, 0.012], at: [0, -0.004, -0.036], colour: KEY, trigger: c.button});
    else if (c.type === 'squeeze') parts.push({id: 'squeeze', box: [0.006, 0.03, 0.014], at: [-mirror * 0.019, -0.03, 0.012], turn: [-0.5, 0, 0], colour: KEY, button: c.button});
    else if (c.type === 'thumbstick') parts.push({id: 'thumbstick', cyl: [0.007, 0.01], at: [mirror * 0.006, 0.016, -0.016], lift: 0.005, colour: DARK, stick: [c.x, c.y], button: c.button});
    else if (c.type === 'touchpad') parts.push({id: 'touchpad', cyl: [0.016, 0.003], at: [0, 0.016, -0.012], lift: 0.0015, colour: DARK, surface: 0, axes: [c.x, c.y], button: c.button});
    else {
      // Face buttons and a thumb rest: studs in an arc on the plate, in the order the layout lists them.
      const a = 0.9 + 0.8 * studs++;
      parts.push({id: c.id ?? `button-${c.button}`, cyl: [0.0045, 0.004], at: [-mirror * 0.014 * Math.sin(a), 0.016, -0.012 + 0.014 * Math.cos(a)], lift: 0.002, colour: FACE[studs % 4], button: c.button});
    }
  }
  return {family, name: h.name, parts};
}

// The xr-standard positions, for as many buttons and axes as the gamepad has.
export function xrStandard(buttons, axes) {
  const layout = [];
  if (buttons > 0) layout.push({type: 'trigger', button: 0});
  if (buttons > 1) layout.push({type: 'squeeze', button: 1});
  if (buttons > 2 && axes >= 2) layout.push({type: 'touchpad', button: 2, x: 0, y: 1});
  if (buttons > 3 && axes >= 4) layout.push({type: 'thumbstick', button: 3, x: 2, y: 3});
  for (let i = 4; i < Math.min(buttons, 12); i++) layout.push({type: 'button', button: i});
  return layout;
}

// The layout of one hand from a registry profile.json; null when the profile has none for it.
export function registryLayout(profile, handedness) {
  const components = profile?.layouts?.[handedness]?.components ?? profile?.layouts?.['left-right-none']?.components ??
    profile?.layouts?.['left-right']?.components;
  if (!components) return null;
  return Object.entries(components).map(([id, c]) => ({id, type: c.type, button: c.gamepadIndices?.button, x: c.gamepadIndices?.xAxis, y: c.gamepadIndices?.yAxis}))
    .filter(c => Number.isInteger(c.button));
}

// ----- which shape -----
// Vendor and product of a Gamepad.id, as four lower-case hex digits each: Chromium's "(... Vendor: 054c
// Product: 05c4)" and Firefox's "054c-05c4-name". Null for an id that carries neither.
export function ids(id) {
  const m = /Vendor: ([0-9a-f]{4}) Product: ([0-9a-f]{4})/i.exec(id) ?? /^([0-9a-f]{4})-([0-9a-f]{4})-/i.exec(id);
  return m ? {vendor: m[1].toLowerCase(), product: m[2].toLowerCase()} : {vendor: null, product: null};
}
const PRODUCTS = {
  '054c': {'05c4': 'ds4', '09cc': 'ds4', '0ba0': 'ds4', '0ce6': 'dualsense', '0df2': 'dualsense', '0e45': 'sense', '0e46': 'sense'},
  '28de': {'1302': 'steam', '1303': 'steam', '1304': 'steam', '1305': 'steam'},
};
// ds4, dualsense, xbox, steam, sense or unknown. Every Microsoft pad is an Xbox shape: they differ in one button.
export function padFamily(id) {
  const {vendor, product} = ids(id);
  return vendor === '045e' ? 'xbox' : PRODUCTS[vendor]?.[product] ?? 'unknown';
}
export function padShape(pad) {
  const family = padFamily(pad.id);
  if (family in SHAPES) return SHAPES[family]();
  // 054c:0e45 is the left controller, 0e46 the right.
  if (family === 'sense') return sense(pad.buttons.length, pad.axes.length, ids(pad.id).product === '0e45' ? 'left' : 'right');
  return unknown(pad.buttons.length, pad.axes.length);
}
// hand, sense, touch or generic, from what the source says of itself. A Sense that a runtime presents as an
// Oculus Touch says "oculus-touch" and is drawn as one: the page cannot know better.
export function sourceFamily(source) {
  if (source.hand) return 'hand';
  const profiles = Array.from(source.profiles ?? []);
  if (profiles.some(p => /sense|psvr/.test(p))) return 'sense';
  if (profiles.some(p => /touch(?!pad)/.test(p))) return 'touch';
  return 'generic';
}
export const families = {pads: [...Object.keys(SHAPES), 'sense', 'unknown'], sources: ['touch', 'sense', 'hand', 'generic']};

// ----- the same pads as input profiles: profiles-own, drawn by pad-models.js with ?models=profiles -----
// The profile ids of a game pad, most specific first, as an XR input source would list them. They are this
// work's draft (profiles-own/README.md): no browser reports a game pad as an input source, so the page makes
// the list from the pad's id. Empty for a pad whose button order is not known: any mapping but "standard",
// except the Steam Controller in the order the lab's simulator gives it (see the head of this file).
const steamLab = pad => pad.mapping === '' && pad.buttons.length === 19 && pad.axes.length === 10;
export function padProfiles(pad) {
  const family = padFamily(pad.id);
  if (family === 'steam') return pad.mapping === 'standard' || steamLab(pad) ? ['valve-steam-controller-2026', 'generic-gamepad'] : [];
  if (pad.mapping !== 'standard') return [];
  if (family === 'ds4') return ['sony-dualshock-4', 'generic-gamepad'];
  // 054c:0df2 is the DualSense Edge: a profile of its own that has no model and falls back to the DualSense.
  if (family === 'dualsense') return [...(ids(pad.id).product === '0df2' ? ['sony-dualsense-edge'] : []), 'sony-dualsense', 'generic-gamepad'];
  if (family === 'xbox') return ['microsoft-xbox', 'generic-gamepad'];
  return family === 'unknown' ? ['generic-gamepad'] : [];
}
// A pad as the layout of its profile has it: {mapping, buttons, axes}, read by the motion-controllers library
// in place of the Gamepad. The 17 standard buttons and 4 axes pass through. What the profiles add past them
// and a browser does not report there is filled in:
//   sony-dualshock-4, sony-dualsense   button 17 is the touchpad (its click, where the browser has it there);
//       axes 4 and 5 are the first contact of `touches`, and the button reads touched while there is one
//   valve-steam-controller-2026        the order of Chromium's desktop mapping: 17 quick access, 18 and 19 the
//       two pads, 20 to 23 the grips; axes 4 and 5 the left pad, 6 and 7 the right. From the lab's unmapped
//       order: grips 17 and 18 go to 20 and 21, axes 6 to 9 go to 4 to 7; from a mapped pad: `touches` by
//       surfaceId 0 and 1
// A touch position is -1 to 1 with y towards the player, as `touches` has it.
const REST = Object.freeze({pressed: false, touched: false, value: 0});
export function profileView(pad, touches) {
  const family = padFamily(pad.id), buttons = Array.from(pad.buttons), axes = Array.from(pad.axes).slice(0, 4);
  while (axes.length < 4) axes.push(0);
  const contact = surface => Array.from(touches ?? []).find(t => (t.surfaceId ?? 0) === surface)?.position ?? null;
  // The touch surface at `button` with its position at axes `x` and `x + 1`.
  const surface = (button, x, at) => {
    while (buttons.length <= button) buttons.push(REST);
    const b = buttons[button];
    buttons[button] = {pressed: b.pressed === true, touched: b.touched === true || !!at, value: b.value ?? 0};
    axes[x] = at?.[0] ?? 0;
    axes[x + 1] = at?.[1] ?? 0;
  };
  if (family === 'ds4' || family === 'dualsense') surface(17, 4, contact(0));
  else if (family === 'steam') {
    const lab = steamLab(pad), pair = i => pad.axes[i] || pad.axes[i + 1] ? [pad.axes[i], pad.axes[i + 1]] : null;
    if (lab) buttons.splice(17, 2, REST, REST, REST, pad.buttons[17], pad.buttons[18]);
    surface(18, 4, contact(0) ?? (lab ? pair(6) : null));
    surface(19, 6, contact(1) ?? (lab ? pair(8) : null));
  }
  return {mapping: 'standard', buttons, axes};
}
