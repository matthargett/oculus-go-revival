#include "point.h"
#include <cassert>
int main() {
    assert(sonyRow(Target::None, 0) == Target::Play);
    assert(sonyRow(Target::Play, .08f) == Target::Film);
    assert(sonyRow(Target::Film, .04f) == Target::Film);
    assert(sonyRow(Target::Play, .04f) == Target::Play);
    assert(sonyRow(Target::Play, -.08f) == Target::Format);
    assert(sonyRow(Target::Format, -.04f) == Target::Format);
    assert(sonyRow(Target::Format, 0) == Target::Play);
    assert(pointAtMenu(0, 0, -1) == Target::Film);
    assert(pointAtMenu(0, -0.105f, -1) == Target::Play);
    assert(pointAtMenu(0.2f, -0.21f, -1) == Target::Format);
    assert(pointAtMenu(0, 0, 1) == Target::None);
    assert(pointAtMenu(0, 0, 0) == Target::None);
    assert(pointAtMenu(0.8f, 0, -1) == Target::None);
    assert(pointAtMenu(0, 0.5f, -1) == Target::None);
    assert(pointAtMenu(0, -0.45f, -1) == Target::None);
}
