// SPDX-License-Identifier: GPL-2.0-only
// Pacific's ro.sf.hwrotation=90. DSI links divide the 1440 columns,
// whereas the eyes divide the 2560 rows. Don't equate DSI0 with eye 0.
#include <poll.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include "msm_mdp.h"

#define FBROOT "/sys/class/graphics/fb0/"
#define LIGHT "/sys/class/leds/lcd-backlight/brightness"
static int display_write(const char *path,int val)
{
    char value[24];
    int n=snprintf(value,sizeof(value),"%d\n",val);
    int fd=open(path,O_WRONLY);
    int ok=fd>=0 && write(fd,value,n)==n;
    if(!ok) report("write %s value=%d error=%d",path,val,errno);
    if(fd>=0)close(fd);
    return ok;
}
static int display_number(const char *path)
{
    int fd=open(path,O_RDONLY);
    char s[48]={0};
    int val=fd>=0 && read(fd,s,sizeof(s)-1)>0?atoi(s):-1;
    if(fd>=0)close(fd);
    return val;
}
#include "probe-optics.h"

// Compose once per rate, before measuring cadence. Keep reads away
// from the write-combined framebuffer and preserve any row padding.
static uint32_t chart[2560*1440];
static void paint(void *dst,int pitch,const struct fb_var_screeninfo *v,int change)
{
    uint32_t *row=dst;
    for(int u=0;u<2560;u++) memcpy(row+u*pitch,chart+1440*u,1440*sizeof(*chart));
    challenge(dst,pitch,v,change);
    __sync_synchronize();
}
static uint32_t link_crc(int fd,int link)
{
    struct msmfb_metadata data={0};
    data.op=metadata_op_crc;
    struct mdp_misr *r=&data.data.misr_request;
    r->block_id=link?DISPLAY_MISR_DSI1:DISPLAY_MISR_DSI0;
    r->frame_count=1;
    r->crc_op_mode=MISR_OP_SFM;
    if(ioctl(fd,MSMFB_METADATA_SET,&data) || ioctl(fd,MSMFB_METADATA_GET,&data)){
        report("DSI%d MISR error=%d",link,errno);
        return 0;
    }
    return r->crc_value[0];
}
static void measure_display(int hz)
{
    int fd=open(FBROOT "vsync_event",O_RDONLY);
    if(fd<0){report("vsync open=%d",errno);return;}
    struct pollfd p={.fd=fd,.events=POLLPRI|POLLERR};
    int count=0,late=0;
    long long prev=0,first=0,lo=1000000000,hi=0;
    for(int i=0;i<110 && count<90;i++){
        if(i && poll(&p,1,350)<1)break;
        char s[72]={0};
        long long t;
        if(pread(fd,s,sizeof(s)-1,0)<=0 || sscanf(s,"VSYNC=%lld",&t)!=1)break;
        if(t<=prev || i<6)continue;
        if(!prev){first=prev=t;continue;}
        long long dt=t-prev;
        if(dt<lo)lo=dt;
        if(dt>hi)hi=dt;
        if(llabs(hz*dt-1000000000LL)>50000000)late++;
        count++;prev=t;
    }
    close(fd);
    long long mhz=prev>first?1000000000000LL*count/(prev-first):0;
    report("vsync requested=%d attribute=%d n=%d mHz=%lld range_us=%lld..%lld outside5pct=%d duty=%d backlight=%d",
           hz,display_number(FBROOT "dynamic_fps"),count,mhz,lo/1000,hi/1000,late,
           display_number(FBROOT "msm_fb_duty_cycle"),display_number(LIGHT));
}
static int pan_display(int fd,struct fb_var_screeninfo *v,int page)
{
    v->xoffset=0;v->yoffset=page*v->yres;v->activate=FB_ACTIVATE_VBL;
    if(ioctl(fd,FBIOPAN_DISPLAY,v)<0){ report("pan error=%d",errno);return 0; }
    return 1;
}
static void probe_display(void)
{
#ifdef LAB_MESH
    FILE *fmesh=fopen("/optics","rb");
    if(!fmesh){report("optics file unavailable");return;}
    have_mesh=fread(mesh,1,sizeof(mesh),fmesh)==sizeof(mesh) && fgetc(fmesh)==EOF && !ferror(fmesh);
    fclose(fmesh);
    if(!have_mesh){report("bad optics file");return;}
#endif
    report("optics %s centers=608/1952",have_mesh?"v6-rgb":"nominal");
    int fd=open("/dev/fb0",O_RDWR);
    if(fd<0){report("fb open=%d",errno);return;}
    struct fb_fix_screeninfo f;
    struct fb_var_screeninfo v;
    if(ioctl(fd,FBIOGET_FSCREENINFO,&f) || ioctl(fd,FBIOGET_VSCREENINFO,&v)){
        report("fb information=%d",errno);close(fd);return;
    }
    report("fb %ux%u virt=%ux%u stride=%u bytes=%u bpp=%u rgba=%u/%u/%u/%u",
           v.xres,v.yres,v.xres_virtual,v.yres_virtual,f.line_length,f.smem_len,
           v.bits_per_pixel,v.red.offset,v.green.offset,v.blue.offset,v.transp.offset);
    size_t stride=f.line_length,size=stride*2560;
    if(v.xres!=1440||v.yres!=2560||v.yres_virtual<5120||v.bits_per_pixel!=32||
       v.red.length!=8||v.green.length!=8||v.blue.length!=8||
       v.red.offset>24||v.green.offset>24||v.blue.offset>24||v.transp.offset>24||
       stride<1440*4||stride>2048*4||stride%4||f.smem_len<2*size){close(fd);return;}
    unsigned char *base=mmap(NULL,2*size,PROT_READ|PROT_WRITE,MAP_SHARED,fd,0);
    if(base==MAP_FAILED){report("mmap error=%d",errno);close(fd);return;}
    if(ioctl(fd,FBIOBLANK,FB_BLANK_UNBLANK)) report("unblank error=%d",errno);
    int page=v.yoffset?0:1;
    target(chart,1440,&v,60,0);
    paint(base+page*size,stride/4,&v,0);
    if(!pan_display(fd,&v,page))goto out;
    usleep(150000);
    display_write(LIGHT,100);
    int en=1;
    if(ioctl(fd,MSMFB_OVERLAY_VSYNC_CTRL,&en))report("vsync enable=%d",errno);
    for(int hz=60;hz<=72;hz+=12) {
        if(hz==72)target(chart,1440,&v,72,0);
        display_write(FBROOT "dynamic_fps",hz);
        for(int k=0;k<6;k++){
            int change=k==5?0:k;
            page^=1;
            paint(base+page*size,stride/4,&v,change);
            if(!pan_display(fd,&v,page))goto out;
            usleep(80000);
            uint32_t a=link_crc(fd,0),b=link_crc(fd,1);
            report("pattern hz=%d quadrant=%d page=%d DSI=%08x/%08x",hz,change,page,a,b);
        }
        measure_display(hz);
        sleep(LAB_HOLD);
    }
    en=0;ioctl(fd,MSMFB_OVERLAY_VSYNC_CTRL,&en);
out:
    display_write(LIGHT,0);
    munmap(base,2*size);
    close(fd);
}
