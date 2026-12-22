"""Read a local Pacific boot backup. Only report board and display metadata."""

import struct
import zlib
from pathlib import Path

MIB = 1024 * 1024
MAGIC = 0xD00DFEED


def cstring(data, offset):
    end = data.find(b'\x00', offset)
    if end < 0:
        raise ValueError("missing FDT string terminator")
    return data[offset:end].decode("ascii", errors="replace"), end + 1


def tree(data):
    magic, size, off, strings, _, _, _, _, nstr, ndata = struct.unpack_from(">10I", data)
    if magic != MAGIC or size > len(data) or max(strings + nstr, off + ndata) > size:
        raise ValueError("invalid appended device tree")
    body = data[off:off + ndata]
    names = data[strings:strings + nstr]
    stack, sensors, panels = [], [], []
    model = None
    i = 0
    while i < len(body):
        tag, = struct.unpack_from(">I", body, i)
        i += 4
        if tag == 1:  # FDT_BEGIN_NODE
            name, i = cstring(body, i)
            stack.append({"node": name})
        elif tag == 2 and stack:  # FDT_END_NODE
            node = stack.pop()
            if node.get("compatible") in ("oculus,minisensor", "oculus,lis2mdl"):
                sensors.append(node["node"])
            if any(part in node.get("qcom,mdss-dsi-panel-name", "").lower()
                   for part in ("nt57860", "nt36860")):
                panels.append({"name": node["qcom,mdss-dsi-panel-name"],
                               "hz": node.get("qcom,mdss-dsi-panel-framerate")})
        elif tag == 3 and stack:  # FDT_PROP
            length, name_offset = struct.unpack_from(">II", body, i)
            i += 8
            if length > len(body) - i:
                raise ValueError("truncated property")
            key, _ = cstring(names, name_offset)
            payload = body[i:i + length]
            if key == "model" and len(stack) == 1:
                model = cstring(payload, 0)[0]
            elif key in ("compatible", "qcom,mdss-dsi-panel-name"):
                stack[-1][key] = cstring(payload, 0)[0]
            elif key == "qcom,mdss-dsi-panel-framerate" and length == 4:
                stack[-1][key], = struct.unpack(">I", payload)
            i += length
        elif tag == 9 and not stack:  # FDT_END
            return {"model": model, "sensors": sensors, "panels": panels}, size
        elif tag != 4:  # FDT_NOP
            raise ValueError("unexpected device tree token")
        i = (i + 3) & ~3
    raise ValueError("incomplete device tree")


def inspect(path):
    """Parse only header v0 with a gzip kernel and appended DTBs. Never unpack the ramdisk."""
    with Path(path).open("rb") as stream:
        header = stream.read(48)
        magic, kernel, _, ramdisk, _, second, _, _, page, version, _ = struct.unpack("<8s10I", header)
        if magic != b"ANDROID!" or version or page != 4096 or second or kernel > 64 * MIB:
            raise ValueError("expected a 4096-byte-page Pacific v0 boot image")
        stream.seek(page)
        payload = stream.read(kernel)
        if len(payload) != kernel or stream.seek(0, 2) < ((page + kernel + page - 1) // page) * page + ramdisk:
            raise ValueError("truncated boot image")
    dec = zlib.decompressobj(31)
    dec.decompress(payload, 128 * MIB)
    if not dec.eof:
        raise ValueError("incomplete gzip stream or kernel over 128 MiB")
    tail = dec.unused_data
    trees = []
    while tail:
        dt, n = tree(tail)
        trees.append(dt)
        tail = tail[n:].lstrip(b"\x00")
    if not trees:
        raise ValueError("missing appended DTBs")
    return {"page": page, "kernel_bytes": kernel, "ramdisk_bytes": ramdisk,
            "image_header": 0, "compression": "gzip", "trees": trees}
