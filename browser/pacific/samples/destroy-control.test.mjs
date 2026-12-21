// SPDX-License-Identifier: BSD-3-Clause
import {test} from 'node:test';
import assert from 'node:assert/strict';
import fs from 'node:fs';
import vm from 'node:vm';

const code = fs.readFileSync(new URL('./destroy-control.js', import.meta.url), 'utf8');
const path = '/ab56ab56-ab56-4744-ab56-ab56a926abc0/layers-samples/destroy-layer.html';

function setup(options = {}) {
  class XRCompositionLayer {
    calls = 0;
    destroy() { this.calls++; }
  }
  class XRQuadLayer extends XRCompositionLayer {}
  class XRSession extends EventTarget {
    renderState = {layers: []};
    updates = 0;
    updateRenderState(init) {
      if (this.fail) throw Error('native failure');
      this.updates++;
      if ('layers' in init) this.next = Array.from(init.layers || []);
      else if ('baseLayer' in init) this.next = [];
    }
    commit() { this.renderState.layers = this.next; }
  }
  class XRWebGLBinding {
    image = {colorTexture: {}};
    getSubImage() { return this.image; }
  }
  const ctx = {XRSession, XRCompositionLayer, XRQuadLayer, XRWebGLBinding,
    DOMException, console: {warn() {}},
    location: {origin: 'http://127.0.0.1:37919', pathname: path, ...options}};
  ctx.self = ctx.top = ctx;
  vm.runInNewContext(code, ctx);
  return {counts: ctx.__pacificDestroy, session: new XRSession(), binding: new XRWebGLBinding(),
    quad: new XRQuadLayer(), other: new XRQuadLayer(), projection: new XRCompositionLayer()};
}

test('loopback, page, random prefix and no query are required', () => {
  for (const options of [{origin:'https://example.test'}, {pathname:'/layers-samples/destroy-layer.html'},
                         {pathname:path.replace('destroy-', 'quad-')}, {search:'?a=1'}])
    assert.equal(setup(options).counts, undefined);
});

test('real update, unchanged texture, next state and rejected reuse', () => {
  const {counts, session:s, binding:b, quad:q, projection:p} = setup();
  s.updateRenderState({layers:[p,q]});
  s.commit();
  const retained = b.getSubImage(q);
  q.destroy();
  q.destroy();
  assert.equal(q.calls, 1);
  assert.equal(counts.repeats, 1);
  assert.equal(counts.removals, 1);
  assert.equal(retained.colorTexture, b.image.colorTexture);
  assert.equal(b.getSubImage(p), b.image);
  assert.throws(() => b.getSubImage(q), {name: 'InvalidStateError'});
  assert.throws(() => s.updateRenderState({layers:[p,q]}), {name: 'InvalidStateError'});
  assert.equal(s.updates, 2);
  assert.deepEqual(s.renderState.layers, [p,q]);
  s.commit();
  assert.deepEqual(s.renderState.layers, [p]);
  p.destroy();
  assert.equal(p.calls, 1);
  assert.equal(counts.removals, 1);
});

test('latest successful pending list wins and preserves order', () => {
  const {session:s, quad:q, other:r, projection:p} = setup();
  s.updateRenderState({layers:[q,p]});
  s.commit();
  const mutable = [r,q,p];
  s.updateRenderState({layers:mutable});
  mutable.length = 0;
  s.updateRenderState({depthNear:0.02});
  s.fail = true;
  assert.throws(() => s.updateRenderState({layers:[]}), /native failure/);
  s.fail = false;
  q.destroy();
  s.commit();
  assert.deepEqual(s.renderState.layers, [r,p]);
  r.destroy();
  s.commit();
  assert.deepEqual(s.renderState.layers, [p]);
});

test('native removal errors propagate and ended sessions get no update', () => {
  const {counts, session:s, quad:q} = setup();
  s.updateRenderState({layers:[q]});
  s.fail = true;
  assert.throws(() => q.destroy(), /native failure/);
  assert.equal(counts.removals, 0);
  s.dispatchEvent(new Event('end'));
  q.destroy();
  assert.equal(s.updates, 1);
  assert.equal(counts.removals, 0);
});
