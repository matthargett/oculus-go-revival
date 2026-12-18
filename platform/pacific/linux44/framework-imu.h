// SPDX-License-Identifier: GPL-2.0-only
// Included by the optional allocator lab before switching into the guest.
#include <sys/sysmacros.h>

#define IMU_READER "/linkerconfig/pacific-imu"
static int imu_ready;

static int imu_device(const char *name, dev_t *number) {
    char path[96];
    struct stat st;
    unsigned int maj, min;
    snprintf(path,sizeof(path),"/dev/%s",name);
    if (lstat(path,&st) || !S_ISCHR(st.st_mode)) return 0;
    // Misc minors are dynamic. Check the actual pair against this boot's
    // sysfs records rather than accepting any two character devices.
    snprintf(path,sizeof(path),"/sys/class/misc/%s/dev",name);
    FILE *in=fopen(path,"re");
    if (!in) return 0;
    int fields=fscanf(in,"%u:%u",&maj,&min);
    fclose(in);
    if (fields!=2 || maj!=10 || min>255 || st.st_rdev!=makedev(maj,min)) return 0;
    *number=st.st_rdev;
    return 1;
}

static void mount_imu_pair(void) {
    const char *names[]={"bmi055-gyro","bmi055-accel"};
    dev_t gyro, accel;
    // A v1.0 board has neither of these chip selects. Leave the private
    // device tree empty for motion when either sensor failed to probe.
    if (!imu_device(names[0],&gyro) || !imu_device(names[1],&accel) || gyro==accel) {
        logmsg("BMI055 pair unavailable, skipping IMU reader\n");
        return;
    }
    for (int i=0;i<2;i++) {
        char from[48], to[80];
        snprintf(from,sizeof(from),"/dev/%s",names[i]);
        snprintf(to,sizeof(to),ROOT "%s",from);
        check(!chmod(from,0600) && !chown(from,1000,1000));
        int fd=open(to,O_WRONLY|O_CLOEXEC|O_EXCL|O_CREAT,0600);
        check(fd>=0);
        close(fd);
        check(!mount(from,to,NULL,MS_BIND,0));
    }
    imu_ready=1;
}
