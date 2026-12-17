#include "projection.h"
#include <cassert>
#include <cmath>
#include <cstdio>

int main() {
    // A common yaw recenter must preserve opposite eye offsets and the
    // off-axis lens center from each eye's actual projection.
    ovrTracking2 pose{};
    float yaw = .72f;
    auto rotate = ovrMatrix4f_CreateRotation(0, -yaw, 0);
    for (int e = 0; e < 2; ++e) {
        float eye = e ? .032f : -.032f;
        auto shift = ovrMatrix4f_CreateTranslation(-eye, 0, 0);
        pose.Eye[e].ViewMatrix = ovrMatrix4f_Multiply(&shift, &rotate);
        pose.Eye[e].ProjectionMatrix = ovrMatrix4f_CreateProjection(-.09f, .11f, -.08f, .14f, .1f, 0);
    }
    auto f = theater::rays(pose, yaw);
    for (int e = 0; e < 2; ++e) {
        assert(fabsf(f.origin[e].x - (e ? .032f : -.032f)) < 1e-5f);
        assert(fabsf(f.origin[e].z) < 1e-5f);
        assert(fabsf(f.center[e].z + 1) < 1e-5f);
        assert(fabsf(f.center[e].x - f.right[e].x + .9f) < 1e-5f);
        assert(fabsf(f.center[e].x + f.right[e].x - 1.1f) < 1e-5f);
        assert(fabsf(f.center[e].y - f.up[e].y + .8f) < 1e-5f);
        assert(fabsf(f.center[e].y + f.up[e].y - 1.4f) < 1e-5f);
    }

    // Verify the screen-to-source inverse over the full 1024-pixel resolve.
    float last = -1;
    for (int i = 0; i <= 1024; ++i) {
        float u = i / 1024.f;
        float d = 2 * u - 1;
        float src = .5f + d / (.375f + sqrtf(.375f * .375f + 2.5f * fabsf(d)));
        assert(src > last && src >= 0 && src <= 1);
        float q = src * 2 - 1;
        float recovered = q * (.375f + .625f * fabsf(q));
        assert(fabsf(recovered - d) < 1e-6f);
        last = src;
    }
    std::puts("Theater stereo projection and fixed density inverse passed");
}
