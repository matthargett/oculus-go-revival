// SPDX-License-Identifier: GPL-2.0-only
#include <android/hardware_buffer.h>
#include <stdio.h>
#include <unistd.h>
#include <stdint.h>
#define TRY(f) do{int rc=(f);if(rc){fprintf(stderr,"AHB error line %d rc=%d\n",__LINE__,rc);goto done;}}while(0)
int main(void) {
    if(getuid()!=2000)return 2;
    setbuf(stdout,NULL);
    AHardwareBuffer_Desc desc={.width=1280,.height=1440,.layers=1,.format=AHARDWAREBUFFER_FORMAT_R8G8B8A8_UNORM,
        .usage=AHARDWAREBUFFER_USAGE_CPU_READ_OFTEN|AHARDWAREBUFFER_USAGE_CPU_WRITE_OFTEN|
        AHARDWAREBUFFER_USAGE_GPU_COLOR_OUTPUT|AHARDWAREBUFFER_USAGE_GPU_SAMPLED_IMAGE};
    AHardwareBuffer* eye[2]={0};
    int ret=1;
    for(int i=0;i<2;i++) TRY(AHardwareBuffer_allocate(&desc,eye+i));
    for(int readback=0;readback<2;readback++) for(uint32_t i=0;i<2;i++) {
        AHardwareBuffer_Desc actual;
        AHardwareBuffer_describe(eye[i],&actual);
        printf("AHB eye=%u readback=%d size=%ux%u layers=%u stride=%u format=%u usage=%llx\n",i,readback,actual.width,actual.height,actual.layers,actual.stride,actual.format,(unsigned long long)actual.usage);
        if(actual.width!=desc.width || actual.height!=desc.height || actual.layers!=1 || actual.format!=desc.format || actual.stride<desc.width)goto done;
        void *p=NULL;
        TRY(AHardwareBuffer_lock(eye[i],readback?AHARDWAREBUFFER_USAGE_CPU_READ_OFTEN:AHARDWAREBUFFER_USAGE_CPU_WRITE_OFTEN,-1,NULL,&p));
        unsigned bad=0;
        for(uint32_t y=0;y<desc.height;y++)for(uint32_t x=0;x<desc.width;x++) {
            uint32_t* pixel=(uint32_t*)p+y*actual.stride+x;
            uint32_t color=0xff000000u|(i<<23)|(y<<11)|x;
            if(readback)bad+=*pixel!=color;
            else *pixel=color;
        }
        TRY(AHardwareBuffer_unlock(eye[i],NULL));
        if(bad)goto done;
    }
    puts("PASS AHardwareBuffer two independent RGBA8 eyes 1280x1440 readback");
    ret=0;
done:
    for(int i=0;i<2;i++)if(eye[i])AHardwareBuffer_release(eye[i]);
    return ret;
}
