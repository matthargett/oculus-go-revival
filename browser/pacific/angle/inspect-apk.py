#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-3-Clause
"""Inspect the pinned APK's library table and ELF linkage without extracting it."""
import argparse
import hashlib
import json
import mmap
from pathlib import Path
import re
import struct
import zipfile

PIN = "4324252a67fa68f56835e192bdfa9160f73b22d1048241d398411327e2b37f7f"
LIB = "lib/arm64-v8a/libchrome.so"
OPTIONS = ("use-dynamic-angle", "use-angle", "use-cmd-decoder", "enable-angle-features",
           "disable-angle-features", "OVR_multiview2", "OCULUS_multiview",
           "supportsMultiview", "bresenhamLineRasterization", "supportsImageFormatList")


def inspect(path):
    with path.open("rb") as f, mmap.mmap(f.fileno(), 0, access=mmap.ACCESS_READ) as data:
        digest = hashlib.sha256(data).hexdigest()
        if digest != PIN:
            raise ValueError("Expected the pinned arm64 ChromePublic APK")
        with zipfile.ZipFile(f) as apk:
            entry = apk.getinfo(LIB)
            libraries = sorted(k for k in apk.namelist() if k.endswith(".so"))
        if entry.compress_type != zipfile.ZIP_STORED:
            raise ValueError("Expected uncompressed native library")
        # Local header, file name and extra fields precede the mapped ELF.
        filename, extra = struct.unpack_from("<HH", data, entry.header_offset + 26)
        start = entry.header_offset + 30 + filename + extra
        elf = struct.unpack_from("<16sHHIQQQIHHHHHH", data, start)
        if elf[0][:6] != b"\x7fELF\x02\x01" or elf[2] != 183:
            raise ValueError("Expected ELF64 little-endian AArch64")
        sections = [struct.unpack_from("<IIQQQQIIQQ", data, start + elf[6] + i * elf[11])
                    for i in range(elf[12])]

        def string(table, position):
            offset = start + table[4] + position
            return data[offset:data.find(b"\0", offset, start + table[4] + table[5])].decode()

        needed, imports = [], []
        for section in sections:
            if section[1] not in (6, 11):  # SHT_DYNAMIC, SHT_DYNSYM
                continue
            strings = sections[section[6]]
            for pos in range(0, section[5], section[9]):
                offset = start + section[4] + pos
                if section[1] == 6:
                    tag, key = struct.unpack_from("<QQ", data, offset)
                    if tag == 1:  # DT_NEEDED
                        needed.append(string(strings, key))
                else:
                    key, _, _, index = struct.unpack_from("<IBBH", data, offset)
                    symbol = string(strings, key)
                    if index == 0 and re.match(r"^(egl|gl[A-Z]|vk[A-Z])", symbol):
                        imports.append(symbol)
        strings = {s: data.find(s.encode() + b"\0", start, start + entry.file_size) != -1
                   for s in OPTIONS}
        return {"apk": digest, "libraries": libraries, "libchrome": {
            "bytes": entry.file_size, "machine": "AArch64", "needed": needed,
            "graphicsImports": imports, "stringPresent": strings}}


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("apk", type=Path)
    print(json.dumps(inspect(parser.parse_args().apk), indent=2))
