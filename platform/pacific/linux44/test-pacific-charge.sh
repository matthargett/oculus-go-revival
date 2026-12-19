#!/bin/sh
# Run the actual selector and charger worker with a simulated fuel gauge and PMIC.
set -eu
src="${1:?expected patched kernel root}/drivers/power/supply/qcom"
here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
tmp=$(mktemp -d "${TMPDIR:-/tmp}/pacific-charge.XXXXXX")
trap 'rm -rf "$tmp"' EXIT
cat >"$tmp/check.c" <<'C'
#include <errno.h>
#include <stddef.h>
#include <stdbool.h>
#include <string.h>

#define main selector_checks
#include "test-charge.c"
#undef main
#define READ_ONCE(x) (x)
#define WRITE_ONCE(x, v) ((x) = (v))
#define container_of(p, type, field) ((type *)((char *)(p) - offsetof(type, field)))
#define dev_err_ratelimited(...) ((void)0)
#define dev_warn_ratelimited(...) ((void)disable_rc)
#define dev_err(...) ((void)0)
#define PM_PACIFIC_STAGE 32
#define PACIFIC_CHECK_MS 5000
#define PACIFIC_VOTER "PACIFIC_STAGE"
#define msecs_to_jiffies(x) (x)

struct work_struct { int dummy; };
struct delayed_work { struct work_struct work; int delay; };
struct smbchg_chip {
	struct pacific_charge_table pacific_table;
	struct delayed_work pacific_work;
	int pacific_ma, vfloat_mv, fastchg_current_ma;
	int battchg_suspend_votable, fcc_votable;
	bool pacific_blocked, batt_present, usb_present, dc_present, pacific_running;
	bool pacific_lock, awake;
	const struct pacific_charge_sample *bms_psy;
};

enum { SUSPEND, CURRENT, FLOAT, SAMPLE, REPLAY, WRITE, RESUME };
static int fail = -1;
static bool charging;
static struct smbchg_chip c;
static void *system_wq;
static int waiting, writes;

static int smbchg_charging_en(struct smbchg_chip *chip, bool enable)
{
	assert(chip->pacific_blocked);
	assert(!enable);
	if (fail == WRITE)
		return -EIO;
	charging = false;
	return 0;
}

static int vote(int voter, const char *client, bool enabled, int value)
{
	assert(!strcmp(client, PACIFIC_VOTER));
	if (voter == CURRENT) {
		assert(!charging && c.pacific_blocked && enabled);
		if (fail == CURRENT)
			return -EIO;
		c.fastchg_current_ma = value;
	} else {
		assert(voter == SUSPEND);
		if (fail == (enabled ? SUSPEND : RESUME))
			return -EIO;
		if (!enabled)
			assert(!c.pacific_blocked && c.fastchg_current_ma && c.vfloat_mv);
		charging = !enabled;
	}
	++writes;
	return 0;
}

static int rerun_election(int voter)
{
	assert(voter == CURRENT);
	return fail == REPLAY ? -EIO : 0;
}

static bool is_bms_psy_present(struct smbchg_chip *chip)
{
	return !!chip->bms_psy;
}

static int pacific_fg_sample(const struct pacific_charge_sample *input,
			     struct pacific_charge_sample *sample)
{
	if (fail == SAMPLE)
		return -ENODATA;
	*sample = *input;
	return 0;
}

static int smbchg_float_voltage_set(struct smbchg_chip *chip, int mv)
{
	assert(!charging && chip->pacific_blocked);
	if (fail == FLOAT)
		return -EIO;
	chip->vfloat_mv = mv;
	++writes;
	return 0;
}

static void smbchg_stay_awake(struct smbchg_chip *chip, int pm)
{
	assert(pm == PM_PACIFIC_STAGE);
	chip->awake = true;
}

static void smbchg_relax(struct smbchg_chip *chip, int pm)
{
	assert(pm == PM_PACIFIC_STAGE);
	chip->awake = false;
}

static void schedule_delayed_work(struct delayed_work *work, int delay)
{
	assert(delay == 5000);
	work->delay = delay;
	++waiting;
}

static void mod_delayed_work(void *queue, struct delayed_work *work, int delay)
{
	assert(queue == system_wq && !delay && c.pacific_lock);
	work->delay = delay;
	waiting = 1;
}

static void cancel_delayed_work_sync(struct delayed_work *work)
{
	assert(work == &c.pacific_work && !c.pacific_lock);
	waiting = 0;
}

static void mutex_lock(bool *held) { assert(!*held); *held = true; }
static void mutex_unlock(bool *held) { assert(*held); *held = false; }
C
sed -n '/^static int pacific_inhibit(/,/^#endif/{ /^#endif/!p; }' \
    "$src/qpnp-smbcharger.c" >>"$tmp/check.c"
cat >>"$tmp/check.c" <<'C'

static void run_once(void)
{
	assert(waiting == 1);
	waiting = 0;
	pacific_stage_work(&c.pacific_work.work);
}

int main(void)
{
	struct pacific_charge_sample sample = { 250, 110, 3750 };
	int unchanged;

	assert(selector_checks() == 0);
	c.pacific_table = stock;
	c.fcc_votable = CURRENT;
	c.battchg_suspend_votable = SUSPEND;
	c.pacific_blocked = true;
	pacific_stage_event(&c);
	assert(!waiting);
	c.pacific_running = true;
	c.usb_present = true;
	pacific_stage_event(&c);
	run_once();
	assert(c.pacific_blocked && !charging && waiting && c.awake);
	c.batt_present = true;
	run_once();
	assert(!charging);
	c.bms_psy = &sample;
	run_once();
	assert(charging && c.fastchg_current_ma == 1400 && c.vfloat_mv == 4160);
	unchanged = writes;
	run_once();
	assert(writes == unchanged);

	sample.cycles = 200;
	sample.mv = 3800;
	run_once();
	assert(charging && c.fastchg_current_ma == 800);
	sample.cycles = 1100;
	run_once();
	assert(c.pacific_blocked && !charging);
	sample.mv = 3500;
	run_once();
	assert(charging && c.vfloat_mv == 3600 && c.fastchg_current_ma == 800);

	c.usb_present = false;
	pacific_stage_event(&c);
	run_once();
	assert(!waiting && !charging && !c.awake);
	c.dc_present = true;
	pacific_stage_event(&c);
	run_once();
	assert(charging && c.awake);

	for (fail = SUSPEND; fail <= RESUME; fail++) {
		sample.cycles = 0;
		run_once();
		assert(!charging);
		sample.cycles = 110;
		run_once();
		assert(!charging && c.pacific_blocked);
	}
	fail = -1;
	run_once();
	assert(charging);
	pacific_stage_stop(&c);
	pacific_stage_event(&c);
	assert(!waiting && !charging && !c.awake && !c.pacific_running);
	puts("Charge work, BMS loss, USB/DC events, injected failures and teardown passed");
	return 0;
}
C
"${CC:-cc}" -std=c11 -Wall -Wextra -Werror -Wno-sign-compare \
    -I"$src" -I"$here" "$tmp/check.c" -o "$tmp/check"
"$tmp/check"
