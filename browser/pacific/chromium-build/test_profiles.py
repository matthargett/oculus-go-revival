#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-3-Clause
"""Host checks for the profile round trip. They need no Chromium checkout.

The classes named Toolchain run only when PACIFIC_LLVM_BIN names a directory
with clang++ and llvm-profdata, for example
SRC/third_party/llvm-build/Release+Asserts/bin. They use the real compiler and
profile runtime on small programs.
"""
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile
import textwrap
import unittest

import apply_series
import check_profile
import merge_profiles

HERE = Path(__file__).resolve().parent
PATCH = HERE / 'pgo-browser-profile.patch'
LLVM_BIN = os.environ.get('PACIFIC_LLVM_BIN')
needs_toolchain = unittest.skipUnless(
    LLVM_BIN and (Path(LLVM_BIN) / 'clang++').exists() and (Path(LLVM_BIN) / 'llvm-profdata').exists(),
    'set PACIFIC_LLVM_BIN to a directory with clang++ and llvm-profdata')

# Stands in for llvm-profdata. A profile is a JSON object with a total and a largest counter.
STUB = textwrap.dedent('''\
    import json, sys
    def load(path):
        return json.load(open(path))
    if sys.argv[1] == 'show':
        p = load(sys.argv[2])
        print('Maximum function count:', p['largest'])
        print('Maximum internal block count:', p['largest'])
        print('Total count:', p['total'])
    elif sys.argv[1] == 'merge':
        total = largest = 0
        for arg in sys.argv[4:]:
            scale = 1
            if arg.startswith('--weighted-input='):
                scale, arg = arg.split('=', 1)[1].split(',', 1)
            p = load(arg)
            total += int(scale) * p['total']
            largest += int(scale) * p['largest']
        json.dump({'total': total, 'largest': largest}, open(sys.argv[3], 'w'))
    ''')


def patched_function():
    """The text of DumpBrowserProfilingData() as the patch adds it."""
    lines, inside = [], False
    for line in PATCH.read_text().splitlines():
        if line.startswith('+void DumpBrowserProfilingData('):
            inside = True
        if inside:
            lines.append(line[1:])
            if line == '+}':
                return '\n'.join(lines) + '\n'
    raise AssertionError('DumpBrowserProfilingData not found in the patch')


class Weights(unittest.TestCase):
    def test_checked_in_file(self):
        groups = merge_profiles.read_weights(HERE / 'profile-weights')
        self.assertEqual(groups, [('cts-*', 0), ('*.profraw', 1), ('@stock', 1)])

    def test_rejects_bad_lines(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / 'w'
            for text in ('a.profraw\n', 'a.profraw 1.5\n', 'a.profraw -1\n', 'a 1\na 2\n'):
                path.write_text(text)
                with self.assertRaises(SystemExit):
                    merge_profiles.read_weights(path)
            path.write_text('# note\n\nb-* 3  # trailing note\n')
            self.assertEqual(merge_profiles.read_weights(path), [('b-*', 3)])

    def test_first_match_wins(self):
        groups = [('cts-*', 0), ('babylon-*', 2), ('*.profraw', 1), ('@stock', 1)]
        files = ['babylon-1/child_pool-0.profraw', 'cts-1/browser.profraw', 'run/browser.profraw', 'notes.txt']
        members, unmatched = merge_profiles.assign(files, groups)
        self.assertEqual(members, {'cts-*': ['cts-1/browser.profraw'],
                                   'babylon-*': ['babylon-1/child_pool-0.profraw'],
                                   '*.profraw': ['run/browser.profraw']})
        self.assertEqual(unmatched, ['notes.txt'])

    def test_scales_give_the_requested_shares(self):
        for rows in ([(1, 10, 5), (1, 15, 5)],
                     [(1, 29316597, 830574), (1, 9553414462, 278555589)],
                     [(3, 1000, 10), (1, 1000, 10), (2, 77, 3)]):
            scale = merge_profiles.scales(rows)
            scaled = [s * total for s, (_, total, _) in zip(scale, rows)]
            for part, (weight, _, _) in zip(scaled, rows):
                self.assertAlmostEqual(part / sum(scaled), weight / sum(w for w, _, _ in rows), delta=0.005)

    def test_scales_avoid_counter_overflow(self):
        rows = [(1, 10, 5), (1, 10 ** 17, 10 ** 16)]
        scale = merge_profiles.scales(rows)
        self.assertLess(sum(s * largest for s, (_, _, largest) in zip(scale, rows)), 1 << 63)
        with self.assertRaises(SystemExit):
            merge_profiles.scales([(1, 1, 1), (1, 1 << 62, 1 << 62)])
        with self.assertRaises(SystemExit):
            merge_profiles.scales([(1, 0, 0), (1, 5, 5)])


class StubMerge(unittest.TestCase):
    def setUp(self):
        self.tmp = Path(tempfile.mkdtemp())
        self.addCleanup(shutil.rmtree, self.tmp)
        stub = self.tmp / 'stub.py'
        stub.write_text(STUB)
        tool = self.tmp / 'llvm-profdata'
        tool.write_text(f'#!/bin/sh\nexec {sys.executable} -I {stub} "$@"\n')
        tool.chmod(0o755)
        self.profdata = merge_profiles.Profdata(tool)
        self.raw = self.tmp / 'raw'

    def profile(self, name, total, largest=None):
        path = self.tmp / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(json.dumps({'total': total, 'largest': largest or total // 10 or 1}))
        return path

    def weights(self, text):
        path = self.tmp / 'weights'
        path.write_text(text)
        return path

    def run_merge(self, weights, stock=None):
        return merge_profiles.merge(self.profdata, self.raw, self.tmp / 'out' / 'p.profdata',
                                    weights, stock, self.tmp / 'out' / 'own.profdata', log=lambda _: None)

    def test_default_weights(self):
        self.profile('raw/profraw-1/child_pool-0.profraw', 400)
        self.profile('raw/profraw-1/browser.profraw', 600)
        self.profile('raw/cts-1/child_pool-0.profraw', 10 ** 9)
        (self.raw / 'empty.profraw').write_text('')
        stock = self.profile('stock.profdata', 123456)
        rows = self.run_merge(HERE / 'profile-weights', stock)
        self.assertEqual([(r['pattern'], r['files'], r['total']) for r in rows],
                         [('*.profraw', 2, 1000), ('@stock', 1, 123456)])
        for row in rows:
            self.assertAlmostEqual(row['share'], 0.5, delta=0.005)
        merged = json.loads((self.tmp / 'out' / 'p.profdata').read_text())
        self.assertEqual(merged['total'], sum(r['scale'] * r['total'] for r in rows))
        own = json.loads((self.tmp / 'out' / 'own.profdata').read_text())
        self.assertEqual(own['total'], rows[0]['scale'] * 1000)
        record = (self.tmp / 'out' / 'p.profdata.weights.txt').read_text()
        self.assertIn('@stock', record)
        self.assertNotIn('warning', record)

    def test_weights_three_to_one_and_stock_left_out(self):
        self.profile('raw/babylon-1/a.profraw', 5000)
        self.profile('raw/three-1/a.profraw', 70)
        rows = self.run_merge(self.weights('babylon-* 3\nthree-* 1\n@stock 0\n'), self.profile('s', 9))
        self.assertEqual([r['pattern'] for r in rows], ['babylon-*', 'three-*'])
        self.assertAlmostEqual(rows[0]['share'], 0.75, delta=0.005)
        self.assertAlmostEqual(rows[1]['share'], 0.25, delta=0.005)

    def test_stops_on_unmatched_empty_and_missing_groups(self):
        self.profile('raw/other/a.profraw', 5)
        with self.assertRaises(SystemExit):   # a.profraw matches no line
            self.run_merge(self.weights('babylon-* 1\n'))
        with self.assertRaises(SystemExit):   # babylon has a weight and no files
            self.run_merge(self.weights('babylon-* 1\n*.profraw 1\n'))
        with self.assertRaises(SystemExit):   # stock has a weight and no file
            self.run_merge(self.weights('*.profraw 1\n@stock 1\n'))
        with self.assertRaises(SystemExit):   # nothing left
            self.run_merge(self.weights('*.profraw 0\n@stock 0\n'))


class CheckProfile(unittest.TestCase):
    def test_executed(self):
        text = textwrap.dedent('''\
            Counters:
              _ZN4dawn3HotEl:
                Hash: 0x0d140a68bd398548
                Counters: 3
                Block counts: [100000, 100, 33400]
              _Z4Coldl:
                Hash: 0x0a4d0ad3efffffff
                Counters: 1
                Block counts: [0]
              a/b.cc;_ZN6device16OpenXrRenderLoop5FrameEl:
                Hash: 0x0ae15a44542b0f02
                Counters: 2
                Block counts: [7, 100]
            Total functions: 3
            ''')
        self.assertEqual(list(check_profile.executed(text.splitlines())),
                         [('_ZN4dawn3HotEl', 100000), ('a/b.cc;_ZN6device16OpenXrRenderLoop5FrameEl', 100)])

    def test_rewrite(self):
        command = ('../../third_party/llvm-build/Release+Asserts/bin/clang++ -MMD -MF obj/a.o.d -DX="a b" '
                   '-fprofile-use=../../p.profdata -Wno-profile-instr-unprofiled -Wno-profile-instr-out-of-date '
                   '-Wno-backend-plugin -Werror -Wno-error=x -c ../../a.cc -o obj/a.o')
        self.assertEqual(check_profile.rewrite(command, '/t/0.ll'), [
            '../../third_party/llvm-build/Release+Asserts/bin/clang++', '-DX=a b',
            '-fprofile-use=../../p.profdata', '-Wno-error=x', '-S', '-emit-llvm', '../../a.cc',
            '-o', '/t/0.ll', '-Wno-error', '-mllvm', '-pgo-warn-missing-function'])
        self.assertEqual(check_profile.profile_flag(command), '../../p.profdata')
        self.assertIsNone(check_profile.profile_flag('clang++ -c a.cc -o a.o'))
        with self.assertRaises(ValueError):
            check_profile.rewrite('python3 gen.py --out x', '/t/0.ll')

    def test_entry_counts(self):
        ir = textwrap.dedent('''\
            define dso_local i64 @hot(i64 %0) #0 !prof !45 {
            define dso_local i64 @cold(i64 %0) #0 !prof !54 {
            define dso_local i64 @unprofiled(i64 %0) #0 {
            declare void @other()
            !45 = !{!"function_entry_count", i64 100}
            !54 = !{!"function_entry_count", i64 0}
            ''')
        self.assertEqual(check_profile.entry_counts(ir), (3, 1))

    def test_default_sources_cover_the_probes(self):
        joined = ' '.join(check_profile.SOURCES).lower()
        for word in ('dawn/native', 'openxr', 'xr_frame', 'webgpu'):
            self.assertIn(word, joined)


class BrowserProfilePatch(unittest.TestCase):
    def test_touches_one_file_and_is_in_the_series(self):
        self.assertEqual(apply_series.touched(PATCH), ({'content/browser/profiling_utils.cc'}, set()))
        entry = [e for e in apply_series.SERIES['series'] if e['name'] == 'pgo-browser-profile']
        self.assertEqual(entry, [{'name': 'pgo-browser-profile', 'tree': 'chromium',
                                  'patch': 'pgo-browser-profile.patch', 'optional': True}])
        others = set()
        for other in apply_series.SERIES['series']:
            if other.get('tree') == 'chromium' and 'patch' in other and other['name'] != 'pgo-browser-profile':
                modified, created = apply_series.touched(apply_series.resolve(other, None))
                others |= modified | created
        self.assertNotIn('content/browser/profiling_utils.cc', others)

    def test_says_it_was_never_compiled(self):
        text = PATCH.read_text()
        self.assertIn('Never compiled.', text.split('diff --git')[0])
        self.assertEqual(text.count('+// Pacific lab change, never compiled.')
                         + text.count('+  // Pacific lab change, never compiled.'), 2)

    def test_added_lines(self):
        function = patched_function()
        for needle in ('"browser.profraw"', 'FLAG_OPEN_ALWAYS', '"r+b"',
                       '__llvm_profile_set_file_object(stream, /*EnableMerge=*/1);',
                       'base::WriteClangProfilingProfile();'):
            self.assertIn(needle, function)
        added = [line[1:] for line in PATCH.read_text().splitlines()
                 if line.startswith('+') and not line.startswith('+++')]
        self.assertTrue(all(len(line) <= 80 for line in added))
        # Android only: every added block sits inside an IS_ANDROID guard.
        self.assertEqual(sum(line == '#if BUILDFLAG(IS_ANDROID)' for line in added), 3)
        self.assertIn('profile_directory.Append("pgo_profiles")', ''.join(added))


@needs_toolchain
class ToolchainBrowserProfile(unittest.TestCase):
    """The patch's function, compiled on the host against the real profile runtime."""

    @classmethod
    def setUpClass(cls):
        cls.tmp = Path(tempfile.mkdtemp())
        cls.addClassCleanup(shutil.rmtree, cls.tmp)
        (cls.tmp / 'function.inc').write_text(patched_function())
        cls.binary = cls.tmp / 'fixture'
        subprocess.run([str(Path(LLVM_BIN) / 'clang++'), '-std=c++20', '-O1', '-Wall', '-Wextra', '-Werror',
                        '-fprofile-generate', f'-DPATCHED_FUNCTION="{cls.tmp / "function.inc"}"',
                        str(HERE / 'pgo_browser_profile_fixture.cc'), '-o', str(cls.binary)], check=True)

    def launch(self, directory, dumps, cwd):
        env = {k: v for k, v in os.environ.items() if k != 'LLVM_PROFILE_FILE'}
        return subprocess.run([str(self.binary), str(directory), '1000', str(dumps)], cwd=cwd, env=env,
                              capture_output=True, text=True, check=True)

    def total(self, path):
        return merge_profiles.Profdata(Path(LLVM_BIN) / 'llvm-profdata').summary(path)[0]

    def test_dump_writes_merges_and_happens_once(self):
        cwd, out = self.tmp / 'cwd', self.tmp / 'pgo_profiles'
        cwd.mkdir()
        self.launch(out, 1, cwd)
        profile = out / 'browser.profraw'
        first = self.total(profile)
        self.assertGreater(first, 1000)
        self.launch(out, 1, cwd)                      # a second launch adds to the same file
        second = self.total(profile)
        self.assertAlmostEqual(second, 2 * first, delta=first * 0.01)
        done = self.launch(out, 3, cwd)               # three requests in one process write once
        self.assertAlmostEqual(self.total(profile), 3 * first, delta=first * 0.01)
        self.assertEqual(done.stderr.count('Profile data not written to file: already written'), 2)
        self.assertEqual(list(cwd.iterdir()), [])     # nothing lands in the working directory

    def test_without_the_dump_nothing_is_written(self):
        cwd, out = self.tmp / 'cwd2', self.tmp / 'none'
        cwd.mkdir()
        self.launch(out, 0, cwd)                      # leaves through _exit, as a killed process does
        self.assertEqual(list(cwd.iterdir()), [])
        self.assertFalse(out.exists())


@needs_toolchain
class ToolchainRoundTrip(unittest.TestCase):
    """Record, merge by weight, compile with the profile, and run both checks."""

    SOURCE = textwrap.dedent('''\
        #include <cstdio>
        #include <cstdlib>
        namespace dawn { __attribute__((noinline)) long Hot(long n) {
          long s = 0; for (long i = 0; i < n; ++i) { if (i % 3) s += i; else s -= 1; } return s; } }
        namespace device { struct OpenXrRenderLoop {
          __attribute__((noinline)) long Frame(long n) { return n > 5 ? dawn::Hot(n) : 0; } }; }
        __attribute__((noinline)) long Cold(long n) { return n * 2; }
        int main(int argc, char** argv) {
          long n = argc > 1 ? atol(argv[1]) : 10; device::OpenXrRenderLoop loop; long r = 0;
          for (int i = 0; i < 100; ++i) r += loop.Frame(n);
          if (argc > 2) r += Cold(n);
          printf("%ld\\n", r); }
        ''')
    CHANGED = SOURCE.replace('if (i % 3) s += i; else s -= 1;',
                             'if (i % 3) s += i; else if (i % 7) s -= 1; else s += 2;').replace(
        'int main(', '__attribute__((noinline)) long Fresh(long n) { return n > 3 ? n : -n; }\nint main(')

    @classmethod
    def setUpClass(cls):
        cls.tmp = Path(tempfile.mkdtemp())
        cls.addClassCleanup(shutil.rmtree, cls.tmp)
        cls.clang = str(Path(LLVM_BIN) / 'clang++')
        cls.tool = Path(LLVM_BIN) / 'llvm-profdata'
        (cls.tmp / 'src').mkdir()
        (cls.tmp / 'src' / 'a.cc').write_text(cls.SOURCE)
        subprocess.run([cls.clang, '-O2', '-fprofile-generate', 'src/a.cc', '-o', 'gen'], cwd=cls.tmp, check=True)
        for name, size in (('raw/profraw-1/browser.profraw', '10'), ('raw/profraw-2/child_pool-0.profraw', '50'),
                           ('raw/cts-1/child_pool-0.profraw', '100000'), ('stockraw/s.profraw', '3000')):
            (cls.tmp / name).parent.mkdir(parents=True, exist_ok=True)
            subprocess.run(['./gen', size], cwd=cls.tmp, check=True, capture_output=True,
                           env={**os.environ, 'LLVM_PROFILE_FILE': name})
        cls.profdata = merge_profiles.Profdata(cls.tool)
        cls.profdata.merge(cls.tmp / 'stock.profdata', [cls.tmp / 'stockraw' / 's.profraw'])
        cls.rows = merge_profiles.merge(cls.profdata, cls.tmp / 'raw', cls.tmp / 'p.profdata',
                                        HERE / 'profile-weights', cls.tmp / 'stock.profdata',
                                        cls.tmp / 'own.profdata', log=lambda _: None)

    def test_real_profiles_merge_to_equal_shares(self):
        self.assertEqual([(r['pattern'], r['files']) for r in self.rows], [('*.profraw', 2), ('@stock', 1)])
        for row in self.rows:
            self.assertAlmostEqual(row['share'], 0.5, delta=0.005)
        self.assertEqual(self.profdata.summary(self.tmp / 'p.profdata')[0],
                         sum(r['scale'] * r['total'] for r in self.rows))
        self.assertNotIn('warning', (self.tmp / 'p.profdata.weights.txt').read_text())

    def test_hot_lists_the_probes(self):
        lines = []

        class Out:
            write = staticmethod(lines.append)

        counts = check_profile.hot(self.tool, self.tmp / 'own.profdata', ['dawn', 'openxr', 'xrframe'], 5, Out)
        self.assertEqual(counts, {'dawn': 1, 'openxr': 1, 'xrframe': 0})
        self.assertIn('_ZN4dawn3HotEl', ''.join(lines))

    def test_never_executed_function_is_compiled_cold_for_size(self):
        """Android profile builds add -pgo-cold-func-opt=minsize (build/config/compiler/pgo/BUILD.gn)."""
        subprocess.run([self.clang, '-O2', '-fprofile-use=p.profdata', '-mllvm', '-pgo-cold-func-opt=minsize',
                        '-S', '-emit-llvm', 'src/a.cc', '-o', 'cold.ll'], cwd=self.tmp, check=True)
        ir = (self.tmp / 'cold.ll').read_text()
        attributes = dict(re.findall(r'^attributes #(\d+) = \{ ([^}]*)\}', ir, re.M))

        def of(symbol):
            return attributes[re.search(rf'^define [^\n]*@{symbol}\([^\n]*\) [^\n]*#(\d+)', ir, re.M).group(1)].split()

        self.assertLessEqual({'cold', 'minsize'}, set(of('_Z4Coldl')))          # in the profile, never ran
        self.assertFalse({'cold', 'minsize'} & set(of('_ZN4dawn3HotEl')))

    def test_merged_profile_keeps_both_shapes_of_a_changed_function(self):
        """The stock profile comes from other source. Its record of a changed function is not used."""
        work = self.tmp / 'mix'
        work.mkdir()
        (work / 'new.cc').write_text(self.CHANGED)
        subprocess.run([self.clang, '-O2', '-fprofile-generate', 'new.cc', '-o', 'gen'], cwd=work, check=True)
        subprocess.run(['./gen', '10'], cwd=work, check=True, capture_output=True,
                       env={**os.environ, 'LLVM_PROFILE_FILE': 'own.profraw'})
        self.profdata.merge(work / 'mixed.profdata', [f'--weighted-input=7,{work / "own.profraw"}',
                                                      f'--weighted-input=1,{self.tmp / "stock.profdata"}'])
        shown = self.profdata.run('show', '--counts', '--function=_ZN4dawn3HotEl',
                                  str(work / 'mixed.profdata'))
        self.assertEqual(shown.count('_ZN4dawn3HotEl:'), 2)

        def compile_with(profile):
            done = subprocess.run([self.clang, '-O2', f'-fprofile-use={profile}', '-S', '-emit-llvm', 'new.cc',
                                   '-o', 'new.ll'], cwd=work, capture_output=True, text=True, check=True)
            return done.stderr, (work / 'new.ll').read_text()

        warnings, ir = compile_with('mixed.profdata')
        self.assertEqual(warnings, '')
        self.assertIn('!{!"function_entry_count", i64 700}', ir)      # 7 x the 100 calls of the own run
        warnings, ir = compile_with(self.tmp / 'stock.profdata')
        self.assertIn(check_profile.STALE, warnings)
        self.assertNotIn('i64 700}', ir)

    @unittest.skipUnless(shutil.which('ninja'), 'needs ninja')
    def test_used_tells_fresh_from_stale(self):
        out = self.tmp / 'out'
        out.mkdir()
        (out / 'build.ninja').write_text(textwrap.dedent(f'''\
            rule cxx
              command = {self.clang} -MMD -MF $out.d -O2 -flto=thin -fprofile-use=../p.profdata $
                  -Wno-profile-instr-unprofiled -Wno-profile-instr-out-of-date -Wno-backend-plugin -Werror $
                  -c $in -o $out
              depfile = $out.d
            build obj/dir/a.o: cxx ../src/a.cc
            build all: phony obj/dir/a.o
            '''))
        lines = []

        class Out:
            write = staticmethod(lines.append)

        self.assertEqual(check_profile.used('ninja', out, self.tmp / 'p.profdata', ['src/a.cc', 'src/b.cc'], Out), 1)
        text = ''.join(lines)
        self.assertRegex(text, r'\n\s+3\s+4\s+0\s+0  src/a\.cc\n')        # three of four functions ran
        self.assertIn('src/b.cc: no object in this build', text)
        self.assertEqual(sorted(p.name for p in out.iterdir()), ['build.ninja'])   # nothing written there
        # The compiler stays silent about a stale profile under Chromium's flags.
        (self.tmp / 'src' / 'a.cc').write_text(self.CHANGED)
        try:
            quiet = subprocess.run([self.clang, '-O2', '-fprofile-use=p.profdata', '-Wno-profile-instr-unprofiled',
                                    '-Wno-profile-instr-out-of-date', '-Wno-backend-plugin', '-Werror',
                                    '-c', 'src/a.cc', '-o', 'stale.o'], cwd=self.tmp, capture_output=True, text=True)
            self.assertEqual((quiet.returncode, quiet.stderr), (0, ''))
            lines.clear()
            self.assertEqual(check_profile.used('ninja', out, self.tmp / 'p.profdata', ['src/a.cc'], Out), 1)
            self.assertRegex(''.join(lines), r'\n\s+2\s+5\s+1\s+1  src/a\.cc\n')  # one stale, one missing
        finally:
            (self.tmp / 'src' / 'a.cc').write_text(self.SOURCE)


if __name__ == '__main__':
    unittest.main()
