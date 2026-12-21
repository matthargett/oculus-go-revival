// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <openxr/openxr_reflection.h>

// The registry lists *_MAX_ENUM for ABI sizing. It is never a value
// accepted by the API. The supported set can be smaller than the
// set of legal inputs in this instance.
namespace pacific {
#define PACIFIC_ENUM_CASE(name, value) case value:
// A view enumerant needs either a core version that defines it or
// its enabling extension. The guest exposes neither VARJO quad views
// nor MSFT observer views. The quad value was promoted to core 1.1.
inline XrResult viewType(uint32_t value, XrVersion version) {
    if (value == XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO) return XR_SUCCESS;
    if (value == XR_VIEW_CONFIGURATION_TYPE_PRIMARY_MONO ||
        (value == XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO_WITH_FOVEATED_INSET &&
         XR_VERSION_MINOR(version) >= 1))
        return XR_ERROR_VIEW_CONFIGURATION_TYPE_UNSUPPORTED;
    return XR_ERROR_VALIDATION_FAILURE;
}

inline XrResult spaceType(uint32_t value, bool localFloor) {
    if (value == XR_REFERENCE_SPACE_TYPE_LOCAL || value == XR_REFERENCE_SPACE_TYPE_VIEW ||
        (value == XR_REFERENCE_SPACE_TYPE_LOCAL_FLOOR && localFloor)) return XR_SUCCESS;
    if (value == XR_REFERENCE_SPACE_TYPE_MAX_ENUM) return XR_ERROR_VALIDATION_FAILURE;
    switch (value) {
        XR_LIST_ENUM_XrReferenceSpaceType(PACIFIC_ENUM_CASE)
            return XR_ERROR_REFERENCE_SPACE_UNSUPPORTED;
        default: return XR_ERROR_VALIDATION_FAILURE;
    }
}
#undef PACIFIC_ENUM_CASE
} // namespace pacific
