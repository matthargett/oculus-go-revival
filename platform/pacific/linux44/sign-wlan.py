#!/usr/bin/env python3
"""Sign a fresh copy of the matching QCA module and check the detached signature."""
import argparse
from pathlib import Path
import struct
import subprocess
import tempfile

from check import require


def sign(out, dest):
    key = out / "certs/signing_key.pem"
    cert = out / "certs/signing_key.x509"
    src = out / "drivers/staging/qcacld-2.0/wlan.ko"
    raw = src.read_bytes()
    require(raw[:6] == b"\x7fELF\x02\x01" and raw[18:20] == b"\xb7\x00", "expected ARM64 module")
    require(b"vermagic=4.4.302-pacific " in raw, "wrong module version")
    require(cert.read_bytes() in (out / "arch/arm64/boot/Image").read_bytes(),
            "certificate missing from kernel")
    trailer = b"~Module signature appended~\n"
    require(not raw.endswith(trailer), "input module is already signed")
    with tempfile.TemporaryDirectory() as tmp:
        folder = Path(tmp)
        module, pem, sig = folder / "wlan.ko", folder / "cert.pem", folder / "signature.der"
        subprocess.run([out / "scripts/sign-file", "sha512", key, cert, src, module], check=True)
        signed = module.read_bytes()
        require(signed.endswith(trailer), "missing signature")
        offset = len(signed) - len(trailer) - 12
        size, = struct.unpack_from(">I", signed, offset + 8)
        require(signed[:offset - size] == raw and 0 < size < offset, "module changed")
        sig.write_bytes(signed[offset - size:offset])
        subprocess.run(["openssl", "x509", "-inform", "DER", "-in", cert, "-out", pem], check=True)
        # Certificates are explicitly pinned to this build's kernel, with no CA trust involved.
        subprocess.run(["openssl", "cms", "-verify", "-noverify", "-nointern", "-binary",
                        "-in", sig, "-inform", "DER", "-content", src, "-certfile", pem],
                       stdout=subprocess.DEVNULL, check=True)
        with dest.open("xb") as stream:
            stream.write(signed)
        print("Signed ARM64 wlan.ko verified against certificate embedded in Image")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("out", type=Path)
    parser.add_argument("dest", type=Path)
    args = parser.parse_args()
    sign(args.out, args.dest)
