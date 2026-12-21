# SPDX-License-Identifier: BSD-3-Clause
"""Host-only checks for the opt-in product fragment."""
import json
from pathlib import Path
import subprocess
import unittest
import xml.etree.ElementTree as ET

HERE = Path(__file__).resolve().parent


def product(lab=False, report=False, companion=False):
    stub = """my-dir = .
TARGET_COPY_OUT_SYSTEM = system
include pacific-xr.mk
.PHONY: dump
dump:
\t@echo $(PRODUCT_PACKAGES) $(PRODUCT_COPY_FILES)
"""
    result = subprocess.run(['make', '-f', '-', 'dump',
                             'PACIFIC_OPENXR_LAB=' + str(lab).lower(),
                             'PACIFIC_OPENXR_LAB_FEATURE=' + str(report).lower(),
                             'PACIFIC_OPENXR_LAB_COMPANION=' + str(companion).lower()],
                            input=stub, cwd=HERE, text=True, check=True, stdout=subprocess.PIPE)
    return result.stdout.strip().split()


class Profile(unittest.TestCase):
    def test_absent_by_default(self):
        self.assertEqual(product(), [])
        self.assertEqual(product(report=True), [])

    def test_library_and_architecture(self):
        path = 'active_runtime.aarch64.json'
        self.assertEqual(product(lab=True), ['libpacificxr',
                         f'./{path}:system/etc/openxr/1/{path}'])
        self.assertEqual(json.loads((HERE / path).read_text()), {
            'file_format_version': '1.0.0',
            'runtime': {'library_path': '/system/lib64/libpacificxr.so'}})

    def test_feature_is_independently_gated(self):
        name = 'android.software.xr.api.openxr'
        self.assertEqual(product(lab=True, report=True), product(lab=True) + [
            f'./{name}.xml:system/etc/permissions/{name}.xml'])
        root = ET.parse(HERE / (name + '.xml')).getroot()
        self.assertEqual(root.tag, 'permissions')
        self.assertEqual(len(root), 1)
        self.assertEqual(root[0].tag, 'feature')
        self.assertEqual(root[0].attrib, {'name': name, 'version': str(1 << 16)})

    def test_companion_gate(self):
        name = 'android.software.companion_device_setup'
        self.assertEqual(product(report=True, companion=True), [])
        for report in (False, True):
            self.assertEqual(product(lab=True, report=report, companion=True),
                             product(lab=True, report=report) + [
                                 f'./{name}.xml:system/etc/permissions/{name}.xml'])
        root = ET.parse(HERE / (name + '.xml')).getroot()
        self.assertEqual(root.tag, 'permissions')
        self.assertEqual([(x.tag, x.attrib) for x in root], [('feature', {'name': name})])


if __name__ == '__main__':
    unittest.main()
