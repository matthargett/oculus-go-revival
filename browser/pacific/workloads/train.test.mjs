// SPDX-License-Identifier: BSD-3-Clause
import assert from 'node:assert/strict';
import fs from 'node:fs';
import test from 'node:test';
import os from 'node:os';
import path from 'node:path';
import {budget, external, parse, route, select} from './train.mjs';

const manifest = JSON.parse(fs.readFileSync(new URL('workloads.json', import.meta.url), 'utf8'));

test('arguments', () => {
  assert.deepEqual(parse(['--seconds', '60', '--dump', '--only', 'a,b']).only, ['a', 'b']);
  assert.equal(parse([]).plan, 'pgo');
  assert.throws(() => parse(['--seconds', '2']));
  assert.throws(() => parse(['--bogus']));
  assert.equal(parse(['--inject', 'diag/gpu-trace.js', '--inject-config', '{"fillEmptyGroups":true}', '--report', 'x()']).report, 'x()');
  assert.throws(() => parse(['--inject-config', '{}']));
  assert.equal(parse(['--query', 'noMultiview']).query, 'noMultiview');
  assert.throws(() => parse(['--query', '?noMultiview']));
  assert.throws(() => parse(['--inject', 'a.js', '--inject-config', '{not json']));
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

test('routes map other hosts onto staged files, fixed answers or failures', () => {
  const routes = [
    {pattern: 'https://cdn.example.net/*', dir: 'vendor/external/app/cdn'},
    {pattern: 'https://profiles.example.org/dist/*', dir: 'vendor/external/app/profiles'},
    {pattern: 'https://*.telemetry.example/*', status: 200, body: ''},
    {pattern: 'https://api.example.com/*', fail: 'NameNotResolved'}];
  assert.equal(route(routes, 'https://cdn.example.net/a/b.glb?v=3').file, 'vendor/external/app/cdn/a/b.glb');
  assert.equal(route(routes, 'https://profiles.example.org/dist/go/profile.json').file, 'vendor/external/app/profiles/go/profile.json');
  assert.equal(route(routes, 'https://o1.ingest.telemetry.example/api/7/envelope/').status, 200);
  assert.equal(route(routes, 'https://api.example.com/graphql').fail, 'NameNotResolved');
  assert.equal(route(routes, 'https://cdn.example.net/%2e%2e/%2e%2e/secret').status, 404);
  assert.equal(route(routes, 'https://nottelemetry.example/x'), null);
  assert.equal(route(routes, 'https://elsewhere.example/'), null);
  const closed = [...routes, {pattern: 'https://*', fail: 'NameNotResolved'}];
  assert.equal(route(closed, 'https://elsewhere.example/').fail, 'NameNotResolved');
  assert.equal(route(closed, 'https://cdn.example.net/a/b.glb').file, 'vendor/external/app/cdn/a/b.glb');
  assert.equal(route(closed, 'http://localhost:37920/app/'), null);
});

test('an external description is checked before anything is driven', () => {
  const dir = fs.mkdtempSync(path.join(os.tmpdir(), 'wl-')), file = path.join(dir, 'app.json');
  const good = {id: 'app', page: 'app/', api: 'webgl2', formats: ['esm'], enter: {click: '.enter'},
    routes: [{pattern: 'https://cdn.example.net/*', dir: 'vendor/external/app'}]};
  fs.writeFileSync(file, JSON.stringify(good));
  assert.deepEqual(select({}, {external: file}).map(w => [w.id, w.external]), [['app', true]]);
  for (const bad of [{...good, enter: {}}, {...good, routes: [{pattern: 'https://*', dir: 'x'}]},
    {...good, routes: [{pattern: 'https://cdn.example.net/*', dir: 'x', status: 200}]}, {...good, page: ''},
    {...good, steps: [{wait: 5, press: 100}]}, {...good, steps: [{click: 'x'}]}, {...good, probe: '1', probeFile: 'p.js'}]) {
    fs.writeFileSync(file, JSON.stringify(bad));
    assert.throws(() => external(file));
  }
  fs.writeFileSync(path.join(dir, 'p.js'), 'globalThis.__probe = 1;');
  fs.writeFileSync(file, JSON.stringify({...good, probeFile: 'p.js', steps: [{until: '__probe', timeoutMs: 100}, {eval: 'go()'}],
    routes: [...good.routes, {pattern: 'https://*', fail: 'NameNotResolved'}]}));
  assert.equal(external(file).probe, 'globalThis.__probe = 1;');
  fs.rmSync(dir, {recursive: true});
});

test('the budget covers loading and collection, not only the measured seconds', () => {
  const b = budget([{id: 'a', ready: {timeoutSeconds: 240}}, {id: 'b'}], {seconds: 600});
  assert.deepEqual(b.perRun.map(r => r.load), [240, 180]);
  assert.equal(b.worstCaseSeconds, 15 + (240 + 60 + 600 + 170) + (180 + 60 + 600 + 170) + 30);
  assert.ok(budget([{id: 'a'}], {seconds: 600, dump: true, report: 'x()'}).worstCaseSeconds > budget([{id: 'a'}], {seconds: 600}).worstCaseSeconds);
  assert.equal(parse(['--budget']).budget, true);
});
