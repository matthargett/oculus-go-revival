#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Inject the trigger and copy-only timing data into a generated test script."""
import pathlib,sys
p=pathlib.Path(sys.argv[1])
m=sys.argv[2]
assert m in {'ref','boost'}
s=p.read_text()
assert 'mode=vulkan' in s
line='echo "BEGIN_PMU"'
assert s.count(line)==1
s=s.replace(line,line+'''
focus=$(dumpsys window displays | $t grep 'mCurrentFocus='|$t head -1)
echo "$focus"
case "$focus" in
 *"org.gorevival.xr14.vulkan/"*)
  if [ -e /data/local/tmp/prism-pad-log ];then
    $t touch /data/local/tmp/prism-run-'''+m+'''
  else
    # An unavailable virtual device is not a reason to skip measuring
    # Android dispatch. The framework event source identifies this fallback.
    echo FRAMEWORK_GAMEPAD
    (for n in $($t seq 1 32);do
       cmd input gamepad keyevent 22
       $t sleep 0.32
       cmd input gamepad keyevent 21
       $t sleep 0.40
    done) &
  fi;;
 *) echo XR_PAD_NOT_FOCUSED;;
esac''')
s+='\nif [ -e /data/local/tmp/prism-pad-log ];then $t cat /data/local/tmp/prism-pad-log;fi\n'
p.write_text(s)
