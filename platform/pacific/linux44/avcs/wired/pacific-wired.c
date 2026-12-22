// SPDX-License-Identifier: GPL-2.0-only
/* Offline Pacific DPCM card candidate. No initcall or registration.
 * Both gates stay closed pending review of analog startup and isolation.
 */
#ifndef PACIFIC_HOST
#include <linux/of.h>
#include <sound/soc.h>
#include <sound/pcm_params.h>
#include <sound/q6afe-v2.h>
#include "qdsp6v2/msm-pcm-routing-v2.h"
#ifndef CONFIG_PACIFIC_BOARD
#error "Pacific kernel required"
#endif
#endif

static int pacific_block_probe(struct snd_soc_card *card)
{
	return -ECANCELED;
}

static int pacific_block_stream(struct snd_pcm_substream *stream)
{
	return -EPERM;
}

/* Refuse conversion to or from an unexpected stream instead of silently
 * narrowing the machine defaults to mono.
 */
static int pacific_format(struct snd_soc_pcm_runtime *rtd,
			   struct snd_pcm_hw_params *p)
{
	struct snd_interval *rate = hw_param_interval(p, SNDRV_PCM_HW_PARAM_RATE);
	struct snd_interval *ch = hw_param_interval(p, SNDRV_PCM_HW_PARAM_CHANNELS);
	struct snd_mask *fmt = hw_param_mask(p, SNDRV_PCM_HW_PARAM_FORMAT);

	if (!rtd->dai_link || !rtd->dai_link->dpcm_playback ||
	    rtd->dai_link->dpcm_capture || !rtd->dai_link->no_pcm ||
	    rtd->dai_link->be_id != MSM_BACKEND_DAI_SLIMBUS_6_RX ||
	    rate->empty || ch->empty || !snd_interval_single(rate) ||
	    !snd_interval_single(ch) || !snd_interval_test(rate, 48000) ||
	    !snd_interval_test(ch, 2) || !snd_mask_single(fmt) ||
	    !snd_mask_test(fmt, SNDRV_PCM_FORMAT_S16_LE))
		return -EINVAL;
	return 0;
}

/* tasha_get_channel_map copies the entire active list without a length
 * argument. Allow space for ALL codec ports before checking the length.
 */
static int pacific_slots(struct snd_pcm_substream *stream,
			 struct snd_pcm_hw_params *p)
{
	struct snd_soc_pcm_runtime *rtd = stream->private_data;
	unsigned int rx[16] = { 0 }, nr = 0;
	int rc;

	if (stream->stream != SNDRV_PCM_STREAM_PLAYBACK || !rtd ||
	    !rtd->cpu_dai || !rtd->codec_dai || !rtd->codec_dai->name ||
	    rtd->cpu_dai->id != 16396 ||
	    strcmp(rtd->codec_dai->name, "tasha_rx4") || pacific_format(rtd, p))
		return -EINVAL;

	rc = snd_soc_dai_get_channel_map(rtd->codec_dai, NULL, NULL, &nr, rx);
	if (rc)
		return rc;
	if (nr != 2 || rx[0] != 146 || rx[1] != 147)
		return -EINVAL;
	/* On this Q6 DAI the setter only caches port_config.slim_sch. */
	return snd_soc_dai_set_channel_map(rtd->cpu_dai, 0, NULL, nr, rx);
}

static const struct snd_soc_ops pacific_fe = {
	.startup = pacific_block_stream,
};

static const struct snd_soc_ops pacific_be = {
	.startup = pacific_block_stream,
	.hw_params = pacific_slots,
};

static struct snd_soc_dai_link pacific_links[] = {
	{
		.name = "Pacific LowLatency",
		.stream_name = "MultiMedia5",
		.cpu_dai_name = "MultiMedia5",
		.dynamic = 1,
		.dpcm_playback = 1,
		.codec_dai_name = "snd-soc-dummy-dai",
		.codec_name = "snd-soc-dummy",
		.be_id = MSM_FRONTEND_DAI_MULTIMEDIA5,
		.trigger = { SND_SOC_DPCM_TRIGGER_POST, SND_SOC_DPCM_TRIGGER_POST },
		.ops = &pacific_fe,
	}, {
		.name = LPASS_BE_SLIMBUS_6_RX,
		.stream_name = "Slimbus6 Playback",
		.codec_name = "tasha_codec",
		.codec_dai_name = "tasha_rx4",
		.be_id = MSM_BACKEND_DAI_SLIMBUS_6_RX,
		.no_pcm = 1,
		.dpcm_playback = 1,
		.be_hw_params_fixup = pacific_format,
		.ops = &pacific_be,
	},
};

static struct snd_soc_card pacific_card __used = {
	.name = "PacificWired",
	.owner = THIS_MODULE,
	.dai_link = pacific_links,
	.num_links = ARRAY_SIZE(pacific_links),
	.probe = pacific_block_probe,
};

/* The caller would hold the same DT references as the bind-only probe.
 * Never reuse the phone platforms by short name. Clear stale assignments
 * on every failure. No pin, rail, clock, codec or card operation here.
 */
static int __used pacific_attach(struct device_node *board,
				struct device_node *low, struct device_node *routing,
				struct device_node *rx)
{
	const char *model, *latency;
	u32 id;

	pacific_links[0].platform_of_node = NULL;
	pacific_links[1].platform_of_node = NULL;
	pacific_links[1].cpu_of_node = NULL;
	if (!board || !low || !routing || !rx ||
	    strcmp(board->full_name, "/") ||
	    of_property_read_string(board, "model", &model) ||
	    (strcmp(model, "Oculus Pacific CNC") && strcmp(model, "Oculus Pacific EVT")) ||
	    strcmp(low->full_name, "/soc/qcom,msm-pcm-low-latency") ||
	    strcmp(routing->full_name, "/soc/qcom,msm-pcm-routing") ||
	    strcmp(rx->full_name, "/soc/qcom,msm-dai-q6/qcom,msm-dai-q6-sb-6-rx") ||
	    !of_device_is_available(low) || !of_device_is_available(routing) ||
	    !of_device_is_available(rx) ||
	    !of_device_is_compatible(low, "qcom,msm-pcm-dsp") ||
	    !of_device_is_compatible(routing, "qcom,msm-pcm-routing") ||
	    !of_device_is_compatible(rx, "qcom,msm-dai-q6-dev") ||
	    !of_property_read_bool(low, "qcom,msm-pcm-low-latency") ||
	    of_property_read_string(low, "qcom,latency-level", &latency) ||
	    strcmp(latency, "regular") ||
	    of_property_read_u32(low, "qcom,msm-pcm-dsp-id", &id) || id != 1 ||
	    of_property_read_u32(rx, "qcom,msm-dai-q6-dev-id", &id) || id != 16396)
		return -ENODEV;
	pacific_links[0].platform_of_node = low;
	pacific_links[1].platform_of_node = routing;
	pacific_links[1].cpu_of_node = rx;
	return 0;
}
