"""Offline unit checks with synthetic, nonsensitive records."""
import gzip
import struct
import tempfile
import unittest
from pathlib import Path

import audit
import boot
import layout
import uapi


def tree():
    def block(data):
        return data + bytes(-len(data) % 4)

    model = b"Oculus Pacific EVT\0"
    body = struct.pack(">II", 1, 0)
    body += struct.pack(">III", 3, len(model), 0) + block(model) + struct.pack(">II", 2, 9)
    strings = b"model\0"
    size = 56 + len(body) + len(strings)
    return struct.pack(">10I", boot.MAGIC, size, 56, 56 + len(body), 40, 17, 16, 0,
                       len(strings), len(body)) + bytes(16) + body + strings


class PortTests(unittest.TestCase):
    def test_boot(self):
        kernel = gzip.compress(b"kernel") + tree() * 2
        header = struct.pack("<8s10I", b"ANDROID!", len(kernel), 0, 0, 0, 0, 0, 0, 4096, 0, 0)
        with tempfile.TemporaryDirectory() as tmp:
            image = Path(tmp) / "boot"
            image.write_bytes(header.ljust(4096, b"\0") + kernel.ljust(4096, b"\0"))
            result = boot.inspect(image)
            self.assertEqual([t["model"] for t in result["trees"]], ["Oculus Pacific EVT"] * 2)
            image.write_bytes(image.read_bytes()[:4097])
            with self.assertRaises(ValueError):
                boot.inspect(image)
        with self.assertRaises(ValueError):
            boot.tree(tree()[:-1])

    def test_snapshot(self):
        text = """schema=pacific-1
arch=aarch64
ro.hardware=pacific
sectors.boot_a=131072
# CONFIG_BPF_SYSCALL is not set
CONFIG_MSM_KGSL=y
CONFIG_OTHER=y
end=pacific-1
"""
        result = audit.report(text)
        self.assertEqual(result["partition_bytes"]["boot_a"], 64 * boot.MIB)
        self.assertEqual(result["config"], {"BPF_SYSCALL": "n", "MSM_KGSL": "y"})
        with self.assertRaises(ValueError):
            audit.snapshot(text.replace("pacific\n", "marlin\n"))
        with self.assertRaises(ValueError):
            audit.snapshot(text[:-5])

    def test_abi(self):
        delta = uapi.compare({"x": 10, "y": 20, "z": 0}, {"x": 10, "y": 21, "q": 30})
        self.assertEqual(delta, {"added": ["q"], "removed": ["z"],
                                 "changed": {"y": ["0x14", "0x15"]}, "matching": 1})
        self.assertEqual(uapi.compare({"x": 10}, None), {"missing_header": True})

    def test_layout(self):
        sample = "key 0x130 BUTTON_A\naxis 3 RX\n"
        self.assertEqual(layout.check("generic", sample)["key 304"]["want"], "BUTTON_X")
        self.assertNotIn("key 304", layout.check("playstation", sample))
        self.assertNotIn("axis 3", layout.check("bridge", sample))
        self.assertEqual(layout.check("playstation", sample)["axis 3"]["want"], "Z")


if __name__ == "__main__":
    unittest.main()
