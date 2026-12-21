// SPDX-License-Identifier: GPL-3.0-only
#include "warp-split.h"
#include <cassert>
int main() {
    WarpLoan loan{};
    constexpr int64_t t=1000000000;
    assert(!loan.limit(t,0) && !loan.limit(t-loan.ahead-1,t));
    assert(loan.limit(t-loan.ahead,t)==t+3000000);
    assert(loan.limit(t+2999999,t)==t+3000000);
    assert(!loan.limit(t+3000000,t));
    for (int ok=0;ok<2;ok++) {
        assert(loan.available(0) && !loan.available(1) && !loan.available(2));
        loan.offered=true;
        assert(loan.available(2) && !loan.available(1) && !loan.available(3));
        loan.finish(ok);
        assert(!loan.available(2) && loan.posted==bool(ok));
        loan.finish(!ok);
        assert(loan.posted==bool(ok));
    }
}
