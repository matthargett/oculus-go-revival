#!/bin/sh
# Exercise the actual MDSS packet/rail functions with a recording DSI/GPIO bus.
set -eu
src="${1:?expected patched kernel root}/drivers/video/fbdev/msm"
tmp=$(mktemp -d "${TMPDIR:-/tmp}/pacific-io.XXXXXX")
trap 'rm -rf "$tmp"' EXIT
mkdir "$tmp/linux"
cat > "$tmp/linux/types.h" <<'C'
#include <stdbool.h>
#include <stdint.h>
typedef uint32_t u32;
typedef uint64_t u64;
C
cat > "$tmp/linux/math64.h" <<'C'
static inline u64 div64_u64(u64 a, u64 b) { return a / b; }
C
cat > "$tmp/test.c" <<'C'
#include <assert.h>
#include <errno.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include "mdss_pacific.h"

#define CONFIG_PACIFIC_BOARD 1
#define container_of(ptr,type,member) ((type *)((char *)(ptr) - offsetof(type, member)))
#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))
#define mdss_dsi_is_right_ctrl(ctrl) ((ctrl)->ndx == 1)
#define mdss_dsi_is_hw_config_split(data) 1
#define mdss_panel_get_vtotal(info) ((info)->rows)
#define pr_err(...) ((void)0)
#define pr_debug(...) ((void)0)
#define pr_err_ratelimited(...) ((void)0)
#define gpio_is_valid(pin) ((pin) >= 0)
#define gpio_set_value_cansleep gpio_set_value
#define usleep_range(a, b) ((void)0)

enum { DSI_CTRL_LEFT = 0, DTYPE_DCS_WRITE1 = 0x15, CMD_REQ_HS_MODE = 1,
       CMD_REQ_COMMIT = 2, CMD_CLK_CTRL = 4, CMD_REQ_DCS = 8, CMD_REQ_LP_MODE = 16,
       DSI_HS_MODE, CTRL_STATE_PANEL_INIT, MODE_SEL_SINGLE_PORT,
       MODE_SEL_DUAL_PORT, MODE_GPIO_HIGH, MODE_GPIO_LOW };

struct mdss_panel_info {
	struct mdss_pacific_bl pacific_bl;
	int rows, rst_seq[8], rst_seq_len, mode_sel_state;
	bool dcs_cmd_by_left, is_dba_panel, cont_splash_enabled;
};
struct mdss_panel_data { struct mdss_panel_info panel_info; };
struct mdss_dsi_ctrl_pdata {
	struct mdss_panel_data panel_data;
	int ndx, rst_gpio, disp_en_gpio, bklt_en_gpio, disp_dcdc_gpio;
	int avdd_en_gpio, lcd_mode_sel_gpio, ctrl_state, bklt_max, bklt_dcs_op_mode;
	bool bklt_en_gpio_invert, bklt_en_gpio_state, avdd_en_gpio_invert;
};
struct dsi_cmd_desc { int hdr[6]; char *payload; };
struct dcs_cmd_req { struct dsi_cmd_desc *cmds; int cmds_cnt, flags, rlen; void *cb; };

static int commands;
static unsigned char payload[8];

static void mdss_dsi_cmdlist_put(struct mdss_dsi_ctrl_pdata *ctrl,
				 struct dcs_cmd_req *req)
{
	int i;
	assert(ctrl->ndx == DSI_CTRL_LEFT);
	++commands;
	assert(req->cmds_cnt == 4);
	assert(req->flags == (CMD_REQ_HS_MODE | CMD_REQ_COMMIT));
	for (i = 0; i < 4; ++i) {
		struct dsi_cmd_desc *cmd = &req->cmds[i];
		assert(cmd->hdr[0] == DTYPE_DCS_WRITE1);
		assert(cmd->hdr[1] == (i == 3));
		assert(cmd->hdr[5] == 2);
		memcpy(payload + 2 * i, cmd->payload, 2);
	}
}

static bool owned[64];
static int fail_request = -1, fail_direction = -1, changes[64], count;

static int gpio_request(int pin, const char *name)
{
	assert(name && !owned[pin]);
	if (pin == fail_request)
		return -EBUSY;
	owned[pin] = true;
	return 0;
}

static void gpio_free(int pin)
{
	assert(owned[pin]);
	owned[pin] = false;
}

static void gpio_set_value(int pin, int enable)
{
	assert(owned[pin] && count < 64);
	changes[count++] = enable ? pin : -pin;
}

static int gpio_direction_output(int pin, int enable)
{
	if (pin == fail_direction)
		return -EIO;
	gpio_set_value(pin, enable);
	return 0;
}

static void assert_released(void)
{
	size_t i;
	for (i = 0; i < ARRAY_SIZE(owned); ++i)
		assert(!owned[i]);
	count = 0;
}

/* Compile the patched driver's own DCS and reset code against this model. */
#ifdef CONFIG_PACIFIC_BOARD
C
awk '/^static void mdss_dsi_pacific_bklt\(/ { copy=1 }
     /^int mdss_dsi_panel_reset\(/ { reset=1 }
     copy { print }
     /^}/ && reset { exit }' "$src/mdss_dsi_panel.c" >> "$tmp/test.c"
cat >> "$tmp/test.c" <<'C'
int main(void)
{
	struct mdss_dsi_ctrl_pdata ctrl = {
		.panel_data.panel_info = {
			.pacific_bl = {.numer = 1000, .denom = 10000},
			.rows = 4183, .dcs_cmd_by_left = true,
			.rst_seq = {0, 10, 1, 20, 0, 20, 1, 20}, .rst_seq_len = 8
		},
		.rst_gpio = 8, .disp_en_gpio = 5, .bklt_en_gpio = 52,
		.disp_dcdc_gpio = 11, .avdd_en_gpio = -1,
		.lcd_mode_sel_gpio = -1, .bklt_max = 4095
	};
	struct mdss_panel_data *panel = &ctrl.panel_data;
	const int expected[] = {5, -8, -8, 8, -8, 8, 52, 11, -11, -52, -5, -8};
	const int pins[] = {5, 8, 52, 11};
	size_t i;
	ctrl.ndx = 1;
	assert(mdss_dsi_panel_reset(panel, 1) == 0 && !count);
	mdss_dsi_panel_bklt_dcs(&ctrl, 4095);
	assert(!commands);
	assert_released();
	ctrl.ndx = 0;

	assert(mdss_dsi_panel_reset(panel, 1) == 0 && count == 8);
	assert(mdss_dsi_bl_gpio_ctrl(panel, 0) == 0 && count == 8);
	mdss_dsi_panel_bklt_dcs(&ctrl, 4095);
	assert(commands == 1 && panel->panel_info.pacific_bl.level == 4095);
	assert(!memcmp(payload, "\xff\x25\x65\x01\x66\xd6\x67\x68", 8));
	panel->panel_info.rows = 5019;
	mdss_dsi_panel_bklt_dcs(&ctrl, 4095);
	assert(commands == 2);
	assert(!memcmp(payload, "\xff\x25\x65\x02\x66\x34\x67\x7d", 8));
	assert(mdss_dsi_panel_reset(panel, 0) == 0);
	assert((size_t)count == ARRAY_SIZE(expected));
	assert(!memcmp(changes, expected, sizeof(expected)));
	assert_released();

	panel->panel_info.cont_splash_enabled = true;
	assert(mdss_dsi_panel_reset(panel, 1) == 0 && !count);
	assert(owned[11] && owned[52]);
	assert(mdss_dsi_panel_reset(panel, 0) == 0 && count == 4);
	assert_released();
	panel->panel_info.cont_splash_enabled = false;

	for (i = 0; i < ARRAY_SIZE(pins); ++i) {
		fail_request = pins[i];
		assert(mdss_dsi_panel_reset(panel, 1) == -EBUSY && !count);
		assert_released();
		fail_request = -1;
		fail_direction = pins[i];
		assert(mdss_dsi_panel_reset(panel, 1) == -EIO);
		assert_released();
		fail_direction = -1;
	}

	ctrl.disp_en_gpio = ctrl.disp_dcdc_gpio = -1;
	assert(mdss_dsi_panel_reset(panel, 1) == 0 && count == 6);
	assert(mdss_dsi_panel_reset(panel, 0) == 0 && count == 8);
	assert_released();
	puts("Pacific DCS packets, split ownership, reset, splash and GPIO failure tests passed");
	return 0;
}
C
"${HOSTCC:-cc}" -std=c99 -Wall -Wextra -Werror -I"$tmp" -I"$src" "$tmp/test.c" -o "$tmp/test"
"$tmp/test"
