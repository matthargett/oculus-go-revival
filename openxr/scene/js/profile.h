// SPDX-License-Identifier: GPL-3.0-only
// Profile collection for the instrumented build. An Android app is usually killed, not exited,
// so the compiler runtime's exit hook never runs: write the counters ourselves, every 30 s of
// frames and at shutdown, to the app's own files directory.
//   adb shell run-as PACKAGE cat files/prism.profraw > prism.profraw    (debuggable builds), or
//   adb shell su 0 cat /data/data/PACKAGE/files/prism.profraw > prism.profraw
#pragma once
#ifdef PRISM_PROFILE
#include <stdio.h>
extern "C" void __llvm_profile_set_filename(const char*);
extern "C" int __llvm_profile_write_file(void);
namespace prism::profile {
inline void write() {
    static char path[256];
    if (!*path) {
        char package[128]{};
        if (FILE* f = fopen("/proc/self/cmdline", "r")) { fread(package, 1, sizeof package - 1, f); fclose(f); }
        snprintf(path, sizeof path, "/data/data/%s/files/prism.profraw", package);
        __llvm_profile_set_filename(path);
    }
    const int rc = __llvm_profile_write_file();
    __android_log_print(ANDROID_LOG_INFO, "Prism", "PrismProfile wrote=%d path=%s", rc == 0, path);
}
inline void tick(unsigned frames) { if (frames && frames % 1080 == 0) write(); }
} // namespace prism::profile
#else
namespace prism::profile {
inline void write() {}
inline void tick(unsigned) {}
} // namespace prism::profile
#endif
