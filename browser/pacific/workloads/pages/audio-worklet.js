// SPDX-License-Identifier: BSD-3-Clause
// Web Audio worklet and worker workload in WebXR, on raw WebGL2. The audio code is the unmodified
// GoogleChromeLabs/web-audio-samples set (locks/audio.json); this file only wires it into a scene:
//   noise   noise-generator -> one-pole-processor        JavaScript processors, per-sample AudioParams
//   crush   OscillatorNode -> bit-crusher-processor      JavaScript processor
//   synth   wasm-synth (synth.wasm.js)                   Emscripten WebAssembly inside the worklet scope
//   shared  OscillatorNode -> shared-buffer-worklet-processor <-> shared-buffer-worker.js
//                                                        dedicated Worker, SharedArrayBuffer rings, Atomics
// Each source feeds an HRTF PannerNode at its emitter; the AudioListener follows the XR viewer pose.
// audio-worklet-probe.js, loaded first into the worklet scope, measures the processors (see there).

const SAMPLES = '../vendor/web-audio-samples/e549c0371ea7/src/audio-worklet/';
const WORKLETS = [
  ['noise-generator', 'basic/noise-generator/noise-generator.js'],
  ['one-pole-processor', 'basic/one-pole-filter/one-pole-processor.js'],
  ['bit-crusher-processor', 'basic/bit-crusher/bit-crusher-processor.js'],
  ['wasm-synth', 'design-pattern/wasm-supersaw/synth-processor.js'],
  ['shared-buffer-worklet-processor', 'design-pattern/shared-buffer/shared-buffer-worklet-processor.js'],
];
const WORKER = `${SAMPLES}design-pattern/shared-buffer/shared-buffer-worker.js`;
const WASM = 'wasm-supersaw/synth.wasm.js: Emscripten SINGLE_FILE, base64 binary compiled synchronously (new WebAssembly.Module + Instance) in the AudioWorkletGlobalScope';

// Sources per kind. One source is one emitter, one HRTF panner and one or two worklet processors;
// every `shared` source also owns a dedicated Worker. low: 4 sources, 5 processors, 1 worker.
const LOADS = {low: 1, mid: 2, high: 4};
const KINDS = ['noise', 'synth', 'shared', 'crush'];
const COLORS = {noise: [0.85, 0.85, 0.95], synth: [1, 0.45, 0.1], shared: [0.2, 0.75, 1], crush: [0.5, 1, 0.3]};
// Degrees left (-) or right (+) of straight ahead. The first four are inside the scripted controller's sweep.
const AZIMUTHS = [-30, -10, 10, 30, 50, -50, 70, -70, 90, -90, 110, -110, 130, -130, 150, -150];
const RADIUS = 2.2, DROP = 0.45, SIZE = 0.3, PICK_RADIUS = 0.45, EYE = 1.6, RAY_LENGTH = 4;
const MONO = {numberOfInputs: 1, numberOfOutputs: 1, outputChannelCount: [1], channelCount: 1, channelCountMode: 'explicit'};
const SOURCE = {numberOfInputs: 0, numberOfOutputs: 1, outputChannelCount: [1]};
const NOTES = [220, 277.18, 329.63, 440], DEPTHS = [8, 4, 2, 12];

const query = new URLSearchParams(location.search);
const load = query.get('load') in LOADS ? query.get('load') : 'low';
// Lend the worklet scope a fine clock from a worker: sample = 25 ms of every 500 ms, spin = always (one core).
const CLOCKS = {sample: {onMs: 25, offMs: 475}, spin: {onMs: Infinity, offMs: 0}};
const clockMode = query.get('clock') in CLOCKS ? query.get('clock') : null;
// ref=local-floor|local picks the reference space. The page has one raw WebGL2 path: no multiview, no hand
// rendering. status.xr says so, in the same shape as the engine pages.
const wantRef = query.get('ref') === 'local' ? 'local' : 'local-floor';
const status = {api: query.get('api') ?? 'webgl2', backend: 'none', load, frames: 0, xrFrames: 0, selects: 0, errors: [], pad: 0, audio: null,
  xr: {api: 'webgl2', multiview: {requested: query.get('mv') === '1', active: false, engine: 'this page draws each eye in its own pass'},
    hands: {requested: query.get('hands') === '1', enabled: false, tracked: 0}, referenceSpace: {requested: wantRef, active: ''},
    seen: globalThis.__pacificXR?.status ?? null}};
const fail = e => {
  const text = String(e?.message ?? e).slice(0, 200);
  if (status.errors.length < 8 && !status.errors.includes(text)) status.errors.push(text);
};
addEventListener('error', e => fail(e.message));
addEventListener('unhandledrejection', e => fail(e.reason));
const workload = globalThis.__pacificWorkload = {ready: false, status, enterXR, exitXR};
if (status.api !== 'webgl2') fail(`api=${status.api} is not supported: this page has a raw WebGL2 scene only and is drawing with it`);

// ---- scene -----------------------------------------------------------------------------------------------
const canvas = document.getElementById('view'), hud = document.getElementById('hud');
const gl = canvas.getContext('webgl2', {xrCompatible: true, antialias: false, alpha: false, powerPreference: 'high-performance'});
const anchor = [0, EYE, 0];            // viewer position at session start; emitters are placed around it
const ray = {origin: [0, 0, 0], direction: [0, 0, -1], q: [0, 0, 0, 1], valid: false, length: RAY_LENGTH};
const model = new Float32Array(16), viewProjection = new Float32Array(16), inlineView = new Float32Array(16);
const scratch = [0, 0, 0], forward = [0, 0, 0], up = [0, 0, 0], head = [0, 0, 0, 1], projection = new Float32Array(16);
const IDENTITY = [0, 0, 0, 1], AHEAD = [0, 0, -1], UP = [0, 1, 0], ONE = [1, 1, 1];
const emitters = [];
let uniforms, session = null, refSpace = null, anchored = false, audio = null, hovered = null, t0 = 0, staged = false;

for (let i = 0; i < LOADS[load] * KINDS.length; i++) {
  const kind = KINDS[i % KINDS.length];
  emitters.push({kind, index: i, label: `${kind}#${Math.floor(i / KINDS.length)}`, azimuth: AZIMUTHS[i] * Math.PI / 180, phase: i * 1.7,
    position: [0, 0, 0], q: [0, 0, 0, 1], scale: [SIZE, SIZE, SIZE], color: COLORS[kind], on: true, step: 0, pulse: 0,
    source: null});
}

function rotate(q, v, out) {
  const x = q[0], y = q[1], z = q[2], w = q[3], vx = v[0], vy = v[1], vz = v[2];
  const tx = 2 * (y * vz - z * vy), ty = 2 * (z * vx - x * vz), tz = 2 * (x * vy - y * vx);
  out[0] = vx + w * tx + (y * tz - z * ty); out[1] = vy + w * ty + (z * tx - x * tz); out[2] = vz + w * tz + (x * ty - y * tx);
  return out;
}
function compose(out, p, q, s) {      // column-major translation * rotation * scale
  const x = q[0], y = q[1], z = q[2], w = q[3], x2 = x + x, y2 = y + y, z2 = z + z;
  const xx = x * x2, xy = x * y2, xz = x * z2, yy = y * y2, yz = y * z2, zz = z * z2, wx = w * x2, wy = w * y2, wz = w * z2;
  out[0] = (1 - yy - zz) * s[0]; out[1] = (xy + wz) * s[0]; out[2] = (xz - wy) * s[0]; out[3] = 0;
  out[4] = (xy - wz) * s[1]; out[5] = (1 - xx - zz) * s[1]; out[6] = (yz + wx) * s[1]; out[7] = 0;
  out[8] = (xz + wy) * s[2]; out[9] = (yz - wx) * s[2]; out[10] = (1 - xx - yy) * s[2]; out[11] = 0;
  out[12] = p[0]; out[13] = p[1]; out[14] = p[2]; out[15] = 1;
  return out;
}
function multiply(out, a, b) {
  for (let c = 0; c < 4; c++) for (let r = 0; r < 4; r++)
    out[c * 4 + r] = a[r] * b[c * 4] + a[4 + r] * b[c * 4 + 1] + a[8 + r] * b[c * 4 + 2] + a[12 + r] * b[c * 4 + 3];
  return out;
}
function perspective(out, fovy, aspect, near, far) {
  const f = 1 / Math.tan(fovy / 2), nf = 1 / (near - far);
  out.fill(0);
  out[0] = f / aspect; out[5] = f; out[10] = (far + near) * nf; out[11] = -1; out[14] = 2 * far * near * nf;
  return out;
}

function initGL() {
  if (!gl) throw Error('WebGL2 is unavailable');
  const shader = (type, text) => {
    const s = gl.createShader(type);
    gl.shaderSource(s, text); gl.compileShader(s);
    if (!gl.getShaderParameter(s, gl.COMPILE_STATUS)) throw Error(gl.getShaderInfoLog(s));
    return s;
  };
  const program = gl.createProgram();
  gl.attachShader(program, shader(gl.VERTEX_SHADER, `#version 300 es
layout(location = 0) in vec3 position; layout(location = 1) in vec3 normal;
uniform mat4 viewProjection, model; out vec3 n;
void main() { n = mat3(model) * normal; gl_Position = viewProjection * model * vec4(position, 1.0); }`));
  gl.attachShader(program, shader(gl.FRAGMENT_SHADER, `#version 300 es
precision mediump float;
uniform vec4 color; in vec3 n; out vec4 o;   // color.a: 0 lit .. 1 unlit
void main() { float l = 0.3 + 0.7 * max(dot(normalize(n), vec3(0.37, 0.74, 0.56)), 0.0); o = vec4(color.rgb * mix(l, 1.0, color.a), 1.0); }`));
  gl.linkProgram(program);
  if (!gl.getProgramParameter(program, gl.LINK_STATUS)) throw Error(gl.getProgramInfoLog(program));
  gl.useProgram(program);
  uniforms = {viewProjection: gl.getUniformLocation(program, 'viewProjection'), model: gl.getUniformLocation(program, 'model'),
    color: gl.getUniformLocation(program, 'color')};
  // One unit cube, 36 vertices of position + normal. Everything in the scene is a scaled cube.
  const data = [];
  for (let axis = 0; axis < 3; axis++) for (const sign of [-1, 1]) {
    const u = (axis + 1) % 3, v = (axis + 2) % 3;
    for (const [a, b] of sign > 0 ? [[-1, -1], [1, -1], [1, 1], [-1, -1], [1, 1], [-1, 1]] : [[-1, -1], [1, 1], [1, -1], [-1, -1], [-1, 1], [1, 1]]) {
      const p = [0, 0, 0], n = [0, 0, 0];
      p[axis] = 0.5 * sign; p[u] = 0.5 * a; p[v] = 0.5 * b; n[axis] = sign;
      data.push(...p, ...n);
    }
  }
  gl.bindVertexArray(gl.createVertexArray());
  gl.bindBuffer(gl.ARRAY_BUFFER, gl.createBuffer());
  gl.bufferData(gl.ARRAY_BUFFER, new Float32Array(data), gl.STATIC_DRAW);
  gl.enableVertexAttribArray(0); gl.vertexAttribPointer(0, 3, gl.FLOAT, false, 24, 0);
  gl.enableVertexAttribArray(1); gl.vertexAttribPointer(1, 3, gl.FLOAT, false, 24, 12);
  gl.enable(gl.DEPTH_TEST); gl.enable(gl.CULL_FACE);
  gl.clearColor(0.02, 0.02, 0.05, 1);
  status.backend = 'webgl2';
}

function cube(p, q, s, r, g, b, unlit) {
  gl.uniformMatrix4fv(uniforms.model, false, compose(model, p, q, s));
  gl.uniform4f(uniforms.color, r, g, b, unlit);
  gl.drawArrays(gl.TRIANGLES, 0, 36);
}
const FLOOR = [6, 0.02, 6], GRIP = [0.04, 0.04, 0.12], BEAM = [0.006, 0.006, 1], floorAt = [0, 0, 0];
function draw(projection, view) {
  gl.uniformMatrix4fv(uniforms.viewProjection, false, multiply(viewProjection, projection, view));
  floorAt[0] = anchor[0]; floorAt[1] = anchor[1] - EYE - 0.01; floorAt[2] = anchor[2];
  cube(floorAt, IDENTITY, FLOOR, 0.12, 0.13, 0.16, 0);
  for (const e of emitters) {
    const k = (e.on ? 1 : 0.3) + e.pulse, c = e.color;
    cube(e.position, e.q, e.scale, c[0] * k, c[1] * k, c[2] * k, e === hovered ? 0.6 : 0.15);
  }
  if (!ray.valid) return;
  cube(ray.origin, ray.q, GRIP, 0.6, 0.6, 0.65, 0);
  BEAM[2] = ray.length;                                   // the visible target ray, cut at the hovered emitter
  for (let i = 0; i < 3; i++) scratch[i] = ray.origin[i] + ray.direction[i] * ray.length / 2;
  cube(scratch, ray.q, BEAM, 1, hovered ? 0.9 : 0.3, 0.2, 1);
}

// Emitters bob and sway a little so panner positions change every frame; they stay inside pick range.
function animate(ms) {
  const t = ms / 1000;
  for (const e of emitters) {
    const a = e.azimuth + 0.05 * Math.sin(t * 0.7 + e.phase), spin = t * 0.6 + e.phase;
    e.position[0] = anchor[0] + RADIUS * Math.sin(a);
    e.position[1] = anchor[1] - DROP + 0.08 * Math.sin(t * 1.3 + e.phase);
    e.position[2] = anchor[2] - RADIUS * Math.cos(a);
    e.q[1] = Math.sin(spin / 2); e.q[3] = Math.cos(spin / 2);
    e.pulse *= 0.93;
    e.scale[0] = e.scale[1] = e.scale[2] = SIZE * (1 + 0.5 * e.pulse);
    const p = e.source?.panner;
    if (p) { p.positionX.value = e.position[0]; p.positionY.value = e.position[1]; p.positionZ.value = e.position[2]; }
  }
}

function pick() {                      // nearest emitter whose pick sphere the target ray crosses
  let best = null, nearest = RAY_LENGTH;
  for (const e of emitters) {
    let along = 0, sq = 0;
    for (let i = 0; i < 3; i++) { const d = e.position[i] - ray.origin[i]; along += d * ray.direction[i]; sq += d * d; }
    if (along > 0 && along < nearest && sq - along * along < PICK_RADIUS * PICK_RADIUS) { best = e; nearest = along; }
  }
  ray.length = best ? nearest : RAY_LENGTH;
  return best;
}
function aim(transform) {
  const p = transform.position, o = transform.orientation;
  ray.origin[0] = p.x; ray.origin[1] = p.y; ray.origin[2] = p.z;
  ray.q[0] = o.x; ray.q[1] = o.y; ray.q[2] = o.z; ray.q[3] = o.w;
  rotate(ray.q, AHEAD, ray.direction);
  ray.valid = true;
}

// ---- audio -----------------------------------------------------------------------------------------------
function worklet(a, name, label, options) {
  const node = new AudioWorkletNode(a.ctx, name, {...options, processorOptions: {pacificLabel: label, pacificClock: a.clock}});
  node.onprocessorerror = () => fail(`${label}: processor error`);
  node.port.onmessage = ({data}) => {
    const p = data?.pacificProbe;
    if (p) { p.at = performance.now(); p.peakMax = Math.max(p.peak, a.probes.get(label)?.peakMax ?? 0); a.probes.set(label, p); }
    else if (data?.message === 'PROCESSOR_READY') node.ready?.();
  };
  return node;
}

const BUILD = {
  noise(a, e) {
    const generator = worklet(a, 'noise-generator', `${e.label}/noise-generator`, SOURCE);
    const filter = worklet(a, 'one-pole-processor', `${e.label}/one-pole-processor`, MONO);
    const amplitude = generator.parameters.get('amplitude'), frequency = filter.parameters.get('frequency');
    frequency.value = 800;
    a.wobble.connect(frequency);       // audio-rate modulation: the filter recomputes its coefficient per sample
    a.cutoffs.push(frequency);
    generator.connect(filter);
    return {out: filter, level: 0.8, act: () => amplitude.setTargetAtTime(e.on ? 0.25 : 0, a.ctx.currentTime, 0.02)};
  },
  crush(a, e) {
    const oscillator = new OscillatorNode(a.ctx, {type: 'sawtooth', frequency: 110 + 13.75 * e.index});
    const crusher = worklet(a, 'bit-crusher-processor', `${e.label}/bit-crusher-processor`, MONO);
    const depth = crusher.parameters.get('bitDepth');
    depth.value = DEPTHS[0];
    a.reductions.push(crusher.parameters.get('frequencyReduction'));
    oscillator.connect(crusher); oscillator.start();
    return {out: crusher, level: 0.15, retune: true, act: () => depth.setValueAtTime(DEPTHS[e.step % DEPTHS.length], a.ctx.currentTime)};
  },
  synth(a, e) {
    const node = worklet(a, 'wasm-synth', `${e.label}/wasm-synth`, SOURCE);
    node.port.postMessage(true);       // the sample's protocol: true = note on (pitch 60), false = note off
    return {out: node, level: 0.25, act: () => node.port.postMessage(e.on)};
  },
  shared(a, e) {
    const oscillator = new OscillatorNode(a.ctx, {type: 'triangle', frequency: NOTES[0]});
    const node = worklet(a, 'shared-buffer-worklet-processor', `${e.label}/shared-buffer-worklet-processor`, MONO);
    // The handshake of the sample's SharedBufferWorkletNode, which cannot be used as it is: it starts its
    // worker from a URL relative to the page. The worker allocates the buffers; this thread only relays them.
    const worker = new Worker(WORKER);
    a.workers.push(worker);
    worker.onerror = event => fail(`${e.label}: worker error ${event.message ?? ''}`);
    worker.onmessage = ({data}) => {
      if (data.message !== 'WORKER_READY') return fail(`${e.label}: ${String(data.detail ?? data.message).replace(/\s+/g, ' ')}`);
      node.port.postMessage(data.SharedBuffers);
    };
    // PROCESSOR_READY: the worker's SharedArrayBuffers have reached the processor in the worklet scope.
    node.ready = () => { oscillator.connect(node); oscillator.start(); a.status.sab = true; a.status.workers++; };
    worker.postMessage({message: 'INITIALIZE_WORKER', options: {ringBufferLength: 3072, channelCount: 1}});
    return {out: node, level: 0.3, retune: true, act: () => oscillator.frequency.setTargetAtTime(NOTES[e.step % NOTES.length], a.ctx.currentTime, 0.03)};
  },
};

async function startAudio() {
  const ctx = new AudioContext({latencyHint: 'interactive'});   // created inside the user activation of enterXR
  const a = audio = {ctx, probes: new Map(), workers: [], cutoffs: [], reductions: [], clock: null, spinner: null, padX: 2, padY: 2,
    reference: null, status: null};
  a.status = status.audio = {state: ctx.state, sampleRate: ctx.sampleRate, baseLatency: ctx.baseLatency, outputLatency: 0,
    crossOriginIsolated: !!globalThis.crossOriginIsolated, worklets: [], wasm: false, wasmModule: null, sab: false, workers: 0,
    sources: 0, renderQuanta: {}, outputPeak: {}, underruns: 0, ringLagFrames: null, callbackMs: null, callbackGapMs: null, realtime: null,
    playback: null, listenerUpdates: 0};
  ctx.onstatechange = () => { a.status.state = ctx.state; };
  ctx.resume().catch(() => {});      // settles only when it runs; the check below reports a context left suspended
  setTimeout(() => { if (audio === a && ctx.state !== 'running') fail(`AudioContext is ${ctx.state}: no user activation, so no audio is rendered`); }, 3000);
  if (clockMode && globalThis.crossOriginIsolated) {
    a.clock = new SharedArrayBuffer(12);
    a.spinner = new Worker('audio-worklet-clock.js');
    a.spinner.postMessage({buffer: a.clock, ...CLOCKS[clockMode]});
  }
  try {
    await ctx.audioWorklet.addModule('audio-worklet-probe.js');
    for (const [name, path] of WORKLETS) {
      await ctx.audioWorklet.addModule(SAMPLES + path);
      a.status.worklets.push(name);
    }
  } catch (e) {
    if (audio === a) throw e;
  }
  if (audio !== a) return;             // the session ended while the modules loaded
  const master = new GainNode(ctx, {gain: 0.5});
  master.connect(ctx.destination);
  a.wobble = new GainNode(ctx, {gain: 300});
  const lfo = new OscillatorNode(ctx, {frequency: 0.5});
  lfo.connect(a.wobble); lfo.start();
  for (const e of emitters) {
    e.on = true; e.step = 0;
    const source = BUILD[e.kind](a, e);
    source.panner = new PannerNode(ctx, {panningModel: 'HRTF', distanceModel: 'inverse', refDistance: 1, rolloffFactor: 1,
      positionX: e.position[0], positionY: e.position[1], positionZ: e.position[2]});
    source.out.connect(new GainNode(ctx, {gain: source.level})).connect(source.panner).connect(master);
    e.source = source;
    a.status.sources++;
  }
}

function stopAudio() {
  const a = audio;
  if (!a) return;
  summarize();
  audio = null;
  for (const e of emitters) e.source = null;
  for (const w of a.workers) w.terminate();
  a.spinner?.terminate();
  a.ctx.close().catch(() => {});
}

const round = (v, digits = 4) => Number(v.toFixed(digits));
function timing(g, clock) {            // one group of processors -> milliseconds
  if (clock === 'Date.now') return {mean: null, p50: null, p99: null, max: g.coarseMaxMs, calls: g.calls};   // max is +-1 ms
  const at = fraction => {
    let seen = 0;
    for (let i = 0; i < g.hist.length; i++) if ((seen += g.hist[i]) >= fraction * g.timed) return i ? round((2 ** ((i + 0.5) / 4) - 1) / 1000) : 0;   // bucket middle
    return null;
  };
  return g.timed ? {mean: round(g.sumUs / g.timed / 1000), p50: at(0.5), p99: at(0.99), max: round(g.maxUs / 1000), calls: g.timed}
    : {mean: null, p50: null, p99: null, max: null, calls: 0};
}
function summarize() {
  const a = audio, s = a?.status;
  if (!s) return;
  const group = () => ({calls: 0, timed: 0, sumUs: 0, maxUs: 0, coarseMaxMs: 0, hist: new Array(80).fill(0)});
  const all = group(), by = {}, lag = {max: 0, min: 0, ringLength: 0, kernelLength: 0};
  let clock = null, gap = 0, heap = 0, wasmQuanta = 0, underruns = 0, rings = 0;
  s.renderQuanta = {}; s.outputPeak = {};
  for (const [label, p] of a.probes) {
    s.renderQuanta[label] = p.quanta;
    s.outputPeak[label] = round(p.peakMax, 3);   // largest sample seen in the quanta that reported: 0 means silence
    clock = p.clock;
    for (const g of [all, by[p.name] ??= group()]) {
      g.calls += Math.max(0, p.quanta - p.warmup); g.timed += p.timed; g.sumUs += p.sumUs;
      g.maxUs = Math.max(g.maxUs, p.maxUs); g.coarseMaxMs = Math.max(g.coarseMaxMs, p.coarseMaxMs);
      if (p.hist) for (let i = 0; i < p.hist.length; i++) g.hist[i] += p.hist[i];
    }
    gap = Math.max(gap, p.gapMaxMs);
    if (p.wasmHeapBytes) { heap = p.wasmHeapBytes; wasmQuanta += p.quanta; }
    if (p.ring?.length) {
      rings++; underruns += p.ring.underruns;
      lag.max = Math.max(lag.max, p.ring.lagMax); lag.min = Math.min(lag.min, p.ring.lagMin);
      lag.ringLength = p.ring.length; lag.kernelLength = p.ring.kernel;
    }
    // Quanta against wall time, from the first processor to report: 1 means the audio thread keeps up.
    a.reference ??= {label, quanta: p.quanta, at: p.at};
    if (a.reference.label === label && p.at > a.reference.at + 1000)
      s.realtime = round((p.quanta - a.reference.quanta) * 128 / a.ctx.sampleRate / ((p.at - a.reference.at) / 1000), 3);
  }
  s.state = a.ctx.state;
  s.outputLatency = a.ctx.outputLatency ?? 0;
  s.underruns = underruns;
  s.ringLagFrames = rings ? lag : null;
  s.wasm = heap > 0 && wasmQuanta > 0;
  s.wasmModule = s.wasm ? `${WASM}; heap ${heap} bytes` : null;
  if (clock) {
    const name = clock === 'sab' ? `sab-${clockMode}` : clock;
    s.callbackMs = {clock: name, resolutionMs: clock === 'Date.now' ? 1 : clock === 'sab' ? 0.005 : null, ...timing(all, clock), byWorklet: Object.fromEntries(Object.entries(by).map(([k, g]) => [k, timing(g, clock)]))};
    s.callbackGapMs = {max: gap};
  }
  const stats = a.ctx.playbackStats;   // the browser's own output accounting, where it exists
  if (stats) s.playback = {underrunEvents: stats.underrunEvents, underrunDuration: round(stats.underrunDuration), totalDuration: round(stats.totalDuration, 2),
    averageLatency: round(stats.averageLatency), maximumLatency: round(stats.maximumLatency)};
}

function listen(transform) {           // AudioListener follows the head
  const L = audio.ctx.listener, p = transform.position, o = transform.orientation;
  head[0] = o.x; head[1] = o.y; head[2] = o.z; head[3] = o.w;
  rotate(head, AHEAD, forward); rotate(head, UP, up);
  if (L.positionX) {
    L.positionX.value = p.x; L.positionY.value = p.y; L.positionZ.value = p.z;
    L.forwardX.value = forward[0]; L.forwardY.value = forward[1]; L.forwardZ.value = forward[2];
    L.upX.value = up[0]; L.upY.value = up[1]; L.upZ.value = up[2];
  } else {
    L.setPosition(p.x, p.y, p.z); L.setOrientation(forward[0], forward[1], forward[2], up[0], up[1], up[2]);
  }
  audio.status.listenerUpdates++;
}

// Touchpad: x sweeps the one-pole cutoff of every noise source, y the sample-rate reduction of every crusher.
function sweep(x, y) {
  const a = audio, now = a.ctx.currentTime;
  if (Math.abs(x - a.padX) + Math.abs(y - a.padY) < 0.01) return;
  a.padX = x; a.padY = y;
  for (const f of a.cutoffs) f.setTargetAtTime(800 * 4 ** x, now, 0.03);
  for (const r of a.reductions) r.setTargetAtTime(0.55 + 0.45 * y, now, 0.03);
  status.pad++;
}

function onSelect(event) {
  try {
    const pose = event.frame?.getPose(event.inputSource.targetRaySpace, refSpace);
    if (pose) aim(pose.transform);
  } catch { /* keep the ray of the last frame */ }
  const e = ray.valid && pick();
  if (!e?.source) return;              // a miss, or the audio graph is not built yet
  if (e.source.retune) e.step++; else e.on = !e.on;
  e.source.act();
  e.pulse = 1;
  status.selects++;                    // counted only when the pick changed what is heard
}

// ---- frames ----------------------------------------------------------------------------------------------
function onXRFrame(time, frame) {
  if (frame.session !== session) return;
  session.requestAnimationFrame(onXRFrame);
  const pose = frame.getViewerPose(refSpace), layer = session.renderState.baseLayer;
  if (pose && !anchored) {
    anchored = true; t0 = time;
    const p = pose.transform.position;
    anchor[0] = p.x; anchor[1] = p.y; anchor[2] = p.z;
  }
  animate(time - t0);
  ray.valid = false;
  for (const source of session.inputSources) {
    if (source.targetRayMode !== 'tracked-pointer') continue;
    const aimPose = frame.getPose(source.targetRaySpace, refSpace);
    if (!aimPose) continue;
    aim(aimPose.transform);
    const pad = source.gamepad;
    if (pad && audio?.status.sources && (pad.buttons[2]?.touched || Math.abs(pad.axes[0]) + Math.abs(pad.axes[1]) > 0.05)) sweep(pad.axes[0], pad.axes[1]);
    break;
  }
  hovered = ray.valid ? pick() : null;
  if (pose && audio) listen(pose.transform);
  gl.bindFramebuffer(gl.FRAMEBUFFER, layer.framebuffer);
  gl.clear(gl.COLOR_BUFFER_BIT | gl.DEPTH_BUFFER_BIT);
  if (pose) for (const view of pose.views) {
    const v = layer.getViewport(view);
    gl.viewport(v.x, v.y, v.width, v.height);
    draw(view.projectionMatrix, view.transform.inverse.matrix);
  }
  status.frames++; status.xrFrames++;
  if (status.xrFrames % 30 === 0) summarize();
}

function onInlineFrame(time) {
  if (session) return;
  requestAnimationFrame(onInlineFrame);
  const w = canvas.clientWidth * devicePixelRatio | 0, h = canvas.clientHeight * devicePixelRatio | 0;
  if (canvas.width !== w || canvas.height !== h) { canvas.width = w; canvas.height = h; }
  animate(time);
  const yaw = 0.5 * Math.sin(time / 4000);
  head[0] = 0; head[1] = Math.sin(-yaw / 2); head[2] = 0; head[3] = Math.cos(-yaw / 2);   // inverse of the camera's turn
  for (let i = 0; i < 3; i++) scratch[i] = -anchor[i];
  compose(inlineView, rotate(head, scratch, forward), head, ONE);
  gl.bindFramebuffer(gl.FRAMEBUFFER, null);
  gl.viewport(0, 0, canvas.width, canvas.height);
  gl.clear(gl.COLOR_BUFFER_BIT | gl.DEPTH_BUFFER_BIT);
  draw(perspective(projection, 1.2, canvas.width / Math.max(1, canvas.height), 0.05, 50), inlineView);
  status.frames++;
  workload.ready = staged;
  if (status.frames % 30 === 0) hud.textContent = `audio worklets  api=${status.api} load=${load}  frames ${status.frames}  sources ${emitters.length}` +
    (status.errors.length ? `\n${status.errors.join('\n')}` : '');
}

async function enterXR() {
  if (session) return;
  if (!navigator.xr) throw Error('WebXR is unavailable');
  stopAudio();
  const started = startAudio();        // runs up to its first await now, so the AudioContext sees the activation
  started.catch(fail);
  let s;
  try {
    s = await navigator.xr.requestSession('immersive-vr', {optionalFeatures: wantRef === 'local-floor' ? ['local-floor'] : []});
    await gl.makeXRCompatible();
    s.updateRenderState({baseLayer: new XRWebGLLayer(s, gl, {antialias: false, alpha: false, stencil: false})});
    const type = t => s.requestReferenceSpace(t).then((space) => { status.xr.referenceSpace.active = t; return space; });
    refSpace = await (wantRef === 'local' ? type('local') : type('local-floor').catch(() => type('local')));
  } catch (e) {
    stopAudio();
    s?.end().catch(() => {});
    throw e;
  }
  anchored = false; ray.valid = false; hovered = null;
  s.addEventListener('select', onSelect);
  s.addEventListener('end', () => {
    session = null; ray.valid = false; hovered = null;
    stopAudio();
    anchor[0] = 0; anchor[1] = EYE; anchor[2] = 0;
    requestAnimationFrame(onInlineFrame);
  });
  session = s;
  s.requestAnimationFrame(onXRFrame);
}

async function exitXR() {
  if (session) await session.end();
}

try {
  initGL();
  document.getElementById('enter-xr').addEventListener('click', () => enterXR().catch(fail));
  requestAnimationFrame(onInlineFrame);
} catch (e) {
  fail(e);
}
// The audio modules load when the AudioContext exists, at enterXR. Check now that they are staged, so a
// broken site shows up before the session starts.
const modules = ['audio-worklet-probe.js', WORKER, ...WORKLETS.map(w => SAMPLES + w[1]), `${SAMPLES}design-pattern/wasm-supersaw/synth.wasm.js`];
Promise.all(modules.map(url => fetch(url, {method: 'HEAD'}).then(r => { if (!r.ok) throw Error(`${url}: HTTP ${r.status}`); })))
  .catch(fail).then(() => { staged = true; });
