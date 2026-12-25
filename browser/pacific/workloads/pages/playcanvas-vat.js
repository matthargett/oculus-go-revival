// SPDX-License-Identifier: BSD-3-Clause
// PlayCanvas vertex-animation-texture (VAT) crowd as an offline WebXR workload.
//
// Adapted from the engine example animation/vat-characters (PlayCanvas 2.25.0, MIT). The crowd is one
// instanced draw: a world matrix and a fractional frame index per character, with positions and
// normals fetched from an RGBA16U texture in the vertex shader. The viewer stands in the crowd. The
// trigger ray-picks a character or the ground and throws a ball simulated by Jolt Physics (WebAssembly).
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

const status = {api, backend: '', load, frames: 0, xrFrames: 0, selects: 0, errors: [],
  count, drawCalls: 0, wasm: '', wasmSteps: 0, space: '', request: null};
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

// The XrManager always adds 'hand-tracking' to optionalFeatures and makes the reference space a
// required feature, with no option to change either. The workload contract allows only an optional
// 'local-floor' (plus 'webgpu' when the WebGPU backend needs it), so the request is normalised here,
// where it leaves the engine. A runtime without local-floor then gets 'local' and a raised rig.
let seated = false;
if (navigator.xr) {
  const xr = navigator.xr, request = xr.requestSession.bind(xr);
  xr.requestSession = (mode, init = {}) => {
    if (mode !== 'immersive-vr') return request(mode, init);
    const asked = init.requiredFeatures ?? [];
    status.request = {requiredFeatures: asked.filter(feature => feature === 'webgpu'),
      optionalFeatures: asked.includes('local-floor') ? ['local-floor'] : []};
    seated = !asked.includes('local-floor');
    return request(mode, status.request).then((session) => {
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
  // The physics glue is an ES module that streams and instantiates its own .wasm; fetch it alongside the assets.
  const joltLoading = import(JOLT).then(module => module.default());
  joltLoading.catch(() => {});

  const device = await pc.createGraphicsDevice(canvas, {deviceTypes: [api], antialias: preset.antialias});
  status.backend = device.deviceType;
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
  let time = 0;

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
    const previous = state[i], rate = speed[i] * 0.75 * (next === FLEE ? 2 : 1);
    state[i] = next;
    until[i] = time + seconds;
    if (next === previous) return;
    if (next === POSE) characters.setAnimation(i, poseClip, 1, true, (i * 0.618 % 1) * poseLength);
    else if (previous === POSE) characters.setAnimation(i, walkClip, rate, true, i * 0.618 % 1);
    else characters.setSpeed(i, rate);
  };

  app.on('update', (dt) => {
    time += dt;
    const viewer = rig.getLocalPosition();
    for (let i = 0; i < count; i++) {
      if (state[i] !== WANDER && time > until[i]) setState(i, WANDER, Infinity);
      const doing = state[i];
      if (doing === POSE) continue;
      let x = px[i], z = pz[i], h = heading[i], pace = speed[i];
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
  let throwBall = () => {};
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
  app.xr.input.on('select', (source) => {
    ray.set(source.getOrigin(), source.getDirection());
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
    throwBall(from.copy(direction).mulScalar(0.25).add(origin), velocity.copy(direction).mulScalar(9).add(pc.Vec3.UP));
    status.selects++;
  });

  app.on('update', (dt) => {
    const source = app.xr.active ? app.xr.input.inputSources[0] : null;
    pointer.enabled = !!source;
    if (!source) return;
    const origin = source.getOrigin(), direction = source.getDirection();
    pointer.setPosition(position.copy(direction).mulScalar(1.6).add(origin));
    pointer.lookAt(hit.copy(direction).mulScalar(4).add(origin));
    const axes = source.gamepad?.axes;
    if (!axes || axes.length < 2 || Math.hypot(axes[0], axes[1]) < 0.15) return;
    // glide where the controller points: touchpad up is forwards (-y), right is +x
    const length = Math.hypot(direction.x, direction.z) || 1, fx = direction.x / length, fz = direction.z / length;
    const p = rig.getLocalPosition(), limit = HALF - 2, glide = 1.5 * dt;
    rig.setLocalPosition(pc.math.clamp(p.x + (-fx * axes[1] - fz * axes[0]) * glide, -limit, limit), p.y,
      pc.math.clamp(p.z + (-fz * axes[1] + fx * axes[0]) * glide, -limit, limit));
  });

  // ----- XR session -----
  const handled = new WeakSet();
  app.xr.on('error', (error) => {
    if (!handled.has(error)) fail(error);
  });
  app.xr.on('start', () => {
    const p = rig.getLocalPosition();
    rig.setLocalPosition(p.x, seated ? EYE : 0, p.z);       // a 'local' space has its origin at the head
    status.space = seated ? 'local' : 'local-floor';
    if (foveation >= 0) app.xr.fixedFoveation = foveation;
    button.textContent = 'Exit VR';
  });
  app.xr.on('end', () => {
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
      .then(() => start(pc.XRSPACE_LOCALFLOOR).catch(() => start(pc.XRSPACE_LOCAL)))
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
