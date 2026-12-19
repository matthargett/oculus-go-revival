// Serialize lookup and registration. gHandleLock protects each live
// name against destruction during lookup.
struct CreationLock {
    static inline pthread_mutex_t mutex = PTHREAD_MUTEX_INITIALIZER;
    CreationLock() { pthread_mutex_lock(&mutex); }
    ~CreationLock() { pthread_mutex_unlock(&mutex); }
};

template<typename T, size_t N, size_t M>
XrResult available(void *owner, uint32_t kind, const char (&name)[N], const char (&localized)[M]) {
    if (!name[0]) return XR_ERROR_NAME_INVALID;
    if (!validName(name, N)) return XR_ERROR_PATH_FORMAT_INVALID;
    if (!localized[0] || strnlen(localized, M) == M) return XR_ERROR_LOCALIZED_NAME_INVALID;
    XrResult result = XR_SUCCESS;
    pthread_mutex_lock(&gHandleLock);
    for (const auto &entry : gHandles) {
        if (!entry.ptr || entry.owner != owner || entry.magic != kind) continue;
        const auto *item = static_cast<T *>(entry.ptr);
        if (!strcmp(item->name, name)) {
            result = XR_ERROR_NAME_DUPLICATED;
            break;
        }
        if (!strcmp(item->localized, localized)) result = XR_ERROR_LOCALIZED_NAME_DUPLICATED;
    }
    pthread_mutex_unlock(&gHandleLock);
    return result;
}

XRAPI_ATTR XrResult XRAPI_CALL goCreateActionSet(XrInstance h, const XrActionSetCreateInfo *ci,
                                                XrActionSet *out) {
    CreationLock guard;
    auto *inst = asInstance(h);
    if (!inst) return XR_ERROR_HANDLE_INVALID;
    if (!ci || !out || ci->type != XR_TYPE_ACTION_SET_CREATE_INFO) return XR_ERROR_VALIDATION_FAILURE;
    XrResult r = available<ActionSet>(inst, MAGIC_ACTIONSET, ci->actionSetName, ci->localizedActionSetName);
    return XR_FAILED(r) ? r : CreateActionSet(h, ci, out);
}

XRAPI_ATTR XrResult XRAPI_CALL goCreateAction(XrActionSet h, const XrActionCreateInfo *ci, XrAction *out) {
    CreationLock guard;
    auto *set = asActionSet(h);
    if (!set) return XR_ERROR_HANDLE_INVALID;
    if (!ci || !out || ci->type != XR_TYPE_ACTION_CREATE_INFO) return XR_ERROR_VALIDATION_FAILURE;
    if (set->attached) return XR_ERROR_ACTIONSETS_ALREADY_ATTACHED;
    if (ci->countSubactionPaths && !ci->subactionPaths) return XR_ERROR_VALIDATION_FAILURE;
    if (ci->countSubactionPaths > 4) return XR_ERROR_PATH_UNSUPPORTED;
    for (uint32_t i = 0; i < ci->countSubactionPaths; ++i) {
        auto sub = ci->subactionPaths[i];
        const char *path = pathString(set->instance, sub);
        if (!path) return XR_ERROR_PATH_INVALID;
        if (strcmp(path, "/user/hand/left") && strcmp(path, "/user/hand/right") &&
            strcmp(path, "/user/head") && strcmp(path, "/user/gamepad"))
            return XR_ERROR_PATH_UNSUPPORTED;
        for (uint32_t j = 0; j < i; ++j)
            if (sub == ci->subactionPaths[j]) return XR_ERROR_PATH_UNSUPPORTED;
    }
    XrResult r = available<Action>(set, MAGIC_ACTION, ci->actionName, ci->localizedActionName);
    return XR_FAILED(r) ? r : CreateAction(h, ci, out);
}
