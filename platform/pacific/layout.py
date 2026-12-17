"""Check one observed Android key layout against a chosen Linux event profile."""

import argparse
import json
from pathlib import Path

# Linux scan codes, ordered by physical label. The same buttons have different
# numbers with generic HID, Linux hid-playstation and the padmouse virtual pad.
BUTTONS = "X A B Y L1 R1 L2 R2 SELECT START THUMBL THUMBR MODE".split()
KEYS = {
    "generic": list(range(304, 317)),
    "playstation": [308, 304, 305, 307, 310, 311, 312, 313, 314, 315, 317, 318, 316],
    "bridge": [307, 304, 305, 308, 310, 311, 312, 313, 314, 315, 317, 318, 316],
}
AXES = {
    "generic": {2: "Z", 5: "RZ", 3: "LTRIGGER", 4: "RTRIGGER"},
    "playstation": {3: "Z", 4: "RZ", 2: "LTRIGGER", 5: "RTRIGGER"},
    "bridge": {2: "Z", 5: "RZ", 10: "BRAKE", 9: "GAS", 3: "RX", 4: "RY", 7: "RUDDER", 8: "WHEEL"},
}


def expected(profile):
    axes = {0: "X", 1: "Y", 16: "HAT_X", 17: "HAT_Y", **AXES[profile]}
    return {**{("key", k): "BUTTON_" + b for k, b in zip(KEYS[profile], BUTTONS)},
            **{("axis", k): a for k, a in axes.items()}}


def check(profile, text):
    actual = {}
    for line in text.splitlines():
        fields = line.split("#")[0].split()
        if len(fields) >= 3 and fields[0] in ("axis", "key") and fields[1] != "usage":
            actual[(fields[0], int(fields[1], 0))] = fields[2]
    return {f"{tag[0]} {tag[1]}": {"want": value, "found": actual.get(tag)}
            for tag, value in expected(profile).items() if actual.get(tag) != value}


if __name__ == "__main__":
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("profile", choices=KEYS)
    cli.add_argument("keylayout", type=Path)
    args = cli.parse_args()
    delta = check(args.profile, args.keylayout.read_text())
    print(json.dumps(delta, indent=2))
    raise SystemExit(1 if delta else 0)
