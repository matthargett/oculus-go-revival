// The uhid side: one HID device per descriptor, created with the request
// that carries no credential check, so it works after the drop to the
// shell user on descriptors that root opened.
#include "padsim.h"

#include <errno.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

#include <linux/uhid.h>

// The event structure is over 4 KiB. One static copy keeps it off the
// stack. Only the main thread uses it: the helper that removes a device
// calls uhid_destroy() and nothing else here.
static struct uhid_event event;

int uhid_create(unsigned slot, int fd, const struct device *device, bool realname) {
    const struct rdesc *rdesc = find_rdesc(device->descriptor);
    if (!rdesc || rdesc->size > sizeof event.u.create2.rd_data) return -EINVAL;
    memset(&event, 0, sizeof event);
    event.type = UHID_CREATE2;
    snprintf((char *)event.u.create2.name, sizeof event.u.create2.name, "%s%s",
             device->product, realname ? "" : " (sim)");
    snprintf((char *)event.u.create2.phys, sizeof event.u.create2.phys, "pacific-padsim/%u", slot);
    // A Bluetooth HID device carries its address here. hid-sony reads it
    // from this string and refuses a pad without one.
    if (device->bus == BUS_BLUETOOTH) {
        uint8_t a[6];
        slot_address(slot, a);
        snprintf((char *)event.u.create2.uniq, sizeof event.u.create2.uniq,
                 "%02x:%02x:%02x:%02x:%02x:%02x", a[0], a[1], a[2], a[3], a[4], a[5]);
    }
    event.u.create2.rd_size = rdesc->size;
    event.u.create2.bus = device->bus;
    event.u.create2.vendor = device->vendor;
    event.u.create2.product = device->product_id;
    event.u.create2.version = device->version;
    memcpy(event.u.create2.rd_data, rdesc->data, rdesc->size);
    // The kernel zero-extends a short write, so the unused descriptor
    // space is not sent.
    return out_write(slot, "uhid", fd, &event,
                     offsetof(struct uhid_event, u.create2.rd_data) + rdesc->size);
}

int uhid_destroy(unsigned slot, int fd) {
    uint32_t type = UHID_DESTROY;
    return out_write(slot, "uhid", fd, &type, sizeof type);
}

int uhid_input(unsigned slot, int fd, const uint8_t *report, size_t size) {
    memset(&event, 0, offsetof(struct uhid_event, u.input2.data));
    event.type = UHID_INPUT2;
    event.u.input2.size = (uint16_t)size;
    memcpy(event.u.input2.data, report, size);
    return out_write(slot, "uhid", fd, &event, offsetof(struct uhid_event, u.input2.data) + size);
}

// Always leaves a string, also for no bytes at all.
static size_t hex(char *out, size_t room, const uint8_t *data, size_t size) {
    size_t at = 0;
    if (room) out[0] = 0;
    for (size_t i = 0; i < size && at + 3 <= room; i++)
        at += (size_t)snprintf(out + at, room - at, "%02x", data[i]);
    return at;
}

static const char *type_name(unsigned rtype) {
    return rtype == UHID_FEATURE_REPORT ? "feature"
         : rtype == UHID_OUTPUT_REPORT ? "output"
         : rtype == UHID_INPUT_REPORT ? "input" : "unknown";
}

// One line per report the host sends to the pad: the named bytes, then
// all of it.
static const struct output *log_output(unsigned slot, const struct device *device,
                                       const char *via, const uint8_t *data, size_t size) {
    char text[640];
    size_t at = 0;
    const struct output *output = NULL;
    text[0] = 0;
    for (unsigned i = 0; size && i < device->output_count; i++)
        if (device->outputs[i].id == data[0]) output = &device->outputs[i];
    if (output && output->crc_seed && size > 4) {
        uint32_t want = crc32_seeded(output->crc_seed, data, size - 4);
        at += (size_t)snprintf(text + at, sizeof text - at, " crc=%s",
                               get_bits(data, (unsigned)size - 4, 0, 32) == want ? "ok" : "bad");
    }
    for (unsigned i = 0; output && i < output->count; i++) {
        const struct outfield *field = &output->fields[i];
        if ((size_t)field->byte + field->size > size) continue;
        at += (size_t)snprintf(text + at, sizeof text - at, " %s=", field->name);
        at += hex(text + at, sizeof text - at, data + field->byte, field->size);
    }
    at += (size_t)snprintf(text + at, sizeof text - at, " hex=");
    hex(text + at, sizeof text - at, data, size < 96 ? size : 96);
    log_line((int)slot, device->name, "output id=0x%02x size=%zu via=%s known=%d%s",
             size ? data[0] : 0, size, via, output != NULL, text);
    return output;
}

static const struct feature *find_feature(const struct device *device, unsigned id) {
    for (unsigned i = 0; i < device->feature_count; i++)
        if (device->features[i].id == id) return &device->features[i];
    return NULL;
}

int uhid_handle(unsigned slot, int fd, const struct device *device,
                const struct uhid_event *in, size_t size) {
    static struct uhid_event copy;
    int asked = -1;
    // A test harness may send a short event. The kernel always sends all of it.
    memset(&copy, 0, sizeof copy);
    memcpy(&copy, in, size < sizeof copy ? size : sizeof copy);
    in = &copy;

    switch (in->type) {
    case UHID_START:
        log_line((int)slot, device->name, "start flags=0x%llx",
                 (unsigned long long)in->u.start.dev_flags);
        break;
    case UHID_STOP:
        log_line((int)slot, device->name, "stop");
        break;
    case UHID_OPEN:
        log_line((int)slot, device->name, "open");
        break;
    case UHID_CLOSE:
        log_line((int)slot, device->name, "close");
        break;
    case UHID_OUTPUT: {
        size_t length = in->u.output.size;
        if (length > UHID_DATA_MAX) length = UHID_DATA_MAX;
        log_output(slot, device, type_name(in->u.output.rtype), in->u.output.data, length);
        break;
    }
    case UHID_GET_REPORT: {
        // The kernel waits five seconds for this answer with the caller
        // blocked, so an id without a table gets an error at once.
        const struct feature *feature = in->u.get_report.rtype == UHID_FEATURE_REPORT
            ? find_feature(device, in->u.get_report.rnum) : NULL;
        uint32_t id = in->u.get_report.id;
        unsigned rnum = in->u.get_report.rnum;
        const char *type = type_name(in->u.get_report.rtype);
        memset(&event, 0, offsetof(struct uhid_event, u.get_report_reply.data) + 256);
        event.type = UHID_GET_REPORT_REPLY;
        event.u.get_report_reply.id = id;
        if (feature) {
            event.u.get_report_reply.size =
                (uint16_t)pack_feature(feature, slot, event.u.get_report_reply.data);
            log_line((int)slot, device->name, "get-report id=0x%02x type=%s reply=%u", rnum, type,
                     feature->size);
            asked = (int)rnum;
        } else {
            event.u.get_report_reply.err = EIO;
            log_line((int)slot, device->name, "get-report id=0x%02x type=%s reply=error", rnum,
                     type);
        }
        out_write(slot, "uhid", fd, &event,
                  offsetof(struct uhid_event, u.get_report_reply.data) +
                      event.u.get_report_reply.size);
        break;
    }
    case UHID_SET_REPORT: {
        // A driver may send an output report as a set-report request (the
        // sixaxis code of the 4.4 hid-sony does), so one of the output
        // type is logged like an output report.
        size_t length = in->u.set_report.size;
        uint32_t id = in->u.set_report.id;
        bool known;
        if (length > UHID_DATA_MAX) length = UHID_DATA_MAX;
        if (in->u.set_report.rtype == UHID_OUTPUT_REPORT) {
            known = log_output(slot, device, "set-report", in->u.set_report.data, length) != NULL;
        } else {
            char text[200];
            known = in->u.set_report.rtype == UHID_FEATURE_REPORT &&
                    find_feature(device, in->u.set_report.rnum);
            hex(text, sizeof text, in->u.set_report.data, length < 96 ? length : 96);
            log_line((int)slot, device->name, "set-report id=0x%02x type=%s size=%zu known=%d hex=%s",
                     in->u.set_report.rnum, type_name(in->u.set_report.rtype), length, known,
                     text);
        }
        memset(&event, 0, offsetof(struct uhid_event, u.set_report_reply) +
                              sizeof event.u.set_report_reply);
        event.type = UHID_SET_REPORT_REPLY;
        event.u.set_report_reply.id = id;
        event.u.set_report_reply.err = known ? 0 : EIO;
        out_write(slot, "uhid", fd, &event,
                  offsetof(struct uhid_event, u.set_report_reply) +
                      sizeof event.u.set_report_reply);
        break;
    }
    default:
        log_line((int)slot, device->name, "event type=%u", in->type);
        break;
    }
    return asked;
}
