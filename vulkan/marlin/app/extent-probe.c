// Compare private queue allocations with the same importer checks as the app.
// No driver load, queue submission, pixel mapping or access to other processes.
#define GO_APP_BUFFER 1
#include "../bridge.c"

int main(void) {
    int failures=0;
    puts("requested,stride,allocated_width,allocated_height,flags,bytes,accepted");
    for (int w=320; w<=2048; w+=16) {
        Desc d={.width=w,.height=w,.layers=1,.format=1,.usage=0x300};
        Buffer *b=NULL;
        if (AHardwareBuffer_allocate(&d,&b)) {
            fprintf(stderr,"%d allocation failed\n",w);
            ++failures;
            continue;
        }
        AHardwareBuffer_describe(b,&d);
        int accepted=go_prepare_marlin(b)==0;
        if (accepted) {
            MarlinLayout m;
            memcpy(&m,AHardwareBuffer_getNativeHandle(b),sizeof m);
            printf("%d,%u,%d,%d,%x,%u,1\n",w,d.stride,m.width,m.height,m.flags,m.size);
        } else {
            printf("%d,%u,,,,,0\n",w,d.stride);
            ++failures;
        }
        AHardwareBuffer_release(b);
    }
    return failures!=0;
}
