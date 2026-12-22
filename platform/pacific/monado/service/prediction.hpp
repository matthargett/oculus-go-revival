// SPDX-License-Identifier: MIT
#pragma once
#include "math/m_relation_history.h"
#include "pose.h"

#include <cmath>
#include <mutex>

// Producer timestamps and client display timestamps share CLOCK_MONOTONIC.
// A longer application prediction horizon never relaxes the sensor age gate.
class PacificPrediction final {
public:
    static constexpr int64_t period = 13888889;
    static constexpr int64_t horizon = 4 * period;
    PacificPrediction() { m_relation_history_create(&history); }
    ~PacificPrediction() { m_relation_history_destroy(&history); }
    void append(const PosePacket &p, bool accepted) {
        std::lock_guard<std::mutex> lock(mutex);
        if (!accepted || p.resets != newest.resets || p.gyroNs - newest.gyroNs > POSE_MAX_AGE) {
            m_relation_history_clear(history);
            newest = {};
        }
        if (!accepted || newest.gyroNs >= p.gyroNs) return;
        xrt_space_relation r = XRT_SPACE_RELATION_ZERO;
        const float n=std::sqrt(p.x*p.x+p.y*p.y+p.z*p.z+p.w*p.w);
        r.pose.orientation = {p.x/n,p.y/n,p.z/n,p.w/n};
        r.relation_flags = static_cast<xrt_space_relation_flags>(
            XRT_SPACE_RELATION_ORIENTATION_VALID_BIT | XRT_SPACE_RELATION_ORIENTATION_TRACKED_BIT);
        if (m_relation_history_push_with_motion_estimation(history,&r,p.gyroNs)) newest=p;
    }
    bool predict(int64_t now, int64_t target, xrt_space_relation *out) {
        std::lock_guard<std::mutex> lock(mutex);
        if (!poseFresh(&newest,now) || target <= newest.gyroNs || target-newest.gyroNs>horizon) return false;
        xrt_space_relation r = XRT_SPACE_RELATION_ZERO;
        if (m_relation_history_get(history,target,&r)!=M_RELATION_HISTORY_RESULT_PREDICTED) return false;
        constexpr unsigned required=XRT_SPACE_RELATION_ANGULAR_VELOCITY_VALID_BIT |
            XRT_SPACE_RELATION_ORIENTATION_VALID_BIT | XRT_SPACE_RELATION_ORIENTATION_TRACKED_BIT;
        if ((r.relation_flags&required)!=required) return false;
        const auto &v=r.angular_velocity;
        const auto &q=r.pose.orientation;
        const float n=q.x*q.x+q.y*q.y+q.z*q.z+q.w*q.w;
        if (!(n>.999f && n<1.001f && v.x*v.x+v.y*v.y+v.z*v.z<400.f)) return false;
        out->pose.orientation=q;
        out->angular_velocity=v;
        out->relation_flags=static_cast<xrt_space_relation_flags>(required | XRT_SPACE_RELATION_POSITION_VALID_BIT);
        return true;
    }
private:
    std::mutex mutex;
    m_relation_history *history=nullptr;
    PosePacket newest{};
};

// Isolated synthetic test. Never push test samples to the live device.
inline bool pacificPredictionCheck() {
    PacificPrediction h;
    constexpr int64_t t=1000000000, dt=10000000, lead=40000000;
    PosePacket p{POSE_MAGIC,TRACK,t,t,0,0,0,1,1,0};
    xrt_space_relation r = XRT_SPACE_RELATION_ZERO;
    h.append(p,true);
    if (h.predict(t,t+lead,&r)) return false;
    p.gyroNs=p.accelNs=t+dt;
    p.y=std::sin(.005f); p.w=std::cos(.005f);
    h.append(p,true);
    if (!h.predict(t+dt,t+dt+lead,&r) ||
        std::abs(r.pose.orientation.y-std::sin(.025f))>.0001f ||
        (r.relation_flags&XRT_SPACE_RELATION_POSITION_TRACKED_BIT)) return false;
    if (h.predict(t+dt+POSE_MAX_AGE+1,t+dt+lead,&r)) return false;
    if (h.predict(t+dt,t+dt+PacificPrediction::horizon+1,&r)) return false;
    p.gyroNs=p.accelNs=t+2*dt;
    ++p.resets;
    h.append(p,true);
    return !h.predict(t+2*dt,t+2*dt+lead,&r);
}
