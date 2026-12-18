#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Check Pacific's stock and ported wired signal path, entirely offline."""
import argparse
from pathlib import Path
import re
import sys
from xml.etree import ElementTree as ET

HERE = Path(__file__).resolve().parent
sys.path[:0] = [str(HERE.parents[1]), str(HERE.parent / "passive")]
import audio_audit as base
import wiring as amps
from check import tree, cells, require

CLOCK = "/soc/audio_ext_clk"
PM = "/soc/qcom,spmi@400f000/qcom,pm8994@0"
LOW = "/soc/qcom,msm-pcm-low-latency"
RX = "/soc/qcom,msm-dai-q6/qcom,msm-dai-q6-sb-6-rx"
PATH = "low-latency-playback headphones"
OUT = "headphones"


def normalize(data):
    nodes = tree(data)
    canonical = {re.sub("@0+(?=[1-9a-f])", "@", p): v for p, v in nodes.items()}
    require(len(canonical) == len(nodes), "ambiguous DT path")
    return canonical


def wiring(nodes, model, ids):
    base.wiring(nodes)
    amps.check(nodes, model)
    card, codec, clk = (nodes[n] for n in (base.CARD, base.CODEC, CLOCK))
    for kind, name, path in (("platform", "msm-pcm-dsp.1", LOW),
                             ("platform", "msm-pcm-routing", "/soc/qcom,msm-pcm-routing"),
                             ("cpu", "msm-dai-q6-dev.16396", RX)):
        names = card[f"asoc-{kind}-names"].split(b"\0")[:-1]
        refs = card["asoc-" + kind]
        require(len(names)*4 == len(refs) and names.count(name.encode()) == 1, name)
        index = names.index(name.encode())*4
        require(base.endpoint(nodes, refs[index:index+4]) is nodes[path], path)
    require(nodes[LOW]["qcom,msm-pcm-dsp-id"] == cells(1) and
            nodes[LOW]["qcom,msm-pcm-low-latency"] == b"" and
            nodes[LOW]["qcom,latency-level"] == b"regular\0", "MM5 mode")
    require(codec["clock-names"] == b"wcd_clk\0wcd_native_clk\0" and
            codec["clocks"] == b"".join(clk["phandle"]+cells(i) for i in ids),
            "codec clock provider or IDs")
    require(codec["elemental-addr"] == bytes.fromhex("0001a0011702") and
            codec["qcom,cdc-slim-ifd-elemental-addr"] == bytes.fromhex("0000a0011702"),
            "Tasha PGD/IFD")
    require(card["qcom,us-euro-gpios"] == nodes[PM+"/mpps"]["phandle"]+cells(2,0),
            "jack polarity select")
    require(clk["qcom,audio-ref-clk-gpio"] == nodes[PM+"/gpios"]["phandle"]+cells(15,0),
            "audio reference source")
    require(b"RX_BIAS\0MCLK\0" in card["qcom,audio-routing"], "RX bias supply")
    require(not re.search(rb"spk|speaker|lineout", card["qcom,audio-routing"], re.I),
            "unexpected speaker or lineout edge")
    supplies = ("cdc-vdd-buck", "cdc-buck-sido", "cdc-vdd-tx-h", "cdc-vdd-rx-h", "cdc-vddpx-1")
    require(codec["qcom,cdc-static-supplies"] == b"".join(x.encode()+b"\0" for x in supplies),
            "codec rail names")
    for supply in supplies:
        rail = base.endpoint(nodes, codec[supply+"-supply"])
        require(rail["regulator-name"] == b"pm8994_s4\0" and
                codec["qcom,"+supply+"-voltage"] == cells(1800000,1800000), supply)
    reset = base.endpoint(nodes, codec["qcom,wcd-rst-gpio-node"])
    irq = base.endpoint(nodes, codec["interrupt-parent"])
    for node, index, pin, function, condition in (
            (irq, 0, 54, "gpio", "input-enable"),
            (reset, 0, 64, "gpio", "output-high"),
            (reset, 1, 64, "gpio", "output-low"),
            (clk, 0, 69, "spkr_i2s", "bias-pull-down"),
            (clk, 1, 69, "spkr_i2s", "bias-disable")):
        pinref = node[f"pinctrl-{index}"]
        pinctrl = base.endpoint(nodes, pinref)
        group = next(k for k,v in nodes.items() if v is pinctrl)
        mux, config = nodes[group+"/mux"], nodes[group+"/config"]
        require(mux["pins"] == config["pins"] == f"gpio{pin}\0".encode() and
                mux["function"] == (function+"\0").encode() and condition in config,
                f"GPIO{pin} mux and state {index}")


def clock_ids(root, stock):
    name = "msm-clocks-8996.h" if stock else "audio-ext-clk.h"
    data = (root / "include/dt-bindings/clock" / name).read_text()
    return tuple(int(re.search(r"#define\s+"+n+r"\s+(0x[\da-fA-F]+)",data)[1],16)
                 for n in ("clk_audio_pmi_clk", "clk_audio_ap_clk2"))


def selected(mixer):
    # Ordering matters. tasha_get_channel_map walks the list populated by list_add_tail.
    base.route(mixer, PATH, {"SLIMBUS_6_RX Audio Mixer MultiMedia5": "1"})
    base.route(mixer, OUT, {"SLIM RX2 MUX": "AIF4_PB", "SLIM RX3 MUX": "AIF4_PB",
               "SLIM_6_RX Channels": "Two", "RX INT1_2 MUX": "RX2", "RX INT2_2 MUX": "RX3",
               "RX INT1 DEM MUX": "CLSH_DSM_OUT", "RX INT2 DEM MUX": "CLSH_DSM_OUT"})
    for name in (OUT, PATH):
        path = mixer.find(f"path[@name='{name}']")
        require(path.attrib == {"name": name} and all(not len(x) for x in path),
                "nested mixer control or path alias")
    controls = {p.get("name"): p.get("value") for p in mixer.find(f"path[@name='{OUT}']")}
    require([k for k in controls if k.startswith("SLIM RX")] == ["SLIM RX2 MUX", "SLIM RX3 MUX"],
            "reversed AIF4 channels")
    return controls


def plain(source):
    return re.sub(r'/\*.*?\*/|//[^\n]*', '', source, flags=re.S)


def graph(codec, controls):
    # Include all literal unconditional routes and only the explicitly selected muxes.
    edges = re.findall(r'{\s*"([^"]+)"\s*,\s*(NULL|"[^"]+")\s*,\s*"([^"]+)"\s*}', codec)
    for i, channel in ((2, "HPHL"), (3, "HPHR")):
        first = f"SLIM RX{i} MUX"
        require((first, '"AIF4_PB"', "AIF4 PB") in edges, "missing AIF4 edge")
        seen = {first}
        while True:
            reached = {sink for sink, switch, source in edges if source in seen and
                       (switch == "NULL" or controls.get(sink) == switch[1:-1])}
            if reached <= seen:
                break
            seen |= reached
        prefix = f"RX INT{i-1}"
        expected = {first, f"SLIM RX{i}", prefix+"_2 MUX", channel, channel+" PA",
                    "ANC "+channel, "ANC "+channel+" PA"}
        expected.update(prefix+" "+x for x in ("SEC MIX", "MIX2", "INTERP", "DEM MUX", "DAC"))
        require(seen == expected, "changed DAPM path at " + first)
        for widget in ("ANC "+channel, "ANC "+channel+" PA"):
            require(f'snd_soc_dapm_disable_pin(dapm, "{widget}")' in codec,
                    "ANC default must be reviewed")


def sources(root, controls):
    soc = root / "sound/soc"
    machine = plain((soc / "msm/msm8996.c").read_text())
    codec = plain((soc / "codecs/wcd9335.c").read_text())
    route = plain((soc / "msm/qdsp6v2/msm-pcm-routing-v2.c").read_text())
    for data, strings in (
        (machine, ("slim6_rx_sample_rate = SAMPLING_RATE_48KHZ",
                   "slim6_rx_bit_format = SNDRV_PCM_FORMAT_S16_LE",
                   "MSM_FRONTEND_DAI_MULTIMEDIA5", "MSM_BACKEND_DAI_SLIMBUS_6_RX",
                   '"tasha_rx4"', '"msm-dai-q6-dev.16396"')),
        (codec, ('"tasha_rx4"', "list_add_tail(&core->rx_chs[port_id].list,",
                 "rx_slot[i++] = ch->ch_num", "tasha_get_channel_map")),
        (route, ('"SLIMBUS_6_RX Audio Mixer", "MultiMedia5", "MM_DL5"',
                 '"SLIMBUS_6_RX", NULL, "SLIMBUS_6_RX Audio Mixer"',
                 '"MM_DL5", "MultiMedia5 Playback"'))):
        for marker in strings:
            require(marker in data, "changed path " + marker)
    for direction, start, count in (("rx",144,13), ("tx",128,16)):
        found = re.findall(direction + r"_ch\[TASHA_\w+_MAX\]\s*=\s*{([^}]+)}", machine)
        require(len(found) == 1 and list(map(int, re.findall(r"\d+", found[0]))) ==
                list(range(start, start+count)), "codec slot assignments")
    graph(codec, controls)
    return codec


def main():
    p = argparse.ArgumentParser(description=__doc__)
    for arg in ("stock", "tree", "out", "system", "cnc", "evt"):
        p.add_argument(arg, type=Path)
    a = p.parse_args()
    if a.system.is_dir():
        read = lambda name: (a.system / name).read_bytes()
        base.policy(read)
        mixer = ET.fromstring(read("etc/mixer_paths_tasha.xml"))
    else:
        from dissect.extfs import ExtFS
        with a.system.open("rb") as stream:
            fs = ExtFS(stream)
            read = lambda name: fs.get("/system/"+name).open().read()
            base.policy(read)
            mixer = ET.fromstring(read("etc/mixer_paths_tasha.xml"))
    controls = selected(mixer)
    for root, old in ((a.stock, True), (a.tree, False)):
        ids = clock_ids(root, old)
        sources(root, controls)
        for i, path in enumerate((a.cnc, a.evt)):
            if not old:
                path = a.out/f"arch/arm64/boot/dts/qcom/oculus-pacific-v1.{i}.dtb"
            model = (b"Oculus Pacific CNC\0", b"Oculus Pacific EVT\0")[i]
            nodes = normalize(path.read_bytes())
            wiring(nodes, model, ids)
            print("3.18" if old else "4.4", model.decode().strip("\0"),
                  "wcd_clk/wcd_native_clk", *(hex(x) for x in ids))
    print("PASS offline stock wiring and ordered MM5 AIF4 slots 146/147, headset ACDB present")
    print("BLOCKED hardware startup requires a separate analog and isolation review")


if __name__ == "__main__":
    main()
