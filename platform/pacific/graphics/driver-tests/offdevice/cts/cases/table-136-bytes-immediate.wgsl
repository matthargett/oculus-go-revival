// SPDX-License-Identifier: Apache-2.0
// LB-16 with the page's own push constant; fails even with Dawn's loop guard off.
requires immediate_address_space;
struct Output { @size(8) value : vec2<u32> };
@group(0) @binding(0) var<storage, read_write> outputs : array<Output, 17>;
var<immediate> zero : u32;
const values = array(
  vec2(1u, 2u),
  vec2(3u, 4u),
  vec2(5u, 6u),
  vec2(7u, 8u),
  vec2(9u, 10u),
  vec2(11u, 12u),
  vec2(13u, 14u),
  vec2(15u, 16u),
  vec2(17u, 18u),
  vec2(19u, 20u),
  vec2(21u, 22u),
  vec2(23u, 24u),
  vec2(25u, 26u),
  vec2(27u, 28u),
  vec2(29u, 30u),
  vec2(31u, 32u),
  vec2(33u, 34u)
);
@compute @workgroup_size(1) fn main() {
  for (var i = zero; i < 17; i++) { outputs[i].value = values[i]; }
}
