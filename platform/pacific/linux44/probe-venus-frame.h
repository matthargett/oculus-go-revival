// SPDX-License-Identifier: GPL-2.0-only
// Opt-in Pacific MSM VIDC test. Include after probe-venus.h. The pinned
// kernel's USERPTR ABI imports an ION fd in reserved[0], offset in [1].
#pragma once
#include <sys/mman.h>
#include "msm_ion.h"
#ifdef PACIFIC_VP9_PROBE
#include "venus-vp9.h"
#elif defined(PACIFIC_AVC_PROBE)
// The fixture reader restricts all decoded widths to multiples of 128.
// A 4300 x 4300 request is strictly for format negotiation.
#define VF_WIDTH avc.width
#define VF_HEIGHT avc.height
#define VF_Y_ROWS ((VF_HEIGHT+31u)&~31u)
#define VF_MAPPED (VF_WIDTH*VF_Y_ROWS*3u/2u)
#define VF_LIMIT (160u*1024u*1024u)
#else
#include "venus-fixtures.h"
#endif

enum {
#ifndef PACIFIC_AVC_PROBE
    VF_WIDTH = 1920, VF_HEIGHT = 1080,
    VF_Y_ROWS = (VF_HEIGHT+31)&~31,
    VF_MAPPED = VF_WIDTH*VF_Y_ROWS*3/2,
    VF_LIMIT = 80*1024*1024,
#endif
    VF_MAX = 32, VF_PTS_US = 234567,
    VF_INPUT = V4L2_BUF_TYPE_VIDEO_OUTPUT_MPLANE,
    VF_CAPTURE = V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE,
    // Pacific include/uapi/linux/{v4l2-controls,videodev2}.h
    VF_CONTINUE = 0x00992005, VF_EOS = 0x02000000,
    VF_INVALID = 0x09c00000 | V4L2_BUF_FLAG_ERROR,
    VF_EVENT = V4L2_EVENT_PRIVATE_START + 0x1000,
    VF_FLUSH_DONE = VF_EVENT + 1,
};

struct vf_plane {
    int fd;
    unsigned size;
    unsigned char *map;
};
struct vf_port {
    unsigned type, count, planes, size[2], stride;
    struct vf_plane slots[VF_MAX][2];
    int running;
};

static int vf_open_ion(void)
{
    unsigned maj,min;
    FILE *f=fopen("/sys/class/misc/ion/dev","r");
    if (!f) return -errno;
    int ok=fscanf(f,"%u:%u",&maj,&min);
    fclose(f);
    if (ok!=2 || maj!=10 || min>255) return -ENODEV;
    dev_t dev=makedev(maj,min);
#if defined(PACIFIC_VP9_PROBE) || defined(PACIFIC_AVC_PROBE)
    const char *path="/dev/ion";
#else
    const char *path="/dev/pacific-ion";
    if (mknod(path,S_IFCHR|0600,dev) && errno!=EEXIST) return -errno;
#endif
    struct stat st;
    if (lstat(path,&st) || !S_ISCHR(st.st_mode) || st.st_rdev!=dev) return -ENODEV;
    int fd=open(path,O_RDWR|O_NOFOLLOW|O_CLOEXEC);
    return fd<0 ? -errno : fd;
}

// Retain the uncached DMA-BUF and its actual mapping until video close.
// Never pass a virtual address alone. Use individual fds at offset zero.
static int vf_alloc(int ion, struct vf_plane *p, unsigned size, unsigned *budget)
{
    if (!size || size>VF_LIMIT) return -EINVAL;
    size=(size+4095u)&~4095u;
    if (size>*budget) return -E2BIG;
    struct ion_allocation_data a={.len=size,.align=4096,.heap_id_mask=1u<<ION_SYSTEM_HEAP_ID};
    if (ioctl(ion,ION_IOC_ALLOC,&a)) return -errno;
    struct ion_fd_data fd={.handle=a.handle,.fd=-1};
    struct ion_handle_data h={.handle=a.handle};
    int rc=ioctl(ion,ION_IOC_SHARE,&fd) ? -errno : 0;
    if (ioctl(ion,ION_IOC_FREE,&h) && !rc) rc=-errno;
    if (rc) {
        if (fd.fd>=0) close(fd.fd);
        return rc;
    }
    void *map=mmap(NULL,size,PROT_READ|PROT_WRITE,MAP_SHARED,fd.fd,0);
    if (map==MAP_FAILED) { rc=-errno; close(fd.fd); return rc; }
    *budget-=size;
    *p=(struct vf_plane){.fd=fd.fd,.size=size,.map=map};
    return 0;
}

static int vf_config(int fd, struct vf_port *q, uint32_t pix)
{
    struct v4l2_format f={.type=q->type};
    struct v4l2_pix_format_mplane *m=&f.fmt.pix_mp;
    m->width=VF_WIDTH; m->height=VF_HEIGHT;
    m->pixelformat=pix; m->field=V4L2_FIELD_NONE;
    m->num_planes=q->type==VF_INPUT ? 1 : 2;
    if (ioctl(fd,VIDIOC_S_FMT,&f)) {
        int rc=-errno;
        report("venus S_FMT type=%u %.4s %ux%u rc=%d",q->type,(const char *)&pix,VF_WIDTH,VF_HEIGHT,rc);
        return rc;
    }
    memset(&f,0,sizeof(f)); f.type=q->type;
    if (ioctl(fd,VIDIOC_G_FMT,&f)) {
        int rc=-errno;
        report("venus G_FMT type=%u rc=%d",q->type,rc);
        return rc;
    }
    if (m->width!=VF_WIDTH || m->height!=VF_HEIGHT)
        report("venus adjusted dimensions %ux%u to %ux%u",VF_WIDTH,VF_HEIGHT,m->width,m->height);
    if (m->pixelformat!=pix || m->width!=VF_WIDTH || m->height!=VF_HEIGHT ||
        !m->num_planes || m->num_planes>(q->type==VF_INPUT ? 1 : 2)) return -EPROTO;
    q->planes=m->num_planes;
    for (unsigned i=0;i<q->planes;i++) q->size[i]=m->plane_fmt[i].sizeimage;
    q->stride=m->plane_fmt[0].bytesperline;
    report("venus frame %.4s %ux%u stride=%u planes=%u sizes=%u,%u",
           (const char *)&pix,m->width,m->height,q->stride,q->planes,q->size[0],q->size[1]);
    // Decoded fixtures have 128-byte aligned widths. The pinned driver
    // stores its 32-line aligned luma scanline count in reserved[0].
    if (q->type==VF_CAPTURE) {
        unsigned rows=m->plane_fmt[0].reserved[0];
        report("venus frame NV12 rows=%u expected=%u",rows,VF_Y_ROWS);
        if (q->stride!=VF_WIDTH || (rows && rows!=VF_Y_ROWS) ||
            q->size[0]<VF_MAPPED) return -EPROTO;
    }
    return 0;
}

static void vf_buffer(struct vf_port *q, unsigned index, struct v4l2_buffer *b,
                      struct v4l2_plane planes[2])
{
    memset(planes,0,2*sizeof(*planes));
    *b=(struct v4l2_buffer){.type=q->type,.index=index,.length=q->planes,
                            .memory=V4L2_MEMORY_USERPTR,.m.planes=planes};
    for (unsigned i=0;i<q->planes;i++) {
        struct vf_plane *p=&q->slots[index][i];
        planes[i].length=p->size;
        planes[i].m.userptr=(uintptr_t)p->map;
        planes[i].reserved[0]=p->fd;
    }
}

static int vf_prepare(int fd, int ion, struct vf_port *q, unsigned *budget)
{
    struct v4l2_requestbuffers r={.type=q->type,.memory=V4L2_MEMORY_USERPTR,.count=4};
    if (ioctl(fd,VIDIOC_REQBUFS,&r)) return -errno;
    if (!r.count || r.count>VF_MAX) return -EOVERFLOW;
    // Only one compressed access unit is submitted.
    q->count=q->type==VF_INPUT ? 1 : r.count;
    report("venus frame port=%u requested=4 granted=%u using=%u",q->type,r.count,q->count);
    for (unsigned i=0;i<q->count;i++) {
        for (unsigned j=0;j<q->planes;j++) {
            int rc=vf_alloc(ion,&q->slots[i][j],q->size[j],budget);
            if (rc) return rc;
        }
        struct v4l2_buffer b;
        struct v4l2_plane p[2];
        vf_buffer(q,i,&b,p);
        // Static capture registers buffers here. In dynamic mode this is a no-op.
        if (ioctl(fd,VIDIOC_PREPARE_BUF,&b)) return -errno;
    }
    return 0;
}

static int vf_submit(int fd, struct vf_port *q, const unsigned char *src, unsigned bytes)
{
    for (unsigned i=0;i<q->count;i++) {
        struct v4l2_buffer b;
        struct v4l2_plane p[2];
        vf_buffer(q,i,&b,p);
        if (src) {
            if (!bytes || bytes>q->size[0]) return -EINVAL;
            memcpy(q->slots[i][0].map,src,bytes);
            b.timestamp.tv_sec=1; b.timestamp.tv_usec=VF_PTS_US;
            b.flags=VF_EOS; p[0].bytesused=bytes;
        }
        if (ioctl(fd,VIDIOC_QBUF,&b)) return -errno;
    }
    return 0;
}

static int vf_check(const struct vf_plane *slot, const struct v4l2_buffer *b, uint64_t ref)
{
    const struct v4l2_plane *p=b->m.planes;
    const unsigned n=VF_WIDTH*VF_HEIGHT*3/2;
    if ((b->flags&VF_INVALID) || p->reserved[0]!=(unsigned)slot->fd ||
        p->reserved[1] || p->data_offset || p->bytesused<n ||
        slot->size<VF_MAPPED || p->bytesused>slot->size ||
        p->m.userptr!=(uintptr_t)slot->map)
        return -EPROTO;
    uint64_t hash=UINT64_C(14695981039346656037);
    // Hash visible Y and UV lines only. Skip both padding regions.
    // Copy full rows from the
    // uncached DMA mapping before hashing individual bytes.
    for (unsigned y=0;y<VF_HEIGHT*3/2;y++) {
        unsigned row=y<VF_HEIGHT ? y : VF_Y_ROWS+y-VF_HEIGHT;
        unsigned char line[VF_WIDTH];
        memcpy(line,slot->map+row*VF_WIDTH,sizeof(line));
        for (unsigned x=0;x<VF_WIDTH;x++)
            hash=(hash^line[x])*UINT64_C(1099511628211);
    }
    report("venus frame NV12 visible=%u fnv64=%016llx expected=%016llx",
            n,(unsigned long long)hash,(unsigned long long)ref);
    if (hash!=ref) return -EBADMSG;
    return b->timestamp.tv_sec==1 && b->timestamp.tv_usec==VF_PTS_US ? 0 : -ERANGE;
}

static int vf_wait(int fd, struct vf_port q[2], uint64_t ref)
{
    // 4.4 v4l2-event.c returns ENOENT for an empty nonblocking
    // DQEVENT. DQBUF still uses EAGAIN.
    int input=0,output=0;
    for (unsigned step=0;step<400;step++) {
        struct v4l2_event event={0};
        if (!ioctl(fd,VIDIOC_DQEVENT,&event)) {
            report("venus frame event=%x",event.type);
            if (event.type!=VF_EVENT+2) return -EIO;
        } else if (errno!=EAGAIN && errno!=ENOENT) return -errno;
        for (unsigned i=0;i<2;i++) {
            if (i ? output : input) continue;
            struct v4l2_plane p[2]={0};
            struct v4l2_buffer b={.type=q[i].type,.memory=V4L2_MEMORY_USERPTR,
                                  .length=q[i].planes,.m.planes=p};
            if (ioctl(fd,VIDIOC_DQBUF,&b)) {
                if (errno==EAGAIN) continue;
                return -errno;
            }
            report("venus frame dq port=%u slot=%u flags=%08x bytes=%u pts=%lld.%06ld",
                   b.type,b.index,b.flags,p[0].bytesused,(long long)b.timestamp.tv_sec,
                   (long)b.timestamp.tv_usec);
            if (b.index>=q[i].count || b.length!=q[i].planes || b.type!=q[i].type ||
                (b.flags&VF_INVALID)) return -EPROTO;
            if (i) {
                int rc=vf_check(&q[i].slots[b.index][0],&b,ref);
                if (rc) return rc;
                output=1;
            } else input=1;
        }
        if (input && output) return 0;
        usleep(10000);
    }
    return -ETIMEDOUT;
}

static int vf_flush(int fd)
{
    // Pacific V4L2_DEC_QCOM_CMD_FLUSH, both queues. Wait for firmware
    // completion before STREAMOFF and closing the decoder.
    struct v4l2_decoder_cmd cmd={.cmd=4,.flags=3};
    if (ioctl(fd,VIDIOC_DECODER_CMD,&cmd)) return -errno;
    for (unsigned i=0;i<150;i++) {
        struct v4l2_event e={0};
        if (!ioctl(fd,VIDIOC_DQEVENT,&e)) {
            if (e.type==VF_FLUSH_DONE) return 0;
        } else if (errno!=EAGAIN && errno!=ENOENT) return -errno;
        usleep(10000);
    }
    return -ETIMEDOUT;
}

static int vf_decode(int fd, int ion, struct vf_port q[2], uint32_t codec)
{
    struct v4l2_capability c={0};
    if (ioctl(fd,VIDIOC_QUERYCAP,&c)) return -errno;
    if (strncmp((const char *)c.driver,"msm_vidc_driver",sizeof(c.driver)) ||
        strncmp((const char *)c.card,"msm_vdec_8974",sizeof(c.card))) return -ENODEV;
    const unsigned events[]={VF_FLUSH_DONE,VF_EVENT+2,VF_EVENT+3,VF_EVENT+5};
    for (unsigned i=0;i<sizeof(events)/sizeof(events[0]);i++) {
        struct v4l2_event_subscription s={.type=events[i]};
        if (ioctl(fd,VIDIOC_SUBSCRIBE_EVENT,&s)) return -errno;
    }
    int rc=vf_config(fd,&q[0],codec);
#ifdef PACIFIC_AVC_PROBE
    struct v4l2_frmsizeenum dims={.pixel_format=codec};
    if (!ioctl(fd,VIDIOC_ENUM_FRAMESIZES,&dims) && dims.type==V4L2_FRMSIZE_TYPE_STEPWISE) {
        report("venus AVC axes=%ux%u..%ux%u step=%ux%u",dims.stepwise.min_width,
            dims.stepwise.min_height,dims.stepwise.max_width,dims.stepwise.max_height,
            dims.stepwise.step_width,dims.stepwise.step_height);
        if (!rc && (VF_WIDTH>dims.stepwise.max_width || VF_HEIGHT>dims.stepwise.max_height)) {
            report("venus dimensions outside firmware axes, skipping buffers");
            return -ERANGE;
        }
    }
    // Do not allocate or queue Everest even if limits were not reported.
    if (!rc && VF_WIDTH==4300) {
        report("venus dimension probe only, no buffers");
        return -E2BIG;
    }
#endif
    if (rc) return rc;
    // Permit a sufficient initial sequence header to continue immediately.
    struct v4l2_control ctrl={.id=VF_CONTINUE,.value=1};
    if (ioctl(fd,VIDIOC_S_CTRL,&ctrl)) return -errno;
    rc=vf_config(fd,&q[1],V4L2_PIX_FMT_NV12);
    if (rc) return rc;
    unsigned budget=VF_LIMIT;
    for (unsigned i=0;i<2;i++) {
        rc=vf_prepare(fd,ion,&q[i],&budget);
        if (rc) return rc;
    }
    report("venus frame allocated=%u",VF_LIMIT-budget);
    for (unsigned i=0;i<2;i++) {
        if (ioctl(fd,VIDIOC_STREAMON,&q[i].type)) return -errno;
        q[i].running=1;
    }
    report("venus frame streaming");
    rc=vf_submit(fd,&q[1],NULL,0);
    if (rc) return rc;
#ifdef PACIFIC_AVC_PROBE
    rc=vf_submit(fd,&q[0],avc_frame,avc.bytes);
    if (rc) return rc;
    report("venus frame queued AVC %u bytes",avc.bytes);
    return vf_wait(fd,q,avc.checksum);
#elif defined(PACIFIC_VP9_PROBE)
    rc=vf_submit(fd,&q[0],vf_vp9,sizeof(vf_vp9));
    if (rc) return rc;
    report("venus frame queued VP90 %zu bytes",sizeof(vf_vp9));
    return vf_wait(fd,q,VF_VP9_HASH);
#else
    int hevc=codec==V4L2_PIX_FMT_HEVC;
    rc=vf_submit(fd,&q[0],hevc ? vf_hevc : vf_h264,
                 hevc ? sizeof(vf_hevc) : sizeof(vf_h264));
    if (rc) return rc;
    report("venus frame queued");
    return vf_wait(fd,q,hevc ? VF_HEVC_HASH : VF_H264_HASH);
#endif
}

static void probe_venus_frame(void)
{
    int rc=venus_device();
    if (rc) { report("venus frame device rc=%d",rc); _exit(1); }
    int ion=vf_open_ion();
    if (ion<0) { report("venus frame ion rc=%d",ion); _exit(1); }
    int failed=0;
#ifdef PACIFIC_AVC_PROBE
    const uint32_t codecs[]={V4L2_PIX_FMT_H264};
#elif defined(PACIFIC_VP9_PROBE)
    const uint32_t codecs[]={v4l2_fourcc('V','P','9','0')};
#else
    const uint32_t codecs[]={V4L2_PIX_FMT_HEVC,V4L2_PIX_FMT_H264};
#endif
    for (unsigned i=0;i<sizeof(codecs)/sizeof(codecs[0]);i++) {
        const char *name=(const char *)&codecs[i];
        report("venus frame %.4s begin",name);
        int fd=open(VENUS_NODE,O_RDWR|O_NONBLOCK|O_NOFOLLOW|O_CLOEXEC);
        if (fd<0) { report("venus frame open rc=%d",-errno); failed=1; break; }
        struct vf_port q[2]={{.type=VF_INPUT},{.type=VF_CAPTURE}};
        rc=vf_decode(fd,ion,q,codecs[i]);
        int flush=q[1].running ? vf_flush(fd) : 0;
        int cleanup=0;
        for (unsigned k=0;k<2;k++)
            if (q[k].running && ioctl(fd,VIDIOC_STREAMOFF,&q[k].type)) cleanup=-errno;
        if (close(fd)) cleanup=-errno;
        for (unsigned k=0;k<2;k++)
            for (unsigned n=0;n<q[k].count;n++)
                for (unsigned p=0;p<q[k].planes;p++) {
                    struct vf_plane *slot=&q[k].slots[n][p];
                    if (!slot->size) continue;
                    if (munmap(slot->map,slot->size)) cleanup=-errno;
                    if (close(slot->fd)) cleanup=-errno;
                }
        report("venus frame %.4s rc=%d flush=%d cleanup=%d",name,rc,flush,cleanup);
        if (rc || flush || cleanup) failed=1;
        if (flush || cleanup) break;
    }
    if (close(ion) || failed) _exit(1);
}
