// SPDX-License-Identifier: GPL-3.0-only
// The NDK build of P3 links Dawn's single-library archive, where wgpu* calls reach Dawn
// directly. Dawn's own build routes them through a table instead; fill it before main.
#include <dawn/dawn_proc.h>
#include <dawn/native/DawnNative.h>
namespace {
struct Procs {
    Procs() { dawnProcSetProcs(&dawn::native::GetProcs()); }
} procs;
} // namespace
