// SPDX-License-Identifier: GPL-2.0-only
// Pacific 4.4 MSM VIDC. Negotiate clear decoder sessions without queuing
// any buffers. All HFI and PIL operations are owned by the kernel.
#pragma once
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <unistd.h>
#ifndef PACIFIC_VENUS_MOCK
#include <linux/videodev2.h>
#include <sys/sysmacros.h>
#endif

#define VENUS_NODE "/dev/pacific-venus"

static int venus_attr(unsigned index, const char *attr, char out[32])
{
    char path[96];
    snprintf(path,sizeof(path),"/sys/class/video4linux/video%u/%s", index, attr);
    int fd=open(path,O_RDONLY|O_CLOEXEC|O_NOFOLLOW);
    if (fd<0) return -errno;
    ssize_t n=read(fd,out,31);
    int err=errno;
    close(fd);
    if (n<0) return -err;
    if (!n || n==31) return -EINVAL;
    if (out[n-1]=='\n') --n;
    out[n]=0;
    return 0;
}

static int venus_device(void)
{
    // msm_v4l2_vidc.c requests video32 but the video minor is dynamic.
    // Only select the driver's own link_name, never camera or encoder nodes.
    for (unsigned i=32; i<64; i++) {
        char name[32], dev[32], tail;
        unsigned maj, min;
        if (venus_attr(i,"link_name",name) || strcmp(name,"venus_dec")) continue;
        if (venus_attr(i,"dev",dev) || sscanf(dev,"%3u:%3u%c",&maj,&min,&tail)!=2 ||
                maj!=81 || min>255) return -EINVAL;
        dev_t rdev=makedev(maj,min);
#if !defined(PACIFIC_VP9_PROBE) && !defined(PACIFIC_AVC_PROBE)
        if (mknod(VENUS_NODE,S_IFCHR|0600,rdev) && errno!=EEXIST) return -errno;
#endif
        struct stat st;
        if (lstat(VENUS_NODE,&st) || !S_ISCHR(st.st_mode) || st.st_rdev!=rdev)
            return -ENODEV;
        report("venus decoder video%u %u:%u",i,maj,min);
        return 0;
    }
    return -ENOENT;
}

#if !defined(PACIFIC_VP9_PROBE) && !defined(PACIFIC_AVC_PROBE) && !defined(PACIFIC_VENUS_NODE_ONLY)
static int venus_formats(int fd, unsigned type, unsigned want)
{
    int found=0;
    for (unsigned i=0; i<32; ++i) {
        struct v4l2_fmtdesc f={.type=type,.index=i};
        if (ioctl(fd,VIDIOC_ENUM_FMT,&f)) {
            if (errno!=EINVAL) return -errno;
            return found ? 0 : -ENOTSUP;
        }
        if (f.pixelformat==want) found=1;
        report("venus %s fmt[%u]=%.4s",
               type==V4L2_BUF_TYPE_VIDEO_OUTPUT_MPLANE?"input":"capture",
               i,(const char *)&f.pixelformat);
    }
    return -EOVERFLOW;
}

static int venus_format(int fd, unsigned type, uint32_t pix)
{
    struct v4l2_format f={.type=type};
    struct v4l2_pix_format_mplane *m=&f.fmt.pix_mp;
    m->width=1920; m->height=1080; m->pixelformat=pix; m->field=V4L2_FIELD_NONE;
    m->num_planes=type==V4L2_BUF_TYPE_VIDEO_OUTPUT_MPLANE?1:2;
    if (ioctl(fd,VIDIOC_S_FMT,&f)) return -errno;
    // Require the driver to report the format back on a fresh query.
    memset(&f,0,sizeof(f));
    f.type=type;
    if (ioctl(fd,VIDIOC_G_FMT,&f)) return -errno;
    report("venus readback %.4s %ux%u planes=%u size=%u stride=%u",
           (const char *)&m->pixelformat,m->width,m->height,m->num_planes,
           m->plane_fmt[0].sizeimage,m->plane_fmt[0].bytesperline);
    if (m->pixelformat!=pix || m->width!=1920 || m->height!=1080 ||
        !m->num_planes || m->num_planes>VIDEO_MAX_PLANES ||
        !m->plane_fmt[0].sizeimage) return -EPROTO;
    return 0;
}

static int venus_session(int fd, uint32_t codec)
{
    struct v4l2_capability c={0};
    if (ioctl(fd,VIDIOC_QUERYCAP,&c)) return -errno;
    const unsigned need=V4L2_CAP_VIDEO_OUTPUT_MPLANE |
                        V4L2_CAP_VIDEO_CAPTURE_MPLANE | V4L2_CAP_STREAMING;
    if (strncmp((const char *)c.driver,"msm_vidc_driver",sizeof(c.driver)) ||
        strncmp((const char *)c.card,"msm_vdec_8974",sizeof(c.card)) ||
        (c.device_caps&need)!=need) return -ENODEV;
    report("venus msm_vidc_driver caps=%08x version=%08x",c.device_caps,c.version);
    int rc=venus_formats(fd,V4L2_BUF_TYPE_VIDEO_OUTPUT_MPLANE,codec);
    if (!rc) rc=venus_formats(fd,V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE,V4L2_PIX_FMT_NV12);
    if (rc) return rc;
    // Unlike static ENUM_FMT results, compressed S_FMT on this pinned driver
    // checks dec_codec_supported and waits for MSM_VIDC_OPEN_DONE.
    rc=venus_format(fd,V4L2_BUF_TYPE_VIDEO_OUTPUT_MPLANE,codec);
    if (rc) return rc;
    struct v4l2_frmsizeenum dims={.pixel_format=codec};
    if (!ioctl(fd,VIDIOC_ENUM_FRAMESIZES,&dims) &&
            dims.type==V4L2_FRMSIZE_TYPE_STEPWISE)
        report("venus %.4s limits=%ux%u..%ux%u step=%ux%u",(const char *)&codec,
               dims.stepwise.min_width,dims.stepwise.min_height,
               dims.stepwise.max_width,dims.stepwise.max_height,
               dims.stepwise.step_width,dims.stepwise.step_height);
    return venus_format(fd,V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE,V4L2_PIX_FMT_NV12);
}

static void probe_venus(void)
{
    int rc=venus_device();
    if (rc) { report("venus decoder node rc=%d",rc); return; }
    const uint32_t codecs[]={V4L2_PIX_FMT_HEVC,V4L2_PIX_FMT_H264};
    for (unsigned i=0; i<2; i++) {
        uint32_t codec=codecs[i];
        report("venus opening %.4s",(const char *)&codec);
        int fd=open(VENUS_NODE,O_RDWR|O_CLOEXEC|O_NOFOLLOW|O_NONBLOCK);
        if (fd<0) { report("venus open rc=%d",-errno); return; }
        report("venus core initialized");
        rc=venus_session(fd,codec);
        int release=close(fd)<0?-errno:0;
        report("venus %.4s session rc=%d close=%d",(const char *)&codec,rc,release);
        if (release || (rc && rc!=-ENOTSUP && rc!=-EINVAL)) return;
    }
}
#endif
