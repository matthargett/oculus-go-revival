/* SPDX-License-Identifier: GPL-2.0-only */
/* Execute the actual descriptor callbacks on a host. Replace the kernel's
 * DAI operations, hardware parameter types and DT queries with test doubles. */
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#define PACIFIC_HOST
#ifndef __used
#define __used __attribute__((used))
#endif
#define THIS_MODULE NULL
#define ARRAY_SIZE(x) (sizeof(x)/sizeof((x)[0]))
#define LPASS_BE_SLIMBUS_6_RX "SLIMBUS_6_RX"
typedef unsigned u32;
enum { SNDRV_PCM_HW_PARAM_RATE, SNDRV_PCM_HW_PARAM_CHANNELS, SNDRV_PCM_HW_PARAM_FORMAT };
enum { SNDRV_PCM_STREAM_PLAYBACK=0, SNDRV_PCM_FORMAT_S16_LE=2, SND_SOC_DPCM_TRIGGER_POST=1,
       MSM_FRONTEND_DAI_MULTIMEDIA5=4, MSM_BACKEND_DAI_SLIMBUS_6_RX=30 };
struct snd_interval { unsigned min,max,empty; };
struct snd_mask { unsigned bits; };
struct snd_pcm_hw_params { struct snd_interval values[2]; struct snd_mask format; };
#define hw_param_interval(p,k) (&(p)->values[k])
#define hw_param_mask(p,k) (&(p)->format)
#define snd_interval_single(i) ((i)->min==(i)->max)
#define snd_interval_test(i,n) ((i)->min<=(n)&&(i)->max>=(n))
#define snd_mask_single(f) (__builtin_popcount((f)->bits)==1)
#define snd_mask_test(f,n) (((f)->bits & (1u << (n))) != 0)
struct device_node {
    const char *full_name, *compatible, *string;
    bool available, low;
    unsigned id;
};
#define of_device_is_available(n) ((n)->available)
#define of_device_is_compatible(n,v) (!strcmp((n)->compatible,v))
#define of_property_read_bool(n,k) ((n)->low)
#define of_property_read_u32(n,k,p) (*(p)=(n)->id,0)
#define of_property_read_string(n,k,p) (*(p)=(n)->string,!(n)->string)
struct snd_soc_dai { unsigned id; const char *name; };
struct snd_pcm_substream { unsigned stream; void *private_data; };
struct snd_soc_ops {
    int (*startup)(struct snd_pcm_substream *);
    int (*hw_params)(struct snd_pcm_substream *,struct snd_pcm_hw_params *);
};
struct snd_soc_pcm_runtime {
    struct snd_soc_dai_link *dai_link;
    struct snd_soc_dai *cpu_dai, *codec_dai;
};
struct snd_soc_dai_link {
    const char *name,*stream_name,*cpu_dai_name,*codec_dai_name,*codec_name;
    int dynamic,dpcm_playback,dpcm_capture,be_id,no_pcm,trigger[2];
    const struct snd_soc_ops *ops;
    struct device_node *platform_of_node,*cpu_of_node;
    int (*be_hw_params_fixup)(struct snd_soc_pcm_runtime *,struct snd_pcm_hw_params *);
};
struct snd_soc_card {
    const char *name;
    void *owner;
    struct snd_soc_dai_link *dai_link;
    int num_links;
    int (*probe)(struct snd_soc_card *);
};

static int read_error, write_error, calls;
static unsigned slots[13]={146,147}, num=2;
static struct snd_soc_dai cpu={16396,"Q6"}, codec={0,"tasha_rx4"};
static int snd_soc_dai_get_channel_map(struct snd_soc_dai *d, unsigned *tn, unsigned *tx,
                                       unsigned *rn, unsigned *rx)
{
    assert(d==&codec && !tn && !tx && num<=13);
    *rn=num;
    memcpy(rx,slots,num*sizeof(unsigned));
    return read_error;
}
static int snd_soc_dai_set_channel_map(struct snd_soc_dai *d, unsigned tn, unsigned *tx,
                                       unsigned rn, unsigned *rx)
{
    assert(d==&cpu && !tn && !tx && rn==2 && rx[0]==146 && rx[1]==147);
    ++calls;
    return write_error;
}

#include "pacific-wired.c"

int main(void)
{
    struct device_node board={.full_name="/", .string="Oculus Pacific EVT"};
    struct device_node low={"/soc/qcom,msm-pcm-low-latency","qcom,msm-pcm-dsp","regular",1,1,1};
    struct device_node routing={"/soc/qcom,msm-pcm-routing","qcom,msm-pcm-routing",NULL,1,0,0};
    struct device_node rx={"/soc/qcom,msm-dai-q6/qcom,msm-dai-q6-sb-6-rx","qcom,msm-dai-q6-dev",NULL,1,0,16396};
    struct snd_soc_dai_link *fe=pacific_card.dai_link, *be=fe+1;
    struct snd_soc_pcm_runtime rtd={be,&cpu,&codec};
    struct snd_pcm_substream stream={0,&rtd};
    struct snd_pcm_hw_params p={{{48000,48000,0},{2,2,0}},{4}};
    assert(!pacific_attach(&board,&low,&routing,&rx));
    assert(fe->platform_of_node==&low && be->platform_of_node==&routing && be->cpu_of_node==&rx);
    assert(pacific_card.num_links==2 && fe->dynamic && fe->dpcm_playback && be->dpcm_playback);
    assert(!fe->dpcm_capture && !be->dpcm_capture && be->no_pcm && fe->be_id==4 && be->be_id==30);
    assert(!strcmp(fe->cpu_dai_name,"MultiMedia5") && !strcmp(be->name,"SLIMBUS_6_RX"));
    assert(!strcmp(be->codec_name,"tasha_codec") && !strcmp(be->codec_dai_name,"tasha_rx4"));
    assert(pacific_card.probe(&pacific_card)==-ECANCELED);
    assert(fe->ops->startup(&stream)==-EPERM && be->ops->startup(&stream)==-EPERM);
    assert(!be->be_hw_params_fixup(&rtd,&p));
    assert(!be->ops->hw_params(&stream,&p) && calls==1);
    write_error=-EIO;
    assert(be->ops->hw_params(&stream,&p)==-EIO && calls==2);
    write_error=0;
    read_error=-EAGAIN;
    assert(be->ops->hw_params(&stream,&p)==-EAGAIN);
    read_error=0;
#define BAD(x,y,z) x=y; assert(be->ops->hw_params(&stream,&p)==-EINVAL); x=z
    BAD(stream.stream,1,0);
    BAD(be->dpcm_capture,1,0);
    BAD(be->be_id,2,30);
    BAD(codec.name,"tasha_rx1","tasha_rx4");
    BAD(cpu.id,16384,16396);
    BAD(p.values[0].min,44100,48000);
    BAD(p.values[1].min,1,2);
    BAD(p.values[1].empty,1,0);
    BAD(p.format.bits,6,4);
    BAD(p.format.bits,1,4);
    for (unsigned i=0; i<=13; ++i) if (i!=2) { BAD(num,i,2); }
    for (unsigned i=144;i<157;i++) for (unsigned j=144;j<157;j++) {
        if (i==146 && j==147) continue;
        slots[0]=i; slots[1]=j;
        assert(be->ops->hw_params(&stream,&p)==-EINVAL);
    }
    assert(calls==2);
    for (unsigned i=16384; i<=16400; i++) {
        rx.id=i;
        if (i==16396) continue;
        assert(pacific_attach(&board,&low,&routing,&rx)==-ENODEV);
        assert(!fe->platform_of_node && !be->platform_of_node && !be->cpu_of_node);
    }
    rx.id=16396;
#define REJECT(x,y,z) x=y; assert(pacific_attach(&board,&low,&routing,&rx)==-ENODEV); x=z
    REJECT(low.string,"ultra","regular");
    REJECT(low.low,false,true);
    REJECT(low.id,0,1);
    REJECT(rx.available,false,true);
    REJECT(routing.available,false,true);
    REJECT(board.string,"phone","Oculus Pacific CNC");
    assert(!pacific_attach(&board,&low,&routing,&rx));
    puts("PASS two playback-only links, closed gates, DT, PCM and all 169 slot pairs");
}
