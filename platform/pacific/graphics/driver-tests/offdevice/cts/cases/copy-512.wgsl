// SPDX-License-Identifier: Apache-2.0
// Whole-array copy: slow to compile on driver 512.384; compare loop-1024.wgsl.
@group(0) @binding(0) var<storage, read_write> output: array<u32, 512>;
@group(0) @binding(1) var<storage, read> input: array<u32, 512>;
@compute @workgroup_size(1) fn main() { output = input; }
