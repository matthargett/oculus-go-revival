// SPDX-License-Identifier: MIT
// Android guest HMD. Keep Binder and IMU I/O out of pose callbacks.
#include "pacific.hpp"
#include "prediction.hpp"
#include "util/u_device.h"
#include "util/u_distortion_mesh.h"
#include "util/u_tracking_origin.h"

#include <android/log.h>
#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <poll.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <thread>
#include <time.h>
#include <unistd.h>

namespace {
#define NOTE(...) __android_log_print(ANDROID_LOG_INFO, "PacificHMD", __VA_ARGS__)
int64_t monotonic() {
    timespec ts{};
    return clock_gettime(CLOCK_MONOTONIC, &ts) ? 0 : int64_t(ts.tv_sec)*1000000000 + ts.tv_nsec;
}

struct Pacific final : xrt_tracking_origin {
    pacific::Device dev{monotonic, 13888889, .0635f, false};
    std::atomic<bool> stop{false};
    std::thread worker;
    unsigned packets = 0, good = 0, advancing = 0, repeated = 0, retries = 0;
    int64_t last = 0, ageMax = 0, delayMax = 0;
    static Pacific *from(xrt_device *d) { return static_cast<Pacific *>(d->tracking_origin); }

    decltype(xrt_device::get_tracked_pose) originalPose = dev.get_tracked_pose;
    decltype(xrt_device::get_view_poses) originalViews = dev.get_view_poses;
    std::atomic<unsigned> total{0}, tracked{0}, positioned{0}, views{0}, future{0};
    PacificPrediction prediction;
    bool checked=pacificPredictionCheck();
    std::atomic<unsigned> predicted{0}, extended{0}, outside{0};
    void observe(xrt_space_relation *out, int64_t t) {
        const int64_t now=monotonic();
        const bool beyond=t>now+2*PacificPrediction::period;
        if (checked && prediction.predict(now,t,out)) {
            ++predicted;
            if (beyond) ++extended;
        }
        if (t>now+PacificPrediction::horizon) ++outside;
        ++total;
        unsigned flags=out->relation_flags;
        if (flags & XRT_SPACE_RELATION_ORIENTATION_TRACKED_BIT) ++tracked;
        if (flags & XRT_SPACE_RELATION_POSITION_TRACKED_BIT) ++positioned;
        if (beyond) ++future;
    }
    Pacific() {
        u_tracking_origin_init(this, XRT_TRACKING_TYPE_OTHER, "Pacific IMU");
        dev.tracking_origin = this;
        auto distortion = dev.compute_distortion;
        u_device_populate_function_pointers(&dev, dev.get_tracked_pose,
                                            [](xrt_device *d) { delete from(d); });
        dev.get_tracked_pose = [](xrt_device *d,xrt_input_name name,int64_t t,xrt_space_relation *out) {
            auto &s=*from(d);
            auto ret=s.originalPose(d,name,t,out);
            if(ret==XRT_SUCCESS) s.observe(out,t);
            return ret;
        };
        dev.get_view_poses = [](xrt_device *d,const xrt_vec3 *ipd,int64_t t,xrt_view_type view,
                                uint32_t n,xrt_space_relation *out,xrt_fov *fov,xrt_pose *poses) {
            auto &s=*from(d);
            auto ret=s.originalViews(d,ipd,t,view,n,out,fov,poses);
            if(ret==XRT_SUCCESS) { ++s.views; s.observe(out,t); }
            return ret;
        };
        dev.compute_distortion = distortion;
        dev.get_visibility_mask = u_device_get_visibility_mask;
        snprintf(dev.str, sizeof(dev.str), "Oculus Go 3DoF");
        snprintf(dev.serial, sizeof(dev.serial), "Pacific-HMD");
        u_distortion_mesh_fill_in_compute(&dev);
        NOTE("3DoF 72Hz 2x1280x1440 v6 optics, pid=%d",getpid());
        NOTE("prediction test=%d rate=1rad/s lead=40ms freshness=25ms guard=4_periods",checked);
        worker = std::thread([this]{ run(); });
    }
    ~Pacific() {
        stop = true;
        worker.join();
        free(dev.hmd->distortion.mesh.vertices);
        free(dev.hmd->distortion.mesh.indices);
    }
    const char *session(int fd) {
        static_assert(sizeof(PosePacket)==48);
        sockaddr_un addr{};
        addr.sun_family = AF_UNIX;
        memcpy(addr.sun_path+1, POSE_SOCKET, sizeof(POSE_SOCKET)-1);
        if (connect(fd,reinterpret_cast<sockaddr*>(&addr),offsetof(sockaddr_un,sun_path)+sizeof(POSE_SOCKET))) return "connect";
        ucred cred{};
        socklen_t length = sizeof(cred);
        if (getsockopt(fd,SOL_SOCKET,SO_PEERCRED,&cred,&length) || length!=sizeof(cred) || cred.uid!=1000) return "peer";
        bool retry = false;
        while (!stop) {
            int64_t start=monotonic();
            if (send(fd,"P",1,MSG_NOSIGNAL)!=1) return "send";
            pollfd p{fd,POLLIN,0};
            PosePacket sample{};
            // Keep waiting for the same reply across signals. Never enqueue
            // another request on a socket with an outstanding response.
            const int64_t deadline=start+50000000;
            for (;;) {
                const int64_t remaining=deadline-monotonic();
                if (remaining<=0) return "timeout";
                int n=poll(&p,1,int((remaining+999999)/1000000));
                if (n==0) return "timeout";
                if (n<0 && errno==EINTR && !stop) continue;
                if (n<0) return "poll";
                if (!(p.revents&POLLIN)) return "hangup";
                break;
            }
            if (recv(fd,&sample,sizeof(sample),MSG_TRUNC)!=sizeof(sample)) return "receive";
            ++packets;
            bool fresh = dev.push(sample);
            prediction.append(sample,fresh);
            if (fresh) {
                ++good;
                if (sample.gyroNs>last) ++advancing; else ++repeated;
                last=sample.gyroNs;
                ageMax=std::max(ageMax,monotonic()-last);
            }
            delayMax=std::max(delayMax,monotonic()-start);
            if (packets==1 || packets%500==0) {
                NOTE("packets=%u fresh=%u advancing=%u repeat=%u maxAgeUs=%lld maxIPCus=%lld phase=%u",
                     packets, good, advancing, repeated, (long long)ageMax/1000, (long long)delayMax/1000, sample.phase);
                NOTE("calls=%u stereo=%u tracked=%u positioned=%u beyondWindow=%u retries=%u",
                     total.load(),views.load(),tracked.load(),positioned.load(),future.load(),retries);
                NOTE("prediction total=%u beyondTwo=%u outsideFour=%u",
                     predicted.load(),extended.load(),outside.load());
                ageMax=delayMax=0;
            }
            // A late consumer wakeup can leave a stale response queued. Fetch
            // once immediately without extending the 25 ms freshness bound.
            if (!retry && !fresh && sample.phase==TRACK && sample.magic==POSE_MAGIC) {
                retry=true;
                ++retries;
                continue;
            }
            retry=false;
            usleep(4000);
        }
        return "stop";
    }
    void run() {
        pthread_setname_np(pthread_self(),"pacific-pose");
        unsigned delayUs=200000;
        while (!stop) {
            const unsigned before=good;
            const char *reason="socket";
            errno=0;
            int fd=socket(AF_UNIX,SOCK_SEQPACKET|SOCK_CLOEXEC|SOCK_NONBLOCK,0);
            if (fd>=0) {
                reason=session(fd);
                int saved=errno;
                prediction.append({},false);
                close(fd);
                errno=saved;
            }
            if (!stop) {
                // A single timeout after a live stream used to cost a
                // further 200 ms. Back off when the peer remains absent.
                if (good!=before) delayUs=2000;
                NOTE("pose reconnect reason=%s errno=%d packets=%u delayUs=%u calls=%u tracked=%u",
                     reason,errno,packets,delayUs,total.load(),tracked.load());
                usleep(delayUs);
                delayUs=std::min(2*delayUs,200000u);
            }
        }
    }
};
}

extern "C" xrt_device *pacific_device_create(void) {
    return &(new Pacific)->dev;
}
