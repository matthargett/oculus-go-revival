# SPDX-License-Identifier: GPL-2.0-only
import io
from types import SimpleNamespace
import unittest
from xml.etree import ElementTree as ET

from stage_sound32 import HAL, arm32, manifest, policy


def fixture(text):
    return SimpleNamespace(inode=None, filetype=None, xattr=(), open=lambda: io.BytesIO(text.encode()))


DEVICE = """<manifest type="device">
<hal format="hidl"><name>android.hardware.audio</name><transport>hwbinder</transport>
<fqname>@5.0::IDevicesFactory/default</fqname></hal>
<hal format="hidl"><name>android.hardware.audio.effect</name><transport>hwbinder</transport>
<fqname>@5.0::IEffectsFactory/default</fqname></hal>
<hal format="hidl"><name>android.hardware.bluetooth</name></hal></manifest>"""

POLICY = """<audioPolicyConfiguration xmlns:xi="http://www.w3.org/2001/XInclude">
<globalConfiguration speaker_drc_enabled="true"/>
<modules><module name="primary" halVersion="2.0">
<attachedDevices><item>Speaker</item><item>Built-In Mic</item><item>Earpiece</item></attachedDevices>
<mixPorts><mixPort name="primary output"/><mixPort name="primary input"><profile/></mixPort>
<mixPort name="raw"/></mixPorts><devicePorts><devicePort tagName="Speaker"/>
<devicePort tagName="Built-In Mic"/><devicePort tagName="Telephony Rx"/></devicePorts>
<routes><route sink="Speaker"/><route sink="primary input"/></routes></module>
<xi:include href="r_submix_audio_policy_configuration.xml"/>
<xi:include href="usb_audio_policy_configuration.xml"/></modules>
<xi:include href="default_volume_tables.xml"/><xi:include href="audio_policy_volumes_drc.xml"/>
</audioPolicyConfiguration>"""


class TestAudioCompanion(unittest.TestCase):
    def test_factories(self):
        data = manifest(fixture(DEVICE)).open().read()
        self.assertEqual(len(ET.fromstring(data).findall("hal")), 2)
        self.assertNotIn(b"bluetooth", data)
        for bad in (DEVICE.replace("hwbinder", "passthrough"), DEVICE.replace("5.0", "7.0"),
                    DEVICE.replace(".effect", ".other"), DEVICE.replace("default", "secondary")):
            with self.assertRaises(ValueError):
                manifest(fixture(bad))

    def test_software_policy(self):
        data = policy(fixture(POLICY)).open().read()
        self.assertIn(b"r_submix_audio_policy_configuration.xml", data)
        self.assertNotIn(b"usb_audio", data)
        self.assertNotIn(b"Telephony", data)
        self.assertNotIn(b"raw", data)
        self.assertNotIn(b"Earpiece", data)
        self.assertEqual({p for p in HAL if p.startswith("lib/hw/audio.")},
                         {"lib/hw/audio.primary.default.so", "lib/hw/audio.r_submix.default.so"})
        for bad in (POLICY.replace("primary input", "external"), POLICY.replace("primary", "other"),
                    POLICY.replace("default_volume_tables.xml", "external.xml")):
            with self.assertRaises(ValueError):
                policy(fixture(bad))

    def test_arm32(self):
        header = bytearray(52)
        header[:7] = b"\x7fELF\1\1\1"
        header[16:20] = b"\3\0\x28\0"
        self.assertTrue(arm32(header))
        self.assertFalse(arm32(header[:51]))
        for index in (0, 4, 5, 6, 16, 18):
            bad = header.copy()
            bad[index] ^= 1
            self.assertFalse(arm32(bad))


if __name__ == "__main__":
    unittest.main()
