#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Synthetic console and import-policy tests. No hardware or firmware needed."""
from pathlib import Path
import runpy
import sys
import unittest
import audit
import result

base = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(base))
avcs = runpy.run_path(str(base / "test.py"))
example = avcs["log"](avcs["EXAMPLE"])
records = "\n".join("[   3.99999] pacific-asm: " + msg for msg in result.EXPECTED)
console = example.replace("[ 4.12345] pacific-lab: adsp AVCS_GET_STATE",
                          records + "\n[ 4.12345] pacific-lab: adsp AVCS_GET_STATE")


class TestASM(unittest.TestCase):
    def test_good(self):
        self.assertIn("960 stereo frames", result.result(console))

    def test_kernel_messages(self):
        debug = "qcom,cc-debug: Registered debug mux.\n"
        self.assertIn("960 stereo frames", result.result(debug + console))
        for issue in ("BUG: deadlock", "kernel BUG: fault",
                      "q6asm_memory_unmap: timeout", "msm_audio_ion: alloc failed"):
            with self.assertRaises(ValueError):
                result.result(issue + "\n" + console)

    def test_bad(self):
        for log in (example, example + "\n" + records, console + "\n" + records,
                    console + "\nq6asm_audio_client_buf_free_contiguous: Memory_unmap_regions failed",
                    console + "\nWARNING: CPU: 0", console.replace("slot=0", "slot=3"),
                    console.replace("close rc=0", "close rc=-110"),
                    console.replace("run rc=0", "run rc=-5"),
                    console.replace("write_done_rc=0", "write_done_rc=-110"),
                    console.replace("returned=4", "returned=3"),
                    console.replace("crashes=0", "crashes=1")):
            with self.assertRaises(ValueError):
                result.result(log)

    def test_memory(self):
        block = "\n".join("[  3.99] pacific-ram-pcm: " + msg for msg in result.MEMORY)
        log = console.replace(records, block)
        self.assertIn("960 stereo PCM frames", result.result(log, True))
        for bad in (log.replace("status=0", "status=5"), log.replace("read=1","read=0"),
                    log.replace("3840","1920"), log.replace("offset 0","offset 8"),
                    log + "\n" + records, console):
            with self.assertRaises(ValueError):
                result.result(bad, True)
        audit.check(audit.MEMORY, True)
        with self.assertRaises(ValueError):
            audit.check(audit.EXPECTED, True)

    def test_imports(self):
        audit.check(audit.EXPECTED)
        for symbol in ("snd_soc_register_card", "msm_pcm_routing_reg_phy_stream",
                       "afe_open", "adm_open", "gpio_set_value", "apr_send_pkt"):
            with self.assertRaises(ValueError):
                audit.check(audit.EXPECTED | {symbol})


if __name__ == "__main__":
    unittest.main()
