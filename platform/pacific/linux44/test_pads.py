#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Host checks for the lab's pad player hook (PADS.md). No device, no root needed.

    python3 -B test_pads.py
    ANDROID_NDK_HOME=/path/to/android-ndk python3 -B test_pads.py    # also compiles the loader

Without ANDROID_NDK_HOME, and without the NDK at govr/toolchain/android-ndk-r28c,
the two tests that compile the loader for arm64 are skipped.

The pad player's key layouts are read from input/padsim of this tree. A copy
of this directory that lives somewhere else names that directory itself:

    PADSIM_SOURCE=/path/to/input/padsim python3 -B test_pads.py
"""
import base64
import ctypes
import hashlib
import importlib.util
import os
from pathlib import Path
import runpy
import shutil
import socket
import struct
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

import lineage_lab
import probe

HERE = Path(__file__).resolve().parent
REPOSITORY = HERE.parents[2]
PLAYER_SOURCE = Path(os.environ.get("PADSIM_SOURCE") or REPOSITORY / "input/padsim").resolve()
INPUT_LAB = REPOSITORY / "openxr/prism14/input-lab/stage.py"
NO_PLAYER = f"no pad player's directory at {PLAYER_SOURCE}: set PADSIM_SOURCE to input/padsim of a tree that has it"
ACTIVITIES = ("--framework", "services", "--kgsl", "gpu", "--allocator", "allocator",
              "--suspend-service", "suspend", "--zygote", "--composer", "--health",
              "--software-audio", "--ram-vold", "vold", "--activities")
CONFIG = "CONFIG_SQUASHFS=y\nCONFIG_UHID=y\nCONFIG_INPUT_UINPUT=y\nCONFIG_INPUT_EVDEV=y\n"


def elf(machine=183, interpreter=False, tail=b"pad player"):
    """The smallest file the image builder takes for a static arm64 program."""
    header = bytearray(64)
    header[:7] = b"\x7fELF\x02\x01\x01"
    struct.pack_into("<HH", header, 16, 2, machine)
    struct.pack_into("<Q", header, 32, 64)
    struct.pack_into("<HH", header, 54, 56, 2)
    load = struct.pack("<I", 1) + bytes(52)
    other = struct.pack("<I", 3 if interpreter else 6) + bytes(52)
    return bytes(header) + load + other + tail


def parse(*flags):
    """The image builder's own command line, without building anything."""
    script = HERE / "lineage_lab.py"
    argv = [str(script), "out", "cc", "backup", "donor", "pubkey", "dest", *flags]
    with patch.object(sys, "argv", argv), patch.object(os, "umask"), \
            patch.object(probe, "build") as build:
        runpy.run_path(str(script), run_name="__main__")
        build.assert_called_once()
        return build.call_args[0][-1]


class Tree(unittest.TestCase):
    """A copy of the pad player's directory as the image builder reads it."""

    def setUp(self):
        self.assertTrue((PLAYER_SOURCE / "keylayout").is_dir(), NO_PLAYER)
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.tmp = Path(folder.name)
        self.source = self.tmp / "padsim"
        for name in ("keylayout", "keychars"):
            shutil.copytree(PLAYER_SOURCE / name, self.source / name)
        (self.source / "build").mkdir()
        self.player = self.source / "build/padsim"
        self.player.write_bytes(elf())
        self.pin = hashlib.sha256(elf()).hexdigest()

    def flags(self, *more):
        return ("--pad-sim", str(self.player), "--pad-sim-sha256", self.pin, *more)


class Options(Tree):
    def test_off_by_default(self):
        lab = parse()
        self.assertIsNone(lab.args.pad_sim)
        self.assertIsNone(lab.pads)
        self.assertIsNone(parse(*ACTIVITIES).pads)

    def test_needs_the_pin_and_the_activity_guest(self):
        for flags, reason in (
                (("--pad-sim", str(self.player), *ACTIVITIES), "--pad-sim requires --pad-sim-sha256"),
                (("--pad-sim-sha256", self.pin, *ACTIVITIES), "require --pad-sim"),
                (("--pad-sim-nofallback", *ACTIVITIES), "require --pad-sim"),
                (self.flags(), "--pad-sim requires --activities"),
                (self.flags("--framework", "probe"), "--pad-sim requires --activities")):
            with self.subTest(flags=flags), self.assertRaisesRegex(ValueError, reason):
                parse(*flags)
        for pin in ("", "a" * 63, "g" * 64, "a" * 65, self.pin + "\n"):
            with self.subTest(pin=pin), self.assertRaisesRegex(ValueError, "64 hexadecimal digits"):
                parse("--pad-sim", str(self.player), "--pad-sim-sha256", pin, *ACTIVITIES)

    def test_takes_the_player_and_its_layouts(self):
        player, pin, files = parse(*self.flags(), *ACTIVITIES).pads
        self.assertEqual((player, pin), (elf(), self.pin))
        self.assertEqual([name for name, _ in files],
                         [f"keylayout/Vendor_28de_Product_130{n}.kl" for n in (2, 3, 4, 5)])
        for name, data in files:
            self.assertEqual(data, (PLAYER_SOURCE / name).read_bytes())
        # The pin may be typed in capitals, as sha256sum never prints it.
        upper = parse("--pad-sim", str(self.player), "--pad-sim-sha256", self.pin.upper(), *ACTIVITIES)
        self.assertEqual(upper.pads[1], self.pin)

    def test_key_character_maps_only_on_request(self):
        files = parse(*self.flags("--pad-sim-nofallback"), *ACTIVITIES).pads[2]
        maps = sorted(p.name for p in (PLAYER_SOURCE / "keychars").iterdir())
        self.assertEqual(len(maps), 8)
        self.assertEqual([name for name, _ in files][4:], ["keychars/" + name for name in maps])


class Player(Tree):
    def read(self, **changes):
        fields = dict(pad_sim=self.player, pad_sim_sha256=self.pin, pad_sim_nofallback=False)
        fields.update(changes)
        return lineage_lab.pad_sim(type("Args", (), fields)())

    def pinned(self, data):
        self.player.write_bytes(data)
        self.pin = hashlib.sha256(data).hexdigest()

    def test_digest(self):
        self.read()
        self.player.write_bytes(elf(tail=b"another build"))
        with self.assertRaisesRegex(ValueError, "unexpected pad player digest"):
            self.read()

    def test_bytes_are_kept_after_the_check(self):
        pads = self.read()
        self.player.write_bytes(b"replaced")
        (self.source / "keylayout/Vendor_28de_Product_1302.kl").write_text("key 304 BUTTON_B\n")
        self.assertEqual(pads[0], elf())
        self.assertEqual(pads[2][0][1], (PLAYER_SOURCE / "keylayout/Vendor_28de_Product_1302.kl").read_bytes())

    def test_static_arm64_only(self):
        for data in (elf(machine=62), elf(interpreter=True), b"#!/system/bin/sh\n" + bytes(80),
                     elf()[:100], b"\x7fELF\x01\x01\x01" + elf()[7:]):
            with self.subTest(data=data[:24]):
                self.pinned(data)
                with self.assertRaisesRegex(ValueError, "expected a static arm64 pad player"):
                    self.read()

    def test_the_built_player_if_there_is_one(self):
        built = PLAYER_SOURCE / "build/padsim"
        if not built.is_file():
            self.skipTest("input/padsim/build/padsim is not built")
        data = built.read_bytes()
        pads = self.read(pad_sim=built, pad_sim_sha256=hashlib.sha256(data).hexdigest(),
                         pad_sim_nofallback=True)
        self.assertEqual(pads[0], data)
        self.assertEqual(len(pads[2]), 12)

    def test_no_link_and_no_stray_file(self):
        target = self.tmp / "elsewhere"
        target.write_bytes(elf())
        self.player.unlink()
        # A link, nothing at all, a directory: each refused with the builder's own words.
        for put in (lambda: self.player.symlink_to(target), lambda: None, self.player.mkdir):
            put()
            with self.subTest(player=put), self.assertRaisesRegex(ValueError, "unexpected pad file padsim"):
                self.read()
            if self.player.is_symlink():
                self.player.unlink()
        self.player.rmdir()
        self.player.write_bytes(elf())
        layouts = self.source / "keylayout"
        one = layouts / "Vendor_28de_Product_1302.kl"
        kept = one.read_bytes()
        one.unlink()
        one.symlink_to(target)
        with self.assertRaisesRegex(ValueError, "unexpected pad file Vendor_28de_Product_1302.kl"):
            self.read()
        one.unlink()
        one.write_bytes(kept)
        self.read()
        for name, content, reason in (
                ("Generic.kl", b"key 304 BUTTON_A\n", "unexpected name"),
                ("Vendor_28DE_Product_1302.kl", b"key 304 BUTTON_A\n", "unexpected name"),
                ("Vendor_28de_Product_1306.kcm", b"type FULL\n", "unexpected name"),
                ("Vendor_28de_Product_1306.kl", b"key 304 BUTTON_\xc3\x84\n", "expected plain text"),
                ("Vendor_28de_Product_1306.kl", b"", "unexpected pad file")):
            with self.subTest(name=name):
                (layouts / name).write_bytes(content)
                with self.assertRaisesRegex(ValueError, reason):
                    self.read()
                (layouts / name).unlink()
        moved = self.tmp / "layouts-elsewhere"
        layouts.rename(moved)
        with self.assertRaisesRegex(ValueError, "expected keylayout/ beside"):
            self.read()
        layouts.symlink_to(moved, target_is_directory=True)
        with self.assertRaisesRegex(ValueError, "expected keylayout/ beside"):
            self.read()


class Image(Tree):
    """Lineage.ramdisk() as it is, with the compiler, the archive tool and the donor replaced."""

    def build(self, *flags, config=CONFIG, compiler=None):
        args = parse().args
        args.framework = "probe"
        args.donor = self.tmp / "donor"
        args.pubkey = self.tmp / "key"
        args.pubkey.write_bytes(base64.b64encode(bytes(524)) + b" someone\n")
        for name, value in zip(flags[::2], flags[1::2]):
            setattr(args, name, value)
        out = self.tmp / "out"
        out.mkdir(exist_ok=True)
        (out / ".config").write_text(config)
        self.commands, self.files, self.header = [], {}, None

        def run(command, check=True):
            command = [str(part) for part in command]
            self.commands.append(command)
            produced = Path(command[command.index("-o") + 1])
            produced.write_bytes(b"compiled " + produced.name.encode())
            header = produced.with_name("framework-pad-files.h")
            if produced.name == "fwlab" and header.exists():
                self.header = header.read_text()
            self.assertTrue(check)

        def archive(command, cwd):
            self.spec = (Path(cwd) / "spec").read_text().splitlines()
            for line in self.spec:
                kind, path, *rest = line.split()
                if kind == "file":
                    self.files[path] = ((Path(cwd) / rest[0]).read_bytes(), rest[1])
            return b"archive"

        def donor(boot):
            self.assertEqual(boot, args.donor)
            yield "system/bin/toybox", 0o100755, 0, 2000, b"toybox"

        with patch.object(lineage_lab, "entries", donor), \
                patch.object(subprocess, "run", run), patch.object(subprocess, "check_output", archive):
            lineage_lab.Lineage(args).ramdisk(out, compiler or "cc")
        return [c for c in self.commands if any(part.endswith("framework-loop.c") for part in c)][0]

    def test_without_the_option_no_player_and_no_flag(self):
        command = self.build()
        self.assertIn("-DTEST_PAD_SIM=0", command)
        self.assertIsNone(self.header)
        self.assertIn("/system/bin/fwlab", self.files)
        everything = "\n".join(self.spec) + "\n".join(" ".join(c) for c in self.commands)
        for word in ("padsim", "pad-sim", "TEST_PAD_SIM=1"):
            self.assertNotIn(word, everything)
        for path, (data, _) in self.files.items():
            self.assertNotIn(b"padsim", data, path)

    def test_with_it_the_staged_player_has_the_pinned_digest(self):
        command = self.build("pad_sim", self.player, "pad_sim_sha256", self.pin)
        self.assertIn("-DTEST_PAD_SIM=1", command)
        self.assertNotIn("-DTEST_PAD_SIM=0", command)
        data, mode = self.files["/framework-ld/padsim"]
        self.assertEqual((hashlib.sha256(data).hexdigest(), mode), (self.pin, "0755"))
        self.assertIn("dir /framework-ld 0755 0 0", self.spec)
        self.assertLess(self.spec.index("dir /framework-ld 0755 0 0"),
                        [i for i, line in enumerate(self.spec) if line.startswith("file /framework-ld/padsim ")][0])
        self.assertIn(f'#define PADS_SHA256 "{self.pin}"', self.header)
        self.assertEqual(self.header.count("keylayout/"), 4)
        self.assertNotIn("keychars/", self.header)
        # The compiler finds the header through the -I the builder already passes.
        self.assertIn("-I", command)

    def test_the_header_carries_the_files_byte_for_byte(self):
        self.build("pad_sim", self.player, "pad_sim_sha256", self.pin, "pad_sim_nofallback", True)
        self.assertEqual(self.header.count("keychars/"), 8)
        arrays = {}
        for line in self.header.splitlines():
            if line.startswith("static const unsigned char pads_file_"):
                name, values = line.split("[]={")
                arrays[name.split()[-1]] = bytes(map(int, values.rstrip("};").split(",")))
        table = [line for line in self.header.splitlines() if line.startswith('{"')]
        self.assertEqual(len(table), 12)
        total = hashlib.sha256()
        for row in table:
            path, array, size = row.strip("{},").split(",")
            self.assertEqual(size, f"sizeof({array})")
            data = (PLAYER_SOURCE / path.strip('"')).read_bytes()
            self.assertEqual(arrays[array], data)
            total.update(path.strip('"').encode() + b"\0" + len(data).to_bytes(4, "little") + data)
        self.assertIn(f'#define PADS_FILES_SHA256 "{total.hexdigest()}"', self.header)

    def test_kernel_without_uhid_is_refused(self):
        for missing in ("CONFIG_UHID=y", "CONFIG_INPUT_UINPUT=y", "CONFIG_INPUT_EVDEV=y"):
            with self.subTest(missing=missing), self.assertRaisesRegex(ValueError, "uhid, uinput and evdev"):
                self.build("pad_sim", self.player, "pad_sim_sha256", self.pin,
                           config=CONFIG.replace(missing + "\n", ""))
        self.build(config="CONFIG_SQUASHFS=y\n")


class Loader(unittest.TestCase):
    """framework-loop.c is read as text by this and by other tools."""

    source = (HERE / "framework-loop.c").read_text()
    start = "static void run_app_checks(void) {"
    pivot = '    check(!chroot(".") && !chdir("/"));'

    def test_one_include_and_one_call_both_optional(self):
        lines = self.source.splitlines()
        for text in ('#include "framework-pads.h"', "    pads_start();"):
            self.assertEqual(lines.count(text), 1)
            at = lines.index(text)
            before = [line for line in lines[:at] if line.startswith("#")][-1]
            self.assertEqual(before, "#if TEST_PAD_SIM")
            self.assertEqual([line for line in lines[at + 1:] if line.startswith("#")][0], "#endif")
        self.assertEqual(self.source.count("TEST_PAD_SIM"), 2)
        self.assertEqual(self.source.count("pads_"), 1)

    def test_the_call_is_after_the_pivot_and_before_any_other_process(self):
        at = self.source.index("pads_start();")
        self.assertLess(self.source.index(self.pivot), at)
        self.assertLess(at, self.source.index("pid_t manager=fork();"))
        self.assertLess(at, self.source.index("check(!setgroups(0,NULL) && !setgid(2000) && !setuid(2000));"))
        self.assertLess(self.source.index('#include "framework-pads.h"'), self.source.index(self.start))

    def test_the_input_lab_still_stages(self):
        self.assertEqual(self.source.count(self.start), 1)
        self.assertEqual(self.source.count(self.pivot), 1)
        if not INPUT_LAB.is_file():
            self.skipTest("the input lab is not in this tree")
        spec = importlib.util.spec_from_file_location("input_lab_stage", INPUT_LAB)
        module = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(module)
        with tempfile.TemporaryDirectory() as folder:
            copy = Path(folder) / "framework-loop.c"
            copy.write_text(self.source)
            module.stage(Path(folder), False)
            staged = copy.read_text()
            self.assertIn(self.pivot + "\n    lab_input_start();\n#if TEST_PAD_SIM\n", staged)
            self.assertIn('#include "framework-input.h"\n' + self.start, staged)
            self.assertEqual(staged.count("pads_start();"), 1)
            with self.assertRaises(ValueError):
                module.stage(Path(folder), False)


def ndk_compiler():
    root = Path(os.environ.get("ANDROID_NDK_HOME") or REPOSITORY / "govr/toolchain/android-ndk-r28c")
    host = "darwin-x86_64" if sys.platform == "darwin" else "linux-x86_64"
    compiler = root / "toolchains/llvm/prebuilt" / host / "bin/aarch64-linux-android25-clang"
    return compiler if compiler.is_file() else None


class Captured(Exception):
    pass


@unittest.skipUnless(ndk_compiler(), "no Android NDK: set ANDROID_NDK_HOME")
class Compile(Tree):
    """The loader, compiled for arm64 with the flags the image builder gives the activity guest."""

    def compile(self, *flags):
        lab = parse(*ACTIVITIES, *flags)
        out = self.tmp / "out"
        out.mkdir(exist_ok=True)
        (out / ".config").write_text(CONFIG)
        real = subprocess.run
        result = {}

        def run(command, check=True):
            command = [str(part) for part in command]
            self.assertTrue(check and any(part.endswith("framework-loop.c") for part in command))
            done = real(command, capture_output=True, text=True)
            result.update(command=command, status=done.returncode, errors=done.stderr,
                          binary=Path(command[command.index("-o") + 1]).read_bytes() if not done.returncode else b"")
            raise Captured

        with patch.object(lineage_lab, "entries", lambda boot: iter(())), patch.object(subprocess, "run", run):
            with self.assertRaises(Captured):
                lineage_lab.Lineage(lab.args).ramdisk(out, ndk_compiler())
        self.assertIn("-Werror", result["command"])
        self.assertIn("-DALLOCATOR=1", result["command"])
        self.assertEqual((result["status"], result["errors"]), (0, ""), result["errors"])
        return result["binary"]

    def test_without_the_option_the_loader_has_nothing_of_it(self):
        binary = self.compile()
        self.assertTrue(binary.startswith(b"\x7fELF"))
        for word in (b"padsim", b"PacificPadSim", b"pad-nodes", b"uhid", b"uinput"):
            self.assertNotIn(word, binary)

    def test_with_the_option_it_compiles_without_a_warning(self):
        binary = self.compile(*self.flags())
        for word in (b"/linkerconfig/padsim", b"PacificPadSim", b"pad-nodes", b"--uhid", b"3,4,5,6",
                     b"--uinput", b"7,8,9", self.pin.encode(), b"keylayout/Vendor_28de_Product_1302.kl"):
            self.assertIn(word, binary)
        self.assertNotIn(b"keychars/", binary)
        # The loader never names a node of either device: the path is put together.
        for word in (b"/dev/uhid", b"/dev/uinput"):
            self.assertNotIn(word, binary)
        self.assertIn(b"keychars/Vendor_045e_Product_0b13.kcm", self.compile(*self.flags("--pad-sim-nofallback")))


FIXTURE = r"""
#define _GNU_SOURCE
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <grp.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/prctl.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/sysmacros.h>
#include <sys/wait.h>
#include <unistd.h>

static int logfd = 1;
#define logmsg(...) dprintf(logfd, "log " __VA_ARGS__)
#define check(x) do { if (!(x)) { dprintf(logfd, "check failed line=%d\n", __LINE__); exit(1); } } while (0)

// Stand-ins for the three steps that need privileges. A regular file
// takes the place of the device node and holds the device number. What
// the device behind a number answers is in the directory `kernel`.
static const char *root;
static int fake_mknod(const char *path, dev_t number) {
    int fd = open(path, O_WRONLY | O_CREAT | O_EXCL, 0660);
    if (fd < 0) return -1;
    dprintf(fd, "%u:%u", major(number), minor(number));
    close(fd);
    dprintf(1, "step mknod %s %u:%u\n", path + strlen(root), major(number), minor(number));
    return 0;
}
static int fake_verify(const char *path, unsigned vendor, unsigned product, const char *phys) {
    char number[32] = {0}, name[600], answer[64] = {0}, wanted[64];
    int fd = open(path, O_RDONLY);
    if (fd < 0 || read(fd, number, sizeof(number) - 1) <= 0) return -1;
    close(fd);
    snprintf(name, sizeof(name), "%s/kernel/%s", root, number);
    fd = open(name, O_RDONLY);
    if (fd < 0 || read(fd, answer, sizeof(answer) - 1) <= 0) { errno = ENODEV; return -1; }
    close(fd);
    snprintf(wanted, sizeof(wanted), "%04x:%04x %s", vendor, product, phys);
    dprintf(1, "step verify %s %s\n", path + strlen(root), strcmp(answer, wanted) ? "another device" : "same device");
    if (strcmp(answer, wanted)) { errno = ENODEV; return -1; }
    return 0;
}
static int fake_chown(const char *path) {
    dprintf(1, "step chown %s 1000:1004\n", path + strlen(root));
    return geteuid() ? 0 : chown(path, 1000, 1004);
}
#define PADS_MKNOD fake_mknod
#define PADS_VERIFY fake_verify
#define PADS_CHOWN fake_chown
// A listing that leaves out one name, as a listing of sysfs can on Linux
// 4.4 while another entry of the directory is removed.
static char left_out[32];
static struct dirent *listing(DIR *list) {
    struct dirent *entry;
    while ((entry = readdir(list)) && !strcmp(entry->d_name, left_out)) {}
    return entry;
}
#define readdir listing
#include "framework-pads.h"

int main(int argc, char **argv) {
    static char sys[512], dev[512], data[512], line[256];
    if (argc != 2) return 2;
    root = argv[1];
    snprintf(sys, sizeof(sys), "%s/sys", root);
    snprintf(dev, sizeof(dev), "%s/dev", root);
    snprintf(data, sizeof(data), "%s/data", root);
    pads_sys = sys;
    pads_dev = dev;
    pads_data = data;
    umask(0);
    while (fgets(line, sizeof(line), stdin)) {
        line[strcspn(line, "\n")] = 0;
        if (!strcmp(line, "scan")) pads_scan();
        else if (!strcmp(line, "start")) pads_start();
        else if (!strncmp(line, "note ", 5)) pads_note("%s", line + 5);
        else if (!strncmp(line, "leave out ", 10)) snprintf(left_out, sizeof(left_out), "%.31s", line + 10);
        else if (!strcmp(line, "install")) {
            int count = pads_install();
            dprintf(1, "installed %d errno=%d\n", count, count < 0 ? errno : 0);
        }
        dprintf(1, "done\n");
    }
    return 0;
}
"""

IN_ATTRIB, IN_MOVED_TO, IN_CREATE, IN_DELETE = 0x4, 0x80, 0x100, 0x200
KINDS = {IN_ATTRIB: "attrib", IN_MOVED_TO: "moved", IN_CREATE: "create", IN_DELETE: "delete"}


class Watch:
    """One inotify queue over several directories, so that their events keep their order."""

    def __init__(self, **folders):
        self.libc = ctypes.CDLL(None, use_errno=True)
        self.fd = self.libc.inotify_init1(os.O_NONBLOCK | os.O_CLOEXEC)
        if self.fd < 0:
            raise OSError(ctypes.get_errno(), "inotify_init1")
        self.labels = {}
        for label, folder in folders.items():
            wd = self.libc.inotify_add_watch(self.fd, os.fsencode(folder), sum(KINDS))
            if wd < 0:
                raise OSError(ctypes.get_errno(), "inotify_add_watch")
            self.labels[wd] = label

    def close(self):
        os.close(self.fd)

    def read(self):
        events = []
        try:
            data = os.read(self.fd, 65536)
        except BlockingIOError:
            return events
        at = 0
        while at < len(data):
            wd, mask, _, size = struct.unpack_from("iIII", data, at)
            name = data[at + 16:at + 16 + size].rstrip(b"\0").decode()
            # Anything else is the kernel's word that a watched directory itself went.
            if mask & sum(KINDS):
                events.append((self.labels[wd], KINDS[mask & sum(KINDS)], name))
            at += 16 + size
        return events


@unittest.skipUnless(sys.platform.startswith("linux"), "the node mirror is Linux code")
class Mirror(Tree):
    """framework-pads.h itself against a made-up /sys and /dev, with the kernel's directory events."""

    @classmethod
    def setUpClass(cls):
        if not (PLAYER_SOURCE / "keylayout").is_dir():
            raise AssertionError(NO_PLAYER)
        cls.folder = tempfile.TemporaryDirectory()
        cls.addClassCleanup(cls.folder.cleanup)
        include = Path(cls.folder.name)
        source = include / "padsim"
        shutil.copytree(PLAYER_SOURCE / "keylayout", source / "keylayout")
        (source / "build").mkdir()
        (source / "build/padsim").write_bytes(elf())
        cls.files = lineage_lab.pad_sim(type("Args", (), dict(
            pad_sim=source / "build/padsim", pad_sim_sha256=hashlib.sha256(elf()).hexdigest()))())
        lineage_lab.pad_flags(cls.files, include, set(CONFIG.split()))
        cls.program = include / "mirror"
        subprocess.run([*os.getenv("CC", "cc").split(), "-std=gnu11", "-O1", "-Wall", "-Wextra", "-Werror",
                        "-DALLOCATOR=1", "-DTEST_ZYGOTE=1", "-I", HERE, "-I", include, "-x", "c", "-",
                        "-o", cls.program], check=True, text=True, input=FIXTURE)

    def setUp(self):
        super().setUp()
        self.root = self.tmp / "guest"
        for folder in ("sys/class/input", "sys/class/misc", "dev/input", "dev/.padsim", "dev/socket",
                       "data/system", "kernel"):
            (self.root / folder).mkdir(parents=True)
        self.watch = Watch(input=self.root / "dev/input", staging=self.root / "dev/.padsim")
        self.addCleanup(self.watch.close)
        self.process = subprocess.Popen([self.program, self.root], stdin=subprocess.PIPE,
                                        stdout=subprocess.PIPE, text=True)
        self.addCleanup(self.stop)

    def stop(self):
        self.process.stdin.close()
        self.process.stdout.close()
        self.assertEqual(self.process.wait(10), 0)

    def ask(self, command):
        """One command; what the program printed and what the two directories reported."""
        self.process.stdin.write(command + "\n")
        self.process.stdin.flush()
        lines = []
        for line in self.process.stdout:
            if line == "done\n":
                break
            lines.append(line.rstrip("\n"))
        else:
            self.fail("the program ended")
        return lines, self.watch.read()

    def plug(self, folder, event, vendor, product, phys, number, answers=None):
        """An input device in the made-up sysfs, the way Linux 4.4 lays one out."""
        device = self.root / "sys/devices" / folder
        (device / "id").mkdir(parents=True, exist_ok=True)
        (device / "id/vendor").write_text(f"{vendor:04x}\n")
        (device / "id/product").write_text(f"{product:04x}\n")
        if phys is not None:
            (device / "phys").write_text(phys + "\n")
        (device / event).mkdir()
        (device / event / "dev").write_text(number + "\n")
        (self.root / "sys/class/input" / event).symlink_to(f"../../devices/{folder}/{event}")
        (self.root / "kernel" / number).write_text(answers or f"{vendor:04x}:{product:04x} {phys}")

    def unplug(self, folder, event):
        (self.root / "sys/class/input" / event).unlink()
        shutil.rmtree(self.root / "sys/devices" / folder / event)

    @staticmethod
    def uhid(vendor, product, input_number, instance=1, bus=5):
        return f"virtual/misc/uhid/{bus:04X}:{vendor:04X}:{product:04X}.{instance:04X}/input/input{input_number}"

    def shown(self):
        return sorted(p.name for p in (self.root / "dev/input").iterdir())

    def test_publishes_prepared_and_removes(self):
        self.plug(self.uhid(0x045e, 0x0b13, 7), "event5", 0x045e, 0x0b13, "pacific-padsim/0", "13:69")
        lines, events = self.ask("scan")
        self.assertEqual(lines, [
            "step mknod /dev/.padsim/event5 13:69",
            "step verify /dev/.padsim/event5 same device",
            "step chown /dev/.padsim/event5 1000:1004",
            "log pad-nodes publish event5 input7 dev=13:69 id=045e:0b13 phys=pacific-padsim/0"])
        # Android reacts to the creation in the watched directory, and by then
        # the node is complete: everything else happened in the other directory.
        self.assertEqual([e for e in events if e[0] == "input"], [("input", "create", "event5")])
        order = [e for e in events if e[1] != "attrib"]
        self.assertEqual(order, [("staging", "create", "event5"), ("input", "create", "event5"),
                                 ("staging", "delete", "event5")])
        node = (self.root / "dev/input/event5").stat()
        self.assertEqual((node.st_mode & 0o7777, node.st_nlink), (0o660, 1))
        if not os.geteuid():
            self.assertEqual((node.st_uid, node.st_gid), (1000, 1004))
            self.assertLess(events.index(("staging", "attrib", "event5")), events.index(("input", "create", "event5")))
        self.assertEqual(list((self.root / "dev/.padsim").iterdir()), [])
        self.assertEqual(self.ask("scan"), ([], []))
        self.unplug(self.uhid(0x045e, 0x0b13, 7), "event5")
        lines, events = self.ask("scan")
        self.assertEqual(lines, ["log pad-nodes remove event5 input7 gone errno=0"])
        self.assertEqual(events, [("input", "delete", "event5")])
        self.assertEqual(self.shown(), [])

    def test_same_event_number_another_device(self):
        # The pad went and came back inside one pass: the same event number
        # and device number, a new input device.
        self.plug(self.uhid(0x054c, 0x05c4, 7), "event5", 0x054c, 0x05c4, "pacific-padsim/0", "13:69")
        self.ask("scan")
        self.unplug(self.uhid(0x054c, 0x05c4, 7), "event5")
        self.plug(self.uhid(0x054c, 0x05c4, 8, instance=2), "event5", 0x054c, 0x05c4, "pacific-padsim/0", "13:69")
        lines, events = self.ask("scan")
        self.assertEqual([line for line in lines if line.startswith("log")], [
            "log pad-nodes remove event5 input7 replaced errno=0",
            "log pad-nodes publish event5 input8 dev=13:69 id=054c:05c4 phys=pacific-padsim/0"])
        self.assertEqual([e for e in events if e[0] == "input"],
                         [("input", "delete", "event5"), ("input", "create", "event5")])
        self.assertEqual(self.shown(), ["event5"])

    def test_same_device_another_number(self):
        folder = self.uhid(0x054c, 0x0ce6, 9)
        self.plug(folder, "event6", 0x054c, 0x0ce6, "pacific-padsim/1", "13:70")
        self.ask("scan")
        (self.root / "sys/devices" / folder / "event6/dev").write_text("13:300\n")
        (self.root / "kernel/13:300").write_text("054c:0ce6 pacific-padsim/1")
        lines, events = self.ask("scan")
        self.assertEqual(lines, ["log pad-nodes remove event6 input9 changed errno=0"])
        self.assertEqual(events, [("input", "delete", "event6")])
        lines, events = self.ask("scan")
        self.assertEqual(lines[-1], "log pad-nodes publish event6 input9 dev=13:300 id=054c:0ce6 phys=pacific-padsim/1")
        self.assertEqual([e for e in events if e[0] == "input"], [("input", "create", "event6")])

    def test_a_device_number_that_comes_later_is_waited_for(self):
        # Linux 4.4 shows the class link of a new device before its dev
        # attribute (READ drivers/base/core.c, device_add). A look in between
        # must not take the pad for a device of someone else.
        folder = self.uhid(0x045e, 0x0b13, 7)
        self.plug(folder, "event5", 0x045e, 0x0b13, "pacific-padsim/0", "13:69")
        number = self.root / "sys/devices" / folder / "event5/dev"
        number.unlink()
        for _ in range(3):
            self.assertEqual(self.ask("scan"), ([], []))
        number.write_text("13:69\n")
        lines, events = self.ask("scan")
        self.assertEqual(lines[-1], "log pad-nodes publish event5 input7 dev=13:69 id=045e:0b13 phys=pacific-padsim/0")
        self.assertEqual([e for e in events if e[0] == "input"], [("input", "create", "event5")])
        # On the way out the attribute goes first (device_del): that is a
        # device that is going, and nothing more is said while the link lasts.
        number.unlink()
        self.assertEqual(self.ask("scan"), (["log pad-nodes remove event5 input7 gone errno=0"],
                                            [("input", "delete", "event5")]))
        for _ in range(3):
            self.assertEqual(self.ask("scan"), ([], []))
        self.unplug(folder, "event5")
        self.assertEqual(self.ask("scan"), ([], []))
        self.assertEqual(self.shown(), [])
        # A number of another major is an answer, not a wait: never shown.
        self.plug(folder, "event5", 0x045e, 0x0b13, "pacific-padsim/0", "13:69")
        number.write_text("14:69\n")
        self.assertEqual(self.ask("scan"), ([], []))
        number.write_text("13:69\n")
        self.assertEqual(self.ask("scan"), ([], []))

    def test_a_listing_that_leaves_out_a_live_device_removes_nothing(self):
        # A listing of /sys/class/input can leave out an entry that is
        # there while another one is removed (READ Linux 4.4 fs/kernfs/dir.c,
        # kernfs_dir_pos). The mirror asks for the entry by name before it
        # takes the node away.
        one, two = self.uhid(0x054c, 0x05c4, 7), self.uhid(0x054c, 0x0ce6, 8, instance=2)
        self.plug(one, "event5", 0x054c, 0x05c4, "pacific-padsim/0", "13:69")
        self.plug(two, "event6", 0x054c, 0x0ce6, "pacific-padsim/1", "13:70")
        self.ask("scan")
        self.assertEqual(self.shown(), ["event5", "event6"])
        self.ask("leave out event5")
        self.unplug(two, "event6")
        self.assertEqual(self.ask("scan"), (["log pad-nodes remove event6 input8 gone errno=0"],
                                            [("input", "delete", "event6")]))
        for _ in range(3):
            self.assertEqual(self.ask("scan"), ([], []))
        self.assertEqual(self.shown(), ["event5"])
        # Left out and really another device by now: the node goes, and the
        # new device is published when a listing shows it.
        self.unplug(one, "event5")
        self.plug(self.uhid(0x054c, 0x05c4, 9, instance=3), "event5", 0x054c, 0x05c4, "pacific-padsim/0", "13:69")
        self.assertEqual(self.ask("scan"), (["log pad-nodes remove event5 input7 gone errno=0"],
                                            [("input", "delete", "event5")]))
        self.assertEqual(self.ask("scan"), ([], []))
        self.ask("leave out ")
        lines, events = self.ask("scan")
        self.assertEqual(lines[-1], "log pad-nodes publish event5 input9 dev=13:69 id=054c:05c4 phys=pacific-padsim/0")
        self.assertEqual([e for e in events if e[0] == "input"], [("input", "create", "event5")])
        # Left out and gone: removed.
        self.ask("leave out event5")
        self.unplug(self.uhid(0x054c, 0x05c4, 9, instance=3), "event5")
        self.assertEqual(self.ask("scan"), (["log pad-nodes remove event5 input9 gone errno=0"],
                                            [("input", "delete", "event5")]))

    def test_more_event_devices_than_the_mirror_has_room_for(self):
        for index in range(48):
            self.plug(f"virtual/input/input{index}", f"event{index}", 0, 0, None, f"13:{64 + index}")
        self.assertEqual(self.ask("scan"), ([], []))
        self.plug(self.uhid(0x045e, 0x0b13, 60), "event60", 0x045e, 0x0b13, "pacific-padsim/0", "13:124")
        self.assertEqual(self.ask("scan"), (["log pad-nodes more than 48 event devices: event60 waits"], []))
        self.assertEqual(self.ask("scan"), ([], []))
        # A place is free after the pass that saw a device go.
        self.unplug("virtual/input/input0", "event0")
        self.assertEqual(self.ask("scan"), ([], []))
        lines, events = self.ask("scan")
        self.assertEqual(lines[-1], "log pad-nodes publish event60 input60 dev=13:124 id=045e:0b13 phys=pacific-padsim/0")
        self.assertEqual(self.shown(), ["event60"])

    def test_three_nodes_of_one_pad_and_the_clones(self):
        sony = "virtual/misc/uhid/0005:054C:09CC.0003/input/input"
        for index in range(3):
            self.plug(f"{sony}{4 + index}", f"event{1 + index}", 0x054c, 0x09cc, "pacific-padsim/0", f"13:{65 + index}")
        # A uinput device of Linux 4.4 has no parent in sysfs.
        self.plug("virtual/input/input11", "event4", 0x28de, 0x1302, "pacific-padsim/1", "13:68")
        self.plug("virtual/input/input12", "event5", 0x28de, 0x1302, "pacific-padsim/1", "13:69")
        self.plug("virtual/input/input13", "event40", 0x045e, 0x0b12, "pacific-padsim/3", "13:296")
        lines, events = self.ask("scan")
        self.assertEqual(self.shown(), ["event1", "event2", "event3", "event4", "event40", "event5"])
        self.assertEqual(sorted(e for e in events if e[0] == "input"),
                         sorted(("input", "create", name) for name in self.shown()))
        self.assertEqual(len([line for line in lines if " publish " in line]), 6)
        for index in range(3):
            self.unplug(f"{sony}{4 + index}", f"event{1 + index}")
        self.assertEqual(sorted(self.ask("scan")[1]), [("input", "delete", f"event{n}") for n in (1, 2, 3)])
        self.assertEqual(self.shown(), ["event4", "event40", "event5"])

    def test_nothing_else_is_shown(self):
        good = dict(vendor=0x045e, product=0x0b13, phys="pacific-padsim/0")
        cases = [
            # the lab kernel's own device, and a real pad on USB
            ("virtual/input/input0", dict(vendor=0, product=0, phys=None)),
            ("soc/6a00000.ssusb/usb1/1-1/1-1:1.0/0003:045E:0B12.0002/input/input1",
             dict(vendor=0x045e, product=0x0b12, phys="usb-xhci-hcd.0.auto-1/input0")),
            ("soc/usb1/1-1/0003:045E:0B13.0002/input/input2", good),
            # a uhid device of something else: other ids, or no claim to be the player's
            (self.uhid(0x1234, 0x5678, 3), dict(vendor=0x1234, product=0x5678, phys="pacific-padsim/0")),
            (self.uhid(0x045e, 0x0b13, 4), dict(good, phys="")),
            (self.uhid(0x045e, 0x0b13, 5), dict(good, phys="pacific-padsim/4")),
            (self.uhid(0x045e, 0x0b13, 6), dict(good, phys="pacific-padsim/01")),
            (self.uhid(0x045e, 0x0b13, 7), dict(good, phys="pacific-padsim/")),
            (self.uhid(0x045e, 0x0b13, 8), dict(good, phys="xpacific-padsim/0")),
            # ids that disagree between the HID device and its input device
            (self.uhid(0x045e, 0x0b13, 9), dict(good, product=0x02fd)),
            # the wrong route for the id: a uhid id without the uhid parent, and the reverse
            ("virtual/input/input10", good),
            (self.uhid(0x28de, 0x1302, 11), dict(vendor=0x28de, product=0x1302, phys="pacific-padsim/2")),
            # other places that look alike
            ("virtual/misc/uinput/input12", dict(vendor=0x28de, product=0x1302, phys="pacific-padsim/2")),
            ("virtual/misc/uhid/0005:045E:0B13.0001/input13", good),
            ("virtual/misc/uhid/0005:045e:0b13.0001/input/input14", good),
            ("virtual/misc/uhid/0005:045E:0B13.0001/extra/input/input15", good),
            ("virtual/misc/uhid/0005:045E:0B13.0001/input/input016", good),
            ("virtual/misc/uhid/0005:045E:0B13.0001/input/inputx", good),
        ]
        for index, (folder, fields) in enumerate(cases):
            self.plug(folder, f"event{index}", number=f"13:{64 + index}", **fields)
        # not an event device, and an event device of another major number
        self.plug(self.uhid(0x045e, 0x0b13, 30), "mouse0", number="13:32", **good)
        self.plug(self.uhid(0x045e, 0x0b13, 31, instance=9), "event31", number="14:95", **good)
        self.plug(self.uhid(0x045e, 0x0b13, 32, instance=10), "event032", number="13:96", **good)
        # a link that does not lead where its name says
        (self.root / "sys/class/input/event33").symlink_to(
            "../../devices/" + self.uhid(0x045e, 0x0b13, 30) + "/mouse0")
        for _ in range(3):
            self.assertEqual(self.ask("scan"), ([], []))
        self.assertEqual(self.shown(), [])
        self.assertEqual(list((self.root / "dev/.padsim").iterdir()), [])
        # and with all of that present, the player's own pad still appears
        self.plug(self.uhid(0x045e, 0x0b13, 40, instance=0x12345), "event50", number="13:114", **good)
        self.assertEqual([e for e in self.ask("scan")[1] if e[0] == "input"], [("input", "create", "event50")])
        self.assertEqual(self.shown(), ["event50"])

    def test_number_taken_by_another_device_is_not_shown(self):
        # sysfs still describes the pad; the device number already belongs to something else.
        self.plug(self.uhid(0x045e, 0x0b13, 7), "event5", 0x045e, 0x0b13, "pacific-padsim/0", "13:69",
                  answers="0000:0000 None")
        lines, events = self.ask("scan")
        self.assertEqual(lines, [
            "step mknod /dev/.padsim/event5 13:69",
            "step verify /dev/.padsim/event5 another device",
            "log pad-nodes cannot publish event5 input7 step=2 errno=19"])
        self.assertEqual([e for e in events if e[0] == "input"], [])
        self.assertEqual(list((self.root / "dev/.padsim").iterdir()), [])
        for _ in range(18):
            self.assertNotIn("gave up", "".join(self.ask("scan")[0]))
        self.assertEqual(self.ask("scan")[0][-1], "log pad-nodes gave up on event5 input7 step=2 errno=19")
        self.assertEqual(self.ask("scan"), ([], []))
        self.assertEqual(self.shown(), [])

    def test_a_node_of_someone_else_is_left_alone(self):
        other = self.root / "dev/input/event5"
        other.write_text("the input lab's own pad")
        self.watch.read()
        self.plug(self.uhid(0x045e, 0x0b13, 7), "event5", 0x045e, 0x0b13, "pacific-padsim/0", "13:69")
        lines, events = self.ask("scan")
        self.assertEqual(lines[-1], "log pad-nodes cannot publish event5 input7 step=4 errno=17")
        self.assertEqual([e for e in events if e[0] == "input"], [])
        self.unplug(self.uhid(0x045e, 0x0b13, 7), "event5")
        self.assertEqual(self.ask("scan"), ([], []))
        self.assertEqual(other.read_text(), "the input lab's own pad")

    def test_a_line_for_logcat(self):
        receiver = socket.socket(socket.AF_UNIX, socket.SOCK_DGRAM)
        self.addCleanup(receiver.close)
        try:
            receiver.bind(str(self.root / "dev/socket/logdw"))
        except OSError as error:
            self.skipTest(f"no socket at this path: {error}")
        receiver.settimeout(5)
        lines, _ = self.ask("note publish event5 input7")
        self.assertEqual(lines, ["log pad-nodes publish event5 input7"])
        packet = receiver.recv(4096)
        buffer, thread, seconds, nanoseconds, priority = struct.unpack_from("<BHIIB", packet)
        self.assertEqual((buffer, thread, priority), (0, self.process.pid & 0xffff, 5))
        self.assertLess(nanoseconds, 10**9)
        self.assertGreater(seconds, 1_600_000_000)
        self.assertEqual(packet[12:], b"PacificPadSim\0publish event5 input7\0")
        self.ask("note " + "x" * 240)
        self.assertEqual(receiver.recv(4096)[12:], b"PacificPadSim\0" + b"x" * 199 + b"\0")
        receiver.close()
        (self.root / "dev/socket/logdw").unlink()
        self.assertEqual(self.ask("note nobody listens")[0], ["log pad-nodes nobody listens"])

    def test_installs_the_layouts_once(self):
        lines, _ = self.ask("install")
        self.assertEqual(lines, ["installed 4 errno=0"])
        folder = self.root / "data/system/devices/keylayout"
        self.assertEqual(sorted(p.name for p in folder.iterdir()),
                         [f"Vendor_28de_Product_130{n}.kl" for n in (2, 3, 4, 5)])
        for path in folder.iterdir():
            self.assertEqual(path.read_bytes(), (PLAYER_SOURCE / "keylayout" / path.name).read_bytes())
            self.assertEqual(path.stat().st_mode & 0o7777, 0o644)
        for path in (folder, folder.parent):
            self.assertEqual(path.stat().st_mode & 0o7777, 0o755)
        self.assertFalse((folder.parent / "keychars").exists())
        # A file that is already there is never written over.
        self.assertEqual(self.ask("install")[0], ["installed -1 errno=17"])

    def test_refuses_a_guest_that_has_a_node(self):
        (self.root / "dev/uinput").write_text("")
        lines, events = self.ask("start")
        self.assertEqual(lines, [f"log PacificPadSim refused: {self.root}/dev/uinput exists in the guest"])
        self.assertEqual(events, [])
        (self.root / "dev/uinput").unlink()
        # No uhid in this made-up kernel: the hook says so and leaves /dev as it was.
        self.assertEqual(self.ask("start")[0], ["log PacificPadSim unavailable: the kernel has no uhid"])
        self.assertEqual(sorted(p.name for p in (self.root / "dev").iterdir()), [".padsim", "input", "socket"])
        self.assertFalse((self.root / "data/system/devices").exists())

    def test_a_start_that_fails_takes_its_staging_directory_along(self):
        # Two numbers of the misc major that no device has. Without root the
        # start ends at the directory it may not give to root; with root at
        # the pool, which opens nothing. Either way /dev is left without it.
        (self.root / "dev/.padsim").rmdir()
        (self.root / "dev/input").rmdir()
        for kind, number in (("uhid", "10:1048574"), ("uinput", "10:1048575")):
            (self.root / "sys/class/misc" / kind).mkdir()
            (self.root / "sys/class/misc" / kind / "dev").write_text(number + "\n")
        lines, _ = self.ask("start")
        self.assertEqual(len(lines), 1)
        self.assertRegex(lines[0], r"^log PacificPadSim unavailable: pool errno=\d+$" if not os.geteuid() else
                         r"^log PacificPadSim unavailable: directories errno=1$")
        self.assertEqual(sorted(p.name for p in (self.root / "dev").iterdir()), ["input", "socket"])
        self.assertEqual(list((self.root / "dev/input").iterdir()), [])
        self.assertFalse((self.root / "data/system/devices").exists())
        # The hook ran before and left its directory: it is not taken away.
        (self.root / "dev/.padsim").mkdir()
        self.assertEqual(self.ask("start")[0], ["log PacificPadSim unavailable: directories errno=17"])
        self.assertTrue((self.root / "dev/.padsim").is_dir())


if __name__ == "__main__":
    unittest.main()
