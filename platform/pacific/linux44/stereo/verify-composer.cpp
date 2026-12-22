// SPDX-License-Identifier: GPL-2.0-only
// Verify an unscaled clockwise quarter-turn at every pixel of both eyes.
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

static bool load(const char *name, void *header, size_t prefix, std::vector<unsigned char>& data) {
    FILE *fp = std::fopen(name, "rb");
    if (!fp) return false;
    bool ok = std::fread(header, 1, prefix, fp) == prefix &&
              std::fread(data.data(), 1, data.size(), fp) == data.size() &&
              std::fgetc(fp) == EOF && !std::ferror(fp);
    std::fclose(fp);
    return ok;
}
int main(int argc, char **argv) {
    if (argc != 3) return 2;
    constexpr int width=2560, height=1440;
    constexpr char magic[]="P6\n2560 1440\n255\n";
    char header[sizeof(magic)-1];
    std::vector<unsigned char> ref(width*height*3), raw(width*height*4);
    uint32_t meta[4];
    if (!load(argv[1],header,sizeof(header),ref) || std::memcmp(header,magic,sizeof(header)) ||
        !load(argv[2],meta,sizeof(meta),raw) || meta[0]!=height || meta[1]!=width ||
        (meta[2]!=1 && meta[2]!=2)) {
        std::fprintf(stderr,"Expected exact 2560x1440 P6 and 1440x2560 RGBA/RGBX Android 14 raw capture\n");
        return 2;
    }
    uint32_t stereo=0;
    for (int y=0; y<height; y++)
        for (int x=0; x<width/2; x++) {
            auto p=ref.data()+3*(y*width+x);
            stereo+=std::memcmp(p,p+3*width/2,3)!=0;
        }
    std::printf("physical=%ux%u format=%u dataspace=%u stereo=%u\n",meta[0],meta[1],meta[2],meta[3],stereo);
    bool ok=stereo>0;
    for (int eye=0;eye<2;eye++) {
        uint64_t error=0;
        int peak=0, mismatch=0;
        for (int y=0;y<height;y++) for(int x=eye*width/2;x<(eye+1)*width/2;x++) {
            auto p=ref.data()+3*(y*width+x);
            auto q=raw.data()+4*(x*height+(height-1-y));
            mismatch+=std::memcmp(p,q,3)!=0;
            for(int c=0;c<3;c++) {
                int e=std::abs(int(p[c])-int(q[c]));
                error+=e;
                peak=std::max(peak,e);
            }
        }
        std::printf("eye=%d pixels=%d different=%d peak=%d mean=%.7f\n",
                    eye,width*height/2,mismatch,peak,double(error)/(width*height*1.5));
        ok &= mismatch==0;
    }
    return ok ? 0 : 1;
}
