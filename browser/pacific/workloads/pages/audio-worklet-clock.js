// SPDX-License-Identifier: BSD-3-Clause
// Classic dedicated worker, started only with ?clock=sample or ?clock=spin. The AudioWorkletGlobalScope has
// no performance.now() (checked in Chromium 158), so this thread lends it one: while it runs it keeps the
// time in a SharedArrayBuffer as Int32 [beat, microseconds, live]. The probe in the worklet accepts a
// reading only after it has seen `beat` change, so a reading is never older than one turn of this loop.
//   sample: busy for onMs out of every onMs + offMs (25 of 500 ms), so about 5 % of callbacks are timed
//   spin:   never yields; times every callback but occupies a whole core, which on a four-core headset
//           changes the scheduling being measured
// performance.now() is clamped to 5 microseconds here (cross-origin isolated worker).
onmessage = ({data: {buffer, onMs, offMs}}) => {
  const shared = new Int32Array(buffer);
  const burst = () => {
    const until = performance.now() + onMs;
    Atomics.store(shared, 2, 1);
    for (let now = 0; now < until;) {
      now = performance.now();
      Atomics.store(shared, 1, now * 1000);   // wraps every 71.6 minutes; the probe subtracts modulo 2^32
      Atomics.add(shared, 0, 1);
    }
    Atomics.store(shared, 2, 0);
    setTimeout(burst, offMs);
  };
  burst();
};
