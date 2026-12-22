# SPDX-License-Identifier: GPL-2.0-only
import io
from pathlib import Path
from tempfile import TemporaryDirectory
import subprocess
import unittest
from split import split

BASE = Path(__file__).resolve().parent


def populate(root):
    def setrow(path, text):
        f=root/path
        f.parent.mkdir(parents=True,exist_ok=True)
        f.write_text(text+'\n')
    hdr = """mode enabled
type bcl_peripheral
freq_max 1056000
ibat_state 2
vph_state 2
hotplug_mask 12
hotplug_soc_mask 12
hotplug_status 0
high_threshold_ua 4200000
low_threshold_ua 3400000
soc_low_thresh 10
vph_high_thresh_uv 3500000
vph_low_thresh_uv 3300000""".splitlines()
    for line in hdr:
        key,value=line.split()
        setrow('sys/devices/soc/mock-bcl/'+key, value)
    setrow('sys/devices/system/cpu/online','0-3')
    irqs=['172: 0 0 0 0  Edge bcl_ibat_interrupt','173: 0 0 0 0  Edge bcl_vbat_interrupt']
    setrow('proc/interrupts','ignored\n'+'\n'.join(irqs))
    setrow('proc/uptime','11.38 30.91')
    info='11.38 7 hints=0 rejected=0 expired=0 raised=0 kicks=0 errors=0 clears=0 hz=0 budget_ns=0 cycles=0 left_ns=0'
    for k,v in [('gpuclk','214000000'),('max_pwrlevel','0'),('thermal_pwrlevel','0'),
                ('min_pwrlevel','7'),('devfreq/warp_deadline',info.split(' ',2)[2])]:
        setrow('sys/class/kgsl/kgsl-3d0/'+k,v)
    sample='11.38 0 2 2 0-3'
    def expected(lines): return '\n'.join(lines)+'\n'
    return dict(clock='11.38 214000000 0 0\n',bcl=expected(hdr+[sample]),irq=expected([sample]+irqs),tele=info+'\n')


class TestReader(unittest.TestCase):
    def setUp(self):
        tmp=TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root=p=Path(tmp.name)
        subprocess.run(['cc','-std=gnu11','-Wall','-Wextra','-Werror','-DHOST_READER_TEST',
                        BASE/'reader.c','-o',p/'reader.host'],check=True)
        self.expected=populate(p)
        self.rows=subprocess.check_output([p/'reader.host'],cwd=p,text=True)

    def test_captured(self):
        p=self.root
        split(io.StringIO(self.rows),p,p,288)
        for k,text in self.expected.items():
            self.assertEqual((p/f'{k}288').read_text(), text)
        with self.assertRaises(FileExistsError):
            split(io.StringIO(self.rows),p,p,288)

    def test_unhealthy(self):
        p=self.root
        (p/'sys/devices/soc/mock-bcl/hotplug_status').write_text('12\n')
        (p/'data').mkdir()
        (p/'data/pacific-pulse').write_text('ignored\n'+''.join(f'bcl_{i}\n'for i in range(50)))
        rows=subprocess.check_output([p/'reader.host'],cwd=p,text=True)
        split(io.StringIO(rows),p,p,288)
        self.assertIn('bcl_14\n',(p/'bcl288').read_text())
        self.assertNotIn('bcl_13\n',(p/'bcl288').read_text())
        self.assertIn('bcl_10\n',(p/'irq288').read_text())
        self.assertNotIn('bcl_9\n',(p/'irq288').read_text())

    def test_negative(self):
        p=self.root
        for text in (self.rows.replace('C 11.38','C 11.39'),self.rows.replace('T 11','Z 11'),''):
            with self.assertRaises(ValueError):
                split(io.StringIO(text),p,p,288)
        (p/'sys/class/kgsl/kgsl-3d0/devfreq/warp_deadline').unlink()
        run=subprocess.run([p/'reader.host'],cwd=p,capture_output=True)
        self.assertEqual(run.returncode,5)
