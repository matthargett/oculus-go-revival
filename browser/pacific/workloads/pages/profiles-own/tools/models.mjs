// SPDX-License-Identifier: MIT
// The models of this directory, written from the tables below as binary glTF: one file per layout of each
// asset profile, packages/assets/profiles/<id>/<handedness>.glb.
//
//   node tools/models.mjs            write the files
//   node tools/models.mjs --check    compare with the files that are there; exit 1 on any difference
//
// Both need the upstream build code, which is fetched, not kept here (upstream.mjs). Without it they stop
// with one line that names the command that fetches it, and exit 2.
//
// Own work. Every shape is a box, a disc, a rod, a ring or an extruded outline whose sizes are written in this
// file by eye: rough stand-ins for the devices, good enough to tell them apart and to see each control move.
// No vendor drawing, scan, mesh, texture or measurement was used, there is no logo and no symbol on a button,
// and a product name here only says which device a shape stands for.
//
// The node names are not chosen here. Each model is rigged from the profile the upstream build makes for it
// (build.mjs: registry profile plus asset profile, merged by the upstream code): for every visual response of
// every component that profile names a value node and, for a transform, a min and a max node, and this file
// creates exactly those, nested the way the upstream tutorial nests them (packages/assets/tutorial/README.md at
// the pinned commit):
//
//   <component root>
//     <root>_pressed_min   <root>_pressed_max   <root>_pressed_value
//       thumbstick: <root>_xaxis_pressed_{min,max,value} > <root>_yaxis_pressed_{min,max,value} > mesh
//       touchpad:   the same two (without a tilt) > mesh and <root>_xaxis_touched_{min,max,value} >
//                   <root>_yaxis_touched_{min,max,value} > <root>_axes_touched_value (the touch point: no mesh)
//       button, trigger, squeeze: mesh
//
// A value node rests where its min node is (a button) or halfway between min and max (an axis), so a model
// that nothing animates shows the controls at rest. A profile with a response this file does not know stops
// the generator.
//
// Frames. A game pad lies flat: x to the right, y up, z towards the player, the triggers on the far side
// (-z), in metres, its middle at the origin. A held controller is in the grip space of WebXR: the handle
// along z, its head with the thumb controls at the far end (-z), the thumb on top (+y).
import fs from 'node:fs';
import path from 'node:path';
import {extrude, lathe, merge, move, outlines, profiles, readGlb, torus, writeGlb} from './glb.mjs';
import {assetProfiles, builtProfile, root} from './build.mjs';
import {orExplain} from './upstream.mjs';

export const GENERATOR = 'pacific profiles-own tools/models.mjs, version 1';
const TOP = 0.015;            // the top face of a 30 mm game pad body
const HALF = Math.PI / 2;

// ----- parts every device uses -----
const disc = (radius, height, round = 0.0008, segments = 12) => lathe(profiles.puck(radius, height, round, 2), segments);
const block = (width, height, depth, corner = 0.0015, bevel = 0.0008) => extrude(outlines.box(width, depth, corner, 2), height, {bevel});
const rod = (radius, length, segments = 12) => lathe(profiles.capsule(radius, length, 3), segments);
// A thumbstick: a stem from its pivot and a cap on it.
const stick = (cap, stem, tall) => merge([move(disc(stem, tall, 0, 10), {at: [0, tall / 2, 0]}), move(disc(cap, 0.004, 0.0015, 14), {at: [0, tall + 0.001, 0]})]);

// What a component looks like and how it moves. `mesh` sits in the component's frame; `press` is the pressed
// end of its travel ({at, turn}); `tilt` the angle of a thumbstick at full deflection; `span` the width and
// depth a touch point covers and `top` its height.
const button = (at, mesh, material, depth, more = {}) => ({at, mesh, material, press: {at: [0, -depth, 0]}, ...more});

// ----- game pads -----
// o: {shell, key, dark, outline, corner, handle: [length, radius], sticks, dpad, face, faces, centre, centreZ, system, more(parts), solid(meshes)}
function pad(o) {
  const half = Math.max(...o.outline.map(q => q[0])), far = Math.min(...o.outline.map(q => q[1])), near = Math.max(...o.outline.map(q => q[1]));
  const [length, radius] = o.handle, straight = length - 2 * radius;
  const shell = [extrude(outlines.round(o.outline, o.corner, 4), 2 * TOP, {bevel: 0.004})];
  // Handles: from the near corners towards the player, a little down and a little apart.
  for (const side of [-1, 1]) shell.push(move(rod(radius, straight), {turn: [HALF + 0.3, side * 0.18, 0], at: [side * (half - radius - 0.001), -0.007, near + length / 2 - radius - 0.008]}));
  const dark = [], parts = {}, arm = block(0.008, 0.004, 0.0085, 0.001, 0.0006);
  // A low collar round each stick, and the middle of the d-pad, which does not move.
  for (const [x, z] of o.sticks) dark.push(move(disc(0.0115, 0.0016, 0.0006, 14), {at: [x, TOP + 0.0004, z]}));
  dark.push(move(disc(0.0042, 0.0034, 0.0006, 10), {at: [o.dpad[0], TOP + 0.0012, o.dpad[1]]}));
  const cap = stick(0.0085, 0.0042, 0.011);
  parts['standard-left-thumbstick'] = {at: [o.sticks[0][0], TOP - 0.003, o.sticks[0][1]], mesh: cap, material: 'dark', press: {at: [0, -0.0015, 0]}, tilt: 0.38};
  parts['standard-right-thumbstick'] = {at: [o.sticks[1][0], TOP - 0.003, o.sticks[1][1]], mesh: cap, material: 'dark', press: {at: [0, -0.0015, 0]}, tilt: 0.38};
  // The four arms of the d-pad are one mesh, turned about y. Each sinks and leans outwards.
  for (const [name, quarter] of [['up', 0], ['right', -1], ['down', 2], ['left', 1]])
    parts[`standard-dpad-${name}`] = {at: [o.dpad[0] - 0.0084 * Math.sin(quarter * HALF), TOP, o.dpad[1] - 0.0084 * Math.cos(quarter * HALF)], turn: [0, quarter * HALF, 0],
      mesh: move(arm, {at: [0, 0.0012, 0]}), material: 'dark', press: {at: [0, -0.0011, 0], turn: [-0.14, 0, 0]}};
  // Right cluster: bottom towards the player, top away.
  const stud = move(disc(0.0052, 0.004, 0.001), {at: [0, 0.0016, 0]});
  for (const [k, [name, x, z]] of [['bottom', 0, 0.011], ['right', 0.011, 0], ['left', -0.011, 0], ['top', 0, -0.011]].entries())
    parts[`standard-face-${name}`] = button([o.face[0] + x, TOP, o.face[1] + z], stud, o.faces[k], 0.0016);
  const bumper = block(0.034, 0.009, 0.012, 0.003, 0.002), trigger = move(block(0.027, 0.017, 0.013, 0.003, 0.003), {at: [0, -0.0095, -0.004]});
  for (const [name, side] of [['left', -1], ['right', 1]]) {
    const x = side * (half - 0.032);
    parts[`standard-${name}-shoulder`] = {at: [x, 0.0085, far - 0.0015], mesh: bumper, material: 'key', press: {at: [0, -0.001, 0.0018]}};
    // Hinged along its top edge; the lower end swings towards the body.
    parts[`standard-${name}-trigger`] = {at: [x, 0.0035, far - 0.001], mesh: trigger, material: 'key', press: {turn: [-0.36, 0, 0]}};
    parts[`standard-center-${name}`] = button([side * o.centre, TOP, o.centreZ], move(block(0.005, 0.003, 0.0095, 0.0012, 0.0005), {at: [0, 0.001, 0]}), 'key', 0.001);
  }
  parts['standard-center'] = button([0, TOP, o.system], move(disc(0.0058, 0.003, 0.0008), {at: [0, 0.001, 0]}), 'key', 0.001);
  o.more?.(parts);
  const solid = [{name: 'shell', mesh: merge(shell), material: 'shell'}, {name: 'fixed_dark', mesh: merge(dark), material: 'dark'}, ...(o.solid?.() ?? [])];
  return {materials: {shell: {colour: o.shell}, key: {colour: o.key ?? 0x9aa4b0}, dark: {colour: o.dark ?? 0x17191c},
    blue: {colour: 0x4a90d9}, red: {colour: 0xd9534a}, pink: {colour: 0xd08ad0}, green: {colour: 0x4ab58a}, yellow: {colour: 0xd9b84a}, ...o.materials}, solid, parts};
}
// A touch surface that also clicks: `size` is [width, depth], the touch point runs over it less a margin.
const surface = (at, size, material, corner = 0.004) => ({at, mesh: move(block(size[0], 0.003, size[1], corner, 0.0007), {at: [0, 0.0012, 0]}), material,
  press: {at: [0, -0.0011, 0]}, span: [size[0] - 0.006, size[1] - 0.006], top: 0.0032});
const COLOURS = ['blue', 'red', 'pink', 'green'], PLAIN = ['key', 'key', 'key', 'key'];

const PADS = {
  // A plain pad: sticks low and level, nothing but the seventeen standard controls.
  'generic-gamepad': () => pad({shell: 0x6f7a86, outline: [[-0.075, -0.03], [0.075, -0.03], [0.075, 0.03], [-0.075, 0.03]], corner: 0.02, handle: [0.066, 0.018],
    sticks: [[-0.027, 0.014], [0.027, 0.014]], dpad: [-0.05, -0.008], face: [0.05, -0.008], faces: PLAIN, centre: 0.012, centreZ: -0.012, system: -0.012}),
  // Sticks level with each other near the player, a touch surface between d-pad and buttons, a light on the far side.
  'sony-dualshock-4': () => pad({shell: 0x30343c, outline: [[-0.0775, -0.028], [0.0775, -0.028], [0.0775, 0.019], [0.052, 0.028], [-0.052, 0.028], [-0.0775, 0.019]], corner: 0.011,
    handle: [0.07, 0.0185], sticks: [[-0.027, 0.02], [0.027, 0.02]], dpad: [-0.055, -0.004], face: [0.055, -0.004], faces: COLOURS, centre: 0.033, centreZ: -0.02, system: 0.021,
    materials: {light: {colour: 0x3355ff, glow: 0x3355ff}},
    more: parts => { parts.touchpad = surface([0, TOP, -0.012], [0.052, 0.028], 'dark'); },
    solid: () => [{name: 'light', mesh: move(block(0.05, 0.008, 0.003, 0.001, 0.0005), {at: [0, 0.004, -0.0285]}), material: 'light'}]}),
  // The same layout in a longer, two-coloured shell, with a larger surface.
  'sony-dualsense': () => pad({shell: 0xe6e8ec, outline: [[-0.08, -0.03], [0.08, -0.03], [0.08, 0.021], [0.05, 0.03], [-0.05, 0.03], [-0.08, 0.021]], corner: 0.014,
    handle: [0.085, 0.019], sticks: [[-0.028, 0.022], [0.028, 0.022]], dpad: [-0.056, -0.004], face: [0.056, -0.004], faces: PLAIN, centre: 0.037, centreZ: -0.022, system: 0.0235,
    materials: {pale: {colour: 0xc9ccd2}},
    more: parts => { parts.touchpad = surface([0, TOP + 0.0005, -0.012], [0.06, 0.03], 'pale', 0.006); },
    solid: () => [{name: 'middle', mesh: move(extrude(outlines.round([[-0.036, -0.031], [0.036, -0.031], [0.03, 0.031], [-0.03, 0.031]], 0.006, 3), 0.031, {bevel: 0.003}), {at: [0, 0, 0.0005]}), material: 'dark'}]}),
  // Sticks offset: the left one where the others have the d-pad. No touch surface; one more button in the middle.
  'microsoft-xbox': () => pad({shell: 0x3a3f45, outline: [[-0.06, -0.031], [0.06, -0.031], [0.0765, -0.014], [0.0765, 0.02], [0.046, 0.031], [-0.046, 0.031], [-0.0765, 0.02], [-0.0765, -0.014]], corner: 0.011,
    handle: [0.066, 0.019], sticks: [[-0.052, -0.008], [0.026, 0.02]], dpad: [-0.026, 0.02], face: [0.052, -0.008], faces: ['green', 'red', 'blue', 'yellow'], centre: 0.014, centreZ: -0.008, system: -0.022,
    more: parts => { parts['share-button'] = button([0, TOP, 0.002], move(block(0.008, 0.003, 0.005, 0.0012, 0.0005), {at: [0, 0.001, 0]}), 'key', 0.001); }}),
  // Wide and flat: sticks side by side in the middle, a square surface under each, four grip buttons underneath.
  'valve-steam-controller-2026': () => pad({shell: 0x26282c, key: 0x7d8691, outline: [[-0.1, -0.0375], [0.1, -0.0375], [0.1, 0.0375], [-0.1, 0.0375]], corner: 0.019, handle: [0.06, 0.019],
    sticks: [[-0.04, -0.012], [0.04, -0.012]], dpad: [-0.075, -0.012], face: [0.075, -0.012], faces: PLAIN, centre: 0.012, centreZ: -0.024, system: -0.008,
    materials: {pale: {colour: 0x3a3d42}},
    more: parts => {
      parts['quick-access'] = button([0, TOP, 0.008], move(block(0.008, 0.003, 0.005, 0.0012, 0.0005), {at: [0, 0.001, 0]}), 'key', 0.001);
      parts['left-touchpad'] = surface([-0.04, TOP, 0.02], [0.03, 0.03], 'pale');
      parts['right-touchpad'] = surface([0.04, TOP, 0.02], [0.03, 0.03], 'pale');
      // Under the handles, two a side; pressed upwards into the body.
      const grip = block(0.014, 0.005, 0.02, 0.003, 0.001);
      for (const [name, side] of [['left', -1], ['right', 1]]) {
        parts[`${name}-grip`] = {at: [side * 0.076, -0.0205, 0.024], turn: [0.3, 0, 0], mesh: grip, material: 'key', press: {at: [0, 0.0012, 0]}};
        parts[`${name}-grip-lower`] = {at: [side * 0.08, -0.0305, 0.05], turn: [0.3, 0, 0], mesh: grip, material: 'key', press: {at: [0, 0.0012, 0]}};
      }
    }}),
};

// ----- PS VR2 Sense: one hand; the other is the same table with x turned round -----
function sense(hand) {
  const m = hand === 'left' ? 1 : -1, lean = 0.3;      // the thumb plate leans inwards: +x on the left controller
  const shell = [
    // The handle runs from the head down and towards the wrist.
    move(rod(0.0165, 0.07), {turn: [HALF + lean, 0, 0], at: [0, -0.012, 0.02]}),
    // The hoop: round the back of the hand, from the head to the end of the handle.
    move(torus(0.062, 0.006, 28, 8), {turn: [lean, 0, m * 0.12], at: [-m * 0.036, -0.01, 0.014]}),
  ];
  // The head carries the thumb controls. Its frame: y out of the plate, tipped towards the user.
  const head = {name: 'head', at: [m * 0.004, 0.012, -0.03], turn: [0.35, 0, 0]};
  const plate = move(disc(0.022, 0.016, 0.004, 16), {at: [0, -0.008, 0]}), stud = move(disc(0.0042, 0.0035, 0.0008, 10), {at: [0, 0.0012, 0]});
  const lower = hand === 'left' ? 'square-button' : 'cross-button', upper = hand === 'left' ? 'triangle-button' : 'circle-button';
  const parts = {
    'xr-standard-thumbstick': {parent: 'head', at: [m * 0.008, -0.003, 0.003], mesh: stick(0.007, 0.0036, 0.01), material: 'dark', press: {at: [0, -0.0013, 0]}, tilt: 0.38},
    [lower]: {parent: 'head', ...button([-m * 0.009, 0, 0.009], stud, 'key', 0.0012)},
    [upper]: {parent: 'head', ...button([-m * 0.008, 0, -0.009], stud, 'key', 0.0012)},
    // Under the head, for the first finger; hinged at its top.
    'xr-standard-trigger': {at: [m * 0.003, 0.001, -0.047], mesh: move(block(0.014, 0.022, 0.012, 0.003, 0.003), {at: [0, -0.012, -0.001]}), material: 'dark', press: {turn: [-0.32, 0, 0]}},
    // Along the handle on the fingers' side; pressed towards the handle.
    'xr-standard-squeeze': {at: [-m * 0.0145, -0.016, 0.014], turn: [lean, 0, 0], mesh: block(0.008, 0.012, 0.03, 0.003, 0.002), material: 'dark', press: {at: [m * 0.002, 0, 0]}},
  };
  // The two buttons the profile keeps from a page (reserved) have no component and do not move.
  const fixed = merge([move(disc(0.003, 0.003, 0.0006, 8), {at: [m * 0.013, 0.0008, -0.013]}), move(disc(0.0036, 0.003, 0.0006, 8), {at: [0, 0.0008, 0.0165]})]);
  return {materials: {shell: {colour: 0xe6e8ec}, key: {colour: 0xb9c0c9}, dark: {colour: 0x17191c}},
    solid: [{name: 'shell', mesh: merge(shell), material: 'shell'}, {...head, children: [{name: 'plate', mesh: plate, material: 'shell'}, {name: 'fixed_buttons', mesh: fixed, material: 'key'}]}], parts};
}

const DEVICES = {...Object.fromEntries(Object.entries(PADS).map(([id, make]) => [id, {none: make}])),
  'sony-psvr2-sense': {left: () => sense('left'), right: () => sense('right')}};

// ----- the rig: the nodes a built profile names, around the parts of a table -----
function component(id, c, part) {
  if (!part) throw Error(`${id}: the table has no part for this component`);
  const base = c.rootNodeName, responses = c.visualResponses, known = ['pressed', 'xaxis_pressed', 'yaxis_pressed', 'xaxis_touched', 'yaxis_touched', 'axes_touched'];
  for (const name of Object.keys(responses)) if (!known.some(k => name === `${base}_${k}`)) throw Error(`${id}: no rig for the visual response ${name}`);
  const has = k => `${base}_${k}` in responses;
  // The three nodes of one transform response; `inside` hangs from the value node.
  const three = (k, min, max, inside) => {
    const r = responses[`${base}_${k}`];
    if (r.valueNodeProperty !== 'transform') throw Error(`${id}: ${k} is not a transform`);
    return [{name: r.minNodeName, ...min}, {name: r.maxNodeName, ...max}, {name: r.valueNodeName, children: inside}];
  };
  let inside = [{name: `${base}_mesh`, mesh: part.mesh, material: part.material}];
  if (has('axes_touched')) {
    if (!part.span || !has('xaxis_touched') || !has('yaxis_touched')) throw Error(`${id}: a touch point needs a span and both touched axes`);
    const point = responses[`${base}_axes_touched`];
    if (point.valueNodeProperty !== 'visibility' || point.valueNodeName !== c.touchPointNodeName) throw Error(`${id}: the touch point is not the node the profile shows and hides`);
    const [w, d] = part.span;
    // x from the left edge to the right, y from the far edge to the near one.
    const y = three('yaxis_touched', {at: [0, 0, -d / 2]}, {at: [0, 0, d / 2]}, [{name: point.valueNodeName, at: [0, part.top, 0]}]);
    inside.push(...three('xaxis_touched', {at: [-w / 2, 0, 0]}, {at: [w / 2, 0, 0]}, y));
  }
  const a = part.tilt ?? 0;
  // Pushed away (y axis -1) the top goes to -z; pushed left (x axis -1) it goes to -x.
  if (has('yaxis_pressed')) inside = three('yaxis_pressed', {turn: [-a, 0, 0]}, {turn: [a, 0, 0]}, inside);
  if (has('xaxis_pressed')) inside = three('xaxis_pressed', {turn: [0, 0, a]}, {turn: [0, 0, -a]}, inside);
  if (!has('pressed')) throw Error(`${id}: no pressed response`);
  return {name: base, at: part.at, turn: part.turn, children: three('pressed', {}, part.press, inside)};
}

// One model: the bytes of packages/assets/profiles/<id>/<hand>.glb.
export function model(id, hand) {
  const layout = builtProfile(id).layouts[hand], table = DEVICES[id]?.[hand]?.();
  if (!layout || !table) throw Error(`${id}: no ${hand} layout or no table for it`);
  if (layout.assetPath !== `${hand}.glb`) throw Error(`${id}: the profile asks for ${layout.assetPath}`);
  const children = [...table.solid], used = new Set();
  for (const [componentId, c] of Object.entries(layout.components)) {
    const part = table.parts[componentId], node = component(componentId, c, part);
    used.add(componentId);
    const parent = part.parent ? children.find(n => n.name === part.parent) : null;
    if (part.parent && !parent) throw Error(`${id}: no node ${part.parent}`);
    (parent ? parent.children : children).push(node);
  }
  for (const name of Object.keys(table.parts)) if (!used.has(name)) throw Error(`${id}: the table has a part ${name} that the profile does not have`);
  return writeGlb({nodes: [{name: layout.rootNodeName, children}], materials: table.materials, generator: GENERATOR});
}
// Every model: 'id/hand.glb' -> bytes.
export function models() {
  const out = new Map();
  for (const id of assetProfiles().keys()) for (const hand of Object.keys(DEVICES[id] ?? {})) out.set(`${id}/${hand}.glb`, model(id, hand));
  return out;
}
export const fileOf = name => path.join(root, 'packages/assets/profiles', name);

if (import.meta.url === `file://${process.argv[1]}`) {
  const check = process.argv.includes('--check');
  let wrong = 0;
  for (const [name, bytes] of orExplain(models)) {
    const file = fileOf(name), {json} = readGlb(bytes);
    if (check) {
      const same = fs.existsSync(file) && fs.readFileSync(file).equals(bytes);
      if (!same) wrong++;
      console.log(`${same ? 'same' : 'DIFFERENT'}  ${name}  ${bytes.length} bytes`);
    } else {
      fs.writeFileSync(file, bytes);
      console.log(`${name}  ${bytes.length} bytes, ${json.nodes.length} nodes, ${json.meshes.length} meshes, ${json.accessors.filter(a => a.min).reduce((s, a) => s + a.count, 0)} vertices`);
    }
  }
  process.exit(wrong ? 1 : 0);
}
