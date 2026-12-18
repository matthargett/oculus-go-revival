/* SPDX-License-Identifier: GPL-2.0-only */
/* Host-only. Compile the actual SLIMbus and codec callbacks with test
 * doubles at the external bus, devres and MAD list boundaries. */
#include <assert.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
enum { WCD9335=1, SLIM_SINK=1, SLIM_SRC=2, WCD9XXX_INTERFACE_TYPE_SLIMBUS=3,
       AIF4_MAD_TX=0, TASHA_TX13=13, TASHA_TX12=12, TASHA_TX_MAX=16, TASHA_RX_MAX=13 };
struct slim_device { u8 laddr; };
struct wcd9xxx_ch { int list; unsigned ch_num, port, sph; u16 ch_h; };
struct wcd9xxx {
    struct slim_device *slim;
    int type;
    unsigned num_rx_port, num_tx_port;
    struct wcd9xxx_ch *rx_chs, *tx_chs;
};
struct wcd9xxx_codec_dai_data { int wcd9xxx_ch_list; };
struct tasha_priv { int intf_type; struct wcd9xxx_codec_dai_data dai[1]; };
struct device { struct wcd9xxx *parent; };
struct snd_soc_codec { struct device *dev; struct tasha_priv *priv; };
struct snd_soc_dai { struct snd_soc_codec *codec; };
#define IS_ENABLED(x) 1
#define INIT_LIST_HEAD(p) (*(p) = 1)
#define BUILD_BUG_ON(x) _Static_assert(!(x), "map width")
#define kfree(x) abort()
#define pr_err(...) ((void)0)
#define pr_debug(...) ((void)0)
#define dev_get_drvdata(x) (x)
#define snd_soc_codec_get_drvdata(c) ((c)->priv)
#define TASHA_IS_2_0(x) version
static int fail_step, calls, released, acquired, version;
static int refs[256];
static struct slim_device bus = {7};
static struct wcd9xxx_ch channels[29];
static struct wcd9xxx core = {&bus, WCD9335, 0, 0, channels, channels+13};
static struct tasha_priv priv = {.intf_type=WCD9XXX_INTERFACE_TYPE_SLIMBUS};
static struct device dev = {&core};
static struct snd_soc_codec codec = {&dev, &priv};
static struct snd_soc_dai dai = {&codec};
static int mad;

static void list_add_tail(int *entry, int *head)
{
    assert(head == &priv.dai[0].wcd9xxx_ch_list);
    assert(entry == &core.tx_chs[version ? 13 : 12].list && *entry == 1);
    ++mad;
}
static int wcd9xxx_configure_ports(struct wcd9xxx *wcd)
{
    assert(wcd == &core);
    return 0;
}
static int slim_get_slaveport(u8 la, unsigned port, unsigned *handle, u32 dir)
{
    assert(la == 7 && (port < 13 ? dir == SLIM_SINK : dir == SLIM_SRC));
    if (++calls == fail_step) return -ENODEV;
    *handle = port;
    return 0;
}
static int slim_query_ch(struct slim_device *sb, unsigned ch, u16 *handle)
{
    assert(sb == &bus && ch >= 128 && ch <= 156 && !refs[ch]);
    if (++calls == fail_step) return -ENOSPC;
    *handle = ch;
    ++refs[ch];
    ++acquired;
    return 0;
}
static int slim_dealloc_ch(struct slim_device *sb, u16 handle)
{
    assert(sb == &bus && handle < 256 && refs[handle] == 1);
    --refs[handle];
    ++released;
    return 0;
}
static int wcd9xxx_alloc_slim_sh_ch(struct wcd9xxx *, u8, u32, struct wcd9xxx_ch *, u32);
static int wcd9xxx_dealloc_slim_sh_ch(struct slim_device *, u32, struct wcd9xxx_ch *);
int wcd9xxx_deinit_slimslave(struct wcd9xxx *);
#include "channels.inc"

static unsigned rx[13], tx[16];

static int setup(void)
{
    return tasha_set_channel_map(&dai, 16, tx, 13, rx);
}

static void clean(void)
{
    assert(core.rx_chs == channels && core.tx_chs == channels+13);
    assert(!core.num_rx_port && !core.num_tx_port && acquired == released);
    for (int i=0; i<256; ++i) assert(!refs[i]);
}

int main(void)
{
    for (unsigned i=0; i<29; i++) channels[i].port = i;
    for (unsigned i=0; i<13; i++) rx[i] = 144+i;
    for (unsigned i=0; i<16; i++) tx[i] = 128+i;
    for (fail_step=1; fail_step<=58; ++fail_step) {
        calls = acquired = released = 0;
        assert(setup() == (fail_step & 1 ? -ENODEV : -ENOSPC));
        assert(!mad && calls == fail_step && acquired == (fail_step-1)/2);
        clean();
        wcd9xxx_deinit_slimslave(&core);
        clean();
    }
    fail_step = calls = 0;
    for (unsigned i=0; i<29; ++i) {
        unsigned *slot = i<13 ? &rx[i] : &tx[i-13];
        ++*slot;
        assert(setup() == -EINVAL);
        --*slot;
    }
    assert(tasha_set_channel_map(&dai, 15, tx, 13, rx) == -EINVAL);
    assert(tasha_set_channel_map(&dai, 16, tx, 14, rx) == -EINVAL);
    assert(tasha_set_channel_map(&dai, 16, tx, 13, NULL) == -EINVAL);
    core.slim = NULL;
    assert(setup() == -ENODEV);
    core.slim = &bus;
    core.tx_chs = NULL;
    assert(setup() == -EINVAL);
    core.tx_chs = channels + 13;
    core.rx_chs = NULL;
    assert(setup() == -EINVAL);
    core.rx_chs = channels;
    assert(!calls && !mad);
    for (version=0; version<=1; ++version) {
        calls = acquired = released = mad = 0;
        assert(!setup() && mad == 1 && acquired == 29);
        assert(core.num_rx_port == 13 && core.num_tx_port == 16);
        assert(core.rx_chs[2].ch_num == 146 && core.rx_chs[3].ch_num == 147);
        assert(setup() == -EBUSY && calls == 58 && mad == 1);
        wcd9xxx_deinit_slimslave(&core);
        wcd9xxx_deinit_slimslave(&core);
        clean();
    }
    puts("PASS 58 allocation faults, 29 altered slots, bad inputs, retry, both MAD variants");
}
