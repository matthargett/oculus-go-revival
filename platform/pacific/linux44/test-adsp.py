#!/usr/bin/env python3
"""Check RAM isolation and the ADSP allowlist without any proprietary input."""
from hashlib import sha256
from pathlib import Path
import sys
import tempfile
from types import SimpleNamespace
from unittest.mock import patch

from adsp_lab import stage
from check import tree
from lab import Lab
from probe import isolated


def check_layout(out, rev):
    data = (out/f'arch/arm64/boot/dts/qcom/oculus-pacific-v1.{rev}.dtb').read_bytes()

    def checked(adsp):
        args = SimpleNamespace(venus=False, kgsl=False, imu=False, adsp=adsp)
        return tree(isolated(data, out/'scripts/dtc/dtc', False, Lab(args)))

    old, new = checked(False), checked(True)
    dsp = '/soc/qcom,lpass@9300000'
    assert new.keys() == old.keys()
    assert [p for p in new if old[p] != new[p]] == [dsp]
    assert new[dsp]['qcom,firmware-name'] == b'adsp\0'
    assert new['/soc/sound-9335']['status'] == b'disabled\0'


def check_files(root):
    src = root / 'input'
    src.mkdir()
    segment = src / 'adsp.b02'
    with patch('adsp_lab.MANIFEST', {'adsp.b02': (4, sha256(b'good').hexdigest())}):
        for data in (None, b'empty', b'fake'):
            if data:
                segment.write_bytes(data)
            try:
                stage(src, root)
            except ValueError:
                continue
            raise AssertionError('accepted missing or corrupt input')
        segment.write_bytes(b'good')
        (src / 'unrelated').write_bytes(b'private')
        spec = stage(src, root)
        assert 'firmware/adsp.b02 adsp.b02 0400 0 0' in spec
        assert not (root/'unrelated').exists()
        segment.unlink()
        segment.symlink_to(root/'adsp.b02')
        try:
            stage(src, root)
        except ValueError:
            return
        raise AssertionError('accepted symlink')


if __name__ == '__main__':
    with tempfile.TemporaryDirectory() as folder:
        check_files(Path(folder))
    for rev in (0, 1):
        check_layout(Path(sys.argv[1]), rev)
    print('ADSP manifest and both isolated Pacific DTBs passed')
