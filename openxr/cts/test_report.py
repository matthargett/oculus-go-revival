# SPDX-License-Identifier: Apache-2.0
"""Exercise Android 14 CTS guest capture validation with synthetic reports."""
from contextlib import redirect_stdout
import io
import unittest

from pathlib import Path
from report import filters, guest_script, summarize

XML = """BEGIN_XML
<testsuites xmlns:cts="urn:example">
<testsuite>
  <properties><property name="filters" value="xrCreateInstance,xrGetSystem"/></properties>
  <cts:graphicsPlugin value="Vulkan2"/>
  <cts:runtimeName>Pacific XR 14 (BMI055 diagnostic)</cts:runtimeName>
  <testcase name="xrCreateInstance/version" />
  <testcase name="xrGetSystem" />
  <cts:ctsConformanceReport><cts:results testSuccessCount="2" testFailureCount="0"/></cts:ctsConformanceReport>
</testsuite>
</testsuites>
END_XML
"""


class GuestChecks(unittest.TestCase):
    def capture(self, xml=XML, requested=("xrCreateInstance", "xrGetSystem")):
        class Capture:
            def read_text(self):
                return xml
        with redirect_stdout(io.StringIO()):
            return summarize(Capture(), "Vulkan2", list(requested), True)

    def test_shards(self):
        all_names = set()
        for group in ("core", "extra", "session", "spaces"):
            requested = filters(Path(__file__).with_name("guest") / (group + ".txt"))
            self.assertTrue(all_names.isdisjoint(requested))
            all_names.update(requested)
            script = guest_script("Vulkan2", requested)
            self.assertIn("plugin='Vulkan2'", script)
            self.assertIn(r"\,".join(requested), script)
            self.assertIn("--ez skipXml true", script)
        self.assertEqual(len(all_names), 24)
        with self.assertRaises(ValueError):
            guest_script("Vulkan2", ["xrPollEvent'"])
        with self.assertRaises(ValueError):
            guest_script("invalid", ["xrPollEvent"])

    def test_wait_for_report(self):
        script = guest_script("Vulkan2", ["xrLocateSpace"])
        self.assertIn("24 25;do", script)
        self.assertIn("'</testsuites>'", script)
        self.assertNotIn("pidof", script)

    def test_exact(self):
        self.assertEqual(self.capture(), 0)

    def test_failures(self):
        failed = XML.replace('testSuccessCount="2" testFailureCount="0"',
                             'testSuccessCount="1" testFailureCount="1"')
        failed = failed.replace('<testcase name="xrGetSystem" />',
                                '<testcase name="xrGetSystem"><failure/></testcase>')
        self.assertEqual(self.capture(failed), 1)

    def test_no_substitution(self):
        for xml in ("BEGIN_XML\nEND_XML", XML + XML, XML[:-9],
                    XML.replace("BMI055", "different"), XML.replace("Vulkan2", "OpenGLES"),
                    XML.replace('name="xrGetSystem"', 'name="xrPollEvent"'),
                    XML.replace('testSuccessCount="2"', 'testSuccessCount="1"'),
                    XML.replace('xrCreateInstance,xrGetSystem', 'xrCreateInstance,*')):
            with self.subTest(xml=xml), self.assertRaises(ValueError):
                self.capture(xml)

    def test_no_ambiguous_groups(self):
        for requested in (["xrGetSystem*"], ["xrPollEvent", "xrPollEvent"]):
            with self.subTest(requested=requested), self.assertRaises(ValueError):
                self.capture(requested=requested)


if __name__ == "__main__":
    unittest.main()
