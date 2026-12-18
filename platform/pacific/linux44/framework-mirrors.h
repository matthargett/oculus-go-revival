// SPDX-License-Identifier: GPL-2.0-only
// Same bind sources used by the donor's init.rc. All live on the guest tmpfs.
static void app_mirrors(void) {
    check(!mount("tmpfs","/data_mirror","tmpfs",MS_NOSUID|MS_NODEV|MS_NOEXEC,
                 "mode=0700,uid=0,gid=1000,size=4m"));
    private_dir("/data/data",0771,1000,1000);
    check(!mount("/data/data","/data/user/0",NULL,MS_BIND,0));
    private_dir("/data_mirror/data_ce",0700,0,0);
    private_dir("/data_mirror/data_de",0700,0,0);
    private_dir("/data_mirror/misc_ce",0700,0,0);
    private_dir("/data_mirror/misc_de",0700,0,0);
    const char *pairs[][2] = {
        {"/data/user", "/data_mirror/data_ce/null"},
        {"/data/user_de", "/data_mirror/data_de/null"},
        {"/data/misc_ce", "/data_mirror/misc_ce/null"},
        {"/data/misc_de", "/data_mirror/misc_de/null"},
        {"/data/misc/profiles/cur", "/data_mirror/cur_profiles"},
        {"/data/misc/profiles/ref", "/data_mirror/ref_profiles"},
    };
    for (size_t i=0;i<sizeof(pairs)/sizeof(*pairs);++i) {
        private_dir(pairs[i][1],0700,0,0);
        check(!mount(pairs[i][0],pairs[i][1],NULL,MS_BIND|MS_REC,0));
    }
    // Empty storage roots, no physical volumes or exposed media.
    private_dir("/mnt/installer",0755,0,0);
    private_dir("/mnt/androidwritable",0755,0,0);
    private_dir("/mnt/pass_through",0755,0,0);
    private_dir("/mnt/user/0",0755,0,0);
    private_dir("/mnt/installer/0",0755,0,0);
    private_dir("/mnt/androidwritable/0",0755,0,0);
    private_dir("/mnt/pass_through/0",0755,0,0);
    check(!mount("/mnt/user/0","/storage",NULL,MS_BIND|MS_REC,0));
}
