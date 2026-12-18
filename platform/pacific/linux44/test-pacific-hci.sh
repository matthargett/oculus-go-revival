#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
# Exercise the actual patched HCI UART registration and line-discipline close.
# The mocks count object lifetimes and model work completing during teardown.
set -eu
src=${1:?expected a patched kernel source tree}
shift
file="$src/drivers/bluetooth/hci_ldisc.c"
tmp=$(mktemp -d "${TMPDIR:-/tmp}/pacific-hci.XXXXXX")
trap 'rm -rf "$tmp"' EXIT

cat >"$tmp/test.c" <<'C'
#include <assert.h>
#include <errno.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

#define BT_DBG(...) ((void)0)
#define BT_ERR(...) ((void)0)
#define container_of(p,t,f) ((t *)((char *)(p) - offsetof(t,f)))
#define set_bit(b,p) ((void)(*(p) |= 1UL<<(b)))
#define clear_bit(b,p) ((void)(*(p) &= ~(1UL<<(b))))
#define test_bit(b,p) (!!(*(p) & (1UL<<(b))))
static int test_and_clear_bit(unsigned bit,unsigned long *flags)
{
    int old=test_bit(bit,flags);
    clear_bit(bit,flags);
    return old;
}
enum { HCI_UART_REGISTERED, HCI_UART_PROTO_READY, HCI_UART_PROTO_SET };
enum { HCI_UART_RAW_DEVICE, HCI_UART_EXT_CONFIG, HCI_UART_RESET_ON_INIT,
       HCI_UART_CREATE_AMP, HCI_UART_INIT_PENDING };
enum { HCI_QUIRK_RAW_DEVICE, HCI_QUIRK_EXTERNAL_CONFIG, HCI_QUIRK_RESET_ON_CLOSE };
enum { HCI_UART, HCI_AMP, HCI_BREDR };
enum { hci_uart_open, hci_uart_close, hci_uart_flush, hci_uart_send_frame, hci_uart_setup };
struct work_struct { int pending; };
struct tty_struct { void *disc_data, *dev; };
struct hci_dev {
    int bus, manufacturer, dev_type, open, close, flush, send, setup;
    unsigned long quirks;
    void *uart, *parent;
};
struct hci_uart;
struct hci_uart_proto {
    int setup, manufacturer;
    int (*open)(struct hci_uart *);
    int (*close)(struct hci_uart *);
};
struct hci_uart {
    struct tty_struct *tty;
    struct hci_dev *hdev;
    struct work_struct init_ready, write_work;
    const struct hci_uart_proto *proto;
    unsigned long flags,hdev_flags;
    int proto_lock;
};

enum scenario { EMPTY, BAD_PROTO, OPEN_FAIL, ALLOC_FAIL, REGISTER_FAIL, IMMEDIATE,
                DEFER_CANCEL, DEFER_FAIL, DEFER_OK, RACE_FAIL, RACE_OK };
static enum scenario mode;
static struct hci_uart uart;
static struct hci_dev dev;
static struct tty_struct tty;
static int opened,closed,allocated,freed,attempted,registered,unregistered;
static int init_settled,drains,destroyed,released;
static void hci_uart_init_work(struct work_struct *work);
#define hci_set_drvdata(d,u) ((d)->uart=(u))
#define SET_HCIDEV_DEV(d,v) ((d)->parent=(v))
static int transport_open(struct hci_uart *hu)
{
    assert(hu==&uart);
    if (mode==OPEN_FAIL) return -EIO;
    opened++;
    return 0;
}
static int transport_close(struct hci_uart *hu)
{
    assert(hu==&uart && opened==1 && !closed);
    assert(!test_bit(HCI_UART_PROTO_READY,&hu->flags));
    if (registered) {
        assert(unregistered==1 && !freed && !hu->write_work.pending);
        assert(hu->proto_lock && init_settled);
        hu->write_work.pending=1; /* final callback must be drained too */
    }
    closed++;
    return 0;
}
static const struct hci_uart_proto *hci_uart_get_proto(int id)
{
    static const struct hci_uart_proto h4={0,0,transport_open,transport_close};
    return id==0 ? &h4 : NULL;
}
static struct hci_dev *hci_alloc_dev(void)
{
    if (mode==ALLOC_FAIL) return NULL;
    assert(!allocated);
    allocated++;
    return &dev;
}
static int hci_register_dev(struct hci_dev *d)
{
    assert(d==&dev && allocated && !freed && !attempted);
    assert(d->bus==HCI_UART && d->dev_type==HCI_BREDR && d->uart==&uart);
    attempted++;
    if (mode==REGISTER_FAIL || mode==DEFER_FAIL || mode==RACE_FAIL) return -EIO;
    registered++;
    return 0;
}
static void hci_unregister_dev(struct hci_dev *d)
{
    assert(d==&dev && registered==1 && !unregistered && !freed);
    assert(!tty.disc_data && init_settled && !closed && !released);
    assert(test_bit(HCI_UART_PROTO_READY,&uart.flags));
    unregistered++;
    uart.write_work.pending=1;
}
static void hci_free_dev(struct hci_dev *d)
{
    assert(d==&dev && allocated==1 && !freed && !released);
    assert(registered==unregistered && !uart.write_work.pending);
    if (registered) assert(init_settled && closed==1);
    freed++;
}
static void hci_uart_proto_lock(struct hci_uart *hu)
{
    assert(hu==&uart && !hu->proto_lock && !destroyed);
    hu->proto_lock=1;
}
static void hci_uart_proto_unlock(struct hci_uart *hu)
{
    assert(hu==&uart && hu->proto_lock && !destroyed);
    hu->proto_lock=0;
}
static void mutex_destroy(int *lock)
{
    assert(lock==&uart.proto_lock && !*lock && !destroyed && !released);
    destroyed++;
}
static void kfree(struct hci_uart *hu)
{
    assert(hu==&uart && !released && destroyed && !tty.disc_data);
    assert(init_settled && !hu->write_work.pending && !hu->flags);
    assert(allocated==freed && registered==unregistered && opened==closed);
    released++;
}
static void cancel_work_sync(struct work_struct *work)
{
    assert(!tty.disc_data && !released);
    if (work==&uart.init_ready) {
        assert(!init_settled);
        if (work->pending && (mode==RACE_OK || mode==RACE_FAIL))
            hci_uart_init_work(work);
        init_settled++;
    } else {
        assert(work==&uart.write_work && init_settled);
        drains++;
    }
    work->pending=0;
}
C

# Match definitions only. Kernel functions have a column-zero closing brace.
sed -n -e '/^static void hci_uart_init_work(struct work_struct \*work)$/,/^}/p' \
       -e '/^static void hci_uart_tty_close(struct tty_struct \*tty)$/,/^}/p' \
       -e '/^static int hci_uart_register_dev(struct hci_uart \*hu)$/,/^}/p' \
       -e '/^static int hci_uart_set_proto(struct hci_uart \*hu, int id)$/,/^}/p' \
       "$file" >>"$tmp/test.c"

cat >>"$tmp/test.c" <<'C'
static void run(enum scenario test)
{
    mode=test;
    uart=(struct hci_uart){.tty=&tty};
    tty=(struct tty_struct){.disc_data=&uart};
    memset(&dev,0,sizeof(dev));
    opened=closed=allocated=freed=attempted=registered=unregistered=0;
    init_settled=drains=destroyed=released=0;
    if (mode>=DEFER_CANCEL) set_bit(HCI_UART_INIT_PENDING,&uart.hdev_flags);
    if (mode!=EMPTY) {
        set_bit(HCI_UART_PROTO_SET,&uart.flags);
        int rc=hci_uart_set_proto(&uart,mode==BAD_PROTO ? 1 : 0);
        int expected=mode==BAD_PROTO ? -EPROTONOSUPPORT :
                     mode==OPEN_FAIL ? -EIO : mode==ALLOC_FAIL ? -ENOMEM :
                     mode==REGISTER_FAIL ? -ENODEV : 0;
        assert(rc==expected);
        if (rc) {
            assert(!uart.hdev);
            clear_bit(HCI_UART_PROTO_SET,&uart.flags);
        }
    }
    if (mode>=DEFER_CANCEL) {
        assert(allocated && !attempted);
        if (mode==DEFER_FAIL || mode==DEFER_OK) {
            hci_uart_init_work(&uart.init_ready);
            hci_uart_init_work(&uart.init_ready); /* second wake must do nothing */
            assert(!!uart.hdev==(mode==DEFER_OK));
        } else uart.init_ready.pending=1;
    }
    hci_uart_tty_close(&tty);
    hci_uart_tty_close(&tty); /* tty teardown can arrive twice */
    assert(!tty.disc_data && released==1 && destroyed==1 && init_settled==1);
    assert(opened==(mode>=ALLOC_FAIL) && closed==opened);
    assert(allocated==(mode>=REGISTER_FAIL) && freed==allocated);
    assert(attempted==(mode>=REGISTER_FAIL && mode!=DEFER_CANCEL));
    assert(registered==(mode==IMMEDIATE || mode==DEFER_OK || mode==RACE_OK));
    assert(unregistered==registered && (!registered || drains>=2));
}
int main(void)
{
    for (int n=EMPTY;n<=RACE_OK;n++) run((enum scenario)n);
    puts("Pacific H4 immediate, failed, deferred and racing teardown passed (11 cases)");
}
C
"${CC:-cc}" -std=c11 -Wall -Wextra -Werror -O2 "$@" "$tmp/test.c" -o "$tmp/test"
"$tmp/test"
