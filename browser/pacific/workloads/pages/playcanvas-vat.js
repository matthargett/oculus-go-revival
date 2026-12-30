// SPDX-License-Identifier: BSD-3-Clause
// PlayCanvas vertex-animation-texture (VAT) crowd as an offline WebXR workload.
//
// Adapted from the engine example animation/vat-characters (PlayCanvas 2.25.0, MIT). The crowd is one
// instanced draw: a world matrix and a fractional frame index per character, with positions and
// normals fetched from an RGBA16U texture in the vertex shader. The viewer stands in the crowd. The
// trigger ray-picks a character or the ground and throws a ball simulated by Jolt Physics (WebAssembly).
// A gamepad (meant for a Sony DualSense paired to the headset) can do the same next to the controller:
// left stick glides, cross or a full R2 pull selects, the R2 travel sets the crowd's tempo. ?pad=off
// leaves the Gamepad API alone; ?pad=hid adds an opt-in WebHID route to the adaptive triggers.
// Character: "Low Poly Lumberjack" by Daz, CC BY 4.0, https://sketchfab.com/3d-models/a93a29105fc44bf594f8100b7726bcec
import * as pc from 'playcanvas';
import {VatCharacters} from '../vendor/playcanvas/2.25.0/scripts/esm/vat/vat-characters.mjs';
import {writeContainer} from '../vendor/playcanvas/2.25.0/scripts/esm/vat/vat-data.mjs';

const ASSETS = '../vendor/playcanvas/2.25.0/assets/';
const JOLT = '../vendor/jolt-physics/1.1.2/dist/jolt-physics.wasm.js';

// characters; sun shadow map size (0 = no shadows) and cascades; image based light on the ground; MSAA
const LOADS = {
  low: {count: 200, shadow: 0, cascades: 1, ibl: false, antialias: false},
  mid: {count: 600, shadow: 1024, cascades: 1, ibl: true, antialias: false},
  high: {count: 2000, shadow: 2048, cascades: 2, ibl: true, antialias: true},
};

const query = new URLSearchParams(location.search);
const number = (name, fallback, min, max) => {
  const value = parseFloat(query.get(name));
  return Number.isFinite(value) ? Math.min(max, Math.max(min, value)) : fallback;
};
const api = query.get('api') === 'webgl2' ? 'webgl2' : 'webgpu';
const load = query.get('load') in LOADS ? query.get('load') : 'low';
const preset = LOADS[load];
const count = Math.round(number('count', preset.count, 1, 10000));
const xrScale = number('scale', 1, 0.25, 2);      // XR framebuffer scale, 1 = the runtime's recommended size
const foveation = number('ffr', -1, 0, 1);        // fixed foveation level, left to the runtime when absent
const padMode = ['off', 'hid'].includes(query.get('pad')) ? query.get('pad') : 'auto';
// mv=1 asks for multiview, hands=1 for hand tracking (optional), ref picks the reference space.
const wantMultiview = query.get('mv') === '1', wantHands = query.get('hands') === '1';
const refSpace = query.get('ref') === 'local' ? 'local' : 'local-floor';

const noPad = () => ({connected: false, index: -1, id: '', vendor: '', product: '', isDualSense: false, edge: false,
  mapping: '', buttons: 0, axes: 0, effects: [], adaptiveTriggers: 'unavailable',
  how: padMode === 'off' ? 'pad=off' : 'no gamepad', r2: 0});   // r2: the analogue trigger now
const status = {api, backend: '', load, frames: 0, xrFrames: 0, selects: 0, errors: [],
  count, drawCalls: 0, wasm: '', wasmSteps: 0, space: '', request: null, padSelects: 0,
  // haptics.path: 'adaptive-api' | 'trigger-rumble' | 'dual-rumble' | 'webhid' | 'none'
  // r2Max and glided (metres the left stick moved the rig) show that the analogue inputs arrived.
  gamepad: {mode: padMode, pads: 0, ...noPad(), r2Max: 0, glided: 0,
    haptics: {path: 'none', calls: 0, ok: 0, failed: 0, last: ''}},
  // PlayCanvas 2.25.0 has no single-pass multiview: on WebGL2 it draws each eye into its half of the frame
  // buffer, on WebGPU it repeats its passes for each view (FramePassMultiView). mv=1 therefore changes nothing
  // in the engine today; `active` is read from what the browser was asked for (status.xr.seen), so an engine
  // build that draws both views in one pass shows up here without a change to this page.
  xr: {api: '', multiview: {requested: wantMultiview, active: false, engine: 'PlayCanvas 2.25.0 draws one view per pass'},
    hands: {requested: wantHands, enabled: false, tracked: 0}, referenceSpace: {requested: refSpace, active: ''},
    seen: globalThis.__pacificXR?.status ?? null}};
const fail = (error) => {
  const text = String(error?.message ?? error).slice(0, 200);
  if (status.errors.length < 16 && !status.errors.includes(text)) status.errors.push(text);
};
addEventListener('error', event => fail(event.message));
addEventListener('unhandledrejection', event => fail(event.reason));
const workload = globalThis.__pacificWorkload = {ready: false, status,
  enterXR: () => Promise.reject(Error('not ready')), exitXR: () => Promise.resolve()};

// Fixed seed (mulberry32), so every run lays the crowd out the same way.
let seed = number('seed', 1, 0, 0xffffffff) >>> 0;
const random = () => {
  seed = seed + 0x6D2B79F5 | 0;
  let t = Math.imul(seed ^ seed >>> 15, 1 | seed);
  t = t + Math.imul(t ^ t >>> 7, 61 | t) ^ t;
  return ((t ^ t >>> 14) >>> 0) / 4294967296;
};

const TAU = Math.PI * 2;
const EYE = 1.6;                                            // standing eye height, metres
const HEIGHT = 1.8;                                         // the baked character is one unit tall
const AREA = Math.max(20, Math.sqrt(count / 0.25));         // side of the square the crowd walks in
const HALF = AREA / 2;
const REACH = 15;                                           // furthest ground point the ray can choose
const WANDER = 0, POSE = 1, SEEK = 2, FLEE = 3;             // what a character is doing

// What a Gamepad is, from the Gamepad API alone. Chromium writes the USB ids into Gamepad.id on every
// platform, Android included: "<name> (STANDARD GAMEPAD Vendor: 054c Product: 0ce6)"; Firefox writes
// "054c-0ce6-<name>"; Safari gives a name only. No browser has an adaptive-trigger effect today
// (GamepadHapticEffectType is "dual-rumble" and "trigger-rumble"), so one is recognised by capability:
// any other trigger effect a pad lists in vibrationActuator.effects. Failing that, WebHID output
// reports are the only way to the triggers.
function describePad(pad) {
  const id = String(pad.id ?? '');
  const ids = /Vendor:\s*([0-9a-f]{4})\s+Product:\s*([0-9a-f]{4})/i.exec(id) ?? /^([0-9a-f]{4})-([0-9a-f]{4})-/i.exec(id);
  const hex = (value, text) => (Number.isInteger(value) ? value.toString(16).padStart(4, '0') : (text ?? '').toLowerCase());
  const vendor = hex(pad.vendorId, ids?.[1]), product = hex(pad.productId, ids?.[2]);   // attributes of w3c/gamepad#202
  const isDualSense = vendor ? vendor === '054c' && (product === '0ce6' || product === '0df2') : /dualsense/i.test(id);
  const edge = isDualSense && (vendor ? product === '0df2' : /edge/i.test(id));
  const actuator = pad.vibrationActuator;
  const effects = actuator ? [...(actuator.effects ?? (actuator.type === 'dual-rumble' ? ['dual-rumble'] : []))] : [];
  const adaptive = effects.find(effect => /adaptive|trigger-(?!rumble)/.test(effect)) ?? '';
  const listed = `vibrationActuator${actuator ? `.effects [${effects}]` : ' is null'}`;
  let adaptiveTriggers = 'unavailable', how = `not a DualSense; ${listed}`;
  if (adaptive) {
    adaptiveTriggers = 'api';
    how = `vibrationActuator.effects lists "${adaptive}"`;
  } else if (isDualSense && typeof navigator.hid?.requestDevice === 'function') {
    adaptiveTriggers = 'webhid-unconfirmed';
    how = `no adaptive-trigger effect (${listed}); navigator.hid exists but may have no backend (Android before 17); tried only with ?pad=hid after a click`;
  } else if (isDualSense) {
    how = `no adaptive-trigger effect (${listed}) and no navigator.hid`;
  }
  return {adaptive, info: {connected: true, index: pad.index ?? -1, id, vendor, product, isDualSense, edge,
    mapping: pad.mapping ?? '', buttons: pad.buttons?.length ?? 0, axes: pad.axes?.length ?? 0, effects, adaptiveTriggers, how}};
}

// The XrManager always adds 'hand-tracking' to optionalFeatures and makes the reference space a
// required feature, with no option to change either. The workload contract allows only an optional
// 'local-floor' (plus 'webgpu' when the WebGPU backend needs it, and 'hand-tracking' with hands=1),
// so the request is normalised here, where it leaves the engine. A runtime without local-floor then
// gets 'local' and a raised rig.
let seated = false;
if (navigator.xr) {
  const xr = navigator.xr, request = xr.requestSession.bind(xr);
  xr.requestSession = (mode, init = {}) => {
    if (mode !== 'immersive-vr') return request(mode, init);
    const asked = init.requiredFeatures ?? [];
    status.request = {requiredFeatures: asked.filter(feature => feature === 'webgpu'),
      optionalFeatures: [...(asked.includes('local-floor') ? ['local-floor'] : []), ...(wantHands ? ['hand-tracking'] : [])]};
    seated = !asked.includes('local-floor');
    return request(mode, status.request).then((session) => {
      status.xr.hands.enabled = wantHands && session.enabledFeatures?.includes('hand-tracking') === true;
      const space = session.requestReferenceSpace.bind(session);
      session.requestReferenceSpace = type => space(type).catch((error) => {
        if (type !== 'local-floor') throw error;
        seated = true;
        return space('local');
      });
      return session;
    });
  };
}

// The baked container declares its 236k texels as a 4096 x 58 texture. The format addresses texels by
// a flat index wrapped at a power-of-two width, so the same bytes can be declared 2048 wide instead,
// which keeps every texture of this page within 2048 px.
function rewrapVat(buffer, maxWidth = 2048) {
  const view = new DataView(buffer), jsonLength = view.getUint32(12, true);
  const json = JSON.parse(new TextDecoder().decode(new Uint8Array(buffer, 20, jsonLength)));
  const {width, height} = json.texture;
  if (width <= maxWidth) return buffer;
  json.texture.width = maxWidth;
  json.texture.height = height * width / maxWidth;
  return writeContainer(json, new Uint8Array(buffer, 28 + jsonLength, view.getUint32(20 + jsonLength, true)));
}

async function main() {
  const canvas = document.getElementById('canvas'), button = document.getElementById('enter-xr');
  // Test only: ?test=dualsense puts a scripted virtual gamepad behind navigator.getGamepads().
  if (/^dualsense/.test(query.get('test') ?? '')) {
    await new Promise((resolve) => {
      const script = document.createElement('script');
      script.src = 'fixtures/virtual-dualsense.js';
      script.onload = script.onerror = resolve;
      document.head.append(script);
    });
  }
  // The physics glue is an ES module that streams and instantiates its own .wasm; fetch it alongside the assets.
  const joltLoading = import(JOLT).then(module => module.default());
  joltLoading.catch(() => {});

  const device = await pc.createGraphicsDevice(canvas, {deviceTypes: [api], antialias: preset.antialias});
  status.backend = status.xr.api = device.deviceType;
  // createGraphicsDevice always appends WebGL2 to the list it tries, so a missing WebGPU shows up here.
  if (device.deviceType !== api) fail(`api=${api} is not available here: the engine fell back to ${device.deviceType}`);

  const options = new pc.AppOptions();
  options.graphicsDevice = device;
  options.xr = pc.XrManager;
  options.componentSystems = [pc.RenderComponentSystem, pc.CameraComponentSystem, pc.LightComponentSystem,
    pc.ScriptComponentSystem];
  options.resourceHandlers = [pc.TextureHandler, pc.BinaryHandler];
  const app = new pc.AppBase(canvas);
  app.init(options);
  app.setCanvasFillMode(pc.FILLMODE_FILL_WINDOW);
  app.setCanvasResolution(pc.RESOLUTION_AUTO);
  addEventListener('resize', () => app.resizeCanvas());

  const assets = {
    sky: new pc.Asset('sky', 'texture', {url: `${ASSETS}cubemaps/table-mountain-env-atlas.png`},
      {type: pc.TEXTURETYPE_RGBP, mipmaps: false}),
    ground: new pc.Asset('ground', 'texture', {url: `${ASSETS}textures/coast_sand_rocks_02_diff_1k.jpg`}, {srgb: true}),
    vat: new pc.Asset('lumberjack', 'binary', {url: `${ASSETS}vat/lumberjack.vat`}),
  };
  await new Promise((resolve, reject) => {
    new pc.AssetListLoader(Object.values(assets), app.assets).load(error => (error ? reject(Error(error)) : resolve()));
  });
  app.start();

  // Sky, sun and ground as in the example. At load=low the ground takes a flat ambient instead of the
  // environment atlas, and nothing casts shadows.
  app.scene.envAtlas = assets.sky.resource;
  app.scene.skyboxMip = 2;
  app.scene.skyboxIntensity = 0.7;
  app.scene.exposure = 1.2;
  app.scene.ambientLight = preset.ibl ? new pc.Color(0.15, 0.16, 0.2) : new pc.Color(0.38, 0.4, 0.46);

  const groundSize = Math.max(200, AREA * 3);
  const groundMaterial = new pc.StandardMaterial();
  groundMaterial.diffuseMap = assets.ground.resource;
  groundMaterial.diffuseMapTiling.set(groundSize / 15, groundSize / 15);
  groundMaterial.diffuseMap.addressU = groundMaterial.diffuseMap.addressV = pc.ADDRESS_REPEAT;
  groundMaterial.gloss = 0.2;
  groundMaterial.metalness = 0;
  groundMaterial.useMetalness = true;
  groundMaterial.useSkybox = preset.ibl;
  groundMaterial.update();
  const ground = new pc.Entity('ground');
  ground.addComponent('render', {type: 'plane', material: groundMaterial, castShadows: false});
  ground.setLocalScale(groundSize, 1, groundSize);
  app.root.addChild(ground);

  const sun = new pc.Entity('sun');
  sun.addComponent('light', {type: 'directional', color: new pc.Color(1, 0.95, 0.85), intensity: 2,
    castShadows: preset.shadow > 0, shadowResolution: preset.shadow || 256, numCascades: preset.cascades,
    shadowType: preset.cascades > 1 ? pc.SHADOW_PCF3_32F : pc.SHADOW_PCF1_16F,
    shadowDistance: 30, shadowBias: 0.2, normalOffsetBias: 0.05});
  sun.setEulerAngles(45, 30, 0);
  app.root.addChild(sun);

  // In XR the camera follows the head relative to its parent, so the rig is what the touchpad moves.
  const rig = new pc.Entity('rig');
  app.root.addChild(rig);
  const camera = new pc.Entity('camera');
  camera.addComponent('camera', {clearColor: new pc.Color(0.4, 0.45, 0.5), toneMapping: pc.TONEMAP_ACES,
    nearClip: 0.1, farClip: 300});
  rig.addChild(camera);
  const standInline = () => {
    const p = rig.getLocalPosition();
    rig.setLocalPosition(p.x, 0, p.z);
    camera.setLocalPosition(0, EYE, 0);
    camera.setLocalEulerAngles(-4, 0, 0);
  };
  standInline();

  // Helpers: the controller ray and the chosen spot (unlit), and the balls thrown at it (sun and flat ambient).
  const plain = (r, g, b, lit) => {
    const material = new pc.StandardMaterial();
    material.useLighting = lit;
    material.useSkybox = false;
    (lit ? material.diffuse : material.emissive).set(r, g, b);
    if (!lit) material.diffuse.set(0, 0, 0);
    material.update();
    return material;
  };
  const prop = (name, type, material, x, y, z) => {
    const entity = new pc.Entity(name);
    entity.addComponent('render', {type, material, castShadows: false, receiveShadows: false});
    entity.setLocalScale(x, y, z);
    entity.enabled = false;
    app.root.addChild(entity);
    return entity;
  };
  const pointer = prop('pointer', 'box', plain(0.9, 0.9, 1, false), 0.006, 0.006, 3);
  const marker = prop('marker', 'cylinder', plain(1, 0.55, 0.1, false), 0.06, 3, 0.06);

  // ----- the crowd -----
  const crowd = new pc.Entity('crowd');
  crowd.addComponent('script');
  app.root.addChild(crowd);
  const characters = crowd.script.create(VatCharacters, {properties: {castShadows: preset.shadow > 0, light: sun,
    ambientSky: new pc.Color(0.45, 0.5, 0.62), ambientGround: new pc.Color(0.34, 0.29, 0.22)}});
  await characters.setData(rewrapVat(assets.vat.resource));
  characters.count = count;

  const walkClip = Math.max(0, characters.getAnimationIndex('Walk'));
  const poseClip = Math.max(0, characters.getAnimationIndex('Poses'));
  const poseLength = characters.animations[poseClip].duration;
  const px = new Float32Array(count), pz = new Float32Array(count), heading = new Float32Array(count);
  const turn = new Float32Array(count), speed = new Float32Array(count), size = new Float32Array(count);
  const tx = new Float32Array(count), tz = new Float32Array(count), until = new Float32Array(count);
  const state = new Uint8Array(count);
  const position = new pc.Vec3();
  let time = 0, tempo = 1;                                  // tempo: 1, or up to 2 with the gamepad's R2

  for (let i = 0; i < count; i++) {
    heading[i] = random() * TAU;
    turn[i] = (random() - 0.5) * 0.6;
    speed[i] = 1.4 + random() * 0.8;
    do {                                                    // nobody starts on top of the viewer
      px[i] = (random() - 0.5) * AREA;
      pz[i] = (random() - 0.5) * AREA;
    } while (px[i] * px[i] + pz[i] * pz[i] < 2.25);
    size[i] = HEIGHT * (0.9 + random() * 0.2);
    until[i] = Infinity;
    // playback follows the walking speed to limit foot sliding; a random start keeps the crowd out of step
    characters.setAnimation(i, walkClip, speed[i] * 0.75, true, random() * 10);
    characters.setScale(i, size[i]);
    characters.setPosition(i, position.set(px[i], 0, pz[i]));
    characters.setEulerAngles(i, 0, heading[i] * pc.math.RAD_TO_DEG, 0);
  }

  const setState = (i, next, seconds) => {
    const previous = state[i], rate = speed[i] * 0.75 * (next === FLEE ? 2 : 1) * tempo;
    state[i] = next;
    until[i] = time + seconds;
    if (next === previous) return;
    if (next === POSE) characters.setAnimation(i, poseClip, 1, true, (i * 0.618 % 1) * poseLength);
    else if (previous === POSE) characters.setAnimation(i, walkClip, rate, true, i * 0.618 % 1);
    else characters.setSpeed(i, rate);
  };
  const setTempo = (next) => {
    if (next === tempo) return;
    tempo = next;
    for (let i = 0; i < count; i++) {
      if (state[i] !== POSE) characters.setSpeed(i, speed[i] * 0.75 * (state[i] === FLEE ? 2 : 1) * tempo);
    }
  };

  app.on('update', (dt) => {
    time += dt;
    const viewer = rig.getLocalPosition();
    for (let i = 0; i < count; i++) {
      if (state[i] !== WANDER && time > until[i]) setState(i, WANDER, Infinity);
      const doing = state[i];
      if (doing === POSE) continue;
      let x = px[i], z = pz[i], h = heading[i], pace = speed[i] * tempo;
      if (doing === SEEK) {
        const dx = tx[i] - x, dz = tz[i] - z;
        if (dx * dx + dz * dz < 0.36) {                     // arrived: stand around for a while
          setState(i, POSE, 4);
          continue;
        }
        let bend = Math.atan2(dx, dz) - h;
        bend -= Math.round(bend / TAU) * TAU;
        h += Math.max(-5 * dt, Math.min(5 * dt, bend));
      } else if (doing === FLEE) {
        pace *= 2;
      } else {
        h += turn[i] * dt;
      }
      x += Math.sin(h) * pace * dt;
      z += Math.cos(h) * pace * dt;
      if (Math.abs(x) > HALF || Math.abs(z) > HALF) {       // at the edge, head back in
        h = Math.atan2(-x, -z) + turn[i];
        x = Math.max(-HALF, Math.min(HALF, x));
        z = Math.max(-HALF, Math.min(HALF, z));
      }
      const vx = x - viewer.x, vz = z - viewer.z, d2 = vx * vx + vz * vz;
      if (d2 < 1.44) {                                      // walk around the viewer, not through them
        const k = 1.2 / Math.sqrt(d2 || 1e-6);
        x = viewer.x + vx * k;
        z = viewer.z + vz * k;
      }
      px[i] = x; pz[i] = z; heading[i] = h;
      characters.setPosition(i, position.set(x, 0, z));
      characters.setEulerAngles(i, 0, h * pc.math.RAD_TO_DEG, 0);
    }
  });

  // ----- WebAssembly: a few Jolt bodies, stepped at 30 Hz and only while one of them is awake -----
  // Without it the page still runs, and says so in status.errors.
  const from = new pc.Vec3(), velocity = new pc.Vec3();
  let throwBall = () => {}, ballFlying = () => false;
  const startPhysics = async () => {
    const Jolt = await joltLoading;
    const pairs = new Jolt.ObjectLayerPairFilterTable(2);     // layer 0 static, layer 1 moving
    pairs.EnableCollision(0, 1);
    pairs.EnableCollision(1, 1);
    const layers = new Jolt.BroadPhaseLayerInterfaceTable(2, 2);
    layers.MapObjectToBroadPhaseLayer(0, new Jolt.BroadPhaseLayer(0));
    layers.MapObjectToBroadPhaseLayer(1, new Jolt.BroadPhaseLayer(1));
    const settings = new Jolt.JoltSettings();
    settings.mMaxBodies = 64;
    settings.mMaxBodyPairs = 512;
    settings.mMaxContactConstraints = 256;
    settings.mObjectLayerPairFilter = pairs;
    settings.mBroadPhaseLayerInterface = layers;
    settings.mObjectVsBroadPhaseLayerFilter = new Jolt.ObjectVsBroadPhaseLayerFilterTable(layers, 2, pairs, 2);
    const jolt = new Jolt.JoltInterface(settings);
    Jolt.destroy(settings);
    const bodies = jolt.GetPhysicsSystem().GetBodyInterface();
    const v3 = new Jolt.Vec3(0, 0, 0), zero = new Jolt.Vec3(0, 0, 0), r3 = new Jolt.RVec3(0, 0, 0);
    const upright = new Jolt.Quat(0, 0, 0, 1);
    const createBody = (shape, motion, layer, y, tune) => {
      r3.Set(0, y, 0);
      const creation = new Jolt.BodyCreationSettings(shape, r3, upright, motion, layer);
      tune?.(creation);
      const body = bodies.CreateBody(creation);
      Jolt.destroy(creation);
      return body;
    };
    v3.Set(groundSize / 2, 0.5, groundSize / 2);
    bodies.AddBody(createBody(new Jolt.BoxShape(v3, 0.05), Jolt.EMotionType_Static, 0, -0.5).GetID(),
      Jolt.EActivation_DontActivate);

    const STEP = 1 / 30, RADIUS = 0.3;
    const ballShape = new Jolt.SphereShape(RADIUS), ballMaterial = plain(0.9, 0.15, 0.1, true);
    const balls = [0, 1, 2].map((n) => {
      const body = createBody(ballShape, Jolt.EMotionType_Dynamic, 1, -10, (creation) => {
        creation.mRestitution = 0.45;
        creation.mFriction = 0.8;
        creation.mLinearDamping = 0.6;
        creation.mAngularDamping = 1.5;
      });
      return {body, id: body.GetID(), added: false, before: new pc.Vec3(), now: new pc.Vec3(),
        entity: prop(`ball${n}`, 'sphere', ballMaterial, RADIUS * 2, RADIUS * 2, RADIUS * 2)};
    });
    const heap = Jolt.JoltInterface.prototype;
    status.wasm = `jolt-physics 1.1.2 instantiated, ${heap.sGetTotalMemory() >> 20} MiB linear memory, ` +
      `${heap.sGetTotalMemory() - heap.sGetFreeMemory() >> 20} MiB in use`;

    let nextBall = 0, lastThrow = 0, accumulator = 0;
    throwBall = (at, speedVector) => {
      const ball = balls[nextBall++ % balls.length];
      if (!ball.added) bodies.AddBody(ball.id, Jolt.EActivation_Activate);
      ball.added = ball.entity.enabled = true;
      r3.Set(at.x, at.y, at.z);
      bodies.SetPosition(ball.id, r3, Jolt.EActivation_Activate);
      v3.Set(speedVector.x, speedVector.y, speedVector.z);
      bodies.SetLinearAndAngularVelocity(ball.id, v3, zero);
      ball.before.copy(at);
      ball.now.copy(at);
      lastThrow = time;
    };
    ballFlying = () => balls.some(ball => ball.added && ball.now.y > 0.45 && ball.body.IsActive());
    // Characters run from a ball that bounces or rolls past, unless they are on their way somewhere.
    const scatter = (ball) => {
      if (ball.now.y > 1 || ball.body.GetLinearVelocity().LengthSq() < 1) return;
      for (let i = 0; i < count; i++) {
        const dx = px[i] - ball.now.x, dz = pz[i] - ball.now.z;
        if (state[i] !== SEEK && dx * dx + dz * dz < 4) {
          heading[i] = Math.atan2(dx, dz);
          setState(i, FLEE, 1.5);
        }
      }
    };
    app.on('update', (dt) => {
      if (time - lastThrow > 5) {                             // nobody is throwing: lob one across the view
        const viewer = rig.getLocalPosition(), side = random() < 0.5 ? -1 : 1;
        from.set(viewer.x - 10 * side, 4, viewer.z - 6 - random() * 4);
        throwBall(from, velocity.set((6 + random() * 3) * side, 1, 0));
      }
      accumulator = Math.min(accumulator + dt, 2 * STEP);
      while (accumulator >= STEP) {
        accumulator -= STEP;
        let awake = false;
        for (const ball of balls) awake ||= ball.added && ball.body.IsActive();
        if (!awake) continue;
        jolt.Step(STEP, 1);
        status.wasmSteps++;
        for (const ball of balls) {
          if (!ball.added) continue;
          const p = ball.body.GetPosition();
          ball.before.copy(ball.now);
          ball.now.set(p.GetX(), p.GetY(), p.GetZ());
          if (ball.body.IsActive()) scatter(ball);
        }
      }
      for (const ball of balls) {
        if (ball.added) ball.entity.setPosition(position.lerp(ball.before, ball.now, accumulator / STEP));
      }
    });
  };
  await startPhysics().catch(fail);

  // ----- controller: the trigger picks along the target ray, the touchpad glides the rig -----
  const ray = new pc.Ray(), box = new pc.BoundingBox(), floor = new pc.Plane(pc.Vec3.UP, 0);
  const hit = new pc.Vec3(), spot = new pc.Vec3();
  // A select along a ray, from the XR controller (strength 1) or from the gamepad.
  const act = (start, along, strength) => {
    ray.set(start, along);
    const origin = ray.origin, direction = ray.direction;
    // the ground, or the point REACH metres along the ray's heading when it points over the horizon
    let nearest = Infinity;
    if (floor.intersectsRay(ray, spot) && Math.hypot(spot.x - origin.x, spot.z - origin.z) <= REACH) {
      nearest = spot.distance(origin);
    } else {
      const flatLength = Math.hypot(direction.x, direction.z) || 1;
      spot.set(origin.x + direction.x / flatLength * REACH, 0, origin.z + direction.z / flatLength * REACH);
    }
    spot.x = Math.max(-HALF, Math.min(HALF, spot.x));
    spot.z = Math.max(-HALF, Math.min(HALF, spot.z));
    // the nearest character in front of that: a box per character, narrower than the baked bounds
    // because those include the outstretched arms of the A-pose
    const bounds = characters.characterBounds;
    let picked = -1;
    for (let i = 0; i < count; i++) {
      box.center.set(px[i], bounds.center.y * size[i], pz[i]);
      box.halfExtents.set(bounds.halfExtents.x * 0.5 * size[i], bounds.halfExtents.y * size[i],
        bounds.halfExtents.z * 0.5 * size[i]);
      if (!box.intersectsRay(ray, hit)) continue;
      const distance = hit.distance(origin);
      if (distance < nearest) {
        nearest = distance;
        picked = i;
      }
    }
    if (picked >= 0) {                                      // a character: it and its neighbours stop and pose
      spot.set(px[picked], 0, pz[picked]);
      for (let i = 0; i < count; i++) {
        if (Math.hypot(px[i] - spot.x, pz[i] - spot.z) < 3) setState(i, POSE, 5);
      }
    } else {                                                // the ground: everyone nearby gathers there
      for (let i = 0; i < count; i++) {
        if (Math.hypot(px[i] - spot.x, pz[i] - spot.z) > 8) continue;
        const angle = i * 2.4, ring = 0.8 + (i % 5) * 0.4;
        tx[i] = spot.x + Math.sin(angle) * ring;
        tz[i] = spot.z + Math.cos(angle) * ring;
        setState(i, SEEK, 12);
      }
    }
    marker.setPosition(spot.x, 1.5, spot.z);
    marker.enabled = true;
    throwBall(from.copy(direction).mulScalar(0.25).add(origin),
      velocity.copy(direction).mulScalar(9 * strength).add(pc.Vec3.UP));
  };
  app.xr.input.on('select', (source) => {
    act(source.getOrigin(), source.getDirection(), 1);
    status.selects++;
  });
  // glide where `direction` points: up on the touchpad or stick is forwards (-y), right is +x
  const glide = (direction, x, y, dt) => {
    if (Math.hypot(x, y) < 0.15) return;
    const length = Math.hypot(direction.x, direction.z) || 1, fx = direction.x / length, fz = direction.z / length;
    const p = rig.getLocalPosition(), limit = HALF - 2, step = 1.5 * dt;
    rig.setLocalPosition(pc.math.clamp(p.x + (-fx * y - fz * x) * step, -limit, limit), p.y,
      pc.math.clamp(p.z + (-fz * y + fx * x) * step, -limit, limit));
  };

  app.on('update', (dt) => {
    const source = app.xr.active ? app.xr.input.inputSources[0] : null;
    pointer.enabled = !!source;
    if (!source) return;
    const origin = source.getOrigin(), direction = source.getDirection();
    pointer.setPosition(position.copy(direction).mulScalar(1.6).add(origin));
    pointer.lookAt(hit.copy(direction).mulScalar(4).add(origin));
    const axes = source.gamepad?.axes;
    if (axes && axes.length >= 2) glide(direction, axes[0], axes[1], dt);
  });

  // A held controller is a plain box at its grip, whatever its profile: the engine has no controller models
  // and this page fetches none. The engine reads the grip pose of every source each frame anyway.
  const gripMaterial = plain(0.56, 0.64, 0.72, false), gripPool = [];
  app.on('update', () => {
    let used = 0;
    for (const source of app.xr.active ? app.xr.input.inputSources : []) {
      const at = source.grip && !source.hand?.tracking ? source.getPosition() : null;
      if (!at) continue;
      const entity = gripPool[used] ??= prop(`grip${used}`, 'box', gripMaterial, 0.04, 0.05, 0.12);
      entity.setPosition(at);
      entity.setRotation(source.getRotation());
      entity.enabled = true;
      used++;
    }
    for (let i = used; i < gripPool.length; i++) gripPool[i].enabled = false;
  });

  // ----- hands (hands=1): one small sphere per joint the engine tracks (XrHand, XrJoint), as in the
  // engine's own xr-hands example. Nothing is created until a hand is tracked. -----
  const jointMaterial = plain(0.85, 0.64, 0.51, false), jointPool = [];
  app.on('update', () => {
    let used = 0, tracked = 0;
    for (const source of app.xr.active && wantHands ? app.xr.input.inputSources : []) {
      if (!source.hand?.tracking) continue;
      tracked++;
      for (const joint of source.hand.joints) {
        const entity = jointPool[used] ??= prop(`joint${used}`, 'sphere', jointMaterial, 1, 1, 1);
        const size = 2 * (joint.radius || 0.008);
        entity.setLocalScale(size, size, size);
        entity.setPosition(joint.getPosition());
        entity.enabled = true;
        used++;
      }
    }
    for (let i = used; i < jointPool.length; i++) jointPool[i].enabled = false;
    status.xr.hands.tracked = tracked;
    const seen = status.xr.seen;
    status.xr.multiview.active = !!seen && (seen.multiviewPipelines > 0 ||
      seen.output?.textureType === 'texture-array' && seen.multiviewCalls > 0);
  });

  // ----- gamepad: a DualSense (or any standard-mapped pad) next to the XR controller -----
  // It is read through navigator.getGamepads(), where XR input sources never appear, so its selects
  // are counted on their own. pc.GamePads does the polling and the button mapping. Effects go to the
  // browser's actuator directly, because GamePad.pulse() can only play the actuator's own type, and
  // only while an immersive session runs.
  let releaseHaptics = () => {};
  if (padMode !== 'off') {
    const pads = new pc.GamePads(), polled = [], described = new WeakMap();
    const pad = status.gamepad, haptics = pad.haptics;
    let current = null, adaptive = '', held = false, full = false, level = -1, levelAt = 0, dirty = false, tick = 0;
    let hid = null;                                         // {device, bluetooth, seq} once ?pad=hid has a device

    const describe = (gamepad) => {
      let entry = described.get(gamepad);
      if (entry?.info.id !== gamepad.pad.id) described.set(gamepad, entry = describePad(gamepad.pad));
      return entry;
    };
    const call = (run) => {                                 // one effect call, counted when it settles
      haptics.calls++;
      let result;
      try { result = run(); } catch (error) { result = Promise.reject(error); }
      Promise.resolve(result).then((value) => {
        haptics.last = String(value ?? 'sent');
        if (value === undefined || value === 'complete' || value === 'preempted') haptics.ok++; else haptics.failed++;
      }, (error) => {
        haptics.failed++;
        haptics.last = String(error?.name ?? error);
      });
    };
    const play = (type, params) => {
      dirty = true;
      call(() => current.pad.vibrationActuator.playEffect(type, {startDelay: 0, strongMagnitude: 0, weakMagnitude: 0,
        leftTrigger: 0, rightTrigger: 0, ...params}));
    };

    // DualSense output report over WebHID, R2 effect block only. Layout as in Linux hid-playstation.c
    // (v6.12: report 0x02 on USB; 0x31 on Bluetooth with sequence, tag 0x10 and a CRC-32 seeded with
    // 0xa2) and SDL_hidapi_ps5.c (3.2.0: flag 0x04 = right trigger, its 11 bytes at offset 10).
    const crc32 = (bytes) => {
      let crc = ~0;
      for (const byte of bytes) {
        crc ^= byte;
        for (let bit = 0; bit < 8; bit++) crc = crc >>> 1 ^ (crc & 1 ? 0xedb88320 : 0);
      }
      return ~crc >>> 0;
    };
    const hidTrigger = (mode, start, force) => {            // 0x01 constant resistance, 0x05 off
      const common = new Uint8Array(47);
      common[0] = 0x04;
      common.set([mode, start, force], 10);
      if (!hid.bluetooth) return hid.device.sendReport(0x02, common);
      const data = new Uint8Array(77);
      data[0] = hid.seq << 4;
      hid.seq = hid.seq + 1 & 15;
      data[1] = 0x10;
      data.set(common, 2);
      new DataView(data.buffer).setUint32(73, crc32([0xa2, 0x31, ...data.subarray(0, 73)]), true);
      return hid.device.sendReport(0x31, data);
    };

    const path = () => (hid ? 'webhid' : adaptive ? 'adaptive-api' : pad.effects.includes('trigger-rumble') ? 'trigger-rumble' :
      pad.effects.includes('dual-rumble') ? 'dual-rumble' : 'none');
    // R2 resistance where there is a way to set it: stiff while a ball is in the air, light otherwise.
    // Browsers end an effect after at most 5 s, so it is sent again every 2 s.
    const resist = () => {
      const next = ballFlying() ? 0.9 : 0.25;
      if (next === level && time - levelAt < 2) return;
      level = next;
      levelAt = time;
      if (hid) call(() => hidTrigger(0x01, 0, Math.round(next * 255)));
      else play(adaptive, {duration: 3000, rightTrigger: next});
    };
    // Where there is only rumble: one short pulse per throw, in the trigger if the pad has motors there.
    const pulse = (strength) => {
      const magnitude = pc.math.clamp(strength / 1.25, 0.2, 1);
      if (haptics.path === 'trigger-rumble') play('trigger-rumble', {duration: 120, rightTrigger: magnitude});
      else if (haptics.path === 'dual-rumble') play('dual-rumble', {duration: 120, strongMagnitude: 0.5 * magnitude, weakMagnitude: magnitude});
    };
    releaseHaptics = (gone = false) => {                    // on session end, page hide, pad change
      if (hid && level >= 0) call(() => hidTrigger(0x05, 0, 0));
      if (dirty && !gone && current?.pad.vibrationActuator?.reset) call(() => current.pad.vibrationActuator.reset());
      level = -1;
      dirty = false;
    };
    addEventListener('pagehide', () => releaseHaptics());
    pads.on('gamepadconnected', () => { tick = 0; });       // look on the next frame

    const adopt = (next) => {
      if (current) releaseHaptics(!polled.includes(current));
      current = next;
      held = full = false;
      adaptive = next ? describe(next).adaptive : '';
      Object.assign(pad, noPad(), next && describe(next).info);
      if (hid) pad.how += `; WebHID device open (${hid.bluetooth ? 'bluetooth' : 'usb'})`;
      haptics.path = path();
      if (!next) setTempo(1);
    };

    if (padMode === 'hid' && typeof navigator.hid?.requestDevice === 'function') {
      const filters = [{vendorId: 0x054c, productId: 0x0ce6}, {vendorId: 0x054c, productId: 0x0df2}];
      const open = async (device) => {
        if (!device || hid) return;
        if (!device.opened) await device.open();
        hid = {device, seq: 0, bluetooth: device.collections.some(c => c.outputReports?.some(r => r.reportId === 0x31))};
        if (current) adopt(current);
      };
      // Without a prompt: only a device this origin was granted before.
      navigator.hid.getDevices().then(devices => open(devices.find(d => filters.some(f => f.vendorId === d.vendorId &&
        f.productId === d.productId)))).catch(fail);
      navigator.hid.addEventListener?.('disconnect', (event) => {
        if (hid?.device !== event.device) return;
        hid = null;
        level = -1;
        if (current) adopt(current);
      });
      // With a prompt: only from a real click on this button, never from script.
      const pair = document.createElement('button');
      pair.id = 'pair-hid';
      pair.textContent = 'Pair DualSense (WebHID)';
      pair.style.cssText = 'position:fixed;left:140px;bottom:16px;z-index:1;padding:12px 20px;font:16px sans-serif';
      pair.addEventListener('click', (event) => {
        if (event.isTrusted) navigator.hid.requestDevice({filters}).then(devices => open(devices[0])).catch(fail);
      });
      document.body.append(pair);
    }

    app.on('update', (dt) => {
      try {
        if (!current && tick++ % 30) return;                // nothing connected: look every 30th frame
        pads.poll(polled);
        for (let i = pads.current.length - 1; i >= 0; i--) {  // gone without a gamepaddisconnected event
          if (!polled.includes(pads.current[i])) pads.current.splice(i, 1);
        }
        // Prefer a DualSense, then any pad the browser maps to the standard layout. Others (for
        // instance the headset's own controller seen as an Android input device) are left alone.
        let next = null, usable = 0;
        for (const gamepad of polled) {
          if (gamepad.pad.connected === false || gamepad.pad.mapping === 'xr-standard') continue;
          usable++;
          if (describe(gamepad).info.isDualSense ? !(next && describe(next).info.isDualSense) :
            !next && gamepad.pad.mapping === 'standard') next = gamepad;
        }
        pad.pads = usable;
        if (next !== current) adopt(next);
        if (!current) return;

        const r2 = current.getValue(pc.PAD_R_SHOULDER_2);
        pad.r2 = Math.round(r2 * 100) / 100;
        pad.r2Max = Math.max(pad.r2Max, pad.r2);
        setTempo(1 + Math.round(r2 * 8) / 8);
        // aim with the XR controller when there is one, with the head otherwise
        const source = app.xr.active ? app.xr.input.inputSources[0] : null;
        const origin = source ? source.getOrigin() : camera.getPosition();
        const direction = source ? source.getDirection() : camera.forward;
        const before = position.copy(rig.getLocalPosition());
        glide(direction, current.getAxis(pc.PAD_L_STICK_X), current.getAxis(pc.PAD_L_STICK_Y), dt);
        pad.glided = Math.round((pad.glided + before.distance(rig.getLocalPosition())) * 1000) / 1000;
        full = r2 >= (full ? 0.6 : 0.95);
        const down = full || current.isPressed(pc.PAD_FACE_1);
        if (down && !held) {
          const strength = 0.5 + 0.75 * r2;                 // cross alone throws softly, a full pull hard
          act(origin, direction, strength);
          status.padSelects++;
          if (app.xr.active) pulse(strength);
        }
        held = down;
        if (app.xr.active && (hid || adaptive)) resist();
      } catch (error) {
        fail(error);
      }
    });
  }

  // ----- XR session -----
  const handled = new WeakSet();
  app.xr.on('error', (error) => {
    if (!handled.has(error)) fail(error);
  });
  app.xr.on('start', () => {
    const p = rig.getLocalPosition();
    rig.setLocalPosition(p.x, seated ? EYE : 0, p.z);       // a 'local' space has its origin at the head
    status.space = status.xr.referenceSpace.active = seated ? 'local' : 'local-floor';
    if (foveation >= 0) app.xr.fixedFoveation = foveation;
    button.textContent = 'Exit VR';
  });
  app.xr.on('end', () => {
    releaseHaptics();
    standInline();
    marker.enabled = false;
    app.resizeCanvas();
    button.textContent = 'Enter VR';
  });
  const available = () => new Promise((resolve, reject) => {
    if (app.xr.isAvailable(pc.XRTYPE_VR)) return resolve();
    const reason = device.isWebGPU && !globalThis.XRGPUBinding ? ' on WebGPU: this browser has no XRGPUBinding' : '';
    const timer = setTimeout(() => reject(Error(`immersive-vr is not available${reason}`)), 3000);
    app.xr.once(`available:${pc.XRTYPE_VR}`, () => {
      clearTimeout(timer);
      resolve();
    });
  });
  // The inline canvas is capped at maxPixelRatio and the engine applies the same cap to the XR layer;
  // undo that so `scale` is relative to the runtime's recommended framebuffer size.
  const start = space => new Promise((resolve, reject) => {
    camera.camera.startXr(pc.XRTYPE_VR, space, {
      framebufferScaleFactor: xrScale * devicePixelRatio / device.maxPixelRatio,
      callback: (error) => {
        if (!error) return resolve();
        if (typeof error === 'object') handled.add(error);
        reject(error);
      }});
  });
  let entering = null;
  workload.enterXR = () => {
    if (app.xr.active) return Promise.resolve();
    entering ??= available()
      .then(() => (refSpace === 'local' ? start(pc.XRSPACE_LOCAL) : start(pc.XRSPACE_LOCALFLOOR).catch(() => start(pc.XRSPACE_LOCAL))))
      .catch((error) => {
        fail(error);
        throw error;
      })
      .finally(() => { entering = null; });
    return entering;
  };
  workload.exitXR = () => new Promise(resolve => (app.xr.active ? app.xr.end(() => resolve()) : resolve()));
  button.addEventListener('click', () => (app.xr.active ? workload.exitXR() : workload.enterXR()).catch(() => {}));

  app.on('frameend', () => {
    status.frames++;
    if (app.xr.active) status.xrFrames++;
    status.drawCalls = app.stats.drawCalls.total;           // of the frame before this one, both eyes together
    workload.ready = true;
  });
}

main().catch(fail);
