#!/bin/sh
# Host smoke tests for the DT parser and Qualcomm warm-reset decision.
# No PMIC access. Run against the patched kernel tree.
set -eu
src=${1:?expected patched kernel root}
tmp=$(mktemp -d "${TMPDIR:-/tmp}/pacific-boot.XXXXXX")
trap 'rm -rf "$tmp"' EXIT
cat > "$tmp/test.c" <<'C'
#include <assert.h>
#include <errno.h>
#include <limits.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
typedef uint32_t u32;
typedef uint64_t u64;

struct device_node { int len; bool legacy; };
struct device { struct device_node *of_node; void *data; };
struct platform_device { struct device dev; };
struct resource { u64 start; };
struct ramoops_platform_data {
	unsigned long mem_size, mem_address, mem_type, dump_oops;
	unsigned long record_size, console_size, ftrace_size, pmsg_size;
	struct { unsigned int ecc_size; } ecc_info;
};
#define dev_get_drvdata(dev) ((dev)->data)
#define dev_err(...) ((void)0)
#define dev_dbg(...) ((void)0)
#define pr_err(...) ((void)0)
#define pr_info(...) ((void)0)
#define of_node_put(node) ((void)(node))
#define resource_size(res) (0x100000)
#define of_property_read_bool(node, name) false
#define of_parse_phandle(node, name, index) (node)
static int of_address_to_resource(struct device_node *np, int i, struct resource *res)
{
	assert(!np->legacy && !i);
	res->start = 0x9ff00000;
	return 0;
}
static bool of_find_property(struct device_node *np, const char *name, int *len)
{
	assert(strstr(name, "-size"));
	*len = np->len;
	return np->len >= 0;
}
static int of_property_read_u32(struct device_node *np, const char *name, u32 *value)
{
	if (!strncmp(name, "android,", 8)) {
		if (!np->legacy)
			return -EINVAL;
		*value = strstr(name, "buffer-start") ? 0x12340000 :
			 strstr(name, "buffer-size") ? 0x80000 : 0x10000;
		return 0;
	}
	if (!strcmp(name, "ecc-size"))
		return -EINVAL;
	assert(np->len == 4);
	*value = 0x20000;
	return 0;
}
static int of_property_read_u64(struct device_node *np, const char *name, u64 *value)
{
	assert(np->len == 8 && strstr(name, "-size"));
	*value = 0x20000;
	return 0;
}
C
ram="$src/fs/pstore/ram.c"
sed -n '/^static void  *ramoops_of_init(/,/^}/p;
	/^static int ramoops_parse_dt_size(/,/^}/p;
	/^static int ramoops_parse_dt(/,/^}/p' "$ram" >> "$tmp/test.c"
cat >> "$tmp/test.c" <<'C'
static int parse(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct ramoops_platform_data *pdata = dev->data;
	int err = 0;
C
awk '/^static int ramoops_probe\(/ { probe=1 }
     probe && /^	if \(dev->of_node\)/ { copy=1 }
     copy { print }
     copy && /^	}/ { exit }' "$ram" >> "$tmp/test.c"
cat >> "$tmp/test.c" <<'C'
fail_out:
	return err;
}
#define CONFIG_QCOM_PRESERVE_MEM 1
#define PON_POWER_OFF_WARM_RESET 1
#define PON_POWER_OFF_HARD_RESET 7
#define qpnp_pon_system_pwr_off(type) (reset_type = (type))
#define qpnp_pon_check_hard_reset_stored() true
#define get_dload_mode() false
static int reset_type;
C
awk '/^static void msm_restart_prepare\(/ { copy=1 }
     copy && /^	if \(cmd != NULL\)/ { print "}"; exit }
     copy { print }' "$src/drivers/power/reset/msm-poweroff.c" >> "$tmp/test.c"
cat >> "$tmp/test.c" <<'C'
int main(void)
{
	struct device_node np = {0};
	struct ramoops_platform_data data;
	struct platform_device pdev = {.dev = {&np, &data}};
	unsigned long records;
	for (np.len = 1; np.len <= 8; np.len++) {
		memset(&data, 0, sizeof(data));
		if (np.len != 4 && np.len != 8) {
			assert(parse(&pdev) == -EOVERFLOW);
			continue;
		}
		assert(!parse(&pdev));
		assert(data.mem_address == 0x9ff00000);
		assert(data.mem_size == 0x100000);
		assert(data.record_size == 0x20000 && data.console_size == 0x20000);
		assert(data.ftrace_size == 0x20000 && data.pmsg_size == 0x20000);
		records = data.mem_size - data.console_size - data.ftrace_size - data.pmsg_size;
		assert(records / data.record_size == 5);
		assert(data.mem_address + records == 0x9ffa0000);
	}
	np.legacy = true;
	memset(&data, 0, sizeof(data));
	assert(!parse(&pdev));
	assert(data.mem_address == 0x12340000 && data.mem_size == 0x80000);
	assert(data.record_size == 0x10000 && data.ftrace_size == 0);
	msm_restart_prepare(NULL);
	assert(reset_type == PON_POWER_OFF_WARM_RESET);
	reset_type = 0;
	msm_restart_prepare("reboot");
	assert(reset_type == PON_POWER_OFF_WARM_RESET);
	puts("Ramoops single-cell, double-cell, malformed, legacy and warm-reset logic passed");
	return 0;
}
C
"${HOSTCC:-cc}" -std=c99 -Wall -Wextra -Werror "$tmp/test.c" -o "$tmp/test"
"$tmp/test"
