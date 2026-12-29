// SPDX-License-Identifier: BSD-3-Clause
// Babylon.js (UMD build, global BABYLON) running Khronos KHR_interactivity test assets next to glTF PBR
// material-extension samples, with image-based lighting, in WebXR. Everything is loaded from ../vendor.
const B = globalThis.BABYLON;
const query = new URLSearchParams(location.search);
const pick = (name, values) => values.includes(query.get(name)) ? query.get(name) : values[0];
const api = pick('api', ['webgpu', 'webgl2']), load = pick('load', ['low', 'mid', 'high']);
const msaa = query.get('msaa') !== '0', scale = Number(query.get('scale')) || 1;
// Transmission renders the opaque scene once more per eye, so it is opt-in at load=low.
const transmission = query.has('transmission') ? query.get('transmission') === '1' : load !== 'low';

// mv=1 asks for multiview, hands=1 for hand tracking (optional, joints drawn by Babylon's own feature),
// ref=local-floor|local picks the reference space. status.xr says what each of them came to.
const wantMultiview = query.get('mv') === '1', wantHands = query.get('hands') === '1';
const refSpace = pick('ref', ['local-floor', 'local']);

const status = {api, backend: '', load, frames: 0, xrFrames: 0, selects: 0, errors: [],
  xr: {api: '', multiview: {requested: wantMultiview, active: false, engine: wantMultiview ? 'not started' : 'not requested'},
    hands: {requested: wantHands, enabled: false, tracked: 0}, referenceSpace: {requested: refSpace, active: ''},
    seen: globalThis.__pacificXR?.status ?? null}};
const workload = globalThis.__pacificWorkload = {ready: false, status, enterXR, exitXR};
const fail = e => { if (status.errors.length < 16) status.errors.push(String(e && e.message || e).slice(0, 200)); };
const note = document.getElementById('note'), button = document.getElementById('enter-xr');

// The graphs use math/random and Babylon ids use Math.random: seed it so every run sees the same sequence.
let seed = 0x9e3779b9;
Math.random = () => {
  let t = seed += 0x6d2b79f5;
  t = Math.imul(t ^ t >>> 15, t | 1); t ^= t + Math.imul(t ^ t >>> 7, t | 61);
  return ((t ^ t >>> 14) >>> 0) / 4294967296;
};

// Every URL Babylon would take from cdn.babylonjs.com or assets.babylonjs.com is redirected to the vendored
// mirror; the KTX2 transcoders default to hard-coded CDN URLs inside the decoder, so they are set one by one.
const vendor = new URL('../vendor/babylon/', location.href).href, cdn = vendor + '9.40.0/';
const tests = vendor + 'interactivity-2df474f/', samples = vendor + 'sample-assets-6927e3f/';
B.Tools.CDNBaseUrl = cdn;
B.SceneLoader.ShowLoadingScreen = false;
Object.assign(B.KhronosTextureContainer2.URLConfig, {
  jsDecoderModule: cdn + 'babylon.ktx2Decoder.js', wasmZSTDDecoder: cdn + 'zstddec.wasm',
  jsMSCTranscoder: cdn + 'ktx2Transcoders/1/msc_basis_transcoder.js',
  wasmMSCTranscoder: cdn + 'ktx2Transcoders/1/msc_basis_transcoder.wasm',
  wasmUASTCToASTC: cdn + 'ktx2Transcoders/1/uastc_astc.wasm', wasmUASTCToBC7: cdn + 'ktx2Transcoders/1/uastc_bc7.wasm',
  wasmUASTCToR8_UNORM: cdn + 'ktx2Transcoders/1/uastc_r8_unorm.wasm',
  wasmUASTCToRG8_UNORM: cdn + 'ktx2Transcoders/1/uastc_rg8_unorm.wasm',
  wasmUASTCToRGBA_SRGB: cdn + 'ktx2Transcoders/1/uastc_rgba8_srgb_v2.wasm',
  wasmUASTCToRGBA_UNORM: cdn + 'ktx2Transcoders/1/uastc_rgba8_unorm_v2.wasm'});
// One decoder worker each: the device has two big cores and 3 GB shared with the system.
B.KhronosTextureContainer2.DefaultNumWorkers = 1;
B.DracoDecoder.DefaultConfiguration.numWorkers = 1;
// status.wasm counts the jobs each WebAssembly module finished: Draco and Basis/KTX2 run in classic workers
// (importScripts glue), meshopt and Havok on the main thread. There is no JS fallback vendored for any of them.
status.wasm = {};
const counted = (owner, method, key) => {
  const original = owner[method];
  owner[method] = function (...args) {
    return original.apply(this, args).then(value => { status.wasm[key] = (status.wasm[key] || 0) + 1; return value; });
  };
};
counted(B.DracoDecoder.prototype, '_decodeMeshToGeometryForGltfAsync', 'draco');
counted(B.KhronosTextureContainer2.prototype, '_uploadAsync', 'ktx2');
counted(B.MeshoptCompression.prototype, 'decodeGltfBufferAsync', 'meshopt');

// name: [url, x, y, z, size, yaw] in stage space: origin at the viewer's eyes when the session starts, -Z ahead,
// floor at y = -1.6. size > 0 scales the bounding box so its largest side is `size` metres and centres it at
// x, y, z; size < 0 is a plain scale about the asset's own origin (for assets that move themselves around).
// The scripted controller sweeps its ray over yaw +-35 deg, pitch -23..+13 deg from (0.2, -0.3, -0.25), and
// Babylon only reports a pick when press and release hit the same mesh, so the two Events buttons are big
// enough to cover most of that sweep, and the label and outline meshes drawn over a button (the optional
// seventh entry) let the ray through to the button body. Material samples sit above and are not pickable.
const interactive = {
  flocking: [tests + 'Flocking.glb', 0, 1.15, -2.3, -0.3, 0],  // event/onTick, 2134 graph nodes
  events: [tests + 'Events.glb', 0.15, 0.5, -2.8, 5.86, 0, /_primitive1$|^Text/],  // event/onSelect, two buttons
  // onTick + 28 onSelect buttons, hung above the scripted sweep so only a person can press LOAD + and AUTO
  perf: [tests + 'PerformanceTest.glb', 0, 4.4, -6, 5, 0, /^Label_/],
  magicball: [tests + 'MagicBall.glb', -2.6, -0.6, -1.6, 1.2, 0],
  puzzle: [tests + 'PlaceOnClickPuzzle.glb', 2.9, -0.5, -1.8, 2, -50],
  construction: [tests + 'ConstructionSite.glb', -3, -0.6, -2, 2.4, 50],
  snailrace: [tests + 'SnailRace.glb', 3, -0.8, -2.2, 2.6, -50]};
const materials = {
  lamp: [samples + 'AnisotropyBarnLamp/glTF-KTX-BasisU/AnisotropyBarnLamp.gltf', 1.2, 0.5, -1.75, 0.55, 200],  // KTX2
  sunglasses: [samples + 'SunglassesKhronos/glTF-Draco/SunglassesKhronos.gltf', -0.4, 0.42, -1.6, 0.42, 20],  // Draco
  sofa: [samples + 'GlamVelvetSofa/glTF-Binary/GlamVelvetSofa.glb', -1.25, 0.45, -1.8, 0.85, 20],
  carpaint: [samples + 'ClearCoatCarPaint/glTF-Binary/ClearCoatCarPaint.glb', 0.4, 0.45, -1.7, 0.32, 0],
  suzanne: [samples + 'IridescenceSuzanne/glTF-Binary/IridescenceSuzanne.glb', -1.5, 1.15, -2.3, 0.6, 20],
  dragon: [samples + 'DragonAttenuation/glTF-Meshopt-EXT/DragonAttenuation.gltf', 1.5, 1.2, -2.4, 0.9, -30],   // meshopt
  chair: [samples + 'SheenChair/glTF-Binary/SheenChair.glb', -2.2, 0.4, -1.7, 0.7, 60],
  toycar: [samples + 'ToyCar/glTF-Binary/ToyCar.glb', 2.2, 0.35, -1.7, 0.55, 140]};
// Flocking evaluates its 2134-node graph on every tick: about 43 ms of script per frame on a desktop core
// against 1.1 ms for Events and 2.7 ms for the performance test, and about 590 ms per frame on the Oculus Go.
// It is therefore not in the low set; model=flocking,events adds it back.
const sets = {
  low: [['events'], ['lamp', 'sunglasses', 'sofa', 'carpaint']],
  mid: [['flocking', 'events', 'perf'], ['lamp', 'sunglasses', 'sofa', 'carpaint', 'suzanne', 'dragon']],
  high: [['flocking', 'events', 'perf', 'magicball'],
    ['lamp', 'sunglasses', 'sofa', 'carpaint', 'suzanne', 'dragon', 'chair', 'toycar']]};

let engine, scene, stage, xr, layers = null, handTracking = null, local = null, noXR = 'WebXR is not set up yet';
const spinning = [];

async function createEngine(canvas) {
  const options = {antialias: msaa, audioEngine: false, powerPreference: 'high-performance', stencil: false};
  if (api === 'webgl2') {
    const gl = new B.Engine(canvas, msaa, options);
    if (gl.webGLVersion < 2) throw Error('WebGL2 is unavailable (got WebGL1)');
    return gl;
  }
  if (!navigator.gpu || !await B.WebGPUEngine.IsSupportedAsync) throw Error('WebGPU is unavailable; not falling back');
  // xrCompatible asks for an XR-capable adapter; Babylon refuses to enter XR on a WebGPU engine without it.
  // Babylon requests no optional device features by default, which would make KTX2 transcode to RGBA8 (three
  // times the memory of ASTC); it drops the names the adapter does not have.
  const gpu = new B.WebGPUEngine(canvas, {...options, xrCompatible: true, deviceDescriptor: {requiredFeatures:
    ['texture-compression-astc', 'texture-compression-etc2', 'texture-compression-bc']}});
  await gpu.initAsync();
  return gpu;
}

async function add(name, [url, x, y, z, size, yaw, overlay], decoration) {
  const result = await B.ImportMeshAsync(url, scene, {pluginOptions: {gltf: {extensionOptions: {
    KHR_materials_transmission: {enabled: transmission}, KHR_materials_volume: {enabled: transmission}}}}});
  const root = result.meshes[0], holder = new B.TransformNode(name, scene);
  root.parent = holder;
  if (size > 0) {
    const {min, max} = root.getHierarchyBoundingVectors(true), extent = max.subtract(min);
    root.position.subtractInPlace(min.add(max).scale(0.5));
    size /= Math.max(extent.x, extent.y, extent.z);
  }
  holder.scaling.setAll(Math.abs(size));
  holder.rotation.y = yaw * Math.PI / 180;
  holder.position.set(x, y, z);
  holder.parent = stage;
  // A punctual light that ships inside an asset lights that asset only, so no mesh pays for several lights.
  for (const light of result.lights) light.includedOnlyMeshes = result.meshes;
  for (const mesh of result.meshes) if (decoration || overlay && overlay.test(mesh.name)) mesh.isPickable = false;
  if (decoration) {
    spinning.push([holder, holder.rotation.y]);
  }
}

// Havok (UMD glue + WASM) steps every frame at load=mid|high; each trigger press throws one ball along the ray.
async function addPhysics() {
  await B.Tools.LoadBabylonScriptAsync(cdn + 'havok/HavokPhysics_umd.js');
  const havok = await globalThis.HavokPhysics({locateFile: file => cdn + 'havok/' + file});
  status.wasm.havok = 0;
  scene.enablePhysics(new B.Vector3(0, -9.81, 0), new B.HavokPlugin(true, havok));
  scene.onAfterPhysicsObservable.add(() => { status.wasm.havok++; });
  const floor = B.MeshBuilder.CreateGround('floor', {width: 12, height: 12}, scene);
  floor.parent = stage; floor.position.y = -1.6; floor.isPickable = false;
  floor.material = new B.PBRMaterial('floor', scene);
  floor.material.albedoColor.set(0.12, 0.13, 0.16); floor.material.roughness = 0.6; floor.material.metallic = 0;
  new B.PhysicsAggregate(floor, B.PhysicsShapeType.BOX, {mass: 0, restitution: 0.5}, scene);
  const ball = B.MeshBuilder.CreateSphere('ball', {diameter: 0.14, segments: 12}, scene);
  ball.material = new B.PBRMaterial('ball', scene);
  ball.material.albedoColor.set(0.9, 0.3, 0.1); ball.material.roughness = 0.3; ball.material.metallic = 0;
  ball.material.clearCoat.isEnabled = true;
  ball.setEnabled(false);
  const balls = [], limit = load === 'high' ? 96 : 32;
  status.spawned = 0;
  scene.onPointerObservable.add(info => {
    const ray = info.pickInfo && info.pickInfo.ray;
    if (!ray) return;
    const old = balls.length >= limit && balls.shift();
    if (old) { old.physicsBody.dispose(); old.dispose(); }
    const body = ball.createInstance('ball' + status.spawned++);
    body.isPickable = false;
    body.position.copyFrom(ray.origin).addInPlace(ray.direction.scale(0.3));
    new B.PhysicsAggregate(body, B.PhysicsShapeType.SPHERE, {mass: 0.2, restitution: 0.6}, scene)
      .body.setLinearVelocity(ray.direction.scale(5));
    balls.push(body);
  }, B.PointerEventTypes.POINTERDOWN);
}

async function createXR() {
  if (!navigator.xr) { noXR = 'navigator.xr is missing'; return; }
  // WebGPU XR in Babylon goes through its layers feature: an XRGPUBinding projection layer on a session that
  // requires 'webgpu' (and, in stock Babylon, 'layers'). Not tested on a real XRGPUBinding. Without one the
  // page still renders inline and enterXR() reports why it cannot.
  if (engine.isWebGPU && !(globalThis.XRGPUBinding && XRGPUBinding.prototype.createProjectionLayer)) {
    noXR = 'XRGPUBinding is missing: Babylon cannot present WebGPU to WebXR in this browser (use api=webgl2)';
    return;
  }
  // A source whose first profile is pinned (locks/babylon.json) is drawn as itself. Any other keeps the forced
  // Go profile below: Babylon's fallback for a profile it cannot find here is a host that is not vendored.
  const controllers = B.WebXRMotionControllerManager, pick = controllers.GetMotionControllerWithXRInput;
  controllers.GetMotionControllerWithXRInput = (source, scene, forced) =>
    pick.call(controllers, source, scene, ['oculus-go', 'oculus-touch'].includes(source.profiles[0]) ? undefined : forced);
  xr = await scene.createDefaultXRExperienceAsync({
    disableDefaultUI: true, disableTeleportation: true, disableNearInteraction: true, disableHandTracking: !wantHands,
    // Babylon's hand feature asks for 'hand-tracking' as an optional session feature and draws one instanced
    // sphere per joint. Its default hand meshes come from assets.babylonjs.com, which is not vendored.
    handSupportOptions: {handMeshes: {disableDefaultMeshes: true}, jointMeshes: {enablePhysics: false}},
    optionalFeatures: false,
    // Controller profile and model come from the vendored copy of @webxr-input-profiles/assets. Forcing the Go
    // profile keeps an input source whose files are not vendored from asking for them.
    inputOptions: {customControllersRepositoryURL: vendor + 'xr-input-profiles-1.0.20', forceInputProfile: 'oculus-go'},
    pointerSelectionOptions: {enablePointerSelectionOnAllControllers: true},
    outputCanvasOptions: {canvasOptions: {antialias: msaa, depth: true, stencil: false, alpha: true,
      framebufferScaleFactor: scale}}});
  const base = xr.baseExperience;
  if (!base) { xr = null; noXR = 'immersive-vr is not supported here'; return; }
  const manager = base.sessionManager, setSpace = manager.setReferenceSpaceTypeAsync.bind(manager);
  let spaceType = '';
  // Babylon falls back from local-floor to viewer; the contract wants local.
  manager.setReferenceSpaceTypeAsync = type => setSpace(spaceType = type === 'local-floor' &&
    manager.session.enabledFeatures && !manager.session.enabledFeatures.includes('local-floor') ? 'local' : type);
  handTracking = wantHands ? base.featuresManager.getEnabledFeature(B.WebXRFeatureName.HAND_TRACKING) : null;
  const multiview = status.xr.multiview;
  if (engine.isWebGPU) {
    // Babylon 9.40.0 sets multiview off for a WebGPU engine whatever is preferred here (its layers feature,
    // attach()). The preference is passed all the same: a Babylon build that honours it on WebGPU, in a browser
    // whose XRGPUBinding can give it two views in one pass, turns it on without a change to this page.
    layers = base.featuresManager.enableFeature(B.WebXRFeatureName.LAYERS, 'latest', {preferMultiviewOnInit: wantMultiview});
    // One XRGPUBinding projection layer does not need the 'layers' session feature, and the device may not
    // offer it, so by default only 'webgpu' is required. xrlayers=1 keeps Babylon's stock request.
    if (query.get('xrlayers') !== '1') {
      const request = manager.initializeSessionAsync.bind(manager);
      manager.initializeSessionAsync = (mode, init = {}) => request(mode,
        {...init, requiredFeatures: (init.requiredFeatures || []).filter(feature => feature !== 'layers')});
      // Babylon's layers feature only attaches when the session lists 'layers' as enabled.
      Object.defineProperty(manager, 'enabledFeatures', {get: () =>
        manager.session ? [...manager.session.enabledFeatures || [], 'layers'] : null});
    }
  } else if (wantMultiview) {
    // WebGL multiview in Babylon is its layers feature with preferMultiviewOnInit: a texture-array projection
    // layer from XRWebGLBinding, drawn through OVR_multiview2. Without the extension or the binding the feature
    // is left out, so that a session that cannot have multiview is exactly the session mv=0 gets.
    if (!engine.getCaps().multiview) multiview.engine = 'OVR_multiview2 is not offered on this WebGL2 context';
    else if (!globalThis.XRWebGLBinding?.prototype.createProjectionLayer) multiview.engine = 'XRWebGLBinding.createProjectionLayer is missing (WebXR layers)';
    else layers = base.featuresManager.enableFeature(B.WebXRFeatureName.LAYERS, 'latest', {preferMultiviewOnInit: true}, true, false);
  }
  // Keep the stage on the session's `local` origin, which is where the viewer starts and what the scripted
  // controller is posed in, whatever floor height local-floor reports.
  manager.onXRSessionInit.add(session => session.requestReferenceSpace('local').then(space => { local = space; }, fail));
  manager.onXRReferenceSpaceChanged.add(() => { status.xr.referenceSpace.active = spaceType; });
  manager.onXRFrameObservable.add(frame => {
    // What the engine ended up doing, read from it on every frame: these are the facts a cell is counted on.
    if (wantMultiview) {
      multiview.active = !!(layers && layers.attached && layers._isMultiviewEnabled);
      // Without multiview the session draws as mv=0 does, except on WebGL2 when the layers feature attached
      // all the same: that is a projection layer where mv=0 has an XRWebGLLayer, and it is not counted as either.
      multiview.sameAsOff = !multiview.active && (engine.isWebGPU || !layers || !layers.attached);
      if (layers) multiview.engine = multiview.active ? 'layers feature, texture-array projection layer' :
        !layers.attached ? "layers feature did not attach: the session was not given 'layers'" :
        engine.isWebGPU ? 'Babylon 9.40.0 has no multiview path on a WebGPU engine' : 'layers feature attached without multiview';
    }
    if (handTracking) {
      status.xr.hands.enabled = manager.session.enabledFeatures?.includes('hand-tracking') === true;
      status.xr.hands.tracked = ['left', 'right'].filter(side => handTracking.getHandByHandedness(side)).length;
    }
    const pose = local && manager.referenceSpace && frame.getPose(local, manager.referenceSpace);
    if (!pose) return;
    const {position: p, orientation: o} = pose.transform;
    stage.position.set(p.x, p.y, p.z);
    stage.rotationQuaternion.set(o.x, o.y, o.z, o.w);
  });
  manager.onXRSessionEnded.add(() => {
    local = null;
    stage.position.set(0, 1.6, 0);
    stage.rotationQuaternion.set(0, 0, 0, 1);
  });
  button.disabled = false;
}

async function enterXR() {
  try {
    if (!xr) throw Error(noXR);
    // Babylon adds the reference space type to optionalFeatures itself, and the native feature of every
    // enabled feature ('hand-tracking' with hands=1, 'layers' with mv=1 on WebGL2).
    await xr.baseExperience.enterXRAsync('immersive-vr', refSpace, xr.renderTarget);
  } catch (e) { fail(e); throw e; }
}

async function exitXR() {
  if (xr) await xr.baseExperience.exitXRAsync();
}

async function main() {
  const canvas = document.getElementById('view');
  engine = await createEngine(canvas);
  engine.onContextLostObservable.add(() => fail('the graphics context or device was lost'));
  const info = engine.getInfo ? engine.getInfo() : engine.getGLInfo();
  status.backend = (engine.isWebGPU ? 'webgpu' : 'webgl' + engine.webGLVersion) + ' / ' + info.renderer;
  status.xr.api = engine.isWebGPU ? 'webgpu' : 'webgl' + engine.webGLVersion;
  scene = workload.scene = new B.Scene(engine);
  scene.useRightHandedSystem = true;
  scene.clearColor.set(0.05, 0.06, 0.09, 1);
  scene.environmentTexture = B.CubeTexture.CreateFromPrefilteredData(vendor + 'assets-45ed004/studio.env', scene);
  stage = new B.TransformNode('stage', scene);
  stage.position.y = 1.6;
  stage.rotationQuaternion = B.Quaternion.Identity();
  const camera = new B.FreeCamera('inline', new B.Vector3(0, 1.6, 0), scene);
  camera.setTarget(new B.Vector3(0, 1.75, -2));
  camera.minZ = 0.05; camera.maxZ = 100; camera.fov = 1.2;

  const [graphs, shown] = sets[load];
  const chosen = query.get('model') ? query.get('model').split(',') : graphs;
  for (const name of chosen) {
    if (!interactive[name]) throw Error('unknown model ' + name + '; one of ' + Object.keys(interactive));
    await add(name, interactive[name], false);
  }
  for (const name of shown) await add(name, materials[name], true);
  scene.activeCamera = camera;
  if (scene._transmissionHelper)  // defaults are 1024 px, 4 samples, half float: too much for a mobile GPU
    scene._transmissionHelper.updateOptions({renderSize: load === 'high' ? 1024 : load === 'mid' ? 512 : 256,
      samples: 1, renderTargetTextureType: B.Constants.TEXTURETYPE_UNSIGNED_BYTE});
  if (load === 'high') scene.createDefaultSkybox(scene.environmentTexture, true, 60, 0.3);
  if (load !== 'low') await addPhysics();

  // Count the graph activations that come out of a pick: event/onSelect is a mesh pick event block.
  const block = B.FlowGraphMeshPickEventBlock.prototype, execute = block._execute;
  block._execute = function (...args) { status.selects++; return execute.apply(this, args); };
  const results = B.GLTF2.Loader.Extensions.GetKHRInteractivityImportResults(scene);
  status.graphs = results.reduce((n, r) => n + r.graphs.filter(g => g.flowGraph).length, 0);
  if (status.graphs < chosen.length) fail('a KHR_interactivity graph was rejected');

  await createXR();
  const start = performance.now();
  scene.onBeforeRenderObservable.add(() => {
    const angle = (performance.now() - start) * 0.0004;
    for (const [holder, yaw] of spinning) holder.rotation.y = yaw + angle;
  });
  scene.onAfterRenderObservable.add(() => {
    status.frames++;
    if (xr && xr.baseExperience.state === B.WebXRState.IN_XR) status.xrFrames++;
  });
  await scene.whenReadyAsync();
  scene.onAfterRenderObservable.addOnce(() => {
    workload.ready = true;
    note.textContent = `${status.backend}\nload=${load} models=${chosen} graphs=${status.graphs}` + (xr ? '' : '\n' + noXR);
  });
  engine.runRenderLoop(() => scene.render());
  addEventListener('resize', () => engine.resize());
}

addEventListener('error', e => fail(e.message));
addEventListener('unhandledrejection', e => fail(e.reason));
button.addEventListener('click', () => enterXR().catch(() => {}));
main().catch(e => { fail(e); note.textContent = 'failed: ' + status.errors.join('; '); });
