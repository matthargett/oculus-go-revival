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
static uint32_t pixel(const struct fb_var_screeninfo *v,int r,int g,int b)
{
    return (v->transp.length==8?255u<<v->transp.offset:0u) |
        ((uint32_t)r<<v->red.offset) | ((uint32_t)g<<v->green.offset) |
        ((uint32_t)b<<v->blue.offset);
}
static void target(uint32_t *base,int pitch,const struct fb_var_screeninfo *v,int hz,int change)
{
    uint32_t sky=pixel(v,9,16,30),grid=pixel(v,28,48,62);
    uint32_t ref=pixel(v,170,180,190),accent=hz==72?pixel(v,242,153,56):pixel(v,44,192,178);
    for(int y=0;y<2560;y++){
        int eye=y/1280, x=y%1280-640;
        uint32_t *row=base+y*pitch;
        for(int i=0;i<1440;i++){
            int h=719-i;
            int d=x*x+h*h;
            int dx=x+(eye?9:-9);
            int near=dx*dx+h*h;
            uint32_t col=abs(x)%100<2 || abs(h)%100<2?grid:sky;
            if((d>270*270 && d<275*275) || (d<40*40 && (abs(h)<3||abs(x)<3)))col=ref;
            if((near>128*128 && near<140*140) || (abs(x)<100 && abs(h+200)<6))col=accent;
            // Upright L / R above the reticle. One or two bars below.
            int a=x+35,b=h+400;
            if(a>=0 && a<70 && b>=0 && b<90 &&
               (a<12 || (!eye && b>=78) || (eye && (b<11 || (b>=36 && b<47) ||
                     (a>=58 && b<=40) || (b>=44 && abs(a-b+23)<8))))) col=accent;
            if(abs(x)<70 && (abs(h-338)<10 || (hz==72 && abs(h-380)<10)))col=accent;
            // Update only one eye for each of the two CRC challenges.
            if(change && (change-1)%2==eye && abs(x)<46 &&
               abs(h-(change<=2?220:-220))<14)col=ref;
            row[i]=col;
        }
    }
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
       stride<1440*4||stride>2048*4||stride%4||f.smem_len<2*size){close(fd);return;}
    unsigned char *base=mmap(NULL,2*size,PROT_READ|PROT_WRITE,MAP_SHARED,fd,0);
    if(base==MAP_FAILED){report("mmap error=%d",errno);close(fd);return;}
    if(ioctl(fd,FBIOBLANK,FB_BLANK_UNBLANK)) report("unblank error=%d",errno);
    int page=v.yoffset?0:1;
    target((void*)(base+page*size),stride/4,&v,60,0);
    if(!pan_display(fd,&v,page))goto out;
    usleep(150000);
    display_write(LIGHT,100);
    int en=1;
    if(ioctl(fd,MSMFB_OVERLAY_VSYNC_CTRL,&en))report("vsync enable=%d",errno);
    for(int hz=60;hz<=72;hz+=12) {
        display_write(FBROOT "dynamic_fps",hz);
        for(int k=0;k<6;k++){
            int change=k==5?0:k;
            page^=1;
            target((void*)(base+page*size),stride/4,&v,hz,change);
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
