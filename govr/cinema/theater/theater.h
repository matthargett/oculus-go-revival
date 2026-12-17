#pragma once
#include <EGL/egl.h>
#include "VrApi.h"

namespace theater {
void init(EGLDisplay display);
bool project(ovrLayerProjection2 &background, const ovrTracking2 &pose, float yaw, double time);
void shutdown();
} // namespace theater
