// SPDX-License-Identifier: GPL-3.0-only
// Included in the adapter's anonymous namespace. The guest holds one
// Android display mode for each test session. Report physical Hz, never
// the application's separate 2:1 rendering cadence.
static XrResult displayRate(XrSession h, float *rate) {
    auto s = asSession(h);
    if (!s) return XR_ERROR_HANDLE_INVALID;
    if (!extEnabled(s->instance, XR_FB_DISPLAY_REFRESH_RATE_EXTENSION_NAME))
        return XR_ERROR_FUNCTION_UNSUPPORTED;
    if (!rate) return XR_ERROR_VALIDATION_FAILURE;
    *rate = s->instance->cfg.refreshHz;
    return XR_SUCCESS;
}

static XRAPI_ATTR XrResult XRAPI_CALL readDisplayRate(XrSession h, float *rate) {
    const auto r = displayRate(h, rate);
    if (XR_SUCCEEDED(r)) LOG("XR_RATE display=%.3f", *rate);
    return r;
}

static XRAPI_ATTR XrResult XRAPI_CALL listDisplayRates(
    XrSession h, uint32_t capacity, uint32_t *count, float *rates) {
    float hz;
    const auto r = displayRate(h, &hz);
    if (XR_FAILED(r)) return r;
    if (!count || (capacity && !rates)) return XR_ERROR_VALIDATION_FAILURE;
    *count = 1;
    if (capacity) rates[0] = hz;
    return XR_SUCCESS;
}

static XRAPI_ATTR XrResult XRAPI_CALL requestDisplayRate(XrSession h, float preferred) {
    float hz;
    const auto r = displayRate(h, &hz);
    if (XR_FAILED(r)) return r;
    return (preferred == 0 || preferred == hz) ? XR_SUCCESS :
           XR_ERROR_DISPLAY_REFRESH_RATE_UNSUPPORTED_FB;
}

static bool rateEntry(XrInstance h, const char *name, PFN_xrVoidFunction *fn) {
    auto i = asInstance(h);
    if (!i || !extEnabled(i, XR_FB_DISPLAY_REFRESH_RATE_EXTENSION_NAME)) return false;
    if (!strcmp(name, "xrGetDisplayRefreshRateFB"))
        *fn = reinterpret_cast<PFN_xrVoidFunction>(readDisplayRate);
    else if (!strcmp(name, "xrEnumerateDisplayRefreshRatesFB"))
        *fn = reinterpret_cast<PFN_xrVoidFunction>(listDisplayRates);
    else if (!strcmp(name, "xrRequestDisplayRefreshRateFB"))
        *fn = reinterpret_cast<PFN_xrVoidFunction>(requestDisplayRate);
    else return false;
    return true;
}
