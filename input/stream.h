#pragma once
#include "gamepad.h"

// Integrate every sensor sample upstream. Only coalesce the published
// analog axes. Always use a fresh publisher when a uinput device changes.
struct publisher {
    struct gamepad last, pending;
    int64_t due;
    bool initialized, dirty;
};

bool publish(struct publisher *p, const struct gamepad *g, int64_t now);
int publish_timeout(const struct publisher *p, int64_t now, int maximum);

// A DS4 frame with no new contact data can still carry a button edge.
bool touch_changed(struct sample *previous, const struct sample *next);

struct pose_stats {
    unsigned samples, frames;
    int64_t start, period;
    int peak, span, low[4], high[4];
};
void count_frame(struct pose_stats *s, const struct gamepad *g, bool pose);
void report_pose(struct pose_stats *s, FILE *log, const char *device, bool pose,
                 const struct gamepad *g, int64_t now);
