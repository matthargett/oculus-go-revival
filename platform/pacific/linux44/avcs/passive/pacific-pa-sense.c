// SPDX-License-Identifier: GPL-2.0-only
/* Opt-in built-in for the card-disabled Pacific RAM lab.
 * Query only the two board speaker groups through read-only pinconf.
 * Never request GPIOs, select a mux state or acquire a regulator. */
#include <linux/init.h>
#include <linux/kernel.h>
#include <linux/of.h>
#include <linux/workqueue.h>
#include <linux/pinctrl/pinctrl.h>
#include <linux/pinctrl/pinconf-generic.h>
#include "core.h"
#include "pinconf.h"

#if !defined(CONFIG_PACIFIC_BOARD) || !defined(CONFIG_GENERIC_PINCONF)
#error Requires the Pacific 4.4 RAM lab pinctrl implementation
#endif

static bool pacific_pa_pin(struct device_node *card, struct device_node *tlmm,
                           const char *key, u32 pin)
{
    struct of_phandle_args args;
    bool match;

    if (of_parse_phandle_with_args(card, key, "#gpio-cells", 0, &args))
        return false;
    match = args.np == tlmm && args.args_count == 2 &&
            args.args[0] == pin && args.args[1] == 0;
    of_node_put(args.np);
    return match;
}

static bool pacific_pa_wiring(struct device_node *tlmm)
{
    struct device_node *root, *card, *panel, *rail = NULL, *bl = NULL;
    const char *model, *name, *status;
    bool match = false;

    root = of_find_node_by_path("/");
    card = of_find_node_by_path("/soc/sound-9335");
    panel = of_find_node_by_path("/soc/qcom,mdss_dsi@0/qcom,mdss_dsi_ctrl0@994000");
    if (!tlmm || !root || !card || !panel ||
        of_property_read_string(root, "model", &model) ||
        (strcmp(model, "Oculus Pacific EVT") && strcmp(model, "Oculus Pacific CNC")) ||
        of_property_read_string(card, "status", &status) || strcmp(status, "disabled") ||
        !of_device_is_compatible(tlmm, "qcom,msm8996-pinctrl") ||
        !pacific_pa_pin(card, tlmm, "qcom,msm-spk-l-ext-pa", 59) ||
        !pacific_pa_pin(card, tlmm, "qcom,msm-spk-r-ext-pa", 60))
        goto done;

    rail = of_parse_phandle(card, "pa-vdd-supply", 0);
    bl = of_parse_phandle(panel, "bl_ic-supply", 0);
    match = rail && rail == bl &&
        !of_property_read_string(rail, "regulator-name", &name) &&
        !strcmp(name, "pmi8994_boost_5v");
done:
    of_node_put(bl);
    of_node_put(rail);
    of_node_put(panel);
    of_node_put(card);
    of_node_put(root);
    return match;
}

/* msm_config_group_get() implements PIN_CONFIG_OUTPUT by checking OE and
 * sampling the TLMM input bit. It does not inspect the output latch, the
 * physical amplifier, actual board voltage or whether this mux is GPIO. */
static int pacific_pa_read(const char *name, const char *group,
                           enum pin_config_param param)
{
    unsigned long config = pinconf_to_config_packed(param, 0);
    int rc = pin_config_group_get(name, group, &config);

    return rc ? rc : (int) pinconf_to_config_argument(config);
}

static void pacific_pa_sample(struct work_struct *work);
static DECLARE_DELAYED_WORK(pacific_pa_work, pacific_pa_sample);

static void pacific_pa_sample(struct work_struct *work)
{
    static unsigned int sample;
    struct device_node *node = of_find_node_by_path("/soc/pinctrl@1010000");
    struct pinctrl_dev *ctrl;
    const char *name;

    if (!pacific_pa_wiring(node)) {
        pr_info("pacific-pa: wiring gate failed, no pins read\n");
        goto done;
    }
    ctrl = get_pinctrl_dev_from_of_node(node);
    name = ctrl ? pinctrl_dev_get_devname(ctrl) : NULL;
    if (!name) {
        pr_info("pacific-pa: TLMM unavailable\n");
        goto done;
    }
    ++sample;
    pr_info("pacific-pa: sample=%u shared=pmi8994_boost_5v output59=%d input59=%d output60=%d input60=%d\n",
            sample,
            pacific_pa_read(name, "gpio59", PIN_CONFIG_OUTPUT),
            pacific_pa_read(name, "gpio59", PIN_CONFIG_INPUT_ENABLE),
            pacific_pa_read(name, "gpio60", PIN_CONFIG_OUTPUT),
            pacific_pa_read(name, "gpio60", PIN_CONFIG_INPUT_ENABLE));
    if (sample < 3)
        schedule_delayed_work(&pacific_pa_work,
                              msecs_to_jiffies(sample == 1 ? 3000 : 18000));
done:
    of_node_put(node);
}

static int __init pacific_pa_init(void)
{
    schedule_delayed_work(&pacific_pa_work, msecs_to_jiffies(1000));
    return 0;
}
late_initcall_sync(pacific_pa_init);
