// SPDX-License-Identifier: GPL-2.0-only
// A single bounded state query. Only call while holding our own LPASS
// reference and before requesting release. Never open a sound device.
static int adsp_query_avcs(void)
{
    char buf[32]={0};
    int fd=open("/sys/kernel/pacific_avcs_state",O_RDONLY|O_CLOEXEC|O_NOFOLLOW);
    if (fd<0) return -errno;
    ssize_t bytes=read(fd,buf,sizeof(buf)-1);
    int rc=bytes<0?-errno:0;
    close(fd);
    if (rc) return rc;
    if (bytes!=2 || buf[1]!='\n') return -EPROTO;
    if (buf[0]=='1' || buf[0]=='5') {
        report("adsp AVCS_GET_STATE=%c modules=%s",buf[0],buf[0]=='1'?"static":"all");
        return 0;
    }
    if (buf[0]=='0') {
        report("adsp AVCS_GET_STATE=0 no confirmed APR reply");
        return -ENODATA;
    }
    return -EPROTO;
}
