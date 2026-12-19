// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include <fcntl.h>
#include <stdio.h>
#include <unistd.h>
#include "verify.h"

namespace prism::full {
// Consumes fd and always closes it, including on write errors.
inline bool writePreview(int fd,const uint32_t *pixels,bool reverse) {
    FILE *out=fdopen(fd,"wb");
    bool ok=out && fprintf(out,"P6\n%d %d\n255\n",2*W,H)>0;
    uint8_t row[6*W];
    for(int j=0;ok && j<H;++j) {
        int y=reverse?H-1-j:j;
        for(int e=0;e<2;++e) for(int x=0;x<W;++x) {
            uint32_t rgba=pixels[N*e+W*y+x];
            int i=3*(W*e+x);
            row[i]=rgba; row[i+1]=rgba>>8; row[i+2]=rgba>>16;
        }
        ok=fwrite(row,1,sizeof(row),out)==sizeof(row);
    }
    if(out) ok=(fclose(out)==0) && ok;
    else close(fd);
    return ok;
}

// Optional host preview. Only create a new file. No data partition is
// mounted or created by this diagnostic.
inline void preview(const char *backend,const uint32_t *pixels,bool reverse) {
    char name[96];
    snprintf(name,sizeof(name),"prism-full-%s.ppm",backend);
    int dir=open("/data/local/tmp",O_DIRECTORY|O_NOFOLLOW|O_RDONLY|O_CLOEXEC);
    if(dir<0) { fprintf(stderr,"PPM skipped: /data/local/tmp unavailable\n"); return; }
    int fd=openat(dir,name,O_CREAT|O_EXCL|O_NOFOLLOW|O_WRONLY|O_CLOEXEC,0600);
    if(fd<0) {
        fprintf(stderr,"PPM skipped: %s exists or directory not writable\n",name);
        close(dir);
        return;
    }
    bool ok=writePreview(fd,pixels,reverse);
    if(!ok) unlinkat(dir,name,0);
    close(dir);
    fprintf(stderr,"PPM %s /data/local/tmp/%s\n",ok?"saved":"write failed",name);
}
} // namespace prism::full
