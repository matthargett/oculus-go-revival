// SPDX-License-Identifier: GPL-2.0-only
// Test only the control flow in the diagnostic's syscall wrapper.
#define _GNU_SOURCE
#include <assert.h>
#include <errno.h>
#include <setjmp.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/syscall.h>
#include <unistd.h>

#ifndef __NR_getrandom
#define __NR_getrandom 278
#endif
static enum { BYTES, UNIFORM, ZERO, FAILED } mode;
static jmp_buf escape;
static unsigned calls;

static long mock_random(int nr, void *dst, size_t len, unsigned flags)
{
    assert(nr == __NR_getrandom && !flags && len && len <= 256);
    ++calls;
    if (mode == ZERO) return 0;
    if (mode == FAILED) {
        errno = EIO;
        return -1;
    }
    if (mode == UNIFORM) {
        // For bound 10 the first six values would bias the remainder.
        assert(len == 4 && calls <= 2);
        uint32_t x = calls == 1 ? 5 : 16;
        memcpy(dst, &x, sizeof(x));
        return 4;
    }
    if (calls == 1) {
        errno = EINTR;
        return -1;
    }
    if (calls == 2) len = 3;
    memset(dst, (unsigned char)calls, len);
    return (long)len;
}

#define syscall mock_random
#define _exit(code) longjmp(escape, (code))
#include "lab-random.c"

int main(void)
{
    unsigned char bytes[516] = {0};
    __wrap_arc4random_buf(bytes, 0);
    assert(!calls);
    __wrap_arc4random_buf(bytes, sizeof(bytes));
    assert(calls == 5);
    for (size_t i = 0; i < sizeof(bytes); i++)
        assert(bytes[i] == (i < 3 ? 2 : i < 259 ? 3 : i < 515 ? 4 : 5));

    mode = UNIFORM;
    calls = 0;
    assert(!__wrap_arc4random_uniform(0) && !__wrap_arc4random_uniform(1));
    assert(!calls && __wrap_arc4random_uniform(10) == 6 && calls == 2);

    for (mode = ZERO; mode <= FAILED; ++mode) {
        int code = setjmp(escape);
        if (!code) (void)__wrap_arc4random();
        assert(code == 125);
    }
    puts("Lab random wrapper retries, short reads, bounds and error exits passed");
}
