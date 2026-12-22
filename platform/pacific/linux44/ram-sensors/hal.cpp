// SPDX-License-Identifier: Apache-2.0
// Android 14, arm64 LP64 only. Adapt the authenticated IMU child channel
// to the stock Lineage 21 HIDL 1.0 bridge, leaving SensorService unchanged.
#include <android/log.h>
#include <dlfcn.h>
#include <errno.h>
#include <hardware/sensors.h>
#include <poll.h>
#include <pthread.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>
#include <string>
#include "sensor-wire.h"

#define LOG(...) __android_log_print(ANDROID_LOG_INFO,"PacificSensors",__VA_ARGS__)
namespace android::hardware {
void configureRpcThreadpool(size_t,bool);
void joinRpcThreadpool();
}
// The platform uses namespace std::__1. This entry point is the only
// C++ boundary. Both libc++ builds use the same arm64 string layout.
extern "C" int registerDefault(void*, const std::string&)
    asm("_ZN7android8hardware7sensors4V1_08ISensors17registerAsServiceERKNSt3__112basic_stringIcNS4_11char_traitsIcEENS4_9allocatorIcEEEE");
static_assert(sizeof(std::string)==24);
namespace {
constexpr int feed=3;
constexpr int64_t minNs=5000000, maxNs=1000000000;
constexpr int accel=1,gyro=2;
const sensor_t sensors[]={
    {.name="Pacific BMI055 Accelerometer",.vendor="Bosch",.version=1,.handle=accel,
     .type=SENSOR_TYPE_ACCELEROMETER,.maxRange=19.614f,.resolution=9.807f/1024,.power=.13f,
     .minDelay=minNs/1000,.stringType="android.sensor.accelerometer",.requiredPermission="",
     .maxDelay=maxNs/1000},
    {.name="Pacific BMI055 Gyroscope",.vendor="Bosch",.version=1,.handle=gyro,
     .type=SENSOR_TYPE_GYROSCOPE,.maxRange=34.906585f,.resolution=34.906585f/32768,.power=5.f,
     .minDelay=minNs/1000,.stringType="android.sensor.gyroscope",.requiredPermission="",
     .maxDelay=maxNs/1000},
};
int getList(sensors_module_t*,const sensor_t **list){
    *list=sensors;
    return 2;
}
int64_t now(clockid_t which){
    timespec t{};
    clock_gettime(which,&t);
    return t.tv_sec*1000000000LL+t.tv_nsec;
}
pthread_mutex_t lock=PTHREAD_MUTEX_INITIALIZER;
SensorRate command{};
int64_t intervals[]={minNs,minNs}, after[2]{};
struct Locked{
    Locked(){pthread_mutex_lock(&lock);}
    ~Locked(){pthread_mutex_unlock(&lock);}
};
bool valid(int h){return h==accel || h==gyro;}
int sendCommand(const SensorRate &request){
    if(send(feed,&request,sizeof(request),MSG_NOSIGNAL|MSG_DONTWAIT)!=sizeof(request))return -EIO;
    command=request;
    command.flush=0;
    return 0;
}
int activate(sensors_poll_device_t*,int h,int enabled){
    if(!valid(h))return -EINVAL;
    Locked guard;
    const int i=h-1;
    auto next=command;
    if(enabled && !next.period[i])after[i]=now(CLOCK_MONOTONIC);
    next.period[i]=enabled?intervals[i]:0;
    LOG("handle=%d activate=%d us=%lld",h,enabled,(long long)(next.period[i]/1000));
    return sendCommand(next);
}
int batch(sensors_poll_device_1_t*,int h,int flags,int64_t period,int64_t latency){
    if(!valid(h) || period<0 || latency<0)return -EINVAL;
    if(flags&SENSORS_BATCH_DRY_RUN)return 0;
    Locked guard;
    int i=h-1;
    intervals[i]=period<minNs?minNs:(period>maxNs?maxNs:period);
    if(!command.period[i])return 0;
    auto next=command;
    next.period[i]=intervals[i];
    return sendCommand(next);
}
int delay(sensors_poll_device_t*,int h,int64_t period){return batch(nullptr,h,0,period,0);}
int flush(sensors_poll_device_1_t*,int h){
    Locked guard;
    if(!valid(h) || !command.period[h-1])return -EINVAL;
    auto next=command;
    next.flush=h;
    return sendCommand(next);
}
int pollEvents(sensors_poll_device_t*,sensors_event_t *dst,int count){
    int n=0;
    while(n<count){
        SensorSample sample{};
        ssize_t got=recv(feed,&sample,sizeof(sample),MSG_TRUNC|MSG_DONTWAIT);
        if(got<0 && errno==EINTR)continue;
        if(got<0 && errno==EAGAIN){
            if(n)break;
            pollfd p{feed,POLLIN,0};
            if(poll(&p,1,-1)<0 && errno!=EINTR)return -EIO;
            continue;
        }
        if(got!=sizeof(sample)){LOG("producer ended");_exit(0);}
        auto &ev=dst[n];
        ev={};
        if(sample.flush){
            ev.version=META_DATA_VERSION;
            ev.type=SENSOR_TYPE_META_DATA;
            ev.meta_data.what=META_DATA_FLUSH_COMPLETE;
            ev.meta_data.sensor=sample.flush;
        }else{
            int i=sample.kind;
            Locked guard;
            if((unsigned)i>=2 || !command.period[i] || sample.ns<after[i])continue;
            ev.version=sizeof(ev);
            ev.sensor=sensors[i].handle;
            ev.type=sensors[i].type;
            // Preserve IRQ sampling times through the monotonic -> boot
            // clock conversion. Cache offset between suspend boundaries.
            static int64_t offset=0;
            int64_t mono=now(CLOCK_MONOTONIC);
            int64_t delta=now(CLOCK_BOOTTIME)-mono;
            if(delta-offset>100000 || delta<offset)offset=now(CLOCK_BOOTTIME)-now(CLOCK_MONOTONIC);
            ev.timestamp=sample.ns+offset;
            memcpy(ev.data,sample.axis,sizeof(sample.axis));
            ev.acceleration.status=sample.ready?SENSOR_STATUS_ACCURACY_MEDIUM:SENSOR_STATUS_UNRELIABLE;
        }
        ++n;
    }
    return n;
}
int closeDevice(hw_device_t*){return 0;}
int openDevice(const hw_module_t *module,const char *name,hw_device_t **out){
    if(strcmp(name,SENSORS_HARDWARE_POLL))return -EINVAL;
    static sensors_poll_device_1_t dev{};
    dev.common.tag=HARDWARE_DEVICE_TAG;
    dev.common.version=SENSORS_DEVICE_API_VERSION_1_3;
    dev.common.module=const_cast<hw_module_t*>(module);
    dev.common.close=closeDevice;
    dev.activate=activate;
    dev.setDelay=delay;
    dev.poll=pollEvents;
    dev.batch=batch;
    dev.flush=flush;
    *out=&dev.common;
    LOG("legacy adapter opened");
    return 0;
}
}
// Resolve only in our own process, without modifying vendor libraries.
extern "C" __attribute__((visibility("default"))) int hw_get_module(const char *id,const hw_module_t **out){
    if(strcmp(id,SENSORS_HARDWARE_MODULE_ID))return -ENOENT;
    static hw_module_methods_t methods{.open=openDevice};
    static sensors_module_t adapter{
        .common={.tag=HARDWARE_MODULE_TAG,.module_api_version=SENSORS_MODULE_API_VERSION_0_1,
          .hal_api_version=HARDWARE_HAL_API_VERSION,.id=SENSORS_HARDWARE_MODULE_ID,
          .name="Pacific BMI055",.author="Go Revival",.methods=&methods},
        .get_sensors_list=getList
    };
    *out=&adapter.common;
    return 0;
}
int main(int argc,char **argv){
    ucred peer{};
    socklen_t size=sizeof(peer);
    if(argc!=2 || strcmp(argv[1],"--feed") || getuid()!=1000 ||
       getsockopt(feed,SOL_SOCKET,SO_PEERCRED,&peer,&size) || peer.uid!=1000 || peer.pid!=getppid())return 1;
    android::hardware::configureRpcThreadpool(4,true);
    void *lib=dlopen("/linkerconfig/android.hardware.sensors@1.0-impl.so",RTLD_NOW|RTLD_LOCAL);
    if(!lib){LOG("bridge load %s",dlerror());return 2;}
    auto create=reinterpret_cast<void*(*)(const char*)>(dlsym(lib,"HIDL_FETCH_ISensors"));
    void *service=create?create("default"):nullptr;
    if(!service){LOG("bridge init failed");return 3;}
    int status=registerDefault(service,"default");
    LOG("ISensors/default status=%d",status);
    if(status)return 4;
    android::hardware::joinRpcThreadpool();
    return 5;
}
