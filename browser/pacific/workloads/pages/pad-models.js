// SPDX-License-Identifier: BSD-3-Clause
// A model for every game pad and every XR input source, built from primitives (pad-shapes.js) and moved by
// what the browser reports: the test page for "does the controller show up, and does it move".
//
// Gamepad API pads are read with navigator.getGamepads() on every frame, before a session on the page canvas
// and inside one. A pad has no pose, so it floats 0.5 m in front of and 0.25 m below the viewer, or between
// the two hands when both are tracked. XR input sources are drawn at their grip pose, hands joint by joint.
// The shapes are this page's own for every device. For a held controller the page asks the staged profile
// registry which controls the profile has (profile.json, through the samples' fetchProfile) and falls back to
// the xr-standard positions; it never loads the registry's model file, so no vendor's art is drawn here.
//
// The page also makes the calls an application would make, so that the browser code behind them runs: the two
// gamepad events, vibrationActuator.playEffect() once a second ("dual-rumble", in turn with "trigger-rumble"
// where the actuator lists it), pulse() on an XR source's first haptic actuator, and the touch contacts of a
// pad under either name (`touches`, the specification's, or `touchEvents`, Chromium's behind
// GamepadMultitouch). No browser has a motion attribute on a game pad; if a build adds `angularVelocity` and
// `linearAcceleration` (or the retired `pose`), the whole shape tilts with them.
//
// It tells the observer what it drew: __pacificXR.models([{kind, index, drawn, from: 'own', key}, ...]), where
// key is the shape family of a pad (ds4, dualsense, xbox, steam, sense, unknown) or a source's first profile.
// `from` is 'own' for every model of this page, also when the control layout came from the registry: the
// record of this page can show a model drawn, never a registry model fetched.
//
// ?models=profiles draws the models of profiles-own instead, where it has one: this work's own input profiles
// and binary glTF models in the registry's format, for the game pads and for a source whose profile list
// names one (pad-profiles.js; three.js's XRControllerModelFactory and the motion-controllers library move
// them). Anything else is drawn as without the parameter. What the observer is told does not change: `from`
// stays 'own' and `key` stays the family or the first profile; the profile and what moved are in
// __pacificWorkload.status.profiles. Without the parameter nothing of this is loaded.
import * as THREE from 'three/webgpu';
import {Fn, materialColor, materialEmissive, output, sRGBTransferOETF, vec4} from 'three/tsl';
import {held, padFamily, padProfiles, padShape, profileView, registryLayout, sourceFamily, xrStandard} from './pad-shapes.js';

// The profile registry as the Immersive Web samples carry it, and their module that reads it.
const SAMPLES = '../vendor/webxr-samples/6d548461/deps/';
const query = new URLSearchParams(location.search);
const api = query.get('api') === 'webgl2' ? 'webgl2' : 'webgpu';
// mv=1 asks three for multiview, hands=1 for hand tracking (optional), ref picks the reference space.
const wantMultiview = query.get('mv') === '1', wantHands = query.get('hands') === '1';
const refSpace = query.get('ref') === 'local' ? 'local' : 'local-floor';
const wantProfiles = query.get('models') === 'profiles';

const status = {api, backend: 'none', frames: 0, xrFrames: 0, selects: 0, errors: [], fake: globalThis.__pacificPads?.log ?? null,
  pads: [], sources: [], models: [], events: {gamepadconnected: 0, gamepaddisconnected: 0},
  haptics: {calls: 0, complete: 0, preempted: 0, other: 0, rejected: 0, pulses: 0, last: null}, registry: 'not asked',
  profiles: {requested: wantProfiles, state: 'not asked', staged: [], models: []},
  xr: {api: '', multiview: {requested: wantMultiview, active: false}, hands: {requested: wantHands, enabled: false, tracked: 0},
    referenceSpace: {requested: refSpace, active: ''}, seen: globalThis.__pacificXR?.status ?? null}};
const fail = e => {
  const text = String(e?.message ?? e).slice(0, 200);
  if (status.errors.length < 8 && !status.errors.includes(text)) status.errors.push(text);
};
addEventListener('error', e => fail(e.message));
addEventListener('unhandledrejection', e => fail(e.reason));
const workload = globalThis.__pacificWorkload = {ready: false, status, enterXR, exitXR};

const EYE = 1.6, AHEAD = 0.5, BELOW = 0.25, FACING = 1.1, APART = 0.24, EFFECT_MS = 1000, INLINE_FOV = 40;
const scene = new THREE.Scene(), rig = new THREE.Group();
const camera = new THREE.PerspectiveCamera(INLINE_FOV, innerWidth / innerHeight, 0.02, 20);
const pads = new Map();      // index|id -> model of a Gamepad API pad
const sources = new Map();   // XRInputSource -> model
const layouts = new Map();   // profile list -> promise of the registry's profile, or of null
const head = new THREE.Vector3(), ahead = new THREE.Vector3(), anchor = new THREE.Vector3(), gravity = new THREE.Vector3();
const UP = new THREE.Vector3(0, 1, 0), turnY = new THREE.Quaternion(), turnX = new THREE.Quaternion().setFromAxisAngle(new THREE.Vector3(1, 0, 0), FACING);
const matrix = new THREE.Matrix4(), scratch = new THREE.Vector3(), joints = new Float32Array(16 * 25), radii = new Float32Array(25);
let renderer, fetchProfile = null, own = null, last = 0, lastEffect = 0, beat = 0, told = '';

// sRGB-encode in the material, as three-radiance.js does: with a linear renderer output three.js draws
// straight into the session's target, without an intermediate one and a full-screen pass per eye.
const finish = material => {
  material.outputNode = Fn(() => vec4(sRGBTransferOETF(output.rgb.max(0).min(1)), output.a))();
  material.emissiveNode = materialEmissive.add(materialColor.mul(0.45));   // flat ambient under the one light
  return material;
};

// ----- a shape of pad-shapes.js as meshes -----
function geometryOf(part) {
  if (part.box) return new THREE.BoxGeometry(...part.box);
  if (part.cyl) return new THREE.CylinderGeometry(part.cyl[0], part.cyl[0], part.cyl[1], 20);
  if (part.ring) return new THREE.TorusGeometry(part.ring[0], part.ring[1], 8, 40).rotateX(Math.PI / 2);
  return new THREE.SphereGeometry(part.ball[0], 12, 8);
}
const height = part => part.box?.[1] ?? part.cyl?.[1] ?? 0;
function build(shape) {
  // root is placed in the world; tilt carries the pad's own motion; each part hangs from a pivot.
  const root = new THREE.Group(), tilt = new THREE.Group(), driven = [];
  root.add(tilt);
  for (const part of shape.parts) {
    const material = finish(new THREE.MeshLambertNodeMaterial({color: part.colour, emissive: part.colour, emissiveIntensity: part.glow ?? 0}));
    const mesh = new THREE.Mesh(geometryOf(part), material), pivot = new THREE.Group();
    mesh.position.y = part.lift ?? 0;
    pivot.position.set(...part.at);
    if (part.turn) pivot.rotation.set(...part.turn);
    pivot.add(mesh);
    tilt.add(pivot);
    const item = {part, mesh, pivot, material, dots: []};
    if ('surface' in part) for (let i = 0; i < 2; i++) {
      // One dot per contact, two at most: no pad here reports more.
      const dot = new THREE.Mesh(new THREE.SphereGeometry(0.0028, 10, 6), finish(new THREE.MeshLambertNodeMaterial({color: 0xffd040, emissive: 0xffd040, emissiveIntensity: 1})));
      dot.visible = false;
      pivot.add(dot);
      item.dots.push(dot);
    }
    if ('button' in part || 'trigger' in part || 'stick' in part || 'rocker' in part || 'surface' in part) driven.push(item);
  }
  return {root, tilt, driven, shape, yaw: 0};
}
// ?models=profiles: the same frame of groups around a model of profiles-own. Nothing is driven here: the
// factory's model reads source.gamepad itself when the scene graph is updated for a frame.
function profiled(source) {
  const root = new THREE.Group(), tilt = new THREE.Group(), made = own.create(source);
  root.add(tilt);
  tilt.add(made.holder);
  return {root, tilt, driven: [], yaw: 0, made, profile: own.has(source.profiles)};
}
const shown = model => !model.made || own.loaded(model.made);
function dispose(model) {
  model.made?.holder.dispatchEvent({type: 'disconnected'});
  model.root.removeFromParent();
  model.root.traverse(o => { o.geometry?.dispose(); o.material?.dispose(); });
}

// Move every driven part to what the gamepad says now. `touches` is the pad's contact list, or null.
function drive(model, gamepad, touches) {
  const value = i => gamepad.buttons[i]?.value ?? 0, pressed = i => gamepad.buttons[i]?.pressed === true, axis = i => gamepad.axes[i] ?? 0;
  for (const {part, mesh, pivot, material, dots} of model.driven) {
    const lift = part.lift ?? 0, sink = 0.6 * height(part);
    let glow = 0;
    if ('trigger' in part) {
      glow = value(part.trigger);
      pivot.rotation.x = (part.turn?.[0] ?? 0) + 0.45 * glow;
    } else if ('stick' in part) {
      pivot.rotation.set(0.45 * axis(part.stick[1]), 0, -0.45 * axis(part.stick[0]));
      glow = Math.max(Math.hypot(axis(part.stick[0]), axis(part.stick[1])) * 0.5, value(part.button));
      mesh.position.y = lift - (pressed(part.button) ? 0.003 : 0);
    } else if ('rocker' in part) {
      const [up, down, left, right] = part.rocker.map(value);
      pivot.rotation.set(0.25 * (down - up), 0, 0.25 * (left - right));
      glow = Math.max(up, down, left, right);
    } else if ('surface' in part) {
      const [w, , d] = part.box ?? [2 * part.cyl[0], 0, 2 * part.cyl[0]], top = lift + height(part) / 2;
      // Contacts where the browser gives them; else one dot from the two axes that stand for this surface.
      let at = touches ? Array.from(touches).filter(t => (t.surfaceId ?? 0) === part.surface).map(t => [t.position[0], t.position[1]]) : [];
      if (!at.length && part.axes && (axis(part.axes[0]) || axis(part.axes[1]))) at = [[axis(part.axes[0]), axis(part.axes[1])]];
      dots.forEach((dot, i) => {
        dot.visible = i < at.length;
        if (dot.visible) dot.position.set(at[i][0] * w / 2, top, at[i][1] * d / 2);
      });
      glow = Math.max(at.length ? 0.4 : 0, 'button' in part ? value(part.button) : 0);
      if ('button' in part) mesh.position.y = lift - sink * value(part.button);
    } else {
      glow = value(part.button);
      mesh.position.y = lift - sink * glow;
    }
    material.emissiveIntensity = Math.max(part.glow ?? 0, 1.6 * glow);
  }
}

// ----- Gamepad API pads -----
const touchesOf = pad => 'touches' in pad ? pad.touches : 'touchEvents' in pad ? pad.touchEvents : undefined;
const motionOf = pad => pad.pose ?? (pad.angularVelocity || pad.linearAcceleration ? pad : null);
function adoptPad(pad) {
  // For the library the pad is an input source without a hand: its profile list, and a gamepad that
  // readPads() renews on every frame.
  const stand = own?.has(padProfiles(pad)) ? {targetRayMode: 'tracked-pointer', handedness: 'none', profiles: padProfiles(pad), hand: null,
    gamepad: profileView(pad, touchesOf(pad) ?? null)} : null;
  const model = stand ? profiled(stand) : build(padShape(pad));
  Object.assign(model, {kind: 'pad', index: pad.index, id: pad.id, key: padFamily(pad.id), drawn: false, stand});
  rig.add(model.root);
  return model;
}
// The pad tilts with its accelerometer (gravity gives pitch and roll) and turns with its gyroscope (yaw,
// which gravity cannot show; it drifts back so that an offset does not stay).
function tilt(model, pad, dt) {
  const motion = motionOf(pad), a = motion?.linearAcceleration, w = motion?.angularVelocity;
  if (a?.length >= 3 && Math.hypot(a[0], a[1], a[2]) > 1) model.tilt.quaternion.setFromUnitVectors(UP, gravity.set(a[0], a[1], a[2]).normalize()).invert();
  else model.tilt.quaternion.identity();
  model.yaw = w?.length >= 3 ? (model.yaw + w[1] * dt) * Math.exp(-dt) : 0;
  if (model.yaw) model.tilt.quaternion.premultiply(turnY.setFromAxisAngle(UP, model.yaw));
}
function readPads(dt) {
  const present = new Set(), list = [];
  for (const pad of navigator.getGamepads?.() ?? []) {
    if (!pad || pad.connected === false) continue;
    const key = pad.index + '|' + pad.id, touches = touchesOf(pad);
    let model = pads.get(key);
    if (!model) pads.set(key, model = adoptPad(pad));
    present.add(key);
    if (model.stand) model.stand.gamepad = profileView(pad, touches ?? null);
    drive(model, pad, touches ?? null);
    tilt(model, pad, dt);
    model.pad = pad;
    list.push({index: pad.index, id: pad.id, family: model.key, mapping: pad.mapping, buttons: pad.buttons.length, axes: pad.axes.length,
      ...(model.made ? {profile: model.profile} : {}),
      touch: touches === undefined ? null : 'touches' in pad ? 'touches' : 'touchEvents', contacts: touches?.length ?? 0, motion: !!motionOf(pad),
      actuator: pad.vibrationActuator ? Array.from(pad.vibrationActuator.effects ?? ['dual-rumble']) : null});
  }
  for (const [key, model] of pads) if (!present.has(key)) { dispose(model); pads.delete(key); }
  status.pads = list;
}
function placePads(xr, hands) {
  // In front of and below the viewer, turned to face them; between the hands when both are tracked.
  if (xr) renderer.xr.updateCamera(camera);
  camera.updateWorldMatrix(true, false);
  head.setFromMatrixPosition(camera.matrixWorld);
  ahead.set(0, 0, -1).transformDirection(camera.matrixWorld).setY(0);
  if (!xr || ahead.lengthSq() < 1e-6) ahead.set(0, 0, -1);
  ahead.normalize();
  if (hands.left && hands.right) anchor.addVectors(hands.left, hands.right).multiplyScalar(0.5);
  else anchor.copy(head).addScaledVector(ahead, AHEAD).setY(head.y - BELOW);
  turnY.setFromAxisAngle(UP, Math.atan2(-ahead.x, -ahead.z));
  let i = 0;
  for (const model of pads.values()) {
    const side = (i++ - (pads.size - 1) / 2) * APART;
    model.root.position.set(anchor.x - side * ahead.z, anchor.y, anchor.z + side * ahead.x);
    model.root.quaternion.copy(turnY).multiply(turnX);
    rig.worldToLocal(model.root.position);
  }
}

// ----- XR input sources -----
// What the registry says of this source's profiles: its profile.json, or null. One fetch per profile list.
function registryOf(source) {
  const key = Array.from(source.profiles).join();
  if (!layouts.has(key)) layouts.set(key, !fetchProfile ? Promise.resolve(null) :
    fetchProfile(source, SAMPLES + 'profiles', null, false).then(found => found.profile, () => null));
  return layouts.get(key);
}
function adoptSource(source) {
  const family = sourceFamily(source), model = {kind: 'source', source, family, key: source.profiles[0] ?? family, layout: 'own', drawn: false, posed: false};
  if (family === 'hand') {
    // A sphere per joint, sized by the radius the browser gives.
    model.root = new THREE.Group();
    const geometry = new THREE.SphereGeometry(1, 10, 6), material = finish(new THREE.MeshLambertNodeMaterial({color: 0xd9a383}));
    model.joints = Array.from({length: 25}, () => {
      const joint = new THREE.Mesh(geometry, material);
      joint.matrixAutoUpdate = false;
      model.root.add(joint);
      return joint;
    });
  } else if (own?.has(source.profiles)) {
    // A model of profiles-own, for the source as the browser gives it.
    Object.assign(model, profiled(source), {layout: 'profile'});
  } else {
    const shape = (layout, from) => {
      const next = build(held(family, layout, source.handedness));
      if (model.root) { next.root.position.copy(model.root.position); next.root.quaternion.copy(model.root.quaternion); next.root.visible = model.root.visible; dispose(model); }
      Object.assign(model, next, {layout: from});
      rig.add(model.root);
    };
    shape(xrStandard(source.gamepad?.buttons.length ?? 1, source.gamepad?.axes.length ?? 0), 'own');
    registryOf(source).then(profile => {
      const layout = registryLayout(profile, source.handedness);
      if (!layout || sources.get(source) !== model) return;
      model.profile = profile.profileId;   // the key stays the source's first profile: the registry may know only a later one
      shape(layout, 'registry');
    });
  }
  model.root.visible = false;
  rig.add(model.root);
  return model;
}
function readSources(frame, session) {
  const space = renderer.xr.getReferenceSpace(), present = new Set(), hands = {}, list = [];
  let index = 0, tracked = 0;
  for (const source of session.inputSources) {
    let model = sources.get(source);
    if (!model) sources.set(source, model = adoptSource(source));
    present.add(source);
    model.index = index++;
    if (model.joints) {
      // fillPoses answers false while any joint is untracked; the hand is hidden then.
      model.posed = frame.fillPoses(source.hand.values(), space, joints) === true;
      if (model.posed) {
        frame.fillJointRadii?.(source.hand.values(), radii);
        model.joints.forEach((joint, i) => {
          joint.matrix.fromArray(joints, 16 * i).scale(scratch.setScalar(radii[i] > 0 ? radii[i] : 0.008));
        });
        hands[source.handedness] ??= new THREE.Vector3().fromArray(joints, 12);   // joint 0 is the wrist
        tracked++;
      }
    } else {
      const pose = frame.getPose(source.gripSpace ?? source.targetRaySpace, space);
      model.posed = !!pose;
      if (pose) {
        matrix.fromArray(pose.transform.matrix).decompose(model.root.position, model.root.quaternion, scratch);
        if (source.gripSpace) hands[source.handedness] ??= model.root.position.clone();
      }
      if (source.gamepad) drive(model, source.gamepad, null);
    }
    model.root.visible = model.posed;
    list.push({handedness: source.handedness, profiles: Array.from(source.profiles), family: model.family, layout: model.layout, posed: model.posed,
      ...(model.made ? {profile: model.profile} : {})});
  }
  for (const [source, model] of sources) if (!present.has(source)) { dispose(model); sources.delete(source); }
  status.sources = list;
  status.xr.hands.tracked = tracked;
  // Positions are in the reference space, which is the rig; the pads are placed in the world.
  for (const p of Object.values(hands)) rig.localToWorld(p);
  return hands;
}

// ----- the calls an application makes -----
function effects() {
  const h = status.haptics;
  beat++;
  for (const {pad} of pads.values()) {
    const actuator = pad.vibrationActuator;
    if (!actuator?.playEffect) continue;
    const type = beat % 2 && Array.from(actuator.effects ?? []).includes('trigger-rumble') ? 'trigger-rumble' : 'dual-rumble';
    h.calls++;
    actuator.playEffect(type, type === 'dual-rumble' ? {duration: 100, strongMagnitude: 0.6, weakMagnitude: 0.4} : {duration: 100, leftTrigger: 0.6, rightTrigger: 0.6})
      .then(result => { h.last = `${type}: ${result}`; if (result in h) h[result]++; else h.other++; }, e => { h.rejected++; h.last = `${type}: ${String(e?.message ?? e).slice(0, 80)}`; });
  }
  for (const source of sources.keys()) {
    const actuator = source.gamepad?.hapticActuators?.[0];
    if (actuator?.pulse) { h.pulses++; Promise.resolve(actuator.pulse(0.5, 100)).catch(() => {}); }
  }
}
function padEvent(e) {
  status.events[e.type]++;
}

// What is drawn, for the record. `drawn` turns true once a frame went out with the model visible.
function tell() {
  status.models = [...pads.values(), ...sources.values()].map(m => ({kind: m.kind, index: m.index, drawn: m.drawn, from: 'own', key: m.key,
    ...(m.kind === 'source' ? {family: m.family, layout: m.layout, profile: m.profile ?? null} : {})}));
  const text = JSON.stringify(status.models);
  if (text !== told) { told = text; globalThis.__pacificXR?.models?.(status.models); }
  // The profile models: what the library holds and where the scene graph has the nodes, as of this frame.
  if (own) status.profiles.models = [...pads.values(), ...sources.values()].filter(m => m.made).map(m => ({kind: m.kind, index: m.index, key: m.key, ...own.report(m.made)}));
}

function frame(time, xrFrame) {
  const xr = renderer.xr.isPresenting, dt = Math.min((time - last) / 1000, 0.1), session = xr ? renderer.xr.getSession() : null;
  last = time;
  readPads(dt);
  const hands = session && xrFrame ? readSources(xrFrame, session) : {};
  if (!session && sources.size) { for (const model of sources.values()) dispose(model); sources.clear(); status.sources = []; }
  placePads(xr, hands);
  if (time - lastEffect >= EFFECT_MS) { lastEffect = time; effects(); }
  if (xr) status.xr.multiview.active = renderer.xr.useMultiview() === true;
  renderer.render(scene, camera);
  for (const model of pads.values()) if (shown(model)) model.drawn = true;
  for (const model of sources.values()) if (model.posed && shown(model)) model.drawn = true;
  tell();
  status.frames++;
  if (xr) status.xrFrames++;
  workload.ready = true;
  if (status.frames % 30 === 1) document.getElementById('hud').textContent = hud();
}
function hud() {
  const lines = [`${status.backend}  frames ${status.frames}  xr ${status.xrFrames}  connected ${status.events.gamepadconnected}  disconnected ${status.events.gamepaddisconnected}` +
    `  effects ${status.haptics.complete}/${status.haptics.calls}${status.fake ? '  STAND-IN: ' + status.fake.mode : ''}`];
  if (wantProfiles) lines.push(`models=profiles: ${status.profiles.state}, ${status.profiles.staged.length} profiles; drawn from them: ` +
    (status.profiles.models.map(m => `${m.profile ?? 'loading'}${m.moved.length ? ` (${m.moved.length} nodes moved)` : ''}`).join(', ') || 'none'));
  for (const p of status.pads) lines.push(`pad ${p.index} ${p.family}: ${p.id}  ${p.buttons} buttons, ${p.axes} axes, mapping "${p.mapping}"` +
    `${p.touch ? `, ${p.touch} ${p.contacts}` : ''}${p.motion ? ', motion' : ''}${p.actuator ? ', ' + p.actuator.join('+') : ''}`);
  for (const s of status.sources) lines.push(`source ${s.handedness} ${s.family} (${s.layout} layout): ${s.profiles.join(', ')}`);
  if (!status.pads.length && !status.sources.length) lines.push('No controller yet. A game pad shows after its first button press.');
  return lines.concat(status.errors).join('\n');
}

async function enterXR() {
  try {
    if (!renderer || status.backend === 'none') throw Error('enterXR: the page is not ready');
    if (!navigator.xr) throw Error('enterXR: WebXR is unavailable');
    const gpu = status.backend === 'webgpu';
    // three.js r188 presents a WebGPU backend only through XRGPUBinding.
    if (gpu && !('XRGPUBinding' in globalThis)) throw Error('enterXR: XRGPUBinding is missing, the WebGPU XR path cannot start');
    const init = {optionalFeatures: [...(refSpace === 'local-floor' ? ['local-floor'] : []), ...(wantHands ? ['hand-tracking'] : [])]};
    if (gpu) init.requiredFeatures = ['webgpu'];
    const session = await navigator.xr.requestSession('immersive-vr', init);
    const floor = refSpace === 'local-floor' && session.enabledFeatures?.includes('local-floor') === true;
    renderer.xr.setReferenceSpaceType(floor ? 'local-floor' : 'local');
    status.xr.referenceSpace.active = floor ? 'local-floor' : 'local';
    status.xr.hands.enabled = wantHands && session.enabledFeatures?.includes('hand-tracking') === true;
    rig.position.y = floor ? 0 : EYE;
    session.addEventListener('select', () => { status.selects++; });
    session.addEventListener('end', () => { rig.position.y = 0; inline(); resize(); });
    await renderer.xr.setSession(session);
  } catch (e) {
    fail(e);
    throw e;
  }
}
function exitXR() {
  return renderer?.xr.getSession()?.end();
}

// The page view: standing, looking down at where the pads float.
function inline() {
  camera.position.set(0, EYE, 0);
  camera.lookAt(0, EYE - BELOW, -AHEAD);
}
function resize() {
  if (renderer.xr.isPresenting) return;
  camera.aspect = innerWidth / innerHeight;
  camera.updateProjectionMatrix();
  renderer.setSize(innerWidth, innerHeight);
}

async function main() {
  if (api === 'webgpu' && !await navigator.gpu?.requestAdapter()) throw Error('WebGPU is unavailable (no adapter); open the page with api=webgl2');
  renderer = new THREE.WebGPURenderer({antialias: true, forceWebGL: api === 'webgl2', multiview: wantMultiview});
  renderer.outputColorSpace = THREE.LinearSRGBColorSpace;   // see finish()
  renderer.setPixelRatio(1);
  renderer.setSize(innerWidth, innerHeight);
  renderer.xr.enabled = true;
  await renderer.init();
  status.backend = status.xr.api = renderer.backend.isWebGPUBackend ? 'webgpu' : 'webgl2';
  if (status.backend !== api) throw Error(`the renderer came up on ${status.backend}, not ${api}; refusing the fallback`);
  renderer.backend.device?.addEventListener('uncapturederror', e => fail(e.error?.message));
  // For the emulator: IWER's XRWebGLLayer has a null framebuffer, which r188's WebGL backend cannot use
  // as the WeakMap key of its draw-buffer cache.
  if (renderer.backend.state?.currentDrawbuffers) renderer.backend.state.currentDrawbuffers = new Map();
  document.body.prepend(renderer.domElement);

  scene.background = new THREE.Color(0x6a7480);
  const sun = new THREE.DirectionalLight(0xffffff, 2.2);
  sun.position.set(0.4, 2.5, 1);
  scene.add(sun, rig);
  rig.add(camera);
  const floor = new THREE.Mesh(new THREE.CylinderGeometry(1.5, 1.5, 0.01, 48), finish(new THREE.MeshLambertNodeMaterial({color: 0x2c3138})));
  floor.position.y = -0.005;
  scene.add(floor);
  inline();

  // The samples' module is the page's only use of the registry; without it every layout is the page's own.
  try {
    ({fetchProfile} = await import(SAMPLES + 'motion.js'));
    status.registry = 'staged';
  } catch (e) {
    status.registry = 'missing: ' + String(e?.message ?? e).slice(0, 80);
  }
  // Asked for and not there is an error of the page, and every model is then the page's own.
  if (wantProfiles) try {
    own = await (await import('./pad-profiles.js')).open(THREE, finish);
    Object.assign(status.profiles, {state: 'staged', staged: own.ids});
  } catch (e) {
    status.profiles.state = 'missing: ' + String(e?.message ?? e).slice(0, 80);
    fail(`models=profiles: ${status.profiles.state}`);
  }
  addEventListener('gamepadconnected', padEvent);
  addEventListener('gamepaddisconnected', padEvent);
  addEventListener('resize', resize);
  document.getElementById('enter-xr').addEventListener('click', () => enterXR().catch(() => {}));
  last = performance.now();
  renderer.setAnimationLoop(frame);
}

main().catch(fail);
