# SPDX-License-Identifier: GPL-2.0-only
import io
import stat
from types import SimpleNamespace
import unittest
from unittest.mock import patch

from audit_media import check_c2_manifest
from stage_sound32 import dependencies

C2 = """<manifest type="framework">
<hal><name>android.hardware.media.c2</name><transport>hwbinder</transport>
<version>1.2</version><interface><name>IComponentStore</name>
<instance>software</instance></interface></hal></manifest>"""


def node(arch):
    header = bytearray(52)
    header[:7] = b"\x7fELF\1\1\1"
    header[16:20] = bytes((3, 0, arch, 0))
    return SimpleNamespace(filetype=stat.S_IFREG, open=lambda: io.BytesIO(header))


class TestMediaStage(unittest.TestCase):
    def test_store(self):
        check_c2_manifest(C2)
        for bad in (C2.replace("software", "default"), C2.replace("framework", "device"),
                    C2.replace("1.2", "1.0"), C2.replace("hwbinder", "passthrough")):
            with self.assertRaises(ValueError):
                check_c2_manifest(bad)

    @patch("stage_sound32.subprocess.check_output")
    def test_player_first_match(self, output):
        output.side_effect = [b"NEEDED [liblog.so]", b""]
        entries = SimpleNamespace(listdir=lambda: {"liblog.so": node(40)})
        fs = SimpleNamespace(get=lambda p: entries)
        graph, _ = dependencies([(fs, "/lib", "system/lib"), (fs, "/lib", "apex/other")],
                                [("player", node(40))], "readelf")
        self.assertEqual(graph["player"], ["system/lib/liblog.so"])

    @patch("stage_sound32.subprocess.check_output")
    def test_missing_library_or_wrong_abi(self, output):
        output.return_value = b"NEEDED [libextra.so]"
        for arch, error in ((40, "unresolved"), (183, "not an arm32")):
            with self.assertRaisesRegex(ValueError, error):
                dependencies([], [("player", node(arch))], "readelf")


if __name__ == "__main__":
    unittest.main()
