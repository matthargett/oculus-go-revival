#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Offline checks of the Pacific wired headphone path. Never boot or program hardware."""
import argparse
from pathlib import Path
import struct
from types import SimpleNamespace
from xml.etree import ElementTree as ET

from check import cells, require, tree
from lab import Lab
from probe import isolated

CARD = "/soc/sound-9335"
LPASS = "/soc/qcom,lpass@9300000"
SLIM = "/soc/slim@91c0000"
CODEC = SLIM + "/tasha_codec"
HP = "SND_DEVICE_OUT_HEADPHONES"
BUILTINS = """SND_SOC_MSM8996 SND_SOC_WCD9335 WCD9335_CODEC MSM_CDC_PINCTRL
SLIMBUS_MSM_NGD MSM_PIL_SSR_GENERIC MSM_ADSP_LOADER SND_SOC_MSM_QDSP6V2_INTF
SND_SOC_WCD_MBHC""".split()


def endpoint(nodes, ref):
    matches = [n for n in nodes.values() if n.get("phandle") == ref]
    require(len(ref) == 4 and len(matches) == 1, "unresolved phandle")
    node = matches[0]
    require(node.get("status", b"ok\0") in (b"ok\0", b"okay\0"), "disabled endpoint")
    return node


def wiring(nodes):
    card, codec, dsp = (nodes[p] for p in (CARD, CODEC, LPASS))
    for path, driver in [(CARD, "msm8996-asoc-snd-tasha"), (CODEC, "tasha-slim-pgd"),
                         (SLIM, "slim-ngd"), (LPASS, "pil-tz-generic")]:
        node = nodes[path]
        require(node["compatible"] == f"qcom,{driver}\0".encode() and
                node.get("status", b"ok\0") in (b"ok\0", b"okay\0"), path)
    require(card["qcom,model"] == b"msm8996-tasha-cdp-snd-card\0" and
            card["qcom,tasha-mclk-clk-freq"] == codec["qcom,cdc-mclk-clk-rate"] == cells(9600000),
            "card or master clock")
    require(card["qcom,msm-mbhc-hphl-swh"] == cells(1) and
            card["qcom,msm-mbhc-gnd-swh"] == cells(0), "MBHC switches")
    reset = endpoint(nodes, codec["qcom,wcd-rst-gpio-node"])
    irq = endpoint(nodes, codec["interrupt-parent"])
    for node, name, pin in [(reset, "qcom,cdc-rst-n-gpio", 64), (irq, "qcom,gpio-connect", 54),
                            (card, "qcom,msm-spk-l-ext-pa", 59), (card, "qcom,msm-spk-r-ext-pa", 60)]:
        value = node[name]
        require(endpoint(nodes, value[:4])["compatible"] == b"qcom,msm8996-pinctrl\0"
                and value[4:] == cells(pin, 0), name)
    index = card["asoc-cpu-names"].split(b"\0").index(b"msm-dai-q6-dev.16396")
    dai = endpoint(nodes, card["asoc-cpu"][4*index:4*index+4])
    require(dai["qcom,msm-dai-q6-dev-id"] == cells(16396), "SLIMBUS_6_RX DAI")
    require(dsp["qcom,firmware-name"] == b"adsp\0" and dsp["qcom,pas-id"] == cells(1), "ADSP PIL")
    region = endpoint(nodes, dsp["memory-region"])
    require(region["reg"] == cells(0, 0x8ea00000, 0, 0x2d00000), "peripheral reservation")
    require("qcom,tfa9888-reset-gpio" not in card and
            not any(b"tfa98" in n.get("compatible", b"") for n in nodes.values()), "unexpected TFA wiring")


def route(mixer, name, expected):
    paths = mixer.findall(f"path[@name='{name}']")
    require(len(paths) == 1, name)
    # Reject aliases, extra writes and duplicate controls. The default playback
    # route and speaker combinations are outside this diagnostic.
    require(len(paths[0]) == len(expected) and
            all(c.tag == "ctl" and set(c.attrib) == {"name", "value"} for c in paths[0]) and
            {c.get("name"): c.get("value") for c in paths[0]} == expected, name)


def policy(read):
    mixer = ET.fromstring(read("etc/mixer_paths_tasha.xml"))
    route(mixer, "headphones", {"SLIM RX2 MUX": "AIF4_PB", "SLIM RX3 MUX": "AIF4_PB",
          "SLIM_6_RX Channels": "Two", "RX INT1_2 MUX": "RX2", "RX INT2_2 MUX": "RX3",
          "RX INT1 DEM MUX": "CLSH_DSM_OUT", "RX INT2 DEM MUX": "CLSH_DSM_OUT"})
    for mode, mm in (("deep-buffer", 1), ("low-latency", 5)):
        route(mixer, mode + "-playback headphones", {f"SLIMBUS_6_RX Audio Mixer MultiMedia{mm}": "1"})
    platform = ET.fromstring(read("etc/audio_platform_info.xml"))
    entry = platform.find(f"backend_names/device[@name='{HP}']")
    acdb = platform.find(f"acdb_ids/device[@name='{HP}']")
    require(entry is not None and entry.get("backend") == "headphones" and
            entry.get("interface") == "SLIMBUS_6_RX" and acdb is not None and acdb.get("acdb_id") == "10",
            "headphone backend or calibration ID")
    require(read("etc/acdbdata/MTP/MTP_Headset_cal.acdb"), "headset calibration missing")
    primary = ET.fromstring(read("etc/audio_policy_configuration.xml")).find("modules/module[@name='primary']")
    require(primary is not None, "missing primary audio module")
    port = primary.find("devicePorts/devicePort[@tagName='Wired Headphones']")
    require(port is not None and port.get("type") == "AUDIO_DEVICE_OUT_WIRED_HEADPHONE"
            and port.get("role") == "sink", "wired headphone port")
    target = primary.find("routes/route[@sink='Wired Headphones']")
    for name in ("primary output", "deep_buffer"):
        profiles = primary.findall(f"mixPorts/mixPort[@name='{name}']/profile")
        require(target is not None and name in target.get("sources", "").split(",") and
                any(p.get("format") == "AUDIO_FORMAT_PCM_16_BIT" and p.get("samplingRates") == "48000" and
                    p.get("channelMasks") == "AUDIO_CHANNEL_OUT_STEREO" for p in profiles), name)


def firmware(read):
    # Inspect ELF32 program headers. PIL requests only file-backed PT_LOAD segments.
    # Bounds and lengths cannot verify signatures, authenticity or DSP compatibility.
    prefix = "vendor/firmware/adsp."
    mdt = read(prefix + "mdt")
    require(mdt[:7] == b"\x7fELF\x01\x01\x01" and len(mdt) >= 52, "ADSP ELF32")
    offset, = struct.unpack_from("<I", mdt, 28)
    step, count = struct.unpack_from("<HH", mdt, 42)
    require((offset, step, count) == (52, 32, 11) and len(mdt) >= offset+count*step, "Go MDT table")
    loads, files, zero = [], [], []
    for i in range(count):
        kind, _, _, phys, size, mem, flags, _ = struct.unpack_from("<8I", mdt, offset+i*step)
        if kind != 1:
            continue
        require(flags & (1 << 27) and 0 < mem and size <= mem and phys+mem <= 1 << 32,
                f"ADSP relocatable segment {i}")
        loads.append((phys, phys+mem))
        if size:
            name = f"b{i:02d}"
            require(size <= 8 << 20 and len(read(prefix + name)) == size, name)
            files.append(size)
        else:
            zero.append(i)
    require(len(files) == 7 and zero == [7, 10], "Go ADSP segments")
    loads.sort()
    require(all(a[1] <= b[0] for a, b in zip(loads, loads[1:])), "overlapping segments")
    span = loads[-1][1] - loads[0][0]
    require(span <= 0x2d00000, "ADSP exceeds peripheral reservation")
    return len(mdt)+sum(files), max(files), span


def audit(args, read):
    conf = (args.out / ".config").read_text().splitlines()
    for key in BUILTINS:
        require(f"CONFIG_{key}=y" in conf, key)
    require("CONFIG_HTC_AUDIO_DEBUG=y" not in conf, "HTC BUG() paths enabled")
    if args.stock_dtb:
        wiring(tree(args.stock_dtb.read_bytes()))
        print("Stock wiring checked against the same GPIO, clock, DAI and LPASS expectations")
    for variant in ("1.0", "1.1"):
        data = (args.out / f"arch/arm64/boot/dts/qcom/oculus-pacific-v{variant}.dtb").read_bytes()
        wiring(tree(data))
        lab = Lab(SimpleNamespace(imu=True, kgsl=True, venus=True))
        changed = tree(isolated(data, args.out/"scripts/dtc/dtc", True, lab))
        require(all(changed[p].get("status") == b"disabled\0" for p in (CARD, LPASS)),
                "audio isolation changed, review lab policy")
        print(f"v{variant} wiring OK, isolated lab disables LPASS and sound card")
    machine = (args.out / "sound/soc/msm/msm8996.o").read_bytes()
    require(b"tasha_rx4\0" in machine and b"msm-dai-q6-dev.16396\0" in machine, "missing RX4 link")
    if b"tfa98xx.7-0034\0" in machine:
        print("REVIEW donor machine contains TFA codec reference absent from both Go trees")
    if "CONFIG_MSM_QDSP6_APRV2=y" in conf and "CONFIG_MSM_QDSP6_APRV2_GLINK=y" not in conf:
        print("REVIEW APRv2 SMD selected, QDSP6V2 interface declares GLINK dependency")
    policy(read)
    print("Go XML 48 kHz stereo PCM16, SLIMBUS_6_RX MM1/MM5, headphone ACDB 10")
    total, largest, span = firmware(read)
    print(f"ADSP MDT + file-backed loads {total} bytes, largest {largest}, relocatable span {span:#x}")
    print("Offline audit complete. Playback remains untested.")


if __name__ == "__main__":
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("--out", type=Path, required=True, help="trusted Pacific Kbuild output")
    cli.add_argument("--system", type=Path, required=True, help="Go system directory or raw system_b.img")
    cli.add_argument("--stock-dtb", type=Path, help="optional local live Go DTB")
    args = cli.parse_args()
    if args.system.is_dir():
        audit(args, lambda name: (args.system / name).read_bytes())
    else:
        from dissect.extfs import ExtFS
        with args.system.open("rb") as stream:
            fs = ExtFS(stream)
            audit(args, lambda name: fs.get("/system/" + name).open().read())
