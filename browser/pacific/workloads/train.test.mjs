// SPDX-License-Identifier: BSD-3-Clause
import assert from 'node:assert/strict';
import fs from 'node:fs';
import test from 'node:test';
import {parse, select} from './train.mjs';

const manifest = JSON.parse(fs.readFileSync(new URL('workloads.json', import.meta.url), 'utf8'));

test('arguments', () => {
  assert.deepEqual(parse(['--seconds', '60', '--dump', '--only', 'a,b']).only, ['a', 'b']);
  assert.equal(parse([]).plan, 'pgo');
  assert.throws(() => parse(['--seconds', '2']));
  assert.throws(() => parse(['--bogus']));
});

test('every plan resolves to pages that exist, and covers each module format', () => {
  for (const plan of Object.keys(manifest.plans)) {
    const runs = select(manifest, {plan});
    assert.ok(runs.length > 0);
    for (const w of runs) assert.ok(fs.existsSync(new URL(w.page.split('?')[0], import.meta.url)), w.page);
    const formats = new Set(runs.flatMap(w => w.formats));
    for (const f of ['umd', 'commonjs', 'esm', 'wasm']) assert.ok(formats.has(f), `${plan} lacks ${f}`);
    const apis = new Set(runs.map(w => w.api));
    assert.ok(apis.has('webgpu') && apis.has('webgl2'));
  }
});

test('entries the trainer cannot serve say why', () => {
  for (const w of manifest.workloads.filter(w => !w.page)) {
    assert.ok(w.note, w.id);
    assert.throws(() => select(manifest, {only: [w.id]}), /not served/);
  }
  assert.equal(new Set(manifest.workloads.map(w => w.id)).size, manifest.workloads.length);
});
