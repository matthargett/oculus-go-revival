# SPDX-License-Identifier: GPL-2.0-only
import hashlib
import io
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unittest
from contextlib import redirect_stdout

from host_framework import CHUNK, serve
from lineage_lab import host_chunks


class Connection:
    def __init__(self, raw):
        self.messages = []
        self.data = io.BytesIO(raw)

    def settimeout(self, timeout):
        if not 0 < timeout <= 360:
            raise AssertionError("unbounded socket")

    def setsockopt(self, *args):
        pass

    def recv(self, count):
        return self.data.read(min(count, 2))

    def sendall(self, data):
        self.messages.append(data)


class HostFramework(unittest.TestCase):
    def test_split_requests_and_partial_tail(self):
        blob = b"x" * CHUNK + b"tail"
        conn = Connection(struct.pack("<III", 1, 0, 1))
        with redirect_stdout(io.StringIO()):
            self.assertEqual(serve(conn, io.BytesIO(blob), len(blob)), 3)
        self.assertEqual(conn.messages, [b"tail", b"x" * CHUNK, b"tail"])

    def test_wrong_request_and_short_read(self):
        for request, size in ((b"ab", 16), (struct.pack("<I", 1), CHUNK),
                              (struct.pack("<I", 0), 20), (b"\xff" * 4, 1)):
            conn = Connection(request)
            with self.assertRaises(ValueError):
                serve(conn, io.BytesIO(b"bad"), size)
            self.assertFalse(conn.messages)

    def test_checked_source_and_digests(self):
        with tempfile.TemporaryDirectory() as tmp:
            src = Path(tmp) / "volume"
            dst = Path(tmp) / "blocks.h"
            blob = b"x" * CHUNK + b"tail"
            src.write_bytes(blob)
            for size, digest in ((1, "bad"), (len(blob), "bad")):
                with self.assertRaises(ValueError):
                    host_chunks(src, dst, size, digest)
                self.assertFalse(dst.exists())
            host_chunks(src, dst, len(blob), hashlib.sha256(blob).hexdigest())
            lines = dst.read_text().splitlines()
            self.assertEqual(lines[0], f"#define HOST_CHUNK {CHUNK}")
            self.assertEqual(len(lines), 5)
            for line, data in zip(lines[2:4], (blob[:CHUNK], blob[CHUNK:])):
                digest = bytes(map(int, line.strip("{},").split(",")))
                self.assertEqual(digest, hashlib.sha256(data).digest())

    def test_activities_only_and_no_memfd_trim(self):
        for args in ([], ["--activities", "--trim-loop-cache"]):
            command = [sys.executable, "-B", Path(__file__).parent / "lineage_lab.py",
                       *(["unused"] * 6), "--host-framework", "unused", *args]
            result = subprocess.run(command, capture_output=True, text=True)
            self.assertNotEqual(result.returncode, 0)
            self.assertIn("--host-framework requires", result.stderr)


if __name__ == "__main__":
    unittest.main()
