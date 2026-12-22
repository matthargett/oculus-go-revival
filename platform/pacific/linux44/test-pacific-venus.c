// SPDX-License-Identifier: GPL-2.0-only
// No device access. Model V4L2 operations and the decoder's sysfs attributes.
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <unistd.h>
#ifndef __APPLE__
#include <sys/sysmacros.h>
#endif

#define PACIFIC_VENUS_MOCK
enum {
    VIDIOC_QUERYCAP, VIDIOC_ENUM_FMT, VIDIOC_S_FMT, VIDIOC_G_FMT,
    VIDIOC_ENUM_FRAMESIZES, V4L2_FRMSIZE_TYPE_STEPWISE, V4L2_FIELD_NONE,
    V4L2_BUF_TYPE_VIDEO_OUTPUT_MPLANE, V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE
};
enum {
    V4L2_PIX_FMT_HEVC=0x43564548, V4L2_PIX_FMT_H264=0x34363248,
    V4L2_PIX_FMT_NV12=0x3231564e, VIDEO_MAX_PLANES=8,
    V4L2_CAP_VIDEO_OUTPUT_MPLANE=1, V4L2_CAP_VIDEO_CAPTURE_MPLANE=2,
    V4L2_CAP_STREAMING=4
};
struct v4l2_fmtdesc { unsigned type,index,pixelformat; };
struct v4l2_capability { char driver[16],card[32]; unsigned device_caps,version; };
struct v4l2_frmsizeenum {
    unsigned type,pixel_format;
    struct { unsigned min_width,min_height,max_width,max_height,step_width,step_height; } stepwise;
};
struct v4l2_pix_format_mplane {
    unsigned width,height,pixelformat,field,num_planes;
    struct { unsigned sizeimage,bytesperline; } plane_fmt[VIDEO_MAX_PLANES];
};
struct v4l2_format { unsigned type; struct {struct v4l2_pix_format_mplane pix_mp;} fmt; };

enum trial {
    PASS, ENCODER, WRONG_MAJOR, BAD_MINOR, BAD_ATTR, MKNOD_ERROR, WRONG_NODE,
    OPEN_ERROR, QUERY_ERROR, WRONG_CARD, WRONG_DRIVER, WRONG_CAPS, NO_HEVC,
    NO_NV12, ENUM_ERROR, ENUM_UNBOUNDED, SET_FAIL, GET_FAIL, WRONG_CODEC,
    WRONG_WIDTH, EMPTY_PLANE, NO_SIZE, NO_LIMITS, RELEASE_ERROR, TRIALS
};
static enum trial mode;
static unsigned sessions, releases, good, opened, closed, commands, captured;
static struct v4l2_format saved;
static int fail(int error) { errno=error; return -1; }

static int fake_open(const char *path, int flags)
{
    assert(flags & O_NOFOLLOW);
    if (!strcmp(path,"/sys/class/video4linux/video32/link_name")) { ++opened; return 3; }
    if (!strcmp(path,"/sys/class/video4linux/video32/dev")) { ++opened; return 4; }
    if (!strcmp(path,"/dev/pacific-venus")) {
        if (mode==OPEN_ERROR) return fail(ENOMEM);
        ++sessions;
        ++opened;
        return 5;
    }
    return fail(ENOENT);
}

static int fake_mknod(const char *path, mode_t type, dev_t dev)
{
    assert(!strcmp(path,"/dev/pacific-venus") && type==(S_IFCHR|0600));
    assert(dev==makedev(81,7));
    return mode==MKNOD_ERROR?fail(EPERM):0;
}

static int fake_lstat(const char *path,struct stat *st)
{
    assert(!strcmp(path,"/dev/pacific-venus"));
    st->st_mode=mode==WRONG_NODE?S_IFREG:S_IFCHR;
    st->st_rdev=makedev(81,7);
    return 0;
}

static ssize_t fake_read(int fd,char *buf,size_t len)
{
    assert(fd==3 || fd==4);
    const char *s=fd==3?(mode==ENCODER?"venus_enc":"venus_dec"):
        mode==WRONG_MAJOR?"1:7":mode==BAD_MINOR?"81:256":
        mode==BAD_ATTR?"81:7a\n":"81:7\n";
    assert(strlen(s)<len);
    memcpy(buf,s,strlen(s));
    return (ssize_t)strlen(s);
}

static int fake_close(int fd)
{
    assert(fd>=3 && fd<=5);
    ++closed;
    if (fd==5) {
        ++releases;
        if (mode==RELEASE_ERROR) return fail(EIO);
    }
    return 0;
}

static int fake_ioctl(int fd,unsigned op,void *arg)
{
    assert(fd==5);
    ++commands;
    switch (op) {
    case VIDIOC_QUERYCAP: {
        struct v4l2_capability *c=arg;
        if (mode==QUERY_ERROR) return fail(EIO);
        strcpy(c->driver,mode==WRONG_DRIVER?"other":"msm_vidc_driver");
        strcpy(c->card,mode==WRONG_CARD?"encoder":"msm_vdec_8974");
        c->device_caps=mode==WRONG_CAPS?3:7;
        return 0;
    }
    case VIDIOC_ENUM_FMT: {
        struct v4l2_fmtdesc *f=arg;
        if (mode==ENUM_ERROR) return fail(EIO);
        if (mode==ENUM_UNBOUNDED) return 0;
        if (f->type==V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE) {
            if (f->index || mode==NO_NV12) return fail(EINVAL);
            f->pixelformat=V4L2_PIX_FMT_NV12;
        } else {
            if (f->index>1 || (f->index && mode==NO_HEVC)) return fail(EINVAL);
            f->pixelformat=f->index?V4L2_PIX_FMT_HEVC:V4L2_PIX_FMT_H264;
        }
        return 0;
    }
    case VIDIOC_S_FMT: {
        saved=*(struct v4l2_format *)arg;
        if (mode==SET_FAIL) return fail(EIO);
        if (saved.type==V4L2_BUF_TYPE_VIDEO_OUTPUT_MPLANE) {
            assert(saved.fmt.pix_mp.pixelformat==(sessions==1?V4L2_PIX_FMT_HEVC:V4L2_PIX_FMT_H264));
        } else {
            assert(saved.fmt.pix_mp.pixelformat==V4L2_PIX_FMT_NV12);
            ++captured;
        }
        return 0;
    }
    case VIDIOC_G_FMT: {
        struct v4l2_format *f=arg;
        assert(f->type==saved.type && !f->fmt.pix_mp.pixelformat);
        if (mode==GET_FAIL) return fail(EIO);
        *f=saved;
        f->fmt.pix_mp.plane_fmt[0].sizeimage=mode==NO_SIZE?0:4096;
        if (mode==WRONG_CODEC) f->fmt.pix_mp.pixelformat=0;
        if (mode==WRONG_WIDTH) f->fmt.pix_mp.width=3840;
        if (mode==EMPTY_PLANE) f->fmt.pix_mp.num_planes=0;
        return 0;
    }
    case VIDIOC_ENUM_FRAMESIZES: {
        struct v4l2_frmsizeenum *f=arg;
        if (mode==NO_LIMITS) return fail(EINVAL);
        f->type=V4L2_FRMSIZE_TYPE_STEPWISE;
        return 0;
    }
    default: assert(!"unexpected ioctl"); return -1;
    }
}

static void report(const char *fmt,...) __attribute__((format(printf,1,2)));
static void report(const char *fmt,...)
{
    char line[128];
    va_list ap;
    va_start(ap,fmt);
    vsnprintf(line,sizeof(line),fmt,ap);
    va_end(ap);
    if (strstr(line,"session rc=0 close=0")) ++good;
}

#define open fake_open
#define read fake_read
#define close fake_close
#define mknod fake_mknod
#define lstat fake_lstat
#define ioctl fake_ioctl
#include "probe-venus.h"

int main(void)
{
    for (mode=PASS; mode<TRIALS; ++mode) {
        sessions=releases=opened=closed=commands=captured=good=0;
        probe_venus();
        assert(opened==closed && sessions==releases);
        assert(commands<=40 && sessions<=2);
        if (mode==PASS || mode==NO_LIMITS) {
            assert(good==2 && captured==2 && sessions==2);
        } else if (mode==NO_HEVC) {
            assert(good==1 && captured==1 && sessions==2);
        } else {
            assert(!good);
        }
        if (mode>=ENCODER && mode<=OPEN_ERROR) assert(!sessions && !commands);
    }
    printf("Pacific Venus V4L2 fixtures passed (%d cases)\n",TRIALS);
    return 0;
}
