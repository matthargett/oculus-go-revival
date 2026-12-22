"""Exercise the actual patched C code, without a kernel tree or headset."""
from pathlib import Path
import subprocess
from tempfile import TemporaryDirectory
import unittest


PRELUDE = r"""
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/types.h>

typedef unsigned long long u64;
typedef unsigned int u32;

static unsigned int opp[] = {
    652800000, 624000000, 560000000, 510000000, 401800000, 315000000,
    214000000, 133000000
};
struct profile {
    unsigned int *freq_table, max_state;
};
struct devfreq {
    int lock;
    struct profile *profile;
    unsigned long previous_freq;
};
struct device;
struct device_attribute;
static struct profile profile = {opp, sizeof(opp) / sizeof(*opp)};
static struct devfreq df = {0, &profile, 133000000};
static int update_devfreq(struct devfreq *dev);
static u64 now = 50000000000ULL;
static u64 ktime_get_ns(void) { return now; }
#define mutex_lock(p) assert((*p)++ == 0)
#define mutex_unlock(p) assert(--(*p) == 0)
static struct devfreq *to_devfreq(struct device *dev) { return &df; }
#define div_u64(n, d) ((n) / (d))
#define scnprintf snprintf
#define PAGE_SIZE 4096
"""

TESTS = r"""
#define PERIOD 13888888
static unsigned long stock = 133000000, cap = 652800000;
static int fail;

static int update_devfreq(struct devfreq *dev)
{
    unsigned long freq = stock;
    assert(dev == &df && df.lock == 1);
    if (fail)
        return -EIO;
    warp_target(&freq);
    df.previous_freq = freq > cap ? cap : freq;
    return 0;
}

static void retire(void)
{
    mutex_lock(&df.lock);
    assert(!update_devfreq(&df));
    mutex_unlock(&df.lock);
}

static ssize_t send(const char *s)
{
    ssize_t result = warp_deadline_store(NULL, NULL, s, strlen(s));
    assert(!df.lock);
    return result;
}

static void hint(u32 slack_ns, u32 duration_ns, int expected)
{
    char buf[64];
    int count = snprintf(buf, sizeof(buf), "%llu %u %u\n",
                         now + slack_ns, duration_ns, PERIOD);
    assert(send(buf) == (expected ? expected : count));
}

int main(void)
{
    char status[PAGE_SIZE];
    u64 until;
    retire();
    assert(df.previous_freq == stock);
    hint(6600000, 0, 0);
    assert(!warp.hz && !warp.kicks && warp.sampled_hz == stock);
    now += PERIOD;
    hint(6600000, 12649000, 0);
    assert(warp.hz == 315000000 && df.previous_freq == warp.hz);
    assert(warp.kicks == 1 && warp.raised == 1 && warp.hints == 2);
    until = warp.until;
    assert(send("") == -EINVAL);
    assert(send("-1 0 0") == -EINVAL);
    assert(send("18446744073709551616 0 0") == -ERANGE);
    assert(send("0  0 0") == -EINVAL);
    assert(send("0 0 0\nx") == -EINVAL);
    assert(send("50020000000 1 7999999") == -ERANGE);
    assert(send("50020000000 1 25000001") == -ERANGE);
    hint(0, 1, -ERANGE);
    hint(PERIOD + 1, 1, -ERANGE);
    hint(5000000, 100000001, -ERANGE);
    assert(warp.until == until && warp.rejected == 10);
    now += PERIOD;
    hint(6000000, 5590000, 0);
    assert(warp.hz == 315000000 && warp.kicks == 1);
    now += PERIOD;
    hint(10500000, 5590000, 0);
    assert(warp.hz == 214000000 && warp.kicks == 1);
    retire();
    assert(df.previous_freq == 214000000);
    stock = 652800000;
    retire();
    assert(df.previous_freq == stock);
    stock = 133000000;
    cap = 401800000;
    now += PERIOD;
    hint(4000000, 5590000, 0);
    assert(warp.hz == 510000000);
    retire();
    assert(df.previous_freq == cap);
    now = warp.until;
    retire();
    assert(!warp.hz && warp.expired == 1 && df.previous_freq == stock);
    assert(warp_deadline_show(NULL, NULL, status) > 0 && !df.lock);
    assert(strstr(status, "expired=1 ") && strstr(status, " hz=0 "));
    now += 4 * PERIOD;
    hint(6600000, 98000000, 0);
    assert(!warp.work && !warp.hz && warp.sampled_hz == stock);
    now += PERIOD;
    hint(1, 100000000, 0);
    assert(warp.hz == opp[0] && warp.budget_ns == PERIOD / 4);
    assert(df.previous_freq == cap && warp.sampled_hz == cap);
    assert(send("0 0 0") == 5 && warp.clears == 1);
    assert(!warp.until && !warp.hz && !warp.work && !warp.sampled_hz);
    retire();
    hint(6600000, 0, 0);
    now += PERIOD;
    fail = 1;
    hint(6600000, 12649000, -EIO);
    assert(!warp.until && !warp.hz && warp.errors == 1 && !warp.sampled_hz);
    return 0;
}
"""


class WarpDeadlineTest(unittest.TestCase):
    def test_predictor_and_sysfs(self):
        patch = Path(__file__).with_name("warp-deadline.patch").read_text()
        # Reconstruct the post-image of the two added sections, retaining
        # unchanged lines that diff matched across function boundaries.
        source = "\n".join(line[1:] for line in patch.splitlines()
                           if line.startswith((" ", "+")))
        header = source.split("++ b/drivers/devfreq/pacific_warp.h\n")[1]
        start = source.index("static struct warp_predictor warp;")
        end = source.index("static DEVICE_ATTR(warp_deadline,")
        with TemporaryDirectory() as folder:
            exe = Path(folder) / "test"
            subprocess.run(["cc", "-std=c99", "-Wall", "-Wextra", "-Werror",
                            "-Wno-unused-parameter", "-x", "c", "-", "-o", exe],
                           input="\n".join([PRELUDE, header, source[start:end], TESTS]),
                           text=True, check=True)
            subprocess.run([exe], check=True)


if __name__ == "__main__":
    unittest.main()
