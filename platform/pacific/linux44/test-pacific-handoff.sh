#!/bin/sh
# Exercise the 4.4 splash handoff with stubbed MDP functions. No device needed.
set -eu
src=${1:?expected patched kernel root}
tmp=$(mktemp -d "${TMPDIR:-/tmp}/pacific-handoff.XXXXXX")
trap 'rm -rf "$tmp"' EXIT
cat >"$tmp/test.c" <<'C'
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

#define MDP_DUAL_LM_DUAL_DISPLAY 2
#define MDSS_MDP_PIPE_TYPE_RGB 1
#define MDSS_MDP_PIPE_TYPE_VIG 2
#define MDSS_MDP_PIPE_TYPE_DMA 4
#define MDSS_CLK_MDP_CORE 0
#define pr_err(...) ((void)0)
#define pr_debug(...) ((void)0)
#define IS_ERR_OR_NULL(p) (!(p) || (uintptr_t)(p) >= (uintptr_t)-4095)
#define PTR_ERR(p) ((intptr_t)(p))
#define ERR_PTR(rc) ((struct mdss_mdp_ctl *)(intptr_t)(rc))

struct mdss_mdp_ctl { int clk_rate; };
struct mdss_data_type { int dummy; };
struct mdss_overlay_private { struct mdss_mdp_ctl *ctl; bool handoff; };
struct msm_fb_data_type { int split_mode; };

static struct mdss_data_type data;
static struct mdss_overlay_private priv;
static struct mdss_mdp_ctl left, right, *initial, *split;
static int started, destroyed, cleanup, primary, secondary, start_rc, split_rc;
#define mfd_to_mdata(mfd) (&data)
#define mfd_to_mdp5_data(mfd) (&priv)
#define mdss_mdp_get_clk_rate(id, flag) 1
#define mdss_mdp_get_split_ctl(ctl) split
#define mdss_mdp_smp_handoff(d) 0

static struct mdss_mdp_ctl *__mdss_mdp_overlay_ctl_init(struct msm_fb_data_type *fb)
{
	assert(fb->split_mode == 2);
	if (!IS_ERR_OR_NULL(initial))
		priv.ctl = initial;
	return initial;
}
static int mdss_mdp_ctl_start(struct mdss_mdp_ctl *ctl, bool splash)
{
	assert(ctl == &left && splash);
	started++;
	return start_rc;
}
static int __mdss_mdp_ctl_handoff(struct msm_fb_data_type *fb,
	struct mdss_mdp_ctl *ctl, struct mdss_data_type *d)
{
	assert(fb->split_mode == 2 && d == &data);
	if (ctl == &left) {
		primary++;
		return 0;
	}
	assert(ctl == &right);
	secondary++;
	return split_rc;
}
static void mdss_mdp_handoff_cleanup_pipes(struct msm_fb_data_type *fb, int type)
{
	assert(fb->split_mode == 2 && priv.ctl == &left);
	cleanup |= type;
}
static void mdss_mdp_ctl_destroy(struct mdss_mdp_ctl *ctl)
{
	assert(ctl == &left);
	destroyed++;
}
C
sed -n '/^static int mdss_mdp_overlay_handoff(struct msm_fb_data_type \*mfd)$/,/^}/p' \
    "$src/drivers/video/fbdev/msm/mdss_mdp_overlay.c" >>"$tmp/test.c"
cat >>"$tmp/test.c" <<'C'
int main(void)
{
	struct msm_fb_data_type fb = {2};
	/* Missing peer returns -ENODEV. Split init already unwound its ctl. */
	initial = ERR_PTR(-ENODEV);
	assert(mdss_mdp_overlay_handoff(&fb) == -ENODEV);
	initial = ERR_PTR(-ENOMEM);
	assert(mdss_mdp_overlay_handoff(&fb) == -ENOMEM);
	initial = NULL;
	assert(mdss_mdp_overlay_handoff(&fb) == -ENODEV);
	assert(!started && !cleanup && !destroyed && !priv.ctl && !priv.handoff);

	initial = &left;
	start_rc = -EIO;
	assert(mdss_mdp_overlay_handoff(&fb) == -EIO);
	assert(started == 1 && cleanup == 7 && destroyed == 1 && !priv.ctl);

	start_rc = 0;
	assert(mdss_mdp_overlay_handoff(&fb) == -EPERM);
	assert(destroyed == 2 && primary == 1 && !secondary && !priv.ctl);

	split = &right;
	split_rc = -EIO;
	assert(mdss_mdp_overlay_handoff(&fb) == -EIO);
	assert(destroyed == 3 && primary == 2 && secondary == 1 && !priv.ctl);

	split_rc = 0;
	assert(mdss_mdp_overlay_handoff(&fb) == 0);
	assert(destroyed == 3 && primary == 3 && secondary == 2);
	assert(priv.ctl == &left && priv.handoff);
	puts("Pacific handoff error pointers, partial init cleanup and split success passed");
}
C
"${CC:-cc}" -std=c11 -Wall -Wextra -Werror "$tmp/test.c" -o "$tmp/test"
"$tmp/test"
