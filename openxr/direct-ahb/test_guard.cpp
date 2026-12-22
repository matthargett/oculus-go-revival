// SPDX-License-Identifier: GPL-3.0-only
#include "guard.h"
#include <assert.h>
#include <errno.h>
#include <initializer_list>

int main(){
    constexpr int64_t time=999500000, period=13903800;
    for(auto lead:{-1,0,5999999,6000000,7000000,8100000,8100001,20000000}){
        const auto when=SubmitGuard::target(time,time+lead,period);
        if(lead<6000000 || lead>8100000)assert(when==0);
        else assert(when==time+lead-5800000 && when-time<=2300000);
    }
    assert(!SubmitGuard::target(time,time+7000000,16666667));
    assert(!SubmitGuard::target(time,time+7000000,0));
    assert(!SubmitGuard::target(0,7000000,period));
    SubmitGuard guard{};
    int64_t cursor=time;
    auto clock=[&](){return cursor;};
    int sleeps=0;
    auto interrupted=[&](const timespec *ts){
        assert(ts->tv_sec==1 && ts->tv_nsec==700000);
        ++sleeps;
        cursor+=125000;
        return EINTR;
    };
    guard.defer(clock,interrupted);
    assert(!guard.considered && !sleeps);
    guard.period=period;
    guard.display=time+7000000;
    guard.defer(clock,interrupted);
    assert(guard.display==time+7000000 && guard.resume==time+1200000);
    assert(guard.before==time && guard.after==cursor && guard.errors==1);
    guard.display=0;
    guard.defer(clock,interrupted);
    assert(!guard.resume && guard.considered==1 && guard.deferred==1 && sleeps==1);
    guard.display=time+20000000;
    guard.defer(clock,interrupted);
    assert(!guard.resume && guard.considered==2 && guard.deferred==1 && sleeps==1);
}
