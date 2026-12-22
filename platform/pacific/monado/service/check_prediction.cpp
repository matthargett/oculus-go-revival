// SPDX-License-Identifier: MIT
#include "xrt/xrt_device.h"
#include "prediction.hpp"
#include <cstdio>
#include <algorithm>
#include <cmath>
int main(){
    int pass=0, reject=0, fail=0;
    double max=0;
    constexpr int64_t t=1000000000LL;
    constexpr double s=1e-9;
    auto sample = [](int64_t t, double p, int axis){
        float x=std::sin(p/2), w=std::cos(p/2);
        return PosePacket{POSE_MAGIC,TRACK,t,t,axis==0?x:0.f,axis==1?x:0.f,axis==2?x:0.f,w,2,0};
    };
    for (int64_t dt:{2500000,4190000,6000000,9200000}) for(int axis=0;axis<3;axis++) for(double rate:{-6.,-1.,-.1,0.,.1,1.,6.}){
        PacificPrediction h;
        xrt_space_relation r{};
        for(int i=0;i<52;i++) {
            auto p=sample(t+i*dt, (i*dt)*s*rate,axis);
            h.append(p,true);
            if(!i) continue;
            for(int64_t lead:{1000000,13888889,27777778,40000000,55555556}) {
                auto q=sample(t+i*dt+lead,(i*dt+lead)*s*rate,axis);
                if(!h.predict(p.gyroNs,p.gyroNs+lead,&r)){++fail;continue;}
                auto v=r.pose.orientation;
                double e=2*std::sqrt((v.x-q.x)*(v.x-q.x)+(v.y-q.y)*(v.y-q.y)+(v.z-q.z)*(v.z-q.z)+(v.w-q.w)*(v.w-q.w));
                if(e>1e-4||(r.relation_flags&XRT_SPACE_RELATION_POSITION_TRACKED_BIT)) ++fail;
                else ++pass;
                max=std::max(max,e);
            }
            for(int64_t lead:{-100000,0,55555557,80000000}) {
                if(h.predict(p.gyroNs,p.gyroNs+lead,&r)) ++fail; else ++reject;
            }
            if(h.predict(p.gyroNs+25000001,p.gyroNs+40000000,&r)) ++fail; else ++reject;
        }
        h.append({},false);
        if(h.predict(t+51*dt,t+51*dt+10000000,&r)) ++fail; else ++reject;
    }
    std::printf("pass=%d reject=%d fail=%d maxApprox_rad=%.8f\n",pass,reject,fail,max);
    return fail>0;
}
#include "util/u_logging.h"
#include <cstdarg>
extern "C" enum u_logging_level u_log_get_global_level(void) { return U_LOGGING_WARN; }
extern "C" void u_log(const char*, int, const char*, enum u_logging_level, const char*fmt,...) {
  va_list args;va_start(args,fmt);vfprintf(stderr,fmt,args);va_end(args);
}
