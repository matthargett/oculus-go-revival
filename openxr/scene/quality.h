#pragma once

namespace prism {
// All dimensions are per eye. An explicit bad request fails at startup
// rather than silently recording a run at some other resolution.
struct Quality {
    int width, height, inner, innerHeight;
    float center; // fraction of the source axis sampled at unity density
};

inline int decimal(const char *p, int fallback) {
    if (!*p) return fallback;
    int n = 0;
    for (; *p; ++p) {
        if (*p<'0' || *p>'9' || n>2560) return -1;
        n = n*10 + *p-'0';
    }
    return n;
}

inline bool dimension(int n) { return n>=320 && n<=2560 && n%16==0; }

inline bool quality(Quality &q, const char *w, const char *h, const char *ffr, const char *center) {
    q.width=decimal(w,1024);
    q.height=decimal(h,q.width);
    q.inner=decimal(ffr,q.width<384 ? q.width : 384);
    int percent=decimal(center,10);
    if (q.inner==0) q.inner=q.width;
    if (q.inner==1) q.inner=320;
    if (!dimension(q.width) || !dimension(q.height) || !dimension(q.inner) ||
        q.inner>q.width || percent<0 || percent>80) return false;
    q.innerHeight=(q.height*q.inner+q.width/2)/q.width;
    // Limit the unity region so the periphery retains at least half the
    // source samples. At equal sizes there is no warp or density falloff.
    float radius=(percent*.01f)*q.width/q.inner;
    q.center=q.inner==q.width ? 1.f : (radius>.5f ? .5f : radius);
    return true;
}
} // namespace prism
