#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Bundle the existing isolated ADSP lab with one additional read-only AVCS query."""
import argparse, subprocess, shutil, sys, tempfile
from pathlib import Path
here=Path(__file__).resolve().parent
p=argparse.ArgumentParser(description=__doc__)
for n in ('lab','out','tree','cc','stock','firmware','dest'):
    p.add_argument(n,type=Path)
a=p.parse_args()
with tempfile.TemporaryDirectory(dir=here) as tmp:
    work=Path(tmp)
    for n in ('lab.py','probe.py','check.py','optics.py','native_lab.py','adsp_lab.py','init-probe.c','init-lab.c','lab-random.c'):
        shutil.copy(a.lab/n, work/n)
    text=(a.lab/'probe-adsp.h').read_text()
    mark='    if (!start) return 0;'
    end='    return !strcmp(val,"OFFLINE") ? 0 : -EBUSY;'
    if text.count(mark)!=1 or text.count(end)!=1: raise SystemExit('unexpected ADSP probe')
    text=text.replace(mark, '''    if (!start) return -EBUSY;
    int apr=adsp_query_avcs();
    report("adsp AVCS rc=%d",apr);
    if (adsp_read(id,"state",val) || strcmp(val,"ONLINE") ||
        adsp_read(id,"crash_count",val) || strcmp(val,"0")) apr=-EIO;''')
    text=text.replace(end,'    return !strcmp(val,"OFFLINE") ? apr : -EBUSY;')
    (work/'probe-adsp.h').write_text((here/'avcs-worker.h').read_text()+text)
    subprocess.run([sys.executable,'-B',work/'lab.py',a.out,a.tree,a.cc,a.stock,a.dest,
                    '--no-display','--adsp',a.firmware],check=True)
