// SPDX-License-Identifier: BSD-3-Clause
// Worklet module (ES module, AudioWorkletGlobalScope). Added before the unmodified web-audio-samples
// processors: it wraps registerProcessor so every processor registered afterwards is subclassed with a
// probe that counts render quanta, times process() and posts the totals on the processor's own port.
// It also replaces Math.random in this scope with a fixed-seed generator (noise-generator.js uses it).
//
// Timing. process() durations need a clock finer than the calls, and this scope may not have one:
//   performance.now()   used where the scope exposes it (Chromium 158 does not)
//   sab                 ?clock=sample|spin: microseconds kept by audio-worklet-clock.js in shared memory
//   Date.now()          otherwise. 1 ms steps: only `max` is reported, good to +-1 ms; no mean, no percentiles
// (averaging Date.now() steps over many calls was tried and is wrong by a factor of 5 either way, because
// the audio callback keeps a fixed phase against the millisecond.) Gaps between calls always use Date.now().
const WARMUP = 256;     // quanta per processor left out of the timing (JIT tier-up, graph start)
const REPORT = 128;     // quanta between reports, about a third of a second
const BUCKETS = 80;     // histogram bucket i holds calls of [2^(i/4) - 1, 2^((i+1)/4) - 1) microseconds
const OB_FRAMES_AVAILABLE = 4;   // shared-buffer-worker.js STATE index: frames the worker has produced

const hasPerformance = typeof performance === 'object' && typeof performance.now === 'function';
let shared = null;      // Int32Array [beat, microseconds, live]
function stamp() {      // microseconds, or NaN when no fresh reading can be had
  if (hasPerformance) return performance.now() * 1000;
  if (!shared || Atomics.load(shared, 2) === 0) return NaN;
  const beat = Atomics.load(shared, 0);
  // Wait for the clock thread to write once more. It takes well under a microsecond unless that thread
  // has been descheduled; then give up and leave this call untimed.
  for (let i = 0; i < 4000; i++) if (Atomics.load(shared, 0) !== beat) return Atomics.load(shared, 1);
  return NaN;
}

let seed = 0x9e3779b9;  // mulberry32
Math.random = () => {
  seed = seed + 0x6d2b79f5 | 0;
  let t = Math.imul(seed ^ seed >>> 15, 1 | seed);
  t = t + Math.imul(t ^ t >>> 7, 61 | t) ^ t;
  return ((t ^ t >>> 14) >>> 0) / 4294967296;
};

const register = globalThis.registerProcessor;
globalThis.registerProcessor = (name, Base) => register(name, class extends Base {
  #s;
  constructor(options) {
    super(options);
    const o = options?.processorOptions ?? {};
    if (o.pacificClock && !shared) shared = new Int32Array(o.pacificClock);
    this.#s = {name, label: o.pacificLabel ?? name, quanta: 0, timed: 0, sumUs: 0, maxUs: 0, hist: new Uint32Array(BUCKETS),
      coarseMaxMs: 0, gapMaxMs: 0, last: 0, read: 0, underruns: 0, lagMax: 0, lagMin: 0};
  }

  process(inputs, outputs, parameters) {
    const s = this.#s;
    // shared-buffer-worklet-processor.js pulls 128 frames from the output ring in exactly these calls.
    const pulls = this._initialized === true && this._states !== undefined && !!inputs[0][0] && !!outputs[0][0];
    const c0 = Date.now(), t0 = stamp();
    const alive = super.process(inputs, outputs, parameters);
    const t1 = t0 === t0 ? stamp() : NaN, c1 = Date.now();
    if (++s.quanta > WARMUP) {
      if (c1 - c0 > s.coarseMaxMs) s.coarseMaxMs = c1 - c0;
      if (s.quanta > WARMUP + 1 && c0 - s.last > s.gapMaxMs) s.gapMaxMs = c0 - s.last;
      if (t1 === t1) {
        const d = Math.max(0, hasPerformance ? t1 - t0 : t1 - t0 | 0);
        s.timed++; s.sumUs += d;
        if (d > s.maxUs) s.maxUs = d;
        s.hist[Math.min(BUCKETS - 1, Math.floor(4 * Math.log2(d + 1)))]++;
      }
    }
    s.last = c0;
    if (pulls) {
      // The sample has no underrun flag. Its reader runs ahead of the worker and gets what the worker
      // wrote one lap of the ring earlier. `lag` is frames read minus frames the worker has written; once
      // it exceeds the ring length the reader has lapped the worker and replays older audio: an underrun.
      s.read += outputs[0][0].length;
      const lag = s.read - Atomics.load(this._states, OB_FRAMES_AVAILABLE);
      if (lag > s.lagMax) s.lagMax = lag;
      if (lag < s.lagMin) s.lagMin = lag;
      if (lag > this._ringBufferLength) s.underruns++;
    }
    if (s.quanta % REPORT === 0) {
      const out = outputs[0]?.[0];
      let peak = 0;
      if (out) for (let i = 0; i < out.length; i++) peak = Math.max(peak, Math.abs(out[i]));
      const clock = hasPerformance ? 'performance.now' : shared ? 'sab' : 'Date.now';
      this.port.postMessage({pacificProbe: {name: s.name, label: s.label, clock, quanta: s.quanta, warmup: WARMUP, timed: s.timed,
        sumUs: s.sumUs, maxUs: s.maxUs, hist: clock === 'Date.now' ? null : Array.from(s.hist), coarseMaxMs: s.coarseMaxMs,
        gapMaxMs: s.gapMaxMs, peak,
        ring: this._states === undefined ? null : {length: this._ringBufferLength | 0, kernel: this._kernelLength | 0,
          read: s.read, underruns: s.underruns, lagMax: s.lagMax, lagMin: s.lagMin},
        // synth-processor.js keeps its FreeQueue on the Emscripten module: a live heap proves instantiation.
        wasmHeapBytes: this._wasmHeapBuffer?._module?.HEAPF32?.buffer.byteLength ?? 0}});
    }
    return alive;
  }
});
