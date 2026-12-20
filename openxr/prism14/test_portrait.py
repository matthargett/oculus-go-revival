# SPDX-License-Identifier: GPL-2.0-only
"""Offline orientation controls from a known-good landscape test fixture."""
from array import array
from pathlib import Path
import struct
import subprocess
import sys
from tempfile import TemporaryDirectory


def main(tool, stock, baseline):
    def call(args, reason=None):
        result = subprocess.run([tool, *args], capture_output=True, text=True)
        if result.returncode != int(reason is not None) or result.stderr.strip() != (reason or ''):
            raise RuntimeError(f'{args} {result.returncode=} {result.stderr=} {result.stdout=}')
        return result.stdout

    raw = baseline.read_bytes()
    w, h, fmt, dataspace = struct.unpack_from('<4I', raw)
    assert (w, h) == (2560, 1440)
    reference = call(['--single', stock, baseline, baseline])
    assert reference.endswith('PASS\n')
    pixels = array('I')
    pixels.frombytes(raw[16:])
    assert pixels.itemsize == 4 and len(pixels) == w*h
    header = struct.pack('<4I', h, w, fmt, dataspace)
    with TemporaryDirectory(dir='.') as tmp:
        src = Path(tmp)/'fixture.raw'
        dst = Path(tmp)/'result.raw'
        with src.open('wb') as out:
            out.write(header)
            for x in range(w):
                pixels[x::w][::-1].tofile(out)
        assert reference == call(['--single', stock, baseline, src])
        call(['--landscape', src, dst])
        assert dst.read_bytes() == raw
        call(['--landscape', src, dst], 'cannot create new output')
        assert dst.read_bytes() == raw
        dst.unlink()
        with src.open('wb') as out:
            out.write(header)
            for x in reversed(range(w)):
                pixels[x::w].tofile(out)
        call(['--single', stock, baseline, src], 'expected upright pavilion')
        src.write_bytes(raw[:-4])
        call(['--landscape', src, dst], 'bad Android 14 raw length')
        assert not dst.exists()
    print('PASS portrait/landscape byte identity, reversed orientation, truncation, exclusive output')


if __name__ == '__main__':
    if len(sys.argv) != 4:
        sys.exit('Usage: test_portrait.py ./verify_series stock.png landscape.raw')
    main(sys.argv[1], Path(sys.argv[2]), Path(sys.argv[3]))
