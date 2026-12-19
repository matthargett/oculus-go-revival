/* SPDX-License-Identifier: GPL-2.0-only */
/* Host-only. Mock kernel objects with the fields needed by the extracted
 * code. Never use a private byte offset to inspect the real driver. */
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

struct msm_dai_q6_dai_data {
    unsigned status;
    struct {
        struct { unsigned short num_channels; unsigned char shared_ch_mapping[8]; } slim_sch;
    } port_config;
    unsigned tail;
};
struct snd_soc_dai;
struct operations {
    int (*set_channel_map)(struct snd_soc_dai *, unsigned, unsigned *, unsigned, unsigned *);
};
struct driver { int id; struct operations *ops; };
struct snd_soc_dai { struct driver *driver; struct msm_dai_q6_dai_data **dev; int id, probed, active; };
#define dev_get_drvdata(d) (*(d))
#define dev_dbg(...) ((void)0)
#define pr_debug(...) ((void)0)
#define pr_err(...) ((void)0)
#define dev_err(...) ((void)0)
#include "setter.inc"
static struct operations msm_dai_q6_ops = {msm_dai_q6_set_channel_map};
#include "check.inc"

enum { SNDRV_PCM_STREAM_PLAYBACK, SNDRV_PCM_STREAM_CAPTURE };
struct snd_soc_dpcm_runtime { int users, runtime, be_clients, fe_clients; };
struct substream { int runtime; };
struct snd_pcm_str {
    bool dev;
    int substream_count, substream_opened;
    struct substream *substream;
    int chmap_kctl,vol_kctl;
};
struct pcm { bool internal; int card; struct snd_pcm_str streams[2]; };
struct snd_soc_pcm_runtime {
    struct pcm *pcm;
    struct snd_soc_dai *cpu_dai, *codec_dai;
    struct snd_soc_dpcm_runtime dpcm[2];
};
static struct { int snd_card; } card = {1};
#define list_empty(p) (!*(p))
#define device_is_registered(p) (*(p))
#include "idle.inc"

int main(void)
{
    struct msm_dai_q6_dai_data data={0}, *ptr=&data;
    struct driver driver={SLIMBUS_6_RX, &msm_dai_q6_ops};
    struct snd_soc_dai cpu={&driver,&ptr,16396,1,0},dummy={0};
    struct substream stream={0};
    struct pcm pcm={false,1,{{true,1,0,&stream,1,1},{0}}};
    struct snd_soc_pcm_runtime link={&pcm,&cpu,&dummy,{{0},{0}}};
    unsigned rx[8]={146,147};
    assert(!pacific_q6_check_map(&cpu,false));
    assert(pacific_q6_check_map(&cpu,true)==-EIO);
    assert(msm_dai_q6_set_channel_map(&cpu,0,NULL,2,NULL)==-EINVAL);
    assert(msm_dai_q6_set_channel_map(&cpu,0,NULL,9,rx)==-EINVAL);
    assert(!pacific_q6_check_map(&cpu,false));
    assert(!msm_dai_q6_set_channel_map(&cpu,0,NULL,2,rx));
    assert(!pacific_q6_check_map(&cpu,true));
    assert(pacific_q6_check_map(&cpu,false)==-EIO);
    for (unsigned i=0;i<sizeof(data);i++) {
        ((unsigned char *)&data)[i]^=1;
        assert(pacific_q6_check_map(&cpu,true)==-EIO);
        ((unsigned char *)&data)[i]^=1;
    }
    for (unsigned i=144; i<157; ++i) for (unsigned j=144; j<157; ++j) {
        rx[0]=i; rx[1]=j;
        assert(!msm_dai_q6_set_channel_map(&cpu,0,NULL,2,rx));
        assert(pacific_q6_check_map(&cpu,true)==(i==146 && j==147 ? 0 : -EIO));
    }
#define DENY(f,v,old) f=v; assert(pacific_q6_check_map(&cpu,true)==-ENODEV); f=old
    DENY(cpu.id,16384,16396);
    DENY(cpu.active,1,0);
    DENY(cpu.probed,0,1);
    DENY(driver.id,16384,16396);
    DENY(driver.ops,NULL,&msm_dai_q6_ops);
    DENY(ptr,NULL,&data);
    for (int internal=0; internal<2; ++internal) {
        pcm.internal=internal;
        pcm.streams[0].dev=!internal;
        assert(pacific_idle(&link,internal));
        assert(!pacific_idle(&link,!internal));
#define BUSY(f) f=1; assert(!pacific_idle(&link,internal)); f=0
        BUSY(stream.runtime);
        BUSY(cpu.active);
        BUSY(dummy.active);
        BUSY(pcm.streams[0].substream_opened);
        BUSY(pcm.streams[1].substream_count);
        for (int s=0; s<2; ++s) {
            BUSY(link.dpcm[s].users);
            BUSY(link.dpcm[s].runtime);
            BUSY(link.dpcm[s].be_clients);
            BUSY(link.dpcm[s].fe_clients);
        }
    }
    puts("PASS 169 slot pairs, altered data, inactive DAI and PCM checks");
}
