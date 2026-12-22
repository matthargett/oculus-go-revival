# SPDX-License-Identifier: Apache-2.0
import unittest
from check import check, check_uids


def fixture():
    lines=['producer=100 receiver=200']
    for pid,role in ((100,'render'),(200,'sample')):
        lines.append(f'pid={pid} role={role} gpu=Adreno 530 vk=4198487 sync_fd_features=3')
        for e in (0,1):
            lines.append(f'pid={pid} ahb={e} stride=1280 size=7372800 typeBits=1 format=37')
    for i,pixel in enumerate(('ff0000ff,ffff0000','ff00ff00,ffff00ff','ff00ffff,ffffff00')):
        lines.append(f'pid=100 submit sequence={2*i+1} imported={int(i!=0)} exported=1')
        lines.append(f'pid=200 submit sequence={2*i+2} imported=1 exported=1')
        lines.append(f'pid=200 pair={i} pixels=1843200,1843200 wrong=0,0 center={pixel}')
    lines+=['pid=100 submit sequence=0 imported=1 exported=0','PASS stereo IPC']
    return '\n'.join('PacificIPC '+s for s in lines)+'\n'


class CheckTest(unittest.TestCase):
    def test_complete(self):
        self.assertIn('11059200',check(fixture()))

    def test_split(self):
        log='PacificIPC signed caller_uid=10123 receiver_uid=10122 \n'+fixture()
        timeline=('package:org.gorevival.xr14.ipc.service uid:10122\n'
                  'package:org.gorevival.xr14.ipc.client uid:10123\n')
        self.assertIn('PASS',check_uids(log,timeline))
        for raw,listing in ((fixture(),timeline), (log.replace('10122','10123'),timeline),
                            (log,timeline.replace('10122','10140')),(log,timeline+timeline)):
            with self.assertRaises(ValueError):
                check_uids(raw,listing)

    def test_incomplete(self):
        log=fixture()
        for old,new in [('200 ','100 '),('receiver=200','receiver=100'),('exported=1','exported=0'),
                        ('sequence=4','sequence=2'),('ff00ff00','ff0000ff'),('wrong=0','wrong=1'),
                        ('1843200','1843199'),('ahb=1','ahb=0'),('PASS','FAIL')]:
            with self.subTest(old=old), self.assertRaises(ValueError):
                check(log.replace(old,new,1))
        with self.assertRaises(ValueError):
            check(log+log)


if __name__=='__main__':
    unittest.main()
