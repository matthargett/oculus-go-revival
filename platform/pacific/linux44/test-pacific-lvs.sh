#!/bin/sh
# Exercise the descriptor branch with simulated DT properties, no hardware.
set -eu
file="${1:?expected patched kernel root}/drivers/regulator/rpm-smd-regulator.c"
tmp=$(mktemp -d "${TMPDIR:-/tmp}/pacific-lvs.XXXXXX")
trap 'rm -rf "$tmp"' EXIT
cat > "$tmp/test.c" <<'C'
#include <assert.h>
#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <string.h>
typedef unsigned u32;
enum { RPM_REGULATOR_TYPE_VS=5 };
#define IS_ENABLED(x) (enabled)
struct node { int present, invalid; u32 uv; };
struct reg { struct { int n_voltages, fixed_uV; } rdesc; };
static int of_find_property(struct node *n, const char *prop, void *len)
{
    assert(!strcmp(prop,"fixed-voltage") && !len);
    return n->present;
}
static int of_property_read_u32(struct node *n, const char *prop, u32 *value)
{
    assert(!strcmp(prop,"fixed-voltage") && n->present);
    if (n->invalid) return -EINVAL;
    *value = n->uv;
    return 0;
}
static int describe(struct reg *reg, int regulator_type, int enabled, struct node *node)
{
    u32 val=0;
    int rc=0;
    memset(reg,0,sizeof(*reg));
C
sed -n '/if (regulator_type == RPM_REGULATOR_TYPE_VS) {/,/rc = of_property_read_u32(node, "qcom,set",/{
    /"qcom,set"/!p
}' "$file" >> "$tmp/test.c"
cat >> "$tmp/test.c" <<'C'
    return 0;
fail_free_reg:
    return rc;
}
int main(void)
{
    struct reg d;
    struct node n={1,0,1800000u};
    int vs=RPM_REGULATOR_TYPE_VS;
    assert(!describe(&d,vs,1,&n) && d.rdesc.n_voltages==1 && d.rdesc.fixed_uV==1800000);
    assert(d.rdesc.fixed_uV>=1710000 && d.rdesc.fixed_uV<=3600000);
    assert(!describe(&d,vs,0,&n) && !d.rdesc.n_voltages && !d.rdesc.fixed_uV);
    assert(!describe(&d,vs+1,1,&n) && d.rdesc.n_voltages==2 && !d.rdesc.fixed_uV);
    n.present=0;
    assert(!describe(&d,vs,1,&n) && !d.rdesc.n_voltages && !d.rdesc.fixed_uV);
    n.present=1;
    n.invalid=1;
    assert(describe(&d,vs,1,&n)==-EINVAL);
    n.invalid=0;
    n.uv=0;
    assert(describe(&d,vs,1,&n)==-EINVAL);
    n.uv=UINT_MAX;
    assert(describe(&d,vs,1,&n)==-EINVAL);
    puts("RPM fixed-switch descriptor, fallback and invalid property tests passed.");
    return 0;
}
C
"${CC:-cc}" -std=gnu11 -O2 -Wall -Wextra -Werror "$tmp/test.c" -o "$tmp/test"
"$tmp/test"
