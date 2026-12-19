// SPDX-License-Identifier: GPL-2.0-only
/* The pinned soc-core.c calls card->probe after binding DAI links and
 * before probing any component. Always cancel in that callback. */
#include <linux/device.h>
#include <sound/soc.h>

/* Use the standard Qualcomm DPCM frontend and the actual wired codec DAI.
 * We do not supply machine ops, init callbacks, mixer settings or clocks.
 * be_id and hardware params are not used for binding. */
static struct snd_soc_dai_link pacific_links[2] = {
    {
        .name = "Pacific MM5",
        .stream_name = "MultiMedia5",
        .cpu_dai_name = "MultiMedia5",
        .dynamic = 1,
        .dpcm_playback = 1,
        .codec_dai_name = "snd-soc-dummy-dai",
        .codec_name = "snd-soc-dummy",
    }, {
        .name = "SLIMBUS_6_RX",
        .stream_name = "Slimbus6 Playback",
        .codec_name = "tasha_codec",
        .codec_dai_name = "tasha_rx4",
        .no_pcm = 1,
        .dpcm_playback = 1,
    },
};

static bool pacific_bound;

/* No branch here can return success. Reaching this function means that
 * soc_bind_dai_link found each CPU DAI, codec DAI and platform. */
static int pacific_stop_before_components(struct snd_soc_card *card)
{
    struct snd_soc_pcm_runtime *fe = &card->rtd[0];
    struct snd_soc_pcm_runtime *be = &card->rtd[1];

    if (card->num_rtd == 2 && !card->instantiated &&
        fe->cpu_dai && fe->platform && fe->codec_dai &&
        be->cpu_dai && be->platform && be->codec_dai && be->codec &&
        !fe->cpu_dai->probed && !be->cpu_dai->probed &&
        !be->codec_dai->probed && !be->codec_dai->component->card &&
        !strcmp(fe->cpu_dai->name, "MultiMedia5") &&
        !strcmp(be->codec_dai->name, "tasha_rx4") &&
        !strcmp(be->codec_dai->component->name, "tasha_codec") &&
        fe->platform->dev->of_node == pacific_links[0].platform_of_node &&
        be->platform->dev->of_node == pacific_links[1].platform_of_node &&
        be->cpu_dai->component->dev->of_node == pacific_links[1].cpu_of_node)
        pacific_bound = true;

    return -ECANCELED;
}

static struct snd_soc_card pacific_card = {
    .name = "PacificBind",
    .owner = THIS_MODULE,
    .dai_link = pacific_links,
    .num_links = ARRAY_SIZE(pacific_links),
    .probe = pacific_stop_before_components,
};

static void pacific_bind_only(void)
{
    struct device_node *low = of_find_node_by_path("/soc/qcom,msm-pcm-low-latency");
    struct device_node *routing = of_find_node_by_path("/soc/qcom,msm-pcm-routing");
    struct device_node *rx = of_find_node_by_path(
        "/soc/qcom,msm-dai-q6/qcom,msm-dai-q6-sb-6-rx");
    struct device *dev;
    int rc = -ENODEV;
    u32 id = 0;

    if (!low || !routing || !rx || !of_device_is_available(low) ||
        !of_device_is_available(routing) || !of_device_is_available(rx) ||
        !of_device_is_compatible(rx, "qcom,msm-dai-q6-dev") ||
        of_property_read_u32(rx, "qcom,msm-dai-q6-dev-id", &id) || id != 16396)
        goto done;

    dev = root_device_register("pacific-bind");
    if (IS_ERR(dev)) {
        rc = PTR_ERR(dev);
        goto done;
    }
    pacific_card.dev = dev;
    pacific_links[0].platform_of_node = low;
    pacific_links[1].platform_of_node = routing;
    pacific_links[1].cpu_of_node = rx;
    rc = snd_soc_register_card(&pacific_card);
    root_device_unregister(dev);
done:
    of_node_put(rx);
    of_node_put(routing);
    of_node_put(low);
    pr_info("pacific-bind: MM5 rx=%u tasha_rx4 matched=%d register_rc=%d instantiated=%d\n",
            id, pacific_bound, rc, pacific_card.instantiated);
}
