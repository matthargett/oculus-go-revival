# SPDX-License-Identifier: Apache-2.0
"""Build only the four pinned, unmodified upstream Monado shaders."""
from pathlib import Path
import hashlib
import os
import subprocess
import sys

SHADERS = {
    "layer_projection.vert": "dc87ccc6639fbe4f073c9239f82fef8e13487ed799799f1da4331a5bffedc50d",
    "layer_projection.frag": "d87e29f7a17d7412430acd63e7bdcb6d488269cdf2466e003da7ab1223969a5c",
    "layer_quad.vert": "db2f883822c4dbd6647cf9cdda8465197bb54c85e9e0c7d95ee736ed0f620b38",
    "layer_quad.frag": "f65893f31e9f31216be15ad9e67fcf92bda6d2162e942694045acbf86410de97",
}


def build(source, dest, tools):
    for name, expected in SHADERS.items():
        path = source / name
        if hashlib.sha256(path.read_bytes()).hexdigest() != expected:
            raise ValueError("Unexpected shader " + name)
        output = dest / (name + ".spv")
        subprocess.run([tools / "glslc", "--target-env=vulkan1.0", path, "-o", output], check=True)
        subprocess.run([tools / "spirv-val", "--target-env", "vulkan1.0", output], check=True)
        print("alignas(4) static const unsigned char", name.replace(".", "_"), "[] = {")
        data = output.read_bytes()
        for i in range(0, len(data), 24):
            print(",".join(map(str, data[i:i + 24])) + ",")
        print("};")


if __name__ == "__main__":
    build(Path(os.environ["MONADO"]) / "src/xrt/auxiliary/render/shaders",
          Path(sys.argv[1]), Path(os.environ["SHADER_TOOLS"]))
