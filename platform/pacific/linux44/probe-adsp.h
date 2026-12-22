// SPDX-License-Identifier: GPL-2.0-only
// Check the Go's signed LPASS image in isolation. Do not touch any PCM,
// mixer, amplifier, codec GPIO or other subsystem control.
#pragma once
static int adsp_read(int index,const char *attr,char text[32])
{
    char path[128];
    snprintf(path,sizeof(path),"/sys/bus/msm_subsys/devices/subsys%d/%s",index,attr);
    FILE *f=fopen(path,"r");
    if (!f) return -errno;
    int n=fscanf(f,"%31s",text);
    fclose(f);
    return n==1 ? 0 : -EIO;
}

static int adsp_request(char action)
{
    int fd=open("/sys/kernel/boot_adsp/boot",O_WRONLY|O_CLOEXEC|O_NOFOLLOW);
    if (fd<0) return -errno;
    char data[]={action,'\n'};
    int rc=write(fd,data,sizeof(data))==sizeof(data) ? 0 : -EIO;
    close(fd);
    return rc;
}

static int adsp_run(void)
{
    int id=-1;
    char val[32];
    for (int i=0;i<32;i++) {
        if (!adsp_read(i,"name",val) && !strcmp(val,"adsp")) {
            if (id>=0) return -EEXIST;
            id=i;
        }
    }
    if (id<0) return -ENODEV;
    if (adsp_read(id,"state",val)) return -EIO;
    report("adsp initial=%s",val);
    // On this pinned driver the freshly kzalloc'ed subsystem starts
    // at enum value zero (OFFLINING), even before its first reference.
    // This worker is the only client on a fresh, sound-card-free boot.
    if (!strcmp(val,"OFFLINING")) {
        usleep(300000);
        if (adsp_read(id,"state",val)) return -EIO;
    }
    if (strcmp(val,"OFFLINE") && strcmp(val,"OFFLINING") && strcmp(val,"ONLINE")) return -EBUSY;
    int start=strcmp(val,"ONLINE")!=0;
    if (adsp_read(id,"crash_count",val) || strcmp(val,"0")) return -EIO;
    if (start) {
        int rc=adsp_request('1');
        if (rc) return rc;
    }
    for (int tick=0; tick<150; tick++) {
        usleep(100000);
        if (adsp_read(id,"state",val)) return -EIO;
        if (!strcmp(val,"ONLINE")) break;
    }
    report("adsp after request=%s",val);
    if (strcmp(val,"ONLINE")) return -ETIMEDOUT;
    for (int i=0;i<20;i++) {
        usleep(100000);
        if (adsp_read(id,"state",val) || strcmp(val,"ONLINE") ||
            adsp_read(id,"crash_count",val) || strcmp(val,"0")) return -EIO;
    }
    report("adsp online samples=20 crashes=0");
    if (!start) return 0;
    int rc=adsp_request('0');
    if (rc) return rc;
    for (int i=0;i<30;i++) {
        usleep(100000);
        if (adsp_read(id,"state",val)) return -EIO;
        if (!strcmp(val,"OFFLINE")) break;
    }
    report("adsp released=%s",val);
    return !strcmp(val,"OFFLINE") ? 0 : -EBUSY;
}

static void probe_adsp(void)
{
    int rc=adsp_run();
    report("adsp rc=%d",rc);
    if (rc) _exit(1);
}
