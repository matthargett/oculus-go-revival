#include <android/native_activity.h>
#include <android/log.h>
#include <errno.h>
#include <stdint.h>

// Android 10 dEQP imports these APK-external functions irrespective of
// the chosen case. AHardwareBuffer tests are outside this API 25 harness.
// Fail closed if one ever calls a CPU map operation.
typedef struct AHardwareBuffer Buffer;
int AHardwareBuffer_lock(Buffer *buffer, uint64_t usage, int32_t fence,
        const ARect *rect, void **address) {
    (void)buffer; (void)usage; (void)fence; (void)rect; (void)address;
    __android_log_write(ANDROID_LOG_ERROR, "GoCTS", "Unsupported AHB lock");
    return -ENOTSUP;
}
int AHardwareBuffer_unlock(Buffer *buffer, int32_t *fence) {
    (void)buffer; (void)fence;
    __android_log_write(ANDROID_LOG_ERROR, "GoCTS", "Unsupported AHB unlock");
    return -ENOTSUP;
}
extern void createTestActivity(ANativeActivity *,void *,size_t);

void ANativeActivity_onCreate(ANativeActivity *activity, void *state, size_t size) {
    __android_log_write(ANDROID_LOG_INFO, "GoCTS", "Starting Android 10 dEQP on API 25");
    createTestActivity(activity,state,size);
}
