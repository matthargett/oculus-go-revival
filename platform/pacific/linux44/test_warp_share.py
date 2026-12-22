"""Test work accounting, clock selection and expiry on the actual C patch."""
from pathlib import Path
import subprocess
import tempfile
import unittest

from test_warp_deadline import PRELUDE


class TestShare(unittest.TestCase):
    def test_governor(self):
        here = Path(__file__).parent
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            header = root / "drivers/devfreq/pacific_warp.h"
            header.parent.mkdir(parents=True)
            diff = (here / "warp-deadline.patch").read_text()
            header.write_text("".join(line[1:] for line in
                diff.split("+++ b/drivers/devfreq/pacific_warp.h\n")[1].splitlines(True)
                if line.startswith("+")))
            patch = (here / "warp-share.patch").read_text()
            delta = "--- a/drivers/devfreq/pacific_warp.h\n"
            subprocess.run(["patch", "-f", "-F0", "-p1"], cwd=root, check=True,
                           input=delta + patch.split(delta)[1], text=True)
            prelude = PRELUDE.split("static unsigned int opp")[0]
            exe = root / "share"
            subprocess.run(["cc", "-std=c99", "-Wall", "-Werror", "-x", "c",
                            "-", "-o", exe], input=prelude + header.read_text() + TEST,
                           text=True, check=True)
            subprocess.run([exe], check=True)


TEST = r"""
int main(void) {
    struct warp_predictor p = {0};
    unsigned int opp[] = {652800000, 560000000, 401800000, 315000000};
    u64 hint[3] = {6500000, 0, 13888889};
    assert(!warp_parse("0 0 0", 5, hint));
    hint[0] = 6500000;
    hint[2] = 13888889;
    warp_account(&p, 50000, 50000);
    assert(!p.shared);
    assert(!warp_hint(&p, 0, hint, opp, 4));
    p.sampled_hz = 510000000;
    hint[1] = 3800000;
    warp_account(&p, 49999, 23999);
    assert(!p.shared);
    warp_account(&p, 1, 1);
    assert(p.shared);
    assert(!warp_hint(&p, 1, hint, opp, 4));
    assert(p.hz == 652800000 && p.budget_ns == hint[2]/5);
    warp_account(&p, 50000, 21000);
    assert(p.shared);
    warp_account(&p, 50000, 18000);
    assert(!p.shared);
    assert(!warp_hint(&p, 2, hint, opp, 4));
    assert(p.hz == 401800000 && p.budget_ns > 6000000);
    warp_account(&p, 50000, 9999999999ULL);
    assert(p.shared);
    warp_account(&p, 100001, 100000);
    assert(!p.shared);
    warp_account(&p, 50000, 50000);
    assert(!warp_live(&p, p.until));
    hint[0] = 106500000;
    assert(!warp_hint(&p, 100000000, hint, opp, 4));
    assert(!p.shared && !p.work && !p.hz);
    warp_account(&p, 50000, 50000);
    p.sampled_hz = 315000000;
    hint[1] = 2000000;
    assert(!warp_hint(&p, 100000001, hint, opp, 4));
    assert(p.shared && p.hz == 315000000);
    hint[0] = hint[1] = hint[2] = 0;
    assert(!warp_hint(&p, 100000002, hint, opp, 4));
    assert(!p.shared && !p.until && !p.hz);
    return 0;
}
"""
