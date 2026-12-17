#!/usr/bin/env python3
"""Host checks for an imported and patched Pacific source tree.

The C fixtures compile the real FIFO reader and producer, SDP decision and
current setter with fake platform calls. They never touch a charger or an attached USB device.
"""
import argparse
import os
from pathlib import Path
import subprocess
import tempfile


def function(text, signature):
    start = text.index(signature + "\n{")
    return text[start:text.index("\n}", start) + 2] + "\n"


def require(ok, msg):
    if not ok:
        raise ValueError(msg)


def sensors(stock, tree):
    for name in ("minisensor.h", "lis2mdl.h"):
        rel = Path("include/uapi/linux/oculus") / name
        require((stock / rel).read_bytes() == (tree / rel).read_bytes(), str(rel))
    for name in ("minisensor-core.c", "lis2mdl.c"):
        rel = Path("drivers/staging/oculus") / name
        old, new = [(root / rel).read_text() for root in (stock, tree)]
        irq = "static irqreturn_t isr_primary(int irq, void *p)"
        require(function(old, irq) == function(new, irq), f"{rel} hard IRQ timestamp changed")
        require("IRQ_NOAUTOEN | IRQ_DISABLE_UNLAZY" in new, f"{rel} probe IRQ gate")
        require("IRQF_ONESHOT" in new and "memdup_user(op.buf, op.len)" in new, str(rel))
    spi = (tree / "drivers/spi/spi_qsd.c").read_text()
    require("qcom,rt-priority" in spi and "master->rt = pdata->rt_priority" in spi,
            "SPI worker priority property")
    dts = (tree / "arch/arm/boot/dts/qcom/oculus-pacific.dtsi").read_text()
    require("qcom,rt-priority;" in dts and "lsm6dsl@0" in dts, "primary SPI IMU node")


FIFO_STUBS = """
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <stdbool.h>
#include <string.h>
#include <sys/types.h>
#define loff_t long long
#define __user
#define WARN_ON(x) (x)
#define mutex_lock(x) ((void)0)
#define mutex_unlock(x) ((void)0)
#define down_read(x) ((void)0)
#define up_read(x) ((void)0)
#define wake_up_interruptible(x) ((void)0)
#define wait_event_interruptible(q,c) (-EINTR)
#define list_for_each_entry(c,l,n) for (c = mf->reader; c; c = NULL)
typedef unsigned char u8;
struct file { int f_flags; void *private_data; };
struct miscfifo {
    struct { bool header_payload; } config;
    struct miscfifo_client *reader;
};
struct fifo {
    unsigned head, tail, used;
    u8 size[8], data[8][255];
};
struct miscfifo_client { struct miscfifo *mf; struct fifo fifo; };
#define kfifo_size(f) 512U
#define kfifo_len(f) ((f)->used)
#define kfifo_is_empty(f) (!(f)->used)
#define kfifo_peek_len(f) ((f)->size[(f)->head % 8])
static void kfifo_skip(struct fifo *f) {
    assert(f->head < f->tail);
    f->used -= kfifo_peek_len(f) + 1;
    ++f->head;
}
static void kfifo_in(struct fifo *f, const u8 *src, unsigned n) {
    assert(n <= 255 && f->used + n + 1 <= kfifo_size(f));
    assert(f->tail - f->head < 8);
    f->used += n + 1;
    f->size[f->tail % 8] = n;
    memcpy(f->data[f->tail++ % 8], src, n);
}
static int kfifo_to_user(struct fifo *f, char *dst, size_t n, unsigned *copied) {
    assert(f->head < f->tail && n >= kfifo_peek_len(f));
    *copied = kfifo_peek_len(f);
    memcpy(dst, f->data[f->head % 8], *copied);
    kfifo_skip(f);
    return 0;
}
"""
FIFO_CASES = """
int main(void) {
    struct miscfifo_client reader = {0};
    struct miscfifo mf = { .config.header_payload = true, .reader = &reader };
    struct file file = { O_NONBLOCK, &reader };
    reader.mf = &mf;
    u8 hdr[20] = { 42 }, data[255] = { 7 };
    char buf[275];
    assert(miscfifo_fop_read(&file, buf, sizeof(buf), NULL) == -EAGAIN);
    for (unsigned n = 1; n <= sizeof(data); ++n) {
        data[n - 1] = n;
        assert(miscfifo_send_header_payload(&mf, hdr, 20, data, n) == 0);
        assert(miscfifo_fop_read(&file, buf, n + 20, NULL) == n + 20);
        assert(!memcmp(buf, hdr, 20) && !memcmp(buf + 20, data, n));
    }
    assert(miscfifo_send_header_payload(&mf, hdr, 20, data, 255) == 0);
    assert(miscfifo_free_bytes(&reader) == 512 - 277);
    assert(miscfifo_send_header_payload(&mf, hdr, 20, data, 255) == 1);
    assert(miscfifo_send_header_payload(&mf, hdr, 20, data, 12) == 0);
    assert(miscfifo_fop_read(&file, buf, 274, NULL) == -ENOBUFS);
    assert(miscfifo_fop_read(&file, buf, 32, NULL) == 32);
    assert(!memcmp(buf, hdr, 20) && !memcmp(buf + 20, data, 12));
    assert(kfifo_is_empty(&reader.fifo));
    return 0;
}
"""


def fixture(source):
    with tempfile.TemporaryDirectory() as tmp:
        app = Path(tmp) / "check"
        subprocess.run([os.environ.get("HOSTCC", "cc"), "-std=c11", "-Wall", "-Werror",
                        "-x", "c", "-", "-o", app], input=source, text=True, check=True)
        subprocess.run([app], check=True, timeout=10)


def fifo(tree):
    text = (tree / "drivers/staging/oculus/miscfifo.c").read_text()
    body = text[text.index("#define REC_MAX_LENGTH"):text.index("EXPORT_SYMBOL(miscfifo_fop_read)")]
    body += function(text, "static unsigned int miscfifo_free_bytes(struct miscfifo_client *client)")
    body += text[text.index("int miscfifo_send_header_payload("):
                 text.index("EXPORT_SYMBOL(miscfifo_send_header_payload)")]
    fixture(FIFO_STUBS + body + FIFO_CASES)


USB_STUBS = """
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stddef.h>
#define CONFIG_PACIFIC_BOARD 1
#define min(a,b) ((a) < (b) ? (a) : (b))
#define dev_info(...) ((void)0)
#define dev_dbg(...) ((void)0)
#define dbg_event(...) ((void)0)
#define queue_work(...) assert(false)
#define dwc3_gadget_get_link_state(d) 0
#define platform_get_drvdata(p) (p)
#define container_of(ptr,t,m) ((t *)((char *)(ptr) - offsetof(t, m)))
#define READ_ONCE(x) (x)
#define WRITE_ONCE(x,y) ((x) = (y))
enum { POWER_SUPPLY_TYPE_USB = 1, POWER_SUPPLY_PROP_SDP_CURRENT_MAX,
       DWC3_ID_FLOAT, DRD_STATE_PERIPHERAL, USB_STATE_DEFAULT, DWC3_LINK_STATE_CMPLY };
union power_supply_propval { int intval; };
struct work_struct { int unused; };
struct dwc3 { struct { int state; } gadget; };
struct dwc3_msm {
    struct { struct work_struct work; } sdp_check;
    struct dwc3 *dwc3;
    int vbus_active, usb_compliance_mode, pacific_sdp_pending, usb_data_enabled;
    int in_restart, id_state, suspend, drd_state, usb_psy, max_power;
};
static int vote, type, result;
#define get_psy_type(m) type
static int power_supply_set_property(int psy, int key, union power_supply_propval *val) {
    assert(key == POWER_SUPPLY_PROP_SDP_CURRENT_MAX);
    vote = val->intval;
    return result;
}
"""
USB_CASES = """
int main(void) {
    struct dwc3 core = {0};
    struct dwc3_msm m = { .dwc3 = &core, .id_state = DWC3_ID_FLOAT,
        .drd_state = DRD_STATE_PERIPHERAL, .vbus_active = 1, .usb_data_enabled = 1 };
    vote = -1;
    type = POWER_SUPPLY_TYPE_USB;
    check_for_sdp_connection(&m.sdp_check.work);
    assert(vote == -1);
    int *blockers[] = { &m.in_restart, &m.suspend, &m.usb_compliance_mode };
    for (unsigned i = 0; i < 3; ++i) {
        *blockers[i] = m.pacific_sdp_pending = 1;
        check_for_sdp_connection(&m.sdp_check.work);
        assert(vote == -1);
        *blockers[i] = 0;
    }
    int *required[] = { &m.id_state, &m.vbus_active, &m.drd_state,
                        &m.usb_data_enabled, &type };
    for (unsigned i = 0; i < 5; ++i) {
        int saved = *required[i];
        *required[i] = 0;
        m.pacific_sdp_pending = 1;
        check_for_sdp_connection(&m.sdp_check.work);
        assert(vote == -1);
        *required[i] = saved;
    }
    core.gadget.state = USB_STATE_DEFAULT;
    m.pacific_sdp_pending = 1;
    check_for_sdp_connection(&m.sdp_check.work);
    assert(vote == -1);
    core.gadget.state = 0;
    m.pacific_sdp_pending = 1;
    check_for_sdp_connection(&m.sdp_check.work);
    assert(vote == 500000 && !m.pacific_sdp_pending);
    for (unsigned ma = 0; ma <= 900; ++ma) {
        assert(!dwc3_msm_gadget_vbus_draw(&m, ma));
        assert(vote == (int)(1000 * min(ma, 500U)));
    }
    result = -EIO;
    assert(dwc3_msm_gadget_vbus_draw(&m, 2) == -EIO);
    assert(m.max_power == 500);
    return 0;
}
"""


def usb(tree):
    text = (tree / "drivers/usb/dwc3/dwc3-msm.c").read_text()
    require("static bool pacific_legacy_sdp;" in text and
            "if (pacific_legacy_sdp && mdwc->extcon_vbus" in text, "SDP must be opt-in")
    body = function(text, "static int dwc3_msm_gadget_vbus_draw(struct dwc3_msm *mdwc, unsigned mA)")
    body += function(text, "static void check_for_sdp_connection(struct work_struct *w)")
    fixture(USB_STUBS + body + USB_CASES)


def objects(out):
    config = (out / ".config").read_text().splitlines()
    for key in ("PACIFIC_BOARD", "MISCFIFO", "OCULUS_MINISENSOR_SPI", "OCULUS_LIS2MDL_I2C",
                "SPI_QUP", "I2C_MSM_V2", "EXTCON", "USB_DWC3_QCOM", "USB_CONFIGFS_F_FS"):
        require(f"CONFIG_{key}=y" in config, key)
    for name in ("staging/oculus/miscfifo", "staging/oculus/minisensor-core",
                 "staging/oculus/lis2mdl", "usb/dwc3/dwc3-msm"):
        obj = (out / "drivers" / (name + ".o")).read_bytes()
        require(obj[:6] == b"\x7fELF\x02\x01" and obj[18:20] == b"\xb7\x00", name)
        if name.endswith("dwc3-msm"):
            require(b"IsPRSwap\x00" not in obj and b"PolicyIsDFP\x00" not in obj,
                    "Pixel role-swap globals in Pacific object")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("stock", type=Path)
    parser.add_argument("tree", type=Path)
    parser.add_argument("--out", type=Path, help="also inspect Kbuild objects")
    args = parser.parse_args()
    sensors(args.stock, args.tree)
    fifo(args.tree)
    usb(args.tree)
    if args.out:
        objects(args.out)
    print("Pacific sensor and USB checks passed")
