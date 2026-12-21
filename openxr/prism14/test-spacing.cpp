// SPDX-License-Identifier: GPL-3.0-only
#define PACIFIC_SPLIT_SPACING 1
#define PACIFIC_PUBLISH_GUARD 1
#define PACIFIC_WARP_SPLIT 1
#define PACIFIC_SPLIT_US 9500
#include "pacific-grid.h"
#include <cassert>
int main() {
    using namespace pacific_grid;
    const auto t=app*100+offset;
    const auto last=t-app;
    assert(tailOnly(last,t-21000000,t-4000000,t));
    assert(!tailOnly(last,t-20999999,t-4000000,t));
    assert(!tailOnly(last,t-21000000,t-3999999,t));
    assert(!tailOnly(last,last-1,t-6000000,t));
    assert(!tailOnly(last,t-8000000,t-9000000,t));
    assert(!tailOnly(last,0,t-6000000,t));
    publish(t-6000000);
    assert(producer(t-5999999,last)==t+app);
    markScene(last+2000000);
    assert(producer(t-5999999,last)==t);
    publish(t-2000000);
    assert(producer(t-1999999,last)==t+app);
    markScene(0);
    publish(0);
    assert(producer(t-1999999,last)==t);
}
