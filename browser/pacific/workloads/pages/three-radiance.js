// SPDX-License-Identifier: BSD-3-Clause
// three.js r188 WebGPURenderer + radiance-cascades GI (RealtimeRadianceCascades of mrdoob/three.js#35349)
// in WebXR, with Rapier (CommonJS + embedded WebAssembly) moving the light sources.
//
// api=webgl2 is the same scene and physics on three's WebGL2 backend (WebGPURenderer with forceWebGL), lit by
// the ball lights and a flat ambient term: the cascades need compute shaders and storage buffers, which
// WebGL2 does not have. It is the page's WebGL2 workload, and the only three.js path with multiview at r188.
//
// The GI module is mono and screen driven: it renders a G-buffer, allocates probes under its pixels and
// composites over that G-buffer. For stereo it is restructured here: once per frame (or every `every`
// frames) a small G-buffer from a wide head camera feeds the probes, and both eyes are drawn forward
// with materials that gather the world-space probes themselves. No full-screen composite, no output pass.
import * as THREE from 'three/webgpu';
import {Fn, materialColor, materialEmissive, normalWorldGeometry, output, positionWorld, sRGBTransferOETF, vec4} from 'three/tsl';

const VENDOR = '../vendor/three/';
// three's own joint renderer (examples/jsm/webxr): one instanced sphere per tracked joint. Loaded with hands=1.
const HAND_URL = `${VENDOR}0.188.0/examples/jsm/webxr/XRHandPrimitiveModel.js`;
const GI_URL = `${VENDOR}pr35349-0d54b26bf59f/RealtimeRadianceCascades.js`;
const RAPIER_URL = `${VENDOR}rapier3d-compat-0.21.0/rapier.cjs`;

// gbuffer: side of the square G-buffer that drives probes and rays; probePx: probe size in its pixels;
// rays per GI update = (gbuffer / rayStride)^2, twice that with secondary (bounce) rays.
// Probe storage (cascades.memory: the module's three storage pools, on the GPU and again as typed arrays
// on the JS heap): low 7.3 MB, mid 44.8 MB, high 89.6 MB. The PR's example at 1080p allocates about 700 MB.
const LOADS = {
  low: {gbuffer: 128, probePx: 8, maxProbes: 1024, cascades: 3, rayStride: 2, every: 2, secondary: false, decay: 0.9, blend: 1.1, xrScale: 0.5, balls: 2},
  mid: {gbuffer: 192, probePx: 8, maxProbes: 4096, cascades: 4, rayStride: 2, every: 1, secondary: true, decay: 0.95, blend: 2, xrScale: 0.75, balls: 3},
  high: {gbuffer: 384, probePx: 8, maxProbes: 8192, cascades: 4, rayStride: 1, every: 1, secondary: true, decay: 0.97, blend: 2, xrScale: 1, balls: 4},
};
const query = new URLSearchParams(location.search);
const api = query.get('api') === 'webgl2' ? 'webgl2' : 'webgpu';
const load = query.get('load') in LOADS ? query.get('load') : 'low';
const useGI = api === 'webgpu' && query.get('gi') !== '0';   // gi=0: same scene with flat ambient, as a baseline
// mv=1 asks three for multiview, hands=1 for hand tracking (optional), ref picks the reference space.
const wantMultiview = query.get('mv') === '1', wantHands = query.get('hands') === '1';
const refSpace = query.get('ref') === 'local' ? 'local' : 'local-floor';
const cfg = {...LOADS[load]};
// every=N overrides the preset's GI update interval (1..16 frames), to separate probe updates from shading.
if (/^(?:[1-9]|1[0-6])$/.test(query.get('every') || '')) cfg.every = Number(query.get('every'));

const status = {api, backend: 'none', load, frames: 0, xrFrames: 0, selects: 0, errors: [], pad: 0, gi: null, physics: null,
  xr: {api: '', multiview: {requested: wantMultiview, active: false, engine: wantMultiview ? 'not started' : 'not requested'},
    hands: {requested: wantHands, enabled: false, tracked: 0}, referenceSpace: {requested: refSpace, active: ''},
    seen: globalThis.__pacificXR?.status ?? null}};
const fail = e => {
  const text = String(e?.message ?? e).slice(0, 200);
  if (status.errors.length < 8 && !status.errors.includes(text)) status.errors.push(text);
};
addEventListener('error', e => fail(e.message));
addEventListener('unhandledrejection', e => fail(e.reason));
const workload = globalThis.__pacificWorkload = {ready: false, status, enterXR, exitXR};

const EXPOSURE = 0.6, STEP = 1 / 30, EYE = 1.6, BALL = 0.12, AUTO_DROP_MS = 4000;
const scene = new THREE.Scene(), rig = new THREE.Group(), raycaster = new THREE.Raycaster();
const camera = new THREE.PerspectiveCamera(70, innerWidth / innerHeight, 0.05, 50);
const probe = new THREE.PerspectiveCamera(110, 1, 0.05, 50);   // covers both eyes; sees layer 0 only
const origin = new THREE.Vector3(), direction = new THREE.Vector3(), scale = new THREE.Vector3();
const lit = [], pickables = [], panels = [], balls = [];
const slots = [];   // one per input source three can hold: target ray, and a hand model with hands=1
let renderer, cascades = null, world, last = 0, acc = 0, lastLaunch = 0, launches = 0, drops = 0;

// Tone map and sRGB-encode in the material: with a linear, untonemapped renderer output three.js skips
// its intermediate half-float target and the extra full-screen quad per eye.
const finish = material => {
  material.outputNode = Fn(() => {
    const c = output.rgb.mul(EXPOSURE).max(0);
    return vec4(sRGBTransferOETF(c.div(c.add(1))), output.a);
  })();
  return material;
};

function mesh(geometry, color, x, y, z, emissive = 0x000000, gain = 0) {
  const material = finish(new THREE.MeshLambertNodeMaterial({color, emissive, emissiveIntensity: gain}));
  const object = new THREE.Mesh(geometry, material);
  object.position.set(x, y, z);
  scene.add(object);
  lit.push(material);
  pickables.push(object);
  return object;
}

// The Cornell box of the PR's example (6 x 5 x 6 m, viewer inside), plus emissive wall strips.
function buildScene(RAPIER) {
  scene.background = new THREE.Color(0x000000);
  rig.position.set(0, 0, 2.2);
  camera.position.y = EYE;
  camera.layers.enable(3);            // layer 3: helpers the G-buffer must not see
  rig.add(camera);
  scene.add(rig);

  world = new RAPIER.World({x: 0, y: -9.81, z: 0});
  world.timestep = STEP;
  const fixed = (desc, x, y, z, q) => world.createCollider(q ? desc.setTranslation(x, y, z).setRotation(q) : desc.setTranslation(x, y, z));
  const wall = (w, h, color, x, y, z, rx, ry) => mesh(new THREE.PlaneGeometry(w, h), color, x, y, z).rotation.set(rx, ry, 0);
  wall(6, 6, 0xcccccc, 0, 0, 0, -Math.PI / 2, 0);
  wall(6, 6, 0xcccccc, 0, 5, 0, Math.PI / 2, 0);
  wall(6, 5, 0xcccccc, 0, 2.5, -3, 0, 0);
  wall(6, 5, 0xcccccc, 0, 2.5, 3, 0, Math.PI);
  wall(6, 5, 0xff0000, -3, 2.5, 0, 0, Math.PI / 2);
  wall(6, 5, 0x00ff00, 3, 2.5, 0, 0, -Math.PI / 2);
  for (const [hx, hy, hz, x, y, z] of [[3, 0.5, 3, 0, -0.5, 0], [3, 0.5, 3, 0, 5.5, 0], [3, 2.5, 0.5, 0, 2.5, -3.5],
    [3, 2.5, 0.5, 0, 2.5, 3.5], [0.5, 2.5, 3, -3.5, 2.5, 0], [0.5, 2.5, 3, 3.5, 2.5, 0]])
    fixed(RAPIER.ColliderDesc.cuboid(hx, hy, hz), x, y, z);

  const tall = mesh(new THREE.BoxGeometry(1.2, 2.5, 1.2), 0xeeeeee, -0.8, 1.25, -0.8);
  tall.rotation.y = Math.PI / 8;
  fixed(RAPIER.ColliderDesc.cuboid(0.6, 1.25, 0.6), -0.8, 1.25, -0.8, tall.quaternion);
  mesh(new THREE.SphereGeometry(0.65, 16, 12), 0x0044ff, 1, 0.65, 0.5);
  fixed(RAPIER.ColliderDesc.ball(0.65), 1, 0.65, 0.5);

  // Emitters: their geometry is static (it is in the BVH), their emission is animated per frame.
  const panel = (w, h, hex, gain, x, y, z, rx, speed, phase) => {
    const object = mesh(new THREE.PlaneGeometry(w, h), 0x000000, x, y, z, hex, gain);
    object.rotation.x = rx;
    panels.push(object.userData.panel = {material: object.material, base: new THREE.Color(hex), gain, speed, phase, on: true});
  };
  panel(2, 2, 0xffffff, 20, 0, 4.99, 0, Math.PI / 2, 0.5, 0);
  panel(0.5, 3, 0x00ffff, 10, -2, 2.5, -2.99, 0, 1.1, 0);
  panel(0.5, 3, 0xff6600, 10, 2, 2.5, -2.99, 0, 1.1, Math.PI);

  // Dynamic bodies. The GI module traces static geometry only, so each ball is a point light (which the
  // module does support moving: its hits weigh it with a shadow ray) with a bulb mesh the BVH skips.
  [0xffaa55, 0x55aaff, 0xaaff55, 0xff55aa].slice(0, cfg.balls).forEach((hex, i) => {
    const light = new THREE.PointLight(hex, 5, 5, 2);
    const bulb = new THREE.Mesh(new THREE.SphereGeometry(BALL, 12, 8), finish(new THREE.MeshBasicNodeMaterial({color: new THREE.Color(hex).multiplyScalar(6)})));
    bulb.layers.set(3);
    light.add(bulb);
    scene.add(light);
    const body = world.createRigidBody(RAPIER.RigidBodyDesc.dynamic().setTranslation(-1 + i, 3 + 0.4 * i, 0.4).setCcdEnabled(true));
    world.createCollider(RAPIER.ColliderDesc.ball(BALL).setRestitution(0.75).setFriction(0.4), body);
    balls.push({light, body});
  });

  // Target rays; select ray-casts the ray into the room. three hands each input source the first free
  // controller index, so two controllers and two hands need four of them.
  // A held controller is a plain box at its grip, whatever its profile: this page fetches no controller
  // model. Asking three for the grip also makes it read the grip pose every frame, as an app that draws
  // a model does. three leaves the grip hidden for a source that is a hand.
  const line = new THREE.BufferGeometry().setFromPoints([new THREE.Vector3(), new THREE.Vector3(0, 0, -3)]);
  const body = new THREE.BoxGeometry(0.04, 0.05, 0.12), shell = finish(new THREE.MeshBasicNodeMaterial({color: 0x8fa3b8}));
  for (let i = 0; i < 4; i++) {
    const controller = renderer.xr.getController(i), slot = {controller, source: null, hand: null, model: null};
    const grip = slot.grip = renderer.xr.getControllerGrip(i), marker = new THREE.Mesh(body, shell);
    marker.layers.set(3);
    grip.add(marker);
    rig.add(grip);
    const ray = slot.ray = new THREE.Line(line, finish(new THREE.LineBasicNodeMaterial({color: 0xffffff})));
    ray.layers.set(3);
    controller.add(ray);
    controller.addEventListener('connected', e => { slot.source = e.data; });
    controller.addEventListener('disconnected', () => { slot.source = null; });
    controller.addEventListener('selectstart', () => ray.material.color.set(0xffcc00));
    controller.addEventListener('select', () => onSelect(slot));
    rig.add(controller);
    slots.push(slot);
  }
}

// hands=1: the joints of each tracked hand, drawn by three's XRHandPrimitiveModel the way its
// XRHandModelFactory wires it up (profile 'spheres'), without the factory's glTF loader.
async function buildHands() {
  const {XRHandPrimitiveModel} = await import(HAND_URL);
  for (const slot of slots) {
    const hand = slot.hand = renderer.xr.getHand(slots.indexOf(slot)), holder = new THREE.Object3D();
    hand.add(holder);
    hand.addEventListener('connected', (e) => {
      if (e.data.hand && !slot.model) {
        slot.model = new XRHandPrimitiveModel(holder, hand, null, e.data.handedness, {primitive: 'sphere'});
        finish(slot.model.handMesh.material = new THREE.MeshLambertNodeMaterial({color: 0xd9a383}));
        slot.model.handMesh.layers.set(3);
      }
    });
    rig.add(hand);
  }
}

async function buildGI() {
  const {RealtimeRadianceCascades} = await import(GI_URL);
  // Probe layout as in the PR's example: probes about probePx G-buffer pixels wide per level of detail.
  const focal = cfg.gbuffer / 2 / Math.tan(THREE.MathUtils.degToRad(probe.fov / 2)), levelDistance = 0.5;
  cascades = new RealtimeRadianceCascades({levelDistance, levels: 8, spacing: levelDistance * cfg.probePx / focal,
    maxProbes: cfg.maxProbes, cascades: cfg.cascades, directions: 4, rayStride: cfg.rayStride, secondary: cfg.secondary,
    blendingRadius: cfg.blend, orientations: true, qualityDecay: cfg.decay, useShadowMap: false,
    renderSize: new THREE.Vector2(cfg.gbuffer, cfg.gbuffer)});
  await cascades.setScene(renderer, scene);     // builds the BVH; rebuilds the probe buffers gathered below
  // The module's own gather (private: its public nodes read the mono G-buffer by screen position).
  const gi = Fn(() => cascades._gather(positionWorld, normalWorldGeometry).rgb.mul(cascades.intensity))();
  for (const material of lit) material.emissiveNode = materialEmissive.add(materialColor.mul(gi));
  const rays = Math.ceil(cfg.gbuffer / cfg.rayStride) ** 2;
  status.gi = {probeMB: +(cascades.memory / 2 ** 20).toFixed(1), capacities: cascades.capacities, probes: null,
    gbuffer: cfg.gbuffer, raysPerUpdate: rays * (cfg.secondary ? 2 : 1), every: cfg.every, updates: 0};
}

function launch(position, velocity, time) {
  const {body} = balls[launches++ % balls.length];
  body.setTranslation(position, true);
  body.setLinvel(velocity, true);
  body.setAngvel({x: 0, y: 0, z: 0}, true);
  lastLaunch = time;
}

// Trigger: pick with the target ray. A hit emitter is toggled, and a light ball is thrown at the hit point.
function onSelect({controller, ray}) {
  ray.material.color.set(0xffffff);
  controller.updateWorldMatrix(true, false);
  origin.setFromMatrixPosition(controller.matrixWorld);
  direction.set(0, 0, -1).transformDirection(controller.matrixWorld);
  raycaster.set(origin, direction);
  const hit = raycaster.intersectObjects(pickables, false)[0];
  if (!hit) return;
  const panel = hit.object.userData.panel;
  if (panel) panel.on = !panel.on;
  const reach = Math.min(0.4, hit.distance * 0.5);
  launch(origin.addScaledVector(direction, reach), direction.multiplyScalar(7), last);
  status.selects++;
}

function animate(time, dt) {
  const t = time / 1000;
  // Touchpad: the angle of the touch sets the hue of the ceiling light.
  const axes = renderer.xr.isPresenting && slots.find(slot => slot.source?.gamepad?.axes.length >= 2)?.source.gamepad.axes;
  if (axes && (axes[0] || axes[1])) {
    panels[0].base.setHSL(Math.atan2(axes[1], axes[0]) / (2 * Math.PI) + 0.5, 0.7, 0.55);
    status.pad++;
  }
  for (const p of panels) {
    p.material.emissive.copy(p.base);
    p.material.emissiveIntensity = p.on ? p.gain * (0.6 + 0.4 * Math.sin(t * p.speed + p.phase)) : 0;
  }
  // Without input a ball is dropped from under the ceiling every few seconds.
  if (time - lastLaunch > AUTO_DROP_MS) {
    const a = drops++ * 2.4;
    launch({x: 1.6 * Math.sin(a), y: 4.3, z: -0.4 + 1.3 * Math.cos(a)}, {x: -1.5 * Math.sin(a), y: 0, z: -Math.cos(a)}, time);
  }
  acc += dt;
  for (let n = 0; acc >= STEP && n < 2; n++, acc -= STEP, status.physics.steps++) world.step();
  if (acc > STEP) acc = 0;
  for (const {light, body} of balls) light.position.copy(body.translation());
  status.physics.ballY = +balls[0].light.position.y.toFixed(3);
}

function frame(time) {
  const xr = renderer.xr.isPresenting;
  animate(time, Math.min((time - last) / 1000, 0.1));
  last = time;
  if (cascades && status.frames % cfg.every === 0) {
    // One GI update per frame at most, never per eye: G-buffer, probes and rays from the head pose.
    if (xr) renderer.xr.updateCamera(camera); else camera.updateWorldMatrix(true, false);
    camera.matrixWorld.decompose(probe.position, probe.quaternion, scale);
    cascades.update(renderer, scene, probe);
    if (++status.gi.updates % 64 === 0) cascades.readStats(renderer).then(p => { status.gi.probes = p; }, () => {});
  }
  if (xr) {
    // What three ended up doing, read from it on every frame: these are the facts a cell is counted on.
    const multiview = status.xr.multiview;
    multiview.active = renderer.xr.useMultiview() === true;
    if (wantMultiview) multiview.engine = multiview.active ? 'OVR_multiview2, texture-array projection layer' :
      status.backend === 'webgpu' ? 'three r188 has no multiview path on its WebGPU XR backend (XRManager turns it off)' :
      !renderer.hasFeature('OVR_multiview2') ? 'OVR_multiview2 is not offered on this WebGL2 context' :
      'three did not take its WebXR layers path (XRWebGLBinding.createProjectionLayer)';
    let tracked = 0;
    for (const slot of slots) {
      // A joint is visible once the browser gave it a pose; the model reads every joint, so wait for all 25.
      const live = slot.model && slot.source?.hand && slot.hand.visible && Object.keys(slot.hand.joints).length >= 25;
      if (live) { slot.model.updateMesh(); tracked++; }
      if (slot.model) slot.model.handMesh.visible = !!live;
    }
    status.xr.hands.tracked = tracked;
  }
  renderer.render(scene, camera);
  status.frames++;
  if (xr) status.xrFrames++;
  workload.ready = true;
  if (status.frames % 60 === 1) document.getElementById('hud').textContent = JSON.stringify(status);
}

async function enterXR() {
  try {
    if (!renderer || status.backend === 'none') throw Error('enterXR: the page is not ready');
    if (!navigator.xr) throw Error('enterXR: WebXR is unavailable');
    const gpu = status.backend === 'webgpu';
    // three.js r188 presents a WebGPU backend only through XRGPUBinding. Its examples fall back to a WebGL
    // renderer; the GI cannot run there, so this page refuses instead.
    if (gpu && !('XRGPUBinding' in globalThis)) throw Error('enterXR: XRGPUBinding is missing, the WebGPU XR path cannot start');
    const init = {optionalFeatures: [...(refSpace === 'local-floor' ? ['local-floor'] : []), ...(wantHands ? ['hand-tracking'] : [])]};
    if (gpu) init.requiredFeatures = ['webgpu'];
    const session = await navigator.xr.requestSession('immersive-vr', init);
    const floor = refSpace === 'local-floor' && session.enabledFeatures?.includes('local-floor') === true;
    renderer.xr.setReferenceSpaceType(floor ? 'local-floor' : 'local');
    status.xr.referenceSpace.active = floor ? 'local-floor' : 'local';
    status.xr.hands.enabled = wantHands && session.enabledFeatures?.includes('hand-tracking') === true;
    rig.position.y = floor ? 0 : EYE;
    session.addEventListener('end', () => {
      rig.position.y = 0;
      camera.position.set(0, EYE, 0);
      camera.quaternion.identity();
      resize();
    });
    await renderer.xr.setSession(session);
  } catch (e) {
    fail(e);
    throw e;
  }
}

function exitXR() {
  return renderer?.xr.getSession()?.end();
}

function resize() {
  if (renderer.xr.isPresenting) return;
  camera.aspect = innerWidth / innerHeight;
  camera.updateProjectionMatrix();
  renderer.setSize(innerWidth, innerHeight);
}

async function main() {
  const requiredLimits = {};
  if (api === 'webgpu') {
    const adapter = await navigator.gpu?.requestAdapter({powerPreference: 'high-performance'});
    if (!adapter) throw Error('WebGPU is unavailable (no adapter); the GI has no WebGL path');
    // As the PR's example: its tracing passes can bind more storage buffers than the default 8 (here: 7).
    for (const name of ['maxStorageBuffersPerShaderStage', 'maxStorageBufferBindingSize', 'maxBufferSize']) requiredLimits[name] = adapter.limits[name];
  }
  // multiview: three uses it on its WebGL2 backend when the context offers OVR_multiview2 and the browser has
  // WebXR layers. On the WebGPU backend r188 warns and turns it off; the request is made all the same, so a
  // three build with WebGPU multiview picks it up, and status.xr.multiview.active says which it was.
  renderer = new THREE.WebGPURenderer({antialias: false, forceWebGL: api === 'webgl2', multiview: wantMultiview, requiredLimits,
    powerPreference: 'high-performance'});
  renderer.outputColorSpace = THREE.LinearSRGBColorSpace;   // see finish()
  renderer.setPixelRatio(1);
  renderer.setSize(innerWidth, innerHeight);
  renderer.xr.enabled = true;
  renderer.xr.setFramebufferScaleFactor(cfg.xrScale);
  // r188 does not pass the framebuffer scale to the WebGPU projection layer; do it here.
  const binding = globalThis.XRGPUBinding?.prototype;
  if (binding?.createProjectionLayer) {
    const create = binding.createProjectionLayer;
    binding.createProjectionLayer = function (init) { return create.call(this, {scaleFactor: cfg.xrScale, ...init}); };
  }
  await renderer.init();
  status.backend = status.xr.api = renderer.backend.isWebGPUBackend ? 'webgpu' : 'webgl2';
  if (status.backend !== api) throw Error(`the renderer came up on ${status.backend}, not ${api}; refusing the fallback`);
  renderer.backend.device?.addEventListener('uncapturederror', e => fail(e.error?.message));
  const lost = renderer.onDeviceLost;
  renderer.onDeviceLost = info => { fail(`device lost: ${info.message}`); lost.call(renderer, info); };
  document.body.prepend(renderer.domElement);

  // CommonJS + WebAssembly: Rapier's CommonJS build carries its wasm as base64 and instantiates it in init().
  await pacificRequire.preload([RAPIER_URL], {'@dimforge/rapier3d-compat': RAPIER_URL});
  const RAPIER = pacificRequire('@dimforge/rapier3d-compat');
  await RAPIER.init();
  // version() is answered by the wasm module; steps and ballY below come from it too.
  status.physics = {commonjs: pacificRequire.loaded().map(url => url.split('/vendor/')[1]), wasmVersion: RAPIER.version(), steps: 0, ballY: null};

  buildScene(RAPIER);
  if (wantHands) await buildHands();
  if (useGI) await buildGI();
  else {
    // api=webgl2 or gi=0: flat ambient in place of the cascades.
    status.gi = api === 'webgl2' ? 'disabled (webgl2: the cascades need WebGPU compute)' : 'disabled (gi=0)';
    // For the emulator: IWER's XRWebGLLayer has a null framebuffer, which r188's WebGL backend cannot use
    // as the WeakMap key of its draw-buffer cache.
    if (renderer.backend.state?.currentDrawbuffers) renderer.backend.state.currentDrawbuffers = new Map();
    for (const material of lit) material.emissiveNode = materialEmissive.add(materialColor.mul(0.3));
  }
  addEventListener('resize', resize);
  document.getElementById('enter-xr').addEventListener('click', () => enterXR().catch(() => {}));
  last = performance.now();
  renderer.setAnimationLoop(frame);
}

main().catch(fail);
