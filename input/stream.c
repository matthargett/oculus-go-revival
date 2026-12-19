#include "stream.h"

#include <stdlib.h>
#include <string.h>

enum { ANALOG_MS = 6 };

bool publish(struct publisher *p, const struct gamepad *g, int64_t now) {
    bool edge = false;
    if (g) {
        const struct gamepad *old = &p->last;
        edge = !p->initialized || g->buttons != old->buttons ||
                    g->axis[HAT_X] != old->axis[HAT_X] || g->axis[HAT_Y] != old->axis[HAT_Y];
        p->dirty = edge || memcmp(g->axis, old->axis, sizeof old->axis) != 0;
        if (p->dirty) p->pending = *g;
    }
    if (!p->dirty || (!edge && now < p->due)) return false;
    p->last = p->pending;
    p->initialized = true;
    p->dirty = false;
    p->due = now + ANALOG_MS;
    return true;
}

int publish_timeout(const struct publisher *p, int64_t now, int maximum) {
    if (!p->dirty || p->due - now >= maximum) return maximum;
    return now < p->due ? (int)(p->due - now) : 0;
}

bool touch_changed(struct sample *previous, const struct sample *next) {
    bool changed = previous->pressed != next->pressed;
    if (next->button_only) {
        previous->pressed = next->pressed;
        return changed;
    }
    if (previous->count != next->count) changed = true;
    for (int i = 0; !changed && i < next->count; ++i) {
        const struct contact *a = previous->finger + i, *b = next->finger + i;
        changed = a->id != b->id || a->x != b->x || a->y != b->y;
    }
    *previous = *next;
    return changed;
}

// Compare raw gyro activity with the span of the published quaternion.
// Keep the boot service log bounded in rate. No per-button or touch logging.
void count_frame(struct pose_stats *s, const struct gamepad *g, bool pose) {
    if (pose) {
        for (int i = 0; i < 4; ++i) {
            int v = g->axis[QX+i];
            if (!s->frames || v < s->low[i]) s->low[i] = v;
            if (!s->frames || v > s->high[i]) s->high[i] = v;
            int span = s->high[i] - s->low[i];
            if (span > s->span) s->span = span;
        }
    }
    ++s->frames;
}

void report_pose(struct pose_stats *s, FILE *log, const char *device, bool pose,
                 const struct gamepad *g, int64_t now) {
    if (!s->samples) s->start = now;
    ++s->samples;
    if (pose) {
        for (int i = 0; i < 3; ++i)
            if (abs(g->gyro[i]) > s->peak) s->peak = abs(g->gyro[i]);
    }
    int64_t elapsed = now - s->start;
    if (elapsed < (s->period ? s->period : 2000)) return;
    fprintf(log, "%s pose=%s interval_ms=%lld reports=%u frames=%u gyro_peak_dps=%.1f quat_span=%.4f\n",
            device, pose ? "full" : "absent", (long long)elapsed, s->samples, s->frames,
            s->peak / 16.0, s->span / 32767.0);
    *s = (struct pose_stats){.period = s->period ? 60000 : 10000};
}
