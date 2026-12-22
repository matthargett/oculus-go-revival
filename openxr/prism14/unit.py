# SPDX-License-Identifier: GPL-2.0-only
"""Extract Pacific BMI055 rotation and scale matrices for a private RAM build."""
import json
import math
import pathlib
import sys

def extract(profile):
    def require(test):
        if not test:
            raise ValueError("expected Pacific BMI055 IMU v01 linear calibration")

    def check(v,expected,tolerance):
        require(len(v)==len(expected) and all(type(x) in (float,int) and math.isfinite(x)
                and abs(x-y)<tolerance for x,y in zip(v,expected)))
        return v

    def vector(v):
        return "{"+",".join(f"{x:.9e}f" for x in v)+"}"

    # Only a translated IMU frame is supported. Ignore the lever arm
    # because a 3DoF tracker has no position estimate.
    pose=check(profile["PoseInDevice"],[1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1],.2)
    check([v for i,v in enumerate(pose) if i not in (3,7,11)],
          [1,0,0,0,1,0,0,0,1,0,0,0,1],1e-5)
    lines=[]
    for key,label in (("Accelerometer","ACCEL"),("Gyroscope","GYRO")):
        sensor=profile[key]
        require(sensor["Model"]=="Linear" and sensor["Offset"]["Model"]=="Constant")
        m=check(sensor["RectificationMatrix"],[1,0,0,0,-1,0,0,0,-1],.1)
        rows=",".join(vector(m[i:i+3]) for i in (0,3,6))
        lines.append(f"#define PACIFIC_{label} {{{rows}}}")
        if label=="ACCEL":
            offset=check(sensor["Offset"]["ConstantOffset"],[0,0,0],1.25)
            lines.append("#define PACIFIC_ACCEL_OFFSET "+vector(offset))
    return "\n".join(lines)

def thermal(unit, profile):
    meta = profile["Metadata"]
    serial = unit["Device"].get("SerialNumber")
    if not serial or serial != meta.get("SerialNumber"):
        raise ValueError("temperature profile does not match the IMU")
    curve = profile["Offset"]
    rows = curve["OffsetAtTemperature"]
    if (meta["Type"] != "IMUTempCal" or meta["Version"] != 1 or
            curve["Model"] != "PiecewiseLinearTemperatureDependence" or not 2 <= len(rows) <= 128):
        raise ValueError("unsupported IMU temperature profile")
    def number(x):
        if type(x) not in (float,int) or not math.isfinite(x):
            raise ValueError("invalid temperature profile number")
        return f"{x:.9e}f"
    entries = []
    last = -60.0
    for c, offsets in rows:
        point = number(c)
        values = ",".join(number(x) for x in offsets)
        if (not last+.001 < c <= 100 or len(offsets) != 3 or
                any(abs(x) > .05 for x in offsets)):
            raise ValueError("invalid temperature profile point")
        entries.append("{"+point+",{"+values+"}}")
        last = c
    return "#define PACIFIC_THERMAL {"+",".join(entries)+"}"

if __name__=="__main__":
    unit=json.loads(pathlib.Path(sys.argv[1]).read_text())
    print(extract(unit["ImuCalibration"]))
    if len(sys.argv)>2 and sys.argv[2]:
        print(thermal(unit,json.loads(pathlib.Path(sys.argv[2]).read_text())))
