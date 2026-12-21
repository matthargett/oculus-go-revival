// SPDX-License-Identifier: GPL-2.0-only
// Pacific ROM and controller smoke test for a private RAM boot.
// Default test uses direct H4. Kernel handoff and a separately selected,
// pinned pairing run require an explicit opt-in. Never log addresses or keys.
#pragma once
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>
#if defined(__linux__)
#include <sys/sysmacros.h>
#endif

// From the pinned msm_serial_hs_hwreg.h and uapi/asm-generic/ioctls.h.
enum { BT_HS_ON = 0x5441, BT_HS_OFF = 0x5442, BT_EDL = 0xfc00 };
struct bt_link {
    int fd;
    int64_t until;
};

static int64_t bt_now(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000LL + ts.tv_nsec / 1000000;
}

static unsigned bt_le16(const uint8_t *b)
{
    return (unsigned)b[0] | ((unsigned)b[1] << 8);
}

static unsigned bt_le32(const uint8_t *b)
{
    return bt_le16(b) | (bt_le16(b+2) << 16);
}

static int bt_exact(int fd, uint8_t *p, size_t n, int send, int64_t until)
{
    while (n) {
        int64_t left = until - bt_now();
        if (left <= 0) return -ETIMEDOUT;
        struct pollfd pollfd = {fd, send ? POLLOUT : POLLIN, 0};
        int ready = poll(&pollfd, 1, (int)left);
        if (ready == 0) return -ETIMEDOUT;
        if (ready < 0) {
            if (errno == EINTR) continue;
            return -errno;
        }
        if (!(pollfd.revents & pollfd.events)) {
            report("bt UART poll send=%d revents=%x",send,(unsigned)pollfd.revents);
            return -EIO;
        }
        ssize_t done = send ? write(fd, p, n) : read(fd, p, n);
        if (done == 0) { report("bt UART EOF send=%d",send); return -EIO; }
        if (done < 0) {
            if (errno == EINTR || errno == EAGAIN) continue;
            return -errno;
        }
        n -= (size_t)done;
        p += done;
    }
    return 0;
}

// H4 framing. EDL returns a vendor event followed by an optional command
// complete. Only its vendor event acknowledges the specific diagnostic.
// Standard HCI commands require matching opcode and zero status.
static int bt_exchange(struct bt_link *link, unsigned op, const uint8_t *params,
                       uint8_t len, uint8_t *reply, uint8_t want, int handoff)
{
    int64_t deadline = bt_now() + 800;
    if (deadline > link->until) deadline = link->until;
    uint8_t pkt[259] = {1, (uint8_t)op, (uint8_t)(op >> 8), len};
    if (len) memcpy(pkt+4, params, len);
    int rc = bt_exact(link->fd, pkt, len+4, 1, deadline);
    if (rc < 0) return rc;
    for (int i=0; i<12; i++) {
        rc = bt_exact(link->fd, pkt, 1, 0, deadline);
        if (rc < 0) return rc;
        if (pkt[0] == 0xfd) { // Controller in-band wake indication.
            pkt[0] = 0xfc;
            rc = bt_exact(link->fd, pkt, 1, 1, deadline);
            if (rc < 0) return rc;
            continue;
        }
        if (pkt[0] == 0xfe || pkt[0] == 0xfc) continue;
        // On Rome 3.2 at 3 Mbaud the final patch transfer produced
        // 04 0e 04 01 00 00 00, one 80, then 04 ff 03 00 04 00.
        // Permit precisely that extra byte once. Still require the ACK.
        if (handoff && pkt[0]==0x80) {
            handoff=0;
            report("bt Rome patch preamble 0x80");
            continue;
        }
        if (pkt[0]!=4) return -EPROTO;
        rc = bt_exact(link->fd, pkt, 2, 0, deadline);
        if (rc < 0) return rc;
        unsigned code=pkt[0], n=pkt[1];
        rc = bt_exact(link->fd, pkt, n, 0, deadline);
        if (rc < 0) return rc;
        if (code == 0x10) { report("bt hardware error event"); return -EIO; }
        if (code == 0x0e) {
            if (n < 3) { report("bt short credit len=%u",n); return -EPROTO; }
            unsigned done = bt_le16(pkt+1);
            // A Rome EDL reply can have a trailing command-credit event.
            // It belongs to the preceding vendor transaction, carries
            // no standard return status and cannot acknowledge any TLV.
            if ((op==BT_EDL || op==0x0c03) && (done==BT_EDL || !done))
                continue;
            if (done != op || n < 4 || pkt[3]) {
                report("bt HCI completion expected=%04x got=%04x len=%u status=%x",
                       op,done,n,n>=4 ? pkt[3] : 0);
                return -EIO;
            }
            if (n != (unsigned)want + 4) return -EPROTO;
            if (want) memcpy(reply, pkt+4, want);
            return 0;
        }
        if (code == 0xff && op == BT_EDL) {
            if (n < 2 || pkt[0] != 0 || !len) {
                report("bt vendor event type=%02x len=%u",n ? pkt[0] : 0,n);
                return -EPROTO;
            }
            if (params[0] == 0x19 && (pkt[1] == 2 || pkt[1] == 0x19) &&
                want == 12 && n == 14) {
                memcpy(reply, pkt+2, 12);
                return 0;
            }
            if (params[0] == 0x1e && pkt[1] == 4 && n == 3) {
                if (pkt[2]) report("bt EDL transfer status=%02x",pkt[2]);
                return pkt[2] ? -EIO : 0;
            }
            report("bt EDL type=%x len=%u",pkt[1],n);
            return -EPROTO;
        }
        if (code==0xff && op!=BT_EDL) report("bt startup vendor len=%u",n);
        if (code == 0x0f && n && pkt[0]) {
            report("bt command status=%02x",pkt[0]);
            return -EIO;
        }
    }
    report("bt event budget exhausted opcode=%04x",op);
    return -EPROTO;
}

static int bt_command(struct bt_link *link, unsigned op, const uint8_t *params,
                      uint8_t len, uint8_t *reply, uint8_t want)
{
    return bt_exchange(link,op,params,len,reply,want,0);
}

static int bt_file(const char *path, void *buf, size_t cap)
{
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return -errno;
    size_t total=0;
    while (total < cap) {
        ssize_t n = read(fd, (uint8_t *)buf+total, cap-total);
        if (n == 0) break;
        if (n < 0) {
            if (errno == EINTR) continue;
            int e=errno;
            close(fd);
            return -e;
        }
        total += (size_t)n;
    }
    close(fd);
    return (int)total;
}

#if defined(PACIFIC_BT_LOCAL) && PACIFIC_BT_LOCAL
// A test Go may have no public address in the Rome controller at cold
// boot. Reuse only this board's original adapter identity from the private
// initramfs. Android storage and all persistent address data stay untouched.
static uint8_t bt_local[6];
static int bt_have_local(void)
{
    uint8_t in[7], zero[6]={0}, full[6]={255,255,255,255,255,255};
    if (bt_file("/bt-host",in,sizeof in)!=6 || !memcmp(in,zero,6) || !memcmp(in,full,6))
        return 0;
    memcpy(bt_local,in,sizeof bt_local);
    return 1;
}
#endif

// Discard the template's address. Match the selected UART speed,
// disabling in-band and deep sleep for this brief single-client session.
// Modifies an in-memory copy only. No flash, NVM-write or BD_ADDR command.
static int bt_config(uint8_t *buf, int bytes)
{
    if (bytes < 4 || buf[0] != 2 || (bt_le32(buf)>>8) != (unsigned)bytes-4)
        return -EINVAL;
    int out=4, uart=0, sleep_flag=0, address=0;
    for (int pos=4; pos < bytes;) {
        if (bytes - pos < 12) return -EINVAL;
        int id=(int)bt_le16(buf+pos), n=(int)bt_le16(buf+pos+2);
        if (n > bytes-pos-12) return -EINVAL;
        uint8_t *p=buf+pos+12;
        if (id == 17) {
            if (n < 3 || uart++) return -EINVAL;
            p[0] &= 0x7f;
#if defined(PACIFIC_BT_FAST) && PACIFIC_BT_FAST
            p[2] = 14; // QCA_BAUDRATE_3000000
#else
            p[2] = 0;
#endif
        } else if (id == 27) {
            if (n < 1 || sleep_flag++) return -EINVAL;
            p[0] &= 0xfe;
        }
        if (id == 2) {
            if (n != 6 || address++) return -EINVAL;
#if defined(PACIFIC_BT_LOCAL) && PACIFIC_BT_LOCAL
            memcpy(p,bt_local,sizeof bt_local);
#else
            pos+=n+12;
            continue;
#endif
        }
        memmove(buf+out, buf+pos, n+12);
        out += n+12;
        pos += n+12;
    }
    if (!uart || !sleep_flag || !address) return -EINVAL;
    buf[1] = (uint8_t)(out-4);
    buf[2] = (uint8_t)((out-4)>>8);
    buf[3] = (uint8_t)((out-4)>>16);
    return out;
}

static int bt_transfer(struct bt_link *link, const uint8_t *buf, int bytes)
{
    for (int pos=0; pos<bytes;) {
        int n = bytes-pos > 243 ? 243 : bytes-pos;
        uint8_t seg[245] = {0x1e, (uint8_t)n};
        memcpy(seg+2,buf+pos,n);
        int final_rome32 = buf[0]==1 && bytes==13208 && pos==13122 && n==86;
        int rc=bt_exchange(link,BT_EDL,seg,(uint8_t)(n+2),NULL,0,final_rome32);
        if (rc < 0) {
            report("bt TLV=%u offset=%d rc=%d",buf[0],pos,rc);
            return rc;
        }
        pos += n;
    }
    return 0;
}

#if defined(PACIFIC_BT_FAST) && PACIFIC_BT_FAST
// 115200 cannot carry the 250 Hz extended gamepad report stream. Use
// hci_qca.c's 3M command and settle interval before the first TLV.
static int bt_fast_uart(struct bt_link *link, const uint8_t version[12])
{
    uint8_t cmd[]={1,0x48,0xfc,1,14};
    struct termios t;
    if (tcgetattr(link->fd,&t)<0) return -errno;
    int rc=bt_exact(link->fd,cmd,sizeof cmd,1,bt_now()+300);
    if (rc<0) return rc;
    usleep(300000);
    if (cfsetispeed(&t,B3000000) || cfsetospeed(&t,B3000000) ||
        tcsetattr(link->fd,TCSANOW,&t) || tcflush(link->fd,TCIOFLUSH)) return -errno;
    uint8_t req=0x19, again[12];
    rc=bt_command(link,BT_EDL,&req,1,again,sizeof again);
    if (rc<0) return rc;
    return memcmp(again,version,sizeof again) ? -EPROTO : 0;
}
#endif

static int bt_bootstrap(struct bt_link *link)
{
    const uint8_t req=0x19;
    uint8_t version[12];
    int rc = bt_command(link, BT_EDL, &req, 1, version, sizeof version);
    if (rc < 0) {
        int bits=0;
        ioctl(link->fd, TIOCMGET, &bits);
        report("bt H4 ROM request rc=%d CTS=%d",rc,!!(bits & TIOCM_CTS));
        return rc;
    }
    unsigned product=bt_le32(version), rom=bt_le16(version+6);
    report("bt H4 product=%x patch=%04x rom=%04x soc=%08x",product,
           bt_le16(version+4),rom,bt_le32(version+8));
    if (product != 8 || (rom != 0x302 && rom != 0x300)) return -ENOTSUP;
    static uint8_t patch[65585], config[1961];
    int pn=bt_file(rom==0x302 ? "/lib/firmware/rampatch_tlv_3.2.tlv" :
                                 "/lib/firmware/rampatch_tlv_3.0.tlv",patch,sizeof patch);
    int cn=bt_file(rom==0x302 ? "/lib/firmware/nvm_tlv_3.2.bin" :
                                 "/lib/firmware/nvm_tlv_3.0.bin",config,sizeof config);
    if (pn != (rom==0x302 ? 13208 : 65584) || cn != (rom==0x302 ? 1960 : 1929) ||
        patch[0]!=1 || (bt_le32(patch)>>8)!=(unsigned)pn-4 ||
        bt_le16(patch+16)!=product || bt_le16(patch+18)!=rom || patch[14] != 0) {
        report("bt firmware mismatch patch_bytes=%d config_bytes=%d",pn,cn);
        return -EINVAL;
    }
    cn=bt_config(config,cn);
    if (cn < 0) return cn;
#if defined(PACIFIC_BT_FAST) && PACIFIC_BT_FAST
    rc=bt_fast_uart(link,version);
    report("bt UART 3000000 verify rc=%d",rc);
    if (rc<0) return rc;
#endif
    rc=bt_transfer(link,patch,pn);
    if (rc < 0) return rc;
    report("bt patch TLV accepted revision=%04x bytes=%d",bt_le16(patch+20),pn);
    usleep(10000);
    rc=bt_transfer(link,config,cn);
    if (rc < 0) return rc;
    report("bt volatile config accepted bytes=%d",cn);
    usleep(10000);
    rc=bt_command(link,0x0c03,NULL,0,NULL,0);
    if (rc < 0) { report("bt HCI reset rc=%d",rc); return rc; }
    uint8_t local[8], features[8], sizes[7];
    rc=bt_command(link,0x1001,NULL,0,local,sizeof local);
    if (rc < 0) return rc;
    report("bt HCI reset OK version=%u revision=%04x manufacturer=%u lmp=%04x",
           local[0],bt_le16(local+1),bt_le16(local+4),bt_le16(local+6));
    rc=bt_command(link,0x1003,NULL,0,features,sizeof features);
    if (rc < 0) return rc;
    rc=bt_command(link,0x1005,NULL,0,sizes,sizeof sizes);
    if (rc < 0) return rc;
    report("bt BR/EDR=%d LE=%d SSP=%d ACL bytes=%u credits=%u",
           !(features[4]&0x20),!!(features[4]&0x40),!!(features[6]&0x08),
           bt_le16(sizes),bt_le16(sizes+3));
    if ((features[4]&0x20) || !bt_le16(sizes) || !bt_le16(sizes+3)) return -EIO;
    return 0;
}

static int bt_power(const char *path, char value)
{
    int fd=open(path,O_WRONLY|O_CLOEXEC);
    if (fd < 0) return -errno;
    int rc = write(fd,&value,1) == 1 ? 0 : -EIO;
    close(fd);
    char state[8];
    if (!rc && (bt_file(path,state,sizeof state)<1 || state[0]!=value)) rc=-EIO;
    return rc;
}

static int bt_radio(char *path, size_t cap)
{
    for (int i=0;i<16;i++) {
        char name[64];
        snprintf(path,cap,"/sys/class/rfkill/rfkill%d/name",i);
        if (bt_file(path,name,sizeof name)!=9 || memcmp(name,"bt_power\n",9)) continue;
        snprintf(path,cap,"/sys/class/rfkill/rfkill%d/type",i);
        if (bt_file(path,name,sizeof name)!=10 || memcmp(name,"bluetooth\n",10)) continue;
        snprintf(path,cap,"/sys/class/rfkill/rfkill%d/state",i);
        if (bt_file(path,name,sizeof name)<1 || name[0]!='0') return -EBUSY;
        return i;
    }
    return -ENODEV;
}

static int bt_open_uart(void)
{
    char pair[32]={0};
    int n=bt_file("/sys/class/tty/ttyHS0/dev",pair,sizeof pair-1);
    int maj=0,min=0;
    if (n<=0 || sscanf(pair,"%d:%d",&maj,&min)!=2 || maj<=0 || min<0) return -ENODEV;
    dev_t num=makedev(maj,min);
    const char *path="/dev/ttyHS0";
    if (mknod(path,S_IFCHR|0600,num)<0 && errno!=EEXIST) return -errno;
    struct stat st;
    if (lstat(path,&st) || !S_ISCHR(st.st_mode) || st.st_rdev!=num) return -ENODEV;
    int fd=open(path,O_RDWR|O_NOCTTY|O_NONBLOCK|O_CLOEXEC|O_NOFOLLOW);
    if (fd<0) return -errno;
    return fd;
}

#if defined(PACIFIC_BT_MGMT) && PACIFIC_BT_MGMT
#include "probe-bt-mgmt.h"
#endif

#if defined(PACIFIC_BT_SCAN) && PACIFIC_BT_SCAN
static int bt_discover(struct bt_link *);
#endif

static int bt_probe_controller(const uint8_t *peer)
{
    (void)peer;
#if defined(PACIFIC_BT_LOCAL) && PACIFIC_BT_LOCAL
    if (!bt_have_local() || (peer && !memcmp(bt_local,peer,6))) {
        report("bt missing or invalid private adapter identity");
        return -EINVAL;
    }
#endif
    char path[80];
    int radio=bt_radio(path,sizeof path);
    if (radio<0) { report("bt rfkill unavailable or busy rc=%d",radio); return radio; }
    int fd=-1, vote=0;
    int rc=bt_power(path,'1');
    if (rc<0) { report("bt power on rc=%d",rc); goto done; }
    usleep(100000);
    fd=bt_open_uart();
    if (fd<0) { rc=fd; report("bt ttyHS0 rc=%d",rc); goto done; }
    if (ioctl(fd,BT_HS_ON,0)<0) { rc=-errno; report("bt clock rc=%d",rc); goto done; }
    vote=1;
    struct termios t;
    if (tcgetattr(fd,&t)) { rc=-errno; goto done; }
    t.c_iflag=t.c_oflag=t.c_lflag=0;
    t.c_cflag=CS8|CLOCAL|CREAD|CRTSCTS;
    t.c_cc[VMIN]=1;
    t.c_cc[VTIME]=0;
    if (cfsetispeed(&t,B115200) || cfsetospeed(&t,B115200) ||
        tcsetattr(fd,TCSANOW,&t) || tcflush(fd,TCIOFLUSH)) {
        rc=-errno;
        goto done;
    }
    report("bt rfkill=%d ttyHS0 115200 RTS/CTS",radio);
    struct bt_link link={fd,bt_now()+10000};
    rc=bt_bootstrap(&link);
#if defined(PACIFIC_BT_SCAN) && PACIFIC_BT_SCAN
    if (!rc) {
        link.until=bt_now()+11500;
        rc=bt_discover(&link);
    }
#endif
#if defined(PACIFIC_BT_MGMT) && PACIFIC_BT_MGMT
    if (!rc) {
        uint8_t address[6];
        rc=bt_command(&link,0x1009,NULL,0,address,sizeof address);
        if (!rc && !bt_valid_address(address)) rc=-EADDRNOTAVAIL;
#if defined(PACIFIC_BT_LOCAL) && PACIFIC_BT_LOCAL
        if (!rc && memcmp(address,bt_local,6)) rc=-EADDRNOTAVAIL;
#endif
        report("bt controller address validation rc=%d",rc);
        if (!rc) rc=bt_linux_handoff(fd,peer);
    }
#endif
done:
    if (vote && ioctl(fd,BT_HS_OFF,0)<0) report("bt clock release rc=%d",-errno);
    if (fd>=0) close(fd);
    int off=bt_power(path,'0');
    report("bt controller rc=%d power-off=%d",rc,off);
    return rc ? rc : off;
}

static inline __attribute__((unused)) void probe_bt(void)
{
    bt_probe_controller(NULL);
}

#if defined(PACIFIC_BT_MGMT) && PACIFIC_BT_MGMT
static inline __attribute__((unused)) void probe_bt_pair(const uint8_t peer[6])
{
    if (!bt_valid_address(peer)) {
        report("bt invalid pinned peer");
        return;
    }
    bt_probe_controller(peer);
}
#endif
