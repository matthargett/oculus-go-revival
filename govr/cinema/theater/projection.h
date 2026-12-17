#pragma once
#include "VrApi_Helpers.h"

namespace theater {
struct Frame {
    ovrVector4f origin[2], right[2], up[2], center[2];
};
static_assert(sizeof(Frame) == 128);

// Build world-space rays from the actual eye view and asymmetric frusta.
// The room remains level when the wearer tilts their head.
inline Frame rays(const ovrTracking2 &pose, float yaw) {
    Frame f{};
    auto room = ovrMatrix4f_CreateRotation(0, -yaw, 0);
    for (int i = 0; i < 2; ++i) {
        auto inv = ovrMatrix4f_Inverse(&pose.Eye[i].ViewMatrix);
        auto eye = ovrMatrix4f_Multiply(&room, &inv);
        const auto &p = pose.Eye[i].ProjectionMatrix.M;
        auto column = [&](int j, float scale) -> ovrVector4f {
            return {eye.M[0][j] * scale, eye.M[1][j] * scale, eye.M[2][j] * scale, 0};
        };
        f.origin[i] = column(3, 1);
        auto r = f.right[i] = column(0, 1.f / p[0][0]);
        auto u = f.up[i] = column(1, 1.f / p[1][1]);
        auto v = column(2, -1);
        f.center[i] = {v.x + r.x * p[0][2] + u.x * p[1][2], v.y + r.y * p[0][2] + u.y * p[1][2],
                       v.z + r.z * p[0][2] + u.z * p[1][2], 0};
    }
    return f;
}
} // namespace theater
