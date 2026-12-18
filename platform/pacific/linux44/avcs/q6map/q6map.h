// SPDX-License-Identifier: GPL-2.0-only
/* Two disconnected MM5 and Q6 RX links for the isolated AVCS RAM lab.
 * No real codec, machine routes, routing platform, PCM open or AFE start.
 */
#include <linux/device.h>
#include <linux/of.h>
#include <sound/soc.h>
#include <sound/q6afe-v2.h>

#if defined(CONFIG_DEVTMPFS) || !defined(CONFIG_PACIFIC_BOARD)
#error This test requires the private Pacific RAM kernel without devtmpfs
#endif

int pacific_q6_check_map(struct snd_soc_dai *dai, bool mapped);

static int pacific_no_stream(struct snd_pcm_substream *stream)
{
    return -EPERM;
}

static const struct snd_soc_ops pacific_closed = {
    .startup = pacific_no_stream,
};

/* Independent registerless terminations. No edge joins MM_DL5 to RX. */
static const struct snd_soc_dapm_widget pacific_ends[] = {
    SND_SOC_DAPM_AIF_IN("MM_DL5", NULL, 0, SND_SOC_NOPM, 0, 0),
    SND_SOC_DAPM_AIF_OUT("MM_UL5", NULL, 0, SND_SOC_NOPM, 0, 0),
    SND_SOC_DAPM_AIF_OUT("SLIMBUS_6_RX", NULL, 0, SND_SOC_NOPM, 0, 0),
};

static struct snd_soc_dai_link links[] = {
    {
        .name = "Pacific MM5",
        .stream_name = "MultiMedia5",
        .cpu_dai_name = "MultiMedia5",
        .dynamic = 1,
        .dpcm_playback = 1,
        .codec_name = "snd-soc-dummy",
        .codec_dai_name = "snd-soc-dummy-dai",
        .be_id = 4, /* MSM_FRONTEND_DAI_MULTIMEDIA5 */
        .trigger = { SND_SOC_DPCM_TRIGGER_POST, SND_SOC_DPCM_TRIGGER_POST },
        .ops = &pacific_closed,
    }, {
        .name = "SLIMBUS_6_RX",
        .stream_name = "Slimbus6 Playback",
        .platform_name = "snd-soc-dummy",
        .codec_name = "snd-soc-dummy",
        .codec_dai_name = "snd-soc-dummy-dai",
        .no_pcm = 1,
        .dpcm_playback = 1,
        .be_id = 30, /* MSM_BACKEND_DAI_SLIMBUS_6_RX */
        .ops = &pacific_closed,
    },
};

static struct device_node *frontend;

static int pacific_bound(struct snd_soc_card *card)
{
    struct snd_soc_pcm_runtime *fe = card->rtd, *be;
    int i;

    if (card->num_links != 2 || card->num_rtd != 2 || !fe || card->num_dapm_routes)
        return -ENODEV;
    be = fe + 1;
    for (i = 0; i < 2; i++) {
        struct snd_soc_pcm_runtime *r = fe + i;

        if (r->dai_link != &links[i] || !r->cpu_dai || !r->cpu_dai->dev ||
            !r->codec_dai || !r->codec_dai->dev || !r->platform || !r->platform->dev ||
            r->num_codecs != 1 || !snd_soc_dai_is_dummy(r->codec_dai) ||
            r->codec_dai->dev->of_node || r->codec_dai->active ||
            r->cpu_dai->probed || r->cpu_dai->active ||
            r->dai_link->ops != &pacific_closed || r->dai_link->dpcm_capture)
            return -ENODEV;
    }
    if (strcmp(fe->cpu_dai->name, "MultiMedia5") ||
        fe->cpu_dai->dev->of_node != frontend ||
        fe->platform->dev->of_node != links[0].platform_of_node ||
        be->cpu_dai->dev->of_node != links[1].cpu_of_node ||
        !be->cpu_dai->driver || be->cpu_dai->driver->id != SLIMBUS_6_RX ||
        dev_get_drvdata(be->cpu_dai->dev) || !be->platform->component.name ||
        strcmp(be->platform->component.name, "snd-soc-dummy") ||
        be->platform->dev->of_node || !be->dai_link->no_pcm)
        return -ENODEV;
    return 0;
}

static struct snd_soc_card card = {
    .name = "PacificMap",
    .owner = THIS_MODULE,
    .dai_link = links,
    .num_links = ARRAY_SIZE(links),
    .dapm_widgets = pacific_ends,
    .num_dapm_widgets = ARRAY_SIZE(pacific_ends),
    .probe = pacific_bound,
};

static bool pacific_idle(struct snd_soc_pcm_runtime *r, bool internal)
{
    struct snd_pcm_str *pb, *cap;
    int i;

    if (!r->pcm || r->pcm->internal != internal || r->pcm->card != card.snd_card ||
        !r->cpu_dai->probed || r->cpu_dai->active || r->codec_dai->active)
        return false;
    for (i = 0; i < 2; i++) {
        struct snd_soc_dpcm_runtime *d = &r->dpcm[i];

        if (d->users || d->runtime || !list_empty(&d->be_clients) ||
            !list_empty(&d->fe_clients))
            return false;
    }
    pb = &r->pcm->streams[SNDRV_PCM_STREAM_PLAYBACK];
    cap = &r->pcm->streams[SNDRV_PCM_STREAM_CAPTURE];
    return device_is_registered(&pb->dev) != internal && pb->substream_count == 1 &&
        !pb->substream_opened && pb->substream && !pb->substream->runtime &&
        !cap->substream_count && !cap->substream &&
        (internal || (pb->chmap_kctl && pb->vol_kctl));
}

static bool pacific_no_pins(struct device_node *node, const char *match)
{
    return node && of_device_is_available(node) && of_device_is_compatible(node, match) &&
        !of_find_property(node, "pinctrl-names", NULL) &&
        !of_find_property(node, "pinctrl-0", NULL);
}

static void pacific_check_slots(void)
{
    struct device_node *low = of_find_node_by_path("/soc/qcom,msm-pcm-low-latency");
    struct device_node *cpu = of_find_node_by_path("/soc/qcom,msm-dai-fe");
    struct device_node *rx = of_find_node_by_path(
        "/soc/qcom,msm-dai-q6/qcom,msm-dai-q6-sb-6-rx");
    int rc = -ENODEV, stop = -ENODEV, initial = -ENODEV, set = -ENODEV, check = -ENODEV;
    struct device *dev, *q6dev = NULL;
    struct snd_soc_pcm_runtime *r;
    unsigned int slots[2] = {146, 147}, controls = 0;
    const char *level;
    bool idle = false, released = false;
    u32 id;

    BUILD_BUG_ON(SLIMBUS_6_RX != 16396);
    if (!pacific_no_pins(low, "qcom,msm-pcm-dsp") ||
        !pacific_no_pins(cpu, "qcom,msm-dai-fe") ||
        !pacific_no_pins(rx, "qcom,msm-dai-q6-dev") ||
        of_property_read_u32(rx, "qcom,msm-dai-q6-dev-id", &id) || id != 16396 ||
        !of_property_read_bool(low, "qcom,msm-pcm-low-latency") ||
        of_property_read_string(low, "qcom,latency-level", &level) ||
        strcmp(level, "regular") ||
        of_property_read_u32(low, "qcom,msm-pcm-dsp-id", &id) || id != 1)
        goto done;

    dev = root_device_register("pacific-map");
    if (IS_ERR(dev)) {
        rc = PTR_ERR(dev);
        goto done;
    }
    card.dev = dev;
    frontend = cpu;
    links[0].platform_of_node = low;
    links[1].cpu_of_node = rx;
    rc = snd_soc_register_card(&card);
    if (!rc) {
        r = card.rtd;
        if (card.instantiated && card.num_rtd == 2 && card.snd_card && r &&
            pacific_idle(r, false) && pacific_idle(r + 1, true)) {
            struct snd_soc_dai *q6 = r[1].cpu_dai;

            q6dev = get_device(q6->dev);
            controls = card.snd_card->controls_count;
            initial = pacific_q6_check_map(q6, false);
            if (!initial && q6dev) {
                set = snd_soc_dai_set_channel_map(q6, 0, NULL, ARRAY_SIZE(slots), slots);
                check = pacific_q6_check_map(q6, true);
                idle = pacific_idle(r, false) && pacific_idle(r + 1, true);
            }
        }
        stop = snd_soc_unregister_card(&card);
        if (q6dev) {
            released = !dev_get_drvdata(q6dev);
            put_device(q6dev);
        }
    }
    root_device_unregister(dev);
done:
    of_node_put(rx);
    of_node_put(cpu);
    of_node_put(low);
    pr_info("pacific-map: MM5 rx=16396 register=%d controls=%u zero=%d set=%d match146_147=%d idle=%d unregister=%d released=%d instantiated=%d\n",
            rc, controls, initial, set, check, idle, stop, released, card.instantiated);
}
