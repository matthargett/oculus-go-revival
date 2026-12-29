// SPDX-License-Identifier: BSD-3-Clause
import assert from 'node:assert/strict';
import fs from 'node:fs';
import test from 'node:test';
import os from 'node:os';
import crypto from 'node:crypto';
import path from 'node:path';
import {execFileSync} from 'node:child_process';
import {active, budget, busiest, cellName, cells, commandLine, deviceControls, external, grant, lost, matrixBudget, matrixOf, mismatch, parse, permissionsFor,
  processes, psProcesses, route, select, stateOf} from './train.mjs';
import {samples} from './stage.mjs';

const manifest = JSON.parse(fs.readFileSync(new URL('workloads.json', import.meta.url), 'utf8'));
const staged = new Set(fs.readdirSync(new URL('locks', import.meta.url)).filter(n => n.endsWith('.json'))
  .flatMap(n => JSON.parse(fs.readFileSync(new URL(`locks/${n}`, import.meta.url), 'utf8')).files.map(f => f.to)));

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
    // Our own pages are in the tree; a third-party page is one a lock file stages.
    for (const w of runs) {
      const file = w.page.split('?')[0];
      assert.ok(file.startsWith('pages/') ? fs.existsSync(new URL(file, import.meta.url)) : staged.has(file), w.page);
    }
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

// ----- the matrix plan -----
const sha = text => crypto.createHash('sha256').update(text).digest('hex');

test('input states: names, the Gray order of the plan, and what a 3DoF or 6DoF state brings', () => {
  assert.deepEqual(stateOf('6dof+controllers+hands'), {name: '6dof+hands+controllers', head: '6dof', hands: true, controllers: 2});
  assert.deepEqual(stateOf('3dof+controllers'), {name: '3dof+controllers', head: '3dof', hands: false, controllers: 1});
  for (const bad of ['', '9dof', '3dof+feet', '3dof+hands+hands', 'hands']) assert.throws(() => stateOf(bad), /no input state/);
  const all = manifest.matrix.states.map(stateOf);
  assert.equal(new Set(all.map(s => s.name)).size, 8);
  // One switch changes between neighbours, so no state is entered through an untested double change.
  for (let i = 1; i < all.length; i++)
    assert.equal((all[i].head !== all[i - 1].head) + (all[i].hands !== all[i - 1].hands) + (!all[i].controllers !== !all[i - 1].controllers), 1, all[i].name);
  assert.deepEqual(parse(['--plan', 'matrix', '--states', '6dof+controllers+hands,3dof', '--frames', '300']).states, ['6dof+hands+controllers', '3dof']);
  assert.equal(parse([]).frames, null);
  assert.deepEqual(parse(['--plan', 'matrix', '--input', '{"handsNeedFeature":false}']).input, {handsNeedFeature: false});
  assert.throws(() => parse(['--input', '[1]']));
  for (const bad of [['--frames', '10'], ['--frames', '60.5'], ['--states', '4dof'], ['--device', 'magic'], ['--device', 'command'],
    ['--device-command', 'true'], ['--device', 'command', '--device-command', 'x {speed}'], ['--state-timeout', '1']]) assert.throws(() => parse(bad), bad.join(' '));
});

test('device control: the page script says what it does not train; the command back end fills a checked template', async () => {
  const o = parse(['--plan', 'matrix', '--device', 'command', '--device-settle-ms', '5', '--device-command', 'adb -s {serial} shell setprop debug.sim {dof},{hands},{controllers} # {state} {package}']);
  const said = [], io = {evaluate: async x => said.push(x), run: line => (said.push(line), 'ok'), pause: async ms => said.push(ms)};
  const command = deviceControls.command(o, {serial: 'PACIFICRAM', package: 'org.chromium.chrome'});
  assert.equal(await command.apply(stateOf('6dof+hands+controllers'), io), 'ok');
  assert.deepEqual(said, ['adb -s PACIFICRAM shell setprop debug.sim 6,1,2 # 6dof+hands+controllers org.chromium.chrome', 5]);
  // The scripted input stands aside: nothing scripted, real sources passed through, no scripted presses.
  assert.deepEqual(command.input, {mode: 'add', controllers: 0, hands: false, head: '3dof', triggerEveryMs: 0, padEveryMs: 0});
  assert.throws(() => commandLine('x {serial}', stateOf('3dof'), {serial: 'a; rm -rf /'}), /cannot carry/);
  assert.throws(() => commandLine('x {nope}', stateOf('3dof'), {}), /no placeholder/);
  const script = deviceControls['page-script'](parse([]), {});
  assert.match(script.trains, /no browser C\+\+ input code/);
  said.length = 0;
  await script.apply(stateOf('3dof+hands'), io);
  assert.equal(said[0], 'void Object.assign(__pacificInput.config, {"controllers":0,"hands":true,"head":"3dof"})');
});

test('device control: the documented command sets the runtime simulator\'s property for every state', () => {
  // The line README.md, train.mjs and platform/pacific/monado/service/SIM.md give: add 1 for 6DoF, 2 for
  // controllers, 4 for hands, 8 for the right controller alone. sh on the host works the sum out.
  // setprop is a toolbox tool on Android 14, not a toybox one, and the guest has no setprop link.
  const line = 'adb -s {serial} shell toolbox setprop debug.pacific.sim $(( {dof}/6 + 2*({controllers}>0) + 4*{hands} + 8*({controllers}==1) ))';
  for (const file of ['README.md', 'train.mjs', '../../../platform/pacific/monado/service/SIM.md']) {
    const text = fs.readFileSync(new URL(file, import.meta.url), 'utf8');
    assert.ok(text.includes(line), file);
    assert.ok(!/toybox setprop/.test(text), `${file} names toybox for setprop`);
  }
  parse(['--plan', 'matrix', '--device', 'command', '--device-command', line]);
  const value = name => execFileSync('sh', ['-c', commandLine(line, stateOf(name), {serial: 'PACIFICRAM'}).replace(/^adb/, 'echo')], {encoding: 'utf8'}).trim();
  assert.equal(value('6dof+hands+controllers'), '-s PACIFICRAM shell toolbox setprop debug.pacific.sim 7');
  const values = Object.fromEntries(manifest.matrix.states.map(name => [name, Number(value(name).split(' ').at(-1))]));
  assert.deepEqual(values, {'3dof': 0, '3dof+controllers': 10, '3dof+hands+controllers': 14, '3dof+hands': 4,
    '6dof+hands': 5, '6dof+hands+controllers': 7, '6dof+controllers': 3, '6dof': 1});
});

test('permissions: hand tracking is granted with vr when a load has hands, and dropped when the browser does not know it', async () => {
  assert.deepEqual(permissionsFor(false), ['vr']);
  assert.deepEqual(permissionsFor(true), ['vr', 'handTracking']);
  const calls = [], knows = async (method, params) => { calls.push([method, params]); };
  assert.deepEqual(await grant(knows, 'http://127.0.0.1:37920', true), {granted: ['vr', 'handTracking']});
  assert.deepEqual(await grant(knows, 'http://127.0.0.1:37920', false), {granted: ['vr']});
  assert.deepEqual(calls, [['Browser.grantPermissions', {permissions: ['vr', 'handTracking'], origin: 'http://127.0.0.1:37920'}],
    ['Browser.grantPermissions', {permissions: ['vr'], origin: 'http://127.0.0.1:37920'}]]);
  // An older browser rejects the whole call for the unknown name: vr alone is granted, and the record says why.
  calls.length = 0;
  const old = async (method, params) => { calls.push(params.permissions); if (params.permissions.includes('handTracking')) throw Error('Browser.grantPermissions: Unknown permission type: handTracking'); };
  assert.deepEqual(await grant(old, 'http://localhost:1', true), {granted: ['vr'], refused: 'handTracking: Browser.grantPermissions: Unknown permission type: handTracking'});
  assert.deepEqual(calls, [['vr', 'handTracking'], ['vr']]);
  // A failure that is not about hands is not hidden.
  await assert.rejects(grant(async () => { throw Error('socket closed'); }, 'http://localhost:1', false), /socket closed/);
  await assert.rejects(grant(async () => { throw Error('socket closed'); }, 'http://localhost:1', true), /socket closed/);
});

test('a state counts only when the frames show it', () => {
  const seen = {frames: 600, views: 2, controllers: 2, hands: 2, joints: 50, headMoved: 0.31};
  assert.deepEqual(mismatch(stateOf('6dof+hands+controllers'), seen, 0.05), []);
  assert.match(mismatch(stateOf('3dof+hands+controllers'), {...seen, controllers: 1}, 0.05)[0], /head moved 0.31 m, 3dof is under 0.05 m/);
  // The number of controllers is part of the state: one in 3DoF, two in 6DoF, whatever the back end.
  assert.deepEqual(mismatch(stateOf('3dof+controllers'), {...seen, controllers: 2, hands: 0, joints: 0, headMoved: 0}, 0.05), ['2 controllers seen, the state has 1']);
  assert.deepEqual(mismatch(stateOf('3dof+controllers'), {...seen, controllers: 1, hands: 0, joints: 0, headMoved: 0}, 0.05), []);
  assert.deepEqual(mismatch(stateOf('6dof+controllers'), {...seen, controllers: 1, hands: 0, joints: 0}, 0.05), ['1 controller seen, the state has 2']);
  assert.match(mismatch(stateOf('6dof+controllers'), seen, 0.05)[0], /2 hands seen/);
  assert.match(mismatch(stateOf('6dof+hands'), seen, 0.05)[0], /2 controllers seen/);
  assert.match(mismatch(stateOf('6dof+hands+controllers'), {...seen, hands: 0, joints: 0}, 0.05)[0], /no hand input source/);
  // Hands on the session that the page never read are not hands the page trained on.
  assert.match(mismatch(stateOf('6dof+hands+controllers'), {...seen, joints: 0}, 0.05)[0], /read 0 joint poses/);
  assert.match(mismatch(stateOf('6dof+hands+controllers'), {...seen, controllers: 0}, 0.05)[0], /no controller seen/);
  assert.deepEqual(mismatch(stateOf('3dof'), {frames: 0}, 0.05), ['no XR frames']);
  assert.deepEqual(mismatch(stateOf('3dof'), {frames: 9, views: 2, controllers: 0, hands: 0, joints: 0, headMoved: 0.01}, 0.05), []);
});

test('what was active: multiview needs the page and the calls to agree, and a fallback must draw as the plain page', () => {
  const page = {api: 'webgl2', multiview: {requested: true, active: true, engine: 'x'}, referenceSpace: {active: 'local-floor'}};
  const layer = {binding: 'webgl', kind: 'projection', textureType: 'texture-array', textureArrayLength: 2};
  const seen = {output: layer, multiviewCalls: 4, multiviewPipelines: 0, views: 2, granted: ['hand-tracking'], referenceSpaces: ['local-floor']};
  assert.deepEqual([active(page, seen).multiview, active(page, seen).api, active(page, seen).handTracking], [true, 'webgl2', true]);
  const claimedOnly = active(page, {...seen, multiviewCalls: 0});
  assert.equal(claimedOnly.multiview, false);
  assert.match(claimedOnly.multiviewDisagrees, /page says true, calls seen say false/);
  const off = {...page, multiview: {requested: true, active: false, engine: 'no extension', sameAsOff: true}};
  const base = {...seen, output: {binding: 'webgl', kind: 'base-layer'}, multiviewCalls: 0};
  assert.deepEqual([active(off, base).multiview, active(off, base).plain, active(off, base).multiviewNote], [false, true, 'no extension']);
  assert.equal(active({...off, multiview: {...off.multiview, sameAsOff: false}}, {...seen, multiviewCalls: 0}).plain, false);
  // A page of someone else's: only what the browser was asked to do.
  const gpu = {output: {binding: 'webgpu', kind: 'projection', textureType: 'texture'}, multiviewPipelines: 0, views: 2, granted: null, referenceSpaces: ['viewer', 'local']};
  assert.deepEqual([active(null, gpu).api, active(null, gpu).multiview, active(null, gpu).referenceSpace, active(null, gpu).handTracking], ['webgpu', false, 'local', null]);
  assert.equal(active(null, {...gpu, multiviewPipelines: 2}).multiview, true);
  assert.match(active({...page, api: 'webgpu'}, seen).apiDisagrees, /page says webgpu/);
  assert.equal(cellName({engine: 'three.js', api: 'webgl2'}, true), 'three.js / webgl2 / multiview');
});

test('the matrix plan: one load per page, the multiview attempt first, samples with their own states', () => {
  const o = parse(['--plan', 'matrix']), m = matrixOf(manifest, o), list = cells(select(manifest, o), m);
  assert.equal(matrixOf(manifest, parse([])), null);
  assert.equal(matrixOf(manifest, parse(['--plan', 'bench'])), null);
  assert.equal(m.frames, 600);
  assert.equal(list.length, 16);
  const engines = list.filter(c => c.own);
  assert.deepEqual(engines.map(c => `${c.workload.engine}/${c.workload.api}`).sort(),
    ['Babylon.js/webgl2', 'Babylon.js/webgpu', 'PlayCanvas/webgl2', 'PlayCanvas/webgpu', 'three.js/webgl2', 'three.js/webgpu']);
  for (const c of engines) {
    assert.match(c.page, /load=low&hands=1&ref=local-floor&mv=1$/);
    assert.equal(c.multiview, true);
    assert.equal(c.states.length, 8);
  }
  const ten = list.filter(c => !c.own);
  assert.equal(ten.length, 10);
  for (const c of ten) {
    assert.match(c.page, /^vendor\/webxr-samples\/6d548461\/[\w\/-]+\.html\?usePolyfill=0$/);
    assert.ok(c.states.length >= 1 && c.workload.enter.click);
  }
  assert.equal(ten.filter(c => c.multiview).map(c => c.id).join(), 'sample-proj-multiview');
  assert.ok(ten.find(c => c.id === 'sample-proj-multiview').workload.needs);
  // Every state of the plan is run by some sample too, apart from the two with hands and controllers together.
  const sampled = new Set(ten.flatMap(c => c.states.map(s => s.name)));
  assert.deepEqual(m.states.map(s => s.name).filter(n => !sampled.has(n)), ['3dof+hands+controllers', '6dof+hands+controllers']);
  // --states narrows the samples as well; a sample is not driven outside the matrix plan.
  const narrow = parse(['--plan', 'matrix', '--states', '6dof']);
  assert.deepEqual(cells(select(manifest, narrow), matrixOf(manifest, narrow)).filter(c => c.states.length).map(c => c.id).filter(id => id.startsWith('sample-')),
    ['sample-immersive-vr-session', 'sample-webgpu-immersive-vr-session', 'sample-room-scale', 'sample-proj-multiview']);
  assert.throws(() => select(manifest, parse(['--only', 'sample-room-scale'])), /only by the matrix plan/);
  assert.equal(select(manifest, parse(['--plan', 'matrix', '--only', 'sample-room-scale'])).length, 1);
  // The old plans are what they were.
  assert.deepEqual(manifest.plans.pgo, ['babylon-webgpu', 'babylon-webgl2', 'babylon-tick-webgpu', 'playcanvas-webgpu', 'playcanvas-webgl2', 'three-radiance-webgpu', 'audio-worklet-webgl2']);
  assert.ok(select(manifest, parse(['--plan', 'pgo'])).every(w => !/mv=|hands=/.test(w.page)));
});

test('matrix budget: counted frames, load counts and a worst case from the limits', () => {
  const o = parse(['--plan', 'matrix']), m = matrixOf(manifest, o), b = matrixBudget(cells(select(manifest, o), m), m, o);
  assert.deepEqual(b.pageLoads, {least: 16, most: 22});
  assert.equal(b.countedFrames, (6 * 8 + 20) * 600);
  assert.deepEqual(b.expectedSeconds, {at72Hz: 567, at30Hz: 1360});
  assert.ok(b.worstCaseSeconds > b.expectedSeconds.at30Hz);
  const small = parse(['--plan', 'matrix', '--only', 'sample-room-scale', '--frames', '60', '--state-timeout', '20', '--dump']);
  const ms = matrixOf(manifest, small), bs = matrixBudget(cells(select(manifest, small), ms), ms, small);
  assert.equal(bs.worstCaseSeconds, 15 + (60 + 60 + 2 * (5 + 5 + 20) + 110) + 300 + 30);
});

test('processes: kinds, the page\'s renderer by CPU time, and what was lost before the dump', () => {
  const info = [{type: 'browser', id: 10, cpuTime: 3}, {type: 'GPU', id: 11, cpuTime: 50}, {type: 'renderer', id: 30, cpuTime: 0.1},
    {type: 'renderer', id: 20, cpuTime: 4}, {type: 'utility', id: 12, cpuTime: 1}];
  const start = processes(info), end = processes(info.map(p => p.id === 20 ? {...p, cpuTime: 9.5} : p.id === 30 ? {...p, cpuTime: 0.12} : p));
  assert.deepEqual([start.renderers, start.gpu, start.browser], [[20, 30], [11], [10]]);
  assert.deepEqual(busiest(start, end), {pid: 20, cpuSeconds: 5.5});
  // A renderer born inside the cell has no earlier reading.
  assert.deepEqual(busiest(processes(info.filter(p => p.id !== 20)), end), {pid: 20, cpuSeconds: 9.5});
  const ps = psProcesses(['  PID NAME', ' 900 org.chromium.chrome', ' 950 org.chromium.chrome:privileged_process0',
    ' 990 org.chromium.chrome:sandboxed_process0:org.chromium.content.app.SandboxedProcessService0:1', ' 400 org.chromium.chrome.other', ' 77 surfaceflinger'].join('\n'), 'org.chromium.chrome');
  assert.deepEqual([ps.renderers, ps.gpu, ps.browser], [[990], [950], [900]]);
  assert.equal(busiest(ps, ps), null);
  const trained = new Map([[20, {kind: 'renderer', cells: ['a', 'b']}], [11, {kind: 'GPU', cells: ['a', 'b']}]]);
  assert.deepEqual(lost(trained, end), []);
  assert.deepEqual(lost(trained, processes(info.filter(p => p.id !== 20).concat({type: 'renderer', id: 41, cpuTime: 0}))), [{pid: 20, kind: 'renderer', cells: ['a', 'b']}]);
  assert.deepEqual(lost(trained, processes(info.map(p => p.id === 11 ? {...p, id: 99} : p))).map(g => g.kind), ['GPU']);
});

test('sample staging: corrections are applied to the exact bytes, CDN imports point at pinned local files', async () => {
  const dir = fs.mkdtempSync(path.join(os.tmpdir(), 'wl-')), root = path.join(dir, 'site/vendor/s');
  fs.mkdirSync(path.join(root, 'js'), {recursive: true});
  const before = "ok = gl.getExtension('A') != null;\nimport 'https://cdn.example/m@1/m.js';\n", after = before.replace("!= null;", "!= null || gl.getExtension('B') != null;");
  fs.writeFileSync(path.join(root, 'page.html'), before);
  fs.writeFileSync(path.join(root, 'js/x.js'), "const P = 'https://cdn.example/assets@1/profiles';\n");
  fs.writeFileSync(path.join(dir, 'fixes.json'), JSON.stringify({'page.html': {before: sha(before), after: sha(after), edits: [["!= null;", "!= null || gl.getExtension('B') != null;"]]},
    'not-staged.html': {before: 'x', after: 'y', edits: []}}));
  fs.writeFileSync(path.join(dir, 'sources.lock'), `${sha('M')} deps/m.js https://cdn.example/m@1/m.js\n${sha('P')} deps/profiles/list.json https://cdn.example/assets@1/profiles/list.json\n${sha('Z')} samples.zip https://example/z.zip\n`);
  const plan = {root: 'vendor/s', corrections: 'fixes.json', deps: 'sources.lock', depsWanted: '^deps/',
    localize: [['https://cdn.example/m@1/m.js', '/vendor/s/deps/m.js'], ['https://cdn.example/assets@1/profiles', '/vendor/s/deps/profiles']]};
  const asked = [], fetcher = async (url, digest, name) => { asked.push([name, digest === sha(name === 'deps/m.js' ? 'M' : 'P')]); return Buffer.from(name === 'deps/m.js' ? 'M' : 'P'); };
  assert.deepEqual(await samples(plan, path.join(dir, 'site'), dir, fetcher), {corrected: ['page.html'], localized: 2, deps: 2});
  assert.equal(fs.readFileSync(path.join(root, 'page.html'), 'utf8'), after.replace('https://cdn.example/m@1/m.js', '/vendor/s/deps/m.js'));
  assert.equal(fs.readFileSync(path.join(root, 'js/x.js'), 'utf8'), "const P = '/vendor/s/deps/profiles';\n");
  assert.equal(fs.readFileSync(path.join(root, 'deps/profiles/list.json'), 'utf8'), 'P');
  assert.deepEqual(asked, [['deps/m.js', true], ['deps/profiles/list.json', true]]);
  // Other bytes than the correction was written for: refuse, do not guess.
  fs.writeFileSync(path.join(root, 'page.html'), before + ' ');
  await assert.rejects(samples(plan, path.join(dir, 'site'), dir, fetcher), /not the bytes its correction was written for/);
  fs.writeFileSync(path.join(root, 'page.html'), before);
  fs.writeFileSync(path.join(dir, 'sources.lock'), `${sha('M')} deps/../../m.js https://cdn.example/m@1/m.js\n`);
  await assert.rejects(samples(plan, path.join(dir, 'site'), dir, fetcher), /bad entry/);
  fs.rmSync(dir, {recursive: true});
});

test('the samples lock is the pinned revision, and the harness corrections it relies on are there', () => {
  const lock = JSON.parse(fs.readFileSync(new URL('locks/samples.json', import.meta.url), 'utf8')), plan = lock.samples;
  const series = JSON.parse(fs.readFileSync(new URL('../chromium-build/series.json', import.meta.url), 'utf8'));
  assert.equal(plan.revision, series.pins.sample);
  const pinned = fs.readFileSync(new URL(plan.deps, import.meta.url), 'utf8');
  assert.ok(pinned.includes(`${plan.archiveSha256} samples.zip`) && pinned.includes(plan.revision));
  for (const f of lock.files) {
    assert.ok(f.url.startsWith(`https://raw.githubusercontent.com/immersive-web/webxr-samples/${plan.revision}/`) && f.to.startsWith(plan.root + '/') && /^[0-9a-f]{64}$/.test(f.sha256), f.to);
    assert.equal(f.url.split(plan.revision + '/')[1], f.to.slice(plan.root.length + 1));
  }
  const fixes = JSON.parse(fs.readFileSync(new URL(plan.corrections, import.meta.url), 'utf8')), names = new Set(lock.files.map(f => f.to.slice(plan.root.length + 1)));
  assert.deepEqual(Object.keys(fixes).filter(n => names.has(n)), ['layers-samples/proj-multiview.html']);
  assert.equal(lock.files.find(f => f.to.endsWith('proj-multiview.html')).sha256, fixes['layers-samples/proj-multiview.html'].before);
  assert.ok(pinned.split('\n').filter(l => new RegExp(plan.depsWanted).test(l.split(/\s+/)[1] ?? '')).length >= 2);
});
