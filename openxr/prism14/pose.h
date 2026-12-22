// SPDX-License-Identifier: MIT
#pragma once
#include <stdint.h>
#include <math.h>
#define POSE_MAGIC 0x47585031u
#define POSE_SOCKET "pacific.xr.bmi055.1"
#define POSE_MAX_AGE 25000000LL
enum Phase { SETTLE, PITCH_UP, LEVEL, TURN_LEFT, CENTER, TRACK, LOST };
typedef struct {
    uint32_t magic,phase;
    int64_t gyroNs,accelNs;
    float x,y,z,w;
    uint32_t samples,resets;
} PosePacket;
static inline int poseFresh(const PosePacket *p,int64_t now) {
    float n=p->x*p->x+p->y*p->y+p->z*p->z+p->w*p->w;
    return p->magic==POSE_MAGIC && p->phase==TRACK && p->samples &&
        p->gyroNs>0 && p->accelNs>0 && now>=p->gyroNs && now>=p->accelNs &&
        now-p->gyroNs<=POSE_MAX_AGE && now-p->accelNs<=POSE_MAX_AGE &&
        isfinite(n) && n>.999f && n<1.001f;
}
