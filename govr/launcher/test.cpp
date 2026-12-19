#include "menu.h"
#include "room.h"
#include "../src/client/jni/sony_aim.h"
#include <cassert>
#include <cstdio>

int main() {
    SonyAim aim;
    assert(!aim.sample(7, 0, 0, 0, 0, 1));
    assert(aim.sample(7, 0, -.10f, 0, .995f, 1.5));
    assert(aim.x == 0 && aim.y == 0);
    assert(aim.sample(7, 0, -.20f, 0, .98f, 2));
    assert(aim.x > .19f && aim.x < .21f);
    assert(!aim.sample(8, 0, 0, 0, 1, 2.5));
    assert(aim.device == 7 && aim.x > .19f);
    aim.navigate(3);
    assert(!aim.sample(7, 0, -.15f, 0, .989f, 3.3));
    assert(!aim.sample(7, 0, -.16f, 0, .987f, 4));
    assert(aim.sample(7, .06f, -.16f, 0, .985f, 4.5));
    assert(aim.y > .10f);
    aim.navigate(5);
    aim.recenter(8);
    assert(aim.active && aim.device == 8 && aim.x == 0 && aim.y == 0);
    assert(aim.sample(8, -.1f, 0, 0, .995f, 5.1));
    assert(aim.y < -.19f);
    assert(aim.sample(8, 0, 0, 0, 1, 5.2));
    assert(aim.x == 0 && aim.y == 0);

    PadStep stick;
    assert(stick.update(.62f, 0, 0, 0) == 1);
    assert(stick.update(.62f, .7f, 0, 0) == 0);
    assert(stick.update(.44f, 0, 0, 0) == 0);
    assert(stick.update(.69f, 0, 0, 0) == 0);
    assert(stick.update(.07f, .07f, 0, 0) == 0);
    assert(stick.update(-.9f, 0, 0, -1) == -2);
    assert(stick.update(-.9f, 0, 0, 1) == 2);

    Menu menu;
    for (int mask = 0; mask < 16; ++mask) {
        menu.set(mask);
        assert(menu.count == __builtin_popcount(mask));
        menu.navigate(-1);
        menu.navigate(1);
        int before = menu.selected;
        for (int i = 0; i < menu.count; ++i) {
            assert(mask & (1 << menu.entries[i]));
            if (i)
                assert(menu.entries[i - 1] < menu.entries[i]);
            menu.navigate(1);
        }
        assert(menu.selected == before);
        for (int i = 0; i < menu.count; ++i) {
            float a = menu.angle(i);
            menu.point(a, 0, 1);
            assert(menu.selected == i && menu.hover == i && menu.pointing);
            menu.point(a, .02f, 2);
            assert(menu.since == 1);
            menu.point(a, .5f, 3);
            assert(menu.hover == -1 && menu.selected == i);
            menu.point(a + .5f * Menu::step, 0, 4);
            assert(menu.hover == -1);
        }
        menu.navigate(0);
        assert(!menu.pointing);
    }
    menu.point(menu.angle(2), 0, 1);
    menu.set(12);
    assert(menu.entries[menu.selected] == 2);
    menu.set(0);
    menu.point(0, 0, 1);
    assert(menu.hover == -1);

    Room room;
    assert(sizeof(Room::Vertex) == 16);
    assert(room.vertices.size() % 3 == 0);
    for (auto &v : room.vertices) {
        assert(std::isfinite(v.point.x) && std::isfinite(v.point.y) && std::isfinite(v.point.z));
        assert(v.a == 255);
    }
    std::printf("Passed catalog and pointer tests, room has %zu triangles\n", room.vertices.size() / 3);
}
