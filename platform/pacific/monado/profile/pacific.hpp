// SPDX-License-Identifier: MIT
// A driver component for the service. The prober and IPC transport remain separate.
#pragma once
#include <algorithm>
#include <cmath>
#include <mutex>
#include <xrt/xrt_device.h>
#include "pose.h"
#include "lens.h"  // Locally generated Go v6 calibration, never distributed.

namespace pacific {
struct Device final : xrt_device {
    using Clock = int64_t (*)();

    // Caller provides a monotonic clock, measured panel period and user IPD.
    // Window rotation happens once, here only for a native portrait window.
    Device(Clock clock, uint64_t periodNs, float ipdMeters, bool portrait)
        : xrt_device{}, now(clock), ipd(ipdMeters) {
        name = XRT_DEVICE_GENERIC_HMD;
        device_type = XRT_DEVICE_TYPE_HMD;
        supported.orientation_tracking = true;
        supported.position_tracking = false;
        inputs = &head;
        input_count = 1;
        head.name = XRT_INPUT_GENERIC_HEAD_POSE;
        head.active = true;
        get_tracked_pose = pose;
        get_view_poses = views;
        compute_distortion = distortion;

        hmd = &panel;
        panel.view_count = 2;
        panel.blend_mode_count = 1;
        panel.blend_modes[0] = XRT_BLEND_MODE_OPAQUE;
        panel.screens[0] = {portrait ? 1440 : 2560, portrait ? 2560 : 1440, periodNs};
        panel.distortion.preferred = panel.distortion.models = XRT_DISTORTION_MODEL_COMPUTE;
        constexpr float q = 0.7853981633974483f;
        for (unsigned int i = 0; i < 2; ++i) {
            panel.distortion.fov[i] = {-q, q, q, -q};
            xrt_view &view = panel.views[i];
            view.display = {1280, 1440};
            if (portrait) {
                view.viewport = {0, i * 1280, 1440, 1280};
                view.rot.v[1] = 1;
                view.rot.v[2] = -1;
            } else {
                view.viewport = {i * 1280, 0, 1280, 1440};
                view.rot.v[0] = view.rot.v[3] = 1;
            }
        }
    }

    // Producer thread. No network, Binder or IMU I/O in compositor callbacks.
    bool push(const PosePacket &packet) {
        std::lock_guard<std::mutex> lock(mutex);
        if (!poseFresh(&packet, now()) || packet.gyroNs < newest.gyroNs) {
            live = false;
            return false;
        }
        newest = packet;
        float norm = std::sqrt(packet.x * packet.x + packet.y * packet.y +
                               packet.z * packet.z + packet.w * packet.w);
        held = {packet.x/norm, packet.y/norm, packet.z/norm, packet.w/norm};
        live = true;
        return true;
    }

private:
    xrt_input head{};
    xrt_hmd_parts panel{};
    Clock now;
    float ipd;
    std::mutex mutex;
    PosePacket newest{};
    xrt_quat held{0,0,0,1};
    bool live = false;

    static xrt_result_t pose(xrt_device *base, xrt_input_name input, int64_t requested,
                             xrt_space_relation *out) {
        *out = XRT_SPACE_RELATION_ZERO;
        if (input != XRT_INPUT_GENERIC_HEAD_POSE) return XRT_ERROR_INPUT_UNSUPPORTED;
        Device *d = static_cast<Device *>(base);
        std::lock_guard<std::mutex> lock(d->mutex);
        if (!d->newest.samples) return XRT_SUCCESS;
        out->pose.orientation = d->held;
        unsigned flags = XRT_SPACE_RELATION_ORIENTATION_VALID_BIT | XRT_SPACE_RELATION_POSITION_VALID_BIT;
        // Latest orientation only. No historic lookup or extrapolation. Suppress
        // tracking outside the two-period application prediction window.
        int64_t t = d->now();
        if (d->live && poseFresh(&d->newest, t) && requested >= d->newest.gyroNs &&
            requested <= t + 2 * int64_t(d->panel.screens[0].nominal_frame_interval_ns))
            flags |= XRT_SPACE_RELATION_ORIENTATION_TRACKED_BIT;
        out->relation_flags = static_cast<xrt_space_relation_flags>(flags);
        return XRT_SUCCESS;
    }

    static xrt_result_t views(xrt_device *base, const xrt_vec3 *, int64_t requested, xrt_view_type type,
                              uint32_t count, xrt_space_relation *out, xrt_fov *fov, xrt_pose *poses) {
        if (type != XRT_VIEW_TYPE_STEREO || count != 2) return XRT_ERROR_UNSUPPORTED_VIEW_TYPE;
        Device *d = static_cast<Device *>(base);
        for (unsigned i = 0; i < 2; ++i) {
            fov[i] = d->panel.distortion.fov[i];
            poses[i] = XRT_POSE_IDENTITY;
            poses[i].position.x = (i ? .5f : -.5f) * d->ipd;
        }
        return pose(base, XRT_INPUT_GENERIC_HEAD_POSE, requested, out);
    }

    static xrt_result_t distortion(xrt_device *, uint32_t view, float u, float v, xrt_uv_triplet *out) {
        if (view > 1 || !(u >= 0 && u <= 1 && v >= 0 && v <= 1)) return XRT_ERROR_INVALID_ARGUMENT;
        float x = u * 32, y = v * 32;
        unsigned col = std::min(31u, unsigned(x)), row = std::min(31u, unsigned(y));
        float dx = x - col, dy = y - row;
        const auto *cell = optics::mesh[view] + 33 * row + col;
        // Same diagonal as Monado's mesh strip and the Go calibration triangles.
        // Tangents span [-1,1] for 90 degree FOV. Preserve out-of-range UVs.
        auto uv = [&](auto member) {
            auto channel = [&](unsigned k) {
                auto a = [&](unsigned i) { return (cell[i].*member)[k]; };
                float tangent = (dx + dy <= 1)
                    ? (1 - dx - dy) * a(0) + dx * a(1) + dy * a(33)
                    : (dx + dy - 1) * a(34) + (1 - dy) * a(1) + (1 - dx) * a(33);
                return .5f + .5f * tangent;
            };
            return xrt_vec2{channel(0), channel(1)};
        };
        *out = {uv(&optics::Vertex::red), uv(&optics::Vertex::green), uv(&optics::Vertex::blue)};
        return XRT_SUCCESS;
    }
};
} // namespace pacific
