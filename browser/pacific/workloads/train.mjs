// SPDX-License-Identifier: BSD-3-Clause
// Drive the staged workload pages on the headset's Chromium over DevTools,
// with the scripted controller, then flush and pull PGO profiles.
// Use only in the disposable RAM-boot lab: it grants the VR permission (and the
// hand-tracking permission, to a page load that is to have hands) to the
// loopback site and opens an ADB reverse port. Both are undone on exit.
//
//   node train.mjs --plan pgo --seconds 45 --dump --pull out/profraw
//   node train.mjs --only babylon-webgpu,playcanvas-webgl2 --seconds 120
//
//   node train.mjs --external ../private/app.workload.json --seconds 120
//   node train.mjs --only playcanvas-webgpu --inject diag/gpu-trace.js --report '__gpuTrace.report()'
//   node train.mjs --external ../private/app.workload.json --seconds 600 --budget
//   node train.mjs --external ../private/app.workload.json --query noMultiview
//
// The matrix plan (README.md, "The matrix plan") loads each page once, keeps
// one immersive session and steps the input state inside it, by frames drawn:
//
//   node train.mjs --plan matrix --dump --pull out/profraw
//   node train.mjs --plan matrix --only three-radiance-webgl2 --frames 300 --states 3dof+controllers,6dof+hands
//
// With the runtime's scripted devices (platform/pacific/monado/service/SIM.md), so that the head position,
// controllers and hands reach the page through the browser's own OpenXR input code:
//
//   node train.mjs --plan matrix --device command --device-settle-ms 500 --device-command \
//     'adb -s {serial} shell /system/bin/toolbox setprop debug.pacific.sim $(( {dof}/6 + 2*({controllers}>0) + 4*{hands} + 8*({controllers}==1) ))'
//
// or, on a guest where that property cannot be set, through the runtime's mode file (README.md says how to tell):
//
//   node train.mjs --plan matrix --device command --device-settle-ms 500 --device-command \
//     'adb -s {serial} shell "echo $(( {dof}/6 + 2*({controllers}>0) + 4*{hands} + 8*({controllers}==1) )) > /data/local/tmp/apptest/sim-mode.new && /system/bin/toybox chmod 644 /data/local/tmp/apptest/sim-mode.new && /system/bin/toybox mv -f /data/local/tmp/apptest/sim-mode.new /data/local/tmp/apptest/sim-mode"'
//
// The first line printed is the longest the whole command can take. Size any
// watchdog from it, or from --budget, which prints it and exits. --seconds is
// only the part after the immersive session starts; loading comes before it.
// SIGTERM, SIGINT or SIGHUP end the run early: the record is still written,
// the session ended and the ports and the permission undone, and the exit
// code is 2. Further signals are ignored while that happens. Exit code 4: the
// matrix plan found that a renderer or GPU process it had trained was gone
// before the profile dump, so the pulled profile lacks that process's counts.
//
// Environment: ANDROID_SERIAL (default PACIFICRAM), PACIFIC_PACKAGE
// (default org.chromium.chrome), PACIFIC_SITE_PORT (default 37920).
// Start Chromium first with the lab launcher and the flags in README.md.
// Desktop dry run, no headset and no adb: PACIFIC_DEVTOOLS=http://127.0.0.1:9222
// with PACIFIC_IWER=/path/to/iwer.min.js for an emulated XR runtime.
import fs from 'node:fs';
import path from 'node:path';
import {execFileSync} from 'node:child_process';
import {setTimeout as wait} from 'node:timers/promises';
import {serve} from './serve.mjs';

const here = path.dirname(new URL(import.meta.url).pathname);
export function parse(argv) {
  const o = {plan: 'pgo', seconds: 45, only: null, dump: false, budget: false, pull: null, external: null, inject: null, report: null, query: null,
    'inject-config': null, manifest: path.join(here, 'workloads.json'),
    // Matrix plan only. frames and states default to the manifest's.
    frames: null, states: null, device: 'page-script', 'device-command': null, 'device-settle-ms': 0, 'state-timeout': 120, strict: false, input: null};
  for (let i = 0; i < argv.length; i++) {
    const a = argv[i];
    if (a === '--dump') o.dump = true;
    else if (a === '--budget') o.budget = true;
    else if (a === '--strict') o.strict = true;
    else if (['--plan', '--seconds', '--only', '--pull', '--manifest', '--external', '--inject', '--inject-config', '--report', '--query',
      '--frames', '--states', '--device', '--device-command', '--device-settle-ms', '--state-timeout', '--input'].includes(a) && i + 1 < argv.length) o[a.slice(2)] = argv[++i];
    else throw Error(`unknown argument ${a}`);
  }
  o.seconds = Number(o.seconds);
  if (!(o.seconds >= 5 && o.seconds <= 900)) throw Error('--seconds must be 5..900');
  if (o.frames !== null && !((o.frames = Number(o.frames)) >= 30 && o.frames <= 36000 && Number.isInteger(o.frames))) throw Error('--frames must be a whole number, 30..36000');
  if (o.states) o.states = o.states.split(',').map(stateOf).map(s => s.name);
  // Settings for xr-input.js on top of the device control's own, for example {"handsNeedFeature": false}.
  if (o.input && (o.input = JSON.parse(o.input), typeof o.input !== 'object' || Array.isArray(o.input))) throw Error('--input is a JSON object');
  if (!deviceControls[o.device]) throw Error(`--device must be one of ${Object.keys(deviceControls).join(', ')}`);
  if ((o.device === 'command') !== !!o['device-command']) throw Error('--device command and --device-command go together');
  if (o['device-command']) commandLine(o['device-command'], stateOf('3dof'), {});
  for (const key of ['device-settle-ms', 'state-timeout']) if (!((o[key] = Number(o[key])) >= 0 && o[key] <= 600000)) throw Error(`--${key} must be a number`);
  if (o['state-timeout'] < 5) throw Error('--state-timeout is in seconds, 5 or more');
  if (o.only) o.only = o.only.split(',');
  if (o['inject-config']) JSON.parse(o['inject-config']);
  if (o['inject-config'] && !o.inject) throw Error('--inject-config needs --inject');
  if (o.query && /^[?&#]|\s/.test(o.query)) throw Error('--query is the bare text, without ? or &');
  return o;
}

// An app kept outside this repository: see README.md, "External apps".
export function external(file) {
  const w = JSON.parse(fs.readFileSync(file, 'utf8'));
  for (const key of ['id', 'page', 'api', 'formats']) if (!w[key]) throw Error(`${file}: missing ${key}`);
  if (!w.enter?.click && !w.enter?.expression) throw Error(`${file}: enter needs click or expression`);
  for (const r of w.routes ?? []) {
    // "https://*" is a last entry that fails every other https host, so an online headset reaches nothing.
    const rest = r.pattern === 'https://*' && r.fail !== undefined;
    if (!rest && !/^https?:\/\/[^*]+\*$|^https?:\/\/\*\.[^*]+\/\*$/.test(r.pattern)) throw Error(`${file}: route pattern ${r.pattern}`);
    if ([r.dir, r.status, r.fail].filter(v => v !== undefined).length !== 1) throw Error(`${file}: route ${r.pattern} needs one of dir, status, fail`);
  }
  for (const step of w.steps ?? [])
    if (Object.keys(step).filter(k => ['wait', 'config', 'press', 'eval', 'until'].includes(k)).length !== 1) throw Error(`${file}: a step needs one of wait, config, press, eval, until`);
  if (w.probe && w.probeFile) throw Error(`${file}: probe and probeFile are alternatives`);
  const probe = w.probeFile ? fs.readFileSync(path.resolve(path.dirname(file), w.probeFile), 'utf8') : w.probe;
  return {...w, probe, external: true};
}

// Where an intercepted URL is answered from. Null when no route matches.
export function route(routes, url) {
  for (const r of routes ?? []) {
    const [head, tail] = r.pattern.split('*.');
    const prefix = tail === undefined ? r.pattern.slice(0, -1) : null;
    const u = new URL(url);
    if (prefix ? !url.startsWith(prefix) : !(url.startsWith(head) && (u.hostname + '/').endsWith('.' + tail.slice(0, -1)))) continue;
    if (r.dir === undefined) return r;
    const rest = decodeURIComponent((prefix ? url.slice(prefix.length) : u.pathname.slice(1)).split(/[?#]/)[0]);
    if (rest.split('/').includes('..')) return {status: 404};
    return {...r, file: path.posix.join(r.dir, rest)};
  }
  return null;
}

// ----- the matrix plan: input states, device control, what counts -----

// An input state by name: '3dof' or '6dof', then '+hands' and '+controllers' in any order.
// 3DoF states have one controller, as the Oculus Go has; 6DoF states have two. Both back ends follow
// that: xr-input.js makes one or two, and the runtime's scripted devices present the right controller
// alone when the command adds 8 for {controllers} = 1 (the documented --device-command does). mismatch()
// holds a state to that number, so a state name means the same under either back end.
export function stateOf(name) {
  const [head, ...rest] = String(name).split('+');
  if (!['3dof', '6dof'].includes(head) || rest.some(r => !['hands', 'controllers'].includes(r)) || new Set(rest).size !== rest.length)
    throw Error(`no input state ${name}: write 3dof or 6dof, then +hands and +controllers as wanted`);
  const hands = rest.includes('hands'), controllers = rest.includes('controllers') ? (head === '6dof' ? 2 : 1) : 0;
  return {name: head + (hands ? '+hands' : '') + (controllers ? '+controllers' : ''), head, hands, controllers};
}

// The host command for one state. Placeholders: {state} {dof} (3 or 6) {hands} (0 or 1) {controllers} (0, 1 or 2)
// {serial} {package}. Every value comes from a fixed set or is checked here, so the line is safe to hand to sh.
// sh runs it on the host, so $(( )) arithmetic over the placeholders is worked out before adb sees it, also inside
// double quotes, which is how a command with a redirection for the device's shell carries a host sum.
export function commandLine(template, state, env) {
  const values = {state: state.name, dof: state.head === '6dof' ? 6 : 3, hands: state.hands ? 1 : 0, controllers: state.controllers,
    serial: env.serial ?? '', package: env.package ?? ''};
  for (const key of ['serial', 'package']) if (!/^[\w.:-]*$/.test(values[key])) throw Error(`${key} has characters a command line cannot carry`);
  return template.replace(/\{(\w+)\}/g, (all, key) => {
    if (!(key in values)) throw Error(`--device-command: no placeholder {${key}}; there are ${Object.keys(values).map(k => `{${k}}`).join(' ')}`);
    return values[key];
  });
}

// Device control: what switches the input state. A back end has a name, a plain statement of what its
// states train, the scripted-input configuration the page starts with, and apply(state, io), which
// returns once the switch was asked for. io has evaluate (in the page), run (a host command line) and
// pause (ms). The trainer then checks what the page saw; a back end never vouches for its own effect.
export const deviceControls = {
  'page-script': () => ({
    name: 'page-script',
    trains: 'Page script only. xr-input.js makes the input sources, hand joints and head movement inside the page, so these states ' +
      'train the engines\' handling of them and the browser code the engines then call (script bindings, WebGL, WebGPU). They train ' +
      'no browser C++ input code: not the OpenXR input and hand-tracking paths in device/vr, not the XRInputSource, XRHand and ' +
      'Gamepad objects of the browser, not its reference-space arithmetic for a moving head.',
    input: {mode: 'replace', controllers: 0, hands: false, head: '3dof'},
    apply: (state, io) => io.evaluate(`void Object.assign(__pacificInput.config, ${JSON.stringify({controllers: state.controllers, hands: state.hands, head: state.head})})`),
  }),
  command: (o, env) => ({
    name: 'command',
    template: o['device-command'],
    trains: 'Whatever the command changes on the device. The page-script input is switched off (no scripted sources, real ones passed ' +
      'through), so a state counts only when the browser itself reports the sources, joints and head movement the state asks for. ' +
      'With the runtime\'s scripted devices (SIM.md) that is the browser\'s OpenXR input, hand-tracking and pose code.',
    input: {mode: 'add', controllers: 0, hands: false, head: '3dof', triggerEveryMs: 0, padEveryMs: 0},
    async apply(state, io) {
      const said = io.run(commandLine(o['device-command'], state, env));
      await io.pause(o['device-settle-ms']);
      return said;
    },
  }),
};

// The DevTools names of the site permissions a page load needs (read: Chromium at the pin,
// third_party/blink/public/devtools_protocol/domains/Browser.pdl:38-77, PermissionType; handTracking is
// HAND_TRACKING in content/browser/devtools/protocol/browser_handler.cc:322-323, the permission
// content/browser/xr/service/xr_permission_results.cc:95-96 asks for the 'hand-tracking' session feature).
export const permissionsFor = hands => hands ? ['vr', 'handTracking'] : ['vr'];

// Grants them to one origin. grantPermissions sets the whole list at once and rejects the call for a name it
// does not know (browser_handler.cc:335), so a browser without handTracking gets vr alone and the record
// says so. The hands states of that load are recorded as not entered, not as an error, if the session is
// then not given hand-tracking. An emulator that gives the feature without the permission still counts them.
export async function grant(call, origin, hands) {
  const wanted = permissionsFor(hands);
  try {
    await call('Browser.grantPermissions', {permissions: wanted, origin});
    return {granted: wanted};
  } catch (e) {
    if (!hands) throw e;
    await call('Browser.grantPermissions', {permissions: permissionsFor(false), origin});
    return {granted: permissionsFor(false), refused: `handTracking: ${e.message}`};
  }
}

// Why a window of frames does not show the state that was asked for; empty when it does.
// seen is __pacificXR.window(); moved is the head movement, in metres, that tells 6DoF from 3DoF.
export function mismatch(state, seen, moved) {
  const why = [];
  if (!(seen?.frames > 0)) return ['no XR frames'];
  // The number, not only the presence: a 3DoF state has one controller and a 6DoF state two, under every back end.
  if (seen.controllers !== state.controllers) why.push(!seen.controllers ? 'no controller seen' :
    `${seen.controllers} controller${seen.controllers === 1 ? '' : 's'} seen${state.controllers ? `, the state has ${state.controllers}` : ''}`);
  if (state.hands ? seen.hands < 1 : seen.hands > 0) why.push(state.hands ? 'no hand input source seen' : `${seen.hands} hands seen`);
  else if (state.hands && seen.joints < 25) why.push(`the page read ${seen.joints} joint poses in a frame, not 25 or more`);
  if (state.head === '6dof' ? seen.headMoved < moved : seen.headMoved >= moved) why.push(`head moved ${seen.headMoved} m, ${state.head} is ${state.head === '6dof' ? 'at least' : 'under'} ${moved} m`);
  return why;
}

// What was active in a session, from the page's own account (our pages) and from what the browser was
// asked to do (pages/xr-status.js). Multiview counts only when both say so.
export function active(page, seen) {
  const binding = seen?.output?.binding, api = page?.api || (binding === 'webgpu' ? 'webgpu' : binding === 'webgl' ? 'webgl2' : '');
  const drawn = binding === 'webgpu' ? seen.multiviewPipelines > 0 :
    binding === 'webgl' && seen.output.textureType === 'texture-array' && seen.multiviewCalls > 0;
  const claimed = page ? page.multiview?.active === true : drawn;
  const a = {api, multiview: claimed && drawn, referenceSpace: page?.referenceSpace?.active || (seen?.referenceSpaces ?? []).filter(t => t !== 'viewer').at(-1) || '',
    views: seen?.views ?? 0, output: seen?.output ?? null, handTracking: seen?.granted ? seen.granted.includes('hand-tracking') : null};
  if (page && binding && (binding === 'webgpu') !== (api === 'webgpu')) a.apiDisagrees = `page says ${api}, the session output is ${binding}`;
  if (claimed !== drawn) a.multiviewDisagrees = `page says ${claimed}, calls seen say ${drawn}`;
  if (page?.multiview?.engine) a.multiviewNote = page.multiview.engine;
  // A page asked for multiview that runs without it may count as the plain cell only if it then draws as the plain page does.
  a.plain = !a.multiview && (page ? page.multiview?.sameAsOff !== false : true);
  return a;
}

// Process ids by kind, from SystemInfo.getProcessInfo.
export function processes(info) {
  const of = type => info.filter(p => String(p.type).toLowerCase() === type).map(p => p.id).sort((a, b) => a - b);
  return {source: 'SystemInfo.getProcessInfo', renderers: of('renderer'), gpu: of('gpu'), browser: of('browser'),
    cpu: Object.fromEntries(info.map(p => [p.id, p.cpuTime]))};
}

// The renderer that did a cell's work: the one whose CPU time grew most between two snapshots. A browser
// keeps other renderers around (a spare, the first blank tab); they come and go and hold nothing of ours.
// Null when the snapshots carry no CPU times: every renderer then has to be watched.
export function busiest(start, end) {
  let best = null;
  for (const pid of end.cpu ? end.renderers : []) {
    const cpuSeconds = +((end.cpu[pid] ?? 0) - (start?.cpu?.[pid] ?? 0)).toFixed(2);
    if (cpuSeconds > (best?.cpuSeconds ?? 0)) best = {pid, cpuSeconds};
  }
  return best;
}

// The same from `ps -A -o PID,NAME` on the headset, where Android names child processes by sandbox and
// not by role: a sandboxed process is a renderer or a utility process, a privileged one is the GPU process.
export function psProcesses(text, pkg) {
  const rows = text.split('\n').map(l => l.trim().split(/\s+/)).filter(r => /^\d+$/.test(r[0]) && r[1]?.startsWith(pkg));
  const of = test => rows.filter(r => test(r[1].slice(pkg.length))).map(r => Number(r[0])).sort((a, b) => a - b);
  return {source: 'adb ps (a sandboxed process is a renderer or a utility process)', renderers: of(n => /^:sandboxed_process/.test(n)),
    gpu: of(n => /^:privileged_process/.test(n)), browser: of(n => n === '')};
}

// Processes that were trained and are no longer there. trained maps a pid to {kind, cells}.
export function lost(trained, now) {
  const alive = new Set([...now.renderers, ...now.gpu]);
  return [...trained].filter(([pid]) => !alive.has(pid)).map(([pid, t]) => ({pid, ...t}));
}

// The matrix settings of a manifest with the command line applied, or null when the run is not a matrix run.
export function matrixOf(manifest, o) {
  const m = manifest.matrix;
  if (!m || o.external || o.plan !== m.plan) return null;
  return {...m, frames: o.frames ?? m.frames, states: (o.states ?? m.states).map(stateOf)};
}

// The page loads of a matrix run, in order. An engine page marked multiview "try" is loaded with the
// multiview switch; the trainer adds the plain load afterwards only if that one really ran with multiview.
export function cells(runs, m) {
  return runs.map(w => {
    const states = (w.states ? w.states.map(stateOf).filter(s => m.states.some(x => x.name === s.name)) : m.states);
    const own = !w.enter, query = [own ? m.query : '', w.multiview === 'try' ? m.multiviewQuery : ''].filter(Boolean).join('&');
    return {id: w.id, workload: w, own, states, multiview: w.multiview === 'try' || w.multiview === 'page',
      page: w.page + (query ? (w.page.includes('?') ? '&' : '?') + query : '')};
  });
}
export const cellName = (w, multiview) => `${w.engine} / ${w.api} / ${multiview ? 'multiview' : 'no multiview'}`;

// Runs for a plan: every manifest entry in it that the trainer can serve itself.
export function select(manifest, o) {
  if (o.external) return [external(o.external)];
  const ids = o.only ?? manifest.plans[o.plan];
  if (!ids) throw Error(`no plan ${o.plan}`);
  return ids.map(id => {
    const w = manifest.workloads.find(w => w.id === id);
    if (!w) throw Error(`no workload ${id}`);
    if (!w.page) throw Error(`${id} is not served by this trainer: ${w.note || 'see workloads.json'}`);
    if (w.enter && !matrixOf(manifest, o)) throw Error(`${id} is driven only by the matrix plan: add --plan ${manifest.matrix?.plan}`);
    return w;
  });
}

// The same for a matrix run. Each state may take its settle time and its frame timeout; a page marked
// multiview "try" may be loaded twice. expectedSeconds is the part spent drawing counted frames, at two
// frame rates, without the loads: the number to plan a session by.
export function matrixBudget(list, m, o) {
  const settle = m.settleSeconds + o['device-settle-ms'] / 1000 + 5;
  const perRun = list.map(c => {
    const loads = c.workload.multiview === 'try' ? 2 : 1, states = c.states.length;
    return {id: c.id, loads, load: c.workload.ready?.timeoutSeconds ?? (c.own ? 180 : 60), enter: 60, states, perState: settle + o['state-timeout'], collect: 110};
  });
  const worst = 15 + perRun.reduce((n, r) => n + r.loads * (r.load + r.enter + r.states * r.perState + r.collect), 0) + (o.dump ? 300 : 0) + (o.pull ? 120 : 0) + 30;
  const frames = list.reduce((n, c) => n + c.states.length * m.frames, 0);
  return {worstCaseSeconds: Math.ceil(worst), perRun, afterSignalSeconds: 45, pageLoads: {least: list.length, most: perRun.reduce((n, r) => n + r.loads, 0)},
    framesPerState: m.frames, countedFrames: frames, expectedSeconds: {at72Hz: Math.round(frames / 72), at30Hz: Math.round(frames / 30)},
    note: 'worst case: every load, settle and state runs to its limit. expectedSeconds: counted frames only, one load per page, loads not included'};
}

// The longest the command can take, in seconds, from the limits it applies to itself.
export function budget(runs, o) {
  // Three reads of 30 s, 20 s to end the session, two page calls of 30 s, and the report.
  const enter = 60, collect = 3 * 30 + 20 + 2 * 30 + (o.report ? 10 : 0), cleanup = 30;
  const perRun = runs.map(w => ({id: w.id, load: w.ready?.timeoutSeconds ?? 180, enter, measured: o.seconds, collect}));
  const worst = 15 + perRun.reduce((n, r) => n + r.load + r.enter + r.measured + r.collect, 0) + (o.dump ? 300 : 0) + (o.pull ? 120 : 0) + cleanup;
  return {worstCaseSeconds: worst, perRun, afterSignalSeconds: 45,
    note: 'measured starts when the immersive session starts; load and enter come before it'};
}

async function main() {
  const o = parse(process.argv.slice(2));
  const manifest = JSON.parse(fs.readFileSync(o.manifest, 'utf8'));
  const runs = select(manifest, o), matrix = matrixOf(manifest, o), queue = matrix ? cells(runs, matrix) : [];
  console.log(JSON.stringify({t: Date.now(), budget: matrix ? matrixBudget(queue, matrix, o) : budget(runs, o)}));
  if (o.budget) return;
  const serial = process.env.ANDROID_SERIAL || 'PACIFICRAM', pkg = process.env.PACIFIC_PACKAGE || 'org.chromium.chrome';
  const sitePort = Number(process.env.PACIFIC_SITE_PORT || 37920), origin = `http://127.0.0.1:${sitePort}`;
  const adb = (...args) => execFileSync('adb', ['-s', serial, ...args], {encoding: 'utf8', maxBuffer: 1 << 30}).trim();
  const out = record => console.log(JSON.stringify({t: Date.now(), ...record}));
  const shim = fs.readFileSync(path.join(here, 'xr-input.js'), 'utf8');
  // A diagnostic script for any workload, after the controller and the workload's own probe.
  const injected = o.inject ? `globalThis.__injectConfig = ${o['inject-config'] ?? '{}'};\n${fs.readFileSync(o.inject, 'utf8')}` : '';

  const site = path.join(here, 'build/site'), desktop = process.env.PACIFIC_DEVTOOLS;
  const {server, port} = await serve(site, desktop ? sitePort : 0);
  if (!desktop) adb('reverse', `tcp:${sitePort}`, `tcp:${port}`);
  const devtools = desktop ? new URL(desktop).port : adb('forward', 'tcp:0', 'localabstract:chrome_devtools_remote');
  const iwer = desktop && process.env.PACIFIC_IWER ? fs.readFileSync(process.env.PACIFIC_IWER, 'utf8') +
    ';globalThis.__iwer = new IWER.XRDevice(IWER.metaQuest3, {stereoEnabled: true}); __iwer.installRuntime({forceInstall: true});' : '';
  let ws, failed = false, incomplete = false, stopping = null, interrupt = () => {};
  // A signal ends the current wait and the current DevTools call; the run then
  // writes its record and cleans up once, however many more signals arrive.
  const stop = new AbortController();
  const pause = ms => wait(ms, undefined, {signal: stop.signal});
  for (const sig of ['SIGTERM', 'SIGINT', 'SIGHUP']) process.on(sig, () => {
    if (stopping) { console.error(`${sig} ignored: already stopping after ${stopping}`); return; }
    stopping = sig;
    out({signal: sig, action: 'ending the run, then cleaning up'});
    // Nothing below may hang for ever once a stop was asked for.
    setTimeout(() => { console.error('cleanup overran 45 s'); process.exit(3); }, 45000).unref();
    stop.abort(); interrupt();
  });
  try {
    const version = await (await fetch(`http://127.0.0.1:${devtools}/json/version`)).json();
    out({browser: version.Browser, command: version['Protocol-Version']});
    ws = new WebSocket(version.webSocketDebuggerUrl.replace(/:\/\/[^/]+/, `://127.0.0.1:${devtools}`));
    await new Promise((resolve, reject) => { ws.onopen = resolve; ws.onerror = () => reject(Error('DevTools socket failed')); });
    let next = 1;
    const pending = new Map();
    interrupt = () => { for (const p of [...pending.values()]) p.reject(Error(`interrupted by ${stopping}`)); pending.clear(); };
    let onEvent = () => {};
    ws.onmessage = m => {
      const msg = JSON.parse(m.data), p = pending.get(msg.id);
      if (msg.method) onEvent(msg);
      if (!p) return;
      pending.delete(msg.id);
      msg.error ? p.reject(Error(`${p.method}: ${msg.error.message}`)) : p.resolve(msg.result);
    };
    const call = (method, params = {}, sessionId, limit = 30000) => new Promise((resolve, reject) => {
      const id = next++, timer = setTimeout(() => { pending.delete(id); reject(Error(`${method}: timeout`)); }, limit);
      pending.set(id, {method, resolve: v => { clearTimeout(timer); resolve(v); }, reject: e => { clearTimeout(timer); pending.delete(id); reject(e); }});
      ws.send(JSON.stringify({id, method, params, sessionId}));
    });

    const {targetId} = await call('Target.createTarget', {url: 'about:blank'});
    const {sessionId} = await call('Target.attachToTarget', {targetId, flatten: true});
    const page = (method, params, limit) => call(method, params, sessionId, limit);
    const evaluate = async (expression, userGesture = false, limit = 30000) => {
      const r = await page('Runtime.evaluate', {expression, returnByValue: true, awaitPromise: true, userGesture}, limit);
      if (r.exceptionDetails) throw Error(r.exceptionDetails.exception?.description?.slice(0, 300) || 'page exception');
      return r.result.value;
    };
    await page('Page.enable');
    const click = async selector => {
      const box = await evaluate(`(() => { const r = document.querySelector(${JSON.stringify(selector)})?.getBoundingClientRect();
        return r && {x: r.x + r.width / 2, y: r.y + r.height / 2}; })()`);
      if (!box) throw Error(`no element ${selector}`);
      // A real pointer click, so the page gets user activation the way a person gives it.
      for (const type of ['mousePressed', 'mouseReleased'])
        await page('Input.dispatchMouseEvent', {type, x: box.x, y: box.y, button: 'left', clickCount: 1});
    };

    // ----- matrix plan: one load and one session per cell, input states stepped by frames drawn -----
    const trained = new Map(), summary = [];
    const snapshot = async () => {
      try { return processes((await call('SystemInfo.getProcessInfo')).processInfo); }
      catch (e) {
        if (desktop) return {source: `none: ${e.message}`, renderers: [], gpu: [], browser: []};
        // Named by full path: the lab's adb shell has no ps, ls or tar on its PATH, only /system/bin/toybox.
        try { return psProcesses(adb('shell', '/system/bin/toybox', 'ps', '-A', '-o', 'PID,NAME'), pkg); }
        catch (e2) { return {source: `none: ${e.message}; ps: ${String(e2.message).split('\n')[0]}`, renderers: [], gpu: [], browser: []}; }
      }
    };
    // Trained processes that are gone took their counters with them: say so at once, and again at the end.
    const integrity = async (when) => {
      const now = await snapshot(), gone = lost(trained, now);
      if (gone.length) {
        incomplete = true;
        for (const g of gone) trained.delete(g.pid);
        console.error(`PROFILE INCOMPLETE (${when}): ${gone.map(g => `${g.kind} process ${g.pid}, trained by ${g.cells.join(', ')}`).join('; ')} ` +
          'is gone, and its profile counters with it. A process writes its profile only when the dump is requested.');
        out({profileIntegrity: {ok: false, when, lost: gone, now}});
      }
      return now;
    };
    if (matrix) {
      const control = deviceControls[o.device](o, {serial, package: pkg});
      const io = {evaluate: (...a) => evaluate(...a), pause, run: line => execFileSync('sh', ['-c', line], {encoding: 'utf8', timeout: 30000}).trim().slice(0, 300)};
      const observer = fs.readFileSync(path.join(here, 'pages/xr-status.js'), 'utf8');
      out({matrix: {frames: matrix.frames, states: matrix.states.map(s => s.name), device: {name: control.name, template: control.template, trains: control.trains},
        input: {...control.input, ...matrix.input, ...o.input},
        // Only readable when the browser was started with --enable-automation; the flags are in README.md.
        commandLine: await call('Browser.getBrowserCommandLine').then(r => r.arguments, e => `not readable: ${e.message}`)}});
      const reading = `(() => { const x = globalThis.__pacificWorkload?.status, s = globalThis.__pacificXR?.status, i = globalThis.__pacificInput;
        return {page: x?.xr ? {...x.xr, seen: undefined} : null, seen: s ? {...s} : null, input: i ? {...i.stats} : null, handsRefused: !!i?.handsRefused,
          status: x ? {...x, xr: undefined} : null}; })()`;
      while (queue.length && !stopping) {
        const c = queue.shift(), w = c.workload, base = `http://${w.host || '127.0.0.1'}:${sitePort}`;
        const record = {id: c.id, page: c.page, frames: matrix.frames, device: control.name, requested: {api: w.api, multiview: c.multiview}, states: []};
        const marks = record.marks = {}, mark = name => { marks[name] = Date.now(); out({id: c.id, mark: name}); };
        let script, entered = false;
        const leave = limit => evaluate(c.own ? '__pacificWorkload.exitXR()' : '__pacificInput.end()', false, limit).catch(e => { record.exit = e.message; });
        try {
          // Hand joints need the hand-tracking site permission as well as the page's request for the feature.
          record.permissions = await grant(call, base, c.states.some(s => s.hands));
          const config = `globalThis.__pacificInputConfig = ${JSON.stringify({...control.input, ...matrix.input, ...w.input, ...o.input})};`;
          // The observer goes in last, so it sees what the page sees: the scripted sources and the moved head included.
          script = (await page('Page.addScriptToEvaluateOnNewDocument', {source: `${iwer}\n${config}\n${shim}\n${observer}\n${injected}`})).identifier;
          await page('Page.bringToFront');
          mark('navigate');
          const url = record.url = `${base}/${c.page}` + (o.query ? (c.page.includes('?') ? '&' : '?') + o.query : '');
          await page('Page.navigate', {url});
          const button = c.own ? null : `document.querySelector(${JSON.stringify(w.enter.click)})`;
          const ready = c.own ? 'globalThis.__pacificWorkload?.ready === true' : `(b => !!b && !b.hasAttribute('disabled'))(${button})`;
          const until = Date.now() + (w.ready?.timeoutSeconds ?? (c.own ? 180 : 60)) * 1000;
          let refused = false;
          while (!await evaluate(ready).catch(() => false)) {
            if (Date.now() > until) {
              // A sample that keeps its button disabled has looked at the browser and declined: a fact about the cell, not a broken run.
              if (w.needs && await evaluate(`!!${button}`).catch(() => false)) { refused = true; break; }
              throw Error('page never became ready');
            }
            await pause(500);
          }
          record.processes = {start: await integrity(`before ${c.id}`)};
          if (refused) {
            Object.assign(record, {ok: true, counted: false, notValid: `the page did not offer its session: it needs ${w.needs}`,
              seen: await evaluate('globalThis.__pacificXR ? {...__pacificXR.status} : null').catch(() => null)});
            mark('refused');
          } else {
            mark('ready');
            if (c.own) await evaluate('__pacificWorkload.enterXR()', true, 60000);
            else {
              // A pointer click first, as a person gives it. When no session request follows it, the click is
              // made on the element itself, with user activation, and the record says what the pointer would have hit.
              await click(w.enter.click);
              await pause(1500);
              record.entry = 'pointer click';
              if (!await evaluate('!!__pacificXR.status.request')) {
                record.entry = `element click: no session request followed the pointer click; the element at the button's centre is ${await evaluate(`(() => { const r = ${button}.getBoundingClientRect(),
                  e = document.elementFromPoint(r.x + r.width / 2, r.y + r.height / 2); return e ? e.tagName.toLowerCase() + (e.className ? '.' + e.className : '') : 'nothing'; })()`)}`;
                await evaluate(`${button}.click()`, true);
              }
            }
            entered = true;
            const started = Date.now() + 60000;
            while (!((await evaluate('__pacificXR.status.session ? __pacificXR.status.frames : 0')) > 0)) {
              if (Date.now() > started) throw Error('no immersive session drew a frame' +
                await evaluate(`(e => e ? ' (the session request failed: ' + e + ')' : '')(__pacificXR.status.request?.error)`).catch(() => ''));
              await pause(250);
            }
            mark('session');
            for (const state of c.states) {
              if (stopping) break;
              const step = {state: state.name, wanted: {head: state.head, hands: state.hands, controllers: state.controllers}, frames: 0, counted: false};
              record.states.push(step);
              const said = await control.apply(state, io);
              if (said) step.command = said;
              // The switch has to show before frames are counted for it. A state the device cannot enter costs the settle time, not the frames.
              const settleEnd = Date.now() + matrix.settleSeconds * 1000;
              let why = ['not looked at'];
              await evaluate('void __pacificXR.window()');
              while (why.length && Date.now() < settleEnd) {
                await pause(700);
                // Over 0.7 s the scripted head path moves at least 0.05 m; a fifth of the threshold tells moving from still.
                why = mismatch(state, await evaluate('__pacificXR.window()'), matrix.headMovedMetres / 5);
              }
              if (why.length) {
                step.reason = `not entered within ${matrix.settleSeconds} s: ${why.join('; ')}` +
                  (state.hands && await evaluate('!!__pacificInput.handsRefused') ? ' (the session was not granted hand-tracking)' : '') +
                  (state.hands && record.permissions.refused ? ` (the browser did not take the hand-tracking permission: ${record.permissions.refused})` : '');
                continue;
              }
              const t0 = Date.now(), limit = t0 + o['state-timeout'] * 1000, selects = await evaluate('__pacificInput.stats.select');
              await evaluate('void __pacificXR.window()');
              while (await evaluate('__pacificXR.window(false).frames') < matrix.frames && Date.now() < limit) await pause(400);
              step.seen = await evaluate('__pacificXR.window()');
              Object.assign(step, {frames: step.seen.frames, seconds: +((Date.now() - t0) / 1000).toFixed(1), selects: await evaluate('__pacificInput.stats.select') - selects});
              why = step.frames < matrix.frames ? [`drew ${step.frames} of ${matrix.frames} frames in ${o['state-timeout']} s`] : mismatch(state, step.seen, matrix.headMovedMetres);
              if (why.length) step.reason = why.join('; '); else step.counted = true;
              mark(state.name);
            }
            const report = await evaluate(reading);
            Object.assign(record, {active: active(c.own ? report.page : null, report.seen), reported: report.page, seen: report.seen, input: report.input, status: report.status});
            await leave(20000);
            entered = false;
            const a = record.active, errors = [...(report.status?.errors ?? []), ...(report.seen?.errors ?? []), ...(report.input?.errors ?? [])];
            // The cell this session trained is the one that was active, whatever the address asked for.
            record.cell = cellName(w, a.multiview);
            if (errors.length) record.error = `page errors: ${errors.join(' | ').slice(0, 400)}`;
            else if (a.api !== w.api || a.apiDisagrees) record.error = `asked for ${w.api}, ran ${a.api || 'nothing'}${a.apiDisagrees ? ` (${a.apiDisagrees})` : ''}`;
            else if (c.multiview && !a.multiview && (w.multiview === 'page' || !a.plain))
              record.notValid = `multiview was not active${a.multiviewNote ? `: ${a.multiviewNote}` : ''}${a.multiviewDisagrees ? ` (${a.multiviewDisagrees})` : ''}`;
            record.ok = !record.error;
            record.counted = record.ok && !record.notValid && record.states.some(s => s.counted);
            if (w.multiview === 'try' && record.counted && !a.multiview)
              record.fellBack = `asked for multiview, ran without it, as the page does without the switch: counted as ${record.cell}`;
          }
        } catch (e) {
          record.ok = false; record.counted = false; record.error = stopping ? `interrupted by ${stopping}` : e.message;
          if (stopping) { record.interrupted = stopping; mark('interrupted'); }
          if (record.seen === undefined) record.seen = await evaluate('globalThis.__pacificXR ? {...__pacificXR.status} : null', false, 5000).catch(() => undefined);
          if (entered) await leave(10000);
        }
        // Multiview ran, or the load with the switch failed or drew differently from the plain page: the plain
        // cell then needs its own load. Otherwise the session above was the plain cell, and one load did for both.
        if (w.multiview === 'try' && !stopping && (!record.ok || record.notValid || record.active?.multiview))
          queue.unshift({...c, multiview: false, workload: {...w, multiview: undefined}, page: c.page.replace(new RegExp(`[?&]${matrix.multiviewQuery}$`), '')});
        // The processes this cell ran in. They must still be there when the profile is dumped.
        if (!stopping) {
          const end = await integrity(`after ${c.id}`).catch(e => ({source: `none: ${e.message}`, renderers: [], gpu: []}));
          (record.processes ??= {}).end = end;
          const renderer = record.processes.renderer = busiest(record.processes.start, end);
          if (record.counted) for (const [kind, pids] of [['renderer', renderer ? [renderer.pid] : end.renderers], ['GPU', end.gpu]]) for (const pid of pids) {
            const t = trained.get(pid) ?? {kind, cells: []};
            t.cells.push(c.id); trained.set(pid, t);
          }
        }
        if (o.report) record.report = await evaluate(o.report, false, 10000).catch(e => `report failed: ${e.message}`);
        if (script) await page('Page.removeScriptToEvaluateOnNewDocument', {identifier: script}).catch(() => {});
        const missed = record.states.filter(s => !s.counted);
        failed ||= !record.ok || (o.strict && (!record.counted || missed.length > 0));
        summary.push({id: c.id, cell: record.cell ?? cellName(w, c.multiview), counted: record.states.filter(s => s.counted).map(s => `${s.state}:${s.frames}`),
          notCounted: missed.map(s => `${s.state}: ${s.reason}`), ...(record.notValid ? {notValid: record.notValid} : {}), ...(record.error ? {error: record.error} : {}),
          ...(record.fellBack ? {fellBack: record.fellBack} : {})});
        out(record);
        if (incomplete && queue.length) {
          // Cells run after this would go into another process's profile, or into a tab that is gone.
          out({stopped: 'a trained process was lost: the cells left are not run. Restart the browser and run the plan again.', notRun: queue.map(c => c.id)});
          failed = true;
          break;
        }
      }
      // The page stays loaded: leaving it could hand the tab to a new renderer and drop the old one before the dump.
      const now = await integrity('before the profile dump').catch(e => ({source: `none: ${e.message}`}));
      out({summary, profileIntegrity: {ok: !incomplete, trained: [...trained].map(([pid, t]) => ({pid, ...t})), now,
        note: 'one renderer and one GPU process for every counted cell means one profile holds them all'}});
    }

    for (const w of matrix ? [] : runs) {
      if (stopping) break;
      const record = {id: w.id, page: w.page, seconds: o.seconds}, unrouted = new Set(), answered = {}, late = {}, missing = [];
      let afterSteps = false, entered = false;
      // Host clock, epoch ms, for lining the record up with the lab's own traces.
      const marks = record.marks = {}, mark = name => { marks[name] = Date.now(); out({id: w.id, mark: name}); };
      // Babylon's stock XR button only appears on https or on the host name localhost.
      const base = `http://${w.host || '127.0.0.1'}:${sitePort}`;
      let script;
      try {
        // A page that is asked for hands in its address, or an app whose scripted input has them, needs the hand-tracking permission too.
        record.permissions = await grant(call, base, /(^|[?&])hands=1(&|$)/.test(`${w.page.split('?')[1] ?? ''}&${o.query ?? ''}`) || !!w.input?.hands);
        const config = w.input ? `globalThis.__pacificInputConfig = ${JSON.stringify(w.input)};` : '';
        script = (await page('Page.addScriptToEvaluateOnNewDocument', {source: `${iwer}\n${config}\n${shim}\n${w.probe ?? ''}\n${injected}`})).identifier;
        if (w.routes?.length) {
          // Answer the app's other hosts from staged files, so an offline headset
          // behaves like a connected one and no telemetry leaves the lab.
          onEvent = msg => {
            if (msg.method !== 'Fetch.requestPaused') return;
            const {requestId, request} = msg.params, r = route(w.routes, request.url);
            // Requests to other hosts once the steps are done land inside the measured part of the run.
            if (afterSteps) { const host = new URL(request.url).host; late[host] = (late[host] || 0) + 1; }
            const headers = [{name: 'Access-Control-Allow-Origin', value: '*'}, {name: 'Cross-Origin-Resource-Policy', value: 'cross-origin'}];
            let reply;
            if (!r) { unrouted.add(new URL(request.url).origin); reply = ['Fetch.continueRequest', {requestId}]; }
            else if (r.fail) {
              const key = `${r.pattern} failed`;
              answered[key] = (answered[key] || 0) + 1;
              if (r.pattern === 'https://*') unrouted.add(new URL(request.url).origin);
              reply = ['Fetch.failRequest', {requestId, errorReason: r.fail}];
            }
            else {
              const file = r.file && path.join(site, r.file), found = file && fs.existsSync(file) && fs.statSync(file).isFile();
              const code = r.file ? (found ? 200 : 404) : r.status;
              answered[`${r.pattern} ${code}`] = (answered[`${r.pattern} ${code}`] || 0) + 1;
              if (code === 404 && missing.length < 20) missing.push(request.url.split(/[?#]/)[0]);
              reply = ['Fetch.fulfillRequest', {requestId, responseCode: code, responseHeaders: headers,
                body: (found ? fs.readFileSync(file) : Buffer.from(r.body ?? '')).toString('base64')}];
            }
            call(reply[0], reply[1], sessionId).catch(() => {});
          };
          await page('Fetch.enable', {patterns: w.routes.map(r => ({urlPattern: r.pattern}))});
        }
        await page('Page.bringToFront');
        mark('navigate');
        // --query adds a switch the page reads from its address, without a second workload file.
        const url = `${base}/${w.page}` + (o.query ? (w.page.includes('?') ? '&' : '?') + o.query : '');
        if (o.query) record.url = url;
        await page('Page.navigate', {url});
        const ready = w.external ? `!!document.querySelector(${JSON.stringify(w.ready?.selector ?? w.enter.click)})` :
          'globalThis.__pacificWorkload?.ready === true';
        const until = Date.now() + (w.ready?.timeoutSeconds ?? 180) * 1000;
        while (!await evaluate(ready).catch(() => false)) {
          if (Date.now() > until) throw Error('page never became ready');
          await pause(500);
        }
        mark('ready');
        if (w.external) {
          w.enter.click ? await click(w.enter.click) : await evaluate(w.enter.expression, true, 60000);
          entered = true;
          const started = Date.now() + 60000;
          while (!((await evaluate('__pacificInput.stats.announced')) > 0)) {
            if (Date.now() > started) throw Error('no immersive session started');
            await pause(250);
          }
          mark('session');
          const end = Date.now() + o.seconds * 1000;
          for (const step of w.steps ?? []) {
            if (step.config) await evaluate(`void Object.assign(__pacificInput.config, ${JSON.stringify(step.config)})`);
            if (step.press) await evaluate(`__pacificInput.press(${Number(step.press)})`);
            // eval waits for a promise, so one step can hold a whole scripted action. until polls.
            if (step.eval) await evaluate(`Promise.resolve(${step.eval}).then(() => undefined)`, false, step.timeoutMs ?? 30000);
            if (step.until) {
              const deadline = Date.now() + (step.timeoutMs ?? 30000);
              while (!await evaluate(`!!(${step.until})`).catch(() => false)) {
                if (Date.now() > deadline) throw Error(`never true: ${step.until.slice(0, 80)}`);
                await pause(250);
              }
            }
            if (step.wait) await pause(step.wait);
          }
          record.stepsSeconds = +((o.seconds * 1000 - (end - Date.now())) / 1000).toFixed(1);
          afterSteps = true;
          mark('stepsDone');
          await pause(Math.max(0, end - Date.now()));
          mark('measuredEnd');
          record.input = await evaluate('({...__pacificInput.stats})');
          if (w.status) record.app = await evaluate(w.status).catch(e => e.message);
          const checked = w.check ? await evaluate(`!!(${w.check})`).catch(() => false) : true;
          if (w.check) record.check = checked;
          await evaluate('__pacificInput.end()', false, 20000).catch(e => { record.exit = e.message; });
          // The app reports nothing itself, so judge by what the session was fed.
          record.ok = record.input.frames > 0 && record.input.select > 0 && record.input.poses > 0 && checked;
        } else {
          record.inline = await evaluate('({...__pacificWorkload.status})');
          await evaluate('__pacificWorkload.enterXR()', true, 60000);
          entered = true;
          mark('session');
          await pause(o.seconds * 1000);
          mark('measuredEnd');
          record.xr = await evaluate('({...__pacificWorkload.status})');
          record.input = await evaluate('({...__pacificInput.stats})');
          await evaluate('__pacificWorkload.exitXR()', false, 20000).catch(e => { record.exit = e.message; });
          // A run that drew no XR frames or took no input trains the wrong code.
          record.ok = record.xr.xrFrames > 0 && record.xr.selects > 0 && record.input.select > 0 && !record.xr.errors?.length;
        }
      } catch (e) {
        record.ok = false; record.error = stopping ? `interrupted by ${stopping}` : e.message;
        if (stopping) { record.interrupted = stopping; mark('interrupted'); }
        // What the app's own probe saw says more about a failed step than the timeout does.
        if (w.external && w.status && record.app === undefined) record.app = await evaluate(w.status, false, 5000).catch(() => undefined);
        // Whatever was counted before the stop, and a session that is not left running.
        if (record.input === undefined) record.input = await evaluate('({...globalThis.__pacificInput?.stats})', false, 5000).catch(() => undefined);
        if (entered) await evaluate(w.external ? '__pacificInput.end()' : '__pacificWorkload.exitXR()', false, 10000).catch(x => { record.exit = x.message; });
      }
      // A diagnostic script's own account, read whether the run passed or not.
      if (o.report) record.report = await evaluate(o.report, false, 10000).catch(e => `report failed: ${e.message}`);
      if (w.routes?.length) {
        Object.assign(record, {answered, missing, unrouted: [...unrouted], otherHostsAfterSteps: late});
        await page('Fetch.disable').catch(() => {});
        onEvent = () => {};
      }
      if (script) await page('Page.removeScriptToEvaluateOnNewDocument', {identifier: script}).catch(() => {});
      failed ||= !record.ok;
      out(record);
    }
    if (!matrix) await page('Page.navigate', {url: 'about:blank'}).catch(() => {});

    if (o.dump && !stopping) {
      // Child processes write on request. The browser process writes only with the
      // build kit's pgo-browser-profile patch: check the pulled file names.
      await call('NativeProfiling.dumpProfilingDataOfAllProcesses', {}, undefined, 300000);
      out({dumped: true});
    }
    if (o.pull && !stopping) {
      const dir = process.env.PACIFIC_PROFILE_DIR || `/data/data/${pkg}/cache/pgo_profiles`;
      fs.mkdirSync(o.pull, {recursive: true});
      const tar = execFileSync('adb', ['-s', serial, 'exec-out', '/system/bin/toybox', 'tar', '-C', dir, '-cf', '-', '.'], {maxBuffer: 1 << 31});
      const file = path.join(o.pull, `profraw-${Date.now()}.tar`);
      fs.writeFileSync(file, tar);
      out({pulled: file, bytes: tar.length, names: adb('shell', '/system/bin/toybox', 'ls', '-l', dir).split('\n').slice(0, 40)});
    }
    await call('Target.closeTarget', {targetId}).catch(() => {});
  } finally {
    try { if (ws?.readyState === 1) ws.send(JSON.stringify({id: 0, method: 'Browser.resetPermissions'})); await wait(200); ws?.close(); } catch {}
    for (const args of desktop ? [] : [['forward', '--remove', `tcp:${devtools}`], ['reverse', '--remove', `tcp:${sitePort}`]])
      try { adb(...args); } catch (e) { console.error(`cleanup failed: adb ${args.join(' ')}`); failed = true; }
    server.close();
  }
  out({done: true, failed, interrupted: stopping, ...(incomplete ? {profileIncomplete: true} : {})});
  process.exit(stopping ? 2 : incomplete ? 4 : failed ? 1 : 0);
}

if (import.meta.url === `file://${process.argv[1]}`) await main();
