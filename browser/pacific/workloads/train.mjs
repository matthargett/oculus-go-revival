// SPDX-License-Identifier: BSD-3-Clause
// Drive the staged workload pages on the headset's Chromium over DevTools,
// with the scripted controller, then flush and pull PGO profiles.
// Use only in the disposable RAM-boot lab: it grants the VR permission to the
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
// The first line printed is the longest the whole command can take. Size any
// watchdog from it, or from --budget, which prints it and exits. --seconds is
// only the part after the immersive session starts; loading comes before it.
// SIGTERM, SIGINT or SIGHUP end the run early: the record is still written,
// the session ended and the ports and the permission undone, and the exit
// code is 2. Further signals are ignored while that happens.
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
    'inject-config': null, manifest: path.join(here, 'workloads.json')};
  for (let i = 0; i < argv.length; i++) {
    const a = argv[i];
    if (a === '--dump') o.dump = true;
    else if (a === '--budget') o.budget = true;
    else if (['--plan', '--seconds', '--only', '--pull', '--manifest', '--external', '--inject', '--inject-config', '--report', '--query'].includes(a) && i + 1 < argv.length) o[a.slice(2)] = argv[++i];
    else throw Error(`unknown argument ${a}`);
  }
  o.seconds = Number(o.seconds);
  if (!(o.seconds >= 5 && o.seconds <= 900)) throw Error('--seconds must be 5..900');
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

// Runs for a plan: every manifest entry in it that the trainer can serve itself.
export function select(manifest, o) {
  if (o.external) return [external(o.external)];
  const ids = o.only ?? manifest.plans[o.plan];
  if (!ids) throw Error(`no plan ${o.plan}`);
  return ids.map(id => {
    const w = manifest.workloads.find(w => w.id === id);
    if (!w) throw Error(`no workload ${id}`);
    if (!w.page) throw Error(`${id} is not served by this trainer: ${w.note || 'see workloads.json'}`);
    return w;
  });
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
  const runs = select(JSON.parse(fs.readFileSync(o.manifest, 'utf8')), o);
  console.log(JSON.stringify({t: Date.now(), budget: budget(runs, o)}));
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
  let ws, failed = false, stopping = null, interrupt = () => {};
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

    for (const w of runs) {
      if (stopping) break;
      const record = {id: w.id, page: w.page, seconds: o.seconds}, unrouted = new Set(), answered = {}, late = {}, missing = [];
      let afterSteps = false, entered = false;
      // Host clock, epoch ms, for lining the record up with the lab's own traces.
      const marks = record.marks = {}, mark = name => { marks[name] = Date.now(); out({id: w.id, mark: name}); };
      // Babylon's stock XR button only appears on https or on the host name localhost.
      const base = `http://${w.host || '127.0.0.1'}:${sitePort}`;
      let script;
      try {
        await call('Browser.grantPermissions', {permissions: ['vr'], origin: base});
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
    await page('Page.navigate', {url: 'about:blank'}).catch(() => {});

    if (o.dump && !stopping) {
      // Child processes write on request. Whether the browser process also
      // writes here is unverified on Android: check the pulled file names.
      await call('NativeProfiling.dumpProfilingDataOfAllProcesses', {}, undefined, 300000);
      out({dumped: true});
    }
    if (o.pull && !stopping) {
      const dir = process.env.PACIFIC_PROFILE_DIR || `/data/data/${pkg}/cache/pgo_profiles`;
      fs.mkdirSync(o.pull, {recursive: true});
      const tar = execFileSync('adb', ['-s', serial, 'exec-out', 'tar', '-C', dir, '-cf', '-', '.'], {maxBuffer: 1 << 31});
      const file = path.join(o.pull, `profraw-${Date.now()}.tar`);
      fs.writeFileSync(file, tar);
      out({pulled: file, bytes: tar.length, names: adb('shell', 'ls', '-l', dir).split('\n').slice(0, 40)});
    }
    await call('Target.closeTarget', {targetId}).catch(() => {});
  } finally {
    try { if (ws?.readyState === 1) ws.send(JSON.stringify({id: 0, method: 'Browser.resetPermissions'})); await wait(200); ws?.close(); } catch {}
    for (const args of desktop ? [] : [['forward', '--remove', `tcp:${devtools}`], ['reverse', '--remove', `tcp:${sitePort}`]])
      try { adb(...args); } catch (e) { console.error(`cleanup failed: adb ${args.join(' ')}`); failed = true; }
    server.close();
  }
  out({done: true, failed, interrupted: stopping});
  process.exit(stopping ? 2 : failed ? 1 : 0);
}

if (import.meta.url === `file://${process.argv[1]}`) await main();
