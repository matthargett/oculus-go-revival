"""Validate a local Pacific v6 distortion file and retain just the RGB tangent pairs."""
from math import isfinite
from struct import unpack_from, iter_unpack
from check import require


def vertices(data):
    require(len(data) == 72 + 33*66*24, "unexpected mesh length")
    header = unpack_from("<8I4f6I", data)
    require(header[0] == 0x56347806 and header[6:8] == (32, 32), "expected Go 32x32 mesh")
    require(header[12:] == (2560, 1440, 1024, 1024, 90, 90), "unexpected display or FOV")
    for observed, nominal in zip(header[8:12], (.0635, 0., .12096, .06804)):
        require(abs(observed-nominal) < 1e-6, "unexpected optical geometry")
    raw = data[72:]
    pairs = list(iter_unpack("<6f", raw))
    for index, vertex in enumerate(pairs):
        row, u = divmod(index, 66)
        require(all(isfinite(f) and abs(f) < 8 for f in vertex), "bad tangent")
        for k in (0, 2, 4):
            if u % 33:
                require(vertex[k] > pairs[index-1][k], "nonmonotone horizontal coordinate")
            if row:
                require(vertex[k+1] > pairs[index-66][k+1], "nonmonotone vertical coordinate")
    for eye, center in enumerate((608.04, 1951.96)):
        cell = int(center / 40) % 32
        index = 16*66 + eye*33 + cell
        for k in (0, 2, 4):
            lo, hi = pairs[index][k], pairs[index+1][k]
            actual = eye*1280 + 40*(cell - lo/(hi-lo))
            require(abs(actual-center) < 2 and abs(pairs[index][k+1]) < .003,
                    "unexpected tangent origin")
    return raw
