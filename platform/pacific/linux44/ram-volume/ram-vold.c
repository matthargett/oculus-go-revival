// SPDX-License-Identifier: GPL-2.0-only
// Android 14 storage lifecycle for a sealed RAM-boot experiment.
// No device, partition, filesystem creation, encryption or mapping operations.
#include <android/binder_ibinder.h>
#include <android/binder_parcel.h>
#include <android/binder_status.h>
#include <android/log.h>
#include <errno.h>
#include <linux/magic.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#include <sys/prctl.h>
#include <sys/stat.h>
#include <sys/system_properties.h>
#include <sys/vfs.h>
#include <unistd.h>

#include "transactions.h"

// Platform Binder APIs exported by the pinned libbinder_ndk.so.
extern binder_exception_t AServiceManager_addService(AIBinder *, const char *);
extern AIBinder *AServiceManager_checkService(const char *);
extern bool ABinderProcess_setThreadPoolMaxThreadCount(uint32_t);
extern void ABinderProcess_joinThreadPool(void);

#define LOG(...) __android_log_print(ANDROID_LOG_INFO,"PacificRamVold",__VA_ARGS__)
#define READ(call) do { binder_status_t rc_ = (call); if (rc_) return rc_; } while (0)
#define COUNT(a) (sizeof(a) / sizeof((a)[0]))

static dev_t ram;
static AIBinder *listener;
static AIBinder_Class *task_class;
static bool started, stopped, keyguard;
static int32_t serial = -1;

static bool ram_dir(const char *path) {
    struct stat st;
    return !lstat(path,&st) && S_ISDIR(st.st_mode) && st.st_dev==ram &&
           st.st_uid==1000 && !(st.st_mode & S_IWOTH);
}

static bool ready(int flags) {
    if ((flags & 1) && (!ram_dir("/data/user_de/0") || !ram_dir("/data/system_de/0") ||
                        !ram_dir("/data/misc_de/0"))) return false;
    if ((flags & 2) && (!ram_dir("/data/user/0") || !ram_dir("/data/system_ce/0") ||
                        !ram_dir("/data/misc_ce/0"))) return false;
    return ram_dir("/data/system") && ram_dir("/data/misc/profiles/cur/0");
}

static int64_t capacity(void) {
    struct stat st;
    struct statfs fs;
    if (lstat("/data",&st) || !S_ISDIR(st.st_mode) || st.st_dev!=ram ||
        statfs("/data",&fs) || fs.f_type!=TMPFS_MAGIC || !fs.f_bsize || !fs.f_blocks)
        return -1;
    return (int64_t)fs.f_bsize * fs.f_blocks;
}

static binder_status_t reply(AParcel *out, int err) {
    AStatus *s=err ? AStatus_fromServiceSpecificError(err) : AStatus_newOk();
    binder_status_t result=AParcel_writeStatusHeader(out,s);
    AStatus_delete(s);
    return result;
}

// Internal volumes use a null or empty UUID. Never interpret remote strings
// as paths. No encrypted key material is requested, stored or logged.
struct text { char bytes[256]; };
static bool receive_text(void *ctx,int32_t len,char **buf) {
    struct text *s=ctx;
    if (!s) return false;
    if (len==-1) {
        // AParcel passes no output slot for a null String (internal volume).
        s->bytes[0]=0;
        if (buf) *buf=NULL;
        return true;
    }
    if (!buf) return false;
    if (len<1 || (size_t)len>sizeof(s->bytes)) return false;
    *buf=s->bytes;
    return true;
}

// The framework pushes package and sandbox tables for each storage reset.
// Retain bounded RAM-only tables. No FUSE views or emulated disks are exposed.
enum { MAX_MAP=1024 };
struct mapping { int32_t n, ids[MAX_MAP]; struct text names[MAX_MAP]; };
static struct mapping apps, sandboxes, next_map;
static binder_status_t map_ids(const AParcel *p,bool ids_first) {
    for (int field=0; field<2; field++) {
        int32_t n;
        READ(AParcel_readInt32(p,&n));
        if (n<0 || n>MAX_MAP || (field && n!=next_map.n)) return STATUS_BAD_VALUE;
        next_map.n=n;
        for (int32_t i=0;i<n;i++) {
            if (ids_first==(field==0)) {
                READ(AParcel_readInt32(p,&next_map.ids[i]));
            } else {
                READ(AParcel_readString(p,&next_map.names[i],receive_text));
            }
        }
    }
    if (AParcel_getDataPosition(p)!=AParcel_getDataSize(p)) return STATUS_BAD_VALUE;
    *(ids_first?&sandboxes:&apps)=next_map;
    LOG("stored %d %s entries",next_map.n,ids_first?"sandbox":"package");
    return STATUS_OK;
}

static void *create(void *data) { return data; }
static void destroy(void *data) { (void)data; }
static binder_status_t no_calls(AIBinder *b, transaction_code_t c, const AParcel *in, AParcel *out) {
    (void)b; (void)c; (void)in; (void)out;
    return STATUS_UNKNOWN_TRANSACTION;
}

// A trim or GC request on tmpfs has no underlying flash work. Return the
// terminal unsupported result to the task callback instead of hanging it.
static binder_status_t finish_unsupported(const AParcel *in, AParcel *out) {
    AIBinder *callback=NULL;
    READ(AParcel_readStrongBinder(in,&callback));
    if (!callback) return reply(out,EOPNOTSUPP);
    AParcel *req=NULL, *res=NULL;
    binder_status_t rc=STATUS_BAD_TYPE;
    if (AIBinder_associateClass(callback,task_class))
        rc=AIBinder_prepareTransaction(callback,&req);
    if (!rc) rc=AParcel_writeInt32(req,-EOPNOTSUPP);
    if (!rc) rc=AParcel_writeInt32(req,0); // null PersistableBundle
    if (!rc) rc=AIBinder_transact(callback,Task_onFinished,&req,&res,FLAG_ONEWAY);
    if (req) AParcel_delete(req);
    if (res) AParcel_delete(res);
    AIBinder_decStrong(callback);
    LOG("tmpfs maintenance unsupported callback=%d",rc);
    return reply(out,rc ? EIO : 0);
}

static binder_status_t transact(AIBinder *binder,transaction_code_t op,const AParcel *in,AParcel *out) {
    (void)binder;
    uid_t caller=AIBinder_getCallingUid();
    if (caller!=1000 && caller!=0) return STATUS_PERMISSION_DENIED;
    if (stopped && op!=V_monitor) return reply(out,ESHUTDOWN);
    int32_t user=0, number=0, flags=0;
    struct text uuid={0};
    bool value;
    if (op!=V_monitor) LOG("request=%u uid=%u",op,caller);
    switch (op) {
    case V_setListener: {
        AIBinder *next=NULL;
        READ(AParcel_readStrongBinder(in,&next));
        if (listener) AIBinder_decStrong(listener);
        listener=next;
        break;
    }
    // Equivalent to cp_commitChanges() with isCheckpointing=false.
    // No checkpoint can be started here. Never call the boot control HAL.
    case V_commitChanges:
    case V_monitor:
    case V_initUser0:
        return reply(out,capacity()>0 && ready(3) ? 0 : ENODEV);
    case V_reset:
    case V_shutdown:
        stopped=op==V_shutdown;
        started=false; serial=-1; apps.n=0; sandboxes.n=0;
        break;
    case V_onUserAdded:
        READ(AParcel_readInt32(in,&user));
        READ(AParcel_readInt32(in,&number));
        READ(AParcel_readInt32(in,&flags)); // shared storage parent
        if (user || number<0 || (serial!=-1 && serial!=number)) return reply(out,EINVAL);
        serial=number;
        break;
    case V_onUserStarted:
    case V_onUserStopped:
        READ(AParcel_readInt32(in,&user));
        if (user || !ready(3)) return reply(out,ENODEV);
        started=op==V_onUserStarted;
        LOG("user=0 started=%d serial=%d",started,serial);
        break;
    case V_onSecureKeyguardStateChanged:
        READ(AParcel_readBool(in,&keyguard));
        break;
    case V_addAppIds:
    case V_addSandboxIds:
        READ(map_ids(in,op==V_addSandboxIds));
        break;
    case V_setUserKeyProtection: {
        // Lineage 21 FsCrypt.cpp fscrypt_set_ce_key_protection returns
        // immediately on non-FBE storage. Never copy or log the secret.
        READ(AParcel_readInt32(in,&user));
        char state[PROP_VALUE_MAX]={0};
        __system_property_get("ro.crypto.state",state);
        if (user || (state[0] && strcmp(state,"unencrypted")) ||
            capacity()<=0 || !ready(3)) return reply(out,EOPNOTSUPP);
        break;
    }
    case V_getUnlockedUsers:
        // The private unencrypted RAM filesystem has no locked CE key.
        if (!ready(3)) return reply(out,ENODEV);
        READ(reply(out,0));
        return AParcel_writeInt32Array(out,&user,1);
    case V_prepareUserStorage:
        READ(AParcel_readString(in,&uuid,receive_text));
        READ(AParcel_readInt32(in,&user));
        READ(AParcel_readInt32(in,&number));
        READ(AParcel_readInt32(in,&flags));
        if (uuid.bytes[0] || user || number<0 || (serial!=-1 && serial!=number) ||
            flags<1 || (flags&~3)) return reply(out,EINVAL);
        return reply(out,ready(flags) ? 0 : ENODEV);
    case V_getStorageSize: {
        int64_t n=capacity();
        if (n<=0) return reply(out,ENODEV);
        READ(reply(out,0));
        return AParcel_writeInt64(out,n);
    }
    case V_needsCheckpoint:
    case V_needsRollback:
    case V_isCheckpointing:
    case V_supportsCheckpoint:
    case V_supportsBlockCheckpoint:
    case V_supportsFileCheckpoint:
    case V_incFsEnabled:
        READ(reply(out,0));
        return AParcel_writeBool(out,false);
    case V_fstrim:
        READ(AParcel_readInt32(in,&flags));
        return finish_unsupported(in,out);
    case V_runIdleMaint:
        READ(AParcel_readBool(in,&value));
        return finish_unsupported(in,out);
    case V_abortIdleMaint:
        return finish_unsupported(in,out);
    case V_getStorageLifeTime:
    case V_getWriteAmount:
        READ(reply(out,0));
        return AParcel_writeInt32(out,-1); // no physical media counters
    default:
        LOG("unsupported transaction %u",op);
        return reply(out,EOPNOTSUPP);
    }
    return reply(out,0);
}

int main(void) {
    struct stat st;
    char crypto[PROP_VALUE_MAX]={0};
    __system_property_get("ro.crypto.state",crypto);
    if (getuid()!=1000 || geteuid()!=1000 || getgid()!=1000 || getgroups(0,NULL)!=0 ||
        prctl(PR_GET_NO_NEW_PRIVS,0UL,0UL,0UL,0UL)!=1 ||
        (crypto[0] && strcmp(crypto,"unencrypted")) || lstat("/data",&st)) return 2;
    ram=st.st_dev;
    if (capacity()<=0 || !ready(3)) { LOG("private tmpfs user 0 unavailable"); return 3; }
    if (AServiceManager_checkService("vold")) return 4;
    AIBinder_Class *v=AIBinder_Class_define("android.os.IVold",create,destroy,transact);
    task_class=AIBinder_Class_define("android.os.IVoldTaskListener",create,destroy,no_calls);
    if (!v || !task_class || !ABinderProcess_setThreadPoolMaxThreadCount(0)) return 5;
    AIBinder *b=AIBinder_new(v,&started);
    if (!b || AServiceManager_addService(b,"vold")!=EX_NONE) return 6;
    LOG("registered IVold tmpfs bytes=%lld user=0 unlocked=1",(long long)capacity());
    ABinderProcess_joinThreadPool();
    return 7;
}
