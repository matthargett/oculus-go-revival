#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Simulate services, classpath and DEX process in an isolated host shell."""
import os
from pathlib import Path
import subprocess
from tempfile import TemporaryDirectory

src = Path(__file__).with_name('run').read_text()
for old, new in [
    ('export PATH=/system/bin', ''),
    ('/system/bin/toybox', 'toybox'),
    ('/apex/com.android.sdkext/bin/derive_classpath', 'classpath'),
    ('/system/bin/app_process64', 'app'),
    ('/data/local/tmp', './tmp'),
    ('/odm/lib/hw/', './'),
    ('/dev/snd', './snd'),
    ('/dev/block/bootdevice', './bootdev'),
]:
    src = src.replace(old, new)
if os.getuid() == 0:
    # The simulated guest never has the host's root DAC override.
    src = src.replace('[ ! -w "$CLASSPATH" ]', 'true')
helper = r"""
getprop() { echo 34; }
cmd() {
    case "$1 $2" in
        'package resolve-activity') echo "$mocked" ;;
        'activity get-current-user') echo 0 ;;
        'activity start')
            test ! -e launch || exit 1
            echo "$*" >launch
            echo 'Status: ok' ;;
        *) exit 1 ;;
    esac
}
classpath() { printf 'export BOOTCLASSPATH a\nexport DEX2OATBOOTCLASSPATH b\n' >"$1"; }
app() {
    test "$active" = yes || return 16
    for f; do true; done
    touch "$f"
    for count in 1 2 3 4 5 6 7 8 9 10; do
        test -s launch && return 0
        sleep .1
    done
    return 1
}
toybox() {
    case "$1" in
        id) echo "$uid" ;;
        uname) echo "$kernel" ;;
        timeout) shift 4; "$@" ;;
        sleep) sleep .05 ;;
        *) "$@" ;;
    esac
}
"""
with TemporaryDirectory() as home:
    root = Path(home)
    (root/'tmp/apptest').mkdir(parents=True)
    (root/'tmp/loop.dex').touch(mode=0o444)
    for f in ['audio.r_submix.default.so', 'audio.primary.default.so']:
        (root/f).touch()

    def run(status, kernel='4.4.302-pacific', uid='2000',
            mocked='org.gorevival.cinema14/.Cinema', active='yes'):
        launch = root/'launch'
        if launch.exists():
            launch.unlink()
        env = dict(os.environ, uid=uid, kernel=kernel, mocked=mocked, active=active)
        p = subprocess.run(['sh', '-c', helper+src], cwd=root, env=env,
                           timeout=6, capture_output=True, text=True)
        assert p.returncode == status, (status, p.returncode, p.stdout, p.stderr)
        if status:
            assert not launch.exists()
        else:
            assert launch.read_text().strip() == ('activity start -W --user 0 '
                '-a android.intent.action.MAIN -c android.intent.category.LAUNCHER -n '+mocked)
        assert not list((root/'tmp').glob('movie-*'))

    run(0)
    run(0, mocked='org.gorevival.cinema14/org.gorevival.cinema14.Cinema')
    run(5, mocked='org.other/.Other')
    run(3, kernel='3.18.31')
    run(3, uid='0')
    run(8, active='no')
    (root/'snd').touch()
    run(4)
    (root/'snd').unlink()
    (root/'audio.primary.default.so').unlink()
    run(4)
    print('PASS launcher readiness, activity, HAL, kernel, UID, process failure and cleanup')
