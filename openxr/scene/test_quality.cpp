// Host checks use the exact parser used by the Android activity.
#include "quality.h"
#include <cassert>
#include <cmath>

int main() {
    using namespace prism;
    Quality q{};
    assert(quality(q,"","","",""));
    assert(q.width==1024 && q.height==1024 && q.inner==384 && q.innerHeight==384);
    assert(std::abs(q.center*q.inner/q.width-.1f)<1.e-6f);
    assert(quality(q,"320","","","") && q.inner==320 && q.center==1.f);
    assert(quality(q,"1280","1440","320","16"));
    assert(q.inner==320 && q.innerHeight==360 && q.center==.5f);
    assert(quality(q,"1280","1440","0","0"));
    assert(q.inner==1280 && q.innerHeight==1440 && q.center==1.f);
    assert(quality(q,"1536","","1536",""));
    assert(q.width==1536 && q.inner==1536 && q.innerHeight==1536 && q.center==1.f);
    assert(quality(q,"2560","","1","0") && q.inner==320 && q.center==0.f);
    assert(quality(q,"1024","","640","20"));
    assert(std::abs(q.center*q.inner/q.width-.2f)<1.e-6f);
    assert(!quality(q,"1000","","",""));
    assert(!quality(q,"-1","","",""));
    assert(!quality(q,"1280","4096","",""));
    assert(!quality(q,"","","999999999999999",""));
    assert(!quality(q,"","","320x320",""));
    assert(!quality(q,"640","","1280",""));
    assert(!quality(q,"","","","81"));
    assert(!quality(q,"","",""," 5"));
}
