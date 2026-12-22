// SPDX-License-Identifier: GPL-2.0-only
// Include after framework-allocator.h and before framework-zygote.h.
// Read-only, separately sealed software audio HAL for this one RAM guest.
#pragma once

static void sound_mount(void) {
#if TEST_SOFTWARE_MEDIA
    const size_t size=11878400;
    int fd=stage("/data/local/tmp/sound32.sqfs",size,
        "28c11abc486ce032c6725af93e30be7c06ba8c5120ca68c5af95552e06528a6c");
#else
    const size_t size=1028096;
    int fd=stage("/data/local/tmp/sound32.sqfs",size,
        "4eb4e8ac2bc0ee998c290c34b2e3d8930273a119998a245fe2221d95f55450d2");
#endif
    check(fd>=0);
    // 0..33 are framework, APEX and display. 34..65 are reserved for apexd.
    mount_loop(fd,ROOT "/odm","squashfs",66,0,size);
    close(fd);
    // The 64-bit policy reader uses /vendor/etc. Restore the two existing
    // directories from the sealed display volume over the policy placeholders.
    check(!mount(ROOT "/odm/policy",ROOT "/vendor/etc",NULL,MS_BIND,0));
    check(!mount("/mnt/graphics/vendor/etc/vintf",ROOT "/vendor/etc/vintf",NULL,MS_BIND,0));
    check(!mount("/mnt/graphics/vendor/etc/selinux",ROOT "/vendor/etc/selinux",NULL,MS_BIND,0));
    check(!access(ROOT "/odm/etc/vintf/manifest.xml",R_OK));
    check(!access(ROOT "/vendor/etc/vintf/manifest.xml",R_OK));
    check(!access(ROOT "/vendor/etc/audio_policy_configuration.xml",R_OK));
    logmsg("sound32 ODM audio HIDL 5.0 mounted, default and submix only\n");
}

static void start_sound_hal(void) {
    const char *service="/odm/bin/hw/android.hardware.audio.service.m1s1";
    const char *linker="/apex/com.android.runtime/bin/linker";
    check(!access(service,X_OK) && !access(linker,X_OK));
    struct stat st;
    check(lstat("/dev/snd",&st)<0 && errno==ENOENT);
    pid_t p=fork();
    check(p>=0);
    if (!p) {
        // AID_AUDIOSERVER. No additional groups, capabilities or PCM devices.
        if (setgroups(0,NULL) || setgid(1041) || setuid(1041) ||
            prctl(PR_SET_NO_NEW_PRIVS,1UL,0UL,0UL,0UL)) _exit(6);
        clearenv();
        setenv("ANDROID_ROOT","/system",1);
        setenv("ANDROID_DATA","/data",1);
        // Also cover direct-linker builds that resolve the interpreter path
        // instead of the target when selecting an ld.config.txt section.
        setenv("LD_LIBRARY_PATH","/odm/lib:/odm/lib/hw:/apex/com.android.vndk.current/lib:"
               "/odm/system/lib:/apex/com.android.runtime/lib/bionic",1);
        int nullfd=open("/dev/null",O_RDWR);
        if (nullfd<0) _exit(7);
        for (int i=0;i<3;i++) if (dup2(nullfd,i)<0) _exit(7);
        for (int i=3;i<1024;i++) close(i);
        execl(linker,linker,service,(char*)NULL);
        _exit(127);
    }
    usleep(1200000);
    int status=0;
    if (waitpid(p,&status,WNOHANG)) logmsg("sound32 HAL exited status=%d\n",status);
    else logmsg("sound32 HAL pid=%d\n",p);
}
