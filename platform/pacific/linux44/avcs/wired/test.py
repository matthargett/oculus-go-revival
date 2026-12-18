#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Host-only negative tests for the Pacific candidate. No system image required."""
import argparse
from copy import deepcopy
import os
from pathlib import Path
import shlex
import subprocess
import tempfile
from xml.etree import ElementTree as ET

from audit import (HERE, OUT, PATH, CLOCK, LOW, RX, base, cells, clock_ids,
                   graph, normalize, selected, sources, wiring)


def rejected(fn, *args):
    try:
        fn(*args)
    except ValueError:
        return
    raise RuntimeError(f"{fn.__name__} accepted a deliberately invalid route")


def test_mixer():
    doc = ET.Element("mixer")
    hp = ET.SubElement(doc, "path", name=OUT)
    for name, val in (("SLIM RX2 MUX","AIF4_PB"), ("SLIM RX3 MUX","AIF4_PB"),
                      ("SLIM_6_RX Channels","Two"), ("RX INT1_2 MUX","RX2"),
                      ("RX INT2_2 MUX","RX3"), ("RX INT1 DEM MUX","CLSH_DSM_OUT"),
                      ("RX INT2 DEM MUX","CLSH_DSM_OUT")):
        ET.SubElement(hp,"ctl",name=name,value=val)
    route = ET.SubElement(doc, "path", name=PATH)
    ET.SubElement(route, "ctl", name="SLIMBUS_6_RX Audio Mixer MultiMedia5", value="1")
    result = selected(doc)
    for parent in (0, 1):
        for family in ("speaker", "speaker-and-headphones", "lineout", "ANC HPHL PA"):
            bad = deepcopy(doc)
            ET.SubElement(bad[parent], "path", name=family)
            rejected(selected, bad)
        for key in ("SLIMBUS_0_RX Audio Mixer MultiMedia5", "RX3 Digital Volume", "LINEOUT1"):
            bad = deepcopy(doc)
            ET.SubElement(bad[parent], "ctl", name=key, value="1")
            rejected(selected, bad)
    bad = deepcopy(doc)
    bad[0][0], bad[0][1] = bad[0][1], bad[0][0]
    rejected(selected, bad)
    bad = deepcopy(doc)
    bad[0][2].set("value", "One")
    rejected(selected, bad)
    return result


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("tree",type=Path)
    p.add_argument("out",type=Path)
    a = p.parse_args()
    controls = test_mixer()
    codec = sources(a.tree, controls)
    for changed in ('{"LINEOUT1", NULL, "RX INT1 DAC"}',
                    '{"SPK1 OUT", NULL, "SLIM RX3"}',
                    '{"RX INT1 DAC", NULL, "SLIM RX3"}'):
        rejected(graph, codec+"\n"+changed, controls)
    ids = clock_ids(a.tree, False)
    for i,model in enumerate((b"Oculus Pacific CNC\0", b"Oculus Pacific EVT\0")):
        nodes = normalize((a.out/f"arch/arm64/boot/dts/qcom/oculus-pacific-v1.{i}.dtb").read_bytes())
        wiring(nodes, model, ids)
        for path, key, value in (
                (base.CARD, "qcom,audio-routing", b"RX_BIAS\0MCLK\0Lineout_1 amp\0LINEOUT1\0"),
                (base.CARD, "qcom,us-euro-gpios", bytes(12)),
                (base.CARD, "qcom,msm-spk-r-ext-pa", bytes(12)),
                (base.CODEC, "cdc-vdd-rx-h-supply", nodes[base.CARD]["pa-vdd-supply"]),
                (base.CODEC, "clocks", bytes(16)),
                (RX, "qcom,msm-dai-q6-dev-id", cells(16384)),
                (CLOCK, "qcom,audio-ref-clk-gpio", bytes(12)),
                (LOW, "qcom,latency-level", b"ultra\0")):
            bad = nodes.copy()
            bad[path] = dict(nodes[path], **{key:value})
            rejected(wiring, bad, model, ids)
    print("PASS rejected 16 mixer, 3 DAPM and 16 board alterations", flush=True)
    with tempfile.TemporaryDirectory() as temp:
        exe = Path(temp)/"check"
        subprocess.run([*shlex.split(os.environ.get("HOSTCC", "cc")),
                        "-O2", "-std=c11", "-Wall", "-Wextra", "-Werror",
                        "-Wno-unused-parameter", HERE/"test.c", "-o", exe],
                       cwd=temp, check=True)
        subprocess.run([exe], cwd=temp, check=True)


if __name__ == "__main__":
    main()
