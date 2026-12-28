// SPDX-License-Identifier: Apache-2.0
// The copy written as a loop: compiles quickly.
@group(0) @binding(0) var<storage, read_write> output: array<u32, 1024>;
@group(0) @binding(1) var<storage, read> input: array<u32, 1024>;
@compute @workgroup_size(1) fn main() { for (var i = 0u; i < 1024u; i++) { output[i] = input[i]; } }
