// Exercise real lifetime code with an instrumented API 25 queue.
#include <assert.h>
#include <stdarg.h>
#define GO_APP_BUFFER 1
#include "../bridge.c"

typedef enum {
    OK, NO_READER, NO_WINDOW, UNKNOWN_WINDOW, CANNOT_CONNECT, BAD_FORMAT,
    BAD_USAGE, NO_BUFFER, HAS_FENCE, UNKNOWN_BUFFER, BAD_STRIDE,
    UNALIGNED_STRIDE, EXCESS_PADDING, WRONG_WIDTH, WRONG_HEIGHT,
    WRONG_USAGE, WRONG_FORMAT, BAD_HANDLE, WRONG_ALLOC_WIDTH,
    WRONG_ALLOC_HEIGHT, SHORT_ALLOC, LARGE_ALLOC
} Failure;
static Failure fail_at;
static int fixture_stride;
static unsigned created,deleted,connected,disconnected,dequeued,cancelled;

struct AImageReader {
    AppWindow surface;
    AppNative buffer;
    GoLayout data;
    int width, height, stride, state;
};

static int perform(ANativeWindow *w, int op, ...) {
    AImageReader *q=(AImageReader*)w;
    va_list args;
    va_start(args,op);
    int value=va_arg(args,int);
    va_end(args);
    switch(op) {
        case CONNECT:
            assert(value==API_EGL && !q->state);
            if (fail_at==CANNOT_CONNECT) return -EINVAL;
            connected++;
            q->state=1;
            break;
        case SET_FORMAT:
            assert(value==RGBA_8888 && q->state==1);
            if (fail_at==BAD_FORMAT) return -EINVAL;
            q->state=2;
            break;
        case USAGE:
            assert(value==0x300 && q->state==2);
            if (fail_at==BAD_USAGE) return -EINVAL;
            q->state=3;
            break;
        case DISCONNECT:
            assert(value==API_EGL && q->state>0 && q->state<4);
            disconnected++;
            q->state=0;
            break;
        default: assert(0);
    }
    return 0;
}

static int pull(ANativeWindow *w, AppNative **out, int *fence) {
    AImageReader *q=(AImageReader*)w;
    assert(q->state==3);
    if (fail_at==NO_BUFFER) return -ENODEV;
    q->state=4;
    int rows=q->height;
    q->data=(GoLayout){
        .header={12,2,17}, .fd=9, .meta=10, .magic=0x676d736d, .flags=0x4100288,
        .size=(uint32_t)(q->stride*rows*4), .width=q->stride, .height=rows, .format=1
    };
    if (fail_at==BAD_HANDLE) q->data.flags^=0x80;
    if (fail_at==WRONG_ALLOC_WIDTH) q->data.width+=32;
    if (fail_at==WRONG_ALLOC_HEIGHT) {
        // An internally consistent allocation can still have the wrong row count.
        q->data.height+=16;
        q->data.size=(uint32_t)(q->stride*q->data.height*4);
    }
    if (fail_at==SHORT_ALLOC) q->data.size-=4;
    if (fail_at==LARGE_ALLOC) q->data.size+=4;
    q->buffer=(AppNative){
        .base={.magic=0x5f626672,.version=sizeof(AppNative)},
        .width=q->width,.height=q->height,.stride=q->stride,
        .format=1,.usage=0x303,.handle=(Handle)&q->data
    };
    if (fail_at==UNKNOWN_BUFFER) q->buffer.base.version++;
    if (fail_at==BAD_STRIDE) q->buffer.stride=1023;
    if (fail_at==UNALIGNED_STRIDE) q->buffer.stride=q->width+16;
    if (fail_at==EXCESS_PADDING) q->buffer.stride=q->width+544;
    if (fail_at==WRONG_WIDTH) q->buffer.width+=16;
    if (fail_at==WRONG_HEIGHT) q->buffer.height-=16;
    if (fail_at==WRONG_USAGE) q->buffer.usage=0x103;
    if (fail_at==WRONG_FORMAT) q->buffer.format=2;
    *out=&q->buffer;
    *fence=fail_at==HAS_FENCE ? 20 : -1;
    dequeued++;
    return 0;
}

static int cancel(ANativeWindow *w, AppNative *n, int fence) {
    AImageReader *q=(AImageReader*)w;
    assert(n==&q->buffer && q->state==4 && fence==(fail_at==HAS_FENCE ? 20 : -1));
    cancelled++;
    q->state=3;
    return 0;
}

int AImageReader_new(int width,int height,int format,int count,AImageReader **out) {
    assert(width>=320 && width<=2560 && width%16==0);
    assert(height>=320 && height<=2560 && height%16==0);
    assert(format==YUV_420_888 && count==1);
    if (fail_at==NO_READER) return -EINVAL;
    AImageReader *q=calloc(1,sizeof(*q));
    assert(q);
    q->width=width;
    q->height=height;
    q->stride=fixture_stride;
    q->surface.base.magic=0x5f776e64;
    q->surface.base.version=sizeof(AppWindow);
    q->surface.perform=perform;
    q->surface.dequeue=pull;
    q->surface.cancel=cancel;
    *out=q;
    created++;
    return 0;
}
int AImageReader_getWindow(AImageReader *q, ANativeWindow **out) {
    if (fail_at==NO_WINDOW) return -EINVAL;
    if (fail_at==UNKNOWN_WINDOW) q->surface.base.magic=0;
    *out=(ANativeWindow*)&q->surface;
    return 0;
}
void AImageReader_delete(AImageReader *q) {
    assert(q && q->state==0);
    free(q);
    deleted++;
}

static void balanced(void) {
    assert(created==deleted && connected==disconnected && dequeued==cancelled);
    assert(!queues && !buffers);
}

static void reject_extent(uint32_t w, uint32_t h) {
    unsigned previous=created;
    Desc desc={.width=w,.height=h,.layers=1,.format=1,.usage=0x300};
    Buffer *b=NULL;
    assert(AHardwareBuffer_allocate(&desc,&b)<0 && !b);
    assert(created==previous);
    balanced();
}

static Buffer *accept_extent(int w, int h, int stride) {
    Desc desc={.width=w,.height=h,.layers=1,.format=1,.usage=0x300}, actual;
    fixture_stride=stride;
    Buffer *b=NULL;
    assert(!AHardwareBuffer_allocate(&desc,&b));
    AHardwareBuffer_describe(b,&actual);
    assert(actual.width==desc.width && actual.height==desc.height &&
           actual.stride==(uint32_t)stride);
    Handle original=AHardwareBuffer_getNativeHandle(b);
    assert(original && !go_prepare_marlin(b));
    const MarlinLayout *layout=(const MarlinLayout*)AHardwareBuffer_getNativeHandle(b);
    assert((Handle)layout!=original && layout->fd==((const GoLayout*)original)->fd);
    assert(layout->requested_width==w && layout->requested_height==h);
    assert(layout->width==stride && layout->height==h);
    assert(layout->size==(uint32_t)(stride*layout->height*4));
    AHardwareBuffer_acquire(b);
    AHardwareBuffer_release(b);
    return b;
}

int main(void) {
    Desc desc={.width=1024,.height=1024,.layers=1,.format=1,.usage=0x300};
    fixture_stride=1280;
    for (fail_at=NO_READER; fail_at<=LARGE_ALLOC; ++fail_at) {
        Buffer *b=NULL;
        if (fail_at>=BAD_HANDLE) {
            assert(!AHardwareBuffer_allocate(&desc,&b));
            Handle original=AHardwareBuffer_getNativeHandle(b);
            assert(go_prepare_marlin(b)==-ENOTSUP);
            assert(AHardwareBuffer_getNativeHandle(b)==original);
            AHardwareBuffer_release(b);
        } else {
            assert(AHardwareBuffer_allocate(&desc,&b)<0 && !b);
        }
        balanced();
    }
    fail_at=OK;
    reject_extent(304,1024);
    reject_extent(1024,304);
    reject_extent(1288,1440);
    reject_extent(1280,1448);
    reject_extent(2576,2048);
    reject_extent(2048,2576);
    // Synthetic layouts exercise the bounds, not observed HAL support.
    static const int cases[][3]={
        {320,320,320}, {1024,1024,1024}, {1024,1024,1280},
        {1280,1440,1536}, {1296,1456,1312}, {1440,1280,1440},
        {1808,1808,1856}, {1824,1824,1856}, {1840,1840,1856},
        {1536,1536,2048}, {2048,2048,2048}, {2560,2560,2560}
    };
    for (size_t i=0;i<sizeof(cases)/sizeof(cases[0]);++i) {
        Buffer *images[6];
        for (int j=0;j<6;++j) {
            images[j]=accept_extent(cases[i][0],cases[i][1],cases[i][2]);
            assert(dequeued-cancelled==(unsigned)j+1);
        }
        for (int j=0;j<6;++j) AHardwareBuffer_release(images[(j*5)%6]);
        balanced();
    }
    puts("App queue extent, layout, error unwinding and six-image lifetime passed.");
}
