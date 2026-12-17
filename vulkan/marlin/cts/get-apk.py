"""Fetch only com.drawelements.deqp.apk from Google's Android 10 ARM CTS ZIP."""
from pathlib import Path
import binascii
import struct
import subprocess
import zlib

URL = "https://dl.google.com/dl/android/cts/android-cts-10_r16-linux_x86-arm.zip"
MEMBER = b"android-cts/testcases/com.drawelements.deqp.apk"


def get_range(first, count):
    if first < 0 or not 0 < count <= 64 * 1024**2:
        raise ValueError("Invalid range in Android CTS archive")
    data = subprocess.check_output([
        "curl", "-fsSL", "--retry", "2", "--max-filesize", str(count),
        "--range", f"{first}-{first + count - 1}", URL
    ])
    if len(data) != count:
        raise ValueError("The server did not return the requested ZIP segment")
    return data


def read_member():
    # The pinned release uses a classic ZIP central directory with no comment.
    tail = subprocess.check_output([
        "curl", "-fsSL", "--retry", "2", "--max-filesize", "65536",
        "--range", "-65536", URL
    ])
    magic, _, _, _, entries, size, offset, comment = struct.unpack("<4s4H2LH", tail[-22:])
    if magic != b"PK\x05\x06" or comment:
        raise ValueError("Unexpected CTS archive footer")
    directory = get_range(offset, size)
    for _ in range(entries):
        fields = struct.unpack("<4s6H3L5H2L", directory[:46])
        if fields[0] != b"PK\x01\x02":
            raise ValueError("Invalid central directory entry")
        name = directory[46:46 + fields[10]]
        directory = directory[46 + sum(fields[10:13]):]
        if name != MEMBER:
            continue
        method, crc, compressed, original = fields[4], *fields[7:10]
        header = get_range(fields[-1], 30)
        if header[:4] != b"PK\x03\x04" or method != 8 or original != 105089213:
            raise ValueError("Unexpected dEQP member")
        start = fields[-1] + 30 + sum(struct.unpack("<HH", header[-4:]))
        decoder = zlib.decompressobj(-15)
        apk = decoder.decompress(get_range(start, compressed), original + 1)
        if len(apk) != original or not decoder.eof or binascii.crc32(apk) != crc:
            raise ValueError("Corrupt dEQP APK")
        return apk
    raise ValueError("Missing dEQP APK")


if __name__ == "__main__":
    Path("deqp-10_r16.apk").write_bytes(read_member())
