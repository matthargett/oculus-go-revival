# SPDX-License-Identifier: GPL-2.0-only
"""Offline tests of the host-side Pacific IMU v01 extractor."""
import copy
import unittest
from unit import extract, thermal


def fixture():
    sensor = {"Model": "Linear",
              "RectificationMatrix": [1,0,0,0,-1,0,0,0,-1],
              "Offset": {"Model": "Constant", "ConstantOffset": [0,0,0]}}
    return {
        "PoseInDevice": [1,0,0,.07,0,1,0,-.03,0,0,1,-.07,0,0,0,1],
        "SerialNumber": "fixture-secret",
        "Gyroscope": copy.deepcopy(sensor),
        "Accelerometer": sensor,
    }


class Calibration(unittest.TestCase):
    def test_thermal(self):
        unit = {"Device": {"SerialNumber": "same-device"}}
        points = [[20, [0, 0, 0]], [30, [.01, -.01, 0]]]
        profile = {"Metadata": {"SerialNumber": "same-device", "Type": "IMUTempCal", "Version": 1},
                   "Offset": {"Model": "PiecewiseLinearTemperatureDependence",
                              "OffsetAtTemperature": points}}
        header = thermal(unit, profile)
        self.assertIn("PACIFIC_THERMAL", header)
        self.assertNotIn("same-device", header)
        for bad in (float("nan"), float("inf"), 20, 19, 110):
            points[1][0] = bad
            self.assertRaises(ValueError, thermal, unit, profile)
        points[1][0] = 30
        profile["Metadata"]["SerialNumber"] = "different"
        self.assertRaises(ValueError, thermal, unit, profile)

    def test_private(self):
        profile = fixture()
        profile["Gyroscope"]["Offset"]["ConstantOffset"] = [0.01, 0.02, 0.03]
        profile["Accelerometer"]["Offset"]["ConstantOffset"] = [.42, .25, -.13]
        header = extract(profile)
        self.assertNotIn("fixture-secret", header)
        self.assertNotIn("2.000000000e-02", header)
        self.assertIn("2.500000000e-01f", header)
        self.assertEqual(header.count("#define"), 3)

    def test_reject(self):
        for value in (float("inf"), float("nan"), 1000, False, "0"):
            profile = fixture()
            profile["Accelerometer"]["Offset"]["ConstantOffset"][0] = value
            self.assertRaises(ValueError, extract, profile)
        profile = fixture()
        profile["Gyroscope"]["RectificationMatrix"][4] = 1
        self.assertRaises(ValueError, extract, profile)
        profile = fixture()
        profile["PoseInDevice"][1] = 0.02
        self.assertRaises(ValueError, extract, profile)
        profile = fixture()
        profile["Accelerometer"]["Model"] = "unsupported"
        self.assertRaises(ValueError, extract, profile)


if __name__ == "__main__":
    unittest.main()
