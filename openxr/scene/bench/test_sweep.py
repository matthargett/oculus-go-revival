"""Host-only fixtures for metadata, GoPace and collector cleanup. No ADB needed."""
import contextlib
import io
import json
import summarize
import tempfile
import unittest
from pathlib import Path
from types import SimpleNamespace
from unittest.mock import Mock, patch

import sweep


def batch(index):
    return dict(n=(index + 1)*60 + 1, ns=(index+1)*1002360000, fps=60, hz=60, stale=0, early=60,
                tears=0, throttled=0, render_ms=33.4, warp_ms=0, scan_ms=8.353, us=[16706]*60)


def as_log(row):
    fields = ['%s=%s' % (k, v) for k, v in row.items() if k != 'us']
    fields.append('us=' + ','.join(map(str, row['us'])))
    return ' '.join(fields)


def scene(width=1024, height=1024, source=(320, 320), center=.156):
    base = '01-10 12:00:00.000 21324 21342 I '
    w, h = source
    lines = [
        'Prism   : lighting=dual ssgi=6 volume=analytic',
        f'Prism   : render={w}x{h}x2 resolve={width} FFR={int(w != width)}',
        f'Prism   : eye={width}x{height} source={w}x{h} center={center:.3f}',
        'PacificXR: Vulkan binding: client Marlin + shared EGL images',
        'PacificXR: Vulkan 1.1.87 Adreno (TM) 530 driver=0x80180000',
        'Prism   : Vulkan 1.1 native multiview enabled mask=3',
        *[f'PacificXR: Marlin bound VrApi texture={i} immutable=1 GL=0' for i in range(1, 7)],
        *[f'PacificXR: Vulkan swapchain {width}x{height} x3 shared']*2,
        'GoPace  : request=60 result=0 interval=1',
        'PacificXR: EGL server wait queued for Vulkan release',
        *[f'PacificXR: eye={i} texture={width}x{height} rect=(0.0000 0.0000 1.0000 1.0000)' for i in (0, 1)],
        'PacificXR: First stereo SubmitFrame2 accepted'
    ]
    return '\n'.join(base + line for line in lines)


class Trial(unittest.TestCase):
    def setUp(self):
        self.data = [batch(i) for i in range(192)]
        self.monitor = [dict(n=row['n'], battery_c=34, hz=60, gpu_busy='77 %', gpu_hz=401800000)
                        for row in self.data[::4]]

    def analyze(self, duration=180):
        return sweep.analyze(self.data, self.monitor, duration)

    def test_warmup_and_batches(self):
        self.data[10]['stale'] = 60
        self.data[10]['tears'] = 1
        self.data[10]['hz'] = 72
        result = self.analyze()
        self.assertTrue(result['sustained'])
        self.assertEqual(result['frames'], 10800)
        self.assertEqual(result['p99_ms'], 16.706)
        self.assertEqual(result['fps'], round(1000000 / 16706, 4))
        self.assertEqual(result['windows_at_target'], 180)
        self.assertFalse(self.analyze(12)['sustained'])

    def test_slot_penalty(self):
        self.data[85]['us'][7] += 2*16706
        for row in self.data[85:]:
            row['ns'] += 2*16706000
        result = self.analyze()
        self.assertEqual(result['estimated_missed_slots'], 2)
        self.assertEqual(result['over_25ms'], 1)
        self.assertEqual(result['windows_at_target'], 179)
        self.assertTrue(result['sustained'])
        self.data[90]['us'][7] += 16706
        for row in self.data[90:]:
            row['ns'] += 16706000
        result = self.analyze()
        self.assertFalse(result['gates']['windows'])
        self.assertTrue(result['gates']['slots'])
        self.assertFalse(result['sustained'])

    def test_compositor_failure(self):
        for row in self.data:
            row['stale'] = 1
        result = self.analyze()
        self.assertFalse(result['sustained'])
        self.assertFalse(result['gates']['stale'])
        self.assertTrue(result['gates']['windows'])

    def test_no_false_pass(self):
        for field in ('throttled', 'tears'):
            self.data[11][field] = 1
            self.assertFalse(self.analyze()['passed'])
            self.data[11][field] = 0
        for field, wrong in [('n', -1), ('hz', 72), ('ns', 123), ('us', [])]:
            self.data[11][field] = wrong
            with self.assertRaises(ValueError):
                self.analyze()
            self.data[11] = batch(11)
        self.monitor[5]['hz'] = 72
        with self.assertRaises(ValueError):
            self.analyze()
        self.monitor.clear()
        with self.assertRaises(ValueError):
            self.analyze()

    def test_source_vs_eye(self):
        proof = scene(1280,1440,(320,360),.125)
        result = sweep.verify(proof, 'pixel',1280,1440,320)
        self.assertEqual(result['scene_pixels_vs_half_panel'], .0625)
        self.assertTrue(result['ffr'])
        with self.assertRaises(ValueError):
            sweep.verify(proof, 'pixel',1280,1440,0)
        with self.assertRaises(ValueError):
            sweep.verify(proof, 'pixel',1280,1440,320, center=0)
        with self.assertRaises(ValueError):
            sweep.verify(proof.replace('320x360', '320x320'), 'pixel',1280,1440,320)
        full = scene(1280,1440,(1280,1440),1)
        self.assertEqual(sweep.verify(full,'pixel',1280,1440,0)['scene_pixels_vs_half_panel'], 1)
        for bad in ('request=60', 'texture=6 ', 'eye=1 texture=', 'swapchain', 'multiview'):
            with self.assertRaises(ValueError):
                sweep.verify(full.replace(bad,'missing'), 'pixel',1280,1440,0)

    def test_mock_collector(self):
        calls = []
        rows = []
        prefix = '01-10 12:00:00.000 21324 21342 I GoPace  : n='
        while len(rows) < 60:
            rows.append(prefix + as_log(batch(len(rows)))[2:])
        count = 0

        def shell(cmd):
            nonlocal count
            calls.append(cmd)
            if cmd == 'getprop ro.product.device':
                return 'pacific'
            if cmd == 'getprop sys.hmt.mounted':
                return '1'
            if cmd.startswith('pidof '):
                return '21324'
            if cmd.startswith('dumpsys battery'):
                return 'temperature: 320'
            if cmd.startswith('logcat '):
                count += 4
                return '\n'.join([scene(), *rows[:count], rows[count-1].replace('21324 21342', '21325 21343')])
            if cmd.startswith('cat /sys'):
                return '60\n401800000\n75 %'
            return ''

        with tempfile.TemporaryDirectory() as d, patch.object(sweep, 'shell', shell), \
             patch.object(sweep.time, 'sleep'), contextlib.redirect_stdout(io.StringIO()):
            args = SimpleNamespace(api='pixel', inner=320, eye=1024, height=1024,
                                   warmup=10, seconds=24, center=16, screen=10,
                                   screenshot=False, out=Path(d)/'run')
            result = sweep.capture(args)
            self.assertTrue(result['passed'])
            self.assertEqual(result['frames'], 1440)
            self.assertTrue((args.out/'screen.json').exists())
            self.assertIn('am force-stop org.gorevival.prism', calls[-1])
            self.assertIn("setprop debug.go.hz ''", calls[-1])
            self.assertIn("setprop debug.go.eye_height ''", calls[-1])

    def test_quiet_capture(self):
        calls, sleeps = [], []
        pkg = sweep.PACKAGES['pixel']
        prefix = '01-10 12:00:00.000 21324 21342 I GoPace  : '
        proc = Mock()
        proc.poll.return_value = None
        logged = 0

        def launch(command, stdout):
            self.assertEqual(command, ['adb', 'logcat', '-T', '1', '-v', 'threadtime', '-s',
                                       'Prism:I', 'GoPace:I', 'PacificXR:I', 'GoMarlin:I'])
            proc.stream = stdout
            return proc

        def sleep(seconds):
            nonlocal logged
            sleeps.append(seconds)
            if seconds < 1:
                return
            # Append as a subprocess would and leave a partial line until the next read.
            buf = (scene() + '\n' if not logged else '').encode()
            if logged:
                buf += b'completed ignored line\n'
            for i in range(logged, logged + seconds):
                buf += (prefix + as_log(batch(i)) + '\n').encode()
            logged += seconds
            sweep.os.write(proc.stream.fileno(), buf + b'un')

        def shell(cmd):
            calls.append(cmd)
            if cmd == 'getprop ro.product.device':
                return 'pacific'
            if cmd == 'getprop sys.hmt.mounted':
                return '1'
            if cmd == 'cat /sys/class/power_supply/battery/temp':
                return '321'
            if cmd == 'pidof ' + pkg:
                return '21324'
            if cmd.startswith('pidof ' + pkg + ';'):
                self.assertIn('getprop sys.hmt.mounted', cmd)
                self.assertIn('/sys/class/power_supply/battery/temp', cmd)
                return '21324\n\n1\n\n60\n510000000\n73 %\n\n325'
            if cmd.startswith('am start'):
                self.assertTrue(hasattr(proc, 'stream'))
            self.assertNotIn('logcat', cmd)
            self.assertNotIn('dumpsys', cmd)
            return ''

        with tempfile.TemporaryDirectory() as d, patch.object(sweep, 'shell', shell), \
             patch.object(sweep.time, 'sleep', sleep), contextlib.redirect_stdout(io.StringIO()), \
             patch.object(sweep.subprocess, 'Popen', side_effect=launch) as popen:
            args = SimpleNamespace(api='pixel', inner=320, eye=1024, height=1024,
                                   warmup=10, seconds=24, center=16, screen=12, quiet=True,
                                   screenshot=False, out=Path(d)/'run')
            result = sweep.capture(args)
            self.assertTrue(result['passed'])
            self.assertEqual(result['frames'], 1440)
            self.assertEqual(result['battery_c'], [32.5, 32.5])
            path = args.out/'result.json'
            sweep.save(path, result)
            self.assertEqual(summarize.verified(path), result)
            capture = json.loads((args.out/'collection.json').read_text())
            self.assertEqual((capture['seconds'], capture['warmup']), (24, 10))
            sweep.save(path, dict(result, sustained=True))
            with self.assertRaises(ValueError):
                summarize.verified(path)
            self.assertEqual(sleeps, [.3, 4, 8, 8, 8, 8])
            self.assertEqual(sum(c.startswith('pidof ' + pkg + ';') for c in calls), 5)
            self.assertEqual(sum(c.startswith('getprop sys.hmt.mounted') for c in calls), 1)
            popen.assert_called_once()
            proc.terminate.assert_called_once()
            proc.wait.assert_called_once_with(timeout=3)
            self.assertTrue(proc.stream.closed)
            self.assertIn("setprop debug.go.hz ''", calls[-1])

    def test_quiet_bad_readings(self):
        for data in ['2\n1\n60\n1\n73 %\n320', '1\n0\n60\n1\n73 %\n320',
                     '1\n1\n60\n1\n73 %\n440', '1\n1\n60\n1\n73 %']:
            with self.subTest(data=data), patch.object(sweep, 'shell', return_value=data), \
                 self.assertRaises(ValueError):
                sweep.observe_quiet(61, 'test', '1')

    def test_stream_cleanup_after_error(self):
        proc = Mock()
        proc.poll.return_value = None
        proc.wait.side_effect = [sweep.subprocess.TimeoutExpired('fake-logcat', 3), 0]
        with patch.object(sweep.time, 'sleep'), \
             patch.object(sweep.subprocess, 'Popen', return_value=proc), \
             self.assertRaisesRegex(ValueError, 'abort'):
            with sweep.stream(True):
                raise ValueError('abort')
        proc.terminate.assert_called_once()
        proc.kill.assert_called_once()
        self.assertEqual(proc.wait.call_count, 2)


if __name__ == '__main__':
    unittest.main()
