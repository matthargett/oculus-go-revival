// SPDX-License-Identifier: GPL-2.0-only
/* Built only into the card-disabled, storage-free RAM test. No PCM,
 * routing, firmware loading, clocks, GPIO or mixer programming here.
 */
#include <linux/init.h>
#include <linux/kernel.h>
#include <linux/kobject.h>
#include <linux/of.h>
#include <linux/sysfs.h>
#include <sound/q6core.h>

#if !defined(CONFIG_PACIFIC_BOARD) || !defined(CONFIG_MSM_QDSP6_APRV2) || defined(CONFIG_HTC_AUDIO_DEBUG)
#error Unexpected Pacific configuration
#endif

static atomic_t avcs_attempted = ATOMIC_INIT(0);

static ssize_t pacific_avcs_show(struct kobject *kobj,
                struct kobj_attribute *attr, char *buf)
{
    int state;

    if (apr_get_q6_state() != APR_SUBSYS_LOADED)
        return -EAGAIN;
    if (atomic_cmpxchg(&avcs_attempted, 0, 1))
        return -EBUSY;

    /* In this kernel the helper returns 0 on send failure or timeout.
     * A zero result does not establish a reply. */
    state = q6core_is_adsp_ready();
    return scnprintf(buf, PAGE_SIZE, "%d\n", state);
}

static struct kobj_attribute pacific_avcs_attr =
    __ATTR(pacific_avcs_state, 0400, pacific_avcs_show, NULL);

static int __init pacific_avcs_init(void)
{
    struct device_node *card, *dsp, *root;
    const char *model, *status;
    bool usable;

    root = of_find_node_by_path("/");
    card = of_find_node_by_path("/soc/sound-9335");
    dsp = of_find_node_by_path("/soc/qcom,lpass@9300000");
    usable = root && card && dsp &&
        !of_property_read_string(root, "model", &model) &&
        (!strcmp(model, "Oculus Pacific EVT") || !strcmp(model, "Oculus Pacific CNC")) &&
        !of_property_read_string(card, "status", &status) &&
        !strcmp(status, "disabled") && of_device_is_available(dsp) &&
        of_device_is_compatible(dsp, "qcom,pil-tz-generic") &&
        of_property_match_string(dsp, "qcom,firmware-name", "adsp") == 0;
    of_node_put(dsp);
    of_node_put(card);
    of_node_put(root);
    if (!usable)
        return -ENODEV;

    return sysfs_create_file(kernel_kobj, &pacific_avcs_attr.attr);
}
late_initcall(pacific_avcs_init);
