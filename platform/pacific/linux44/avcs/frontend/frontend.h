// SPDX-License-Identifier: GPL-2.0-only
/* One no-stream registration in the isolated AVCS worker. No routing
 * platform, codec device, board machine, hardware backend or controls
 * supplied by this diagnostic. No /dev/snd or sound users in the image.
 */
#include <linux/device.h>
#include <linux/of.h>
#include <sound/soc.h>

#if defined(CONFIG_DEVTMPFS) || !defined(CONFIG_PACIFIC_BOARD)
#error This test requires the private Pacific RAM kernel without devtmpfs
#endif

static int pacific_refuse_stream(struct snd_pcm_substream *stream)
{
    return -EPERM;
}

static const struct snd_soc_ops pacific_fe_ops = {
    .startup = pacific_refuse_stream,
};

/* The FE driver adds both of these routes during DAI probe. Terminate
 * them at private registerless widgets instead of a routing platform. */
static const struct snd_soc_dapm_widget pacific_ends[] = {
    SND_SOC_DAPM_AIF_IN("MM_DL5", NULL, 0, SND_SOC_NOPM, 0, 0),
    SND_SOC_DAPM_AIF_OUT("MM_UL5", NULL, 0, SND_SOC_NOPM, 0, 0),
};

static struct snd_soc_dai_link pacific_fe = {
    .name = "Pacific MM5",
    .stream_name = "MultiMedia5",
    .cpu_dai_name = "MultiMedia5",
    .dynamic = 1,
    .dpcm_playback = 1,
    .codec_name = "snd-soc-dummy",
    .codec_dai_name = "snd-soc-dummy-dai",
    .be_id = 4, /* MSM_FRONTEND_DAI_MULTIMEDIA5 on the pinned 4.4 build */
    .trigger = { SND_SOC_DPCM_TRIGGER_POST, SND_SOC_DPCM_TRIGGER_POST },
    .ops = &pacific_fe_ops,
};

static struct device_node *pacific_fe_node;

static int pacific_check_link(struct snd_soc_card *card)
{
    struct snd_soc_pcm_runtime *rtd = card->rtd;

    if (card->num_links != 1 || card->num_rtd != 1 || !rtd ||
        rtd->dai_link != &pacific_fe || !rtd->cpu_dai || !rtd->cpu_dai->dev ||
        !rtd->codec_dai || !rtd->codec_dai->dev || !rtd->platform ||
        !rtd->platform->dev || rtd->num_codecs != 1 ||
        !snd_soc_dai_is_dummy(rtd->codec_dai) ||
        rtd->codec_dai->dev->of_node || rtd->codec_dai->active ||
        rtd->cpu_dai->probed || rtd->cpu_dai->active ||
        strcmp(rtd->cpu_dai->name, "MultiMedia5") ||
        rtd->cpu_dai->dev->of_node != pacific_fe_node ||
        rtd->platform->dev->of_node != pacific_fe.platform_of_node)
        return -ENODEV;
    return 0;
}

static struct snd_soc_card pacific_card = {
    .name = "PacificFE",
    .owner = THIS_MODULE,
    .dai_link = &pacific_fe,
    .num_links = 1,
    .dapm_widgets = pacific_ends,
    .num_dapm_widgets = ARRAY_SIZE(pacific_ends),
    .probe = pacific_check_link,
};

/* This runs synchronously once. Always unregister on successful probe. */
static void pacific_frontend_once(void)
{
    struct device_node *low = of_find_node_by_path("/soc/qcom,msm-pcm-low-latency");
    struct device_node *cpu = of_find_node_by_path("/soc/qcom,msm-dai-fe");
    int rc = -ENODEV, stop = -ENODEV;
    struct snd_soc_pcm_runtime *rtd;
    struct snd_pcm_str *pb, *cap;
    struct device *dev;
    const char *level;
    bool ready = false;
    unsigned int controls = 0;
    u32 id;

    if (!cpu || !low || !of_device_is_available(cpu) || !of_device_is_available(low) ||
        !of_device_is_compatible(cpu, "qcom,msm-dai-fe") ||
        !of_device_is_compatible(low, "qcom,msm-pcm-dsp") ||
        of_find_property(cpu, "pinctrl-names", NULL) ||
        of_find_property(low, "pinctrl-names", NULL) ||
        !of_property_read_bool(low, "qcom,msm-pcm-low-latency") ||
        of_property_read_string(low, "qcom,latency-level", &level) ||
        strcmp(level, "regular") ||
        of_property_read_u32(low, "qcom,msm-pcm-dsp-id", &id) || id != 1)
        goto done;

    dev = root_device_register("pacific-fe");
    if (IS_ERR(dev)) {
        rc = PTR_ERR(dev);
        goto done;
    }
    pacific_card.dev = dev;
    pacific_fe_node = cpu;
    pacific_fe.platform_of_node = low;
    rc = snd_soc_register_card(&pacific_card);
    if (!rc) {
        rtd = pacific_card.rtd;
        if (pacific_card.instantiated && pacific_card.num_rtd == 1 &&
            pacific_card.snd_card && rtd && rtd->pcm && !rtd->pcm->internal &&
            rtd->pcm->card == pacific_card.snd_card && rtd->cpu_dai->probed) {
            pb = &rtd->pcm->streams[SNDRV_PCM_STREAM_PLAYBACK];
            cap = &rtd->pcm->streams[SNDRV_PCM_STREAM_CAPTURE];
            controls = pacific_card.snd_card->controls_count;
            ready = device_is_registered(&pb->dev) && pb->substream_count == 1 &&
                !pb->substream_opened && pb->substream && !pb->substream->runtime &&
                !cap->substream_count && !cap->substream && !rtd->cpu_dai->active &&
                !rtd->codec_dai->active && pb->chmap_kctl && pb->vol_kctl && controls;
        }
        stop = snd_soc_unregister_card(&pacific_card);
    }
    root_device_unregister(dev);
done:
    of_node_put(cpu);
    of_node_put(low);
    pr_info("pacific-fe: MM5 register=%d ready=%d controls=%u unregister=%d instantiated=%d\n",
            rc, ready, controls, stop, pacific_card.instantiated);
}
