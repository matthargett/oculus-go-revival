#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Run the launcher decision code against a disposable simulated shell."""
from pathlib import Path
from tempfile import TemporaryDirectory
import os
import subprocess
import unittest

# Replace only the guest boot checks, executable locations and probe selector.
src = Path(__file__).with_name("launcher-probe").read_text()
src = src.replace("export PATH=/system/bin","").replace("op=select","op=$1")
src = src.replace("t=/system/bin/toybox","t=toybox")
src = src.replace("/data/local/tmp/apptest","./apptest").replace("/dev/block/bootdevice","./forbidden")
tools = r"""
getprop() { echo 34; }
toybox() {
    case "$1" in
        id) echo 2000 ;;
        uname) echo "${KERNEL_TEST}" ;;
        timeout) shift 4; "$@" ;;
        sleep) ;;
        grep|head|tail) command "$@" ;;
        *) exit 90 ;;
    esac
}
dumpsys() {
    case "$1" in
        power) echo "  mWakefulness=$(cat power)" ;;
        window) test "$2" = displays || exit 92; echo "  mCurrentFocus=Window{aa u0 $FOCUS/Activity}" ;;
        *) exit 91 ;;
    esac
}
cmd() {
    case "$1 $2" in
        "activity get-current-user") echo 0 ;;
        "input keyevent") test "$3" = 224 && echo Awake >power ;;
        "settings --user")
            test "$3" = 0 && test "$5 $6" = "system screen_off_timeout" || exit 92
            case "$4" in
                get) cat timeout ;;
                put) echo "$7" >timeout ;;
                *) exit 93 ;;
            esac ;;
        "package resolve-activity") echo "$RESOLVED" ;;
        "activity start") echo "$*" >start ;;
        *) exit 94 ;;
    esac
}
"""
class Launcher(unittest.TestCase):
    def setUp(self):
        d=TemporaryDirectory()
        self.addCleanup(d.cleanup)
        self.base=Path(d.name)
        (self.base/"apptest").mkdir()
        (self.base/"power").write_text("Awake")
        (self.base/"timeout").write_text("60000")

    def check(self,op,expected=0,package="",focus=None,kernel="4.4.302-pacific"):
        result=subprocess.run(["sh","-s","--",op],input=tools+src,cwd=self.base,text=True,
            env={**os.environ,"RESOLVED":package+"/.Test","FOCUS":focus or package,
                 "KERNEL_TEST":kernel},capture_output=True)
        self.assertEqual(result.returncode,expected,result.stdout+result.stderr)

    def test_main(self):
        for tag in ("gles","vulkan","dawn","cinema"):
            pkg="org.gorevival.cinema14" if tag=="cinema" else "org.gorevival.xr14."+tag
            self.check(tag,package=pkg)
            self.assertEqual((self.base/"start").read_text().strip(),
                "activity start -W --user 0 -a android.intent.action.MAIN "
                "-c android.intent.category.LAUNCHER -n "+pkg+"/.Test")

    def test_rejections(self):
        self.check("gles",5,package="org.gorevival.xr14.dawn")
        self.check("gles",6,package="org.gorevival.xr14.gles",focus="com.android.launcher3")
        self.check("film",2)
        self.check("prepare",1,kernel="3.18.31")
        (self.base/"forbidden").touch()
        self.check("prepare",1)
        self.assertEqual((self.base/"timeout").read_text(),"60000")

    def test_sleep(self):
        (self.base/"power").write_text("Asleep")
        self.check("cinema",4)
        self.check("prepare")
        self.assertEqual((self.base/"timeout").read_text().strip(),"300000")
        self.check("restore")
        self.assertEqual((self.base/"timeout").read_text().strip(),"60000")
        (self.base/"timeout").write_text("2000")
        self.check("prepare",3)
        self.assertEqual((self.base/"timeout").read_text(),"2000")

if __name__ == "__main__":
    unittest.main()
