# SPDX-License-Identifier: GPL-3.0-only
"""Additional layer types in the pinned Android 14 adapter and runtime."""


def replace(text, old, new):
    if text.count(old) != 1:
        raise SystemExit(f'Unexpected HyperXR layer path {old}')
    return text.replace(old, new)


def runtime(s):
    marker = '    {XR_KHR_COMPOSITION_LAYER_CYLINDER_EXTENSION_NAME,'
    s = replace(s, marker, '''    {XR_KHR_COMPOSITION_LAYER_CUBE_EXTENSION_NAME, XR_KHR_composition_layer_cube_SPEC_VERSION},
''' + marker)
    s = replace(s, 'if (ci->faceCount == 6) return XR_ERROR_FEATURE_UNSUPPORTED;', '''if (ci->faceCount == 6) {
        if (!extEnabled(s->instance, XR_KHR_COMPOSITION_LAYER_CUBE_EXTENSION_NAME))
            return XR_ERROR_FEATURE_UNSUPPORTED;
        if (ci->width != ci->height) return XR_ERROR_VALIDATION_FAILURE;
    }''')
    s = replace(s, 'info->layers[0]->type == XR_TYPE_COMPOSITION_LAYER_QUAD',
                'info->layers[0]->type != XR_TYPE_COMPOSITION_LAYER_PROJECTION')
    marker = '            // the three share eyeVisibility, subImage and pose at the same place after the header'
    s = replace(s, 'if (l->type == XR_TYPE_COMPOSITION_LAYER_QUAD || l->type == XR_TYPE_COMPOSITION_LAYER_CYLINDER_KHR ||',
                '''if (l->type == XR_TYPE_COMPOSITION_LAYER_CUBE_KHR ||
                   l->type == XR_TYPE_COMPOSITION_LAYER_QUAD || l->type == XR_TYPE_COMPOSITION_LAYER_CYLINDER_KHR ||''')
    s = replace(s, marker, '''            if (l->type == XR_TYPE_COMPOSITION_LAYER_CUBE_KHR && !extEnabled(s->instance, XR_KHR_COMPOSITION_LAYER_CUBE_EXTENSION_NAME))
                return XR_ERROR_LAYER_INVALID;
            XrSwapchainSubImage cubeImage{};''')
    marker = '''            if (l->type == XR_TYPE_COMPOSITION_LAYER_QUAD) {
                auto* q = reinterpret_cast<const XrCompositionLayerQuad*>(l);'''
    return replace(s, marker, '''            if (l->type == XR_TYPE_COMPOSITION_LAYER_CUBE_KHR) {
                auto* c = reinterpret_cast<const XrCompositionLayerCubeKHR*>(l);
                auto* chain = asSwapchain(c->swapchain);
                if (!chain) return XR_ERROR_HANDLE_INVALID;
                if (!chain->gfx->cube) return XR_ERROR_LAYER_INVALID;
                if (c->imageArrayIndex >= chain->arraySize) return XR_ERROR_VALIDATION_FAILURE;
                cubeImage = {c->swapchain, {{0,0},{int(chain->width),int(chain->height)}}, c->imageArrayIndex};
                sub = &cubeImage;
                pose = {c->orientation, {}};
                vis = c->eyeVisibility;
                cq.shape = PacificCube;
            } else if (l->type == XR_TYPE_COMPOSITION_LAYER_QUAD) {
                auto* q = reinterpret_cast<const XrCompositionLayerQuad*>(l);''')


def adapter(s):
    marker = 'constexpr ExtDesc enabled[] = {'
    s = replace(s, marker, marker + '''
    {XR_KHR_COMPOSITION_LAYER_CYLINDER_EXTENSION_NAME, XR_KHR_composition_layer_cylinder_SPEC_VERSION},
    {XR_KHR_COMPOSITION_LAYER_EQUIRECT2_EXTENSION_NAME, XR_KHR_composition_layer_equirect2_SPEC_VERSION},
    {XR_KHR_COMPOSITION_LAYER_CUBE_EXTENSION_NAME, XR_KHR_composition_layer_cube_SPEC_VERSION},''')
    marker = '        if (sub.imageArrayIndex>=sc->arraySize)'
    s = replace(s, marker, '''        if (sc->gfx->cube) return XR_ERROR_LAYER_INVALID;
''' + marker)
    marker = '        } else return XR_ERROR_LAYER_INVALID;'
    return replace(s, marker, '''        } else if (l->type == XR_TYPE_COMPOSITION_LAYER_CYLINDER_KHR) {
            auto *q = reinterpret_cast<const XrCompositionLayerCylinderKHR *>(l);
            if (!isfinite(q->radius) || !isfinite(q->centralAngle) || !isfinite(q->aspectRatio))
                return XR_ERROR_VALIDATION_FAILURE;
            XrResult r = check(q->subImage);
            if (XR_FAILED(r)) return r;
        } else if (l->type == XR_TYPE_COMPOSITION_LAYER_EQUIRECT2_KHR) {
            auto *q = reinterpret_cast<const XrCompositionLayerEquirect2KHR *>(l);
            if (!isfinite(q->radius) || !isfinite(q->centralHorizontalAngle) ||
                !isfinite(q->upperVerticalAngle) || !isfinite(q->lowerVerticalAngle))
                return XR_ERROR_VALIDATION_FAILURE;
            XrResult r = check(q->subImage);
            if (XR_FAILED(r)) return r;
        } else if (l->type == XR_TYPE_COMPOSITION_LAYER_CUBE_KHR) {
            auto *q = reinterpret_cast<const XrCompositionLayerCubeKHR *>(l);
            auto *sc = asSwapchain(q->swapchain);
            if (!sc) return XR_ERROR_HANDLE_INVALID;
            if (!sc->gfx->cube) return XR_ERROR_LAYER_INVALID;
        } else return XR_ERROR_LAYER_INVALID;''')
