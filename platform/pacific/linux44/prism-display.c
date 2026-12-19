// SPDX-License-Identifier: GPL-2.0-only
// Standalone RAM diagnostic for an idle Pacific framebuffer. No mounts.
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <signal.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/utsname.h>
#include <unistd.h>

static void report(const char *fmt,...) __attribute__((format(printf,1,2)));
static void report(const char *fmt,...) {
    va_list args;
    va_start(args,fmt);
    vprintf(fmt,args);
    va_end(args);
    putchar('\n');
}
#ifdef PRISM_DISPLAY_HOST
struct channel { unsigned offset,length; };
struct fb_var_screeninfo { struct channel red,green,blue,transp; };
#include "probe-optics.h"
static uint32_t chart[2560*1440];
#else
#include <sys/file.h>
#include <sys/sysmacros.h>
#define LAB_HOLD 0
#include "probe-display.h"
#endif

enum { W=1280,H=1440 };
static unsigned char image[H][W*2][3];

// Only accept the exact output format of the standalone Prism probes.
static int load(const char *path,const void *header,size_t n,void *dst,size_t length) {
    int fd=open(path,O_RDONLY|O_CLOEXEC|O_NONBLOCK|O_NOFOLLOW);
    struct stat st;
    if(fd<0) return 0;
    int ok=fstat(fd,&st)==0 && S_ISREG(st.st_mode) && st.st_size==(off_t)(n+length);
    unsigned char raw[72];
    ok=ok && n<=sizeof(raw) && read(fd,raw,n)==(ssize_t)n && !memcmp(header,raw,n);
    for(size_t at=0;ok && at<length;) {
        ssize_t got=read(fd,(unsigned char*)dst+at,length-at);
        if(got<=0) ok=0; else at+=got;
    }
    close(fd);
    return ok;
}

static int read_mesh(const char *path) {
    // Match optics.py and reject malformed or cross-eye grids.
    struct { uint32_t v[8]; float geom[4]; uint32_t dim[6]; } h;
    _Static_assert(sizeof(h)==72,"mesh header");
    int fd=open(path,O_RDONLY|O_CLOEXEC|O_NONBLOCK|O_NOFOLLOW);
    if(fd<0) return 0;
    int ok=read(fd,&h,sizeof(h))==sizeof(h);
    close(fd);
    const uint32_t d[]={2560,1440,1024,1024,90,90};
    const float g[]={.0635f,0,.12096f,.06804f};
    if(!ok || h.v[0]!=0x56347806 || h.v[6]!=32 || h.v[7]!=32 ||
       memcmp(d,h.dim,sizeof(d))) return 0;
    for(int i=0;i<4;i++) if(!(fabsf(h.geom[i]-g[i])<1.e-6f)) return 0;
    if(!load(path,&h,sizeof(h),mesh,sizeof(mesh))) return 0;
    for(int y=0;y<33;y++) for(int x=0;x<66;x++) for(int c=0;c<6;c+=2) {
        float a=mesh[y][x][c],b=mesh[y][x][c+1];
        if(!(fabsf(a)<8 && fabsf(b)<8) || (x%33 && a<=mesh[y][x-1][c]) ||
           (y && b<=mesh[y-1][x][c+1])) return 0;
    }
    for(int e=0;e<2;e++) for(int c=0;c<6;c+=2) {
        int center=optical_center(e),cell=(center-e*W)/40,x=e*33+cell;
        float a=mesh[16][x][c], b=mesh[16][x+1][c];
        if(fabsf(e*W+40*(cell-a/(b-a))-center)>2 || fabsf(mesh[16][x][c+1])>.003f) return 0;
    }
    return 1;
}

// The PPMs have a symmetric 90-degree field and origin at top left.
// Clip outside the source and clamp each bilinear footprint to one eye.
static int sample(int e,int c,float tx,float ty) {
    if(tx<=-1 || tx>=1 || ty<=-1 || ty>=1) return 0;
    float x=(tx+1)*(.5f*W)-.5f,y=(ty+1)*(.5f*H)-.5f;
    x=x<0?0:x; y=y<0?0:y;
    int a=x,b=y,i=a<W-1?a+1:a,j=b<H-1?b+1:b;
    float dx=x-a,dy=y-b;
    a+=e*W; i+=e*W;
    return (int)(.5f+interp(interp(image[b][a][c],image[b][i][c],dx),
                            interp(image[j][a][c],image[j][i][c],dx),dy));
}

static int compose(const struct fb_var_screeninfo *v) {
    unsigned diff=0,lit[2]={},hash[2]={2166136261u,2166136261u};
    for(int y=0;y<H;y++) for(int x=0;x<W;x++) {
        diff+=memcmp(image[y][x],image[y][x+W],3)!=0;
        for(int e=0;e<2;e++) {
            const unsigned char *rgb=image[y][x+e*W];
            lit[e]+=(rgb[0]|rgb[1]|rgb[2])!=0;
            hash[e]=(hash[e]^pixel(v,rgb[0],rgb[1],rgb[2]))*16777619u;
        }
    }
    report("source P6 1280x1440x2 top_down=%08x/%08x diff=%u lit=%u/%u optics=%s",
           hash[0],hash[1],diff,lit[0],lit[1],have_mesh?"v6-rgb":"raw");
    if(diff<=W*H/1000 || lit[0]<=W*H/2 || lit[1]<=W*H/2) return 0;
    for(int u=0;u<2*W;u++) {
        int e=u/W,col=e*33+(u%W)/40;
        float s=(u%40+.5f)/40;
        for(int y=0;y<H;y++) {
            unsigned char *rgb=image[y][u],warped[3];
            if(have_mesh) {
                int j=y/45;
                float t=(y%45+.5f)/45;
                float p[6];
                for(int c=0;c<6;c++)
                    p[c]=interp(interp(mesh[j][col][c],mesh[j][col+1][c],s),
                                interp(mesh[j+1][col][c],mesh[j+1][col+1][c],s),t);
                for(int c=0;c<3;c++) warped[c]=sample(e,c,p[c*2],p[c*2+1]);
                rgb=warped;
            }
            chart[u*H+(H-1-y)]=pixel(v,rgb[0],rgb[1],rgb[2]);
        }
    }
    return 1;
}

static int signatures(const uint32_t sig[6][2]) {
    for(int k=0;k<6;k++) if(!sig[k][0] || !sig[k][1]) return 0;
    for(int l=0;l<2;l++) {
        int a=1+2*l,b=a+1;
        if(sig[0][l]!=sig[5][l] || sig[a][l]==sig[0][l] || sig[b][l]==sig[0][l] ||
           sig[a][l]==sig[b][l] || sig[a][1-l]!=sig[0][1-l] || sig[b][1-l]!=sig[0][1-l])
            return 0;
    }
    return 1;
}

#ifdef PRISM_DISPLAY_HOST
// Check the exact rotated image and four link challenges without fb access.
static int show(const struct fb_var_screeninfo *v,int hz) {
    (void)hz; (void)target;
    if(!have_mesh) for(int y=0;y<H;y++) for(int x=0;x<2*W;x++) {
        unsigned char *p=image[y][x];
        if(chart[x*H+H-1-y]!=pixel(v,p[0],p[1],p[2])) return 0;
    }
    uint32_t sig[6][2];
    static uint32_t tmp[2*W*H];
    for(int k=0;k<6;k++) {
        memcpy(tmp,chart,sizeof(tmp));
        challenge(tmp,H,v,k%5);
        for(int l=0;l<2;l++) {
            uint32_t h=2166136261u;
            for(int x=0;x<2*W;x++) for(int y=l*H/2;y<(l+1)*H/2;y++) {
                int p=x*H+y;
                if(tmp[p]!=chart[p] && (k<1 || k>4 || (k-1)%2!=x/W || (k-1)/2!=l)) return 0;
                h=(h^tmp[p])*16777619u;
            }
            sig[k][l]=h;
        }
    }
    if(!signatures(sig)) return 0;
    sig[2][1]^=1;
    if(signatures(sig)) return 0;
    report("PASS host orientation and four isolated link challenges, no panel access");
    return 1;
}
#else
static volatile sig_atomic_t stop;
static void interrupt(int n) { stop=n; }

static int power(void) {
    FILE *f=fopen(FBROOT "show_blank_event","r");
    int state=-1;
    if(f) {
        if(fscanf(f,"panel_power_on = %d",&state)!=1) state=-1;
        fclose(f);
    }
    return state;
}

static int cadence(int hz) {
    int fd=open(FBROOT "vsync_event",O_RDONLY|O_CLOEXEC);
    if(fd<0) return 0;
    struct pollfd p={.fd=fd,.events=POLLPRI|POLLERR};
    long long first=0,prev=0,lo=1000000000,hi=0;
    int n=0,bad=0;
    for(int i=0;!stop && i<110 && n<90;i++) {
        if(i && poll(&p,1,350)<1) break;
        char raw[72]={0};
        long long t;
        if(pread(fd,raw,sizeof(raw)-1,0)<=0 || sscanf(raw,"VSYNC=%lld",&t)!=1) break;
        if(i<6 || t<=prev) continue;
        if(!prev) { first=prev=t; continue; }
        long long dt=t-prev;
        if(lo>dt) lo=dt;
        if(hi<dt) hi=dt;
        bad+=llabs(hz*dt-1000000000LL)>50000000;
        n++; prev=t;
    }
    close(fd);
    long long rate=prev>first?1000000000000LL*n/(prev-first):0;
    int actual=display_number(FBROOT "dynamic_fps"),light=display_number(LIGHT);
    int duty=display_number(FBROOT "msm_fb_duty_cycle");
    report("vsync requested=%d attribute=%d n=%d mHz=%lld range_us=%lld..%lld outside5pct=%d duty=%d backlight=%d",
           hz,actual,n,rate,lo/1000,hi/1000,bad,duty,light);
    return actual==hz && n==90 && !bad && llabs(rate-hz*1000)<500 && duty==10 && light==100;
}

static int show(const struct fb_var_screeninfo *format,int hz) {
    (void)probe_display; (void)format;
    struct utsname u;
    if(uname(&u) || strcmp(u.release,"4.4.302-pacific") || strcmp(u.machine,"aarch64")) {
        report("unexpected kernel"); return 0;
    }
    struct sigaction sa={.sa_handler=interrupt};
    int signals[]={SIGINT,SIGTERM,SIGHUP,SIGALRM,SIGPIPE};
    for(size_t i=0;i<sizeof(signals)/sizeof(*signals);i++) if(sigaction(signals[i],&sa,NULL)) return 0;
    int state=power(),light=display_number(LIGHT);
    report("initial power=%d brightness=%d",state,light);
    if(state!=0 || light<0 || display_number(FBROOT "msm_fb_duty_cycle")!=10) {
        report("requires idle Pacific panel and 10 percent duty"); return 0;
    }
    if(stop || !display_write(LIGHT,0)) return 0;
    alarm(10);
    int fd=open("/dev/graphics/fb0",O_RDWR|O_CLOEXEC|O_NOFOLLOW);
    if(fd<0 && errno==ENOENT) fd=open("/dev/fb0",O_RDWR|O_CLOEXEC|O_NOFOLLOW);
    if(fd<0) { report("fb open errno=%d",errno); return 0; }
    int ok=0,en=0,saved=0,restored=1;
    struct fb_fix_screeninfo f;
    struct fb_var_screeninfo v;
    struct stat st;
    uint32_t sig[6][2]={0};
    unsigned char *base=MAP_FAILED;
    size_t size=0;
    int page=0,original=0;
    if(fstat(fd,&st) || !S_ISCHR(st.st_mode) || major(st.st_rdev)!=29 ||
       minor(st.st_rdev)!=0 || flock(fd,LOCK_EX|LOCK_NB)) {
        report("unexpected device or busy"); close(fd); return 0;
    }
    if(ioctl(fd,FBIOGET_FSCREENINFO,&f) || ioctl(fd,FBIOGET_VSCREENINFO,&v)) goto out;
    report("fb %ux%u virt=%ux%u stride=%u bytes=%u bpp=%u rgba=%u/%u/%u/%u",
           v.xres,v.yres,v.xres_virtual,v.yres_virtual,f.line_length,f.smem_len,
           v.bits_per_pixel,v.red.offset,v.green.offset,v.blue.offset,v.transp.offset);
    size=(size_t)f.line_length*2560;
    if(v.xres!=1440 || v.yres!=2560 || v.xres_virtual!=1440 || v.yres_virtual!=5120 ||
       v.xoffset || (v.yoffset && v.yoffset!=2560) || v.bits_per_pixel!=32 ||
       v.red.length!=8 || v.green.length!=8 || v.blue.length!=8 ||
       v.red.offset || v.green.offset!=8 || v.blue.offset!=16 || v.transp.offset!=24 ||
       f.line_length<1440*4 || f.line_length>2048*4 || f.line_length%4 || f.smem_len<2*size) goto out;
    base=mmap(NULL,2*size,PROT_READ|PROT_WRITE,MAP_SHARED,fd,0);
    if(base==MAP_FAILED || stop || ioctl(fd,FBIOBLANK,FB_BLANK_UNBLANK)) goto out;
    original=v.yoffset?1:0;
    page=original^1;
    paint(base+page*size,f.line_length/4,&v,0);
    if(!pan_display(fd,&v,page) || usleep(150000) || stop) goto out;
    saved=display_number(FBROOT "dynamic_fps");
    if(saved!=60 && saved!=72) { report("unsupported startup rate %d",saved); goto out; }
    en=1;
    if(ioctl(fd,MSMFB_OVERLAY_VSYNC_CTRL,&en) || !display_write(FBROOT "dynamic_fps",hz) ||
       stop || !display_write(LIGHT,100)) goto out;
    for(int k=0;k<6;k++) {
        page^=1;
        paint(base+page*size,f.line_length/4,&v,k%5);
        if(stop || !pan_display(fd,&v,page) || usleep(80000) || stop) goto out;
        sig[k][0]=link_crc(fd,0); sig[k][1]=link_crc(fd,1);
        report("pattern hz=%d quadrant=%d page=%d DSI=%08x/%08x",hz,k%5,page,sig[k][0],sig[k][1]);
    }
    int crc=signatures(sig),sync=cadence(hz);
    report("challenge left/right x DSI0/DSI1=%s",crc?"PASS":"FAIL");
    ok=crc && sync && !stop && !sleep(2);
out:
    alarm(0);
    restored=display_write(LIGHT,0);
    if(en) {
        en=0;
        if(ioctl(fd,MSMFB_OVERLAY_VSYNC_CTRL,&en)) restored=0;
    }
    if(saved==60 || saved==72) {
        if(saved!=hz && !display_write(FBROOT "dynamic_fps",saved)) restored=0;
        if(display_number(FBROOT "dynamic_fps")!=saved) restored=0;
    }
    if(base!=MAP_FAILED) {
        memset(base,0,2*size);
        __sync_synchronize();
        if(!pan_display(fd,&v,original)) restored=0;
        munmap(base,2*size);
    }
    if(ioctl(fd,FBIOBLANK,FB_BLANK_POWERDOWN)) restored=0;
    if(close(fd)) restored=0;
    state=power(); light=display_number(LIGHT);
    report("restore rate=%d power=%d brightness=%d status=%d signal=%d",saved,state,light,restored,stop);
    ok=ok && restored && state==0 && light==0 && !stop;
    report("Prism physical %d %s",hz,ok?"PASS":"FAIL");
    return ok;
}
#endif

int main(int argc,char **argv) {
    setbuf(stdout,NULL);
    if((argc!=3 && argc!=4) || (strcmp(argv[2],"60") && strcmp(argv[2],"72"))) {
        fprintf(stderr,"usage: prism-display PREVIEW.ppm 60|72 [distortion-mesh.bin]\n"); return 2;
    }
    const char header[]="P6\n2560 1440\n255\n";
    if(!load(argv[1],header,sizeof(header)-1,image,sizeof(image))) {
        report("invalid 2560x1440 P6 input"); return 2;
    }
    if(argc==4 && !(have_mesh=read_mesh(argv[3]))) {
        report("invalid private v6 mesh"); return 2;
    }
    struct fb_var_screeninfo format={0};
    format.red.length=format.green.length=format.blue.length=format.transp.length=8;
    format.green.offset=8; format.blue.offset=16; format.transp.offset=24;
    return compose(&format) && show(&format,atoi(argv[2]))?0:1;
}
