// SPDX-License-Identifier: GPL-2.0-only
// Read only the three ASoC component lists on a card-disabled RAM boot.
// Never inspect codec registers, enumerate other debugfs files or open a PCM.
static int asoc_inventory_list(const char *file, const char *kind)
{
    // The diagnostic kernel expands only the DAI list reader to four pages.
    size_t capacity = !strcmp(kind, "dais") ? 16384 : 4096;
    char data[16385];
    int fd = open(file, O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
    if (fd < 0) return -errno;
    ssize_t n = read(fd, data, capacity);
    int rc = n < 0 ? -errno : 0;
    close(fd);
    if (rc < 0) return rc;
    // Never infer
    // absence from a possibly truncated, empty or malformed list.
    if (!n || (size_t)n >= capacity || data[n-1] != '\n') {
        report("asoc %s incomplete bytes=%zd", kind, n);
        return -EOVERFLOW;
    }
    data[n] = 0;
    int count = 0;
    for (ssize_t i=0; i<n; ++i) {
        if (data[i] == '\n') {
            count++;
            data[i] = '|';
        } else if (data[i] < 32 || data[i] > 126 || data[i] == '|') {
            return -EPROTO;
        }
    }
    // Fixed lengths permit a host to reject missing pstore lines.
    report("asoc %s count=%d bytes=%zd", kind, count, n);
    for (ssize_t i=0; i<n; i+=300)
        report("asoc %s offset=%zd names=%.300s", kind, i, data+i);
    return 0;
}

static int asoc_inventory(void)
{
    const char *root = "/sys/kernel/debug";
    if (mount("debugfs", root, "debugfs",
              MS_RDONLY | MS_NODEV | MS_NOEXEC | MS_NOSUID, NULL)) return -errno;
    int dais = asoc_inventory_list("/sys/kernel/debug/asoc/dais", "dais");
    int codecs = asoc_inventory_list("/sys/kernel/debug/asoc/codecs", "codecs");
    int platforms = asoc_inventory_list("/sys/kernel/debug/asoc/platforms", "platforms");
    if (umount(root)) return -errno;
    return dais ? dais : codecs ? codecs : platforms;
}
