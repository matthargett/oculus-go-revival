"""Adapt a build-local copy of the pinned HyperXR runtime for Pacific."""
import sys
from pathlib import Path

text = Path(sys.argv[1]).read_text()

def insert(needle, replacement):
    global text
    if text.count(needle) != 1:
        sys.exit("Unexpected HyperXR source near " + needle)
    text = text.replace(needle, replacement)

insert('const ExtDesc kExtensions[] = {', '''const ExtDesc kExtensions[] = {
    {XR_KHR_VULKAN_ENABLE_EXTENSION_NAME, XR_KHR_vulkan_enable_SPEC_VERSION},
    {XR_KHR_VULKAN_ENABLE2_EXTENSION_NAME, XR_KHR_vulkan_enable2_SPEC_VERSION},''')
insert('if (n->type == XR_TYPE_GRAPHICS_BINDING_OPENGL_ES_ANDROID_KHR) binding = n;',
       '''if (n->type == XR_TYPE_GRAPHICS_BINDING_OPENGL_ES_ANDROID_KHR ||
            n->type == XR_TYPE_GRAPHICS_BINDING_VULKAN_KHR) {
            if (binding) return XR_ERROR_VALIDATION_FAILURE;
            binding = n;
        }''')
insert('if (!inst->extGles) return XR_ERROR_VALIDATION_FAILURE;',
       '''if (binding->type == XR_TYPE_GRAPHICS_BINDING_VULKAN_KHR) {
            if (!extEnabled(inst, XR_KHR_VULKAN_ENABLE_EXTENSION_NAME) &&
                !extEnabled(inst, XR_KHR_VULKAN_ENABLE2_EXTENSION_NAME))
                return XR_ERROR_VALIDATION_FAILURE;
        } else if (!inst->extGles) return XR_ERROR_VALIDATION_FAILURE;''')
# Keep GLES and native Vulkan limits intact. The API 25 gralloc adapter
# only accepts the validated Go eye dimensions. Report that before allocation.
for field in ("maxSwapchainImageWidth", "maxSwapchainImageHeight",
              "maxImageRectWidth", "maxImageRectHeight"):
    insert(field + " = 4096;", field + " = go_vk::maxExtent();")
# All other form factors, including future enumerants, are unsupported.
insert("""if (info->formFactor == XR_FORM_FACTOR_HANDHELD_DISPLAY) return XR_ERROR_FORM_FACTOR_UNSUPPORTED;
    return XR_ERROR_VALIDATION_FAILURE;""", "return XR_ERROR_FORM_FACTOR_UNSUPPORTED;")
# Opt-in travel mode uses a seated approximation when no floor is known.
insert("""case XR_REFERENCE_SPACE_TYPE_STAGE:
        case XR_REFERENCE_SPACE_TYPE_LOCAL_FLOOR:
            *out = sp->offset;
            return true;
        case XR_REFERENCE_SPACE_TYPE_LOCAL: {""", """case XR_REFERENCE_SPACE_TYPE_LOCAL_FLOOR:
            *out = sp->offset;
            return true;
        case XR_REFERENCE_SPACE_TYPE_STAGE:
            if (!pacificTravel()) { *out = sp->offset; return true; }
            [[fallthrough]];
        case XR_REFERENCE_SPACE_TYPE_LOCAL: {""")
# Keep each action's localized name to enforce uniqueness.
insert('char name[XR_MAX_ACTION_NAME_SIZE];', '''char name[XR_MAX_ACTION_NAME_SIZE];
    char localized[XR_MAX_LOCALIZED_ACTION_NAME_SIZE];''')
insert('copyStr(a->name, sizeof(a->name), ci->actionName);',
       '''copyStr(a->name, sizeof(a->name), ci->actionName);
    copyStr(a->localized, sizeof(a->localized), ci->localizedActionName);''')
# Preserve signed enum values for callers with newer headers. Named
# values still use the pinned header's reflection tables.
insert('#include <stdlib.h>', '#include <stdlib.h>\n#include <stdio.h>')
insert('long long v = value < 0 ?', '''if (value < 0) tmp[n++] = '-';
    long long v = value < 0 ?''')
insert('copyStr(buffer, XR_MAX_STRUCTURE_NAME_SIZE, name ? name : "XR_UNKNOWN_STRUCTURE_TYPE");',
       '''if (name) copyStr(buffer, XR_MAX_STRUCTURE_NAME_SIZE, name);
    else snprintf(buffer, XR_MAX_STRUCTURE_NAME_SIZE, "XR_UNKNOWN_STRUCTURE_TYPE_%d", static_cast<int>(value));''')
# LOCAL and STAGE are rigid offsets of the same basis. Two VIEW spaces
# also have fixed relative poses. Leave the velocity flags clear across
# moving bases or for unlocated actions.
insert('loc->pose = hx::compose(hx::inverse(b), a);', '''loc->pose = hx::compose(hx::inverse(b), a);
    if (vel && !sp->action && !base->action &&
        (sp->type == XR_REFERENCE_SPACE_TYPE_VIEW) == (base->type == XR_REFERENCE_SPACE_TYPE_VIEW)) {
        vel->velocityFlags = XR_SPACE_VELOCITY_LINEAR_VALID_BIT | XR_SPACE_VELOCITY_ANGULAR_VALID_BIT;
        vel->linearVelocity = {};
        vel->angularVelocity = {};
    }''')
insert('if (out->locationCount != info->spaceCount || !out->locations) return XR_ERROR_VALIDATION_FAILURE;',
       '''if (!info->spaces || !info->spaceCount || out->locationCount != info->spaceCount || !out->locations)
        return XR_ERROR_VALIDATION_FAILURE;
    XrSpaceVelocities *vel = nullptr;
    for (auto *n = reinterpret_cast<XrBaseOutStructure *>(out->next); n; n = n->next) {
        if (n->type != XR_TYPE_SPACE_VELOCITIES) continue;
        if (vel) return XR_ERROR_VALIDATION_FAILURE;
        vel = reinterpret_cast<XrSpaceVelocities *>(n);
        if (!vel->velocities || vel->velocityCount != info->spaceCount) return XR_ERROR_VALIDATION_FAILURE;
    }''')
insert('locate(sp, base, info->time, &l);', '''XrSpaceVelocity v{XR_TYPE_SPACE_VELOCITY};
        if (vel) l.next = &v;
        locate(sp, base, info->time, &l);
        if (vel) vel->velocities[i] = {v.velocityFlags, v.linearVelocity, v.angularVelocity};''')
# HyperXR normally groups quads and keeps only the first projection.
# The adapter has already checked all layer types and subimage bounds.
insert('HxComposeView views[2] = {};', '''HxComposeView views[2] = {};
    const bool ordered = info->layerCount > 1 || (info->layerCount == 1 &&
        (info->layers[0]->type == XR_TYPE_COMPOSITION_LAYER_QUAD ||
         info->layers[0]->layerFlags & XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT));
    PacificLayers batch;
    batch.count = 0;''')
insert('if (viewCount != 0) continue;  // one projection layer is composited (the first)', '')
insert('if (located) viewCount = 2;', '''if (located && ordered) {
                auto &slot = batch.items[batch.count++];
                slot.quad = false;
                slot.straight = !views[0].premultiplied;
                slot.views[0] = views[0];
                slot.views[1] = views[1];
            } else if (located) viewCount = 2;''')
insert('quads[quadCount++] = cq;', '''auto &slot = batch.items[batch.count++];
            slot.quad = true;
            slot.straight = (l->layerFlags & XR_COMPOSITION_LAYER_UNPREMULTIPLIED_ALPHA_BIT) != 0;
            slot.plane = cq;''')
compose = 'hxp::gfxCompose(s->gfx, cfg, head, views, viewCount, quads, quadCount, passthrough);'
insert(compose, '''if (ordered) pacificComposeLayers(s->gfx, cfg, head, batch);
        else ''' + compose)
Path(sys.argv[2]).write_text(text)
