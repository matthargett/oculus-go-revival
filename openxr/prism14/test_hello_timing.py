# SPDX-License-Identifier: GPL-3.0-only
import unittest

from hello_timing import report
from history import SCAN, Frame


def sample():
    pkg = 'org.khronos.openxr.hello_xr.vulkan'
    activity = pkg+'/android.app.NativeActivity'
    log = [f'ActivityManager Start proc 1:{pkg}/u0a117',
           'OpenXR-Loader Got runtime: package: org.gorevival.openxr,',
           'PacificXR Loader negotiation result 0',
           'PacificXR NativeActivity surface path=runtime child']
    layer = f'LAYER=SurfaceView[{activity}](BLAST)#23'
    text = [f'TEST {pkg}', 'Status: ok', layer, 'SF_BEGIN']
    packet = []
    for i in range(1, 85):
        p = SCAN*(40+i)
        f = Frame(i,(i+1)//2,p-5*SCAN,p-4*SCAN,p-3*SCAN,p-2*SCAN,p-SCAN-10,SCAN,
                  0,p-2*SCAN,p-SCAN-20,p-SCAN,p-SCAN+10,p-SCAN+10,-1,p,-2,-2)
        log.append('PacificXR XR_HISTORY row '+' '.join(map(str,f)))
        packet.extend((i,f.sample,f.sample-10 if i!=2 else 0))
        if len(packet)==18:
            log.append('PacificXR XR_PACKET '+' '.join(map(str,packet)))
            packet = []
        if i%2==0:
            text.append(f'{p-2*SCAN} {p} {f.ready}')
        if i==36:
            text.extend(('SF_END', layer, 'SF_BEGIN', f'{p-2*SCAN} {p} {f.ready}'))
    text.extend(('SF_END', 'mCurrentFocus=Window{u0 '+activity+'}'))
    return '\n'.join(log), '\n'.join(text)


class HelloTiming(unittest.TestCase):
    def test_relaunch(self):
        log,text = sample()
        result = report(log+'\n'+log,text+'\n'+text)
        self.assertEqual(len(result),2)
        run = result[0]
        self.assertEqual(run['all']['shown'],42)
        self.assertEqual(run['all']['held'],1)
        self.assertEqual(run['all']['missing_physical_slots'],41)
        self.assertEqual(run['after_first_second']['held'],0)
        self.assertEqual(run['after_first_second']['tracked'],6)
        self.assertAlmostEqual(run['after_first_second']['source_hz'],1e9/(2*SCAN),3)

    def test_odm(self):
        log,text = sample()
        info = ('RuntimeInterface::LoadRuntime succeeded loading runtime defined in manifest file '
                '/odm/etc/openxr/1/active_runtime.aarch64.json using interface version 1 and OpenXR API version 1.1')
        manifest = log.replace('OpenXR-Loader Got runtime: package: org.gorevival.openxr,',info)
        self.assertEqual(report(manifest,text)[0]['discovery'],'odm')
        with self.assertRaises(ValueError):
            report(manifest.replace('/odm/','/invalid/'),text)
        with self.assertRaises(ValueError):
            report(log+'\n'+info,text)

    def test_mismatch(self):
        log,text = sample()
        for bad in [text.replace('#23','#24',1), text.replace('BLAST','other'),
                    text.replace('vulkan','opengles'), text.replace('Focus','Other')]:
            with self.assertRaises(ValueError):
                report(log,bad)
        with self.assertRaises(ValueError):
            report(log.replace('XR_PACKET','absent'),text)


if __name__=='__main__':
    unittest.main()
