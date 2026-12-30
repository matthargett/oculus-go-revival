#!/usr/bin/env python3
"""Repack the verified Sailfish recovery userspace for a temporary Pacific boot."""
import argparse
import base64
import hashlib
import lzma
import os
from pathlib import Path
import re
import stat
import struct
import subprocess
import tempfile

from probe import CMD, build, require

HERE = Path(__file__).resolve().parent
BOOT = "2cdadceebd69b1e5048b162c8115ee36e97abb005575893c8051ef49be9ece16"
USB = {
    "/soc/ssusb@6a00000": "qcom,dwc-usb3-msm",
    "/soc/ssusb@6a00000/dwc3@6a00000": "snps,dwc3",
    "/soc/qusb@7411000": "qcom,qusb2phy",
    "/soc/ssphy@7410000": "qcom,usb-ssphy-qmp-v2",
    "/soc/dbm@6af8000": "qcom,usb-dbm-1p5",
}
GPU = {"/soc/qcom,kgsl-3d0@b00000": "qcom,kgsl-3d0",
       "/soc/qcom,kgsl-hyp": "qcom,pil-tz-generic"}
# Only the two validated EVT chip selects. The alternate LSM6DSL and
# LIS2MDL stay isolated, including when a reader was explicitly requested.
BMI055 = {"/soc/spi@7579000/bmi055-accel@1", "/soc/spi@7579000/bmi055-gyro@2"}
IMU_SHA256 = "be6b6858d80a2a532e36b4fc99ccbe8fa33f3d84f240fa5ed1a83dbdc23a16b2"
FIRMWARE = ("a530_pm4.fw", "a530_pfp.fw", "a530v3_gpmu.fw2", "a530v3_seq.fw2",
            "a530_zap.mdt", "a530_zap.b00", "a530_zap.b01", "a530_zap.b02")
PROGRAMS = {"sh", "linker64", "init", "adbd", "servicemanager", "toolbox", "toybox"}


def activity_volume(compact=False):
    if compact:
        return 482160640, "764990b003ae3f5907cdfc15daf53ec46d64db1eaeae9ffb57c9800975d9ab72"
    return 502468608, "7303bcbfc2a52eb4b1aeec48806233b5190698c481784afa37820318540c3912"


def host_chunks(path, destination, size, digest):
    chunk = 131072
    require(path.is_file() and path.stat().st_size == size, "wrong host volume size")
    whole = hashlib.sha256()
    hashes = []
    with path.open("rb") as source:
        for offset in range(0, size, chunk):
            data = source.read(min(size - offset, chunk))
            whole.update(data)
            hashes.append(hashlib.sha256(data).digest())
    require(whole.hexdigest() == digest, "wrong host volume hash")
    with destination.open("w") as header:
        print(f"#define HOST_CHUNK {chunk}", file=header)
        print("static const unsigned char host_digests[][32]={", file=header)
        for row in hashes:
            print("{" + ",".join(map(str, row)) + "},", file=header)
        print("};", file=header)


def entries(boot):
    require(boot.stat().st_size == 29966336, "wrong donor size")
    image = boot.read_bytes()
    require(hashlib.sha256(image).hexdigest() == BOOT, "wrong donor SHA256")
    kernel, _, size = struct.unpack_from("<III", image, 8)
    start = 4096 + ((kernel+4095) & ~4095)
    data = lzma.decompress(image[start:start+size])
    pos = 0
    while True:
        require(data[pos:pos+6] == b"070701", "bad newc")
        meta = [int(data[pos+6+i*8:pos+14+i*8], 16) for i in range(13)]
        name = data[pos+110:pos+109+meta[11]].decode()
        if name == "TRAILER!!!":
            return
        require(not name.startswith("/") and ".." not in Path(name).parts and
                re.fullmatch(r"[a-zA-Z0-9._/@+=\[\]-]+", name), "unexpected path " + name)
        pos = (pos+110+meta[11]+3) & ~3
        yield name, meta[1], meta[2], meta[3], data[pos:pos+meta[6]]
        pos = (pos+meta[6]+3) & ~3


# Default NDK r30 static binaries. The alternate holds the Home
# selector references and measures local/global memory instructions.
DISPLAY_PROFILES = {
    902216: "e892b57f24c284a24c2f5fc414176a97711b0b013e63566d495817610cd57793",
    903400: "2b4ab9b0283a0c65aacf41f320a92ce8544717e01309c47df56c77c6d4ae0b4d",
}

# The two slot orders have equal length. Pin both by digest.
# Index by size only to bound the read before checking the digest.
DISPLAY_AUDITS = {
    902952: (
        "dea75a4871387f7efee70fac87da386149b0b34305f8a9a621a45ad15d65e6da",
        "edfc2d380b7163f3f529ed6a36382008324af2982df9a962713ae2f3275ebc4c",
    ),
    904104: (
        "cb1b9743c627c1dcb2314d3d64f50d345966b47f57080f4f06607350c032ed2e",
        "1321ed53199b4145da9d29de4262c5d6248be8c194444d6081eeca065ca0261a",
    ),
    # App-only fault sites, alone and with the held LM slot audit.
    904776: ("eb15981da1216f7ccfbd2a93b16af3c94e50d3bf2ff86f37138a7ffaf9d30ceb",),
    906792: ("1d53f05874ce2cea1d7b1916aac6343f4c5cc429d3392a7a69ba0a139a7306b6",),
    # Held tile diagnostic with application fault sites, both slot orders.
    907240: (
        "bdb24294b968864057ba6c4786f15f4603752e2fc7ac7efc09d64513317a279b",
        "c12375ee73fc03c1e15267e92d5710d279d381c77ce3b46d35477ac854b75659",
        # Tile counters with 120 s lease, forward and reverse.
        "b3a5bfd337deb28bd5c079d6d7b144d1af0bd806f0e421f8ae3d882868dc1e37",
        "2a42fad5f9d6b9da0e9e55dec21a200a4b6f062e07ab414c7d281fe9601375ef",
    ),
}

def display_profile(args):
    path = getattr(args, "profile_display", None)
    if getattr(args, "profile_leader_kgsl", False):
        require(getattr(args, "profile_sf_leader", False), "KGSL batch capture requires --profile-sf-leader")
    if getattr(args, "profile_sf_leader", False) or getattr(args, "profile_fence_cpu", False):
        require(getattr(args, "profile_fences", False), "pulse diagnostics require --profile-fences")
    require(not getattr(args, "webxr_wake_idle", False) or getattr(args, "profile_fences", False),
            "--webxr-wake-idle requires --profile-fences")
    if getattr(args, "profile_fences", False):
        require(path is None, "fence tracing owns tracefs and conflicts with --profile-display")
        require(args.activities and args.composer and args.zygote and args.kgsl and
                args.framework == "services", "--profile-fences requires the activities display lab")
    require(not getattr(args, "profile_sf_split", False) or getattr(args, "profile_sf_fifo", False),
            "--profile-sf-split requires --profile-sf-fifo")
    if getattr(args, "profile_sf_fifo", False):
        require(path is not None, "--profile-sf-fifo requires --profile-display")
        require(not getattr(args, "display_rtprio", False),
                "--profile-sf-fifo requires an ordinary display scheduling baseline")
    if path is None:
        return None
    require(args.activities and args.composer and args.zygote and args.kgsl and
            args.framework == "services", "--profile-display requires the activities display lab")
    # Reject symlinks in any component. Retain exactly the bytes verified
    # through this descriptor, even if the input is subsequently replaced.
    require(path.name and ".." not in path.parts, "invalid display helper path")
    directory = os.O_DIRECTORY | os.O_NOFOLLOW | os.O_RDONLY
    parent = os.open(path.anchor or ".", directory)
    try:
        for part in path.parts[int(path.is_absolute()):-1]:
            child = os.open(part, directory, dir_fd=parent)
            os.close(parent)
            parent = child
        fd = os.open(path.name, os.O_NOFOLLOW | os.O_NONBLOCK | os.O_RDONLY, dir_fd=parent)
    finally:
        os.close(parent)
    try:
        info = os.fstat(fd)
        require(stat.S_ISREG(info.st_mode) and info.st_nlink == 1 and
                (info.st_size in DISPLAY_PROFILES or info.st_size in DISPLAY_AUDITS),
                "unexpected display helper file")
        with os.fdopen(fd, "rb", closefd=False) as stream:
            data = stream.read(info.st_size + 1)
    finally:
        os.close(fd)
    digest = hashlib.sha256(data).hexdigest()
    require(len(data) == info.st_size and
            (digest == DISPLAY_PROFILES.get(info.st_size) or
             digest in DISPLAY_AUDITS.get(info.st_size, ())),
            "unexpected display helper digest")
    return data


def monado_pair(args):
    directory = getattr(args, "monado_dir", None)
    digests = getattr(args, "monado_sha256", None)
    if directory is None and digests is None:
        return None
    require(directory is not None and digests and len(digests) == 2,
            "--monado-dir and --monado-sha256 CLIENT APK must be supplied together")
    require(args.activities and args.imu_calibrate and args.imu_reader_sha256,
            "Monado needs the activity guest and a pinned calibrated IMU reader")

    def read(name, digest):
        require(re.fullmatch(r"[0-9a-fA-F]{64}", digest), "invalid Monado digest")
        fd = os.open(directory/name, os.O_RDONLY | os.O_NOFOLLOW | os.O_NONBLOCK)
        with os.fdopen(fd, "rb") as stream:
            info = os.fstat(fd)
            require(stat.S_ISREG(info.st_mode), "expected a regular Monado artifact")
            data = stream.read()
        require(hashlib.sha256(data).hexdigest() == digest.lower(), "unexpected " + name)
        return data

    client = read("libpacificxr.so", digests[0])
    apk = read("monado-service.apk", digests[1])
    require(client.startswith(b"\x7fELF\x02\x01\x01") and client[16:20] == struct.pack("<HH", 3, 183),
            "expected an arm64 Monado IPC client")
    require(apk.startswith(b"PK\x03\x04"), "expected a Monado service APK")
    return client, apk


def stage_monado(pair, spec, add):
    client, apk = pair
    for name in ("activity-etc/openxr", "activity-etc/openxr/1", "pacific-openxr"):
        spec.append("dir /framework-ld/" + name + " 0755 0 0")
    add("framework-ld/activity-etc/openxr/1/active_runtime.aarch64.json",
        b'{"file_format_version":"1.0.0","runtime":{"library_path":"/data/pacific-openxr/libpacificxr.so"}}\n',
        0o444)
    add("framework-ld/pacific-openxr/libpacificxr.so", client, 0o444)
    add("framework-ld/pacific-openxr/base.apk", apk, 0o444)


PAD_FILES = (("keylayout", ".kl"), ("keychars", ".kcm"))


def pad_sim(args):
    """Lab only (PADS.md): the pad player, its digest and the input files the loader installs."""
    path = getattr(args, "pad_sim", None)
    pin = getattr(args, "pad_sim_sha256", None)
    nofallback = getattr(args, "pad_sim_nofallback", False)
    if path is None:
        require(pin is None and not nofallback,
                "--pad-sim-sha256 and --pad-sim-nofallback require --pad-sim")
        return None
    require(pin is not None and re.fullmatch(r"[0-9a-fA-F]{64}", pin),
            "--pad-sim requires --pad-sim-sha256 with 64 hexadecimal digits")

    def read(file, limit):
        try:
            fd = os.open(file, os.O_RDONLY | os.O_NOFOLLOW | os.O_NONBLOCK)
        except OSError as error:
            raise ValueError(f"unexpected pad file {file.name}: {error.strerror}") from None
        try:
            info = os.fstat(fd)
            require(stat.S_ISREG(info.st_mode) and 0 < info.st_size <= limit,
                    "unexpected pad file " + file.name)
            with os.fdopen(fd, "rb", closefd=False) as stream:
                data = stream.read(limit + 1)
        finally:
            os.close(fd)
        require(len(data) == info.st_size, "unexpected pad file " + file.name)
        return data

    # Retain the exact bytes checked here until the ramdisk is built.
    player = read(path, 8 << 20)
    require(hashlib.sha256(player).hexdigest() == pin.lower(), "unexpected pad player digest")
    # The guest's linker configuration is not the recovery's: static only.
    require(len(player) >= 64 and player.startswith(b"\x7fELF\x02\x01\x01") and
            player[18:20] == struct.pack("<H", 183), "expected a static arm64 pad player")
    table, = struct.unpack_from("<Q", player, 32)
    size, count = struct.unpack_from("<HH", player, 54)
    require(size == 56 and count and table + count * size <= len(player) and
            all(struct.unpack_from("<I", player, table + i * size)[0] != 3 for i in range(count)),
            "expected a static arm64 pad player")
    # build/padsim of the pad player's directory has the input files two levels up.
    source = path.absolute().parent.parent
    files = []
    for folder, suffix in PAD_FILES[:1 + bool(nofallback)]:
        require((source / folder).is_dir() and not (source / folder).is_symlink(),
                f"expected {folder}/ beside the pad player's build directory")
        names = sorted(entry.name for entry in (source / folder).iterdir())
        require(names and all(re.fullmatch(r"Vendor_[0-9a-f]{4}_Product_[0-9a-f]{4}" + re.escape(suffix), name)
                              for name in names), "unexpected name in the pad player's " + folder)
        for name in names:
            data = read(source / folder / name, 65536)
            require(all(byte in (9, 10) or 32 <= byte < 127 for byte in data),
                    "expected plain text in " + name)
            files.append((folder + "/" + name, data))
    return player, pin.lower(), files


def pad_flags(pads, root, config):
    """The loader's compiler flag; with a pad player, also the header that framework-pads.h includes."""
    if pads is None:
        return ["-DTEST_PAD_SIM=0"]
    require({"CONFIG_UHID=y", "CONFIG_INPUT_UINPUT=y", "CONFIG_INPUT_EVDEV=y"} <= config,
            "the pad player requires uhid, uinput and evdev in the kernel")
    _, digest, files = pads
    total = hashlib.sha256()
    lines = ["// Written by lineage_lab.py for one lab image. Lab only.",
             f'#define PADS_SHA256 "{digest}"']
    for index, (name, data) in enumerate(files):
        total.update(name.encode() + b"\0" + len(data).to_bytes(4, "little") + data)
        lines.append(f"static const unsigned char pads_file_{index}[]={{" + ",".join(map(str, data)) + "};")
    lines.append(f'#define PADS_FILES_SHA256 "{total.hexdigest()}"')
    lines.append("static const struct pads_file pads_files[]={")
    lines += [f'{{"{name}",pads_file_{index},sizeof(pads_file_{index})}},'
              for index, (name, _) in enumerate(files)]
    lines.append("};")
    (root / "framework-pad-files.h").write_text("\n".join(lines) + "\n")
    return ["-DTEST_PAD_SIM=1"]


def public_key(path):
    key = path.read_bytes().split()[0]
    require(len(base64.b64decode(key, validate=True)) == 524, "expected adbkey.pub")
    return key + b" pacific-lab\n"


VENUS_FIRMWARE = {
    "venus.b00": "1e6b46a59da4aa853e5704ab105e89bf5ff033e5ad8f768f2d5b1f34b82e8a4d",
    "venus.b01": "bd26fb207c3d3cd0f74526c17f9462bd2ed854a40228da0554071c144a2c63cf",
    "venus.b02": "5918b5e1dfb382d6fab3ade305bfacbab0c8ff790cb7706cd2d9e3c1ddde8294",
    "venus.b03": "7651e507d3b0bfe98f43079c81d010ce7348c5791aa33695b87cb9401689beee",
    "venus.b04": "43b09596e1496809aaa964b34c146580f0566c86bc9d7218a1288fd15fb93424",
    "venus.mdt": "107dc19f447a626bb104ee65192c6b7f600f846f3d7f8651c77f9c2978a7decf",
}


def venus_firmware(args):
    directory = getattr(args, "venus_probe", None)
    if not directory:
        return {}
    require(args.activities and args.kgsl and args.framework == "services",
            "Venus shell probe requires the activities lab")
    result = {}
    for name, digest in VENUS_FIRMWARE.items():
        f = directory / name
        require(f.is_file() and not f.is_symlink() and f.stat().st_size < 1024**2,
                "missing Venus firmware " + name)
        payload = f.read_bytes()
        require(hashlib.sha256(payload).hexdigest() == digest, "mismatched Venus firmware " + name)
        result[name] = payload
    return result


class Lineage:
    pacific_usb = True
    cmdline = CMD.replace(b"rdinit=/init", b"rdinit=/guard androidboot.selinux=permissive")

    def __init__(self, args):
        self.args = args
        self.venus = venus_firmware(args)
        self.profile = display_profile(args)
        self.monado = monado_pair(args)
        self.pads = pad_sim(args)
        require(not args.imu_calibrate or args.imu_reader,
                "--imu-calibrate requires --imu-reader")
        pin = getattr(args, "imu_reader_sha256", None)
        if pin is not None:
            require(args.imu_reader, "--imu-reader-sha256 requires --imu-reader")
            require(re.fullmatch(r"[0-9a-fA-F]{64}", pin),
                    "--imu-reader-sha256 requires 64 hexadecimal digits")
        self.sensors = getattr(args, "sensor_hal", None)
        if self.sensors:
            require(args.imu_calibrate and args.software_keymint and pin,
                    "--sensor-hal needs a pinned calibrated IMU and software KeyMint")
        self.reader = None
        if args.imu_reader:
            require(args.zygote, "--imu-reader requires --zygote")
            path = args.imu_reader
            require(path.is_file() and 64 <= path.stat().st_size <= 1024 * 1024,
                    "expected the ARM64 Pacific IMU reader")
            # Retain the exact bytes checked here until the ramdisk is built.
            self.reader = path.read_bytes()
            require((pin is not None or len(self.reader) == 19432) and
                    self.reader.startswith(b"\x7fELF\x02\x01\x01") and
                    self.reader[16:20] == struct.pack("<HH", 3, 183),
                    "expected the ARM64 Pacific IMU reader")
            expected = IMU_SHA256 if pin is None else pin.lower()
            require(hashlib.sha256(self.reader).hexdigest() == expected,
                    "unexpected Pacific IMU reader digest")

    def retain(self, path, matches):
        if self.venus and path == "/soc/qcom,venus@ce0000":
            return matches == {"qcom,pil-tz-generic"}
        if self.reader and path in BMI055:
            return matches == {"oculus,minisensor"}
        return ((path in USB and matches == {USB[path]}) or
                (self.args.kgsl and path in GPU and matches == {GPU[path]}))

    def ramdisk(self, out, cc):
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            spec = []
            def add(path, data, mode, uid=0, gid=0):
                filename = 'entry%d' % len(spec)
                (root/filename).write_bytes(data)
                # gen_init_cpio -t covers synthetic entries. For regular files
                # the tool uses the input mtime. Normalize only our new copy.
                os.utime(root/filename, (0, 0))
                spec.append(f"file /{path} {filename} {mode:04o} {uid} {gid}")

            for name, mode, uid, gid, data in entries(self.args.donor):
                if name.startswith(("res/", "first_stage_ramdisk/", "vendor/", "odm/")):
                    continue
                if stat.S_ISDIR(mode):
                    spec.append(f"dir /{name} {mode & 0o777:04o} {uid} {gid}")
                elif stat.S_ISLNK(mode):
                    target = data.decode()
                    if name.startswith("system/bin/") and target not in PROGRAMS:
                        continue
                    spec.append(f"slink /{name} {target} 0777 {uid} {gid}")
                elif stat.S_ISREG(mode):
                    if name == "system/bin/recovery":
                        # IsRecoveryMode() looks for this path. Don't run an installer.
                        add(name, b"recovery marker\n", 0o444)
                    elif name.startswith("system/bin/") and name[11:] in PROGRAMS:
                        add(name, data, 0o755)
                    elif name == "system/etc/init/hw/init.rc":
                        rc = (HERE/'lineage.rc').read_bytes()
                        if self.args.activities:
                            original = b"mount tmpfs tmpfs /data mode=0755,size=768m"
                            require(rc.count(original) == 1, "unexpected tmpfs options")
                            rc = rc.replace(original, original + b",android_xattrs=1")
                        if self.args.kgsl:
                            rc += (HERE/'lineage-gpu.rc').read_bytes()
                        if self.args.panel:
                            rc += (HERE/'lineage-panel.rc').read_bytes()
                        if self.args.framework in ("full","services"):
                            # Recovery Binder uses the RECO wire tag. Start the matching
                            # SYST context manager inside the verified image instead.
                            rc = rc.replace(b"    start servicemanager\n", b"")
                        if self.args.framework:
                            rc += (HERE/'framework-loop.rc').read_bytes()
                        if self.args.zygote:
                            rc += (HERE/"idmap-bridge.rc").read_bytes()
                        add(name, rc, 0o644)
                    elif name == "system/etc/ld.config.txt":
                        data = b"dir.artlab = /data/local/tmp/art/bin\n" + data
                        data += (b"\n[artlab]\nnamespace.default.isolated = false\n"
                                 b"namespace.default.visible = true\n"
                                 b"namespace.default.search.paths = /system/${LIB}:/data/local/tmp/art/${LIB}\n")
                        add(name, data, 0o644)
                    elif (name.startswith("system/lib64/") or name in (
                            "system/etc/cgroups.json", "system/etc/ld.config.txt",
                            "system/etc/ramdisk/build.prop", "system/etc/ueventd.rc",
                            "system/etc/mkshrc", "system/etc/init/servicemanager.recovery.rc",
                            "prop.default", "sepolicy") or name.endswith("_contexts")):
                        if name == "prop.default" and self.args.zygote:
                            data = re.sub(rb"(?m)^(ro\.[a-z]+\.product\.cpu\.abilist)=.*$", rb"\1=arm64-v8a", data)
                            data = re.sub(rb"(?m)^(ro\.[a-z]+\.product\.cpu\.abilist32)=.*$", rb"\1=", data)
                            # The guest has no system_other partition or cppreopts service.
                            data = data.replace(b"ro.cp_system_other_odex=1", b"ro.cp_system_other_odex=0")
                            if self.args.activities:
                                if self.profile:
                                    data = data.rstrip(b"\n") + b"\ndebug.atrace.tags.enableflags=2\n"
                                # The RAM-only target has no phone partitions.
                                phone = b"ro.frp.pst=/dev/block/platform/soc/624000.ufshc/by-name/frp\n"
                                require(data.count(phone)==1, "unexpected phone storage declaration")
                                data = data.replace(phone,b"")
                                wfd = b"persist.debug.wfd.enable=1\n"
                                require(data.count(wfd)==1,"unexpected WFD setting")
                                data = data.replace(wfd,b"persist.debug.wfd.enable=0\n")
                                # Rebuilding all of SystemUI for speed on every RAM test heats the Go.
                                ui = b"dalvik.vm.systemuicompilerfilter=speed\n"
                                require(data.count(ui)==1,"unexpected SystemUI filter")
                                data = data.replace(ui,b"dalvik.vm.systemuicompilerfilter=verify\n")
                            if self.args.framework == "services":
                                data = data.rstrip(b"\n") + b"\ndalvik.vm.dex2oat64.enabled=true\n"
                            data = data.replace(b"ro.zygote=zygote64_32", b"ro.zygote=zygote64")
                        add(name, data, 0o644)
            if self.args.framework:
                config = set((out/".config").read_text().splitlines())
                require("CONFIG_SQUASHFS=y" in config, "missing SquashFS")
                profile_flags = []
                if self.profile:
                    require({"CONFIG_PERF_EVENTS=y", "CONFIG_ARM_PMU=y", "CONFIG_HW_PERF_EVENTS=y",
                             "CONFIG_EVENT_TRACING=y", "CONFIG_FTRACE=y",
                             "CONFIG_SECURITY_PERF_EVENTS_RESTRICT=y"} <= config,
                            "missing restricted task PMU or kernel tracing support")
                    profile_flags = ["-DTEST_DISPLAY_PROFILE=1", f"-DPROFILE_BYTES={len(self.profile)}",
                                     f'-DPROFILE_HASH="{hashlib.sha256(self.profile).hexdigest()}"']
                if self.reader:
                    require({"CONFIG_MISCFIFO=y", "CONFIG_OCULUS_MINISENSOR_SPI=y"} <= config,
                            "BMI055 reader requires the Pacific minisensor and FIFO drivers")
                if getattr(self.args, "profile_sf_fifo", False):
                    profile_flags.append("-DTEST_PROFILE_SF_FIFO=1")
                    if getattr(self.args, "profile_sf_split", False):
                        profile_flags.append("-DTEST_PROFILE_SF_SPLIT=1")
                size, digest, count = {
                    "probe": (5324800, "222586987bf25425537780edb15de53a4866b46c7ddef8fdcbf2ac605d2106b5", 1),
                    "services": (502464512, "e12b5fb4ad8f462a4ba7bc341c61f9af660de9170391d8eaa28ff9b823670e7f", 32),
                    "full": (501686272, "004d1c467f04a2a77b31b7e3003bb1dad2095132e455738669fcb0d698e15054", 32)
                }[self.args.framework]
                if self.args.activities:
                    size, digest = activity_volume(self.args.compact_activities)
                if self.args.host_framework:
                    require("CONFIG_FUSE_FS=y" in config, "host framework requires FUSE")
                    host_chunks(self.args.host_framework, root/"framework-blocks.h", size, digest)
                subprocess.run([cc, "-std=gnu11", "-O2", "-mcpu=kryo", "-Werror", "-Wall", "-Wextra",
                                f"-DFW_BYTES={size}", f'-DFW_HASH="{digest}"', f"-DFW_APEXES={count}",
                                "-I", root, f"-DTEST_HOST_FRAMEWORK={int(bool(self.args.host_framework))}",
                                f"-DTEST_TRIM_LOOP_CACHE={int(self.args.trim_loop_cache)}",
                                f"-DTEST_STEREO={int(bool(self.args.stereo))}",
                                f"-DTEST_SERVICES={int(self.args.framework=='services')}",
                                f"-DTEST_HEALTH={int(self.args.health)}",
                                f"-DTEST_COMPOSER_DFPS={int(self.args.composer_dfps)}",
                                f"-DTEST_COMPOSER={int(self.args.composer)}",
                                f"-DTEST_BRESENHAM={int(self.args.bresenham_test)}",
                                f"-DTEST_PROVOKING_VERTEX={int(self.args.format_lists and not self.args.no_provoking_vertex)}",
                                f"-DTEST_FORMAT_LISTS={int(self.args.format_lists)}",
                                f"-DTEST_MAPPER_CUBE_PROBE={int(self.args.mapper_cube_probe)}",
                                f"-DTEST_SDM_EXTENSION={int(self.args.sdm_extension)}",
                                f"-DTEST_DISPLAY_NICE={int(self.args.display_nice)}",
                                f"-DTEST_DISPLAY_RTPRIO={int(self.args.display_rtprio)}",
                                f"-DTEST_ZYGOTE={int(self.args.zygote)}",
                                f"-DTEST_IMU_READER={int(bool(self.reader))}",
                                *profile_flags,
                                f"-DTEST_IMU_CALIBRATE={int(self.args.imu_calibrate)}",
                                f"-DTEST_RAM_VOLD={int(bool(self.args.ram_vold))}",
                                f"-DTEST_PACIFIC_FENCES={int(getattr(self.args, 'profile_fences', False))}",
                                f"-DTEST_PACIFIC_SF_KGSL={int(getattr(self.args, 'profile_leader_kgsl', False))}",
                                f"-DTEST_PACIFIC_SF_LEADER={int(getattr(self.args, 'profile_sf_leader', False))}",
                                f"-DTEST_PACIFIC_FENCE_CPU={int(getattr(self.args, 'profile_fence_cpu', False))}",
                                f"-DTEST_WEBXR_WAKE_IDLE={int(getattr(self.args, 'webxr_wake_idle', False))}",
                                f"-DTEST_PACIFIC_CPU={int(self.args.interactive_cpu)}",
                                f"-DTEST_KGSL_MIN={int(self.args.kgsl_min_trial or self.args.direct_ahb_trial)}",
                                f"-DTEST_KGSL_AHB={int(self.args.direct_ahb_trial)}",
                                f"-DTEST_MONADO={int(bool(self.monado))}",
                                *pad_flags(self.pads, root, config),
                                f"-DTEST_ACTIVITIES={int(self.args.activities)}",
                                f"-DTEST_SOFTWARE_KEYMINT={int(bool(self.args.software_keymint))}",
                                f"-DTEST_SOFTWARE_AUDIO={int(self.args.software_audio)}",
                                f"-DTEST_SOFTWARE_MEDIA={int(self.args.software_media)}",
                                f"-DTEST_VENUS_NODE={int(bool(self.venus))}",
                                f"-DALLOCATOR={int(bool(self.args.allocator))}",
                                HERE/"framework-loop.c", "-o", root/"fwlab", "-ldl"], check=True)
                spec.append("dir /framework-ld 0755 0 0")
                if self.args.activities:
                    for component in ("","/permissions","/vintf"):
                        spec.append("dir /framework-ld/activity-etc"+component+" 0755 0 0")
                    if self.monado:
                        stage_monado(self.monado, spec, add)
                    if self.sensors:
                        add("framework-ld/activity-etc/permissions/pacific-sensors.xml",
                            b'<permissions><feature name="android.hardware.sensor.accelerometer"/>'
                            b'<feature name="android.hardware.sensor.gyroscope"/></permissions>\n',0o444)
                    add("framework-ld/activity-etc/permissions/pacific-widgets.xml",
                        b'<permissions><feature name="android.software.app_widgets"/></permissions>\n',0o444)
                ld = (HERE/"framework-ld.config.txt").read_bytes()
                if self.args.allocator:
                    data = self.args.allocator.read_bytes()
                    expected = ("179d4e0c78c5f87a4eb92c41144814f678eaeda1b18dad07e7e65c2feef8aa24"
                                if self.args.composer else
                                "7dc1f7bc792bfb8b2eb6a483bbf57b1394299611aa218ae0136c89a1824d457c")
                    if self.args.health:
                        expected = "875c17d4b6e8666fa495631fdab74a72e53dc0a2991e1933fa3902983021f536"
                    if self.args.sdm_extension:
                        expected = "4cd09a91c74917d743c53b5df7d0cd7df6e5a6db82bf5d024e65175b37146269"
                    if self.args.format_lists:
                        expected = ("fec7838d665cd478aad02fbcd2da2f8232d44e0d522e141a85c4e4f015551a56"
                                    if self.args.no_provoking_vertex else
                                    "b30484bd300d1b3080a7da67911c95c6cde04afcee2ad23d8d95e6bd4741d278")
                    if self.args.mapper_cube_probe:
                        expected = ("eaec520a77c220a7533f37c2b988f57d735d16e0f22c6ea9a7f2b8ad99c7d9df"
                                    if self.args.no_provoking_vertex else
                                    "082be7339221a6375c8b1d8e343a8d6e852ba13612b93d4752dae0e40667e2a4")
                    if self.args.bresenham_test:
                        expected = ("a6adac249766d041f06fb036dede5b8da51ed27c3a99af0c10f6fabcd64119e7"
                                    if self.args.mapper_cube_probe else
                                    "2e922b2417901aafe72b0c89208d1c2c7787cb0508b6e449391c1043b2425d68")
                    require(hashlib.sha256(data).hexdigest() == expected, "wrong display bundle")
                    from framework_sphal import framework_sphal
                    ld = framework_sphal(ld)
                    if self.args.composer:
                        ld = b"dir.vendor = /vendor/bin\n" + ld
                    ld = b"dir.vendor = /vendor/bin/hw\n" + ld + (HERE/"vendor-ld.config.txt").read_bytes()
                if self.args.stereo:
                    dex = self.args.stereo.read_bytes()
                    require(hashlib.sha256(dex).hexdigest() ==
                            "4ae097268b8e0b3b67a9d4357f20e3a4dd065e3592df9fd92d5cc4c11ac495b7",
                            "unexpected graphics probe dex")
                    add("framework-ld/check.dex", dex, 0o444)
                if self.args.zygote:
                    suspend = self.args.suspend_service.read_bytes()
                    require(hashlib.sha256(suspend).hexdigest() ==
                            "c678835c41f69d3592680c0b132fce7b7f6f67081f080eee3fd79097fe4d6107",
                            "wrong Android system suspend service")
                    add("framework-ld/suspend-service", suspend, 0o755)
                    if self.args.framework == "services":
                        ld=b"dir.framework = /apex/com.android.tethering/bin\ndir.framework = /apex/com.android.os.statsd/bin\n"+ld
                    ld=b"dir.framework = /linkerconfig\n"+ld
                if self.reader:
                    add("framework-ld/pacific-imu", self.reader, 0o755)
                if self.pads:
                    add("framework-ld/padsim", self.pads[0], 0o755)
                if self.sensors:
                    for name, mode, digest in (
                            ("pacific-sensors", 0o755,
                             "ac197b62a0a230eb8ad452a4dd0559fbd18b457df559b780c3782a6d463d9144"),
                            ("android.hardware.sensors@1.0-impl.so", 0o644,
                             "bc79b4dde35a4a025d6fe8a3f506dd34c96e32508975bc15152d12eaa0f890c2")):
                        blob = (self.sensors / name).read_bytes()
                        require(hashlib.sha256(blob).hexdigest() == digest, "unexpected " + name)
                        add("framework-ld/" + name, blob, mode)
                if self.args.ram_vold:
                    ram_vold = self.args.ram_vold.read_bytes()
                    require(hashlib.sha256(ram_vold).hexdigest() ==
                            "386737c89630fb09a19bb1b320c595b5a8eb755e3a77ec2f4bc44c7a5852a903",
                            "unexpected lab volume service")
                    add("framework-ld/ram-vold", ram_vold, 0o755)
                if self.profile:
                    add("framework-ld/pacific-counters", self.profile, 0o755)
                if self.args.software_keymint:
                    for src, name, mode, digest in [
                            (self.args.software_keymint, "ram-keymint", 0o755,
                             "f88d155b8c46391ba0aafb578d7a8a44feadf2c2b9eeed58707069746b1131a6"),
                            (HERE/"ram-keymint/keymint.xml", "keymint.xml", 0o444,
                             "0f3be1ab3f11ad5f90f24783231d362e2e3babb2953721440802ba1d72001189")]:
                        blob = src.read_bytes()
                        require(hashlib.sha256(blob).hexdigest() == digest, "unexpected " + name)
                        if self.sensors and name == "keymint.xml":
                            # The pinned ODM manifest is mounted before hwservicemanager starts.
                            blob = blob.replace(b"</manifest>", b"""    <hal format="hidl">
        <name>android.hardware.sensors</name>
        <transport>hwbinder</transport>
        <fqname>@1.0::ISensors/default</fqname>
    </hal>
</manifest>""")
                        add("framework-ld/" + name, blob, mode)
                if self.args.software_audio:
                    ld = b"dir.sound32 = /odm/bin/hw\n" + ld + b"\n" + (HERE/"sound-ld.config.txt").read_bytes()
                if self.args.software_media:
                    ld = (b"dir.player32 = /odm/system/bin\ndir.swcodec = /apex/com.android.media.swcodec/bin\n"
                          + ld + b"\n" + (HERE/"media-ld.config.txt").read_bytes()
                          + (HERE/"sphal-ld.config.txt").read_bytes())
                add("framework-ld/ld.config.txt", ld, 0o444)
                add("system/bin/fwlab", (root/"fwlab").read_bytes(), 0o755)
            if self.args.kgsl:
                spec.extend(["dir /lib 0755 0 0", "dir /vendor/firmware 0755 0 0",
                             "slink /lib/firmware /vendor/firmware 0777 0 0"])
                for name, payload in self.venus.items():
                    add("vendor/firmware/" + name, payload, 0o444)
                for name in FIRMWARE:
                    f = self.args.kgsl / name
                    require(f.is_file() and not f.is_symlink() and 0 < f.stat().st_size < 262144,
                            "missing graphics firmware " + name)
                    add("vendor/firmware/" + name, f.read_bytes(), 0o444)
            if self.args.egl:
                spec.extend(["dir /vendor/lib64 0755 0 0", "dir /vendor/lib64/egl 0755 0 0",
                             "slink /system/vendor /vendor 0777 0 0", "dir /system/lib64/hw 0755 0 0"])
                # The API 25 EGL dispatch library dlopens these wrappers by
                # absolute path even when received through LD_LIBRARY_PATH.
                for name in ("libEGL.so", "libGLESv1_CM.so", "libGLESv2.so", "libGLESv3.so"):
                    path = self.args.egl / name
                    require(path.is_file() and not path.is_symlink() and 0 < path.stat().st_size < 2 << 20,
                            "missing GLES wrapper " + name)
                    add("system/lib64/" + name, path.read_bytes(), 0o644)
                for name in ("libEGL_adreno.so", "libGLESv2_adreno.so", "libGLESv1_CM_adreno.so",
                             "eglSubDriverAndroid.so", "gralloc.msm8996.so"):
                    f = self.args.egl / name
                    require(f.is_file() and not f.is_symlink() and 0 < f.stat().st_size < 18 << 20,
                            "missing driver " + name)
                    if name.startswith("gralloc"):
                        add("system/lib64/hw/gralloc.default.so", f.read_bytes(), 0o644)
                        add("system/lib64/hw/"+name, f.read_bytes(), 0o644)
                    else:
                        add("vendor/lib64/egl/"+name, f.read_bytes(), 0o644)
            spec.append("nod /dev/kmsg 0600 0 0 c 1 11")
            add("adb_keys", public_key(self.args.pubkey), 0o644)
            subprocess.run([cc, "-Os", "-ffreestanding", "-fno-stack-protector",
                            "-nostdlib", "-static", "-Wl,-e,_start", "-Wl,--build-id=none",
                            "-Werror", "-Wall", "-Wextra", f"-DRETURN_MARKER={int(self.args.activities)}", f"-DLINEAGE_SECONDS={self.args.hold}",
                            HERE/"init-probe.c", "-o", root/"guard"], check=True)
            add("guard", (root/"guard").read_bytes(), 0o755)
            (root/"spec").write_text("\n".join(spec)+"\n")
            cpio = subprocess.check_output([out/"usr/gen_init_cpio", "-t", "0", "spec"], cwd=root)
            require(len(cpio) < 48*1024*1024, "oversize recovery")
            return lzma.compress(cpio, check=lzma.CHECK_CRC32, preset=1)


if __name__ == "__main__":
    cli = argparse.ArgumentParser(description=__doc__)
    for field in ("out", "cc", "backup", "donor", "pubkey", "dest"):
        cli.add_argument(field, type=Path)
    cli.add_argument("--hold", type=int, default=40, choices=range(20, 301, 2))
    cli.add_argument("--framework", choices=["probe", "full", "services"])
    cli.add_argument("--kgsl", type=Path)
    cli.add_argument("--venus-probe", type=Path, help="Go Venus firmware for a recovery-shell decoder probe")
    cli.add_argument("--egl", type=Path)
    cli.add_argument("--panel", action="store_true", help="enable a shell framebuffer test on the Go")
    cli.add_argument("--allocator", type=Path)
    cli.add_argument("--stereo",type=Path)
    cli.add_argument("--profile-sf-split", action="store_true",
                     help="pair FIFO 2 on CPUs 0–1 with a PrismWarp CPU 2–3 trial in trace 2")
    cli.add_argument("--profile-sf-fifo", action="store_true",
                     help="test SurfaceFlinger main thread FIFO 2 in trace 2, or both traces with --profile-sf-split")
    cli.add_argument("--profile-display", type=Path, metavar="HELPER",
                     help="enable private PMU and frame traces with a pinned static helper")
    cli.add_argument("--health", action="store_true", help="add read-only vendor battery diagnostics")
    cli.add_argument("--composer", action="store_true", help="start HIDL composer on the Pacific framebuffer")
    cli.add_argument("--composer-dfps", action="store_true",
                     help="allow SDM to change the rate on a validated 60–72 Hz panel in the activity guest")
    cli.add_argument("--format-lists", action="store_true", help="use the pinned Vulkan format-list display bundle")
    cli.add_argument("--bresenham-test", action="store_true", help="isolate A5xx Bresenham line rasterization")
    cli.add_argument("--no-provoking-vertex", action="store_true", help="use the original format-list HAL")
    cli.add_argument("--mapper-cube-probe", action="store_true", help="test mapper cube requests in the private display bundle")
    cli.add_argument("--sdm-extension", action="store_true", help="require the display strategy plugin in the health volume")
    cli.add_argument("--display-nice", action="store_true",
                     help="start SurfaceFlinger and HWC with niceness -10 in the activity guest")
    cli.add_argument("--display-rtprio", action="store_true", help="allow HWC and SurfaceFlinger to request FIFO priority up to 2")
    cli.add_argument("--zygote", action="store_true")
    cli.add_argument("--suspend-service",type=Path)
    cli.add_argument("--imu-reader", type=Path, metavar="READER",
                     help="stage the verified Pacific BMI055 reader for a three-second rate check")
    cli.add_argument("--imu-reader-sha256", metavar="HEX",
                     help="pin a trusted locally built IMU reader instead of the published build")
    cli.add_argument("--imu-calibrate", action="store_true",
                     help="keep the reader running for stationary calibration and Prism orientation")
    cli.add_argument("--ram-vold", type=Path, help="temporary volume service for user zero on tmpfs")
    cli.add_argument("--host-framework", type=Path, help="verify SquashFS chunks fetched from the USB host")
    cli.add_argument("--trim-loop-cache", action="store_true", help="release clean pages of the verified outer system volume before the first probe")
    cli.add_argument("--software-audio", action="store_true", help="use the RAM-only 32-bit default audio HAL")
    cli.add_argument("--software-media", action="store_true", help="start media.player and the software codec store")
    cli.add_argument("--profile-fences", action="store_true", help="record bounded Pacific thermal and GPU events in RAM")
    cli.add_argument("--profile-fence-cpu", action="store_true", help="add CPU policy transitions to the fence trace")
    cli.add_argument("--profile-leader-kgsl", action="store_true", help="join compact KGSL queue events to the SF leader trace")
    cli.add_argument("--profile-sf-leader", action="store_true", help="track SF leader scheduling and CPU transitions during timewarp deadline testing")
    cli.add_argument("--webxr-wake-idle", action="store_true",
                     help="enable the marker-controlled WebXR HMP trial in the RAM pulse worker")
    cli.add_argument("--kgsl-min-trial", action="store_true",
                     help="try the 510 MHz KGSL minimum for uptime 158 to 292 seconds")
    cli.add_argument("--direct-ahb-trial", action="store_true",
                     help="guard a 315 MHz KGSL minimum during the same-boot direct AHB transport check")
    cli.add_argument("--interactive-cpu", action="store_true", help="use interactive scaling with reduced CPU ceilings")
    cli.add_argument("--compact-activities", action="store_true", help="require repack-activities.sh output")
    cli.add_argument("--activities", action="store_true", help="use the offline metadata volume and disable phone-only settings")
    cli.add_argument("--software-keymint", type=Path, metavar="REGISTRAR",
                     help="register the donor's software-only KeyMint in the RAM guest")
    cli.add_argument("--monado-dir", type=Path, metavar="DIR",
                     help="stage the private arm64 IPC client and service APK together")
    cli.add_argument("--monado-sha256", nargs=2, metavar=("CLIENT", "APK"),
                     help="pin the trusted local Monado build in client, service order")
    cli.add_argument("--sensor-hal", type=Path, metavar="DIR",
                     help="add the optional verified HIDL bridge and Pacific BMI055 service")
    cli.add_argument("--pad-sim", type=Path, metavar="PATH",
                     help="start the pad player for simulated game controllers (PADS.md); "
                          "PATH is its static arm64 build/padsim")
    cli.add_argument("--pad-sim-sha256", metavar="HEX", help="pin the pad player given with --pad-sim")
    cli.add_argument("--pad-sim-nofallback", action="store_true",
                     help="also install the pad player's key character maps without fallback keys")
    args = cli.parse_args()
    require(not args.host_framework or args.activities, "--host-framework requires --activities")
    require(not args.pad_sim or args.activities, "--pad-sim requires --activities")
    require(not args.trim_loop_cache or args.activities, "--trim-loop-cache requires --activities")
    require(not args.stereo or args.composer, "stereo proof requires composer")
    require(not args.software_media or args.software_audio, "software media requires --software-audio")
    require(not args.direct_ahb_trial or not args.kgsl_min_trial,
            "choose one KGSL experiment")
    require(not args.direct_ahb_trial or (args.interactive_cpu and args.monado_dir and args.hold >= 224),
            "--direct-ahb-trial requires --interactive-cpu, --monado-dir and --hold >= 224")
    require(not args.kgsl_min_trial or args.interactive_cpu,
            "--kgsl-min-trial requires --interactive-cpu")
    require(not args.interactive_cpu or args.activities, "--interactive-cpu requires --activities")
    require(not args.compact_activities or args.activities, "--compact-activities requires --activities")
    require(not args.software_keymint or args.activities, "software KeyMint requires --activities")
    require(args.hold <= 180 or args.activities, "longer deadlines are reserved for the activity test")
    require(not args.activities or args.software_audio, "activity profile needs software audio")
    require(not args.software_audio or args.ram_vold, "software audio requires --ram-vold")
    require(not args.ram_vold or args.framework=="services", "RAM volume needs the services profile")
    require(not args.health or args.composer, "health test requires composer")
    require(not args.format_lists or args.sdm_extension, "--format-lists requires --sdm-extension")
    require(not args.bresenham_test or (args.format_lists and not args.no_provoking_vertex),
            "--bresenham-test needs --format-lists with provoking vertex")
    require(not args.no_provoking_vertex or args.format_lists, "--no-provoking-vertex requires --format-lists")
    require(not args.mapper_cube_probe or args.format_lists, "--mapper-cube-probe requires --format-lists")
    require(not args.sdm_extension or args.health, "--sdm-extension requires --health")
    require(not args.composer_dfps or (args.activities and args.composer),
            "--composer-dfps requires --activities and --composer")
    require(not args.display_nice or (args.activities and args.composer),
            "--display-nice requires --activities and --composer")
    require(not args.display_rtprio or (args.activities and args.composer),
            "--display-rtprio requires --activities and --composer")
    require(not args.composer or args.zygote, "composer requires Zygote")
    require(not args.zygote or (args.allocator and args.suspend_service), "zygote requires allocator lab and signed suspend binary")
    require(args.framework!="services" or args.health, "services needs health profile")
    require(not args.allocator or (args.kgsl and args.framework in ("full","services")), "allocator needs KGSL and full")
    require(not args.egl or args.kgsl, "EGL requires KGSL")
    os.umask(0o077)
    require(not (args.panel and args.composer), "choose a single framebuffer owner")
    build(args.out.resolve(), args.cc.absolute(), args.backup, args.dest,
          args.panel or args.composer, Lineage(args))
