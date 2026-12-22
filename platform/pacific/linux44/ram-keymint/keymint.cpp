// SPDX-License-Identifier: GPL-2.0-only
// Register the donor's software reference implementation, without constructing
// or impersonating a TEE, secure clock, gatekeeper, or StrongBox.
#include <android/binder_ibinder.h>
#include <android/binder_parcel.h>
#include <android/log.h>
#include <errno.h>
#include <linux/magic.h>
#include <sys/stat.h>
#include <sys/vfs.h>
#include <unistd.h>
// The platform DSOs use std::__1. Only shared_ptr crosses this C++ ABI.
#include <__config_site>
#undef _LIBCPP_ABI_NAMESPACE
#define _LIBCPP_ABI_NAMESPACE __1
#include <memory>

extern "C" binder_status_t AServiceManager_addService(AIBinder*, const char*);
extern "C" bool ABinderProcess_setThreadPoolMaxThreadCount(uint32_t);
extern "C" void ABinderProcess_joinThreadPool();

namespace aidl::android::hardware::security::keymint {
enum class SecurityLevel : int32_t { SOFTWARE = 0 };
class IKeyMintDevice;
std::shared_ptr<IKeyMintDevice> CreateKeyMintDevice(SecurityLevel);
// Invoke the donor's generated AIDL method with an opaque IKeyMintDevice.
// Never assume the C++ service's object layout or implement a Binder transaction.
extern binder_status_t writeDevice(AParcel*, const std::shared_ptr<IKeyMintDevice>&)
    asm("_ZN4aidl7android8hardware8security7keymint14IKeyMintDevice13writeToParcelEP7AParcelRKNSt3__110shared_ptrIS4_EE");
}
#define LOG(...) __android_log_print(ANDROID_LOG_INFO, "PacificSoftKeyMint", __VA_ARGS__)
int main() {
    struct statfs fs{};
    struct stat st{};
    if (getuid()!=1017 || getgid()!=1017) {
        LOG("requires keystore UID and GID");
        return 2;
    }
    if (statfs("/data/misc/keystore",&fs) || fs.f_type!=TMPFS_MAGIC) {
        LOG("requires a private keystore on tmpfs");
        return 2;
    }
    // The launcher checks individual names before dropping privileges. At
    // UID 1017 the guest's loop directory must be inaccessible by design.
    if (!lstat("/dev/qseecom",&st) || errno!=ENOENT ||
        lstat("/dev/block",&st) || !S_ISDIR(st.st_mode) ||
        st.st_uid!=0 || st.st_gid!=0 || (st.st_mode&0777)!=0700) {
        LOG("requires the guest's restricted loop directory and no qseecom");
        return 2;
    }
    using namespace aidl::android::hardware::security::keymint;
    if (!ABinderProcess_setThreadPoolMaxThreadCount(0)) return 3;
    const auto device=CreateKeyMintDevice(SecurityLevel::SOFTWARE);
    AParcel *parcel=AParcel_create();
    AIBinder *binder=nullptr;
    if (!device || !parcel || writeDevice(parcel,device)!=STATUS_OK ||
        AParcel_setDataPosition(parcel,0)!=STATUS_OK ||
        AParcel_readStrongBinder(parcel,&binder)!=STATUS_OK || !binder) {
        LOG("could not obtain the reference software service");
        return 4;
    }
    AParcel_delete(parcel);
    const char* name="android.hardware.security.keymint.IKeyMintDevice/default";
    binder_status_t status=AServiceManager_addService(binder,name);
    LOG("AOSP SOFTWARE backend %s registration status=%d",name,status);
    if (status!=STATUS_OK) return 5;
    ABinderProcess_joinThreadPool();
    return 6;
}
