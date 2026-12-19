// SPDX-License-Identifier: GPL-2.0-only
#include <cstdio>
#include <cstdlib>
namespace prism { struct Frame { float rot[2][4], eye[2][4]; }; }
#define LOG(...) fprintf(stderr, __VA_ARGS__)
#include "motion.h"

int main(int argc, char **argv) {
    using namespace prism::full;
    if (argc!=3 && argc!=4) return 2;
    int fd=open(argv[1],O_RDONLY|O_DIRECTORY|O_NOFOLLOW);
    if (fd<0) return 2;
    static uint32_t px[2*N];
    for(int eye=0;eye<2;eye++) for(int y=0;y<H;y++) for(int x=0;x<W;x++)
        px[eye*N+y*W+x]=0xff000000u | (y&255)<<16 | (x&255)<<8 | (eye+1);
    bool ok=exchangeMotion(fd,argv[2],0,px,argc==4);
    close(fd);
    return !ok;
}
