// SPDX-License-Identifier: BSD-3-Clause
// What a page asked the browser's XR and graphics for, kept even when the
// immersive session never draws a frame. For a launch that enters XR and
// then shows nothing:
//
//   node train.mjs --external app.workload.json --seconds 30 \
//     --inject diag/xr-graphics.js --report '__xrGraphics.report()'
//
// The report says which graphics backend the page's context is on, whether it
// offers multiview, which features the session was asked for and given, how
// the page attached its output (a base layer, or WebXR layers, and of what
// texture type), every call that threw, and how many frames ran.
//
// Reading it: a page that asks for a "texture-array" projection layer makes
// the browser back it with a two-layer hardware buffer (see ahbprobe in
// platform/pacific/graphics/driver-tests). If frames stay at 0 with such a
// layer and are above 0 with a base layer, that buffer path is the suspect.
//
// The per-frame hooks remove themselves after 300 calls, so a long measured
// run pays nothing for them after the first seconds.
(() => {
  'use strict';
  const g = globalThis;
  if (g.__xrGraphics) return;
  const seconds = () => +(performance.now() / 1000).toFixed(2);
  const short = e => String(e && e.name ? `${e.name}: ${e.message}` : e).slice(0, 240);
  const push = (list, row, max = 12) => { if (list.length < max) list.push(row); };
  const d = g.__xrGraphics = {query: location.search, contexts: [], requests: [], renderState: [], bindings: [], projectionLayers: [],
    otherLayers: [], subImages: 0, subImageErrors: [], framesRequested: 0, framesRun: 0, firstFrameAt: null, sessionEvents: [], contextEvents: []};
  const wrap = (proto, name, around) => {
    const real = proto && proto[name];
    if (typeof real === 'function') proto[name] = function (...a) { return around.call(this, real, a); };
    return real;
  };
  // Like wrap, for calls made every frame: counts for `limit` calls, then puts the original back.
  const sample = (proto, name, limit, around) => {
    const real = proto && proto[name];
    if (typeof real !== 'function') return;
    let left = limit;
    proto[name] = function (...a) { if (--left <= 0) proto[name] = real; return around.call(this, real, a); };
  };

  // The page's own graphics contexts: backend, and whether multiview is offered.
  const live = [];
  for (const C of [g.HTMLCanvasElement, g.OffscreenCanvas]) wrap(C && C.prototype, 'getContext', function (real, a) {
    const ctx = real.apply(this, a);
    if (ctx && /^webgl/.test(a[0]) && !live.some(x => x.ctx === ctx)) {
      const row = {type: a[0], attributes: a[1] ? {...a[1]} : null, at: seconds()};
      live.push({ctx, row}); push(d.contexts, row, 6);
      for (const type of ['webglcontextlost', 'webglcontextrestored'])
        this.addEventListener && this.addEventListener(type, () => push(d.contextEvents, `${seconds()}s ${type}`, 20));
    }
    return ctx;
  });
  const describe = () => {
    for (const {ctx, row} of live) {
      try {
        row.lost = ctx.isContextLost();
        if (row.lost || row.renderer) continue;
        const info = ctx.getExtension('WEBGL_debug_renderer_info');
        row.renderer = ctx.getParameter(info ? info.UNMASKED_RENDERER_WEBGL : ctx.RENDERER);
        row.version = ctx.getParameter(ctx.VERSION);
        row.multiview = (ctx.getSupportedExtensions() || []).filter(x => /multiview/i.test(x));
        row.xrCompatible = !!ctx.getContextAttributes()?.xrCompatible;
      } catch (e) { row.error = short(e); }
    }
  };

  // The session: what was asked, what was given, what happened to it.
  wrap(g.XRSystem && g.XRSystem.prototype, 'requestSession', function (real, a) {
    const row = {at: seconds(), mode: a[0], required: [...(a[1]?.requiredFeatures ?? [])], optional: [...(a[1]?.optionalFeatures ?? [])]};
    push(d.requests, row, 8);
    const p = real.apply(this, a);
    p.then(s => {
      row.granted = s.enabledFeatures ? [...s.enabledFeatures] : 'enabledFeatures is not exposed';
      row.grantedAt = seconds();
      for (const type of ['end', 'visibilitychange'])
        s.addEventListener(type, () => push(d.sessionEvents, `${seconds()}s ${type}${type === 'end' ? '' : ' ' + s.visibilityState}`, 20));
    }, e => { row.error = short(e); });
    return p;
  });
  wrap(g.XRSession && g.XRSession.prototype, 'updateRenderState', function (real, a) {
    const init = a[0] || {};
    const row = {at: seconds(), set: init.layers ? `layers x${init.layers.length} (${init.layers.map(l => l?.constructor?.name).join(', ')})` :
      init.baseLayer ? 'baseLayer' : Object.keys(init).join(', ') || 'nothing'};
    if (init.baseLayer) Object.assign(row, {width: init.baseLayer.framebufferWidth, height: init.baseLayer.framebufferHeight, antialias: init.baseLayer.antialias});
    push(d.renderState, row);
    try { return real.apply(this, a); } catch (e) { row.error = short(e); throw e; }
  });

  // WebXR layers: the binding and each layer the page makes.
  if (g.XRWebGLBinding) {
    const Real = g.XRWebGLBinding;
    g.XRWebGLBinding = new Proxy(Real, {construct(target, a, newTarget) {
      const row = {at: seconds()}; push(d.bindings, row, 4);
      try { return Reflect.construct(target, a, newTarget); } catch (e) { row.error = short(e); throw e; }
    }});
    wrap(Real.prototype, 'createProjectionLayer', function (real, a) {
      const row = {at: seconds(), init: {...(a[0] || {})}}; push(d.projectionLayers, row, 8);
      try {
        const layer = real.apply(this, a);
        Object.assign(row, {textureWidth: layer.textureWidth, textureHeight: layer.textureHeight, textureArrayLength: layer.textureArrayLength});
        return layer;
      } catch (e) { row.error = short(e); throw e; }
    });
    for (const name of ['createQuadLayer', 'createCylinderLayer', 'createEquirectLayer', 'createCubeLayer'])
      wrap(Real.prototype, name, function (real, a) {
        const row = {at: seconds(), call: name, init: {...(a[0] || {}), space: undefined, transform: undefined}}; push(d.otherLayers, row, 8);
        try { return real.apply(this, a); } catch (e) { row.error = short(e); throw e; }
      });
    sample(Real.prototype, 'getViewSubImage', 300, function (real, a) {
      d.subImages++;
      try { return real.apply(this, a); } catch (e) { push(d.subImageErrors, short(e), 4); throw e; }
    });
  }
  sample(g.XRSession && g.XRSession.prototype, 'requestAnimationFrame', 300, function (real, a) {
    d.framesRequested++;
    const callback = a[0];
    return real.call(this, function (...b) {
      if (d.firstFrameAt === null) d.firstFrameAt = seconds();
      d.framesRun++;
      return callback.apply(this, b);
    });
  });

  d.report = () => {
    describe();
    const {report, ...rest} = d;
    return {...rest, at: seconds(), framesNote: 'framesRequested and framesRun stop counting after 300 requests'};
  };
})();
