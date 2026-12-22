#pragma once
#include <cmath>
#include <cstdint>
#include <vector>

// Dusk on a mountain lookout. Coordinates are metres from the seated viewer.
// Everything is baked into one immutable, opaque triangle list.
struct Room {
    using Color = uint32_t;
    struct Point {
        float x, y, z;
    };
    struct Vertex {
        Point point;
        uint8_t r, g, b, a;
    };
    std::vector<Vertex> vertices;
    static constexpr float tau = 6.2831853f;
    uint32_t seed = 29;
    float noise() {
        seed = 1664525 * seed + 1013904223;
        return (seed >> 8) / 16777216.f;
    }
    static Point at(float angle, float radius, float height) {
        return {sinf(angle) * radius, height, -cosf(angle) * radius};
    }
    void add(Point p, Color c) {
        vertices.push_back({p, uint8_t(c >> 16), uint8_t(c >> 8), uint8_t(c), 255});
    }
    void tri(Point a, Point b, Point c, Color col) {
        add(a, col);
        add(b, col);
        add(c, col);
    }
    void quad(Point a, Point b, Point c, Point d, Color low, Color high) {
        add(a, low);
        add(b, low);
        add(c, high);
        add(a, low);
        add(c, high);
        add(d, high);
    }
    void band(float r, float y, float s, float h, Color base, Color top) {
        for (int i = 0; i < 72; ++i) {
            float a = i * tau / 72, b = (i + 1) * tau / 72;
            quad(at(a, r, y), at(b, r, y), at(b, s, h), at(a, s, h), base, top);
        }
    }
    // A frustum around a local vertical axis.
    void column(Point pos, float radius, float taper, float height, Color base, Color top) {
        auto p = [&](float a, float r, float dy) {
            auto offset = at(a, r, dy);
            return Point{pos.x + offset.x, pos.y + dy, pos.z + offset.z};
        };
        for (int i = 0; i < 10; ++i) {
            float a = i * tau / 10, b = (i + 1) * tau / 10;
            quad(p(a, radius, 0), p(b, radius, 0), p(b, taper, height), p(a, taper, height), base, top);
        }
    }
    void sky() {
        band(84, -12, 84, 6, 0x855885, 0xffad81);
        band(84, 6, 84, 17, 0xffad81, 0xcf7992);
        band(84, 17, 84, 34, 0xcf7992, 0x544782);
        band(84, 34, 84, 73, 0x544782, 0x192a55);
        band(84, 73, 0, 120, 0x192a55, 0x071125);
        for (int i = 0; i < 740; ++i) {
            float a = noise() * tau, y = 8 + noise() * 53, s = .041f + .105f * noise() * noise();
            tri(at(a - s / 36, 36, y - s), at(a + s / 36, 36, y - s), at(a, 36, y + s), 0xffe9de);
        }
        // Four-point highlights on a few of the foreground stars.
        for (int i = 0; i < 120; ++i) {
            float a = noise() * tau, y = 7.1f + noise() * 24, s = .035f + .05f * noise();
            quad(at(a, 26, y - 2 * s), at(a - s / 80, 26, y), at(a, 26, y + 2 * s), at(a + s / 80, 26, y),
                 0xffc3b4, 0xffffff);
            quad(at(a, 26, y - .4f * s), at(a - s / 18, 26, y), at(a, 26, y + .4f * s), at(a + s / 18, 26, y),
                 0xffeacf, 0xffffff);
        }
        // Moon with a soft peach halo.
        auto lunar = [](float angle, float r) {
            float x = r * cosf(angle), y = r * sinf(angle);
            Point center = at(.397f, 40, 13.5f);
            return Point{center.x + x * cosf(.397f), center.y + y, center.z + x * sinf(.397f)};
        };
        for (int i = 0; i < 64; ++i) {
            float a = i * tau / 64, b = (i + 1) * tau / 64;
            tri(lunar(0, 0), lunar(a, 2.2f), lunar(b, 2.2f), 0xfff2ce);
            quad(lunar(a, 2.2f), lunar(b, 2.2f), lunar(b, 2.66f), lunar(a, 2.66f), 0xffc191, 0xc47c94);
            quad(lunar(a, 2.66f), lunar(b, 2.66f), lunar(b, 3.14f), lunar(a, 3.14f), 0xc47c94, 0x955f8a);
        }
    }
    void hills(int row, float r, Color mist, Color dark, Color light) {
        auto peak = [&](int i) {
            float a = i * tau / 144;
            float h =
                .105f - row * .062f + .063f * sinf(5 * a + row) + .045f * cosf(13 * a - row) + noise() * .07f;
            return at(a, r, r * h);
        };
        Point first = peak(0), last = first;
        for (int i = 1; i <= 144; ++i) {
            Point next = i == 144 ? first : peak(i);
            Point valley = at((i - 2.5f) * tau / 144, r * .85f, -r * .17f);
            add(last, light);
            add(next, next.y > last.y ? light : dark);
            add(valley, mist);
            add(last, dark);
            add(valley, mist);
            add(at((i - 3.5f) * tau / 144, r * .85f, -r * .17f), mist);
            last = next;
        }
    }
    void landscape() {
        hills(0, 32, 0xee9897, 0x795287, 0xab6486);
        hills(1, 24, 0x97749a, 0x3b3867, 0x634880);
        hills(2, 17, 0x584977, 0x24264e, 0x403967);
        band(0, -2.2f, 17, -2.2f, 0x192642, 0x454974);
        for (int i = 0; i < 130; ++i) {
            float a = noise() * tau, r = 9 + noise() * 5;
            float h = 1.35f + 2.5f * noise(), w = .12f * h;
            for (int j = 0; j < 3; ++j) {
                float base = -2.2f + h * (.08f + j * .22f);
                float half = w / r * (1.5f - j * .28f);
                auto top = at(a, r, base + .5f * h);
                tri(at(a - half, r, base), at(a, r - .12f, base), top, 0x202343);
                tri(at(a + half, r, base), at(a, r - .12f, base), top, 0x151e3b);
            }
        }
    }
    void pavilion() {
        band(0, -1.39f, 1.54f, -1.39f, 0x324062, 0x141f38);
        band(1.54f, -1.39f, 1.565f, -1.39f, 0x74cdcb, 0xb2ffef);
        band(1.565f, -1.39f, 1.8f, -1.39f, 0x2d505e, 0x18253c);
        band(1.8f, -1.39f, 1.84f, -1.47f, 0x0d1729, 0x080f25);
        // Alternating planks. Warm light along the inside edge of the railing.
        for (int i = 0; i < 96; i++) {
            float a = i * tau / 96, b = (i + 1) * tau / 96;
            quad(at(a, 1.8f, -1.47f), at(b, 1.8f, -1.47f), at(b, 4, -1.47f), at(a, 4, -1.47f), 0x1d2138,
                 i % 2 ? 0x805054 : 0x624148);
        }
        band(4, -1.48f, 4, -1.32f, 0xff9863, 0xffda86);
        band(4, -1.32f, 4, -1.25f, 0x1e2338, 0x452e3d);
        band(4, -.69f, 4, -.61f, 0x10172b, 0x724947);
        band(4, -.61f, 4.22f, -.61f, 0xa7664c, 0xf0a066);
        band(4, -.71f, 4, -.69f, 0xffc88b, 0xffe7ab);
        for (int i = 0; i < 36; ++i)
            column(at(i * tau / 36, 4, -1.26f), .039f, .039f, .56f, 0x4e3545, 0x17172f);

        // Copper-trimmed columns, recessed skylight and suspended lanterns.
        for (int i = 0; i < 6; ++i) {
            float a = (.5f + i) * tau / 6;
            if (i == 0 || i == 5)
                a += i == 0 ? .221f : -.221f;
            column(at(a, 3.74f, -1.47f), .156f, .118f, 3.88f, 0x141e33, 0x463444);
            column(at(a, 3.74f, -.62f), .162f, .162f, .079f, 0x8b544e, 0xf7b477);
            column(at(a, 3.74f, 1.67f), .12f, .54f, .62f, 0x23263c, 0x805348);
            column(at(a, 3.74f, 1.66f), .128f, .128f, .047f, 0x8e5843, 0xffc884);
            float lamp = i == 5 ? a + .13f : a - .13f;
            column(at(lamp, 3.42f, 1.12f), .011f, .011f, 1.32f, 0x31223b, 0x19162d);
            column(at(lamp, 3.42f, .83f), .107f, .107f, .31f, 0xffb764, 0xffffbf);
            column(at(lamp, 3.42f, .79f), .074f, .124f, .055f, 0x111730, 0xd18555);
            column(at(lamp, 3.42f, 1.14f), .124f, 0, .088f, 0x824849, 0x151830);
        }
        band(4.6f, 2.25f, 4.6f, 2.09f, 0x382c3e, 0x11182c);
        band(4.6f, 2.09f, 4.57f, 2.09f, 0x76524c, 0xe7a974);
        band(4.57f, 2.09f, 4.57f, 2.25f, 0x251c30, 0x18182b);
        band(4.6f, 2.25f, 3.61f, 2.25f, 0x151932, 0x825149);
        band(3.61f, 2.25f, 3.58f, 2.25f, 0xffd393, 0xffedad);
        band(3.58f, 2.25f, 2.45f, 2.55f, 0x63404a, 0x222740);
        band(2.45f, 2.55f, 2.35f, 2.61f, 0x16243c, 0x4f9b99);
        band(2.35f, 2.61f, 2.35f, 2.68f, 0x6ce9de, 0xfff1e0);
    }
    Room() {
        pavilion();
        landscape();
        sky();
    }
};
