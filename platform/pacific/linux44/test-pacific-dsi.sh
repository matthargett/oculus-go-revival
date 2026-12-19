#!/bin/sh
# Replay Pacific's continuous-splash register state against the kernel code.
# Usage: sh test-pacific-dsi.sh /path/to/patched-kernel
set -eu
src="${1:?expected patched kernel root}/drivers/video/fbdev/msm"
tmp=$(mktemp -d "${TMPDIR:-/tmp}/pacific-dsi.XXXXXX")
trap 'rm -rf "$tmp"' EXIT
{
cat <<'C'
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

typedef uint32_t u32;
#define BIT(n) (1u << (n))
#define DSI_VIDEO_MODE 0
#define DSI_CMD_MODE 1
#define MIPI_VIDEO_PANEL 3
#define MIPI_INP(ptr) (*(u32 *)(ptr))
#define MIPI_OUTP(ptr, v) (*(u32 *)(ptr) = (v))
#define wmb() ((void)0)
#define pr_debug(...) ((void)0)
#define pr_err(...) ((void)0)
#define container_of(ptr, type, field) ((type *)(ptr))
#define mdss_dsi_sync_wait_enable(ctrl) ((ctrl)->sync)
struct mdss_panel_info {
	int type, dcs_cmd_by_left;
	struct { int mode; } mipi;
	struct { int denom; } pacific_bl;
};
struct mdss_panel_data { struct mdss_panel_info panel_info; };
struct mdss_dsi_ctrl_pdata {
	struct mdss_panel_data panel_data;
	unsigned char *ctrl_base;
	bool sync;
	int ndx;
};
C
grep -E '^#define DSI_INTR_(ERROR|BTA_DONE|CMD_MDP_DONE|CMD_DMA_DONE)_MASK[[:space:]]+' "$src/mdss_dsi.h"
sed -n '/^void mdss_dsi_op_mode_config(/,/^}/p' "$src/mdss_dsi_host.c"
cat <<'C'
static void after_link(struct mdss_panel_data *pdata, int rc)
{
	struct mdss_panel_info *pinfo = &pdata->panel_info;
	(void)pinfo;
	(void)rc;
C
sed -n '/case MDSS_EVENT_LINK_READY:/,/case MDSS_EVENT_UNBLANK:/p' "$src/mdss_dsi.c" |
	sed -n '/rc = mdss_dsi_on(pdata);/,/break;/p' | sed '1d;$d'
cat <<'C'
}
int main(void)
{
	const u32 lk_dma = 0x94000000;
	u32 regs[0x400 / sizeof(u32)];
	struct mdss_dsi_ctrl_pdata ctrl = {
		.ctrl_base = (unsigned char *)regs,
		.panel_data.panel_info.type = MIPI_VIDEO_PANEL,
	};
	struct mdss_panel_info *p = &ctrl.panel_data.panel_info;
	unsigned i;
	for (i = 0; i < 64; ++i) {
		const int rc = (i & 1) ? -1 : 0;
		bool restore = false;
		p->pacific_bl.denom = (i & 2) ? 10000 : 0;
		p->dcs_cmd_by_left = !!(i & 4);
		p->mipi.mode = (i & 8) ? DSI_CMD_MODE : DSI_VIDEO_MODE;
		ctrl.ndx = !!(i & 16);
		ctrl.sync = !!(i & 32);
		regs[0x004 / 4] = 0x1f7;
		regs[0x03c / 4] = lk_dma;
		regs[0x110 / 4] = 0;
#ifdef CONFIG_PACIFIC_BOARD
		restore = !rc && p->pacific_bl.denom && p->dcs_cmd_by_left &&
			p->mipi.mode == DSI_VIDEO_MODE;
#endif
		after_link(&ctrl.panel_data, rc);
		assert(regs[0x004 / 4] == (restore ? 0x1f3 : 0x1f7));
		assert(regs[0x03c / 4] ==
			((restore && !ctrl.sync) ? 0x14000000u : lk_dma));
		assert(regs[0x110 / 4] == (restore ? 0x02200002u : 0));
	}
	puts("64 DSI LINK_READY cases verified");
	return 0;
}
C
} > "$tmp/test.c"
for board in -DCONFIG_PACIFIC_BOARD -UCONFIG_PACIFIC_BOARD; do
	"${HOSTCC:-cc}" -std=c11 -Wall -Wextra -Werror "$board" "$tmp/test.c" -o "$tmp/test"
	"$tmp/test"
done
