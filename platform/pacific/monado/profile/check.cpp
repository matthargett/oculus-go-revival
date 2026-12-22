// SPDX-License-Identifier: MIT
#include "pacific.hpp"
#include <cstdio>
#include <ctime>
#ifdef __ANDROID__
#include <android/log.h>
#include <poll.h>
#include <fcntl.h>
#include <cstring>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
#define NOTE(...) __android_log_print(ANDROID_LOG_INFO,"GoProfile",__VA_ARGS__)
#else
#define NOTE(...) do { std::printf(__VA_ARGS__); std::putchar('\n'); } while (0)
#endif
#define CHECK(expr) do { if (!(expr)) { NOTE("failed line=%d",__LINE__); return false; } } while (0)

#if defined(__ANDROID__) && defined(PACIFIC_MONADO_SENSORS)
#include "sensors.hpp"
#endif

namespace {
int64_t test_time;
int64_t clock_fake() { return test_time; }
constexpr int64_t period = 13888889;
constexpr auto head = XRT_INPUT_GENERIC_HEAD_POSE;

bool geometry() {
    unsigned points = 0;
    float worst = 0;
    for (bool portrait : {false, true}) {
        pacific::Device d(clock_fake, period, .0635f, portrait);
        auto &p = *d.hmd;
        CHECK(p.view_count == 2 && p.screens[0].nominal_frame_interval_ns == period);
        CHECK(p.screens[0].w_pixels == (portrait ? 1440 : 2560));
        CHECK(p.screens[0].h_pixels == (portrait ? 2560 : 1440));
        xrt_uv_triplet triplet{};
        CHECK(xrt_device_compute_distortion(&d,2,0,0,&triplet) == XRT_ERROR_INVALID_ARGUMENT);
        CHECK(xrt_device_compute_distortion(&d,0,-.1f,0,&triplet) == XRT_ERROR_INVALID_ARGUMENT);
        CHECK(xrt_device_compute_distortion(&d,0,0,NAN,&triplet) == XRT_ERROR_INVALID_ARGUMENT);
        for (unsigned eye = 0; eye < 2; ++eye) {
            auto &v = p.views[eye];
            CHECK(v.display.w_pixels == 1280 && v.display.h_pixels == 1440);
            CHECK(v.viewport.w_pixels == (portrait ? 1440 : 1280));
            CHECK(v.viewport.h_pixels == (portrait ? 1280 : 1440));
            CHECK(v.viewport.x_pixels == (portrait ? 0 : eye*1280));
            CHECK(v.viewport.y_pixels == (portrait ? eye*1280 : 0));
            CHECK(v.rot.v[0]*v.rot.v[3] - v.rot.v[1]*v.rot.v[2] == 1.f);
            CHECK(v.rot.v[1] == (portrait ? 1 : 0));
            // Evaluate every vertex and edge midpoint on a 64-cell Monado grid.
            for (int row = 0; row <= 64; ++row) for (int col = 0; col <= 64; ++col) {
                CHECK(xrt_device_compute_distortion(&d,eye,col/64.f,row/64.f,&triplet) == XRT_SUCCESS);
                const int a = (row/2)*33 + (col+1)/2;
                const int b = ((row+1)/2)*33 + col/2;
                auto verify = [&](xrt_vec2 uv, auto member) {
                    const auto &left = optics::mesh[eye][a].*member;
                    const auto &right = optics::mesh[eye][b].*member;
                    for (int k = 0; k < 2; ++k) {
                        float value = k ? uv.y : uv.x;
                        float error = std::abs((value * 2 - 1) - (left[k] + right[k]) / 2);
                        if (!std::isfinite(error) || error > 1e-6f) return false;
                        worst = std::max(worst,error);
                    }
                    return true;
                };
                CHECK(verify(triplet.r,&optics::Vertex::red));
                CHECK(verify(triplet.g,&optics::Vertex::green));
                CHECK(verify(triplet.b,&optics::Vertex::blue));
                ++points;
            }
        }
    }
    NOTE("mesh queries=%u rgb_components=%u max_tangent_error=%.9g",points,points*6,worst);
    return true;
}

bool poses() {
    pacific::Device d(clock_fake, period, .0635f, false);
    xrt_space_relation r{};
    xrt_vec3 nominal{.063f,0,0};
    xrt_fov f[2]{};
    xrt_pose eyes[2]{};
    test_time = 1000000000;
    CHECK(d.supported.orientation_tracking && !d.supported.position_tracking);
    CHECK(xrt_device_get_tracked_pose(&d,head,test_time,&r) == XRT_SUCCESS);
    CHECK(r.relation_flags == XRT_SPACE_RELATION_BITMASK_NONE);
    CHECK(xrt_device_get_view_poses(&d,&nominal,test_time,XRT_VIEW_TYPE_MONO,1,&r,f,eyes) ==
          XRT_ERROR_UNSUPPORTED_VIEW_TYPE);
    PosePacket p{POSE_MAGIC,TRACK,test_time,test_time,0,.6f,0,.8f,50,0};
    CHECK(d.push(p));
    constexpr unsigned valid = XRT_SPACE_RELATION_ORIENTATION_VALID_BIT | XRT_SPACE_RELATION_POSITION_VALID_BIT;
    constexpr unsigned tracked = valid | XRT_SPACE_RELATION_ORIENTATION_TRACKED_BIT;
    auto check = [&](int64_t query, unsigned flags) {
        return xrt_device_get_view_poses(&d,&nominal,query,XRT_VIEW_TYPE_STEREO,2,&r,f,eyes) == XRT_SUCCESS &&
               r.relation_flags == flags && std::abs(r.pose.orientation.y - .6f) < 1e-6f &&
               r.pose.position.x == 0 && r.pose.position.y == 0 && r.pose.position.z == 0 &&
               eyes[0].position.x == -.03175f && eyes[1].position.x == .03175f &&
               f[0].angle_left == -f[1].angle_right && f[0].angle_up == -f[1].angle_down;
    };
    CHECK(check(test_time,tracked));
    CHECK(check(test_time - 1,valid));
    CHECK(check(test_time + period * 2,tracked));
    CHECK(check(test_time + period * 2 + 1,valid));
    test_time += POSE_MAX_AGE;
    CHECK(check(test_time,tracked));
    ++test_time;
    CHECK(check(test_time,valid));
    p.gyroNs = p.accelNs = test_time;
    CHECK(d.push(p) && check(test_time,tracked));
    for (int i=0; i<6; ++i) {
        auto bad=p;
        switch(i) {
            case 0: bad.phase = LOST; break;
            case 1: bad.y = NAN; break;
            case 2: bad.magic = 0; break;
            case 3: --bad.gyroNs; break;
            case 4: ++bad.gyroNs; break;
            case 5: bad.accelNs -= POSE_MAX_AGE + 1; break;
        }
        CHECK(!d.push(bad) && check(test_time,valid));
        CHECK(d.push(p) && check(test_time,tracked));
    }
    NOTE("fallback and recovery pass");
    return true;
}

#ifdef __ANDROID__
int64_t monotonic() {
    timespec ts{};
    if (clock_gettime(CLOCK_MONOTONIC,&ts)) return 0;
    return int64_t(ts.tv_sec) * 1000000000 + ts.tv_nsec;
}

bool live() {
    static_assert(sizeof(PosePacket)==48);
    static_assert(XRT_MAX_LAYERS==32);
    pacific::Device d(monotonic, period, .0635f, true);
    sockaddr_un addr{};
    addr.sun_family=AF_UNIX;
    memcpy(addr.sun_path+1,POSE_SOCKET,sizeof(POSE_SOCKET)-1);
    struct Socket {
        int fd=socket(AF_UNIX,SOCK_SEQPACKET|SOCK_CLOEXEC|SOCK_NONBLOCK,0);
        ~Socket() { if (fd>=0) close(fd); }
    } client;
    int fd=client.fd;
    CHECK(fd>=0);
    CHECK(!connect(fd,reinterpret_cast<sockaddr*>(&addr),offsetof(sockaddr_un,sun_path)+sizeof(POSE_SOCKET)));
    ucred cred{};
    socklen_t length=sizeof(cred);
    CHECK(!getsockopt(fd,SOL_SOCKET,SO_PEERCRED,&cred,&length) && length==sizeof(cred) && cred.uid==1000);
    unsigned tracked=0, advancing=0;
    int64_t previous=0, oldest=0;
    xrt_space_relation r{};
    constexpr unsigned total=96*6;
    unsigned stale=0, phase=0, bad=0, repeated=0, expired=0, retries=0, recovered=0;
    int64_t worst=0, worstAccel=0, worstTransport=0, worstRetry=0;
    struct Reply{
        PosePacket packet{};
        int64_t sent=0, queued=0, received=0;
        long long run=0, wait=0;
    };
    // The guest kernel timestamps Unix seqpacket datagrams at enqueue.
    // Compare the send/recv window to the socket timestamp and the caller's
    // runqueue wait. Neither diagnostic is required for the pose protocol.
    int on=1;
    bool stamps=setsockopt(fd,SOL_SOCKET,SO_TIMESTAMPNS,&on,sizeof(on))==0;
    int sched=open("/proc/thread-self/schedstat",O_RDONLY|O_CLOEXEC);
    auto stat=[&](long long &run,long long &wait){
        char b[96]{};
        return sched>=0 && pread(sched,b,sizeof(b)-1,0)>0 && sscanf(b,"%lld %lld",&run,&wait)==2;
    };
    auto query=[&](Reply &a,int timeout,bool stall=false){
        bool before=stat(a.run,a.wait);
        a.sent=monotonic();
        CHECK(send(fd,"P",1,MSG_NOSIGNAL)==1);
        pollfd p{fd,POLLIN,0};
        CHECK(poll(&p,1,timeout)==1 && (p.revents&POLLIN));
        if(stall)usleep(35000);
        alignas(cmsghdr) unsigned char control[CMSG_SPACE(sizeof(timespec))]{};
        iovec iov{&a.packet,sizeof(a.packet)};
        msghdr msg{};
        msg.msg_iov=&iov;
        msg.msg_iovlen=1;
        msg.msg_control=control;
        msg.msg_controllen=sizeof(control);
        CHECK(recvmsg(fd,&msg,MSG_TRUNC)==sizeof(a.packet));
        a.received=monotonic();
        timespec wall{};
        clock_gettime(CLOCK_REALTIME,&wall);
        long long run=0,wait=0;
        if(before && stat(run,wait)){a.run=run-a.run;a.wait=wait-a.wait;}
        else a.run=a.wait=-1000;
        for(auto *c=CMSG_FIRSTHDR(&msg);c;c=CMSG_NXTHDR(&msg,c)){
            if(c->cmsg_level!=SOL_SOCKET || c->cmsg_type!=SO_TIMESTAMPNS ||
               c->cmsg_len!=CMSG_LEN(sizeof(timespec)))continue;
            timespec when{};
            memcpy(&when,CMSG_DATA(c),sizeof(when));
            int64_t stamp=a.received-(wall.tv_sec-when.tv_sec)*1000000000LL-(wall.tv_nsec-when.tv_nsec);
            if(stamp>=a.sent && stamp<=a.received)a.queued=stamp;
        }
        CHECK(a.packet.magic==POSE_MAGIC);
        return true;
    };
    NOTE("timing stamps=%d schedstat=%d",stamps,sched>=0);
    for (unsigned i=0;i<total;++i) {
        Reply first;
        CHECK(query(first,100));
        PosePacket sample=first.packet;
        int64_t sent=first.sent,received=first.received;
        bool fresh=d.push(sample);
        int64_t t=monotonic();
        CHECK(xrt_device_get_tracked_pose(&d,head,t+period,&r)==XRT_SUCCESS);
        CHECK(!(r.relation_flags&XRT_SPACE_RELATION_POSITION_TRACKED_BIT));
        int64_t after=monotonic();
        int64_t gyroAge=t-sample.gyroNs, accelAge=t-sample.accelNs;
        worst=std::max(worst,gyroAge);
        worstAccel=std::max(worstAccel,accelAge);
        worstTransport=std::max(worstTransport,received-sent);
        bool valid=r.relation_flags&XRT_SPACE_RELATION_ORIENTATION_TRACKED_BIT;
        if(!valid || sample.gyroNs<=previous) {
            const char *why;
            if(valid){why="repeat";++repeated;}
            else if(sample.phase!=TRACK){why="phase";++phase;}
            else if(!fresh && std::max(gyroAge,accelAge)>POSE_MAX_AGE){why="stale";++stale;}
            else if(fresh){why="expired";++expired;}
            else {why="invalid";++bad;}
            if(repeated+phase+stale+expired+bad<=16)
                NOTE("miss=%s i=%u phase=%u resets=%u fresh=%d irq=%lld gyro_us=%lld accel_us=%lld transport_us=%lld local_us=%lld",
                     why,i,sample.phase,sample.resets,fresh,(long long)sample.gyroNs,(long long)(gyroAge/1000),
                     (long long)(accelAge/1000),(long long)((received-sent)/1000),(long long)((after-received)/1000));
            if(repeated+phase+stale+expired+bad<=16)
                NOTE("latency i=%u to_queue_us=%lld from_queue_us=%lld run_us=%lld runnable_us=%lld",
                     i,first.queued?(long long)((first.queued-sent)/1000):-1LL,
                     first.queued?(long long)((received-first.queued)/1000):-1LL,
                     first.run/1000,first.wait/1000);
        }
        // Preserve first-attempt counts, then ask at most once for a newer
        // packet. A timeout ends this single-flight test, since a late reply
        // must never get credited to a subsequent request.
        if(!valid && sample.phase==TRACK && after-std::min(sample.gyroNs,sample.accelNs)>POSE_MAX_AGE) {
            ++retries;
            Reply second;
            CHECK(query(second,5));
            sample=second.packet;
            fresh=d.push(sample);
            t=monotonic();
            CHECK(xrt_device_get_tracked_pose(&d,head,t+period,&r)==XRT_SUCCESS);
            CHECK(!(r.relation_flags&XRT_SPACE_RELATION_POSITION_TRACKED_BIT));
            valid=r.relation_flags&XRT_SPACE_RELATION_ORIENTATION_TRACKED_BIT;
            if(valid)++recovered;
            worstRetry=std::max(worstRetry,second.received-second.sent);
        }
        if (valid) {
            CHECK(fresh);
            ++tracked;
            if (sample.gyroNs>previous) ++advancing;
            previous=sample.gyroNs;
            oldest=std::max(oldest,t-sample.gyroNs);
        }
        usleep(2500);
    }
    NOTE("primary=%u retries=%u recovered=%u worst_retry_us=%lld",tracked-recovered,retries,recovered,
         (long long)(worstRetry/1000));
    // Repeat the late consumer condition deterministically, outside the
    // natural counters, then require a fresh packet and restored tracking.
    Reply delayed,control;
    CHECK(query(delayed,100,true));
    CHECK(delayed.packet.phase==TRACK && !d.push(delayed.packet));
    CHECK(query(control,5));
    CHECK(control.packet.gyroNs>delayed.packet.gyroNs && d.push(control.packet));
    CHECK(xrt_device_get_tracked_pose(&d,head,monotonic()+period,&r)==XRT_SUCCESS);
    CHECK(r.relation_flags&XRT_SPACE_RELATION_ORIENTATION_TRACKED_BIT);
    NOTE("control delayed_us=%lld from_queue_us=%lld recovered_us=%lld gyro_us=%lld",
         (long long)((delayed.received-delayed.sent)/1000),
         delayed.queued?(long long)((delayed.received-delayed.queued)/1000):-1LL,
         (long long)((control.received-control.sent)/1000),
         (long long)((control.received-control.packet.gyroNs)/1000));
    if(sched>=0)close(sched);
    // Withhold updates inside the test client, without stopping the daemon.
    usleep(35000);
    CHECK(xrt_device_get_tracked_pose(&d,head,monotonic(),&r)==XRT_SUCCESS);
    NOTE("reasons stale=%u phase=%u invalid=%u expired=%u repeated=%u gyro_us=%lld accel_us=%lld transport_us=%lld",
        stale,phase,bad,expired,repeated,(long long)(worst/1000),(long long)(worstAccel/1000),(long long)(worstTransport/1000));
    NOTE("samples=%u tracked=%u advancing=%u max_age_us=%lld held_flags=%u",total,tracked,advancing,
         static_cast<long long>(oldest/1000),unsigned(r.relation_flags));
    CHECK(tracked && advancing>1);
    CHECK(r.relation_flags==(XRT_SPACE_RELATION_ORIENTATION_VALID_BIT | XRT_SPACE_RELATION_POSITION_VALID_BIT));
    return true;
}
#endif
}

#ifdef __ANDROID__
extern "C" bool profile_check() {
#ifdef PACIFIC_MONADO_SENSORS
    bool events=false;
    std::thread queue([&]{events=sensors();});
#endif
    bool ok=geometry() && poses() && live();
#ifdef PACIFIC_MONADO_SENSORS
    queue.join();
    NOTE("sensor_queue pass=%d",events);
    ok=ok && events;
#endif
    NOTE("finished pass=%d",ok);
    return ok;
}
#else
int main() { return geometry() && poses() ? 0 : 1; }
#endif
