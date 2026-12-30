// SPDX-License-Identifier: MIT
// Host check of ../pacific_sim_mode.h without Monado: what counts as a mode,
// which source wins at start, that a poll reads that source alone and that
// an invalid source never changes the held value, and what one poll of the
// file costs here.
// Argument: an empty scratch directory.
#include "pacific_sim_mode.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <csignal>
#include <cstring>
#include <grp.h>
#include <string>
#include <sys/stat.h>
#include <sys/vfs.h>
#include <sys/wait.h>
#include <time.h>
#include <vector>

using namespace pacific_sim_mode;

static int failures;
#define CHECK(cond, ...) \
    do { \
        if (!(cond)) { \
            ++failures; \
            printf("FAIL %s:%d %s: ", __FILE__, __LINE__, #cond); \
            printf(__VA_ARGS__); \
            printf("\n"); \
        } \
    } while (0)

static void put(const std::string &name, const std::string &content) {
    FILE *f = fopen(name.c_str(), "w");
    if (!f || fwrite(content.data(), 1, content.size(), f) != content.size() || fclose(f)) exit(2);
}
static int64_t monotonic() {
    timespec ts{};
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return int64_t(ts.tv_sec) * 1000000000 + ts.tv_nsec;
}
struct Cost {
    long median, high;
};
template <typename F> static Cost cost(F call) {
    std::vector<long> ns(200000);
    for (long &n : ns) {
        const int64_t before = monotonic();
        call();
        n = long(monotonic() - before);
    }
    std::sort(ns.begin(), ns.end());
    return {ns[ns.size() / 2], ns[ns.size() * 99 / 100]};
}

int main(int argc, char **argv) {
    if (argc < 2) return 2;
    const std::string dir = argv[1], file = dir + "/sim-mode", property = dir + "/property";
    const char *f = file.c_str();
    unsetenv("PACIFIC_SIM_PROPERTY");

    // What a value is. The same rule for the property and for the file's content.
    CHECK(top == 1023, "the largest value is %d", top);
    for (int i = 0; i <= top; ++i) {
        const std::string s = std::to_string(i);
        CHECK(parse(s.data(), long(s.size())) == i, "%d", i);
    }
    // Up to four digits, so zeros in front are taken while the length allows.
    CHECK(parse("00", 2) == 0 && parse("07", 2) == 7 && parse("015", 3) == 15 && parse("0146", 4) == 146 &&
              parse("0000", 4) == 0, "leading zeros");
    for (const char *bad : {"", "1024", "1030", "2000", "9999", "00015", "01023", "10230", "1a", "a1", "-1", "+1", " 1",
                            "1 ", "1\n", "1.", "0x1", "146 ", "14 6"})
        CHECK(parse(bad, long(strlen(bad))) == -1, "'%s'", bad);

    // What a file gives, and why not.
    int why = 7;
    CHECK(fromFile(f, &why) == -1 && why == ENOENT, "missing file, why %d", why);
    struct {
        const char *content;
        int value;
    } const contents[] = {{"0", 0},        {"0\n", 0},      {"7", 7},         {"7\n", 7},          {"15", 15},
                          {"15\n", 15},    {"16\n", 16},    {"18\n", 18},    {"146", 146},        {"146\n", 146},
                          {"1023", 1023},  {"1023\n", 1023}, {"007\n", 7},   {"0146\n", 146},     {"", -1},
                          {"\n", -1},      {"1024\n", -1},  {"1024", -1},    {"00007\n", -1},     {"7\n\n", -1},
                          {"7\r\n", -1},   {"7 \n", -1},    {" 7\n", -1},    {"abc\n", -1},       {"-1\n", -1},
                          {"7\n8\n", -1},  {"1\n5", -1},    {"14\n6\n", -1}, {"000000000000001", -1},
                          {"0000000000000001", -1},         {"7\n                                  ", -1}};
    for (const auto &c : contents) {
        put(file, c.content);
        const int got = fromFile(f, &why);
        CHECK(got == c.value && why == (c.value < 0 ? -1 : 0), "content '%s' gave %d, why %d", c.content, got, why);
    }
    put(file, std::string("7\0", 2));
    CHECK(fromFile(f) == -1, "a NUL after the digit");
    unlink(f);
    CHECK(!mkdir(f, 0755) && fromFile(f, &why) == -1 && why == EISDIR, "a directory, why %d", why);
    rmdir(f);
    put(property, "7\n");
    CHECK(!symlink(property.c_str(), f) && fromFile(f, &why) == -1 && why == ELOOP, "a symbolic link, why %d", why);
    unlink(f);
    // A FIFO must not hold the caller: without a writer the read ends at once.
    const int64_t before = monotonic();
    CHECK(!mkfifo(f, 0644) && fromFile(f, &why) == -1, "a FIFO, why %d", why);
    CHECK(monotonic() - before < 100000000, "a FIFO held the reader");
    unlink(f);
    // Unreadable. Root reads through any mode, so as root the read is made by a child without privileges.
    put(file, "7\n");
    chmod(f, 0);
    if (geteuid() == 0) {
        const pid_t child = fork();
        if (!child) {
            if (setgroups(0, nullptr) || setgid(65534) || setuid(65534)) _exit(3);
            _exit(fromFile(f, &why) == -1 && why == EACCES ? 0 : 1);
        }
        int status = -1;
        waitpid(child, &status, 0);
        CHECK(WIFEXITED(status) && WEXITSTATUS(status) == 0, "unreadable file as another user, status %x", status);
    } else {
        CHECK(fromFile(f, &why) == -1 && why == EACCES, "unreadable file, why %d", why);
    }
    unlink(f);

    // Which source gives the mode at start: the file when both are valid.
    bool propertyValid = true;
    CHECK(atStart(f, &why, &propertyValid) == -1 && why == ENOENT && !propertyValid, "neither source");
    setenv("PACIFIC_SIM_PROPERTY", property.c_str(), 1);
    unlink(property.c_str());
    CHECK(atStart(f, nullptr, &propertyValid) == -1 && !propertyValid, "neither source, property named");
    put(property, "1024\n");
    put(file, "x\n");
    CHECK(atStart(f, &why, &propertyValid) == -1 && why == -1 && !propertyValid, "both malformed");
    put(file, "3\n");
    CHECK(atStart(f, &why, &propertyValid) == pack(FROM_FILE, 3) && !why && !propertyValid, "file alone");
    put(property, "4\n");
    CHECK(atStart(f, &why, &propertyValid) == pack(FROM_FILE, 3) && propertyValid, "both valid: the file wins");
    unlink(f);
    CHECK(atStart(f) == pack(FROM_PROPERTY, 4), "property alone");
    // The packed value keeps every mode apart from its source, and is never the -1 of no source.
    int unpacked = 0;
    for (int i = 0; i <= top; ++i) {
        for (const Source source : {FROM_FILE, FROM_PROPERTY}) {
            const int packed = pack(source, i);
            unpacked += packed >= 0 && modeOf(packed) == i && sourceOf(packed) == source;
        }
    }
    CHECK(unpacked == 2 * (top + 1), "packing: %d of %d values came back", unpacked, 2 * (top + 1));
    CHECK(pack(FROM_PROPERTY, 146) == (FROM_PROPERTY << 10 | 146), "the source is above ten bits of mode");
    put(file, "146\n");
    put(property, "1023\n");
    CHECK(atStart(f) == pack(FROM_FILE, 146), "both valid above 15: the file wins");
    unlink(f);
    CHECK(atStart(f) == pack(FROM_PROPERTY, 1023), "property alone at the largest value");

    // A poll, when the file gave the mode at start. The property is valid and different all the time, and
    // is not read: an empty or missing file must never show its value.
    int held = 3;
    put(file, "7\n");
    put(property, "4\n");
    CHECK((held = next(f, FROM_FILE, held)) == 7, "the file's value, got %d", held);
    put(property, "0\n");  // As the which-source check of SIM.md leaves the property.
    put(file, "");  // As a rewrite in place leaves the file for a moment.
    CHECK((held = next(f, FROM_FILE, held)) == 7, "empty file, property valid: the value stays, got %d", held);
    unlink(f);
    CHECK((held = next(f, FROM_FILE, held)) == 7, "file removed, property valid: the value stays, got %d", held);
    put(file, "1024\n");
    CHECK((held = next(f, FROM_FILE, held)) == 7, "file out of range, property valid: the value stays, got %d", held);
    unlink(property.c_str());
    CHECK((held = next(f, FROM_FILE, held)) == 7, "file out of range, no property: the value stays, got %d", held);
    put(file, "0\n");
    CHECK((held = next(f, FROM_FILE, held)) == 0, "file valid again, got %d", held);
    put(file, "146\n");
    CHECK((held = next(f, FROM_FILE, held)) == 146, "a value above 15, got %d", held);

    // A poll, when the property gave the mode at start. The file is valid and different, and is not read.
    held = 5;
    put(property, "5\n");
    put(file, "9\n");
    CHECK((held = next(f, FROM_PROPERTY, held)) == 5, "a file written later does not steer, got %d", held);
    put(property, "2\n");
    CHECK((held = next(f, FROM_PROPERTY, held)) == 2, "the property's value, got %d", held);
    put(property, "");
    CHECK((held = next(f, FROM_PROPERTY, held)) == 2, "property empty, file valid: the value stays, got %d", held);
    unlink(property.c_str());
    CHECK((held = next(f, FROM_PROPERTY, held)) == 2, "property gone, file valid: the value stays, got %d", held);
    put(property, "6\n");
    CHECK((held = next(f, FROM_PROPERTY, held)) == 6, "property valid again, got %d", held);
    put(property, "1024\n");
    CHECK((held = next(f, FROM_PROPERTY, held)) == 6, "property out of range: the value stays, got %d", held);
    put(property, "19\n");
    CHECK((held = next(f, FROM_PROPERTY, held)) == 19, "a value above 15, got %d", held);

    // The same as a race: a second process rewrites the file in place, 7 and 146 in turn, each as a truncation
    // and one write, while the property holds 0. No poll may give anything but 7 or 146: not the 0 of the
    // property, and not the 1 or 14 a reader would take from the first bytes of 146 if one write could be
    // read in part.
    put(file, "7\n");
    put(property, "0\n");
    const pid_t writer = fork();
    if (!writer) {
        for (int i = 0;; ++i) {
            const int fd = open(f, O_WRONLY | O_TRUNC);
            if (fd < 0) _exit(3);
            if (i & 1) usleep(100);  // Every other rewrite leaves the file empty for longer.
            if (write(fd, i & 2 ? "7\n" : "146\n", i & 2 ? 2 : 4) < 2) _exit(3);
            close(fd);
        }
    }
    long polls = 0, outside = 0, empty = 0, changes = 0;
    held = 7;
    for (const int64_t until = monotonic() + 300000000; monotonic() < until; ++polls) {
        empty += fromFile(f, &why) < 0 && why == -1;
        const int before = held;
        held = next(f, FROM_FILE, held);
        changes += held != before;
        outside += held != 7 && held != 146;
    }
    kill(writer, SIGKILL);
    int ended = 0;
    waitpid(writer, &ended, 0);
    printf("rewrite in place against %ld polls in 300 ms, property valid at 0: the file read empty %ld times, "
           "the mode changed %ld times, %ld polls outside 7 and 146\n", polls, empty, changes, outside);
    CHECK(WIFSIGNALED(ended), "the writer ended by itself, status %x", ended);
    CHECK(outside == 0 && polls > 1000 && changes > 0, "%ld of %ld polls left the written values, %ld changes", outside,
          polls, changes);
    unlink(property.c_str());
    unsetenv("PACIFIC_SIM_PROPERTY");

    // What one poll costs on this host and this file system. Each figure includes two clock readings.
    struct statfs fs {};
    statfs(dir.c_str(), &fs);
    put(file, "7\n");
    volatile int sink = 0;
    const Cost clock = cost([] {}), valid = cost([&] { sink = fromFile(f); });
    unlink(f);
    const Cost missing = cost([&] { sink = fromFile(f); });
    printf("poll cost over 200000 reads each, file system type 0x%lx: clock alone median %ld ns; valid file median "
           "%ld ns, 99th percentile %ld ns; missing file median %ld ns, 99th percentile %ld ns\n",
           (unsigned long)fs.f_type, clock.median, valid.median, valid.high, missing.median, missing.high);
    (void)sink;
    printf("%s mode_check failures=%d\n", failures ? "FAILED" : "PASSED", failures);
    return failures ? 1 : 0;
}
