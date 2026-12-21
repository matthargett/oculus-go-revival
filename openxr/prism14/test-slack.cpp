// SPDX-License-Identifier: GPL-3.0-only
#include "warp-slack.h"
#include <cassert>
#include <initializer_list>
int main() {
    constexpr int64_t scan=13903800, phase=1357964, t=phase+scan*101;
    auto wake=[](int64_t delay,int64_t age,uint64_t from=8,uint64_t to=9) {
        return warp_slack::target(t,phase,scan,t+delay,t-age,from,to);
    };
    assert(wake(0,8000000)==t+1250000);
    assert(wake(999999,13000000)==t+1250000);
    assert(!wake(-1,9000000));
    assert(!wake(1000000,9000000));
    assert(!wake(0,7999999));
    assert(!wake(0,13000001));
    assert(!wake(0,9000000,0,1));
    assert(!wake(0,9000000,8,8));
    assert(!wake(0,9000000,8,10));
    assert(!wake(0,9000000,9,8));
    for (auto slot : {t-scan,t+scan,t+1}) {
        assert(!warp_slack::target(slot,phase,scan,slot,slot-9000000,8,9));
    }
    assert(!warp_slack::target(t,phase,scan+1,t,t-9000000,8,9));
}
