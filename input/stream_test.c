#include "stream.h"

#include <assert.h>
#include <string.h>

static void test_publish(void) {
    struct publisher p = {0};
    struct gamepad g = {.axis = {[QW] = 32767}};
    assert(publish(&p, &g, 0));
    assert(!publish(&p, &g, 100));
    // 1 kHz input with a continuously changing stick + gyro.
    int frames = 0;
    for (int i = 100; i < 1100; ++i) {
        g.axis[LEFT_X] = i % 120;
        g.axis[QX] = i;
        if (publish(&p, &g, i)) {
            assert(p.last.axis[QX] == i);
            frames++;
        }
    }
    assert(frames == 167);
    assert(publish_timeout(&p, 1099, 150) == 3);
    assert(!publish(&p, NULL, 1101));
    assert(publish(&p, NULL, 1102) && p.last.axis[QX] == 1099);
    assert(publish_timeout(&p, 1102, 150) == 150);
    // Even sub-millisecond button and D-pad taps must be emitted in order.
    for (int i = 0; i < BUTTON_COUNT; ++i) {
        g.buttons = 1u << i;
        assert(publish(&p, &g, 1102) && p.last.buttons == g.buttons);
        g.buttons = 0;
        assert(publish(&p, &g, 1102) && !p.last.buttons);
    }
    for (int i = HAT_X; i <= HAT_Y; ++i) {
        g.axis[i] = -1;
        assert(publish(&p, &g, 1102) && p.last.axis[i] == -1);
        g.axis[i] = 1;
        assert(publish(&p, &g, 1102) && p.last.axis[i] == 1);
        g.axis[i] = 0;
        assert(publish(&p, &g, 1102) && p.last.axis[i] == 0);
    }
    // A later sample cancels a pending analog excursion back to neutral.
    g.axis[TRIGGER_L] = 60;
    assert(!publish(&p, &g, 1103));
    g.axis[TRIGGER_L] = 0;
    assert(!publish(&p, &g, 1104));
    assert(!publish(&p, NULL, 1110));
}

static void test_touch(void) {
    struct sample last = {0}, next = {0};
    assert(!touch_changed(&last, &next));
    next.count = 1;
    next.finger[0] = (struct contact){1, 125, 310};
    assert(touch_changed(&last, &next));
    assert(!touch_changed(&last, &next));
    assert(!touch_changed(&last, &(struct sample){.button_only = true}));
    assert(last.count == 1 && last.finger[0].x == 125);
    assert(touch_changed(&last, &(struct sample){.button_only = true, .pressed = true}));
    assert(last.count == 1 && last.pressed);
    assert(touch_changed(&last, &next));
    next.finger[0].x++;
    assert(touch_changed(&last, &next));
    next.finger[0].id++;
    assert(touch_changed(&last, &next));
    assert(touch_changed(&last, &(struct sample){0}));
}

static void test_observation(void) {
    struct pose_stats stats = {0};
    struct gamepad g = {.buttons = 42, .gyro = {-160, 0, 0}};
    FILE *log = tmpfile();
    assert(log);
    for (int i = 0; i <= 25000; ++i) {
        g.axis[QX] = i;
        if (i % 2 == 0) count_frame(&stats, &g, true);
        report_pose(&stats, log, "pad", true, &g, i);
    }
    rewind(log);
    char line[256];
    assert(fgets(line, sizeof line, log));
    assert(strstr(line, "pose=full") && strstr(line, "reports=2001 frames=1001"));
    assert(strstr(line, "gyro_peak_dps=10.0 quat_span=0.0610"));
    assert(!strstr(line, "buttons"));
    assert(fgets(line, sizeof line, log));
    assert(!fgets(line, sizeof line, log));
    fclose(log);
}

int main(void) {
    test_publish();
    test_touch();
    test_observation();
    puts("Analog pacing, prompt digital edges, touch filtering and pose summaries passed.");
}
