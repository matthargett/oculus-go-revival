// SPDX-License-Identifier: BSD-3-Clause
// Host-only test for the privately staged and hash-verified Everest file.
#include "original-stream.cpp"
extern "C" {
#include <libavutil/md5.h>
}
#include <cassert>

int main(int argc,char **argv){
    // AVCC length sizes, concatenation, truncation, zero, reference slice,
    // IDR, SEI, forbidden_zero_bit, and unknown input.
    const uint8_t plain[]={2,1,9,2,1,7};
    const uint8_t wide[]={0,2,1,9};
    uint8_t other[]={0,0,0,2,1,5};
    assert(disposable(plain,sizeof(plain),1));
    assert(disposable(wide,sizeof(wide),2));
    assert(disposable(other,sizeof(other),4));
    assert(!disposable(plain,sizeof(plain)-1,1));
    assert(!disposable(plain,sizeof(plain),3));
    assert(!disposable(nullptr,0,4));
    other[3]=0;
    assert(!disposable(other,sizeof(other),4));
    other[3]=2;
    for(uint8_t header:{0x21,0x41,0x65,0x06,0x67,0x81}){
        other[4]=header;
        assert(!disposable(other,sizeof(other),4));
    }
    if(argc==1)return 0;
    if(argc!=2||(strcmp(argv[1],"baseline")&&strcmp(argv[1],"filtered")))return 2;
    bool filtered=!strcmp(argv[1],"filtered");
    Track t;
    if(!t.open(false,true,4,true,filtered))return 1;
    AVMD5 *digest=av_md5_alloc();
    if(!digest)return 1;
    int frames=0;
    int64_t start=now();
    for(;;){
        if(!t.next(30100000))return 1;
        if(t.pts==done)break;
        if(t.frame->width!=4300||t.frame->height!=4300||t.frame->format!=AV_PIX_FMT_YUV420P)return 1;
        // Compare the exact visible planar pixels, excluding stride padding.
        av_md5_init(digest);
        for(int i=0;i<3;++i){
            int side=i?2150:4300;
            for(int y=0;y<side;++y)
                av_md5_update(digest,t.frame->data[i]+y*t.frame->linesize[i],side);
        }
        uint8_t bytes[16];
        av_md5_final(digest,bytes);
        printf("%lld ",static_cast<long long>(t.pts));
        for(int i=0;i<16;i++)printf("%02x",bytes[i]);
        printf("\n");
        ++frames;
    }
    av_free(digest);
    fprintf(stderr,"frames=%d skipped=%d elapsed_ms=%lld\n",frames,t.dropped,
            static_cast<long long>((now()-start)/1000));
    return frames==453&&t.dropped==(filtered?447:0)?0:1;
}
