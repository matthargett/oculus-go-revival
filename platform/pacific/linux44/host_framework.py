#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Serve one verified activity image via an existing local ADB forward."""
import argparse
import hashlib
from pathlib import Path
import socket
import struct
import time

CHUNK = 131072


def serve(conn, f, size):
    start = time.monotonic()
    conn.settimeout(10)
    conn.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
    requested = set()
    count = total = 0
    pending = b""
    while True:
        if count:
            conn.settimeout(360)
        part = conn.recv(4 - len(pending))
        if not part:
            if pending:
                raise ValueError("partial host request")
            print("stopped", count, total, len(requested), flush=True)
            return count
        pending += part
        if len(pending) < 4:
            continue
        index, = struct.unpack("<I", pending)
        pending = b""
        off = index * CHUNK
        if off >= size:
            raise ValueError("outside fixed image")
        f.seek(off)
        data = f.read(min(CHUNK, size - off))
        if len(data) != min(CHUNK, size - off):
            raise ValueError("short image")
        conn.settimeout(5)
        conn.sendall(data)
        requested.add(index)
        count += 1
        total += len(data)
        print(f"{time.monotonic()-start:.3f} chunk={index} requests={count}"
              f" unique={len(requested)} bytes={total}", flush=True)


def main():
    from lineage_lab import activity_volume
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("--port", type=int, required=True)
    cli.add_argument("--compact-activities", action="store_true")
    cli.add_argument("image", type=Path)
    args = cli.parse_args()
    size, expected = activity_volume(args.compact_activities)
    if not args.image.is_file() or args.image.stat().st_size != size:
        raise SystemExit("wrong host volume size")
    with args.image.open("rb") as f:
        h = hashlib.sha256()
        for data in iter(lambda: f.read(CHUNK), b""):
            h.update(data)
        if h.hexdigest() != expected:
            raise SystemExit("wrong host volume hash")
        deadline = time.monotonic() + 60
        while time.monotonic() < deadline:
            try:
                conn = socket.create_connection(("127.0.0.1", args.port), 3)
            except OSError:
                time.sleep(.2)
                continue
            with conn:
                if serve(conn, f, size):
                    return
            time.sleep(.2)
    raise SystemExit("no host client")


if __name__ == "__main__":
    main()
