#!/usr/bin/env python3
"""Compare a compiled Pacific 4.4 DTB against its 3.18 DTB, without bootargs."""

import argparse
from pathlib import Path
import re
import struct

from check import tree


def canonical(path):
    # The donor removed unit-address padding. Its HDMI splash label differs
    # but the reserved reg tuple itself must be byte-identical.
    path = re.sub(r"@0+(?=[1-9a-fA-F])", "@", path)
    return path.replace("cont_splash_mem_hdmi@bdd00000", "cont_splash_mem_hdmi@b1c00000")


HANDLES = {
    "memory-region", "interrupt-parent", "phys", "ufs-qcom-crypto",
    "qcom,thermal-handle", "qcom,mdss-mdp", "qcom,config-select",
    "qcom,panel-supply-entries", "qcom,dsi-pref-prim-pan", "qcom,pmic-revid",
    "qcom,mdss-fb-map-prim", "qcom,mdss-fb-map-sec", "qcom,battery-data",
    "qcom,dcin-vadc",
}
BOARD = re.compile(
    r"^/(?:reserved-memory|ramoops|qcom,battery-data|soc/(?:"
    r"qcom,ion/qcom,ion-heap@30|ufsice@630000|ufsphy@627000|"
    r"spi@7579000|i2c@75ba000/lis2mdl@1e|gpio-leds|"
    r"pinctrl@1010000/(?:spi_5|lis2mdl_magn_irq_config)|"
    r"qcom,msm-thermal|qcom,bcl|dsi_panel_pwr_supply|qcom,mdss_dsi@0|"
    r"qcom,mdss_mdp@900000/qcom,mdss_dsi_(?:boe|jdi)_2k_[^/]+|"
    r"qcom,spmi@400f000/(?:qcom,pmi8994@3/qpnp-labibb-regulator|"
    r"qcom,pmi8994@2/qcom,power-on@800|qcom,pm8994@0/(?:gpios/gpio@ca00|mpps/mpp@a400))"
    r"))(?:/|$)"
)
UFS = "/soc/ufshc@624000"
PMI = "/soc/qcom,spmi@400f000/qcom,pmi8994@2"
CHG = PMI + "/qcom,qpnp-smbcharger"
FG = PMI + "/qcom,fg"
USB = "/soc/ssusb@6a00000"
PHY = "/soc/qusb@7411000"
SUPPLY = "/soc/dsi_panel_pwr_supply/qcom,panel-supply-entry@0"


def hardware(nodes):
    handles = {node.get("phandle", node.get("linux,phandle")): canonical(p)
               for p, node in nodes.items() if "phandle" in node or "linux,phandle" in node}

    def value(key, raw):
        # Resolve only the fixed-width reference lists used by the checked nodes.
        if key in HANDLES or key.endswith("-supply") or re.fullmatch(r"pinctrl-\d+", key):
            stride = 4
        elif key in ("clocks", "resets"):
            stride = 8
        elif key in ("interrupts-extended", "gpios") or key.endswith(("-gpio", "-gpios")):
            stride = 12
        else:
            return raw
        if not raw or len(raw) % stride:
            raise ValueError(f"unexpected reference width in {key}")
        return tuple((handles[raw[i:i + 4]], raw[i + 4:i + stride])
                     for i in range(0, len(raw), stride))

    report = {}
    for name, node in nodes.items():
        path = canonical(name)
        keys = node.keys() - {"phandle", "linux,phandle", "spmi-dev-container"}
        if path == "/":
            keys &= {"model", "compatible", "qcom,msm-id", "qcom,pmic-id", "qcom,board-id"}
        elif path == UFS:
            # The 4.4 UFS driver owns reset and uses qcom,ufshc.
            keys -= {"compatible", "reset-names", "resets", "non-removable"}
        elif path in (FG, CHG):
            keys -= {"dpdm-supply"}
        elif path == PHY:
            keys &= {"reg", "reg-names", "qcom,qusb-phy-init-seq"}
        elif path == SUPPLY:
            # 4.4 adds a 20 ms VDDIO settling delay.
            keys -= {"qcom,supply-post-on-sleep"}
        elif not BOARD.match(path):
            continue
        if path in report:
            raise ValueError(f"duplicate normalized path {path}")
        report[path] = {k.replace("qpnp,qpnp-labibb-mode", "qcom,qpnp-labibb-mode"):
                        value(k, node[k]) for k in keys}
    return report


def compare(stock, donor):
    ref = hardware(stock)
    got = hardware(donor)
    failures = []
    if ref["/"]["model"] == b"Oculus Pacific EVT\0":
        # Stock names MPP5 despite disabling it. The 3.18 GPIO lookup
        # therefore skipped this output, leaving the GPIO11 DC/DC gate.
        # Drop only this exact stale reference from the expected tree.
        dsi = "/soc/qcom,mdss_dsi@0/qcom,mdss_dsi_ctrl0@994000"
        pm = "/soc/qcom,spmi@400f000/qcom,pm8994@0"
        mpp5 = ((pm + "/mpps", struct.pack(">II", 5, 0)),)
        dc11 = ((pm + "/gpios", struct.pack(">II", 11, 0)),)
        if (ref[dsi].pop("qcom,platform-enable-gpio", None) != mpp5 or
                ref[pm + "/mpps/mpp@a400"]["status"] != b"disabled\0" or
                ref[dsi].get("qcom,platform-dcdc-gpio") != dc11):
            failures.append("unexpected stock EVT display controls")
    for path in sorted(ref.keys() | got.keys()):
        if path not in ref or path not in got:
            failures.append(f"node mismatch at {path}")
            continue
        for key in sorted(ref[path].keys() | got[path].keys()):
            if ref[path].get(key) != got[path].get(key):
                failures.append(f"property mismatch at {path} {key}")
    if donor[UFS].get("compatible") != b"qcom,ufshc\0" or \
            donor[UFS].get("status") not in (b"ok\0", b"okay\0") or \
            donor[UFS].get("reset-names") != b"core_reset\0" or \
            "resets" not in donor[UFS] or "non-removable" not in donor[UFS]:
        failures.append("missing 4.4 UFS binding")
    if "oculus,enable-staged-charging" in donor["/"]:
        failures.append("unvalidated charging opt-in")
    if "qcom,check-for-float" in donor[USB] or \
            donor[USB]["extcon"] != donor[CHG]["phandle"] or \
            donor[CHG]["dpdm-supply"] != donor[PHY]["phandle"]:
        failures.append("USB extcon or DP/DM mismatch")
    if failures:
        raise ValueError("\n".join(failures))
    return len(ref), sum(map(len, ref.values()))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("reference", help="matching original 3.18 DTB or local live FDT")
    parser.add_argument("candidate", help="compiled 4.4 Pacific DTB")
    args = parser.parse_args()
    try:
        nodes, props = compare(tree(Path(args.reference).read_bytes()),
                               tree(Path(args.candidate).read_bytes()))
    except (KeyError, ValueError, struct.error) as error:
        parser.error(str(error))
    print(f"Pacific hardware check passed for {nodes} nodes and {props} properties")


if __name__ == "__main__":
    main()
