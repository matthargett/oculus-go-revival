// SPDX-License-Identifier: GPL-2.0-only
// Only for the static RAM lab binary. This 4.4 tree supports getrandom
// but lacks MADV_WIPEONFORK, which NDK r30's arc4random cache requires.
// Draw directly from the kernel, so no userspace random state crosses fork.
#include <errno.h>
#include <stdint.h>
#include <sys/syscall.h>
#include <unistd.h>

void __wrap_arc4random_buf(void *dst, size_t length)
{
    unsigned char *p = dst;
    while (length) {
        size_t count = length > 256 ? 256 : length;
        long n = syscall(__NR_getrandom, p, count, 0);
        if (n < 0 && errno == EINTR)
            continue;
        if (n <= 0 || (size_t)n > count)
            _exit(125);
        p += n;
        length -= n;
    }
}

uint32_t __wrap_arc4random(void)
{
    uint32_t result;
    __wrap_arc4random_buf(&result, sizeof(result));
    return result;
}

uint32_t __wrap_arc4random_uniform(uint32_t limit)
{
    if (limit < 2)
        return 0;
    // Reject the incomplete residue classes before taking the remainder.
    uint32_t min = (0u - limit) % limit;
    uint32_t value;
    do {
        value = __wrap_arc4random();
    } while (value < min);
    return value % limit;
}
