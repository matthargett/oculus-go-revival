// SPDX-License-Identifier: GPL-2.0-only
// RAM-only Vulkan smoke test. No Android surface, binder, VrApi, or AHB import.
#define VK_NO_PROTOTYPES 1
#include <vulkan/vulkan.h>
#include <dlfcn.h>
#include <stdint.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <time.h>
#include "hal.h"

void trace(const char *fmt, ...) __attribute__((format(printf,1,2)));
void trace(const char *fmt, ...) {
    char line[384] = "<4>pacific-vk: ";
    const int prefix = sizeof("<4>pacific-vk: ")-1;
    va_list args;
    va_start(args, fmt);
    int n = vsnprintf(line+prefix, sizeof(line)-prefix, fmt, args);
    va_end(args);
    if (n > 0 && n < (int)sizeof(line)-prefix)
        (void)write(STDERR_FILENO, line, (size_t)(prefix+n));
}

#define REQUIRE(test, msg) do { if (!(test)) { trace("failure: %s\n", msg); return 1; } } while (0)
#define CHECK(expr) do { VkResult status_ = (expr); if (status_ != VK_SUCCESS) { \
    trace("failure: %s = %d\n", #expr, status_); return 1; } } while (0)
#ifdef PRISM_OFFSCREEN
extern int prism_run(Driver *);
#else
#define LOAD(fn) PFN_##fn fn = (PFN_##fn)get(instance, #fn); REQUIRE(fn, "Missing " #fn)

// Reuse the same stereo shaders, multiview pass and full image verification as
// Android. This worker accepts no layer paths. Time out after a single fenced draw.
static void *load(const char *dir, const char *name) { (void)dir; (void)name; return NULL; }
#define GO_VK_ONE_SUBMISSION 1
#define printf(...) trace(__VA_ARGS__)
#define fprintf(stream, ...) trace(__VA_ARGS__)
#include "chain.h"
#include "draw.h"
#undef fprintf
#undef printf
#endif

int main(int argc, char **argv) {
#ifdef PRISM_OFFSCREEN
    (void)argv;
    REQUIRE(argc==1, "usage: prism");
#else
    (void)print_times;
    REQUIRE(argc == 1 || (argc == 2 && !strcmp(argv[1], "pair")), "usage: vk-smoke [pair]");
#endif
    REQUIRE(getuid() == 2000 && geteuid() == 2000, "requires unprivileged shell uid 2000");
    trace("start arm64\n");
    void *hal = dlopen("libmarlin.so", RTLD_NOW|RTLD_LOCAL);
    if (!hal) { trace("HAL load failure: %.310s\n", dlerror()); return 1; }
    const Module *mod = dlsym(hal, "HMI");
    REQUIRE(mod && mod->tag == 0x48574d54 && mod->id && !strcmp(mod->id, "vulkan")
            && mod->methods && mod->methods->open, "invalid module");
    Device *dev = NULL;
    trace("opening vk0\n");
    REQUIRE(!mod->methods->open(mod, "vk0", &dev) && dev && dev->tag == 0x48574454, "vk0");
    Driver *drv = (Driver *)dev;
    REQUIRE(drv->get && drv->create, "dispatch");
    PFN_vkEnumerateInstanceVersion version = (PFN_vkEnumerateInstanceVersion)
        drv->get(VK_NULL_HANDLE, "vkEnumerateInstanceVersion");
    uint32_t api = 0;
    REQUIRE(version, "missing Vulkan 1.1 instance version");
    CHECK(version(&api));
    trace("api=%u.%u.%u\n", VK_VERSION_MAJOR(api), VK_VERSION_MINOR(api), VK_VERSION_PATCH(api));
    REQUIRE(api == VK_MAKE_VERSION(1,1,87), "unexpected Pixel API level");
#ifdef PRISM_OFFSCREEN
    return prism_run(drv);
#else
    int rc = draw_stereo(drv, argc == 1 ? "draw" : "pair", NULL);
    trace("stereo draw and readback %s\n", rc ? "FAIL" : "OK");
    return rc;
#endif
}
