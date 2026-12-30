// SPDX-License-Identifier: BSD-3-Clause
import assert from 'node:assert/strict';
import fs from 'node:fs';
import test from 'node:test';
import os from 'node:os';
import crypto from 'node:crypto';
import path from 'node:path';
import {execFileSync} from 'node:child_process';
import {active, budget, busiest, cellName, cells, commandLine, deviceControls, external, externalInput, externalOk, grant, handsWanted, lost, markAs, matrixBudget, matrixOf, mismatch,
  padCommandLine, padCommandSeconds, padLogOf, padMode, padModeBytes, padProbeSeconds, pads, pageScripts, parse, permissionsFor, processes, psProcesses, route, select, simCommands, stateOf,
  stateWindow, verdict, windowDefaults, windowOf} from './train.mjs';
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
    {...good, steps: [{wait: 5, press: 100}]}, {...good, steps: [{click: 'x'}]}, {...good, probe: '1', probeFile: 'p.js'},
    // A state step is an input state as the matrix names them, in a session, bounded by time or by frames.
    {...good, steps: [{state: '6dof+touch'}]}, {...good, steps: [{state: '6dof+controllers+sense'}]}, {...good, steps: [{state: '6dof+ds4+xbox'}]}, {...good, steps: [{state: '6dof+toString'}]},
    {...good, steps: [{state: '6dof+sense', wait: 100}]}, {...good, steps: [{state: '6dof+sense', ms: 500}]}, {...good, steps: [{state: '6dof+sense', ms: 12000.5}]},
    {...good, steps: [{state: '6dof', frames: 10}]}, {...good, steps: [{state: '6dof', ms: 5000, frames: 300}]}, {...good, steps: [{state: 42}]}]) {
    fs.writeFileSync(file, JSON.stringify(bad));
    assert.throws(() => external(file));
  }
  fs.writeFileSync(path.join(dir, 'p.js'), 'globalThis.__probe = 1;');
  fs.writeFileSync(file, JSON.stringify({...good, probeFile: 'p.js', steps: [{until: '__probe', timeoutMs: 100}, {eval: 'go()'}],
    routes: [...good.routes, {pattern: 'https://*', fail: 'NameNotResolved'}]}));
  assert.equal(external(file).probe, 'globalThis.__probe = 1;');
  fs.writeFileSync(file, JSON.stringify({...good, steps: [{config: {controllers: 0}}, {state: '6dof+sense', ms: 12000}, {state: '6dof+xbox'}, {state: '6dof', frames: 300}, {wait: 500}]}));
  assert.deepEqual(external(file).steps.filter(step => step.state).map(step => stateOf(step.state).name), ['6dof+sense', '6dof+xbox', '6dof']);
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
  assert.deepEqual(stateOf('6dof+controllers+hands'), {name: '6dof+hands+controllers', head: '6dof', hands: true, controllers: 2, sense: false, pad: null, xrpad: false});
  assert.deepEqual(stateOf('3dof+controllers'), {name: '3dof+controllers', head: '3dof', hands: false, controllers: 1, sense: false, pad: null, xrpad: false});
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
  // A name that every object has (toString, constructor) is no back end and no plan.
  for (const name of ['toString', 'constructor', '__proto__', 'hasOwnProperty']) {
    assert.throws(() => parse(['--plan', 'matrix', '--device', name]), /--device must be one of page-script, command, sim-file, sim-property/, name);
    assert.throws(() => select(manifest, {plan: name}), new RegExp(`no plan ${name}`), name);
  }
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

// The two lines platform/pacific/monado/service/SIM.md gives for the runtime's scripted devices, one per source of
// the mode: add 1 for 6DoF, 2 for controllers, 4 for hands, 8 for the right controller alone. setprop is a toolbox
// tool on Android 14, not a toybox one, and the guest has no setprop link, no chmod and no mv, so each tool is named
// through the binary that holds it, by its full path. README.md and train.mjs give the same two lines with the two
// further terms SIM.md names for them, {held} and {xrpad} (simCommands): 16 for PS VR2 Sense controllers in
// place of the Touch ones, 128 for the gamepad in the runtime's gamepad role.
const simProperty = 'adb -s {serial} shell /system/bin/toolbox setprop debug.pacific.sim $(( {dof}/6 + 2*({controllers}>0) + 4*{hands} + 8*({controllers}==1) ))';
const simFile = 'adb -s {serial} shell "echo $(( {dof}/6 + 2*({controllers}>0) + 4*{hands} + 8*({controllers}==1) )) > /data/local/tmp/apptest/sim-mode.new && ' +
  '/system/bin/toybox chmod 644 /data/local/tmp/apptest/sim-mode.new && /system/bin/toybox mv -f /data/local/tmp/apptest/sim-mode.new /data/local/tmp/apptest/sim-mode"';
const simSum = '$(( {dof}/6 + 2*({controllers}>0) + 4*{hands} + 8*({controllers}==1) + {held}*({controllers}>0) + {xrpad} ))';
const simValues = {'3dof': 0, '3dof+controllers': 10, '3dof+hands+controllers': 14, '3dof+hands': 4,
  '6dof+hands': 5, '6dof+hands+controllers': 7, '6dof+controllers': 3, '6dof': 1};
// The values SIM.md states for the states with a Sense or the gamepad ("The mode and its two sources").
const simValuesMore = {'3dof+sense': 26, '3dof+hands+sense': 30, '6dof+sense': 19, '6dof+hands+sense': 23, '6dof+xrpad': 129, '6dof+sense+xrpad': 147,
  '3dof+xrpad': 128, '6dof+hands+controllers+xrpad': 135, '6dof+sense+xbox': 19, '3dof+ds4': 0, '6dof+hands+sense+xbox': 23};

// Runs a command line as the trainer does, through sh -c on the host, with an adb that prints its arguments one
// per line. What comes back is what adb would be given: the arithmetic already worked out by the host's sh.
function adbArguments(line) {
  const bin = fs.mkdtempSync(path.join(os.tmpdir(), 'pacific-adb-'));
  try {
    fs.writeFileSync(path.join(bin, 'adb'), '#!/bin/sh\nfor a in "$@"; do printf \'%s\\n\' "$a"; done\n', {mode: 0o755});
    return execFileSync('sh', ['-c', line], {encoding: 'utf8', env: {...process.env, PATH: `${bin}${path.delimiter}${process.env.PATH}`}}).trimEnd().split('\n');
  } finally {
    fs.rmSync(bin, {recursive: true});
  }
}

test('device control: the documented commands are in every document, with each device tool by its full path', () => {
  // What the trainer holds is SIM.md's two lines with SIM.md's longer sum in place of the shorter one.
  assert.equal(simCommands.property, simProperty.replace(/\$\(\(.*\)\)/, simSum));
  assert.equal(simCommands.file, simFile.replace(/\$\(\(.*?\)\)/, simSum));
  assert.equal(simCommands.pad, 'adb -s {serial} shell "echo {pad} > /data/local/tmp/apptest/pad-mode.new && /system/bin/toybox chmod 644 /data/local/tmp/apptest/pad-mode.new && ' +
    '/system/bin/toybox mv -f /data/local/tmp/apptest/pad-mode.new /data/local/tmp/apptest/pad-mode"');
  assert.equal(simCommands.padLog, 'adb -s {serial} shell /system/bin/toybox cat /data/local/tmp/apptest/pad-log');
  for (const file of ['README.md', 'train.mjs', '../../../platform/pacific/monado/service/SIM.md']) {
    const text = fs.readFileSync(new URL(file, import.meta.url), 'utf8'), sim = file.endsWith('SIM.md');
    assert.ok(text.includes(sim ? simProperty : simCommands.property), `${file} lacks the property command`);
    assert.ok(text.includes(sim ? simFile : simCommands.file), `${file} lacks the file command`);
    assert.ok(text.includes(simSum), `${file} lacks the sum with {held} and {xrpad}`);
    // The pad player's two commands are the trainer's and its README's; SIM.md is about the runtime only.
    if (!sim) for (const line of [simCommands.pad, simCommands.padLog]) assert.ok(text.includes(line), `${file} lacks ${line.slice(0, 60)}`);
    assert.ok(!/toybox setprop/.test(text), `${file} names toybox for setprop`);
    for (const [number, line] of text.split('\n').entries()) {
      // A command that sets or reads the property names /system/bin/toolbox setprop or /system/bin/getprop.
      if (/setprop debug\.pacific\.sim/.test(line)) assert.match(line, /\/system\/bin\/toolbox setprop debug\.pacific\.sim/, `${file}:${number + 1}`);
      if (/getprop debug\.pacific\.sim/.test(line)) assert.match(line, /\/system\/bin\/getprop debug\.pacific\.sim/, `${file}:${number + 1}`);
      // A toybox tool for the mode file is named through /system/bin/toybox: the guest has no chmod, mv, rm or mkdir.
      assert.ok(!/\b(chmod|mv|rm|mkdir|cat) (-\w+ |\d+ )*\/data\/local\/tmp\/apptest/.test(line.replaceAll('/system/bin/toybox ', '/system/bin/toybox_')), `${file}:${number + 1} names a tool the guest lacks`);
    }
  }
  // The operator's choice between the two is one check, in the README.
  const readme = fs.readFileSync(new URL('README.md', import.meta.url), 'utf8');
  assert.ok(readme.includes('adb -s PACIFICRAM shell /system/bin/toolbox setprop debug.pacific.sim 0\nadb -s PACIFICRAM shell /system/bin/getprop debug.pacific.sim\n'));
});

// The lines around a run. A valid mode file wins at the runtime's start and is then the only source it reads, so a
// property run must remove the file first. The check that picks the source may leave the property at 0, so every
// stop clears it. am is a script that finds cmd through PATH; the lab's own scripts call cmd.
test('device control: the operator blocks start on one source, restart through cmd, and end with both sources cleared', () => {
  const restart = '/system/bin/cmd activity force-stop --user 0 org.freedesktop.monado.openxr_runtime';
  const remove = '/system/bin/toybox rm -f /data/local/tmp/apptest/sim-mode /data/local/tmp/apptest/sim-mode.new';
  const set = '/system/bin/toolbox setprop debug.pacific.sim 0';
  const clear = '/system/bin/toolbox setprop debug.pacific.sim ""';
  const read = file => fs.readFileSync(new URL(file, import.meta.url), 'utf8');
  const blocks = file => [...read(file).matchAll(/```sh\n([\s\S]*?)```/g)].map(m => m[1].trimEnd().split('\n'));
  const sim = '../../../platform/pacific/monado/service/SIM.md';
  for (const file of ['README.md', sim]) {
    assert.ok(!/\bam force-stop/.test(read(file)), `${file} restarts through am`);
    for (const line of blocks(file).flat()) {
      if (/force-stop/.test(line)) assert.ok(line === restart || line === `adb -s PACIFICRAM shell ${restart}`, `${file} restarts another way: ${line}`);
    }
  }
  // SIM.md: lines typed in a shell on the device.
  const typed = blocks(sim);
  assert.deepEqual(typed.filter(b => b.includes(set)), [[remove, set, restart]], 'the property start block');
  const stops = typed.filter(b => b.includes(clear));
  assert.equal(stops.length, 2, 'a stop block for each source');
  for (const b of stops) assert.deepEqual([...b].sort(), [remove, clear, restart].sort());
  for (const b of stops) assert.equal(b.at(-1), restart);
  assert.equal(typed.filter(b => b.at(-1) === restart).length, 4, 'two start blocks and two stop blocks');
  // README.md: the same from the lab host, around the trainer's line.
  const host = line => `adb -s PACIFICRAM shell ${line}`;
  const runs = blocks('README.md').filter(b => b.some(l => l.includes('force-stop')));
  assert.equal(runs.length, 2, 'a run block for each source');
  for (const b of runs) {
    // The trainer's line: the mode command for one source, then the two commands for the pad player.
    const at = b.findIndex(l => l.startsWith('node train.mjs --plan matrix --device command'));
    assert.ok(at > 0 && b[at + 1].includes('--device-command'));
    const property = b[at + 1].includes('setprop');
    assert.deepEqual(b.slice(at + 1, at + 4), [`  --device-command '${property ? simCommands.property : simCommands.file}' \\`, `  --pad-command '${simCommands.pad}' \\`,
      `  --pad-log-command '${simCommands.padLog}'`]);
    const before = b.slice(0, at), after = b.slice(at + 4);
    assert.equal(before.filter(l => l === host(restart)).length, 1, 'one restart before the browser starts');
    assert.ok(before.indexOf(host(restart)) < before.indexOf('node stage.mjs'));
    if (property) assert.deepEqual(before.slice(0, 3), [host(remove), host(set), host(restart)]);
    else assert.ok(!before.some(l => l.includes('setprop')), 'a file run sets no property');
    assert.deepEqual(after, property ? [host(`'${clear}'`), host(restart)] : [host(remove), host(`'${clear}'`), host(restart)]);
  }
});

test('device control: the property command sets the runtime simulator\'s property for every state', () => {
  parse(['--plan', 'matrix', '--device', 'command', '--device-command', simProperty]);
  parse(['--plan', 'matrix', '--device', 'command', '--device-command', simCommands.property]);
  // SIM.md's shorter line and the trainer's longer one give the same value for the eight states they share.
  for (const line of [simProperty, simCommands.property]) {
    const sent = name => adbArguments(commandLine(line, stateOf(name), {serial: 'PACIFICRAM'}));
    assert.deepEqual(sent('6dof+hands+controllers'), ['-s', 'PACIFICRAM', 'shell', '/system/bin/toolbox', 'setprop', 'debug.pacific.sim', '7']);
    assert.deepEqual(Object.fromEntries(manifest.matrix.states.map(name => [name, Number(sent(name).at(-1))])), simValues);
  }
  // A Sense adds 16 where there is a held controller, the gamepad 128; a game pad of the pad player is no business of the runtime's mode.
  const more = name => Number(adbArguments(commandLine(simCommands.property, stateOf(name), {serial: 'PACIFICRAM'})).at(-1));
  assert.deepEqual(Object.fromEntries(Object.keys(simValuesMore).map(name => [name, more(name)])), simValuesMore);
});

test('device control: the file command hands the device one command with the host\'s sum in it, and that command leaves the mode file', () => {
  parse(['--plan', 'matrix', '--device', 'command', '--device-command', simFile]);
  const sent = name => adbArguments(commandLine(simCommands.file, stateOf(name), {serial: 'PACIFICRAM'}));
  assert.deepEqual(adbArguments(commandLine(simFile, stateOf('6dof+hands+controllers'), {serial: 'PACIFICRAM'})), sent('6dof+hands+controllers'));
  // One argument after "shell": the redirection and the && are the device shell's, the number is the host's.
  assert.deepEqual(sent('6dof+hands+controllers'), ['-s', 'PACIFICRAM', 'shell',
    'echo 7 > /data/local/tmp/apptest/sim-mode.new && /system/bin/toybox chmod 644 /data/local/tmp/apptest/sim-mode.new && ' +
    '/system/bin/toybox mv -f /data/local/tmp/apptest/sim-mode.new /data/local/tmp/apptest/sim-mode']);
  const values = {};
  const guest = fs.mkdtempSync(path.join(os.tmpdir(), 'pacific-guest-'));
  try {
    for (const name of [...manifest.matrix.states, ...Object.keys(simValuesMore)]) {
      const args = sent(name);
      assert.equal(args.length, 4, name);
      assert.ok(!/[$"'`\\]/.test(args[3]), `${name}: something is left for the device shell to expand`);
      values[name] = Number(/^echo (\d+) > /.exec(args[3])[1]);
      // The device's half, run here with the host's chmod and mv standing in for toybox's and a scratch
      // directory for the guest's. It must leave the value and a newline, mode 644, and no .new file,
      // also when the mode file is already there.
      const here = args[3].replaceAll('/system/bin/toybox ', '').replaceAll('/data/local/tmp/apptest', guest);
      assert.ok(!here.includes('/system/bin') && !here.includes('/data/'), here);
      execFileSync('sh', ['-c', here]);
      assert.deepEqual(fs.readdirSync(guest), ['sim-mode'], name);
      assert.equal(fs.readFileSync(path.join(guest, 'sim-mode'), 'utf8'), `${values[name]}\n`, name);
      assert.equal(fs.statSync(path.join(guest, 'sim-mode')).mode & 0o777, 0o644, name);
    }
  } finally {
    fs.rmSync(guest, {recursive: true});
  }
  assert.deepEqual(values, {...simValues, ...simValuesMore});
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
  // A gamepad in the runtime's gamepad role, where a browser gives it as an input source: the observer counts it
  // among the controllers (a source with a gamepad and no hand), and a state with +xrpad does not take it for a
  // held one. One at most, and only in such a state.
  const role = {handedness: 'none', targetRayMode: 'gaze', profiles: ['generic-gamepad'], hand: false, mapping: 'xr-standard', buttons: 17, axes: 4};
  const held = h => ({handedness: h, targetRayMode: 'tracked-pointer', profiles: ['oculus-touch'], hand: false, mapping: 'xr-standard', buttons: 6, axes: 4});
  const plain = {...seen, hands: 0, joints: 0}, withRole = (controllers, ...sources) => ({...plain, controllers, sources: {...sources, length: sources.length, changes: []}});
  assert.deepEqual(mismatch(stateOf('6dof+xrpad'), withRole(1, role), 0.05), []);
  assert.deepEqual(mismatch(stateOf('6dof+xrpad'), withRole(0), 0.05), []);
  assert.deepEqual(mismatch(stateOf('6dof+controllers+xrpad'), withRole(3, held('left'), held('right'), role), 0.05), []);
  assert.deepEqual(mismatch(stateOf('6dof+controllers+xrpad'), withRole(2, held('left'), held('right')), 0.05), []);
  assert.deepEqual(mismatch(stateOf('3dof+sense+xrpad'), {...withRole(2, held('right'), role), headMoved: 0}, 0.05), []);
  assert.deepEqual(mismatch(stateOf('6dof+xrpad'), withRole(1, held('right')), 0.05), ['1 controller seen']);
  assert.deepEqual(mismatch(stateOf('6dof+xrpad'), withRole(2, role, {...role, profiles: ['other']}), 0.05), ['1 controller seen']);
  assert.deepEqual(mismatch(stateOf('6dof+controllers+xrpad'), withRole(2, held('left'), role), 0.05), ['1 controller seen, the state has 2']);
  assert.deepEqual(mismatch(stateOf('6dof+xrpad'), withRole(1, {...role, hand: true}), 0.05), ['1 controller seen']);
  assert.deepEqual(mismatch(stateOf('6dof+xrpad'), withRole(1, {...role, buttons: 0}), 0.05), ['1 controller seen']);
  // Without +xrpad such a source is one controller too many, as any other.
  assert.deepEqual(mismatch(stateOf('6dof'), withRole(1, role), 0.05), ['1 controller seen']);
  assert.deepEqual(mismatch(stateOf('6dof+controllers'), withRole(3, held('left'), held('right'), role), 0.05), ['3 controllers seen, the state has 2']);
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
  assert.equal(list.length, 17);
  const engines = list.filter(c => c.workload.multiview === 'try');
  assert.deepEqual(engines.map(c => `${c.workload.engine}/${c.workload.api}`).sort(),
    ['Babylon.js/webgl2', 'Babylon.js/webgpu', 'PlayCanvas/webgl2', 'PlayCanvas/webgpu', 'three.js/webgl2', 'three.js/webgpu']);
  for (const c of engines) {
    assert.match(c.page, /load=low&hands=1&ref=local-floor&mv=1$/);
    assert.equal(c.multiview, true);
    // The eight states of the plan first, in the plan's order, whatever a page adds after them.
    assert.deepEqual(c.states.slice(0, 8).map(s => s.name), manifest.matrix.states);
  }
  const ten = list.filter(c => !c.own);
  assert.equal(ten.length, 10);
  for (const c of ten) {
    assert.match(c.page, /^vendor\/webxr-samples\/6d548461\/[\w\/-]+\.html\?usePolyfill=0$/);
    assert.ok(c.states.length >= 1 && c.workload.enter.click);
    assert.deepEqual(c.inline, []);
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

// The sampled plan for game pads and PS VR2 Sense controllers: not every state on every page, since the
// browser's gamepad code does not depend on the engine.
test('the matrix plan: pad states on the page before the session, Sense states in it, where the plan samples them', () => {
  const o = parse(['--plan', 'matrix']), m = matrixOf(manifest, o), list = cells(select(manifest, o), m), of = id => list.find(c => c.id === id);
  const names = c => [c.inline.map(s => s.name), c.states.map(s => s.name)];
  // The test page: each of the eight pads once on the visible page; in the session a Sense pair, one pad, the
  // pair taken away and put back, and everything together.
  assert.deepEqual(names(of('pad-models-webgl2')), [Object.keys(pads).map(p => `3dof+${p}`),
    ['6dof+sense', '6dof+xbox', '6dof+sense', '6dof', '6dof+sense', '6dof+hands+sense+xbox']]);
  assert.equal(of('pad-models-webgl2').workload.models, 'page');
  assert.ok(!manifest.plans.matrix.includes('pad-models-webgpu') && select(manifest, parse(['--plan', 'matrix', '--only', 'pad-models-webgpu'])).length === 1);
  // The two pages whose engine reads the Gamepad API itself get one pad each.
  assert.deepEqual([names(of('playcanvas-webgl2'))[0], names(of('playcanvas-webgpu'))[0]], [['3dof+dualsense'], ['3dof+xbox']]);
  // One Babylon and one three.js page take the pair away and put it back after the eight states.
  for (const id of ['babylon-webgl2', 'three-radiance-webgl2']) assert.deepEqual(names(of(id))[1].slice(7), ['6dof', '6dof+sense', '6dof', '6dof+sense'], id);
  for (const id of ['babylon-webgpu', 'three-radiance-webgpu', 'playcanvas-webgl2']) assert.equal(of(id).states.length, 8, id);
  assert.deepEqual(names(of('sample-controller-state'))[1], ['3dof+controllers', '6dof+controllers', '3dof+sense', '6dof+sense']);
  for (const id of ['sample-input-selection', 'sample-webgpu-input-selection']) {
    assert.deepEqual(names(of(id))[1], ['3dof+controllers', '6dof+controllers', '6dof+sense'], id);
    assert.equal(of(id).workload.models, 'registry');
  }
  // Every pad token is in the plan, and so is every state the README's table of mode values lists a Sense for.
  const run = new Set(list.flatMap(c => [...c.inline, ...c.states]));
  assert.deepEqual(Object.keys(pads).filter(p => ![...run].some(s => s.pad === p)), []);
  assert.ok([...run].some(s => s.sense && s.controllers === 1) && [...run].some(s => s.sense && s.controllers === 2 && s.hands));
  // --states narrows both lists of every page, in the page's own order and with its repeats.
  const narrow = parse(['--plan', 'matrix', '--states', '6dof,3dof+ds4,6dof+sense']), nm = matrixOf(manifest, narrow), nl = cells(select(manifest, narrow), nm);
  assert.deepEqual(names(nl.find(c => c.id === 'pad-models-webgl2')), [['3dof+ds4'], ['6dof+sense', '6dof+sense', '6dof', '6dof+sense']]);
  assert.deepEqual(names(nl.find(c => c.id === 'playcanvas-webgl2')), [[], ['6dof', '3dof+ds4', '6dof+sense']]);
  assert.deepEqual(names(nl.find(c => c.id === 'sample-input-selection')), [[], ['6dof+sense']]);
  // A plan that lists something else than a pad state for the page before the session is refused, with the page's name.
  const page = {id: 'p', page: 'pages/p.html', engine: 'x', api: 'webgl2'};
  for (const inlineStates of [['3dof'], ['3dof+sense'], ['6dof+hands+xbox'], ['3dof+xbox+xrpad'], ['3dof+controllers+ds4']])
    assert.throws(() => cells([{...page, inlineStates}], m), /^Error: p: .* cannot run on the page before the session/, inlineStates[0]);
  assert.throws(() => cells([{...page, inlineStates: ['3dof+ds4+xbox']}], m), /one game pad to a state/);
  assert.throws(() => cells([{...page, states: ['6dof+controllers+sense']}], m), /stands in place of \+controllers/);
  assert.deepEqual(cells([{...page, inlineStates: ['6dof+steam']}], m)[0].inline.map(s => s.name), ['6dof+steam']);
});

test('matrix budget: counted frames, timed windows, load counts and a worst case from the limits', () => {
  const o = parse(['--plan', 'matrix']), m = matrixOf(manifest, o), b = matrixBudget(cells(select(manifest, o), m), m, o);
  assert.deepEqual(b.pageLoads, {least: 17, most: 23});
  // States counted in frames: the eight of six engine pages, the 20 of the samples, and the three plain 6dof
  // states that stand between two Sense states.
  assert.equal(b.countedFrames, (6 * 8 + 20 + 3) * 600);
  // States bounded by time: ten pad states on the page at 22 s, one pad state in a session at 8 s, twelve with Sense controllers at 12 s.
  assert.deepEqual(b.timedWindows, {windows: 23, inline: 10, seconds: 10 * 22 + 8 + 12 * 12});
  assert.deepEqual(b.expectedSeconds, {at72Hz: Math.round(71 * 600 / 72 + 372), at30Hz: Math.round(71 * 600 / 30 + 372)});
  assert.deepEqual(b.expectedSeconds, {at72Hz: 964, at30Hz: 1792});
  // The same plan without its pad and Sense states: the 68 states of before and the one plain state of the test page.
  assert.deepEqual(b.before, {countedFrames: 69 * 600, expectedSeconds: {at72Hz: 575, at30Hz: 1380}});
  assert.ok(b.worstCaseSeconds > b.expectedSeconds.at30Hz);
  const small = parse(['--plan', 'matrix', '--only', 'sample-room-scale', '--frames', '60', '--state-timeout', '20', '--dump']);
  const ms = matrixOf(manifest, small), bs = matrixBudget(cells(select(manifest, small), ms), ms, small);
  assert.equal(bs.worstCaseSeconds, 15 + (60 + 60 + 2 * (5 + 5 + 20) + 110) + 300 + 30);
  assert.deepEqual([bs.timedWindows, bs.before.countedFrames], [{windows: 0, inline: 0, seconds: 0}, 120]);
  // A timed state is limited by its window, not by the frame timeout; a pad state by four host commands of 30 s
  // and two waits of 8 s for the player to say that its pads are gone, as well;
  // the states of the page before the session run on the first load only.
  const pad = parse(['--plan', 'matrix', '--only', 'playcanvas-webgl2', '--states', '3dof+dualsense,6dof', '--state-timeout', '20']);
  const mp = matrixOf(manifest, pad), bp = matrixBudget(cells(select(manifest, pad), mp), mp, pad);
  // (A page without a list of its own takes the states given, so here the pad state is run in the session as well, for 8 s.)
  assert.equal(bp.worstCaseSeconds, Math.ceil(15 + 2 * (180 + 60 + (5 + 5 + 8 + 136 + 0.5) + (5 + 5 + 20) + 110) + (5 + 22 + 136 + 0.5) + 30));
  assert.equal(padCommandSeconds, 136);
  assert.deepEqual([bp.perRun[0].inlineStates, bp.perRun[0].inlineSeconds, bp.perRun[0].timedStates], [1, 163.5, 1]);
  // A run with a pad command and a pad state asks the pad player once, before its first page, whether it is there:
  // one write of `off` at 30 s and the wait of 8 s for the player to say so. That is in the worst case. A run
  // without a pad command (the page-script back end) or without a pad state makes no such check.
  assert.equal(padProbeSeconds, 38);
  assert.deepEqual([b.padPlayerCheck, bp.padPlayerCheck], [undefined, undefined]);
  const budgetOf = (...args) => { const oo = parse(['--plan', 'matrix', ...args]), mm = matrixOf(manifest, oo); return matrixBudget(cells(select(manifest, oo), mm), mm, oo); };
  const file = budgetOf('--device', 'sim-file'), fileNoPad = budgetOf('--device', 'sim-file', '--states', '6dof,6dof+sense');
  assert.deepEqual([file.worstCaseSeconds - b.worstCaseSeconds, file.padPlayerCheck], [38, 38]);
  assert.deepEqual([fileNoPad.worstCaseSeconds - budgetOf('--states', '6dof,6dof+sense').worstCaseSeconds, fileNoPad.padPlayerCheck], [0, undefined]);
  assert.equal(budgetOf('--device', 'command', '--device-command', simCommands.file).padPlayerCheck, undefined);
  assert.equal(budgetOf('--device', 'sim-property', '--only', 'playcanvas-webgl2', '--states', '3dof+dualsense,6dof', '--state-timeout', '20').worstCaseSeconds, bp.worstCaseSeconds + 38);
  const sense = parse(['--plan', 'matrix', '--only', 'sample-controller-state', '--states', '6dof+sense', '--pull', 'x']);
  const mx = matrixOf(manifest, sense), bx = matrixBudget(cells(select(manifest, sense), mx), mx, sense);
  assert.equal(bx.worstCaseSeconds, 15 + (60 + 60 + (5 + 5 + 12) + 110) + 120 + 30);
  assert.deepEqual(bx.expectedSeconds, {at72Hz: 12, at30Hz: 12});
  // The state steps of an external app are in its budget.
  const steps = budget([{id: 'app', steps: [{wait: 100}, {state: '6dof+sense', ms: 12000}, {state: '6dof+xbox'}, {state: '6dof', frames: 300}]}], {seconds: 60, 'state-timeout': 40, 'device-settle-ms': 500});
  assert.equal(steps.worstCaseSeconds, Math.ceil(15 + 180 + 60 + 60 + (3 * 10.5 + 12 + 8 + 136.5 + 40) + 170 + 30));
  assert.deepEqual([steps.perRun[0].stateSteps, steps.perRun[0].stateSeconds], [3, 3 * 10.5 + 12 + 8 + 136.5 + 40]);
  // And so is the check of the pad player, for an app with a pad step under a pad command.
  const app = steps => [{id: 'app', steps}], with_ = {seconds: 60, 'state-timeout': 40, 'device-settle-ms': 500, 'pad-command': simCommands.pad, 'pad-log-command': simCommands.padLog};
  const checked = budget(app([{wait: 100}, {state: '6dof+sense', ms: 12000}, {state: '6dof+xbox'}, {state: '6dof', frames: 300}]), with_);
  assert.deepEqual([checked.worstCaseSeconds - steps.worstCaseSeconds, checked.padPlayerCheck, steps.padPlayerCheck], [38, 38, undefined]);
  assert.equal(budget(app([{state: '6dof+sense', ms: 12000}]), with_).padPlayerCheck, undefined);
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

// ----- PS VR2 Sense controllers and game pads: state names, commands, windows, checks -----

test('input states: a Sense in place of the held controllers, one game pad, the runtime\'s gamepad', () => {
  // +sense follows the rule for held controllers: the right one in 3DoF, a pair in 6DoF.
  assert.deepEqual(stateOf('6dof+sense'), {name: '6dof+sense', head: '6dof', hands: false, controllers: 2, sense: true, pad: null, xrpad: false});
  assert.deepEqual(stateOf('3dof+sense+hands'), {name: '3dof+hands+sense', head: '3dof', hands: true, controllers: 1, sense: true, pad: null, xrpad: false});
  // Every pad token, alone and with everything else; the name comes back in one order whatever order was written.
  assert.deepEqual(Object.keys(pads), ['ds4', 'dualsense', 'dualsenseusb', 'edge', 'xbox', 'xboxone', 'xboxusb', 'steam']);
  for (const pad of Object.keys(pads)) {
    assert.deepEqual(stateOf(`3dof+${pad}`), {name: `3dof+${pad}`, head: '3dof', hands: false, controllers: 0, sense: false, pad, xrpad: false});
    assert.equal(stateOf(`6dof+xrpad+${pad}+sense+hands`).name, `6dof+hands+sense+${pad}+xrpad`);
    assert.equal(stateOf(`6dof+${pad}+controllers`).name, `6dof+controllers+${pad}`);
  }
  assert.deepEqual(stateOf('6dof+xrpad'), {name: '6dof+xrpad', head: '6dof', hands: false, controllers: 0, sense: false, pad: null, xrpad: true});
  // What a pad token stands for: the pad player's device name, and the ids a page is to find in Gamepad.id.
  assert.deepEqual(Object.fromEntries(Object.entries(pads).map(([token, p]) => [token, `${p.device} ${p.vendor}:${p.product}`])), {
    ds4: 'ds4-bt 054c:05c4', dualsense: 'dualsense-bt 054c:0ce6', dualsenseusb: 'dualsense-usb 054c:0ce6', edge: 'edge-bt 054c:0df2',
    xbox: 'xbox-bt 045e:0b13', xboxone: 'xboxone-bt 045e:02fd', xboxusb: 'xbox-usb 045e:0b12', steam: 'steam-usb 28de:1302'});
  // The pad player's README lists the device names it knows; every token's device is one of them.
  const player = new URL('../../../input/padsim/README.md', import.meta.url);
  if (fs.existsSync(player)) for (const p of Object.values(pads)) assert.ok(fs.readFileSync(player, 'utf8').includes(`\`${p.device}\``), p.device);
  // Refused: Sense and Touch at once, two pads, a token twice, a token that does not exist, a pad without a head.
  assert.throws(() => stateOf('6dof+controllers+sense'), /\+sense says what the held controllers are/);
  assert.throws(() => stateOf('3dof+sense+controllers+hands'), /stands in place of \+controllers/);
  assert.throws(() => stateOf('3dof+ds4+xbox'), /one game pad to a state/);
  assert.throws(() => stateOf('6dof+dualsense+dualsenseusb'), /one game pad to a state/);
  for (const bad of ['3dof+sense+sense', '3dof+xbox+xbox', '6dof+xrpad+xrpad', '6dof+dualshock', '6dof+ds4-bt', '6dof+Sense', 'xbox', 'sense+6dof', '6dof+', '6dof+sense '])
    assert.throws(() => stateOf(bad), /no input state/, bad);
  // Nor is a token a name that every object has: the pad table is asked for its own keys only.
  for (const bad of ['6dof+toString', '6dof+constructor', '6dof+__proto__', '6dof+hasOwnProperty', '6dof+valueOf', '6dof+isPrototypeOf', '3dof+sense+toString', '6dof+xbox+constructor'])
    assert.throws(() => stateOf(bad), /no input state/, bad);
  assert.throws(() => parse(['--plan', 'matrix', '--states', '6dof+constructor,3dof+__proto__']), /no input state 6dof\+constructor/);
  assert.deepEqual(parse(['--plan', 'matrix', '--states', '6dof+xbox+sense,3dof+steam']).states, ['6dof+sense+xbox', '3dof+steam']);
  assert.throws(() => parse(['--plan', 'matrix', '--states', '6dof+controllers+sense']));
});

test('device commands: {held} and {xrpad} for the runtime\'s mode, {pad} for the pad player, and what a line may not carry', () => {
  const env = {serial: 'PACIFICRAM', package: 'org.chromium.chrome'};
  const line = name => commandLine('{state}: {dof} {hands} {controllers} {held} {xrpad}', stateOf(name), env);
  assert.equal(line('6dof+sense'), '6dof+sense: 6 0 2 16 0');
  assert.equal(line('3dof+hands+sense+xrpad'), '3dof+hands+sense+xrpad: 3 1 1 16 128');
  assert.equal(line('6dof+controllers+xbox'), '6dof+controllers+xbox: 6 0 2 0 0');
  assert.equal(line('3dof+xrpad'), '3dof+xrpad: 3 0 0 0 128');
  // The mode command has no {pad}: the pad player is steered by its own command.
  assert.throws(() => commandLine('x {pad}', stateOf('3dof+ds4'), env), /--device-command: no placeholder \{pad\}/);
  assert.equal(padCommandLine('adb -s {serial} shell echo {pad} # {package}', 'dualsense-bt:full', env), 'adb -s PACIFICRAM shell echo dualsense-bt:full # org.chromium.chrome');
  assert.equal(padCommandLine(simCommands.padLog, null, env, '--pad-log-command'), 'adb -s PACIFICRAM shell /system/bin/toybox cat /data/local/tmp/apptest/pad-log');
  // What a state's pad plays: the device of its token, the timeline of its window, the run's options.
  assert.equal(padMode(stateOf('3dof+ds4'), 'full'), 'ds4-bt:full');
  assert.equal(padMode(stateOf('6dof+sense+steam'), 'axes', {'pad-options': 'realname,hz=125'}), 'steam-usb:axes:realname,hz=125');
  for (const [token, p] of Object.entries(pads)) assert.equal(padCommandLine('{pad}', padMode(stateOf(`3dof+${token}`), 'full', {'pad-options': 'sys'}), {}), `${p.device}:full:sys`);
  // A refused {pad}: anything outside the pad player's own characters, a second pad, nothing at all.
  for (const bad of ['', 'ds4-bt full', 'ds4-bt:full xbox-bt:full', 'ds4-bt;reboot', 'ds4-bt$(id)', 'ds4-bt`id`', 'DS4-BT', 'ds4-bt:full\n', 'ds4-bt>x', "ds4-bt'", 'ds4-bt&', 'ds4_bt'])
    assert.throws(() => padCommandLine(simCommands.pad, bad, env), /\{pad\} is off or <device>/, JSON.stringify(bad));
  // The log command has no {pad}, the pad command has no state, and neither carries a bad serial.
  assert.throws(() => padCommandLine('cat {pad}', null, env, '--pad-log-command'), /--pad-log-command: no placeholder \{pad\}/);
  assert.throws(() => padCommandLine('echo {pad} {dof}', 'off', env), /--pad-command: no placeholder \{dof\}/);
  assert.throws(() => padCommandLine(simCommands.pad, 'off', {serial: 'a b'}), /cannot carry/);
  // A placeholder is a name of the line's own list, not one that every object has.
  for (const key of ['constructor', 'toString', '__proto__', 'hasOwnProperty', 'valueOf']) {
    assert.throws(() => commandLine(`echo {${key}}`, stateOf('3dof'), env), new RegExp(`--device-command: no placeholder \\{${key}\\}`), key);
    assert.throws(() => padCommandLine(`echo {pad} {${key}}`, 'off', env), new RegExp(`--pad-command: no placeholder \\{${key}\\}`), key);
    assert.throws(() => padCommandLine(`cat {${key}}`, null, env, '--pad-log-command'), new RegExp(`--pad-log-command: no placeholder \\{${key}\\}`), key);
    assert.throws(() => parse(['--plan', 'matrix', '--device', 'command', '--device-command', `echo {${key}}`]), /no placeholder/, key);
  }
  // The command line: both pad commands or neither, only with the command back end, and checked before anything runs.
  const base = ['--plan', 'matrix', '--device', 'command', '--device-command', simCommands.file];
  const o = parse([...base, '--pad-command', simCommands.pad, '--pad-log-command', simCommands.padLog, '--pads-in-session', 'full', '--pad-options', 'realname,hz=125', '--pads-live']);
  assert.deepEqual([o['pad-command'], o['pad-log-command'], o['pads-in-session'], o['pad-options'], o['pads-live']], [simCommands.pad, simCommands.padLog, 'full', 'realname,hz=125', true]);
  assert.deepEqual([parse([])['pads-in-session'], parse([])['pad-options'], parse([])['pads-live'], parse([])['pad-command']], ['axes', '', false, null]);
  for (const bad of [[...base, '--pad-command', simCommands.pad], [...base, '--pad-log-command', simCommands.padLog],
    ['--plan', 'matrix', '--pad-command', simCommands.pad, '--pad-log-command', simCommands.padLog],
    [...base, '--pad-command', 'echo {pad} {state}', '--pad-log-command', simCommands.padLog], [...base, '--pad-command', simCommands.pad, '--pad-log-command', 'cat {pad}'],
    [...base, '--pads-in-session', 'loop'], [...base, '--pad-options', 'sys;reboot'], [...base, '--pad-options', 'turbo'], [...base, '--pad-options', 'hz=99999'],
    ['--plan', 'matrix', '--device', 'sim-file', '--device-command', simCommands.file], ['--plan', 'matrix', '--device', 'sim']])
    assert.throws(() => parse(bad), bad.slice(4).join(' '));
  // --pad-options is held to what the pad player takes, so that a line it would refuse is refused before anything
  // runs: its four options, no empty item, hz from 1 to 1000, and a mode line of at most 127 bytes for every pad.
  const options = text => parse(['--plan', 'matrix', '--pad-options', text])['pad-options'];
  for (const good of ['', 'sys', 'click', 'realname', 'hz=1', 'hz=250', 'hz=1000', 'hz=0125', 'sys,click,realname,hz=125', 'sys,sys']) assert.equal(options(good), good);
  for (const bad of ['hz=0', 'hz=0000', 'hz=1001', 'hz=5000', 'hz=9999', 'hz=10000', 'hz=', 'hz=1.5', 'hz=-1', 'sys,', ',sys', ',', 'sys,,click', 'sys click', 'sys;reboot', 'turbo', 'SYS', 'sys\n'])
    assert.throws(() => options(bad), /--pad-options is a list of sys, click, realname, hz=<n> with n from 1 to 1000/, JSON.stringify(bad));
  // The longest device name is 13 bytes, so with ":full:" or ":axes:" the options have 108 of the 127.
  assert.equal(padModeBytes, 127);
  assert.equal(Math.max(...Object.values(pads).map(p => p.device.length)), 13);
  const fits = `${'sys,'.repeat(26)}hz=1`, over = `${'sys,'.repeat(26)}click`;
  assert.deepEqual([fits.length, over.length], [108, 109]);
  assert.equal(options(fits), fits);
  for (const token of Object.keys(pads)) for (const timeline of ['full', 'axes']) assert.ok(padMode(stateOf(`3dof+${token}`), timeline, {'pad-options': fits}).length <= 127, token);
  assert.equal(padMode(stateOf('3dof+dualsenseusb'), 'full', {'pad-options': fits}).length, 127);
  assert.throws(() => options(over), /--pad-options makes a pad mode of 128 bytes; the pad player takes a line of 127/);
  assert.throws(() => options(Array(40).fill('sys').join(',')), /makes a pad mode of 178 bytes/);
  // The two names for the documented lines: the mode command of that source and both pad commands.
  for (const [name, mode] of [['sim-file', simCommands.file], ['sim-property', simCommands.property]]) {
    const named = parse(['--plan', 'matrix', '--device', name]);
    assert.deepEqual([named.device, named['device-command'], named['pad-command'], named['pad-log-command']], ['command', mode, simCommands.pad, simCommands.padLog]);
  }
});

// Every tool the trainer's own lines run on the headset is named by its full path: the lab's adb shell has sh,
// toolbox and toybox on its PATH and no chmod, mv, cat, ps, ls, tar or setprop name.
test('device commands: every program the trainer runs on the headset is named by its full path', () => {
  const env = {serial: 'PACIFICRAM'};
  const device = line => { const args = adbArguments(line), at = args.indexOf('shell'); assert.ok(at > 0, line); return args.slice(at + 1).join(' '); };
  const programs = text => text.split('&&').map(part => part.trim().split(/\s+/)[0]);
  const lines = [commandLine(simCommands.file, stateOf('6dof+sense+xrpad'), env), commandLine(simCommands.property, stateOf('6dof+sense+xrpad'), env),
    padCommandLine(simCommands.pad, 'steam-usb:full:sys,hz=125', env), padCommandLine(simCommands.pad, 'off', env), padCommandLine(simCommands.padLog, null, env, '--pad-log-command')];
  const seen = new Set();
  for (const line of lines) for (const program of programs(device(line))) {
    seen.add(program);
    // echo is the shell's own; everything else is a path.
    assert.ok(program === 'echo' || /^\/system\/bin\/(toybox|toolbox)$/.test(program), `${program} in ${line}`);
  }
  assert.deepEqual([...seen].sort(), ['/system/bin/toolbox', '/system/bin/toybox', 'echo']);
  // And the applet each one names is one that binary has: setprop in toolbox; chmod, mv and cat in toybox.
  for (const line of lines) for (const [, binary, applet] of device(line).matchAll(/\/system\/bin\/(toybox|toolbox) (\w+)/g))
    assert.ok(binary === 'toolbox' ? applet === 'setprop' : ['chmod', 'mv', 'cat'].includes(applet), `${binary} ${applet}`);
  // The trainer's own adb calls (process list, profile pull) in the source: no bare tool name after shell or exec-out.
  const source = fs.readFileSync(new URL('train.mjs', import.meta.url), 'utf8');
  const calls = [...source.matchAll(/'(?:shell|exec-out)', '([^']+)'/g)].map(m => m[1]);
  assert.ok(calls.length >= 3);
  for (const program of calls) assert.equal(program, '/system/bin/toybox');
});

test('device commands: the pad command leaves the pad player\'s mode file, and the log command reads its log', () => {
  const guest = fs.mkdtempSync(path.join(os.tmpdir(), 'pacific-guest-'));
  try {
    for (const pad of ['off', ...Object.keys(pads).map(token => padMode(stateOf(`3dof+${token}`), 'full')), 'xbox-bt:axes', 'ds4-bt:full:sys,click,realname,hz=125', 'off']) {
      const args = adbArguments(padCommandLine(simCommands.pad, pad, {serial: 'PACIFICRAM'}));
      // One argument after "shell", with nothing left for the device's shell to expand.
      assert.equal(args.length, 4, pad);
      assert.deepEqual(args.slice(0, 3), ['-s', 'PACIFICRAM', 'shell']);
      assert.ok(!/[$"'`\\]/.test(args[3]), pad);
      // The device's half on this host, with the host's chmod and mv for toybox's and a scratch directory for the guest's:
      // the line and a newline, mode 644, no .new file left, also when the file is already there.
      const here = args[3].replaceAll('/system/bin/toybox ', '').replaceAll('/data/local/tmp/apptest', guest);
      assert.ok(!here.includes('/system/bin') && !here.includes('/data/'), here);
      execFileSync('sh', ['-c', here]);
      assert.deepEqual(fs.readdirSync(guest), ['pad-mode'], pad);
      assert.equal(fs.readFileSync(path.join(guest, 'pad-mode'), 'utf8'), `${pad}\n`, pad);
      assert.equal(fs.statSync(path.join(guest, 'pad-mode')).mode & 0o777, 0o644, pad);
      // What the pad player takes: one line of at most 127 bytes in its own characters.
      assert.match(pad, /^[a-z0-9:,.= -]{1,127}$/);
    }
    fs.writeFileSync(path.join(guest, 'pad-log'), '0 - - mode settle=0 line=off\n');
    const read = adbArguments(padCommandLine(simCommands.padLog, null, {serial: 'PACIFICRAM'}, '--pad-log-command'));
    assert.deepEqual(read, ['-s', 'PACIFICRAM', 'shell', '/system/bin/toybox', 'cat', '/data/local/tmp/apptest/pad-log']);
    assert.equal(execFileSync('cat', [read.at(-1).replace('/data/local/tmp/apptest', guest)], {encoding: 'utf8'}), '0 - - mode settle=0 line=off\n');
  } finally {
    fs.rmSync(guest, {recursive: true});
  }
});

test('windows: frames for the old states, 12 s for a Sense, 22 s for a pad on the page, 8 s for a pad in a session', () => {
  const m = matrixOf(manifest, parse(['--plan', 'matrix']));
  assert.deepEqual([m.senseWindowMs, m.senseFrames, m.padWindowMs, m.axesWindowMs, m.padOffMs, m.senseProfile], [12000, 60, 22000, 8000, 500, 'oculus-touch']);
  for (const key of ['senseWindowMs', 'senseFrames', 'padWindowMs', 'axesWindowMs']) assert.equal(manifest.matrix[key], windowDefaults[key], key);
  // The eight states of before are what they were: 600 frames, no bound in time, nothing for a pad.
  for (const name of manifest.matrix.states)
    assert.deepEqual(windowOf(stateOf(name), 'session', m), {phase: 'session', clock: 'xr', ms: 0, frames: 600, minFrames: 600, timeline: null, pad: null}, name);
  assert.equal(windowOf(stateOf('6dof'), 'session', {...m, frames: 60}).frames, 60);
  assert.deepEqual(windowOf(stateOf('6dof+xrpad'), 'session', m).frames, 600);
  assert.deepEqual(windowOf(stateOf('6dof+sense'), 'session', m), {phase: 'session', clock: 'xr', ms: 12000, frames: 0, minFrames: 60, timeline: null, pad: null});
  assert.deepEqual(windowOf(stateOf('3dof+hands+sense'), 'session', m).ms, 12000);
  for (const [token, p] of Object.entries(pads)) {
    // On the page before the session the pad plays its whole timeline and the clock is the page's.
    assert.deepEqual(windowOf(stateOf(`3dof+${token}`), 'inline', m), {phase: 'inline', clock: 'raf', ms: 22000, frames: 0, minFrames: 0, timeline: 'full', pad: `${p.device}:full`});
    // Inside a session it plays the timeline that presses nothing, until the browser keeps pads live there.
    assert.deepEqual(windowOf(stateOf(`6dof+${token}`), 'session', m), {phase: 'session', clock: 'xr', ms: 8000, frames: 0, minFrames: 1, timeline: 'axes', pad: `${p.device}:axes`});
  }
  assert.deepEqual(windowOf(stateOf('6dof+xbox'), 'session', m, {'pads-in-session': 'full', 'pad-options': 'sys'}),
    {phase: 'session', clock: 'xr', ms: 22000, frames: 0, minFrames: 1, timeline: 'full', pad: 'xbox-bt:full:sys'});
  // A Sense and a pad together: the longer bound, and the Sense's frames.
  assert.deepEqual(windowOf(stateOf('6dof+hands+sense+xbox'), 'session', m), {phase: 'session', clock: 'xr', ms: 12000, frames: 0, minFrames: 60, timeline: 'axes', pad: 'xbox-bt:axes'});
  assert.equal(windowOf(stateOf('6dof+sense+xbox'), 'session', m, {'pads-in-session': 'full'}).ms, 22000);
  // No pad, hands, held controllers or runtime gamepad on a page without a session.
  for (const bad of ['3dof', '6dof', '3dof+sense', '3dof+hands+ds4', '6dof+controllers+xbox', '6dof+sense+xbox', '3dof+ds4+xrpad', '6dof+xrpad'])
    assert.throws(() => windowOf(stateOf(bad), 'inline', m), /cannot run on the page before the session/, bad);
});

// A log as input/padsim/README.md describes it: "<ms> <slot> <device> <event> <fields>", "- -" where a line belongs to no pad.
const padLogText = (mode, id, plugs = ['connect', 'disconnect', 'connect'], more = []) => [`0 - - mode settle=200 line=${mode}`,
  ...plugs.map((event, i) => `${[0, 17000, 19000][i] ?? 21000 + i} 0 ${mode.split(':')[0]} ${event}${event === 'connect' ? ` id=${id} bus=5 version=0x0000 name=Pad (sim)` : ''}`),
  `1000 0 ${mode.split(':')[0]} mark gesture`, `8000 0 ${mode.split(':')[0]} press east`, ...more].join('\n') + '\n';

test('the pad player\'s log: the mode it read, refusals, connects and disconnects in order, what the kernel sent back', () => {
  const log = padLogOf(padLogText('dualsense-bt:full', '054c:0ce6', undefined, ['300 0 dualsense-bt start flags=0', '9000 0 dualsense-bt output id=0x31 size=78 via=output known=1 crc=ok hex=31', '9500 0 dualsense-bt get-report id=0x05 type=feature reply=41']));
  assert.deepEqual(log, {lines: 9, mode: 'dualsense-bt:full', bad: [], plugs: ['connect', 'disconnect', 'connect'], id: '054c:0ce6', outputs: 1, errors: [], full: false});
  // The player truncates its log at every mode, so what counts is what follows the last mode line.
  const two = padLogOf('0 0 ds4-bt connect id=054c:05c4 bus=5\n5 0 ds4-bt disconnect\n0 - - mode settle=0 line=off\n');
  assert.deepEqual([two.mode, two.plugs, two.id], ['off', [], null]);
  assert.deepEqual(padLogOf('12 - - bad-mode reason=device\n').bad, ['device']);
  assert.deepEqual([padLogOf('').lines, padLogOf('').mode, padLogOf(null).plugs, padLogOf('cat: No such file or directory').lines], [0, null, [], 0]);
  // A second pad of a mode line with two is not the state's pad; the mode keeps its spaces.
  const pair = padLogOf('0 - - mode settle=200 line=xbox-bt:full ds4-bt:hold\n0 0 xbox-bt connect id=045e:0b13 bus=5\n0 1 ds4-bt connect id=054c:05c4 bus=5\n40 1 ds4-bt error write=-5\n90 - - log-full\n');
  assert.deepEqual([pair.mode, pair.plugs, pair.id, pair.errors, pair.full], ['xbox-bt:full ds4-bt:hold', ['connect'], '045e:0b13', ['write=-5'], true]);
});

// What the observer reports for a window (pages/xr-status.js), for a pad that did everything its `full` timeline does.
const padWindow = (token, more = {}) => {
  const p = pads[token];
  return {frames: 0, views: 0, controllers: 0, hands: 0, joints: 0, headMoved: 0, headY: null, ms: 22004, clock: 'raf', ticks: 1318,
    pads: {armed: true, seen: [{index: 0, id: `Pad (sim) (${p.mapping ? 'STANDARD GAMEPAD ' : ''}Vendor: ${p.vendor} Product: ${p.product})`, vendor: p.vendor, product: p.product,
      mapping: p.mapping, buttons: p.buttons[0], axes: p.axes, present: 1100, advanced: 800}],
      events: {gamepadconnected: 2, gamepaddisconnected: 1, at: []},
      changed: [{index: 0, axes: [0, 1, 2, 3, ...(p.extraAxes ?? [])], pressed: [...Array(16).keys(), ...(p.extra ?? [])], between: [6, 7]}],
      touches: {api: null, samples: 0, max: 0}, pointer: {moves: 0, distance: 0}, sensors: {api: null, samples: 0},
      haptics: {actuator: false, effects: [], calls: 0, complete: 0, preempted: 0, rejected: 0, other: 0}, inSession: null, keys: {}},
    sources: {length: 0, changes: []}, models: [{kind: 'pad', index: 0, drawn: true, from: 'own', key: p.family}], ...more};
};
const edit = (seen, change) => { const copy = structuredClone(seen); change(copy); return copy; };
const M = {...windowDefaults};

test('what a pad state on the page has to show: the device, its layout, what moved, the events, a model, the player\'s log', () => {
  for (const [token, p] of Object.entries(pads)) {
    const state = stateOf(`3dof+${token}`), win = windowOf(state, 'inline', M), log = padLogText(win.pad, `${p.vendor}:${p.product}`);
    const v = verdict(state, win, padWindow(token), {log, models: 'page'});
    assert.deepEqual(v.why, [], token);
    // What this stack is known to lack today is in the record by name, not in the verdict.
    assert.deepEqual(v.gaps, ['no-vibrator', 'no-touch-api', 'no-sensor-api'], token);
    assert.deepEqual(v.recorded.padLog, {lines: 6, mode: win.pad, plugs: ['connect', 'disconnect', 'connect'], id: `${p.vendor}:${p.product}`, outputs: 0}, token);
    // And what the page read of the pad: its id, its layout in numbers, and what moved.
    assert.deepEqual({...v.recorded.pad, id: ''}, {id: '', mapping: p.mapping, buttons: p.buttons[0], axes: p.axes, moved: [0, 1, 2, 3, ...(p.extraAxes ?? [])],
      pressed: [...Array(16).keys(), ...(p.extra ?? [])], between: [6, 7]}, token);
    assert.match(v.recorded.pad.id, new RegExp(`Vendor: ${p.vendor} Product: ${p.product}`));
    // No XR frame is needed: there is no session. What is needed is the observer's own frame loop.
    assert.match(verdict(state, win, padWindow(token, {clock: 'none', ticks: 0}), {log, models: 'page'}).why[0], /no page frames: the observer counted 0 ticks on the clock none/);
    assert.match(verdict(state, win, padWindow(token, {clock: 'xr', ticks: 900, frames: 900}), {log}).why[0], /no page frames: .* on the clock xr/);
  }
  const state = stateOf('3dof+dualsense'), win = windowOf(state, 'inline', M), good = padWindow('dualsense'), log = padLogText('dualsense-bt:full', '054c:0ce6');
  const why = (change, x = {}) => verdict(state, win, edit(good, change), {log, models: 'page', ...x}).why;
  assert.deepEqual(why(() => {}), []);
  // The page's side.
  assert.deepEqual(why(s => { s.pads.armed = false; }), ['the observer was not armed for the Gamepad API']);
  assert.deepEqual(why(s => { s.pads.seen = []; s.pads.changed = []; }), ['no pad 054c:0ce6 seen']);
  assert.deepEqual(why(s => { s.pads.seen[0].product = '0df2'; }), ['no pad 054c:0ce6 seen (seen: 054c:0df2)']);
  assert.deepEqual(why(s => { s.pads.seen.push({...s.pads.seen[0], index: 1}); }), ['2 pads 054c:0ce6 seen, not one']);
  assert.deepEqual(why(s => { s.pads.seen[0].mapping = ''; }), ['pad 054c:0ce6: mapping "", not "standard"']);
  assert.deepEqual(why(s => { s.pads.seen[0].buttons = 18; s.pads.seen[0].axes = 6; }), ['pad 054c:0ce6: 18 buttons, not 17', 'pad 054c:0ce6: 6 axes, not 4']);
  assert.deepEqual(why(s => { s.pads.changed[0].axes = [0, 1]; }), ['pad 054c:0ce6: axes 2, 3 did not move']);
  assert.deepEqual(why(s => { s.pads.changed[0].pressed = s.pads.changed[0].pressed.filter(i => i !== 9 && i !== 13); }), ['pad 054c:0ce6: buttons 9, 13 were not seen pressed']);
  assert.deepEqual(why(s => { s.pads.changed[0].between = [6]; }), ['pad 054c:0ce6: buttons 7 were not seen between 0 and 1']);
  assert.deepEqual(why(s => { s.pads.changed = []; }).length, 3);
  assert.deepEqual(why(s => { s.pads.events.gamepadconnected = 1; s.pads.events.gamepaddisconnected = 0; }), ['1 gamepadconnected and 0 gamepaddisconnected events, not two and one']);
  assert.deepEqual(why(s => { s.pads.events.gamepaddisconnected = 2; }), ['2 gamepadconnected and 2 gamepaddisconnected events, not two and one']);
  assert.deepEqual(why(s => { s.models[0].drawn = false; }), ['the page drew no dualsense model for the pad']);
  assert.deepEqual(why(s => { s.models[0].key = 'unknown'; }), ['the page drew no dualsense model for the pad']);
  assert.deepEqual(why(s => { s.models = []; }), ['the page drew no dualsense model for the pad']);
  // A page that does not say what it drew (the PlayCanvas pages) is not asked for a model.
  assert.deepEqual(why(s => { s.models = []; }, {models: undefined}), []);
  // The device's side: the log of this mode, nothing refused, plugged in, out and in again, with the ids asked for.
  assert.deepEqual(why(() => {}, {log: padLogText('off', '054c:0ce6', [])}), ['the pad player\'s log is for the mode off, not dualsense-bt:full', 'the pad player\'s log has no connect, not connect, disconnect, connect']);
  assert.deepEqual(why(() => {}, {log: ''}), ['the pad player\'s log is for the mode none, not dualsense-bt:full', 'the pad player\'s log has no connect, not connect, disconnect, connect']);
  assert.deepEqual(why(() => {}, {log: padLogText('dualsense-bt:full', '054c:0ce6', ['connect', 'disconnect'])}), ['the pad player\'s log has connect, disconnect, not connect, disconnect, connect']);
  assert.deepEqual(why(() => {}, {log: padLogText('dualsense-bt:full', '054c:0df2')}), ['the pad player connected 054c:0df2, not 054c:0ce6']);
  assert.deepEqual(why(() => {}, {log: `${log}30 - - bad-mode reason=pool\n`}), ['the pad player refused the mode: pool']);
  assert.deepEqual(why(() => {}, {log: `${log}30 0 dualsense-bt error write=-32\n`}), ['the pad player could not write: write=-32']);
  // A back end with no log (the page-script stand-ins) is judged by the page alone, and the record says there was none.
  assert.deepEqual([why(() => {}, {log: null}), verdict(state, win, good, {log: null, models: 'page'}).recorded.padLog], [[], null]);
  // An Xbox Series pad over Bluetooth has an eighteenth button, and a pad asked to press its system button a seventeenth press.
  const xbox = stateOf('3dof+xbox'), xw = windowOf(xbox, 'inline', M), xlog = padLogText('xbox-bt:full', '045e:0b13');
  assert.deepEqual(verdict(xbox, xw, edit(padWindow('xbox'), s => { s.pads.changed[0].pressed.pop(); }), {log: xlog}).why, ['pad 045e:0b13: buttons 17 were not seen pressed']);
  assert.deepEqual(verdict(xbox, xw, edit(padWindow('xbox'), s => { s.pads.seen[0].buttons = 17; }), {log: xlog}).why, ['pad 045e:0b13: 17 buttons, not 18']);
  for (const count of [16, 17]) assert.deepEqual(verdict(stateOf('3dof+xboxone'), windowOf(stateOf('3dof+xboxone'), 'inline', M), edit(padWindow('xboxone'), s => { s.pads.seen[0].buttons = count; }), {}).why, []);
  assert.deepEqual(verdict(stateOf('3dof+xboxone'), windowOf(stateOf('3dof+xboxone'), 'inline', M), edit(padWindow('xboxone'), s => { s.pads.seen[0].buttons = 18; }), {}).why, ['pad 045e:02fd: 18 buttons, not 16 or 17']);
  const sys = windowOf(state, 'inline', M, {'pad-options': 'realname,sys'});
  assert.deepEqual(verdict(state, sys, good, {}).why, ['pad 054c:0ce6: buttons 16 were not seen pressed']);
  assert.deepEqual(verdict(state, sys, edit(good, s => { s.pads.changed[0].pressed.push(16); }), {}).why, []);
  // The Steam Controller's layout is a prediction: what differs from it is written down and not held against the state,
  // while the pad itself, its events, its model and the player's log are demanded as for any pad.
  const steam = stateOf('3dof+steam'), sw = windowOf(steam, 'inline', M), slog = padLogText('steam-usb:full', '28de:1302');
  const odd = verdict(steam, sw, edit(padWindow('steam'), s => { s.pads.seen[0].mapping = 'standard'; s.pads.seen[0].axes = 8; s.pads.changed[0] = {index: 0, axes: [0, 1, 2, 3], pressed: [...Array(17).keys()], between: [6, 7]}; }), {log: slog, models: 'page'});
  assert.deepEqual(odd.why, []);
  assert.deepEqual(odd.recorded.notAsPredicted, ['mapping "standard", not ""', '8 axes, not 10', 'axes 4, 5, 6, 7, 8 did not move', 'buttons 17, 18 were not seen pressed']);
  assert.equal(verdict(steam, sw, padWindow('steam'), {log: slog, models: 'page'}).recorded.notAsPredicted, undefined);
  assert.deepEqual(verdict(steam, sw, edit(padWindow('steam'), s => { s.pads.seen = []; s.pads.changed = []; }), {log: slog}).why, ['no pad 28de:1302 seen']);
  assert.deepEqual(verdict(steam, sw, edit(padWindow('steam'), s => { s.pads.events.gamepadconnected = 1; s.models = []; }), {log: slog, models: 'page'}).why,
    ['1 gamepadconnected and 1 gamepaddisconnected events, not two and one', 'the page drew no steam model for the pad']);
  // A gap that a later build closes leaves the list: a vibrator, a touch attribute, a motion attribute.
  const closed = verdict(state, win, edit(good, s => { s.pads.haptics.actuator = true; s.pads.touches.api = 'touchEvents'; s.pads.sensors.api = 'motion'; }), {log});
  assert.deepEqual([closed.why, closed.gaps], [[], []]);
  // The DualShock 4's touchpad is a mouse to Android: the pointer movement is in the record.
  assert.deepEqual(verdict(stateOf('3dof+ds4'), windowOf(stateOf('3dof+ds4'), 'inline', M), edit(padWindow('ds4'), s => { s.pads.pointer = {moves: 40, distance: 812.5}; }), {}).recorded.pointer, {moves: 40, distance: 812.5});
});

// The same for a window inside a session: frames as XR frames, a head that moved or did not, and the sources.
const sessionWindow = (more = {}) => ({frames: 860, views: 2, controllers: 0, hands: 0, joints: 0, headMoved: 0.31, headY: 1.6, ms: 12003, clock: 'xr', ticks: 860,
  pads: {armed: false, seen: [], events: {gamepadconnected: 0, gamepaddisconnected: 0, at: []}, changed: [], touches: {api: null, samples: 0, max: 0}, pointer: {moves: 0, distance: 0},
    sensors: {api: null, samples: 0}, haptics: {actuator: false, effects: [], calls: 0, complete: 0, preempted: 0, rejected: 0, other: 0}, inSession: null, keys: {}},
  sources: {length: 0, changes: []}, models: [], ...more});
const senseSource = (handedness, more = {}) => ({handedness, targetRayMode: 'tracked-pointer', profiles: ['oculus-touch', 'generic-trigger-squeeze-thumbstick'], hand: false,
  mapping: 'xr-standard', buttons: 6, axes: 4, changed: {axes: [2, 3], pressed: [0, 1, 4, 5], between: [0]}, hapticActuators: 0,
  pose: {gripMoved: 0.3, emulatedPosition: false, angularVelocityMax: null}, ...more});
const senseWindow = (hands = ['left', 'right'], more = {}) => sessionWindow({controllers: hands.length, sources: {...Object.fromEntries(hands.map((h, i) => [i, senseSource(h)])), length: hands.length, changes: []},
  models: hands.map((h, index) => ({kind: 'source', index, drawn: true, from: 'own', key: 'oculus-touch'})), ...more});

test('what a pad state inside a session has to show: the state as before, and what the Gamepad API did there, written down', () => {
  const state = stateOf('6dof+xbox'), win = windowOf(state, 'session', M), log = padLogText('xbox-bt:axes', '045e:0b13', ['connect', 'disconnect']);
  const seen = (inSession, keys = {}, more = {}) => sessionWindow({ms: 8002, pads: {...padWindow('xbox').pads, inSession, keys, ...more}});
  // The browser at the pin is not expected to give a page a live pad in a session: stale or absent is a known gap.
  const stale = verdict(state, win, seen('stale'), {log, session: true});
  assert.deepEqual([stale.why, stale.gaps, stale.recorded.inSession, stale.recorded.keys], [[], ['no-vibrator', 'no-touch-api', 'no-sensor-api', 'stale-in-session'], 'stale', {}]);
  assert.deepEqual(verdict(state, win, seen('absent', {}, {seen: [], changed: []}), {log, session: true}).gaps.at(-1), 'absent-in-session');
  // No value at all: the observer had no XR frame while it was armed and did not look. Its own name, since that
  // is not a pad the browser withheld; with --pads-live it fails as anything but live does.
  assert.deepEqual(verdict(state, win, seen(null), {log, session: true}).gaps.at(-1), 'not-observed-in-session');
  assert.deepEqual(verdict(state, win, seen(undefined), {log, session: true}).gaps.at(-1), 'not-observed-in-session');
  assert.deepEqual(verdict(state, win, seen(null), {log, session: true, live: true}).why[0], 'the Gamepad API was not sampled in the session, not live');
  // Pad input that arrived as keys is the hazard the session-safe timeline is there to avoid: in the record.
  assert.deepEqual(verdict(state, win, seen('stale', {GoBack: 1, Enter: 2}), {log, session: true}).recorded.keys, {GoBack: 1, Enter: 2});
  const live = verdict(state, win, seen('live'), {log, session: true});
  assert.deepEqual([live.why, live.gaps.includes('stale-in-session'), live.recorded.inSession], [[], false, 'live']);
  // The state itself is held as any state is: its head, its sources, XR frames, and a session that is still there.
  assert.deepEqual(verdict(state, win, {...seen('stale'), headMoved: 0}, {log, session: true}).why, ['head moved 0 m, 6dof is at least 0.05 m']);
  assert.deepEqual(verdict(state, win, {...seen('stale'), controllers: 1}, {log, session: true}).why, ['1 controller seen']);
  assert.deepEqual(verdict(state, win, {...seen('stale'), frames: 0}, {log, session: true}).why, ['drew 0 XR frames in 8 s, not 1 or more']);
  assert.deepEqual(verdict(state, win, seen('stale'), {log, session: false}).why, ['the immersive session ended during the window']);
  assert.deepEqual(verdict(state, win, edit(seen('stale'), s => { s.pads.armed = false; }), {log, session: true}).why, ['the observer was not armed for the Gamepad API']);
  // The timeline that presses nothing connects once and disconnects once.
  assert.deepEqual(verdict(state, win, seen('stale'), {log: padLogText('xbox-bt:axes', '045e:0b13'), session: true}).why, ['the pad player\'s log has connect, disconnect, connect, not connect, disconnect']);
  // With a browser that is to keep pads live in a session (--pads-live) all of it is demanded: live, no keys, the pad, what the timeline moves.
  const strict = (s, x = {}) => verdict(state, win, s, {log, session: true, live: true, ...x}).why;
  assert.deepEqual(strict(seen('live')), []);
  assert.deepEqual(strict(seen('stale')), ['the Gamepad API was stale in the session, not live']);
  assert.deepEqual(strict(seen('live', {GoBack: 1})), ['pad input arrived as keys: GoBack']);
  assert.deepEqual(strict(seen('live', {}, {seen: [], changed: []})), ['no pad 045e:0b13 seen in the session']);
  assert.deepEqual(strict(seen('live', {}, {changed: [{index: 0, axes: [2], pressed: [], between: [6]}]})), ['pad 045e:0b13: axes 3 did not move', 'pad 045e:0b13: buttons 7 were not seen between 0 and 1']);
  // The right stick and the triggers only: the axes timeline presses no button, so none is asked for.
  assert.deepEqual(strict(seen('live', {}, {changed: [{index: 0, axes: [2, 3], pressed: [], between: [6, 7]}]})), []);
  // The Steam Controller's layout stays a prediction there too: written down, not demanded.
  const steam = stateOf('6dof+steam'), sw = windowOf(steam, 'session', M), spads = {...padWindow('steam').pads, inSession: 'live', changed: [{index: 0, axes: [2], pressed: [], between: []}]};
  const sv = verdict(steam, sw, sessionWindow({ms: 8001, pads: spads}), {log: padLogText('steam-usb:axes', '28de:1302', ['connect', 'disconnect']), session: true, live: true});
  assert.deepEqual([sv.why, sv.recorded.notAsPredicted], [[], ['axes 3 did not move', 'buttons 6, 7 were not seen between 0 and 1']]);
  const whole = windowOf(state, 'session', M, {'pads-in-session': 'full'}), wholeLog = padLogText('xbox-bt:full', '045e:0b13');
  assert.deepEqual(verdict(state, whole, {...seen('live', {}, {changed: [{index: 0, axes: [2, 3], pressed: [], between: [6, 7]}]}), ms: 22003}, {log: wholeLog, session: true, live: true}).why,
    ['pad 045e:0b13: axes 0, 1 did not move', `pad 045e:0b13: buttons ${[...Array(16).keys(), 17].join(', ')} were not seen pressed`]);
});

test('what a Sense state has to show: a source per held controller with the Touch profile, every control used, a grip that moved, a model', () => {
  const state = stateOf('6dof+sense'), win = windowOf(state, 'session', M), good = senseWindow();
  const why = (change, x = {}) => verdict(state, win, edit(good, change), {models: 'page', session: true, ...x}).why;
  const v = verdict(state, win, good, {models: 'page', session: true});
  assert.deepEqual([v.why, v.gaps, v.recorded.sense.map(s => s.handedness)], [[], ['no-pose-velocity', 'no-source-haptics'], ['left', 'right']]);
  // The number of sources: two in 6DoF, the right one in 3DoF, as for any held controller.
  assert.deepEqual(why(s => { delete s.sources[1]; s.sources.length = 1; s.controllers = 1; }), ['1 controller seen, the state has 2', 'no right input source with the profile oculus-touch (seen: left oculus-touch)']);
  assert.deepEqual(why(s => { s.sources[0].profiles = ['oculus-go', 'generic-trigger-touchpad']; }), ['no left input source with the profile oculus-touch (seen: left oculus-go, right oculus-touch)']);
  assert.deepEqual(why(s => { s.sources = {length: 0, changes: []}; s.controllers = 0; s.models = []; }),
    ['no controller seen', 'no left input source with the profile oculus-touch (seen: none)', 'no right input source with the profile oculus-touch (seen: none)']);
  const one = stateOf('3dof+sense'), right = senseWindow(['right'], {headMoved: 0});
  assert.deepEqual(verdict(one, windowOf(one, 'session', M), right, {models: 'page', session: true}).why, []);
  assert.deepEqual(verdict(one, windowOf(one, 'session', M), senseWindow(['left'], {headMoved: 0}), {session: true}).why, ['no right input source with the profile oculus-touch (seen: left oculus-touch)']);
  assert.deepEqual(verdict(one, windowOf(one, 'session', M), senseWindow(['left', 'right'], {headMoved: 0}), {session: true}).why, ['2 controllers seen, the state has 1']);
  // Each control of the script: trigger, squeeze, the two face buttons, the thumbstick.
  assert.deepEqual(why(s => { s.sources[0].changed.pressed = [0, 1, 4]; }), ['left: upper face button (button 5) was not seen pressed']);
  assert.deepEqual(why(s => { s.sources[1].changed.pressed = [4, 5]; }), ['right: trigger (button 0) was not seen pressed', 'right: squeeze (button 1) was not seen pressed']);
  assert.deepEqual(why(s => { s.sources[1].changed.pressed = [0, 1, 5]; }), ['right: lower face button (button 4) was not seen pressed']);
  assert.deepEqual(why(s => { s.sources[0].changed.axes = [2]; }), ['left: the thumbstick (axes 3) did not move']);
  assert.deepEqual(why(s => { s.sources[0].changed.axes = [0, 1]; }), ['left: the thumbstick (axes 2, 3) did not move']);
  // The scripted Touch presses one face button of each hand and never the other: a Touch pair left in place of the
  // Sense pair fails here, although its profile is the same.
  assert.equal(why(s => { for (const i of [0, 1]) s.sources[i].changed.pressed = [0, 1, 4]; }).length, 2);
  // The grip: more than 0.02 m, in 6DoF and in 3DoF: the script waves the controller about its place whatever the head does.
  assert.deepEqual(why(s => { s.sources[1].pose.gripMoved = 0.004; }), ['right: the grip moved 0.004 m, not more than 0.02 m']);
  assert.deepEqual(why(s => { s.sources[1].pose.gripMoved = 0.02; }), ['right: the grip moved 0.02 m, not more than 0.02 m']);
  assert.deepEqual(why(s => { s.sources[1].pose.gripMoved = 0.021; }), []);
  assert.deepEqual(verdict(one, windowOf(one, 'session', M), edit(right, s => { s.sources[0].pose.gripMoved = 0; }), {session: true}).why, ['right: the grip moved 0 m, not more than 0.02 m']);
  // A page that asks for no grip pose (a sample that draws only the ray) cannot show it: a named gap, not a failure.
  const noGrip = verdict(state, win, edit(good, s => { for (const i of [0, 1]) s.sources[i].pose.gripMoved = null; }), {session: true});
  assert.deepEqual([noGrip.why, noGrip.gaps], [[], ['no-grip-pose', 'no-pose-velocity', 'no-source-haptics']]);
  // A model: drawn, where the page says what it drew; its profile fetched, where the page takes models from a registry; else not asked.
  assert.deepEqual(why(s => { s.models[0].drawn = false; s.models[1].kind = 'pad'; }), ['left: the page drew no model for the source', 'right: the page drew no model for the source']);
  assert.deepEqual(why(s => { s.models = [{kind: 'source', index: 0, drawn: true, from: 'own', key: 'generic-trigger-squeeze-thumbstick'}]; }), []);
  const fetched = [{drawn: null, from: 'registry', key: 'oculus-touch', files: ['profile.json', 'left.glb', 'right.glb'], inWindow: 0}];
  assert.deepEqual(why(s => { s.models = fetched; }, {models: 'registry'}), []);
  assert.deepEqual(why(s => { s.models = [{...fetched[0], key: 'oculus-go'}]; }, {models: 'registry'}), ['left: the page fetched no profile of the source from its registry', 'right: the page fetched no profile of the source from its registry']);
  assert.deepEqual(why(s => { s.models = []; }, {models: undefined}), []);
  // Frames: at least 60 in the 12 s, and a session that outlived the window.
  assert.deepEqual(why(s => { s.frames = 59; }), ['drew 59 XR frames in 12 s, not 60 or more']);
  assert.deepEqual(why(() => {}, {session: false}), ['the immersive session ended during the window']);
  // A source object that was replaced during the window leaves two entries for a hand: the one that shows more is judged.
  assert.deepEqual(why(s => { s.sources[2] = senseSource('left', {changed: {axes: [], pressed: [], between: []}}); s.sources.length = 3; }), []);
  // A browser that reports the Sense under a profile of its own: the manifest names the first profile to look for.
  const sony = edit(good, s => { for (const i of [0, 1]) s.sources[i].profiles = ['sony-psvr2-sense', 'generic-trigger-squeeze-thumbstick']; s.models.forEach(model => { model.key = 'sony-psvr2-sense'; }); });
  assert.equal(verdict(state, win, sony, {models: 'page', session: true}).why.length, 2);
  assert.deepEqual(verdict(state, win, sony, {models: 'page', session: true, m: {senseProfile: 'sony-psvr2-sense'}}).why, []);
  // What a later build may add is named while it is missing: pose velocity, a haptic actuator on the source.
  const more = verdict(state, win, edit(good, s => { for (const i of [0, 1]) { s.sources[i].pose.angularVelocityMax = 0.61; s.sources[i].hapticActuators = 1; } }), {session: true});
  assert.deepEqual(more.gaps, []);
  // With hands and a game pad as well: one verdict over all three.
  const all = stateOf('6dof+hands+sense+xbox'), allWin = windowOf(all, 'session', M);
  const both = senseWindow(['left', 'right'], {hands: 2, joints: 50, pads: {...padWindow('xbox').pads, inSession: 'stale'}});
  for (const i of [0, 1]) both.sources[i].hand = true;
  const together = verdict(all, allWin, both, {log: padLogText('xbox-bt:axes', '045e:0b13', ['connect', 'disconnect']), models: 'page', session: true});
  assert.deepEqual([together.why, together.gaps], [[], ['no-vibrator', 'no-touch-api', 'no-sensor-api', 'stale-in-session', 'no-pose-velocity', 'no-source-haptics']]);
  assert.match(verdict(all, allWin, {...both, joints: 0}, {session: true, log: null}).why[0], /read 0 joint poses/);
});

test('controllers that come and go: a Sense pair put in, taken out and put in again shows as inputsourceschange each time', () => {
  const sense = stateOf('6dof+sense'), plain = stateOf('6dof'), touch = ['oculus-touch', 'generic-trigger-squeeze-thumbstick'];
  const win = s => windowOf(s, 'session', M), plainSeen = sessionWindow({frames: 600});
  const v = (state, seen, x) => verdict(state, win(state), seen, {session: true, ...x});
  const added = [{tick: 3, added: [touch, touch], removed: []}], removed = [{tick: 2, added: [], removed: [touch, touch]}];
  // In: two sources added since the switch. Out: two removed. In again: two added.
  assert.deepEqual(v(sense, senseWindow(), {before: plain, changes: added}).why, []);
  assert.deepEqual(v(sense, senseWindow(), {before: plain, changes: added}).recorded.sourceChanges, {events: 1, added: 2, removed: 0});
  assert.deepEqual(v(plain, plainSeen, {before: sense, changes: removed}).why, []);
  assert.deepEqual(v(sense, senseWindow(), {before: plain, changes: []}).why, ['the switch added 0 input sources by inputsourceschange, not 2']);
  assert.deepEqual(v(sense, senseWindow(), {before: plain, changes: [{tick: 1, added: [touch], removed: []}]}).why, ['the switch added 1 input sources by inputsourceschange, not 2']);
  assert.deepEqual(v(plain, plainSeen, {before: sense, changes: []}).why, ['the switch removed 0 input sources by inputsourceschange, not 2']);
  assert.deepEqual(v(plain, plainSeen, {before: sense, changes: added}).why, ['the switch removed 0 input sources by inputsourceschange, not 2']);
  // One at a time counts, and so do two events. The sources are counted whatever profiles the event carried: the
  // browser may hold the profile list of the source before for a frame, and the window checks the profiles that stayed.
  assert.deepEqual(v(sense, senseWindow(), {before: plain, changes: [{tick: 1, added: [touch], removed: []}, {tick: 9, added: [touch], removed: []}]}).why, []);
  assert.deepEqual(v(sense, senseWindow(), {before: plain, changes: [{tick: 1, added: [['oculus-go', 'generic-trigger-touchpad'], []], removed: []}]}).why, []);
  assert.deepEqual(v(sense, senseWindow(), {before: plain, changes: [{tick: 1, added: [], removed: [touch, touch]}]}).why, ['the switch added 0 input sources by inputsourceschange, not 2']);
  // 3DoF: the one Sense.
  const one = stateOf('3dof+sense'), still = stateOf('3dof'), rightOnly = senseWindow(['right'], {headMoved: 0});
  assert.deepEqual(v(one, rightOnly, {before: still, changes: [{tick: 1, added: [touch], removed: []}]}).why, []);
  assert.deepEqual(v(still, sessionWindow({frames: 600, headMoved: 0}), {before: one, changes: []}).why, ['the switch removed 0 input sources by inputsourceschange, not 1']);
  // Nothing is asked where the comparison says nothing: the first state of a session, a state after one that did not
  // count (before is then not given), a head that changed as well, a Touch pair for a Sense pair (the runtime sends
  // no event for that), and states with hands, whose sources change in the same events.
  assert.deepEqual(v(sense, senseWindow(), {changes: []}).why, []);
  assert.deepEqual(v(sense, senseWindow(), {before: still, changes: []}).why, []);
  assert.deepEqual(v(sense, senseWindow(), {before: stateOf('6dof+controllers'), changes: []}).why, []);
  const hands = stateOf('6dof+hands+sense'), bare = stateOf('6dof+hands'), handed = senseWindow(['left', 'right'], {hands: 2, joints: 50});
  assert.deepEqual(v(hands, handed, {before: bare, changes: []}).why, []);
  // A pad beside it changes nothing about the comparison.
  assert.deepEqual(v(stateOf('6dof+xbox'), sessionWindow({ms: 8001, pads: {...padWindow('xbox').pads, inSession: 'stale'}}), {before: sense, changes: [], log: null}).why, ['the switch removed 0 input sources by inputsourceschange, not 2']);
  // A gamepad in the runtime's gamepad role is no input source in the browser as it is: named as a gap, and no longer once a source for it appears.
  const xr = stateOf('6dof+xrpad');
  assert.deepEqual([v(xr, plainSeen, {}).why, v(xr, plainSeen, {}).gaps], [[], ['no-gamepad-source']]);
  const third = sessionWindow({frames: 600, sources: {0: {handedness: 'none', targetRayMode: 'gaze', profiles: ['generic-gamepad'], hand: false, mapping: '', buttons: 12, axes: 4, changed: {axes: [], pressed: [], between: []}, hapticActuators: 0, pose: {gripMoved: null}}, length: 1, changes: []}});
  assert.deepEqual(v(xr, third, {}).gaps, []);
  // The observer counts that source among the controllers; the state still shows, and the gap is gone.
  const counted = {...third, controllers: 1};
  assert.deepEqual([v(xr, counted, {}).why, v(xr, counted, {}).gaps], [[], []]);
  // A held controller in its place is neither the state nor the source: the state does not show, and the gap stays.
  const heldOnly = sessionWindow({frames: 600, controllers: 1, sources: {0: senseSource('right'), length: 1, changes: []}});
  assert.deepEqual([v(xr, heldOnly, {}).why, v(xr, heldOnly, {}).gaps], [['1 controller seen'], ['no-gamepad-source']]);
});

// A page and a device for stateWindow: a clock that only pause() moves, an observer that answers from a script,
// and a list of everything that was asked of either, in order.
function rig({windows, cannot = null, log = null, frames = () => 0, session = true, failAt = null} = {}) {
  let t = 0, armed = false;
  const calls = [], queue = [...windows];
  const io = {now: () => t,
    pause: async ms => { calls.push(`pause ${ms}`); t += ms; },
    evaluate: async expression => {
      if (failAt && expression.includes(failAt)) throw Error(`page gone at ${failAt}`);
      if (expression === '__pacificXR.window()') { calls.push('window'); const next = queue.length > 1 ? queue.shift() : queue[0]; return typeof next === 'function' ? next(t, armed) : next; }
      if (expression === '__pacificXR.window(false).frames') return frames(t);
      if (expression === '__pacificXR.pads(true)') { calls.push('arm'); return armed = true; }
      if (expression === 'void __pacificXR.pads(false)') { calls.push('disarm'); armed = false; return; }
      if (expression === '!!__pacificXR.status.session') return session;
      if (expression.includes('__pacificInput.stats.select')) return 7;
      throw Error(`unexpected expression ${expression}`);
    }};
  const control = {name: 'test', cannot: async () => cannot, apply: async state => { calls.push(`apply ${state.name}`); return 'ok'; },
    pad: async line => { calls.push(`pad ${line}`); return `set ${line}`; }, padLog: async () => { calls.push('log'); if (log instanceof Error) throw log; return log; }};
  return {io, control, calls, clock: () => t};
}
const O = parse(['--plan', 'matrix']);

test('a pad window on the page: no XR frame, bounded by time, and in the order that puts the whole timeline inside it', async () => {
  const state = stateOf('3dof+dualsense'), log = padLogText('dualsense-bt:full', '054c:0ce6');
  const r = rig({windows: [sessionWindow({frames: 0, clock: 'none', ticks: 0}), padWindow('dualsense')], log});
  const step = await stateWindow(state, 'inline', {control: r.control, io: r.io, m: M, o: O, models: 'page'});
  // Off, a wait for the pad of the state before to be gone, arm, restart the window, then the mode (time 0 of the
  // timeline), the whole bound, the window, the log before the next mode truncates it, off, disarm.
  assert.deepEqual(r.calls, ['apply 3dof+dualsense', 'pad off', 'pause 500', 'arm', 'window', 'pad dualsense-bt:full', 'pause 22000', 'window', 'log', 'pad off', 'disarm']);
  assert.deepEqual([step.counted, step.reason, step.phase, step.frames, step.ticks, step.seconds], [true, undefined, 'inline', 0, 1318, 22]);
  assert.deepEqual(step.window, {ms: 22000, clock: 'raf'});
  assert.deepEqual(step.wanted, {head: '3dof', hands: false, controllers: 0, pad: 'dualsense-bt:full'});
  // The record carries the mode, that the observer was armed, the log and the gaps.
  assert.deepEqual([step.pad.mode, step.pad.armed, step.pad.said, step.pad.log, step.command], ['dualsense-bt:full', true, 'set dualsense-bt:full', log.trimEnd(), 'ok']);
  assert.deepEqual(step.gaps, ['no-vibrator', 'no-touch-api', 'no-sensor-api']);
  // A page whose observer never ran its own frame loop does not count, whatever the pad player logged.
  const none = rig({windows: [padWindow('dualsense', {clock: 'none', ticks: 0})], log});
  const failed = await stateWindow(state, 'inline', {control: none.control, io: none.io, m: M, o: O});
  assert.deepEqual([failed.counted, /^no page frames/.test(failed.reason)], [false, true]);
  // A log that cannot be read is no log: the state does not count, and the record says why there is none.
  const unread = rig({windows: [padWindow('dualsense')], log: Error('cat: /data/local/tmp/apptest/pad-log: No such file or directory')});
  const blind = await stateWindow(state, 'inline', {control: unread.control, io: unread.io, m: M, o: O});
  assert.deepEqual([blind.counted, blind.pad.logError], [false, 'cat: /data/local/tmp/apptest/pad-log: No such file or directory']);
  assert.match(blind.reason, /the pad player's log is for the mode none/);
  // A back end that cannot ask for the state: nothing is switched, written or armed, and the reason is recorded.
  const cant = rig({windows: [padWindow('dualsense')], cannot: 'no --pad-command'});
  const skipped = await stateWindow(state, 'inline', {control: cant.control, io: cant.io, m: M, o: O});
  assert.deepEqual([cant.calls, skipped.counted, skipped.reason, cant.clock()], [[], false, 'not run: no --pad-command', 0]);
  // Whatever ends a window early, the pad is switched off and the observer disarmed.
  const broken = rig({windows: [padWindow('dualsense')], log, failAt: '__pacificXR.window()'});
  await assert.rejects(stateWindow(state, 'inline', {control: broken.control, io: broken.io, m: M, o: O}), /page gone/);
  assert.deepEqual(broken.calls, ['apply 3dof+dualsense', 'pad off', 'pause 500', 'arm', 'pad off', 'disarm']);
  // The run's options go into the mode, and the system button it then presses is asked for.
  const sys = rig({windows: [padWindow('dualsense')], log: padLogText('dualsense-bt:full:sys', '054c:0ce6')});
  const pressed = await stateWindow(state, 'inline', {control: sys.control, io: sys.io, m: M, o: {...O, 'pad-options': 'sys'}});
  assert.ok(sys.calls.includes('pad dualsense-bt:full:sys'));
  assert.deepEqual([pressed.counted, pressed.reason], [false, 'pad 054c:0ce6: buttons 16 were not seen pressed']);
});

test('windows inside a session: settle first, then frames for the old states and time for a Sense or a pad', async () => {
  // A state of before: the settle loop, then frames, read every 400 ms until there are 600. No pad command, no arming.
  const old = stateOf('6dof+controllers'), there = sessionWindow({controllers: 2, frames: 610});
  const a = rig({windows: [sessionWindow(), there], frames: t => Math.floor((t - 700) * 0.072)});
  const first = await stateWindow(old, 'session', {control: a.control, io: a.io, m: M, o: O});
  assert.deepEqual(a.calls.slice(0, 5), ['apply 6dof+controllers', 'window', 'pause 700', 'window', 'window']);
  assert.ok(a.calls.slice(5, -1).every(c => c === 'pause 400') && a.calls.at(-1) === 'window');
  assert.ok(!a.calls.some(c => /^pad|arm|log/.test(c)));
  // 600 frames at 72 a second are 8.33 s: the window closed at the first look after that.
  assert.deepEqual([first.counted, first.frames, first.seconds, first.window, first.selects], [true, 610, 8.4, {frames: 600}, 0]);
  // Too slow: the frame timeout ends the window and the state does not count.
  const slow = rig({windows: [sessionWindow(), sessionWindow({controllers: 2, frames: 200})], frames: () => 200});
  const late = await stateWindow(old, 'session', {control: slow.control, io: slow.io, m: M, o: {...O, 'state-timeout': 20}});
  assert.deepEqual([late.counted, late.reason, late.seconds], [false, 'drew 200 of 600 frames in 20 s', 20]);
  // A state the device does not enter costs the settle time and nothing more, and says what was seen instead.
  const never = rig({windows: [sessionWindow()]});
  const out = await stateWindow(old, 'session', {control: never.control, io: never.io, m: M, o: O, note: async () => ' (a note)'});
  assert.deepEqual([out.counted, out.reason, never.clock()], [false, 'not entered within 5 s: no controller seen (a note)', 5600]);
  // A Sense state: settled like any state, then 12 s whatever the frame rate, and no look at the frame count meanwhile.
  const sense = stateOf('6dof+sense'), touch = ['oculus-touch', 'generic-trigger-squeeze-thumbstick'];
  const b = rig({windows: [sessionWindow({sources: {length: 0, changes: [{tick: 1, added: [touch, touch], removed: []}]}}), senseWindow(), senseWindow(), senseWindow()]});
  const timed = await stateWindow(sense, 'session', {control: b.control, io: b.io, m: M, o: O, models: 'page', before: stateOf('6dof')});
  assert.deepEqual(b.calls, ['apply 6dof+sense', 'window', 'pause 700', 'window', 'window', 'pause 12000', 'window']);
  assert.deepEqual([timed.counted, timed.reason, timed.seconds, timed.window], [true, undefined, 12, {ms: 12000, clock: 'xr', minFrames: 60}]);
  assert.deepEqual(timed.wanted, {head: '6dof', hands: false, controllers: 2, held: 'sense'});
  // The sources that arrived while the state settled are the ones the comparison with the state before needs.
  assert.deepEqual(timed.recorded.sourceChanges, {events: 1, added: 2, removed: 0});
  const c = rig({windows: [sessionWindow(), senseWindow(), senseWindow(), senseWindow()]});
  const silent = await stateWindow(sense, 'session', {control: c.control, io: c.io, m: M, o: O, before: stateOf('6dof')});
  assert.deepEqual([silent.counted, silent.reason], [false, 'the switch added 0 input sources by inputsourceschange, not 2']);
  // A slow build that draws 30 frames in the 12 s: the time is not stretched, and the state does not count.
  const d = rig({windows: [senseWindow(), senseWindow(), senseWindow(['left', 'right'], {frames: 30})]});
  assert.equal((await stateWindow(sense, 'session', {control: d.control, io: d.io, m: M, o: O})).reason, 'drew 30 XR frames in 12 s, not 60 or more');
  // A pad in a session: settled first, then the same order as on the page around 8 s of the timeline that presses nothing.
  const pad = stateOf('6dof+xbox'), stale = sessionWindow({ms: 8001, pads: {...padWindow('xbox').pads, inSession: 'stale'}});
  const e = rig({windows: [sessionWindow(), stale], log: padLogText('xbox-bt:axes', '045e:0b13', ['connect', 'disconnect'])});
  const inside = await stateWindow(pad, 'session', {control: e.control, io: e.io, m: M, o: O});
  assert.deepEqual(e.calls, ['apply 6dof+xbox', 'window', 'pause 700', 'window', 'pad off', 'pause 500', 'arm', 'window', 'pad xbox-bt:axes', 'pause 8000', 'window', 'log', 'pad off', 'disarm']);
  assert.deepEqual([inside.counted, inside.gaps.at(-1), inside.recorded.inSession, inside.window], [true, 'stale-in-session', 'stale', {ms: 8000, clock: 'xr'}]);
  // --pads-in-session full plays the whole timeline for 22 s; --pads-live holds the browser to a live pad.
  const f = rig({windows: [sessionWindow(), stale], log: padLogText('xbox-bt:full', '045e:0b13')});
  const whole = await stateWindow(pad, 'session', {control: f.control, io: f.io, m: M, o: {...O, 'pads-in-session': 'full', 'pads-live': true}});
  assert.ok(f.calls.includes('pad xbox-bt:full') && f.calls.includes('pause 22000'));
  assert.deepEqual([whole.counted, whole.reason.split(';')[0]], [false, 'the Gamepad API was stale in the session, not live']);
  // The session ended under the window (a pad button that Android made into Back does that).
  const g = rig({windows: [sessionWindow(), stale], log: padLogText('xbox-bt:axes', '045e:0b13', ['connect', 'disconnect']), session: false});
  assert.equal((await stateWindow(pad, 'session', {control: g.control, io: g.io, m: M, o: O})).reason, 'the immersive session ended during the window');
});

test('device control with pads: the command back end writes and reads through its templates and asks the player once whether it is there', async () => {
  const o = parse(['--plan', 'matrix', '--device', 'sim-file', '--device-settle-ms', '5']), env = {serial: 'PACIFICRAM', package: 'org.chromium.chrome'};
  const ran = [], files = {};
  // A host that does what the device would: the pad command leaves the mode, and a pad player answers in its log.
  // Its run trims what a command printed and keeps the asked length of it, as the trainer's own does.
  // Its clock is moved by pause alone.
  let clock = 0;
  const host = player => ({now: () => clock, pause: async ms => { ran.push(ms); clock += ms; }, evaluate: async () => true, run: (line, keep) => {
    ran.push(line);
    const mode = /echo (\S+) > \/data\/local\/tmp\/apptest\/pad-mode\.new/.exec(line)?.[1];
    if (mode && player) files.log = `0 - - mode settle=0 line=${mode}\n`;
    if (line.endsWith('/pad-log')) { if (files.log === undefined) throw Error('Command failed: adb\ncat: /data/local/tmp/apptest/pad-log: No such file or directory'); return files.log.trim().slice(0, keep); }
    return '';
  }});
  const control = deviceControls.command(o, env);
  assert.deepEqual([control.name, control.template, control.padTemplate, control.padLogTemplate, control.standIn], ['command', simCommands.file, simCommands.pad, simCommands.padLog, undefined]);
  assert.match(control.trains, /pad\s+player \(input\/padsim\)/);
  // With a player: the probe writes off, reads the log and finds the player's line for off.
  const off = padCommandLine(simCommands.pad, 'off', env), read = padCommandLine(simCommands.padLog, null, env, '--pad-log-command');
  assert.equal(await control.probe(host(true)), null);
  assert.deepEqual(ran, [off, read]);
  assert.equal(await control.cannot(stateOf('3dof+ds4')), null);
  // A player that is still removing the pads of a run before shows the line a little later: the probe reads the
  // log again every 200 ms for up to 3 s, as a pad state's own off does, and does not take the delay for absence.
  const busy = deviceControls.command(o, env), late = {now: 0, reads: 0};
  assert.equal(await busy.probe({now: () => late.now, pause: async ms => { late.now += ms; },
    run: line => !line.endsWith('/pad-log') ? '' : ++late.reads > 5 ? '0 - - mode settle=200 line=off' : '0 - - mode settle=0 line=ds4-bt:full xbox-bt:full\n3 0 ds4-bt stop'}), null);
  assert.deepEqual([late.reads, late.now, await busy.cannot(stateOf('3dof+ds4'))], [6, 1000, null]);
  ran.length = 0;
  await control.pad('ds4-bt:full', host(true));
  assert.equal(await control.padLog(host(true)), '0 - - mode settle=0 line=ds4-bt:full\n'.trim());
  assert.deepEqual(ran, [padCommandLine(simCommands.pad, 'ds4-bt:full', env), padCommandLine(simCommands.padLog, null, env, '--pad-log-command')]);
  // Off is not done when it is written: the player removes its pads first and then starts its log again with the
  // line for off. The trainer reads the log until that line is there, so no pad of the state before is left
  // when the observer is armed for the next one; it gives up after 3 s and says so.
  const slow = (answersAfter, t = {now: 0, reads: 0}) => ({io: {now: () => t.now, pause: async ms => { t.now += ms; }, run: (line, keep, timeout) => {
    if (!line.endsWith('/pad-log')) return '';
    assert.equal(timeout, 5000);
    if (answersAfter === null) throw Error('cat: no such file');
    return ++t.reads > answersAfter ? '0 - - mode settle=200 line=off' : '0 - - mode settle=0 line=ds4-bt:full\n17000 0 ds4-bt disconnect';
  }}, t});
  const third = slow(2);
  assert.equal(await control.pad('off', third.io), '');
  assert.deepEqual([third.t.reads, third.t.now], [3, 400]);
  const never = slow(Infinity);
  assert.equal(await control.pad('off', never.io), '(the pad player\'s log did not show the mode off within 3 s)');
  assert.deepEqual([never.t.reads, never.t.now], [15, 3000]);
  assert.match(await control.pad('off', slow(null).io), /did not show the mode off/);
  const other = slow(0);
  await control.pad('xbox-bt:axes', other.io);
  assert.equal(other.t.reads, 0);
  await assert.rejects(control.pad('ds4-bt full', host(true)), /\{pad\} is off or/);
  // The state's mode value goes through the same line as before, with the Sense's 16 in it.
  ran.length = 0;
  await control.apply(stateOf('6dof+sense+xbox'), host(true));
  assert.deepEqual([adbArguments(ran[0])[3].split(' ').slice(0, 2).join(' '), ran[1]], ['echo 19', 5]);
  // Without a player: a log that is not there, or one that nobody wrote the mode into. Every pad state is then not run, with the reason; other states are.
  delete files.log;
  const absent = deviceControls.command(o, env);
  ran.length = 0; clock = 0;
  assert.match(await absent.probe(host(false)), /^the pad player did not answer: Command failed: adb cat: .*No such file or directory/);
  // It gave the player the 3 s: one write, then a read every 200 ms.
  assert.deepEqual([ran[0], ran.filter(x => x === read).length, ran.filter(x => x === 200).length, clock], [off, 15, 15, 3000]);
  assert.match(await absent.cannot(stateOf('3dof+ds4')), /^the pad player did not answer/);
  assert.equal(await absent.cannot(stateOf('6dof+sense')), null);
  files.log = '0 0 ds4-bt connect id=054c:05c4\n';
  assert.equal(await absent.probe(host(false)), 'the pad player did not answer: its log has no line for the mode off (1 lines)');
  files.log = '';
  assert.equal(await absent.probe(host(false)), 'the pad player did not answer: its log has no line');
  // A pad command that cannot be run at all is the same answer, at once.
  const broken = deviceControls.command(o, env);
  assert.equal(await broken.probe({pause: async () => {}, run: () => { throw Error('Command failed: adb\nadb: device offline'); }}), 'the pad player did not answer: Command failed: adb adb: device offline');
  // A command that cannot ask for a state says so, and the state is recorded as not run: no {held}, no {xrpad}, no pad command.
  const bare = deviceControls.command(parse(['--plan', 'matrix', '--device', 'command', '--device-command', simFile]), env);
  assert.match(await bare.cannot(stateOf('6dof+sense')), /no \{held\} term/);
  assert.match(await bare.cannot(stateOf('6dof+xrpad')), /no \{xrpad\} term/);
  assert.match(await bare.cannot(stateOf('3dof+xbox')), /no --pad-command: a game pad state needs the pad player on the headset/);
  assert.equal(await bare.cannot(stateOf('6dof+hands+controllers')), null);
  assert.equal(await bare.probe(host(false)), null);
});

test('device control with pads: the page-script back end uses stand-ins, one mode line for a Sense and a pad, and says what that is worth', async () => {
  const said = [], io = {evaluate: async x => { said.push(x); return /^!!/.test(x) ? loaded : 'set'; }, pause: async () => {}, run: () => { throw Error('no host command under page-script'); }};
  let loaded = true;
  const script = deviceControls['page-script'](parse([]), {});
  assert.equal(script.standIn, 'pages/fixtures/virtual-pads.js');
  assert.match(script.trains, /page-script stand-in too .*no gamepad provider, no mapping and no kernel driver/);
  const mode = line => `globalThis.__pacificPads ? __pacificPads.mode(${JSON.stringify(line)}) : null`;
  // A Sense state: the scripted Go controllers stand aside and the stand-in pair takes their place; one of them in 3DoF.
  await script.apply(stateOf('6dof+sense'), io);
  assert.deepEqual(said, ['void Object.assign(__pacificInput.config, {"controllers":0,"hands":false,"head":"6dof"})', mode('sense')]);
  said.length = 0;
  await script.pad('xbox-bt:axes', io);
  await script.pad('off', io);
  assert.deepEqual(said, [mode('sense xbox-bt:axes'), mode('sense')]);
  said.length = 0;
  await script.apply(stateOf('3dof+hands+sense'), io);
  await script.apply(stateOf('3dof+controllers'), io);
  await script.apply(stateOf('3dof'), io);
  assert.deepEqual(said, ['void Object.assign(__pacificInput.config, {"controllers":0,"hands":true,"head":"3dof"})', mode('sense:full:one'),
    'void Object.assign(__pacificInput.config, {"controllers":1,"hands":false,"head":"3dof"})', mode('off'),
    'void Object.assign(__pacificInput.config, {"controllers":0,"hands":false,"head":"3dof"})']);
  await assert.rejects(script.pad('xbox-bt axes', io), /\{pad\} is off or/);
  // No log and no probe: there is no pad player. No stand-in for the runtime's gamepad. And nothing without the stand-ins loaded.
  assert.deepEqual([await script.padLog(io), await script.probe(io)], [null, null]);
  assert.match(await script.cannot(stateOf('6dof+xrpad'), io), /no stand-in for a gamepad in the runtime's gamepad role/);
  assert.deepEqual([await script.cannot(stateOf('6dof+sense'), io), await script.cannot(stateOf('3dof+ds4'), io), await script.cannot(stateOf('6dof'), io)], [null, null, null]);
  loaded = false;
  assert.match(await script.cannot(stateOf('3dof+ds4'), io), /virtual-pads\.js are not loaded/);
  assert.equal(await script.cannot(stateOf('6dof+hands'), io), null);
  // The stand-in file exists, takes every device name the trainer writes, and marks its ids as page script.
  const fixture = fs.readFileSync(new URL(script.standIn, import.meta.url), 'utf8');
  for (const p of Object.values(pads)) assert.ok(fixture.includes(`'${p.device}'`), p.device);
  assert.ok(fixture.includes("' (page script)'") && fixture.includes('sense: [\'left\', \'right\']'));
});

test('external apps: a state step runs a window of the matrix inside the app\'s session, with the observer injected', async () => {
  // The scripts of a page load, in the order they run. The observer is after the scripted input, the stand-ins and the app's probe, so it sees what the page sees.
  const order = pageScripts({iwer: 'IWER', config: 'CONFIG', shim: 'SHIM', standIn: 'STANDIN', probe: 'PROBE', observer: 'OBSERVER', injected: 'DIAG'});
  assert.deepEqual(order.split('\n'), ['IWER', 'CONFIG', 'SHIM', 'STANDIN', 'PROBE', 'OBSERVER', 'DIAG']);
  assert.deepEqual(pageScripts({shim: 'SHIM', probe: undefined, injected: 'DIAG'}).split('\n').filter(Boolean), ['SHIM', 'DIAG']);
  // main() gives an external app the observer, and our own pages of the plain plans load it themselves.
  const source = fs.readFileSync(new URL('train.mjs', import.meta.url), 'utf8');
  assert.match(source, /pageScripts\(\{iwer, config, shim, probe: w\.probe, injected, \.\.\.\(w\.external \? \{standIn, observer\} : \{\}\)\}\)/);
  assert.match(source, /pageScripts\(\{iwer, config, shim, standIn, observer, injected\}\)/);
  // A step with its own bound: 6 s of a Sense pair inside whatever the app is doing. Same switch, settle, window and verdict as in the matrix.
  const a = rig({windows: [senseWindow(), senseWindow(), senseWindow(['left', 'right'], {frames: 400})]});
  const step = await stateWindow(stateOf('6dof+sense'), 'session', {control: a.control, io: a.io, m: M, o: parse(['--external', 'app.json']), window: {ms: 6000}});
  assert.deepEqual(a.calls, ['apply 6dof+sense', 'window', 'pause 700', 'window', 'window', 'pause 6000', 'window']);
  assert.deepEqual([step.counted, step.window, step.frames, step.seconds], [true, {ms: 6000, clock: 'xr', minFrames: 60}, 400, 6]);
  // A step bounded by frames, and a plain state given a time.
  const b = rig({windows: [sessionWindow(), sessionWindow({frames: 300})], frames: t => Math.floor(t * 0.03)});
  const framed = await stateWindow(stateOf('6dof'), 'session', {control: b.control, io: b.io, m: M, o: O, window: {frames: 300}});
  assert.deepEqual([framed.counted, framed.window], [true, {frames: 300}]);
  const c = rig({windows: [sessionWindow(), sessionWindow({frames: 59})]});
  const short = await stateWindow(stateOf('6dof'), 'session', {control: c.control, io: c.io, m: M, o: O, window: {ms: 3000}});
  assert.deepEqual([short.counted, short.reason, short.window], [false, 'drew 59 XR frames in 3 s, not 60 or more', {ms: 3000, clock: 'xr', minFrames: 60}]);
  // A step with a pad pulls the pad player's log, as in the matrix.
  const d = rig({windows: [sessionWindow(), sessionWindow({ms: 8001, pads: {...padWindow('ds4').pads, inSession: 'absent', seen: [], changed: []}})], log: padLogText('ds4-bt:axes', '054c:05c4', ['connect', 'disconnect'])});
  const padded = await stateWindow(stateOf('6dof+ds4'), 'session', {control: d.control, io: d.io, m: M, o: O, window: {}});
  assert.deepEqual([padded.counted, padded.pad.log.split('\n')[0], padded.gaps.at(-1)], [true, '0 - - mode settle=200 line=ds4-bt:axes', 'absent-in-session']);
  // A state that is run more than once keeps a mark for each time.
  const marks = {};
  assert.deepEqual(['session', 'state 6dof+sense', 'state 6dof', 'state 6dof+sense', 'state 6dof+sense'].map((name, i) => markAs(marks, name, i)),
    ['session', 'state 6dof+sense', 'state 6dof', 'state 6dof+sense #2', 'state 6dof+sense #3']);
  assert.deepEqual(marks, {session: 0, 'state 6dof+sense': 1, 'state 6dof': 2, 'state 6dof+sense #2': 3, 'state 6dof+sense #3': 4});
  // A mark is there when the record has it, not when every object has a member of that name.
  assert.deepEqual(['constructor', 'toString', 'constructor'].map((name, i) => markAs(marks, name, i)), ['constructor', 'toString', 'constructor #2']);
  // The run: frames and the app's own check as before. With state steps every one of them has to count, and the
  // poses and the select of the page script are no longer asked for: under the command back end it feeds neither.
  // Without state steps the rule is the old one.
  const input = {frames: 900, poses: 0, select: 0};
  assert.equal(externalOk(input, true, [step, framed]), true);
  assert.equal(externalOk(input, true, [step, short]), false);
  assert.equal(externalOk(input, false, [step]), false);
  assert.equal(externalOk({...input, frames: 0}, true, [step]), false);
  assert.equal(externalOk({...input, poses: 900}, true, undefined), false);
  assert.equal(externalOk({...input, select: 3}, true, undefined), false);
  assert.equal(externalOk({frames: 900, poses: 900, select: 3}, true, undefined), true);
  assert.equal(externalOk({frames: 900, poses: 900, select: 3}, true, []), true);
  assert.equal(externalOk({frames: 900, poses: 900, select: 3}, undefined, []), false);
  // What the page script starts with: the description's input. With state steps under the command back end it adds
  // no source and hides none, since the input is then the device's; the description still has the last word.
  const command = deviceControls.command(parse(['--external', 'app.json', '--device', 'sim-file']), {}), script = deviceControls['page-script'](parse([]), {});
  const app = {steps: [{wait: 100}, {state: '6dof+sense'}], input: {aim: [0, 1.2, -1]}};
  assert.deepEqual(externalInput(app, command), {mode: 'add', controllers: 0, hands: false, head: '3dof', triggerEveryMs: 0, padEveryMs: 0, aim: [0, 1.2, -1]});
  assert.deepEqual(externalInput({...app, input: {mode: 'replace', controllers: 1}}, command).mode, 'replace');
  assert.deepEqual(externalInput(app, script), {aim: [0, 1.2, -1]});
  assert.deepEqual(externalInput({steps: [{wait: 100}], input: {aim: [0, 1.2, -1]}}, command), {aim: [0, 1.2, -1]});
  assert.equal(externalInput({steps: [{wait: 100}]}, command), null);
  assert.equal(externalInput({}, script), null);
  // The hand-tracking site permission of the load: for a page asked for hands in its address (also through
  // --query), an app whose scripted input has hands, and an app with a state step that has hands.
  const plainApp = {page: 'app/index.html?scene=2', steps: [{wait: 100}, {state: '6dof+sense'}, {state: '6dof'}]};
  assert.equal(handsWanted(plainApp), false);
  assert.equal(handsWanted({...plainApp, steps: [...plainApp.steps, {state: '6dof+hands+sense'}]}), true);
  assert.equal(handsWanted({...plainApp, steps: [{state: '3dof+hands'}]}), true);
  assert.equal(handsWanted({...plainApp, input: {hands: true}}), true);
  assert.equal(handsWanted({page: 'pages/three-radiance.html?api=webgl2&hands=1'}), true);
  assert.equal(handsWanted({page: 'pages/three-radiance.html?api=webgl2'}, 'hands=1'), true);
  assert.equal(handsWanted({page: 'pages/three-radiance.html?api=webgl2&nohands=1'}, 'x=hands=1'), false);
  assert.deepEqual(permissionsFor(handsWanted({...plainApp, steps: [{state: '6dof+hands'}]})), ['vr', 'handTracking']);
  // main() asks it for every load outside the matrix, and gives a state step the note a hands state of the matrix gets.
  assert.match(source, /record\.permissions = await grant\(call, base, handsWanted\(w, o\.query\)\);/);
  assert.equal(source.match(/note: handsNote\(record\)|const note = handsNote\(record\)/g).length, 2);
});
