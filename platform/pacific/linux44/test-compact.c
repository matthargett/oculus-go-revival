// SPDX-License-Identifier: GPL-2.0-only
#define _GNU_SOURCE
#include <assert.h>
#include <dirent.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static int pulse_write(int fd, const char *key, const char *value) {
    assert(fd == 42 && key && value);
    return 0;
}
#include "sf-pulse.h"

int main(int argc, char **argv) {
    struct sf_pulse_state sf = {.pid = 1393};
    assert(!sf_pulse_toggle(42,-1,&sf,0));
    char source[4096], compact[8192];
    int amount = argc == 2 ? atoi(argv[1]) : 4096;
    if (amount < 1 || amount > 4096)
        return 2;
    size_t n;
    while ((n=fread(source,1,amount,stdin)) != 0) {
        int got=sf_pulse_filter(&sf,source,n,compact,sizeof(compact));
        if (got<0)
            return 3;
        if (fwrite(compact,1,(size_t)got,stdout)!=(size_t)got)
            return 4;
    }
    return sf.used!=0;
}
