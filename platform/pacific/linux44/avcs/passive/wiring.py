#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Check the shared display and speaker supply in compiled Pacific DTBs."""
import argparse
from pathlib import Path
import struct
import sys

CARD = "/soc/sound-9335"
DSI = "/soc/qcom,mdss_dsi@0/qcom,mdss_dsi_ctrl0@994000"
TLMM = "/soc/pinctrl@1010000"


def check(nodes,model):
    def require(ok,why):
        if not ok:
            raise ValueError(why)
    card = nodes[CARD]
    require(nodes["/"]["model"]==model,"model")
    rail = card["pa-vdd-supply"]
    require(len(rail)==4 and nodes[DSI]["bl_ic-supply"]==rail,"different rail")
    names = [n.get("regulator-name") for n in nodes.values() if n.get("phandle")==rail]
    require(names==[b"pmi8994_boost_5v\0"], "boost reference")
    power = "/soc/dsi_panel_pwr_supply/qcom,panel-supply-entry@4"
    require(nodes[power]["qcom,supply-name"]==b"bl_ic\0","panel supply")
    require(card["pinctrl-names"]==b"spk_ext_pa_active\0spk_ext_pa_suspend\0","state order")
    phandles = [b"",b""]
    for side,pin in (("l",59),("r",60)):
        signal = f"gpio{pin}\0".encode()
        gpio = card[f"qcom,msm-spk-{side}-ext-pa"]
        require(gpio==nodes[TLMM]["phandle"]+struct.pack(">II",pin,0),"active high polarity")
        for index,mode in enumerate(("active","sleep")):
            path = f"{TLMM}/spk_{side}_ext_pa/spk_{side}_{mode}"
            phandles[index] += nodes[path]["phandle"]
            mux,config = nodes[path+"/mux"],nodes[path+"/config"]
            require(mux["pins"]==config["pins"]==signal and mux["function"]==b"gpio\0","mux")
            require(("output-high" in config)==(mode=="active") and
                    ("output-low" in config)==(mode=="sleep"),"logic level")
    require(card["pinctrl-0"]==phandles[0] and card["pinctrl-1"]==phandles[1],"state mapping")
    return rail.hex()


if __name__=="__main__":
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("lab",type=Path)
    p.add_argument("out",type=Path)
    a=p.parse_args()
    sys.path.insert(0,str(a.lab))
    from check import tree
    for revision,model in enumerate((b"Oculus Pacific CNC\0",b"Oculus Pacific EVT\0")):
        f=a.out/f"arch/arm64/boot/dts/qcom/oculus-pacific-v1.{revision}.dtb"
        nodes=tree(f.read_bytes())
        print(f"1.{revision} shared pmi8994_boost_5v handle {check(nodes,model)}, GPIO59/60 active high")
        for path,key in ((CARD,"pa-vdd-supply"), (DSI,"bl_ic-supply"), (CARD,"qcom,msm-spk-l-ext-pa"),
                         (CARD,"pinctrl-1"), (TLMM+"/spk_r_ext_pa/spk_r_sleep/config","output-low")):
            bad=nodes.copy()
            bad[path]=nodes[path].copy()
            if key=="output-low":
                del bad[path][key]
            else:
                bad[path][key]=bytes(len(nodes[path][key]))
            try:
                check(bad,model)
            except ValueError:
                continue
            raise SystemExit("missed altered "+key)
    print("Rejected all ten invalid wiring cases")
