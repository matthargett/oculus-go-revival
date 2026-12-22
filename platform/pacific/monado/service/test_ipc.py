#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Exercise the added service handlers directly with deterministic clocks."""
from pathlib import Path
import subprocess
import tempfile


def handlers():
    here = Path(__file__).resolve().parent
    added = '\n'.join(line[1:] for line in (here / 'ipc.patch').read_text().splitlines()
                      if line.startswith('+') and not line.startswith('+++'))
    for name in ('predict', 'acquire'):
        start = added.index('xrt_result_t\nipc_handle_pacific_' + name + '(')
        yield added[start:added.index('\n}', start) + 2]


STUBS = r"""
#include <assert.h>
#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
typedef int xrt_result_t;
enum { XRT_SUCCESS = 0, XRT_ERROR_IPC_SESSION_NOT_CREATED = -1,
       XRT_ERROR_INVALID_ARGUMENT = -2, IPC_MAX_CLIENT_SWAPCHAINS = 2 };
struct xrt_swapchain { int acquired, waits, status, acquire_result; };
struct ipc_client_state {
    void *xc;
    struct { bool active; } swapchain_data[2];
    struct xrt_swapchain *xscs[2];
};
static int64_t os_monotonic_get_ns(void) { return 200; }
static int predicted, woke, wake_result;
static int ipc_handle_compositor_predict_frame(volatile struct ipc_client_state *s, int64_t *id,
                                               int64_t *wake, int64_t *display, int64_t *period)
{
    assert(s && id && wake && display && period);
    return predicted;
}
static int ipc_handle_compositor_wait_woke(volatile struct ipc_client_state *s, int64_t id)
{
    assert(s && id == 9);
    woke++;
    return wake_result;
}
static int xrt_swapchain_acquire_image(struct xrt_swapchain *sc, uint32_t *index)
{
    *index = 2;
    sc->acquired++;
    return sc->acquire_result;
}
static int xrt_swapchain_wait_image(struct xrt_swapchain *sc, int64_t timeout, uint32_t idx)
{
    assert(timeout == 0 && idx == 2);
    sc->waits++;
    return sc->status;
}
"""

PRIORITY_STUBS = r"""
#include <errno.h>
#include <string.h>
#define PR_GET_NAME 1
#define PRIO_PROCESS 0
#define ANDROID_LOG_INFO 0
#define __android_log_print(...) ((void)0)
static int nice_value, permission_error, changes, tid = 7;
static const char *thread_name = "OpenXrRenderLoo";
static int gettid(void) { return tid; }
static int getpriority(int a, int b) { assert(!a && !b); return nice_value; }
static int setpriority(int a, int b, int n)
{
    assert(!a && !b);
    changes++;
    if (permission_error) { errno = EPERM; return -1; }
    nice_value = n;
    return 0;
}
static int prctl(int request, char *name)
{
    assert(request == PR_GET_NAME);
    strcpy(name, thread_name);
    return 0;
}
enum { PACIFIC_NICE = 4 };
"""

PRIORITY_TESTS = r"""
static void test_priority(void)
{
    struct pacific_chrome c = {.requested = -8};
    nice_value = -10;
    pacific_ipc_priority(4);
    assert(!changes && nice_value == -10);
    pacific_chrome_priority(&c, true);
    assert(!changes && nice_value == -10);
    pacific_chrome_priority(&c, false);
    nice_value = 0;
    thread_name = "unrelated";
    pacific_chrome_priority(&c, true);
    pacific_chrome_priority(&c, false);
    assert(!changes && !nice_value);
    thread_name = "OpenXrRenderLoo";
    permission_error = 1;
    pacific_chrome_priority(&c, true);
    pacific_chrome_priority(&c, false);
    assert(changes == 1 && !c.tid && !nice_value);
    permission_error = 0;
    pacific_chrome_priority(&c, true);
    pacific_chrome_priority(&c, true);
    assert(changes == 2 && c.tid == tid && nice_value == -8);
    tid++;
    pacific_chrome_priority(&c, false);
    assert(changes == 2 && nice_value == -8);
    tid--;
    pacific_chrome_priority(&c, false);
    assert(changes == 3 && !nice_value && !c.tid);
    c.requested = -10;
    pacific_chrome_priority(&c, true);
    assert(changes == 4 && nice_value == -10);
    pacific_chrome_priority(&c, false);
    assert(changes == 5 && !nice_value && !c.tid);
}
"""


TESTS = r"""
int main(void)
{
    test_priority();
    struct xrt_swapchain sc = {0};
    struct ipc_client_state s = {0};
    uint32_t idx = 0, ready = 1, marked = 1;
    assert(ipc_handle_pacific_acquire(&s, 0, &idx, &ready) == -1 && !ready);
    s.xc = &sc;
    s.xscs[0] = &sc;
    assert(ipc_handle_pacific_acquire(&s, 0, &idx, &ready) == -2);
    s.swapchain_data[0].active = true;
    assert(ipc_handle_pacific_acquire(&s, 2, &idx, &ready) == -2 && !sc.acquired);
    sc.acquire_result = -8;
    assert(ipc_handle_pacific_acquire(&s, 0, &idx, &ready) == -8 && !ready && !sc.waits);
    sc.acquire_result = 0;
    sc.status = 2;
    assert(!ipc_handle_pacific_acquire(&s, 0, &idx, &ready) && !ready && sc.waits == 1);
    sc.status = 0;
    assert(!ipc_handle_pacific_acquire(&s, 0, &idx, &ready) && ready && sc.waits == 2);
    int64_t id = 9, wake = 201, display = 300, period = 10;
    assert(!ipc_handle_pacific_predict(&s, &id, &wake, &display, &period, &marked) && !marked && !woke);
    wake = 200;
    assert(!ipc_handle_pacific_predict(&s, &id, &wake, &display, &period, &marked) && marked && woke == 1);
    wake = 199;
    predicted = -3;
    assert(ipc_handle_pacific_predict(&s, &id, &wake, &display, &period, &marked) == -3 && !marked && woke == 1);
    predicted = 0;
    wake_result = -4;
    assert(ipc_handle_pacific_predict(&s, &id, &wake, &display, &period, &marked) == -4 && !marked && woke == 2);
    return 0;
}
"""

if __name__ == '__main__':
    header = Path(__file__).with_name('pacific_ipc.h').read_text()
    scheduler = header[header.index('static inline void\npacific_ipc_priority'):]
    with tempfile.TemporaryDirectory() as d:
        exe = Path(d) / 'test'
        subprocess.run(['cc', '-std=c11', '-Wall', '-Wextra', '-Werror', '-x', 'c', '-', '-o', exe],
                       input='\n'.join([STUBS, *handlers(), PRIORITY_STUBS, scheduler, PRIORITY_TESTS, TESTS]),
                       text=True, check=True)
        subprocess.run([exe], check=True)
