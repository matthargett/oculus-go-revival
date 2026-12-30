// The uinput side: clones of the input devices that a kernel driver would
// register, for pads whose wire protocol is not HID or is not published.
// Only the setup that Linux 4.4 has is used (uinput version 4): one
// write of the legacy structure, which cannot carry axis resolutions.
// Force feedback is never declared: an upload on a uinput device has to
// be answered from user space, and the stock kernel of this headset
// crashed on that path.
#include "padsim.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>

#include <linux/uinput.h>

static const char *node_channel(unsigned node) {
    return node ? "uinput1" : "uinput0";
}

static int set_bit(unsigned slot, unsigned node, int fd, unsigned long request,
                   const char *name, unsigned long value) {
    return out_ioctl(slot, node_channel(node), fd, request, name, value, NULL);
}

static int create_node(unsigned slot, unsigned index, int fd, const struct device *device,
                       const struct evnode *node, bool realname) {
    struct uinput_user_dev setup;
    char phys[32];
    int result = 0;
    memset(&setup, 0, sizeof setup);
    snprintf(setup.name, sizeof setup.name, "%s%s%s", device->product, node->suffix,
             realname ? "" : " (sim)");
    setup.id.bustype = device->bus;
    setup.id.vendor = device->vendor;
    setup.id.product = device->product_id;
    setup.id.version = device->version;

    if (node->key_count) result |= set_bit(slot, index, fd, UI_SET_EVBIT, "UI_SET_EVBIT", EV_KEY);
    for (unsigned i = 0; i < node->key_count; i++)
        result |= set_bit(slot, index, fd, UI_SET_KEYBIT, "UI_SET_KEYBIT", node->keys[i].code);
    result |= set_bit(slot, index, fd, UI_SET_EVBIT, "UI_SET_EVBIT", EV_ABS);
    for (unsigned i = 0; i < node->abs_count; i++) {
        const struct evabs *abs = &node->abs[i];
        result |= set_bit(slot, index, fd, UI_SET_ABSBIT, "UI_SET_ABSBIT", abs->code);
        setup.absmin[abs->code] = abs->min;
        setup.absmax[abs->code] = abs->max;
        setup.absfuzz[abs->code] = abs->fuzz;
        setup.absflat[abs->code] = abs->flat;
    }
    if (node->sensors) {
        result |= set_bit(slot, index, fd, UI_SET_PROPBIT, "UI_SET_PROPBIT",
                          INPUT_PROP_ACCELEROMETER);
        result |= set_bit(slot, index, fd, UI_SET_EVBIT, "UI_SET_EVBIT", EV_MSC);
        result |= set_bit(slot, index, fd, UI_SET_MSCBIT, "UI_SET_MSCBIT", MSC_TIMESTAMP);
    }
    // Both nodes of a device share the phys string, as the two input
    // devices of one HID device do. Android pairs a sensor node with its
    // pad by it.
    snprintf(phys, sizeof phys, "pacific-padsim/%u", slot);
    result |= out_ioctl(slot, node_channel(index), fd, UI_SET_PHYS, "UI_SET_PHYS",
                        (unsigned long)phys, phys);
    if (result) return result;
    result = out_write(slot, node_channel(index), fd, &setup, sizeof setup);
    if (result) return result;
    return set_bit(slot, index, fd, UI_DEV_CREATE, "UI_DEV_CREATE", 0);
}

int uinput_create(unsigned slot, const int *fds, const struct device *device, bool realname,
                  struct evstate *ev) {
    memset(ev, 0, sizeof *ev);
    for (unsigned n = 0; n < device->node_count; n++) {
        int result = create_node(slot, n, fds[n], device, &device->nodes[n], realname);
        if (result) return result;
    }
    return 0;
}

// Runs on the helper thread, so it reads its arguments and nothing else.
int uinput_destroy(unsigned slot, const int *fds, const struct device *device) {
    int result = 0;
    for (unsigned n = 0; n < device->node_count; n++)
        result |= set_bit(slot, n, fds[n], UI_DEV_DESTROY, "UI_DEV_DESTROY", 0);
    return result;
}

static bool key_down(const struct evkey *key, const struct pad_state *state) {
    if (key->button >= K_DPAD_UP) return state->dpad >> (key->button - K_DPAD_UP) & 1;
    return state->buttons >> key->button & 1;
}

// One write per node and report: the values that changed, then the
// sync event. The kernel drops unchanged values anyway; not sending them
// keeps the dump readable.
int uinput_send(unsigned slot, const int *fds, const struct device *device,
                const struct pad_state *state, struct evstate *ev) {
    for (unsigned n = 0; n < device->node_count; n++) {
        const struct evnode *node = &device->nodes[n];
        struct input_event events[48];
        unsigned count = 0;
        memset(events, 0, sizeof events);
        for (unsigned i = 0; i < node->key_count; i++) {
            bool down = key_down(&node->keys[i], state);
            if (down == (ev->keys >> i & 1)) continue;
            ev->keys ^= 1u << i;
            events[count].type = EV_KEY;
            events[count].code = node->keys[i].code;
            events[count++].value = down;
        }
        for (unsigned i = 0; i < node->abs_count; i++) {
            int32_t value = ev_value(device, &node->abs[i], state);
            if (value == ev->last[n][i]) continue;
            ev->last[n][i] = value;
            events[count].type = EV_ABS;
            events[count].code = node->abs[i].code;
            events[count++].value = value;
        }
        // A sensor node reports its clock with every sample.
        if (node->sensors) {
            events[count].type = EV_MSC;
            events[count].code = MSC_TIMESTAMP;
            events[count++].value = (int32_t)(uint32_t)state->us;
        }
        if (!count) continue;
        events[count].type = EV_SYN;
        events[count++].code = SYN_REPORT;
        int result = out_write(slot, node_channel(n), fds[n], events, count * sizeof *events);
        if (result) return result;
    }
    return 0;
}
