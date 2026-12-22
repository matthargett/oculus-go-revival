"""Stage the exact file-backed segments from the tested Go system."""
from hashlib import sha256
from check import require

# b07 and b10 have no file data. The kernel zero-fills these loads.
MANIFEST = {
    "adsp.b02": (382776, "718743102e41ffa3a189056cc11d268102a3d83e643897c481062e14ef317352"),
    "adsp.b03": (103648, "7b3c9c0ac7b79bd7c25df742323abf9749ce534b68d04c990c88221ba8e3b3da"),
    "adsp.b04": (876, "909992a2ff611758b74bbdc28126b46538a4cd4cc911d1730e691c443f237e53"),
    "adsp.b05": (2316554, "289cb2819fbf11cfc7ed9bf5c7ebaffb4088e34258582e7b2e84eede204ad26e"),
    "adsp.b06": (66899, "daca5bc25f921db52d197241e51397db4e39b633034e333a1689b071840e411b"),
    "adsp.b08": (6441656, "a2415250246d09a0ced2f98a5baaabe57a3bb9232b466249827f7efe39a3ce92"),
    "adsp.b09": (1221649, "aa4846d7c7a0be0d9e355048a5cbc84690689df331051cb3414c10236f3c8a6e"),
    "adsp.mdt": (7196, "33da317fd8b8d7d8f647027fb263d8ab191e36710f74f0d21d1abdf2c673a8b7"),
}


def stage(src, root):
    spec = "dir /lib 0755 0 0\ndir /lib/firmware 0755 0 0\n"
    for name, (size, digest) in MANIFEST.items():
        path = src / name
        require(path.is_file() and not path.is_symlink() and path.stat().st_size == size,
                "unexpected ADSP input " + name)
        data = path.read_bytes()
        require(sha256(data).hexdigest() == digest, "wrong Go firmware " + name)
        (root / name).write_bytes(data)
        spec += f"file /lib/firmware/{name} {name} 0400 0 0\n"
    return spec
