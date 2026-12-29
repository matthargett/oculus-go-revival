// SPDX-License-Identifier: BSD-3-Clause
// What a page was actually given by the browser's WebXR, as opposed to what its
// address asked for. Classic script, loaded by every workload page before its
// own code and injected by the trainer into pages that do not load it (the
// Immersive Web samples, external apps). Loading it twice does nothing.
//
// It only watches calls the page makes anyway and reads their results. It
// makes no XR call of its own except reading session.inputSources on every
// fourth frame.
//
//   __pacificXR.status     running totals and the latest values, see below
//   __pacificXR.window()   what was seen since the last call, then starts a
//                          new window; window(false) reads without restarting
//
// The trainer starts a window when it switches the input state and reads it
// when the state has drawn its frames. A state counts only if the window
// shows what the state asked for.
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
  const fresh = () => ({frames: 0, views: 0, controllers: 0, hands: 0, joints: 0, headMoved: 0, origin: null});
  let win = fresh(), lastFrame = null, jointFrame = null;
  const immersive = new WeakSet();
  const fail = e => { if (status.errors.length < 8) status.errors.push(String(e && e.message || e).slice(0, 160)); };
  const wrap = (proto, name, around) => {
    const real = proto && proto[name];
    if (typeof real === 'function') proto[name] = function (...a) { return around.call(this, real, a); };
  };
  const add = (list, value) => { if (value && !list.includes(value)) list.push(value); };

  g.__pacificXR = {status, window(restart = true) {
    const {origin, ...seen} = win;
    seen.headMoved = +seen.headMoved.toFixed(4);
    // Height of the first viewer pose of the window in the page's reference space. A 3DoF head should be
    // near 0 in 'local' and near eye height in 'local-floor'.
    seen.headY = origin ? +origin[1].toFixed(3) : null;
    if (restart) win = fresh();
    return seen;
  }};

  wrap(g.XRSystem && g.XRSystem.prototype, 'requestSession', function (real, a) {
    const p = real.apply(this, a);
    if (a[0] === 'inline') return p;
    const request = {mode: a[0], required: [...(a[1]?.requiredFeatures ?? [])], optional: [...(a[1]?.optionalFeatures ?? [])]};
    status.request = request;
    p.then(s => {
      immersive.add(s);
      Object.assign(status, {session: true, granted: s.enabledFeatures ? [...s.enabledFeatures] : null, referenceSpaces: [], refused: [], output: null});
      s.addEventListener('end', () => { status.session = false; status.controllers = status.hands = status.joints = 0; });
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
