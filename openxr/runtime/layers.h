#pragma once
#include "hx_runtime.h"
#include <VrApi_Types.h>

// Keep application order and source alpha mode while the pinned runtime
// resolves layer spaces, validates handles and locates the released images.
struct PacificLayer {
    bool quad, straight;
    union {
        HxComposeView views[2];
        HxComposeQuad plane;
    };
};
struct PacificLayers {
    uint32_t count;
    PacificLayer items[ovrMaxLayerCount];
};

void pacificComposeLayers(HxSessionGfx *, const HxConfig &, const XrPosef &, const PacificLayers &);
