#!/bin/sh
# Test the Go's optional single-channel atomic layer controls on the host.
set -eu
src="${1:?expected patched kernel root}/drivers/video/fbdev/msm"
tmp=$(mktemp -d "${TMPDIR:-/tmp}/pacific-rgb.XXXXXX")
trap 'rm -rf "$tmp"' EXIT
cat > "$tmp/test.c" <<'C'
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
typedef uint32_t u32;
#define CONFIG_PACIFIC_BOARD 1
#define MDSS_MDP_STAGE_0 1
#define SCALER_ENABLED 1

struct panel { struct { u32 denom; } pacific_bl; };
struct fb { struct panel *panel_info; };
struct format { u32 unpack_count; bool is_yuv; };
struct mdp_input_layer {
	struct { u32 width, height, format, reserved; } buffer;
	u32 src_rect, dst_rect, flags, horz_deci, vert_deci, alpha, color_space;
	u32 z_order, transp_mask, bg_color, blend_op;
	void *scale;
};
struct mdss_mdp_pipe {
	struct fb *mfd;
	struct format *src_fmt;
	struct mdp_input_layer layer;
	u32 scaler;
};
C
# Pull the channel layout, mixer bits and validation comparison from the driver.
sed -E -n '/^#define C[0123]_(G_Y|B_Cb|R_Cr|ALPHA)[[:space:]]/p' "$src/mdss_mdp.h" >> "$tmp/test.c"
sed -E -n '/^#define MDSS_MDP_BLEND_(FG_ALPHA_FG_CONST|BG_ALPHA_BG_CONST)[[:space:]]/p' "$src/mdss_mdp_hwio.h" >> "$tmp/test.c"
echo '#include "mdss_pacific_rgb.h"' >> "$tmp/test.c"
sed -n '/^static inline bool __compare_layer_config(/,/^}/p' "$src/mdss_mdp_layer.c" >> "$tmp/test.c"
cat >> "$tmp/test.c" <<'C'
static void check(struct mdss_mdp_pipe *pipe, u32 requested, u32 expected,
		  u32 unpacked)
{
	const u32 rgba = 0x03010002;
	u32 op = 0x45, fg = 7, bg = 13;
	u32 color = pacific_layer_color(pipe, requested);

	assert(color == expected);
	assert(pacific_color_unpack(rgba, color) == unpacked);
	pacific_color_blend(color, &op, &fg, &bg);
	if (expected)
		assert(op == 0x100 && fg == 255 && bg == 255);
	else
		assert(op == 0x45 && fg == 7 && bg == 13);
}

int main(void)
{
	struct panel panel = {.pacific_bl.denom = 10000};
	struct fb fb = {.panel_info = &panel};
	struct format fmt = {.unpack_count = 4};
	struct mdss_mdp_pipe pipe = {.mfd = &fb, .src_fmt = &fmt};
	struct mdp_input_layer validate = {0};
	u32 i;

	check(&pipe, 0, 0, 0x03010002);
	check(&pipe, 1, 1, 0x03030302);
	check(&pipe, 2, 2, 0x03030003);
	check(&pipe, 3, 3, 0x03010303);
	for (i = 4; i <= 255; ++i)
		check(&pipe, i, 0, 0x03010002);
	check(&pipe, 0x101, 0, 0x03010002);
	check(&pipe, UINT32_MAX, 0, 0x03010002);
	assert(pacific_color_unpack(0x00030102, 1) == 0x00030302);
	fmt.unpack_count = 3;
	check(&pipe, 1, 0, 0x03010002);
	fmt.unpack_count = 4;
	fmt.is_yuv = true;
	check(&pipe, 2, 0, 0x03010002);
	fmt.is_yuv = false;
	panel.pacific_bl.denom = 0;
	check(&pipe, 3, 0, 0x03010002);
	panel.pacific_bl.denom = 10000;
	pipe.mfd = NULL;
	check(&pipe, 1, 0, 0x03010002);
	pipe.mfd = &fb;

	/* Changing only the selector must invalidate a cached atomic layer. */
	pipe.layer.z_order = MDSS_MDP_STAGE_0;
	assert(__compare_layer_config(&validate, &pipe));
	validate.buffer.reserved = 1;
	assert(!__compare_layer_config(&validate, &pipe));
	pipe.layer.buffer.reserved = 1;
	assert(__compare_layer_config(&validate, &pipe));
	validate.buffer.reserved = 2;
	assert(!__compare_layer_config(&validate, &pipe));
	validate.buffer.reserved = 0;
	assert(!__compare_layer_config(&validate, &pipe));
	puts("Pacific RGB unpack, blend, invalid inputs and cache transitions passed");
	return 0;
}
C
"${HOSTCC:-cc}" -std=c99 -Wall -Wextra -Werror -I"$tmp" -I"$src" "$tmp/test.c" -o "$tmp/test"
"$tmp/test"
