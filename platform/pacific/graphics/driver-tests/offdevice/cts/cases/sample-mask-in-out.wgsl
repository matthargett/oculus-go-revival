// SPDX-License-Identifier: Apache-2.0
// Reads and writes the sample mask: the driver fails to link it (LB-18).
struct O { @builtin(frag_depth) depth: f32, @builtin(sample_mask) sample_mask: u32, @location(0) color: f32, }
@fragment fn main(@location(1) v: f32, @builtin(front_facing) front_facing: bool, @builtin(sample_index) sample_index: u32, @builtin(sample_mask) sample_mask: u32,) -> O {
  let mask = sample_mask & (1u << sample_index);
  return O(v, mask, select(0.0, 1.0, front_facing));
}
