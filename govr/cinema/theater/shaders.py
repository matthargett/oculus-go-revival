"""Compile the theater projection and inverse resolve. Output one private C++ header."""
import struct
import subprocess
import sys
from pathlib import Path

tool, out = map(Path, sys.argv[1:])
src = Path(__file__).resolve().parent
with (out/"theater_spv.h").open("w") as header:
    for stage in ("scene", "resolve"):
        for suffix in ("vert", "frag"):
            name = f"vk_{stage}_{suffix}"
            file = src / ("triangle.vert" if suffix == "vert" else stage+".frag")
            spv = out / (name+".spv")
            flags = ["-DSTEREO"] if stage == "scene" else []
            subprocess.run([tool/"glslc", "--target-env=vulkan1.1", "-O", *flags, file, "-o", spv],
                           check=True)
            subprocess.run([tool/"spirv-val", "--target-env", "vulkan1.1", spv], check=True)
            words = (hex(w[0]) for w in struct.iter_unpack("<I", spv.read_bytes()))
            print("constexpr uint32_t " + name + "[]={" + ",".join(words) + "};", file=header)
