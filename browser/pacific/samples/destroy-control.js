// SPDX-License-Identifier: BSD-3-Clause
// Optional control for one loopback WebGL page. Never part of native scores.
// Leave WebGL and XRSession.renderState alone. JS cannot revoke opaque textures.
(() => {
  'use strict';
  if (self !== top || location.origin !== 'http://127.0.0.1:37919' ||
      !/^\/[a-f0-9]{8}-(?:[a-f0-9]{4}-){3}[a-f0-9]{12}\/layers-samples\/destroy-layer\.html$/.test(location.pathname) ||
      location.search || self.__pacificDestroy) return;

  const binding = self.XRWebGLBinding?.prototype;
  const layer = self.XRCompositionLayer?.prototype;
  const session = self.XRSession?.prototype;
  const get = binding?.getSubImage, destroy = layer?.destroy, update = session?.updateRenderState;
  if (![get, destroy, update, self.XRQuadLayer].every(x => typeof x === 'function')) {
    throw new Error('Missing native WebXR APIs for the destroy control');
  }

  const released = new WeakSet(), owners = new WeakMap(), latest = new WeakMap();
  const ended = new WeakSet();
  const counts = {removals: 0, rejectedSubImages: 0, rejectedUpdates: 0, repeats: 0};
  const invalid = () => new DOMException('Quad layer was destroyed', 'InvalidStateError');

  session.updateRenderState = function(init = {}) {
    // This experiment supports the sample's plain array dictionaries only.
    // Pass the exact same array snapshot to Blink and to pending-list tracking.
    const layers = init?.layers;
    if (layers !== undefined && layers !== null && !Array.isArray(layers))
      throw new TypeError('This control requires an array of layers');
    const list = layers == null ? [] : layers.slice();
    if (list.some(x => released.has(x))) {
      counts.rejectedUpdates++;
      throw invalid();
    }
    const args = layers == null ? init : {...init, layers: list};
    const result = update.call(this, args);
    // Remember only successful updates. Avoid resurrecting a layer from a
    // previous frame when removal follows another update in this frame.
    if (layers !== undefined || init?.baseLayer !== undefined) {
      if (!latest.has(this)) {
        this.addEventListener('end', () => ended.add(this), {once: true, capture: true});
      }
      latest.set(this, list);
      for (const item of list) if (item instanceof XRQuadLayer) owners.set(item, this);
    }
    return result;
  };

  binding.getSubImage = function(item, ...rest) {
    if (released.has(item)) {
      counts.rejectedSubImages++;
      throw invalid();
    }
    return get.call(this, item, ...rest);
  };

  layer.destroy = function() {
    if (!(this instanceof XRQuadLayer)) return destroy.call(this);
    if (released.has(this)) {
      counts.repeats++;
      return;
    }
    const result = destroy.call(this);
    const owner = owners.get(this);
    const list = latest.get(owner);
    if (list?.includes(this) && !ended.has(owner)) {
      const survivors = list.filter(x => x !== this);
      update.call(owner, {layers: survivors});
      latest.set(owner, survivors);
      counts.removals++;
    }
    released.add(this);
    return result;
  };
  self.__pacificDestroy = counts;
  console.warn('CONTROL ONLY: WebGL quad removal and reuse guards. Native texture lifetime unchanged.');
})();
