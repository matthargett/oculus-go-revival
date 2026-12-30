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
// controllers and hands reach the page through the browser's own OpenXR input code. The mode is a sum, 0 to 1023:
// 1 for 6DoF, 2 for controllers, 4 for hands, 8 for the right controller alone, 16 for PS VR2 Sense controllers
// in place of the Touch ones ({held}), 128 for the gamepad in the runtime's gamepad role ({xrpad}).
//
//   node train.mjs --plan matrix --device command --device-settle-ms 500 --device-command \
//     'adb -s {serial} shell /system/bin/toolbox setprop debug.pacific.sim $(( {dof}/6 + 2*({controllers}>0) + 4*{hands} + 8*({controllers}==1) + {held}*({controllers}>0) + {xrpad} ))'
//
// or, on a guest where that property cannot be set, through the runtime's mode file (README.md says how to tell):
//
//   node train.mjs --plan matrix --device command --device-settle-ms 500 --device-command \
//     'adb -s {serial} shell "echo $(( {dof}/6 + 2*({controllers}>0) + 4*{hands} + 8*({controllers}==1) + {held}*({controllers}>0) + {xrpad} )) > /data/local/tmp/apptest/sim-mode.new && /system/bin/toybox chmod 644 /data/local/tmp/apptest/sim-mode.new && /system/bin/toybox mv -f /data/local/tmp/apptest/sim-mode.new /data/local/tmp/apptest/sim-mode"'
//
// A state with a game pad (+ds4, +dualsense, ...) also needs the pad player on the headset (input/padsim) and
// the lab hook that starts it. The trainer steers it through its file and reads its log:
//
//     --pad-command 'adb -s {serial} shell "echo {pad} > /data/local/tmp/apptest/pad-mode.new && /system/bin/toybox chmod 644 /data/local/tmp/apptest/pad-mode.new && /system/bin/toybox mv -f /data/local/tmp/apptest/pad-mode.new /data/local/tmp/apptest/pad-mode"' \
//     --pad-log-command 'adb -s {serial} shell /system/bin/toybox cat /data/local/tmp/apptest/pad-log'
//
// --device sim-file and --device sim-property are these lines under a name: the command back end with the mode
// command for that source and the two pad commands, as simCommands below holds them.
//
// A state with a Sense or a game pad lasts for a time, not for frames, and a pad state listed under a page's
// inlineStates runs on the visible page before the session. --pads-in-session full plays a pad's whole
// timeline inside a session too (default axes: the timeline that presses no button); --pad-options passes
// sys, click, realname or hz=<n> to the pad player; --pads-live demands live pad data inside a session, for a
// browser changed to give it. None of the Sense and pad states has run on a headset.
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
    // Input states: the matrix plan, and the state steps of an external app. frames and states default to the manifest's.
    frames: null, states: null, device: 'page-script', 'device-command': null, 'device-settle-ms': 0, 'state-timeout': 120, strict: false, input: null,
    // Game pads: the two commands for the pad player, what a pad plays inside a session, options added to every pad
    // mode, and whether the browser is expected to keep the Gamepad API live in a session.
    'pad-command': null, 'pad-log-command': null, 'pads-in-session': 'axes', 'pad-options': '', 'pads-live': false};
  for (let i = 0; i < argv.length; i++) {
    const a = argv[i];
    if (a === '--dump') o.dump = true;
    else if (a === '--budget') o.budget = true;
    else if (a === '--strict') o.strict = true;
    else if (a === '--pads-live') o['pads-live'] = true;
    else if (['--plan', '--seconds', '--only', '--pull', '--manifest', '--external', '--inject', '--inject-config', '--report', '--query',
      '--frames', '--states', '--device', '--device-command', '--device-settle-ms', '--state-timeout', '--input',
      '--pad-command', '--pad-log-command', '--pads-in-session', '--pad-options'].includes(a) && i + 1 < argv.length) o[a.slice(2)] = argv[++i];
    else throw Error(`unknown argument ${a}`);
  }
  o.seconds = Number(o.seconds);
  if (!(o.seconds >= 5 && o.seconds <= 900)) throw Error('--seconds must be 5..900');
  if (o.frames !== null && !((o.frames = Number(o.frames)) >= 30 && o.frames <= 36000 && Number.isInteger(o.frames))) throw Error('--frames must be a whole number, 30..36000');
  if (o.states) o.states = o.states.split(',').map(stateOf).map(s => s.name);
  // Settings for xr-input.js on top of the device control's own, for example {"handsNeedFeature": false}.
  if (o.input && (o.input = JSON.parse(o.input), typeof o.input !== 'object' || Array.isArray(o.input))) throw Error('--input is a JSON object');
  // The two names for the runtime's scripted devices: the command back end with the lines this tree documents.
  const presets = {'sim-file': simCommands.file, 'sim-property': simCommands.property}, preset = Object.hasOwn(presets, o.device) ? presets[o.device] : null;
  if (preset) {
    if (o['device-command']) throw Error(`--device ${o.device} brings its own --device-command`);
    Object.assign(o, {device: 'command', 'device-command': preset});
    if (!o['pad-command'] && !o['pad-log-command']) Object.assign(o, {'pad-command': simCommands.pad, 'pad-log-command': simCommands.padLog});
  }
  if (!Object.hasOwn(deviceControls, o.device)) throw Error(`--device must be one of ${[...Object.keys(deviceControls), 'sim-file', 'sim-property'].join(', ')}`);
  if ((o.device === 'command') !== !!o['device-command']) throw Error('--device command and --device-command go together');
  if (o['device-command']) commandLine(o['device-command'], stateOf('3dof'), {});
  if (!o['pad-command'] !== !o['pad-log-command']) throw Error('--pad-command and --pad-log-command go together: a pad state counts only with the pad player\'s log');
  if (o['pad-command'] && o.device !== 'command') throw Error('--pad-command goes with --device command; the page-script back end has its own stand-ins');
  if (o['pad-command']) { padCommandLine(o['pad-command'], 'off', {}); padCommandLine(o['pad-log-command'], null, {}, '--pad-log-command'); }
  if (!['axes', 'full'].includes(o['pads-in-session'])) throw Error('--pads-in-session is axes or full');
  // sys makes the pad press its system button, which Android acts on; realname drops the " (sim)" from the device name.
  // Held to what the pad player takes (input/padsim/README.md, "Steering"), so that a line it would refuse is
  // refused here, before anything runs: no empty item, hz from 1 to 1000, and a mode line of at most 127 bytes.
  if (o['pad-options'] && !o['pad-options'].split(',').every(x => /^(sys|click|realname)$/.test(x) || (/^hz=\d{1,4}$/.test(x) && Number(x.slice(3)) >= 1 && Number(x.slice(3)) <= 1000)))
    throw Error('--pad-options is a list of sys, click, realname, hz=<n> with n from 1 to 1000, separated by commas');
  if (padModeLongest(o) > padModeBytes) throw Error(`--pad-options makes a pad mode of ${padModeLongest(o)} bytes; the pad player takes a line of ${padModeBytes}`);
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
  for (const step of w.steps ?? []) {
    if (Object.keys(step).filter(k => ['wait', 'config', 'press', 'eval', 'until', 'state'].includes(k)).length !== 1) throw Error(`${file}: a step needs one of wait, config, press, eval, until, state`);
    if (step.state === undefined) continue;
    // A state step is an input state of the matrix, held for a time or for a number of frames inside the app's session.
    try { windowOf(stateOf(step.state), 'session', windowDefaults); } catch (e) { throw Error(`${file}: ${e.message}`); }
    if (step.ms !== undefined && !(Number.isInteger(step.ms) && step.ms >= 1000 && step.ms <= 600000)) throw Error(`${file}: the ms of a state step is a whole number, 1000..600000`);
    if (step.frames !== undefined && !(Number.isInteger(step.frames) && step.frames >= 30 && step.frames <= 36000)) throw Error(`${file}: the frames of a state step is a whole number, 30..36000`);
    if (step.ms !== undefined && step.frames !== undefined) throw Error(`${file}: a state step is bounded by ms or by frames, not both`);
  }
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

// The game pads a state can name, each with the device the pad player (input/padsim) plays for it and what a
// page is expected to get from the browser on the Android 14 guest: vendor and product in Gamepad.id, mapping,
// the number of buttons (more than one where two are possible) and of axes, `extra` buttons beyond the sixteen
// every pad has, and the shape family pages/pad-models draws. The Steam Controller's numbers are a prediction
// from source reading that no device has confirmed, so its layout is recorded and not demanded (`predicted`).
// None of it has been seen on a headset.
const sony = {vendor: '054c', mapping: 'standard', buttons: [17], axes: 4}, xbox = {vendor: '045e', family: 'xbox', mapping: 'standard', axes: 4};
export const pads = {
  ds4: {...sony, device: 'ds4-bt', product: '05c4', family: 'ds4'},
  dualsense: {...sony, device: 'dualsense-bt', product: '0ce6', family: 'dualsense'},
  dualsenseusb: {...sony, device: 'dualsense-usb', product: '0ce6', family: 'dualsense'},
  edge: {...sony, device: 'edge-bt', product: '0df2', family: 'dualsense'},
  xbox: {...xbox, device: 'xbox-bt', product: '0b13', buttons: [18], extra: [17]},
  xboxone: {...xbox, device: 'xboxone-bt', product: '02fd', buttons: [16, 17]},
  xboxusb: {...xbox, device: 'xbox-usb', product: '0b12', buttons: [16, 17]},
  steam: {device: 'steam-usb', vendor: '28de', product: '1302', family: 'steam', mapping: '', buttons: [19], axes: 10, extra: [17, 18], extraAxes: [4, 5, 6, 7, 8], predicted: true},
};

// An input state by name: '3dof' or '6dof', then in any order '+hands', the held controllers ('+controllers',
// or '+sense' for PS VR2 Sense controllers in their place), one game pad ('+ds4', '+dualsense', ...) and '+xrpad'
// (a gamepad in the runtime's gamepad role).
// 3DoF states have one held controller, as the Oculus Go has; 6DoF states have two. Both back ends follow
// that: xr-input.js makes one or two, and the runtime's scripted devices present the right controller
// alone when the command adds 8 for {controllers} = 1 (the documented --device-command does). mismatch()
// holds a state to that number, so a state name means the same under either back end.
export function stateOf(name) {
  // A pad token is a key of the table itself: "toString" and "constructor" are in every object and name no pad.
  const [head, ...rest] = String(name).split('+'), pad = rest.filter(r => Object.hasOwn(pads, r));
  if (!['3dof', '6dof'].includes(head) || rest.some(r => !['hands', 'controllers', 'sense', 'xrpad'].includes(r) && !Object.hasOwn(pads, r)) || new Set(rest).size !== rest.length)
    throw Error(`no input state ${name}: write 3dof or 6dof, then +hands, +controllers or +sense, one game pad (${Object.keys(pads).map(p => `+${p}`).join(' ')}) and +xrpad as wanted`);
  if (rest.includes('controllers') && rest.includes('sense')) throw Error(`no input state ${name}: +sense says what the held controllers are and stands in place of +controllers`);
  if (pad.length > 1) throw Error(`no input state ${name}: one game pad to a state`);
  const hands = rest.includes('hands'), sense = rest.includes('sense'), xrpad = rest.includes('xrpad');
  const controllers = sense || rest.includes('controllers') ? (head === '6dof' ? 2 : 1) : 0;
  return {name: head + (hands ? '+hands' : '') + (sense ? '+sense' : controllers ? '+controllers' : '') + (pad[0] ? `+${pad[0]}` : '') + (xrpad ? '+xrpad' : ''),
    head, hands, controllers, sense, pad: pad[0] ?? null, xrpad};
}

// The lines this tree documents for the runtime's scripted devices and for the pad player, as README.md and
// SIM.md give them. Every tool of the device is named through the binary that holds it, by its full path: the
// lab's adb shell has a PATH with sh, toolbox and toybox and little else. Not run on a headset.
const simSum = '$(( {dof}/6 + 2*({controllers}>0) + 4*{hands} + 8*({controllers}==1) + {held}*({controllers}>0) + {xrpad} ))';
const renamed = (value, file) => `"echo ${value} > ${file}.new && /system/bin/toybox chmod 644 ${file}.new && /system/bin/toybox mv -f ${file}.new ${file}"`;
export const simCommands = {
  property: `adb -s {serial} shell /system/bin/toolbox setprop debug.pacific.sim ${simSum}`,
  file: `adb -s {serial} shell ${renamed(simSum, '/data/local/tmp/apptest/sim-mode')}`,
  pad: `adb -s {serial} shell ${renamed('{pad}', '/data/local/tmp/apptest/pad-mode')}`,
  padLog: 'adb -s {serial} shell /system/bin/toybox cat /data/local/tmp/apptest/pad-log',
};

function fill(flag, template, values) {
  for (const key of ['serial', 'package']) if (!/^[\w.:-]*$/.test(values[key])) throw Error(`${key} has characters a command line cannot carry`);
  return template.replace(/\{(\w+)\}/g, (all, key) => {
    if (!Object.hasOwn(values, key)) throw Error(`${flag}: no placeholder {${key}}; there are ${Object.keys(values).map(k => `{${k}}`).join(' ')}`);
    return values[key];
  });
}

// The host command for one state. Placeholders: {state} {dof} (3 or 6) {hands} (0 or 1) {controllers} (0, 1 or 2)
// {held} (16 when the held controllers are PS VR2 Sense, else 0) {xrpad} (128 with +xrpad, else 0)
// {serial} {package}. Every value comes from a fixed set or is checked here, so the line is safe to hand to sh.
// sh runs it on the host, so $(( )) arithmetic over the placeholders is worked out before adb sees it, also inside
// double quotes, which is how a command with a redirection for the device's shell carries a host sum.
export function commandLine(template, state, env) {
  return fill('--device-command', template, {state: state.name, dof: state.head === '6dof' ? 6 : 3, hands: state.hands ? 1 : 0, controllers: state.controllers,
    held: state.sense ? 16 : 0, xrpad: state.xrpad ? 128 : 0, serial: env.serial ?? '', package: env.package ?? ''});
}

// The host command that writes the pad player's mode, or (pad null) the one that reads its log. {pad} is 'off' or
// <device>:<timeline>[:<option>,...] for one pad. It is a subset of what the player's mode file takes: no space,
// so one pad, and nothing a shell reads as its own.
export function padCommandLine(template, pad, env, flag = '--pad-command') {
  if (pad !== null && !/^[a-z0-9:,.=-]+$/.test(pad)) throw Error(`${flag}: {pad} is off or <device>:<timeline>[:<options>] in the characters a-z 0-9 : , . = -, not ${JSON.stringify(pad)}`);
  return fill(flag, template, {...(pad === null ? {} : {pad}), serial: env.serial ?? '', package: env.package ?? ''});
}

// What a pad plays for a state: the device of its token, the timeline of the window and the run's options.
export const padMode = (state, timeline, o = {}) => `${pads[state.pad].device}:${timeline}${o['pad-options'] ? `:${o['pad-options']}` : ''}`;
// The longest line the pad player's mode file takes, in bytes, and the longest mode a run's options can make.
export const padModeBytes = 127;
const padModeLongest = o => Math.max(...Object.keys(pads).flatMap(token => ['full', 'axes'].map(timeline => padMode({pad: token}, timeline, o).length)));

// How long the command back end waits after a pad mode of 'off' for the player's log to show it, and the limit
// of one read of the log while it waits.
const padOffWait = 3000, padOffRead = 5000;
// The longest the host commands of one pad state can take, in seconds: off, the mode, the log and off again at
// the 30 s every host command is given, and the two waits for 'off'.
export const padCommandSeconds = 4 * 30 + 2 * (padOffWait + padOffRead) / 1000;
// The longest the one check of the pad player can take before a run with pad states: off, and the wait for it.
export const padProbeSeconds = 30 + (padOffWait + padOffRead) / 1000;
// Whether a run makes that check: it has a pad command, and one of its states has a game pad.
const probed = (o, states) => !!o['pad-command'] && states.some(s => s.pad);

// Device control: what switches the input state. A back end has a name, a plain statement of what its
// states train, the scripted-input configuration the page starts with, and apply(state, io), which
// returns once the switch was asked for. io has evaluate (in the page), run (a host command line, with the
// number of characters of its output to keep) and pause (ms). For game pads a back end also has pad(line, io),
// which sets the pad mode ('off' or one pad); padLog(io), the pad player's log as text, or null where there is
// none; probe(io), which finds out once whether a pad player answers; and cannot(state, io), the reason this
// back end cannot ask for a state, or null.
// The trainer then checks what the page saw; a back end never vouches for its own effect.
export const deviceControls = {
  'page-script': () => {
    // Sense controllers and game pads are the stand-ins of pages/fixtures/virtual-pads.js, which takes both in
    // one mode line; the trainer loads it when a state of the run needs it.
    let sense = '', pad = 'off';
    const set = io => io.evaluate(`globalThis.__pacificPads ? __pacificPads.mode(${JSON.stringify([sense, pad === 'off' ? '' : pad].filter(Boolean).join(' ') || 'off')}) : null`);
    return {
      name: 'page-script',
      trains: 'Page script only. xr-input.js makes the input sources, hand joints and head movement inside the page, so these states ' +
        'train the engines\' handling of them and the browser code the engines then call (script bindings, WebGL, WebGPU). They train ' +
        'no browser C++ input code: not the OpenXR input and hand-tracking paths in device/vr, not the XRInputSource, XRHand and ' +
        'Gamepad objects of the browser, not its reference-space arithmetic for a moving head. A PS VR2 Sense or a game pad of a ' +
        'state is a page-script stand-in too (pages/fixtures/virtual-pads.js): it runs no gamepad provider, no mapping and no kernel driver.',
      standIn: 'pages/fixtures/virtual-pads.js',
      input: {mode: 'replace', controllers: 0, hands: false, head: '3dof'},
      async apply(state, io) {
        await io.evaluate(`void Object.assign(__pacificInput.config, ${JSON.stringify({controllers: state.sense ? 0 : state.controllers, hands: state.hands, head: state.head})})`);
        // Told again for every Sense state and once after the last: a new page load starts the stand-ins at off.
        const want = !state.sense ? '' : state.controllers === 1 ? 'sense:full:one' : 'sense';
        if (want || sense) { sense = want; await set(io); }
      },
      async pad(line, io) { padCommandLine('{pad}', line, {}); pad = line; return `page script: ${await set(io)}`; },
      padLog: async () => null,
      probe: async () => null,
      async cannot(state, io) {
        if (state.xrpad) return 'the page-script back end has no stand-in for a gamepad in the runtime\'s gamepad role';
        return (state.sense || state.pad) && !await io.evaluate('!!globalThis.__pacificPads') ? 'the stand-ins of pages/fixtures/virtual-pads.js are not loaded in this page' : null;
      },
    };
  },
  command: (o, env) => {
    const template = o['device-command'], padTemplate = o['pad-command'];
    let down = null;
    const readLog = (io, timeout) => io.run(padCommandLine(o['pad-log-command'], null, env, '--pad-log-command'), 1 << 19, timeout);
    // The player removes the pads of the mode before, and only then starts its log again with the line for the
    // new mode (input/padsim/README.md, "What a mode change does, and when"). So after 'off' the trainer waits
    // for that line, for at most padOffWait ms and one log read of padOffRead ms: a pad of the state before is
    // then gone from the kernel before the observer is armed for the next one. A log that never shows the line
    // is not an error here; the state is judged by its own log afterwards.
    // Answers {off: true}, or {off: false} with the last log that was read, or the error of the last read.
    const gone = async io => {
      const now = io.now ?? Date.now;
      let last = {};
      for (const end = now() + padOffWait; now() < end; await io.pause(200)) {
        try { last = {log: padLogOf(readLog(io, padOffRead))}; if (last.log.mode === 'off') return {off: true}; } catch (error) { last = {error}; }
      }
      return {off: false, ...last};
    };
    return {
      name: 'command',
      template, padTemplate, padLogTemplate: o['pad-log-command'] ?? undefined,
      trains: 'Whatever the command changes on the device. The page-script input is switched off (no scripted sources, real ones passed ' +
        'through), so a state counts only when the browser itself reports the sources, joints and head movement the state asks for. ' +
        'With the runtime\'s scripted devices (SIM.md) that is the browser\'s OpenXR input, hand-tracking and pose code; with the pad ' +
        'player (input/padsim) it is the kernel\'s HID drivers, Android\'s input devices and the browser\'s gamepad provider.',
      input: {mode: 'add', controllers: 0, hands: false, head: '3dof', triggerEveryMs: 0, padEveryMs: 0},
      async apply(state, io) {
        const said = io.run(commandLine(template, state, env));
        await io.pause(o['device-settle-ms']);
        return said;
      },
      async pad(line, io) {
        const said = io.run(padCommandLine(padTemplate, line, env));
        return line === 'off' && !(await gone(io)).off ? `${said}${said ? ' ' : ''}(the pad player's log did not show the mode off within ${padOffWait / 1000} s)` : said;
      },
      padLog: async io => readLog(io),
      // One question before the first pad state: write 'off' and look for the player's own line about it, for as
      // long as a pad state's own 'off' waits (a player that still has pads from a run before takes a moment to
      // remove them). The player truncates its log and writes "mode ... line=off" when it reads a mode; a log
      // without that line, or none, means nobody reads the file, and every pad state of the run is then recorded
      // as not run. A player that has stopped since it last read 'off' leaves the same log as one that is
      // running, so this does not find it; its pad states then fail one by one on a log that is for the mode off.
      async probe(io) {
        if (!padTemplate) return null;
        const said = e => String(e.message).split('\n').slice(0, 2).join(' ').slice(0, 200);
        try {
          io.run(padCommandLine(padTemplate, 'off', env));
          const {off, log, error} = await gone(io);
          down = off ? null : `the pad player did not answer: ${error ? said(error) : `its log has ${log?.lines ? `no line for the mode off (${log.lines} lines)` : 'no line'}`}`;
        } catch (e) { down = `the pad player did not answer: ${said(e)}`; }
        return down;
      },
      async cannot(state) {
        if (state.sense && !template.includes('{held}')) return 'the --device-command has no {held} term, so it cannot ask for PS VR2 Sense controllers';
        if (state.xrpad && !template.includes('{xrpad}')) return 'the --device-command has no {xrpad} term, so it cannot put a gamepad in the runtime\'s gamepad role';
        if (state.pad && !padTemplate) return 'no --pad-command: a game pad state needs the pad player on the headset (input/padsim) and the lab hook that starts it';
        return state.pad ? down : null;
      },
    };
  },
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

// An input source that is a gamepad in the runtime's gamepad role, as a browser changed to give one would
// report it: in no hand, not a hand, with buttons.
const roleSource = s => s.handedness === 'none' && !s.hand && s.buttons > 0;

// Why a window of frames does not show the state that was asked for; empty when it does.
// seen is __pacificXR.window(); moved is the head movement, in metres, that tells 6DoF from 3DoF.
export function mismatch(state, seen, moved) {
  const why = [];
  if (!(seen?.frames > 0)) return ['no XR frames'];
  // The observer counts every source with a gamepad and no hand as a controller. In a state with +xrpad one of
  // them may be the runtime's gamepad, where the browser gives it as a source; it is not a held controller, so
  // it is taken out of the number before that is held to the state's. One at most: the role holds one device.
  const controllers = seen.controllers - (state.xrpad && seen.controllers > 0 && sourcesOf(seen).some(roleSource) ? 1 : 0);
  // The number, not only the presence: a 3DoF state has one controller and a 6DoF state two, under every back end.
  if (controllers !== state.controllers) why.push(!controllers ? 'no controller seen' :
    `${controllers} controller${controllers === 1 ? '' : 's'} seen${state.controllers ? `, the state has ${state.controllers}` : ''}`);
  if (state.hands ? seen.hands < 1 : seen.hands > 0) why.push(state.hands ? 'no hand input source seen' : `${seen.hands} hands seen`);
  else if (state.hands && seen.joints < 25) why.push(`the page read ${seen.joints} joint poses in a frame, not 25 or more`);
  if (state.head === '6dof' ? seen.headMoved < moved : seen.headMoved >= moved) why.push(`head moved ${seen.headMoved} m, ${state.head} is ${state.head === '6dof' ? 'at least' : 'under'} ${moved} m`);
  return why;
}

// ----- windows: how long a state is watched, and by which clock -----

// The settings a window is cut from, where a manifest does not give them.
// senseWindowMs: every control of the runtime's Sense script is periodic, the longest period is 10 s with a
// press of 1.5 s, so 12 s hold a whole press of each wherever the window opens (SIM.md). padWindowMs: one pass
// of the pad player's `full` timeline is 20 s, plus 2 s. axesWindowMs: its `axes` timeline is 6 s, plus 2 s.
// padOffMs: the wait after the mode `off`, so that a pad left from the state before is gone before the next
// window opens (the player itself keeps 200 ms between a destroy and the next create).
export const windowDefaults = {frames: 600, settleSeconds: 5, headMovedMetres: 0.05, senseWindowMs: 12000, senseFrames: 60, padWindowMs: 22000,
  axesWindowMs: 8000, padOffMs: 500, senseProfile: 'oculus-touch'};

// The window of one state. phase is where the workload lists the state: 'inline' (inlineStates: on the visible
// page, before the session) or 'session' (states: inside it).
//   no pad, no Sense     m.frames XR frames, as before
//   +sense               m.senseWindowMs, and at least m.senseFrames XR frames in it
//   a pad, inline        m.padWindowMs by the observer's requestAnimationFrame loop; the pad plays `full`
//   a pad, in session    m.axesWindowMs and `axes` (right stick and triggers: no button reaches Android as a key
//                        while the browser does not consume the pad); m.padWindowMs and `full` with
//                        --pads-in-session full. With +sense as well, the longer of the two bounds
// Pad and Sense windows are bounded by time because their scripts are; the frame rate does not stretch them.
export function windowOf(state, phase, m, o = {}) {
  if (phase === 'inline') {
    if (!state.pad || state.hands || state.controllers || state.xrpad)
      throw Error(`${state.name} cannot run on the page before the session: an inline state is 3dof or 6dof and one game pad, since hands, held controllers and the runtime's gamepad exist only in a session`);
    return {phase, clock: 'raf', ms: m.padWindowMs, frames: 0, minFrames: 0, timeline: 'full', pad: padMode(state, 'full', o)};
  }
  const timeline = state.pad ? (o['pads-in-session'] ?? 'axes') : null;
  const ms = Math.max(state.sense ? m.senseWindowMs : 0, !state.pad ? 0 : timeline === 'full' ? m.padWindowMs : m.axesWindowMs);
  return {phase, clock: 'xr', ms, frames: ms ? 0 : m.frames, minFrames: !ms ? m.frames : state.sense ? m.senseFrames : 1, timeline, pad: state.pad ? padMode(state, timeline, o) : null};
}

// The pad player's log (input/padsim/README.md): lines of "<ms> <slot> <device> <event> <fields>", truncated by
// the player each time it reads a mode. What is taken from it is what follows the last "mode" line: the mode
// that was read, the refusals, and for slot 0 the connects and disconnects in order, the ids of the first
// connect, the output reports the kernel sent to the pad, and write errors.
export function padLogOf(text) {
  const all = String(text ?? '').split('\n').map(l => l.trim()).filter(Boolean).map(l => /^(-?\d+) (\S+) (\S+) (\S+) ?(.*)$/.exec(l)).filter(Boolean)
    .map(([, ms, slot, device, event, fields]) => ({ms: Number(ms), slot, device, event, fields}));
  const at = all.findLastIndex(l => l.event === 'mode'), lines = at < 0 ? all : all.slice(at), first = lines.filter(l => l.slot === '0');
  return {lines: all.length, mode: at < 0 ? null : (/(?:^| )line=(.*)$/.exec(all[at].fields)?.[1] ?? null),
    bad: all.filter(l => l.event === 'bad-mode').map(l => l.fields.replace(/^reason=/, '')),
    plugs: first.filter(l => ['connect', 'disconnect'].includes(l.event)).map(l => l.event),
    id: /(?:^| )id=([0-9a-f]{4}:[0-9a-f]{4})/.exec(first.find(l => l.event === 'connect')?.fields ?? '')?.[1] ?? null,
    outputs: first.filter(l => l.event === 'output' || l.event === 'set-report').length,
    errors: lines.filter(l => l.event === 'error').map(l => l.fields), full: all.some(l => l.event === 'log-full')};
}

const sourcesOf = seen => Array.from({length: seen?.sources?.length ?? 0}, (_, i) => seen.sources[i]);
const lacks = (have, want) => want.filter(i => !(have ?? []).includes(i));

// Whether a window shows its state: {why, gaps, recorded}. why lists what is demanded and missing, and a state
// counts only when it is empty. gaps names what is known to be missing on this stack today, so that a build
// which closes one shows as a change in the record: no-vibrator, no-touch-api, no-sensor-api,
// stale-in-session, absent-in-session, not-observed-in-session, no-source-haptics, no-pose-velocity,
// no-grip-pose, no-gamepad-source.
// recorded holds what is written down without being demanded.
//   seen      __pacificXR.window() of the window
//   x.moved   the head movement that tells 6DoF from 3DoF, in metres
//   x.log     the pad player's log as text; null or undefined where the back end has none
//   x.models  how the page shows a model: 'page' (it reports what it drew through __pacificXR.models, as
//             pages/pad-models does), 'registry' (it fetches the profile of an input source), or nothing
//   x.before  the state object of the step before this one in the same session, when that one counted
//   x.changes the inputsourceschange events since the switch to this state
//   x.live    the browser is expected to keep the Gamepad API live in a session (--pads-live)
//   x.session false when the immersive session was no longer running at the end of the window
export function verdict(state, win, seen, x = {}) {
  const why = [], gaps = [], recorded = {}, m = {...windowDefaults, ...x.m}, session = win.phase === 'session', timeout = x.timeout ?? 120;
  if (session) {
    if (!win.ms && !(seen?.frames >= win.frames)) return {why: [`drew ${seen?.frames ?? 0} of ${win.frames} frames in ${timeout} s`], gaps, recorded};
    if (win.ms && !(seen?.frames >= win.minFrames)) why.push(`drew ${seen?.frames ?? 0} XR frames in ${win.ms / 1000} s, not ${win.minFrames} or more`);
    if (x.session === false) why.push('the immersive session ended during the window');
    if (seen?.frames > 0) why.push(...mismatch(state, seen, x.moved ?? m.headMovedMetres));
  } else if (seen?.clock !== 'raf' || !(seen.ticks > 0)) why.push(`no page frames: the observer counted ${seen?.ticks ?? 0} ticks on the clock ${seen?.clock ?? 'none'}, not its own requestAnimationFrame loop`);
  if (state.pad) padVerdict(state, win, seen, x, {why, gaps, recorded});
  if (state.sense && session) senseVerdict(state, seen, x, m, {why, gaps, recorded});
  if (session) {
    // A controller that comes or goes has to show as an inputsourceschange. Demanded for the plain case, a
    // Sense pair (or the one Sense of 3DoF) put in or taken out with nothing else changed and no hands; with
    // hands the hand sources change in the same event and only the numbers are written down. The sources of
    // the events are counted whatever profiles they carried at that moment: the browser may still hold the
    // profile list of the source before (SIM.md, "A switch in Chromium"), and the profiles of the sources that
    // stayed are checked in the window.
    const b = x.before, events = x.changes ?? [], count = key => events.reduce((n, e) => n + (e[key] ?? []).length, 0);
    if (events.length) recorded.sourceChanges = {events: events.length, added: count('added'), removed: count('removed')};
    if (b && b.head === state.head && b.hands === state.hands && !state.hands && b.xrpad === state.xrpad) {
      if (state.sense && !b.controllers && count('added') < state.controllers)
        why.push(`the switch added ${count('added')} input sources by inputsourceschange, not ${state.controllers}`);
      if (b.sense && !state.controllers && count('removed') < b.controllers)
        why.push(`the switch removed ${count('removed')} input sources by inputsourceschange, not ${b.controllers}`);
    }
    // A gamepad in the runtime's gamepad role is no input source in a browser without the change for it.
    if (state.xrpad && !sourcesOf(seen).some(roleSource)) gaps.push('no-gamepad-source');
  }
  return {why, gaps, recorded};
}

function padVerdict(state, win, seen, x, {why, gaps, recorded}) {
  const p = pads[state.pad], want = `${p.vendor}:${p.product}`, session = win.phase === 'session', g = seen?.pads ?? {};
  // The device's side: the player read this mode, refused nothing and plugged the pad as the timeline says.
  if (x.log !== null && x.log !== undefined) {
    const log = padLogOf(x.log), plugs = win.timeline === 'axes' ? ['connect', 'disconnect'] : ['connect', 'disconnect', 'connect'];
    recorded.padLog = {lines: log.lines, mode: log.mode, plugs: log.plugs, id: log.id, outputs: log.outputs, ...(log.full ? {full: true} : {})};
    if (log.mode !== win.pad) why.push(`the pad player's log is for the mode ${log.mode ?? 'none'}, not ${win.pad}`);
    if (log.bad.length) why.push(`the pad player refused the mode: ${log.bad.join(', ')}`);
    if (log.errors.length) why.push(`the pad player could not write: ${log.errors.join(', ').slice(0, 120)}`);
    if (log.plugs.join() !== plugs.join()) why.push(`the pad player's log has ${log.plugs.join(', ') || 'no connect'}, not ${plugs.join(', ')}`);
    if (log.id && log.id !== want) why.push(`the pad player connected ${log.id}, not ${want}`);
  } else recorded.padLog = null;
  if (!g.armed) { why.push('the observer was not armed for the Gamepad API'); return; }
  if (g.haptics && !g.haptics.actuator) gaps.push('no-vibrator');
  if (g.touches && g.touches.api === null) gaps.push('no-touch-api');
  if (g.sensors && g.sensors.api === null) gaps.push('no-sensor-api');
  recorded.haptics = g.haptics ? {calls: g.haptics.calls, complete: g.haptics.complete, rejected: g.haptics.rejected} : null;
  if (state.pad === 'ds4') recorded.pointer = g.pointer ?? null;
  const at = (g.seen ?? []).flatMap((pad, i) => pad.vendor === p.vendor && pad.product === p.product ? [i] : []);
  const others = (g.seen ?? []).filter((pad, i) => !at.includes(i)).map(pad => `${pad.vendor}:${pad.product}`);
  if (others.length) recorded.otherPads = others;
  // What the timeline moves, as a page reads it: `full` every stick, all sixteen common buttons with the triggers
  // part-way, and the pad's own extra buttons; `axes` the right stick and the triggers.
  const full = win.timeline !== 'axes', sys = /(^|:|,)sys(,|$)/.test(win.pad);
  const moves = {axes: full ? [0, 1, 2, 3] : [2, 3], pressed: full ? [...Array(16).keys(), ...(sys ? [16] : []), ...(p.extra ?? [])] : [], between: [6, 7]};
  const layout = (pad, c) => [
    ...(pad.mapping !== p.mapping ? [`mapping ${JSON.stringify(pad.mapping)}, not ${JSON.stringify(p.mapping)}`] : []),
    ...(!p.buttons.includes(pad.buttons) ? [`${pad.buttons} buttons, not ${p.buttons.join(' or ')}`] : []),
    ...(pad.axes !== p.axes ? [`${pad.axes} axes, not ${p.axes}`] : []),
    ...(lacks(c?.axes, [...moves.axes, ...(full ? p.extraAxes ?? [] : [])]).length ? [`axes ${lacks(c?.axes, [...moves.axes, ...(full ? p.extraAxes ?? [] : [])]).join(', ')} did not move`] : []),
    ...(lacks(c?.pressed, moves.pressed).length ? [`buttons ${lacks(c?.pressed, moves.pressed).join(', ')} were not seen pressed`] : []),
    ...(lacks(c?.between, moves.between).length ? [`buttons ${lacks(c?.between, moves.between).join(', ')} were not seen between 0 and 1`] : [])];
  if (session) {
    // Inside a session the browser at the pin is not expected to give the page a live pad, and an unconsumed
    // button becomes a key. What was seen is written down; with --pads-live it is demanded.
    recorded.inSession = g.inSession ?? null;
    recorded.keys = g.keys ?? {};
    // No value: the observer had no XR frame while it was armed, so it did not look. That is not a pad the
    // browser withheld, and it has its own name.
    if (g.inSession === 'stale') gaps.push('stale-in-session');
    else if (g.inSession === 'absent') gaps.push('absent-in-session');
    else if (g.inSession !== 'live') gaps.push('not-observed-in-session');
    if (!x.live) return;
    if (g.inSession !== 'live') why.push(`the Gamepad API was ${g.inSession ?? 'not sampled'} in the session, not live`);
    if (Object.keys(g.keys ?? {}).length) why.push(`pad input arrived as keys: ${Object.keys(g.keys).join(', ')}`);
    if (at.length !== 1) why.push(`${at.length || 'no'} pad ${want} seen in the session`);
    else if (p.predicted) { const odd = layout(g.seen[at[0]], g.changed?.[at[0]]); if (odd.length) recorded.notAsPredicted = odd; }
    else why.push(...layout(g.seen[at[0]], g.changed?.[at[0]]).map(t => `pad ${want}: ${t}`));
    return;
  }
  if (at.length !== 1) { why.push(at.length ? `${at.length} pads ${want} seen, not one` : `no pad ${want} seen${others.length ? ` (seen: ${others.join(', ')})` : ''}`); return; }
  const pad = g.seen[at[0]], wrong = layout(pad, g.changed?.[at[0]]);
  const did = g.changed?.[at[0]] ?? {};
  recorded.pad = {id: pad.id, mapping: pad.mapping, buttons: pad.buttons, axes: pad.axes, moved: did.axes ?? [], pressed: did.pressed ?? [], between: did.between ?? []};
  if (p.predicted) { if (wrong.length) recorded.notAsPredicted = wrong; } else why.push(...wrong.map(t => `pad ${want}: ${t}`));
  const e = g.events ?? {};
  if (e.gamepadconnected !== 2 || e.gamepaddisconnected !== 1)
    why.push(`${e.gamepadconnected ?? 0} gamepadconnected and ${e.gamepaddisconnected ?? 0} gamepaddisconnected events, not two and one`);
  if (x.models === 'page' && !(seen.models ?? []).some(model => model.kind === 'pad' && model.drawn && model.key === p.family))
    why.push(`the page drew no ${p.family} model for the pad`);
}

function senseVerdict(state, seen, x, m, {why, gaps, recorded}) {
  const sources = sourcesOf(seen), hands = state.controllers === 2 ? ['left', 'right'] : ['right'];
  recorded.sense = [];
  for (const hand of hands) {
    const mine = sources.filter(s => s.profiles?.[0] === m.senseProfile && s.handedness === hand);
    if (!mine.length) { why.push(`no ${hand} input source with the profile ${m.senseProfile} (seen: ${sources.map(s => `${s.handedness} ${s.profiles?.[0] ?? 'no profile'}`).join(', ') || 'none'})`); continue; }
    // Trigger, squeeze, the two face buttons and the thumbstick, where Chromium puts them for a source it
    // reports as a Touch: buttons 0, 1, 4 and 5, axes 2 and 3. A source object that was replaced during the
    // window leaves two entries, so the one that shows most is judged.
    const wrongOf = s => [
      ...lacks(s.changed?.pressed, [0, 1, 4, 5]).map(i => `${hand}: ${{0: 'trigger', 1: 'squeeze', 4: 'lower face button', 5: 'upper face button'}[i]} (button ${i}) was not seen pressed`),
      ...(lacks(s.changed?.axes, [2, 3]).length ? [`${hand}: the thumbstick (axes ${lacks(s.changed?.axes, [2, 3]).join(', ')}) did not move`] : []),
      // The grip moves in 3DoF as well: the runtime's script waves a controller 0.05 m each way about its place
      // in front of the viewer, and in 6DoF the head's path adds to that (read: pacific_sim.cpp:140-148). A page
      // that asked for no grip pose has none to show, which is a named gap below and not a failure.
      ...(s.pose?.gripMoved !== null && s.pose?.gripMoved !== undefined && !(s.pose.gripMoved > 0.02) ? [`${hand}: the grip moved ${s.pose.gripMoved} m, not more than 0.02 m`] : [])];
    const s = mine.reduce((best, c) => wrongOf(c).length < wrongOf(best).length ? c : best);
    why.push(...wrongOf(s));
    recorded.sense.push({handedness: hand, profiles: s.profiles, mapping: s.mapping, buttons: s.buttons, axes: s.axes, changed: s.changed, pose: s.pose, hapticActuators: s.hapticActuators});
    if (s.pose?.gripMoved === null || s.pose?.gripMoved === undefined) gaps.push('no-grip-pose');
    if (s.pose?.angularVelocityMax === null || s.pose?.angularVelocityMax === undefined) gaps.push('no-pose-velocity');
    if (!s.hapticActuators) gaps.push('no-source-haptics');
    const models = seen.models ?? [];
    if (x.models === 'page' && !models.some(model => model.kind === 'source' && model.drawn && s.profiles.includes(model.key))) why.push(`${hand}: the page drew no model for the source`);
    if (x.models === 'registry' && !models.some(model => model.from === 'registry' && s.profiles.includes(model.key))) why.push(`${hand}: the page fetched no profile of the source from its registry`);
  }
  const unique = [...new Set(gaps)];
  gaps.length = 0; gaps.push(...unique);
}

// One state from the switch to the verdict: the step of a record. Used for the states of the matrix plan, inside
// the session and on the page before it, and for the state steps of an external app.
//   x.control  the device back end          x.io      {evaluate, pause, run, now}
//   x.m        the window settings          x.o       the parsed command line
//   x.models, x.before  as verdict() takes them
//   x.note     async state => text added to the reason of a state that did not settle
// Order of a pad window, so that the connect, the first press and the first stick circle fall inside it: the
// device state and its settle as for any state; pad mode off; arm the observer and restart its window; the
// pad mode, which is time 0 of the timeline; the bound; read the window; read the player's log, which the next
// mode would truncate; off; disarm. A state without a pad never touches the pad mode or the Gamepad API.
export async function stateWindow(state, phase, x) {
  const {control, io, o} = x, m = {...windowDefaults, ...x.m}, now = io.now ?? Date.now, win = windowOf(state, phase, m, o);
  if (x.window?.ms) Object.assign(win, {ms: x.window.ms, frames: 0, minFrames: Math.min(win.minFrames, m.senseFrames)});
  if (x.window?.frames) Object.assign(win, {ms: 0, frames: x.window.frames, minFrames: x.window.frames});
  const step = {state: state.name, ...(phase === 'inline' ? {phase} : {}),
    wanted: {head: state.head, hands: state.hands, controllers: state.controllers, ...(state.sense ? {held: 'sense'} : {}), ...(state.pad ? {pad: win.pad} : {}), ...(state.xrpad ? {xrpad: true} : {})},
    window: win.ms ? {ms: win.ms, clock: win.clock, ...(win.minFrames > 1 ? {minFrames: win.minFrames} : {})} : {frames: win.frames}, frames: 0, counted: false};
  const cannot = await control.cannot(state, io);
  if (cannot) { step.reason = `not run: ${cannot}`; return step; }
  if ((state.sense || state.pad) && control.standIn) step.standIn = control.standIn;
  const said = await control.apply(state, io);
  if (said) step.command = said;
  const changes = [], keep = seen => { changes.push(...(seen?.sources?.changes ?? [])); return seen; };
  if (phase === 'session') {
    // The switch has to show before frames are counted for it. A state the device cannot enter costs the settle time, not the frames.
    const settleEnd = now() + m.settleSeconds * 1000;
    let why = ['not looked at'];
    keep(await io.evaluate('__pacificXR.window()'));
    while (why.length && now() < settleEnd) {
      await io.pause(700);
      // Over 0.7 s the scripted head path moves at least 0.05 m; a fifth of the threshold tells moving from still.
      why = mismatch(state, keep(await io.evaluate('__pacificXR.window()')), m.headMovedMetres / 5);
    }
    if (why.length) { step.reason = `not entered within ${m.settleSeconds} s: ${why.join('; ')}${await x.note?.(state) ?? ''}`; return step; }
  }
  const selects = () => io.evaluate('globalThis.__pacificInput ? __pacificInput.stats.select : 0');
  let t0, before, log;
  try {
    if (state.pad) {
      step.pad = {mode: win.pad};
      await control.pad('off', io);
      await io.pause(m.padOffMs);
      step.pad.armed = !!await io.evaluate('__pacificXR.pads(true)');
    }
    t0 = now(); before = await selects();
    keep(await io.evaluate('__pacificXR.window()'));
    if (state.pad) step.pad.said = await control.pad(win.pad, io);
    if (win.ms) await io.pause(Math.max(0, win.ms - (now() - t0)));
    else for (const limit = t0 + o['state-timeout'] * 1000; await io.evaluate('__pacificXR.window(false).frames') < win.frames && now() < limit;) await io.pause(400);
    step.seen = keep(await io.evaluate('__pacificXR.window()'));
    // A log that cannot be read is an empty one: the state then fails on the mode line it lacks.
    if (state.pad) log = await control.padLog(io).catch(e => { step.pad.logError = String(e.message).split('\n').slice(0, 2).join(' ').slice(0, 200); return ''; });
  } finally {
    // Whatever ended the window, no pad is left playing and the observer stops polling the Gamepad API.
    if (state.pad) {
      await control.pad('off', io).catch(e => { step.pad.off = String(e.message).split('\n')[0]; });
      await io.evaluate('void __pacificXR.pads(false)').catch(() => {});
    }
  }
  Object.assign(step, {frames: step.seen.frames, ...(phase === 'inline' ? {ticks: step.seen.ticks} : {}), seconds: +((now() - t0) / 1000).toFixed(1), selects: await selects() - before});
  if (typeof log === 'string') step.pad.log = log.trimEnd().split('\n').slice(0, 200).join('\n').slice(0, 16384);
  const running = phase === 'session' ? await io.evaluate('!!__pacificXR.status.session') : undefined;
  const {why, gaps, recorded} = verdict(state, win, step.seen, {m, moved: m.headMovedMetres, log, models: x.models, before: x.before, changes, live: o['pads-live'], session: running, timeout: o['state-timeout']});
  if (gaps.length) step.gaps = gaps;
  if (Object.keys(recorded).length) step.recorded = recorded;
  if (why.length) step.reason = why.join('; '); else step.counted = true;
  return step;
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
// narrowed: --states was given, and then every list of states, a workload's own included, is cut down to it.
export function matrixOf(manifest, o) {
  const m = manifest.matrix;
  if (!m || o.external || o.plan !== m.plan) return null;
  return {...windowDefaults, ...m, frames: o.frames ?? m.frames, states: (o.states ?? m.states).map(stateOf), narrowed: !!o.states};
}

// The page loads of a matrix run, in order. An engine page marked multiview "try" is loaded with the
// multiview switch; the trainer adds the plain load afterwards only if that one really ran with multiview.
// states are stepped inside the session: a workload's own list in its own order (a state may be there twice:
// Sense controllers put in, taken out and put in again is three states), or the matrix's. inline are the
// workload's inlineStates, which run on the visible page before the session and are pad states.
export function cells(runs, m) {
  return runs.map(w => {
    const named = list => list.map(stateOf).filter(s => !m.narrowed || m.states.some(x => x.name === s.name));
    const states = w.states ? named(w.states) : m.states, inline = named(w.inlineStates ?? []);
    try { for (const s of inline) windowOf(s, 'inline', m); } catch (e) { throw Error(`${w.id}: ${e.message}`); }
    const own = !w.enter, query = [own ? m.query : '', w.multiview === 'try' ? m.multiviewQuery : ''].filter(Boolean).join('&');
    return {id: w.id, workload: w, own, states, inline, multiview: w.multiview === 'try' || w.multiview === 'page',
      page: w.page + (query ? (w.page.includes('?') ? '&' : '?') + query : '')};
  });
}
export const cellName = (w, multiview) => `${w.engine} / ${w.api} / ${multiview ? 'multiview' : 'no multiview'}`;

// Runs for a plan: every manifest entry in it that the trainer can serve itself.
export function select(manifest, o) {
  if (o.external) return [external(o.external)];
  const ids = o.only ?? (Object.hasOwn(manifest.plans, o.plan) ? manifest.plans[o.plan] : null);
  if (!ids) throw Error(`no plan ${o.plan}`);
  return ids.map(id => {
    const w = manifest.workloads.find(w => w.id === id);
    if (!w) throw Error(`no workload ${id}`);
    if (!w.page) throw Error(`${id} is not served by this trainer: ${w.note || 'see workloads.json'}`);
    if (w.enter && !matrixOf(manifest, o)) throw Error(`${id} is driven only by the matrix plan: add --plan ${manifest.matrix?.plan}`);
    return w;
  });
}

// The same for a matrix run. Each state may take its settle time and its limit: the frame timeout for a state
// counted in frames, the window itself for a state bounded by time, and for a pad state four host commands of
// up to 30 s each besides. A page marked multiview "try" may be loaded twice; its inline states run on the first
// load only. expectedSeconds is the part spent in windows, at two frame rates, without the loads and settles:
// the number to plan a session by. timedWindows is the part of it that no frame rate changes. before is the
// same sum without the pad and Sense states, each remaining state once per page: the matrix as it was before
// those states existed. A run with a pad command and a pad state also makes the one check of the pad player
// before its first page (padPlayerCheck).
export function matrixBudget(list, m, o) {
  const settle = m.settleSeconds + o['device-settle-ms'] / 1000 + 5, padCommands = padCommandSeconds + m.padOffMs / 1000;
  const limit = (state, phase) => {
    const win = windowOf(state, phase, m, o);
    return (phase === 'inline' ? o['device-settle-ms'] / 1000 + 5 : settle) + (win.ms ? win.ms / 1000 : o['state-timeout']) + (state.pad ? padCommands : 0);
  };
  const perRun = list.map(c => {
    const loads = c.workload.multiview === 'try' ? 2 : 1, states = c.states.length, timed = c.states.filter(s => windowOf(s, 'session', m, o).ms);
    return {id: c.id, loads, load: c.workload.ready?.timeoutSeconds ?? (c.own ? 180 : 60), enter: 60, states, perState: settle + o['state-timeout'],
      ...(timed.length ? {timedStates: timed.length} : {}), statesSeconds: +c.states.reduce((n, s) => n + limit(s, 'session'), 0).toFixed(1),
      ...(c.inline.length ? {inlineStates: c.inline.length, inlineSeconds: +c.inline.reduce((n, s) => n + limit(s, 'inline'), 0).toFixed(1)} : {}), collect: 110};
  });
  const check = probed(o, list.flatMap(c => [...c.inline, ...c.states])) ? padProbeSeconds : 0;
  const worst = 15 + check + perRun.reduce((n, r) => n + r.loads * (r.load + r.enter + r.statesSeconds + r.collect) + (r.inlineSeconds ?? 0), 0) + (o.dump ? 300 : 0) + (o.pull ? 120 : 0) + 30;
  const windows = list.flatMap(c => [...c.inline.map(s => windowOf(s, 'inline', m, o)), ...c.states.map(s => windowOf(s, 'session', m, o))]);
  const frames = windows.reduce((n, w) => n + w.frames, 0), timed = windows.filter(w => w.ms), seconds = timed.reduce((n, w) => n + w.ms, 0) / 1000;
  const old = list.reduce((n, c) => n + new Set(c.states.filter(s => !s.pad && !s.sense).map(s => s.name)).size, 0) * m.frames;
  const at = (count, more = 0) => ({at72Hz: Math.round(count / 72 + more), at30Hz: Math.round(count / 30 + more)});
  return {worstCaseSeconds: Math.ceil(worst), perRun, ...(check ? {padPlayerCheck: check} : {}), afterSignalSeconds: 45, pageLoads: {least: list.length, most: perRun.reduce((n, r) => n + r.loads, 0)},
    framesPerState: m.frames, countedFrames: frames, timedWindows: {windows: timed.length, inline: windows.filter(w => w.phase === 'inline').length, seconds},
    expectedSeconds: at(frames, seconds), before: {countedFrames: old, expectedSeconds: at(old)},
    note: 'worst case: every load, settle, state and pad command runs to its limit. expectedSeconds: counted frames and timed windows only, one load per page, ' +
      'loads and settles not included. timedWindows: windows bounded by time, of which inline are on the page before the session. before: the same without the pad and Sense states'};
}

// Writes the host clock time of a mark into a record's marks and returns the name it was written under. A
// name that is there already gets a number, so a state that a page runs more than once keeps every time:
// "6dof+sense", then "6dof+sense #2".
export function markAs(marks, name, now = Date.now()) {
  let key = name;
  for (let n = 2; Object.hasOwn(marks, key); n++) key = `${name} #${n}`;
  marks[key] = now;
  return key;
}

// The scripts a page load is given before its own, in the order they run: the emulated runtime of a desktop
// run, the scripted input's settings and the scripted input, the stand-ins for Sense controllers and game pads
// (after xr-input.js, which would hide their sources as real ones), an external app's probe, the observer
// (after all of those, so that it sees what the page sees: the scripted sources and the moved head included)
// and a diagnostic script.
export const pageScripts = ({iwer = '', config = '', shim = '', standIn = '', probe = '', observer = '', injected = ''}) =>
  [iwer, config, shim, standIn, probe ?? '', observer, injected].join('\n');

// Whether an external run passes. The app reports nothing itself, so it is judged by what the session was
// fed: frames, the app's own check, and the poses and a select of the page script. With state steps the input
// may be the device's, and then the page script feeds no pose and no select at all: each state step has to
// count instead, which holds the page to having seen the sources, joints and head movement of the state.
export const externalOk = (input, checked, states) =>
  input.frames > 0 && !!checked && (states?.length ? states.every(s => s.counted) : input.poses > 0 && input.select > 0);

// Whether a page load outside the matrix needs the hand-tracking site permission: the page is asked for hands in
// its address (ours: hands=1, also through --query), an app's scripted input has them, or one of an app's state
// steps does. The permission is not the feature: the app still has to ask for 'hand-tracking' with its session.
export const handsWanted = (w, query) => /(^|[?&])hands=1(&|$)/.test(`${w.page.split('?')[1] ?? ''}&${query ?? ''}`) || !!w.input?.hands ||
  (w.steps ?? []).some(step => step.state !== undefined && stateOf(step.state).hands);

// The scripted input an external app starts with: what its description says. With state steps under the
// command back end the input is the device's, so the page script starts with no source of its own and hides
// no real one, unless the description says otherwise.
export const externalInput = (w, control) =>
  (w.steps ?? []).some(step => step.state !== undefined) && control.name === 'command' ? {...control.input, ...w.input} : w.input ?? null;

// The longest the command can take, in seconds, from the limits it applies to itself.
// m: the window settings, for the state steps of an external app. Such a step may take its settle time and its
// window (or the frame timeout), and four host commands of up to 30 s when it has a game pad; the steps of a
// run are counted on top of the measured seconds, although a short one falls inside them. With a pad command
// and a step that has a game pad, the one check of the pad player before the first page is counted as well.
export function budget(runs, o, m = windowDefaults) {
  // Three reads of 30 s, 20 s to end the session, two page calls of 30 s, and the report.
  const enter = 60, collect = 3 * 30 + 20 + 2 * 30 + (o.report ? 10 : 0), cleanup = 30;
  const stepSeconds = step => {
    const state = stateOf(step.state), win = windowOf(state, 'session', m, o), ms = step.ms ?? (step.frames ? 0 : win.ms);
    return m.settleSeconds + (o['device-settle-ms'] ?? 0) / 1000 + 5 + (ms ? ms / 1000 : o['state-timeout'] ?? 120) + (state.pad ? padCommandSeconds + m.padOffMs / 1000 : 0);
  };
  const perRun = runs.map(w => {
    const steps = (w.steps ?? []).filter(step => step.state !== undefined);
    return {id: w.id, load: w.ready?.timeoutSeconds ?? 180, enter, measured: o.seconds, ...(steps.length ? {stateSteps: steps.length, stateSeconds: +steps.reduce((n, step) => n + stepSeconds(step), 0).toFixed(1)} : {}), collect};
  });
  const check = probed(o, runs.flatMap(w => (w.steps ?? []).filter(step => step.state !== undefined).map(step => stateOf(step.state)))) ? padProbeSeconds : 0;
  const worst = 15 + check + perRun.reduce((n, r) => n + r.load + r.enter + r.measured + (r.stateSeconds ?? 0) + r.collect, 0) + (o.dump ? 300 : 0) + (o.pull ? 120 : 0) + cleanup;
  return {worstCaseSeconds: Math.ceil(worst), perRun, ...(check ? {padPlayerCheck: check} : {}), afterSignalSeconds: 45,
    note: 'measured starts when the immersive session starts; load and enter come before it'};
}

async function main() {
  const o = parse(process.argv.slice(2));
  const manifest = JSON.parse(fs.readFileSync(o.manifest, 'utf8'));
  const runs = select(manifest, o), matrix = matrixOf(manifest, o), queue = matrix ? cells(runs, matrix) : [];
  // The window settings for the state steps of an external app: the manifest's, as the matrix has them.
  const settings = {...windowDefaults, ...manifest.matrix, frames: o.frames ?? manifest.matrix?.frames ?? windowDefaults.frames};
  console.log(JSON.stringify({t: Date.now(), budget: matrix ? matrixBudget(queue, matrix, o) : budget(runs, o, settings)}));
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
    // Device control, for the input states of the matrix and for the state steps of an external app.
    const control = deviceControls[o.device](o, {serial, package: pkg});
    const io = {evaluate: (...a) => evaluate(...a), pause,
      run: (line, keep = 300, timeout = 30000) => execFileSync('sh', ['-c', line], {encoding: 'utf8', timeout, maxBuffer: 1 << 24}).trim().slice(0, keep)};
    const observer = fs.readFileSync(path.join(here, 'pages/xr-status.js'), 'utf8');
    // What is added to the reason of a hands state that was not entered: why the session has no hands, where that is known.
    // The session's own list of features says so under either back end; the scripted input says so for its own hands.
    const handsNote = record => async state => !state.hands ? '' :
      (await evaluate('(g => !!globalThis.__pacificInput?.handsRefused || (!!g && !g.includes("hand-tracking")))(globalThis.__pacificXR?.status.granted)').catch(() => false) ? ' (the session was not granted hand-tracking)' : '') +
      (record.permissions?.refused ? ` (the browser did not take the hand-tracking permission: ${record.permissions.refused})` : '');
    const asked = matrix ? queue.flatMap(c => [...c.inline, ...c.states]) : runs.flatMap(w => (w.steps ?? []).filter(step => step.state !== undefined).map(step => stateOf(step.state)));
    // The page-script back end has its Sense controllers and game pads from a stand-in script. It goes in after
    // xr-input.js, which would hide its sources as real ones, and before the observer, which is to see them.
    const standIn = control.standIn && asked.some(s => s.sense || s.pad) ? fs.readFileSync(path.join(here, control.standIn), 'utf8') : '';
    if (asked.some(s => s.pad)) {
      const down = await control.probe(io);
      if (control.padTemplate) out({padPlayer: {answers: !down, ...(down ? {reason: down} : {})}});
    }
    if (matrix) {
      out({matrix: {frames: matrix.frames, states: matrix.states.map(s => s.name),
        windows: {senseWindowMs: matrix.senseWindowMs, senseFrames: matrix.senseFrames, padWindowMs: matrix.padWindowMs, axesWindowMs: matrix.axesWindowMs,
          padsInSession: o['pads-in-session'], padOptions: o['pad-options'], padsLive: o['pads-live']},
        device: {name: control.name, template: control.template, padTemplate: control.padTemplate, padLogTemplate: control.padLogTemplate, trains: control.trains},
        input: {...control.input, ...matrix.input, ...o.input},
        // Only readable when the browser was started with --enable-automation; the flags are in README.md.
        commandLine: await call('Browser.getBrowserCommandLine').then(r => r.arguments, e => `not readable: ${e.message}`)}});
      const reading = `(() => { const x = globalThis.__pacificWorkload?.status, s = globalThis.__pacificXR?.status, i = globalThis.__pacificInput;
        return {page: x?.xr ? {...x.xr, seen: undefined} : null, seen: s ? {...s} : null, input: i ? {...i.stats} : null, handsRefused: !!i?.handsRefused,
          status: x ? {...x, xr: undefined} : null}; })()`;
      while (queue.length && !stopping) {
        const c = queue.shift(), w = c.workload, base = `http://${w.host || '127.0.0.1'}:${sitePort}`;
        const record = {id: c.id, page: c.page, frames: matrix.frames, device: control.name, requested: {api: w.api, multiview: c.multiview}, states: []};
        // A state that a page runs more than once is marked each time: "6dof+sense", then "6dof+sense #2".
        const marks = record.marks = {}, mark = name => out({id: c.id, mark: markAs(marks, name)});
        let script, entered = false;
        const leave = limit => evaluate(c.own ? '__pacificWorkload.exitXR()' : '__pacificInput.end()', false, limit).catch(e => { record.exit = e.message; });
        try {
          // Hand joints need the hand-tracking site permission as well as the page's request for the feature.
          record.permissions = await grant(call, base, c.states.some(s => s.hands));
          const config = `globalThis.__pacificInputConfig = ${JSON.stringify({...control.input, ...matrix.input, ...w.input, ...o.input})};`;
          script = (await page('Page.addScriptToEvaluateOnNewDocument', {source: pageScripts({iwer, config, shim, standIn, observer, injected})})).identifier;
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
            const x = {control, io, m: matrix, o, models: w.models};
            // Pad states on the visible page, before the session: a browser gives a page its game pads there.
            for (const state of c.inline) {
              if (stopping) break;
              record.states.push(await stateWindow(state, 'inline', x));
              mark(`${state.name} inline`);
            }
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
            const note = handsNote(record);
            let before = null;
            for (const state of c.states) {
              if (stopping) break;
              const step = await stateWindow(state, 'session', {...x, note, before});
              record.states.push(step);
              // What the next state is compared with when a controller comes or goes: only a state that was really there.
              before = step.counted ? state : null;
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
          queue.unshift({...c, inline: [], multiview: false, workload: {...w, multiview: undefined}, page: c.page.replace(new RegExp(`[?&]${matrix.multiviewQuery}$`), '')});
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
        const named = s => s.phase === 'inline' ? `${s.state} inline` : s.state;
        summary.push({id: c.id, cell: record.cell ?? cellName(w, c.multiview), counted: record.states.filter(s => s.counted).map(s => `${named(s)}:${s.phase === 'inline' ? s.ticks : s.frames}`),
          notCounted: missed.map(s => `${named(s)}: ${s.reason}`), ...(record.notValid ? {notValid: record.notValid} : {}), ...(record.error ? {error: record.error} : {}),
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
      const marks = record.marks = {}, mark = name => out({id: w.id, mark: markAs(marks, name)});
      // Babylon's stock XR button only appears on https or on the host name localhost.
      const base = `http://${w.host || '127.0.0.1'}:${sitePort}`;
      let script;
      try {
        // A page that is asked for hands in its address, or an app whose scripted input or state steps have them, needs the hand-tracking permission too.
        record.permissions = await grant(call, base, handsWanted(w, o.query));
        const input = w.external ? externalInput(w, control) : w.input;
        const config = input ? `globalThis.__pacificInputConfig = ${JSON.stringify(input)};` : '';
        if (w.external && input !== w.input) record.input0 = input;
        // An external app gets the observer too: a state step is judged by what the observer saw. Our own pages load it themselves.
        script = (await page('Page.addScriptToEvaluateOnNewDocument', {source: pageScripts({iwer, config, shim, probe: w.probe, injected, ...(w.external ? {standIn, observer} : {})})})).identifier;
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
          let before = null;
          for (const step of w.steps ?? []) {
            if (step.state !== undefined) {
              // An input state of the matrix inside the app's session: the same switch, window and verdict.
              const state = stateOf(step.state), done = await stateWindow(state, 'session', {control, io, m: settings, o, models: w.models, before, window: {ms: step.ms, frames: step.frames}, note: handsNote(record)});
              (record.states ??= []).push(done);
              before = done.counted ? state : null;
              mark(`state ${state.name}`);
            }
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
          record.ok = externalOk(record.input, checked, record.states);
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
