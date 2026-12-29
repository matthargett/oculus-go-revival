// SPDX-License-Identifier: MIT
// Host stand-in for service/pacific.cpp. The real profile device under the
// real prediction wrapper (prediction.hpp), in the order pacific.cpp applies
// them, fed by a synthetic packet thread in place of the IMU socket. Left
// out: the socket session, its reconnects and the Android log.
#include "pacific.hpp"
#include "prediction.hpp"
#include "util/u_device.h"
#include "util/u_distortion_mesh.h"
#include "util/u_tracking_origin.h"

#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <thread>
#include <time.h>
#include <unistd.h>

namespace {
int64_t monotonic() {
    timespec ts{};
    return clock_gettime(CLOCK_MONOTONIC, &ts) ? 0 : int64_t(ts.tv_sec)*1000000000 + ts.tv_nsec;
}
struct Host final : xrt_tracking_origin {
    pacific::Device dev{monotonic, 13888889, .0635f, false};
    std::atomic<bool> stop{false};
    std::thread worker;
    static Host *from(xrt_device *d) { return static_cast<Host *>(d->tracking_origin); }
    decltype(xrt_device::get_tracked_pose) originalPose = dev.get_tracked_pose;
    decltype(xrt_device::get_view_poses) originalViews = dev.get_view_poses;
    std::atomic<unsigned> total{0}, predicted{0};
    PacificPrediction prediction;
    bool checked = pacificPredictionCheck();
    // As Pacific::observe in pacific.cpp, without its counters for the log.
    void observe(xrt_space_relation *out, int64_t t) {
        if (checked && prediction.predict(monotonic(), t, out)) ++predicted;
        ++total;
    }
    Host() {
        u_tracking_origin_init(this, XRT_TRACKING_TYPE_OTHER, "Pacific IMU");
        dev.tracking_origin = this;
        auto distortion = dev.compute_distortion;
        u_device_populate_function_pointers(&dev, dev.get_tracked_pose, [](xrt_device *d) { delete from(d); });
        dev.get_tracked_pose = [](xrt_device *d, xrt_input_name name, int64_t t, xrt_space_relation *out) {
            auto &s = *from(d);
            auto ret = s.originalPose(d, name, t, out);
            if (ret == XRT_SUCCESS) s.observe(out, t);
            return ret;
        };
        dev.get_view_poses = [](xrt_device *d, const xrt_vec3 *ipd, int64_t t, xrt_view_type view, uint32_t n,
                                xrt_space_relation *out, xrt_fov *fov, xrt_pose *poses) {
            auto &s = *from(d);
            auto ret = s.originalViews(d, ipd, t, view, n, out, fov, poses);
            if (ret == XRT_SUCCESS) s.observe(out, t);
            return ret;
        };
        dev.compute_distortion = distortion;
        dev.get_visibility_mask = u_device_get_visibility_mask;
        snprintf(dev.str, sizeof(dev.str), "Oculus Go 3DoF");
        snprintf(dev.serial, sizeof(dev.serial), "Pacific-HMD");
        u_distortion_mesh_fill_in_compute(&dev);
        // HOST_IMU=0 leaves the device without a sample, as before the daemon connects.
        const char *imu = getenv("HOST_IMU");
        if (!imu || imu[0] != '0') worker = std::thread([this] { run(); });
    }
    ~Host() {
        stop = true;
        if (worker.joinable()) worker.join();
        fprintf(stderr, "HostHead calls=%u predicted=%u check=%d\n", total.load(), predicted.load(), checked);
        free(dev.hmd->distortion.mesh.vertices);
        free(dev.hmd->distortion.mesh.indices);
    }
    void run() {
        uint32_t n = 0;
        const float yaw = .5f;  // Fixed heading, so placement is checkable.
        while (!stop) {
            const int64_t now = monotonic();
            PosePacket p{POSE_MAGIC, TRACK, now, now, 0, std::sin(yaw / 2), 0, std::cos(yaw / 2), ++n, 0};
            prediction.append(p, dev.push(p));
            usleep(4000);
        }
    }
};
}

extern "C" xrt_device *pacific_device_create(void) { return &(new Host)->dev; }
