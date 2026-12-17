#pragma once
#include <cmath>

struct Menu {
    static constexpr float radius = 1.95f, step = .332f, width = .602f, height = .86f, y = -.055f;
    int entries[4]{}, count = 0, selected = 0, hover = -1;
    float yaw = 0, elevation = 0;
    bool pointing = false;
    double since = 0;

    void set(int mask) {
        int id = count ? entries[selected] : -1;
        count = selected = 0;
        for (int i = 0; i < 4; ++i)
            if (mask & (1 << i)) {
                if (i == id)
                    selected = count;
                entries[count++] = i;
            }
        navigate(0);
    }
    void navigate(int delta) {
        if (count)
            selected = (selected + count + delta) % count;
        hover = -1;
        pointing = false;
    }
    float angle(int i) const { return (i - .5f * (count - 1)) * step; }

    // Intersect the ray with each tangent plane, including physical gaps.
    void point(float a, float slope, double now) {
        pointing = true;
        yaw = a;
        elevation = radius * slope;
        int hit = -1;
        for (int i = 0; i < count; ++i) {
            float t = a - angle(i);
            if (fabsf(t) > .3f || fabsf(tanf(t)) * radius > width * .5f)
                continue;
            if (fabsf(elevation / cosf(t) - y) <= height * .5f)
                hit = i;
        }
        if (hit != hover)
            since = now;
        hover = hit;
        if (hit >= 0)
            selected = hit;
    }
};
