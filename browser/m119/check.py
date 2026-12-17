#!/usr/bin/env python3
"""Check the M119 OpenXR subset and test the patches in a scratch tree."""

import argparse
import base64
from concurrent.futures import ThreadPoolExecutor
import hashlib
import os
from pathlib import Path
import subprocess
import tempfile
import threading

HERE = Path(__file__).resolve().parent
CHROME = "baf84c2d246a45577b7ddd2b8d8d2e2cf36e12e2"
SDK = "58a00cf85c39ad5ec4dc43a769624e420c06179a"
XR = "third_party/openxr/src/"
JAVA = "components/webxr/android/java/src/org/chromium/components/webxr/"
ANNOTATION = "build/android/java/src/org/chromium/build/annotations/UsedByReflection.java"
WRAP = XR + "src/external/android-jni-wrappers/wrap/"


def require(ok, message):
    if not ok:
        raise SystemExit(message)


USE_MIRROR = threading.Event()


def fetch(name):
    repo, rev = "chromium/src", CHROME
    if name.startswith(XR):
        repo, rev, name = "external/github.com/KhronosGroup/OpenXR-SDK", SDK, name[len(XR):]
    # Avoid repeatedly hitting Gitiles when it throttles a batch. The
    # alternate repositories use the same commit IDs. Both paths are
    # checked against the exact same pinned digest before any patching.
    args = ["curl", "-fsS", "--max-filesize", "1000000", "--max-time", "45"]
    if not USE_MIRROR.is_set():
        url = f"https://chromium.googlesource.com/{repo}/+/{rev}/{name}?format=TEXT"
        try:
            blob = subprocess.check_output([*args, url], stderr=subprocess.PIPE)
        except subprocess.CalledProcessError:
            if not USE_MIRROR.is_set():
                print("Gitiles unavailable. Using the pinned GitHub sources.", flush=True)
            USE_MIRROR.set()
        else:
            return base64.b64decode(blob, validate=True)
    mirror = "chromium/chromium" if rev == CHROME else "KhronosGroup/OpenXR-SDK"
    url = f"https://raw.githubusercontent.com/{mirror}/{rev}/{name}"
    return subprocess.check_output([*args, "--retry", "2", url])


def prepare(root, checkout):
    def verify(line):
        digest, name = line.split()
        require(not Path(name).is_absolute() and ".." not in Path(name).parts, name)
        source = (checkout / name).read_bytes() if checkout else fetch(name)
        require(hashlib.sha256(source).hexdigest() == digest,
                "Source mismatch, expected pristine M119 and SDK files. Check " + name)
        dest = root / name
        dest.parent.mkdir(parents=True, exist_ok=True)
        dest.write_bytes(source)

    pins = (HERE / "pins.sha256").read_text().splitlines()
    with ThreadPoolExecutor(4) as pool:
        list(pool.map(verify, pins))
    print(f"Verified {len(pins)} pinned files. Testing only temporary copies.", flush=True)


def audit(root):
    def evidence(name, token):
        text = (root / name).read_text()
        require(token in text, f"{name} missing expected marker {token}")
        line = text[:text.index(token)].count("\n") + 1
        print(f"  {name}#{line}  {token}")

    print("Configuration")
    evidence("DEPS", SDK)
    evidence("build/config/android/config.gni", "default_min_sdk_version = 24")
    flags = "device/vr/buildflags/buildflags.gni"
    evidence(flags, 'current_cpu == "arm64"')
    evidence(flags, "enable_openxr = checkout_openxr")
    evidence("content/public/common/content_switches.cc", 'kWebXrRuntimeOpenXr[] = "openxr"')
    print("Startup")
    evidence(XR + "src/loader/android_utilities.cpp", "getContentResolver().query(uri, projection)")
    evidence(WRAP + "android.content.cpp", "query2(classRef().getMethod(")
    evidence(JAVA + "XrHostActivity.java", "assert (XrSessionCoordinator.onXrHostActivityReady(this))")
    print("Activity handoff")
    evidence("components/webxr/android/openxr_platform_helper_android.cc",
             "create_info_.applicationActivity = activity_.obj()")
    evidence("components/webxr/android/BUILD.gn", '"//build/android:build_java"')
    evidence("build/android/chromium_annotations.flags",
             "@org.chromium.build.annotations.UsedByReflection <methods>;")
    print("Original API 25 transport blockers")
    evidence("components/webxr/android/openxr_device_provider.cc", "if (device::XrImageTransportBase::UseSharedBuffer())")
    evidence("base/android/android_hardware_buffer_compat.cc", "SDK_VERSION_OREO")
    evidence("device/vr/windows/compositor_base.cc", "SUBMIT_AS_MAILBOX_HOLDER")
    evidence("device/vr/openxr/openxr_render_loop.cc", "SubmitFrameMissing(frame_index, mailbox.sync_token)")
    evidence("device/vr/openxr/android/openxr_graphics_binding_open_gles.cc",
             "renderer_->Draw(swap_chain_info.shared_buffer_texture")
    print("Existing Cardboard SurfaceTexture path")
    evidence("device/vr/android/cardboard/cardboard_render_loop.cc", "ProcessFrameFromMailbox(")
    evidence("components/webxr/mailbox_to_surface_bridge_impl.cc", "gl->WaitSyncTokenCHROMIUM")
    evidence("device/vr/android/xr_image_transport_base.cc", "transport_surface_texture_->UpdateTexImage()")


def compile_check(root, patched):
    jar = Path(os.environ["ANDROID_JAR"]).resolve()
    tools = Path(os.environ["ANDROID_NDK_HOME"]) / "toolchains/llvm/prebuilt"
    clang, = tools.glob("*/bin/aarch64-linux-android25-clang++")
    # Compile the exact JNI metadata translation unit. The inline Bundle
    # overload is unused here, so only eagerly resolved descriptors survive.
    obj = root / "resolver.o"
    subprocess.run([clang, "-std=c++17", "-O2", "-fno-exceptions", "-isystem",
                    root / XR / "src/external/jnipp", "-c", root / WRAP / "android.content.cpp",
                    "-o", obj], check=True)
    resolver = subprocess.check_output(["javap", "-classpath", jar, "-s", "android.content.ContentResolver"])
    old = b"(Landroid/net/Uri;[Ljava/lang/String;Ljava/lang/String;[Ljava/lang/String;Ljava/lang/String;)Landroid/database/Cursor;"
    new = b"(Landroid/net/Uri;[Ljava/lang/String;Landroid/os/Bundle;Landroid/os/CancellationSignal;)Landroid/database/Cursor;"
    require(old in resolver and new not in resolver, "Set ANDROID_JAR to the API 25 platform jar")
    binary = obj.read_bytes()
    require(old in binary and (new in binary) != patched, "Unexpected eager JNI query descriptors")

    # The rest of Chromium is deliberately absent. Stub just the three static
    # calls to the coordinator, then inspect the real Activity bytecode.
    stub = root / "XrSessionCoordinator.java"
    stub.write_text("""package org.chromium.components.webxr;
class XrSessionCoordinator {
    static boolean hasActiveSession() { return true; }
    static boolean onXrHostActivityReady(android.app.Activity a) { return true; }
    static boolean endActiveSession() { return true; }
}
""")
    subprocess.run(["javac", "--release", "8", "-proc:none", "-cp", jar, "-d", root,
                    root / JAVA / "XrHostActivity.java", root / ANNOTATION, stub], check=True)
    bytecode = subprocess.check_output(["javap", "-classpath", root, "-c",
                                       "org.chromium.components.webxr.XrHostActivity"], text=True)
    method = bytecode.split("void onAttachedToWindow();")[1].split("void onStop();")[0]
    before, call, _ = method.partition("XrSessionCoordinator.onXrHostActivityReady:")
    require(call and ("$assertionsDisabled" in before) != patched,
            "Unexpected host Activity callback control flow")
    print("API 25 metadata and Java callback checks passed for",
          "patched" if patched else "original", "sources.", flush=True)


def test_surface(root):
    # Only after compiling against API 25, shadow the view classes to drive
    # callbacks on a host JVM. The host-only classes never enter a phone build.
    activity = "org.chromium.components.webxr.XrHostActivity"
    bytecode = subprocess.check_output(["javap", "-classpath", root, "-p", "-v", activity],
                                       text=True)
    require("private volatile android.view.Surface mPublishedSurface;" in bytecode and
            "public android.view.Surface goXrSurface();" in bytecode and
            "org.chromium.build.annotations.UsedByReflection(" in bytecode,
            "Missing volatile handoff, JNI method or shrinker annotation")
    cp = os.pathsep.join([str(root), os.environ["ANDROID_JAR"]])
    subprocess.run(["javac", "--release", "8", "-proc:none", "-cp", cp, "-d", root,
                    *sorted((HERE / "test").glob("*.java"))], check=True)
    subprocess.run(["java", "-da", "-cp", cp,
                    "org.chromium.components.webxr.SurfaceCycle"], check=True)


def test_transport(root, compile_tests):
    # Compile the actual patched methods against small doubles, including
    # the common compositor code that normally performs the Mojo replies.
    # Keep this separate from a real GN build or on-device browser test.
    names = {
        "device/vr/openxr/android/openxr_graphics_binding_open_gles.cc": (
            "OpenXrGraphicsBindingOpenGLES",
            ["PrepareSurface", "QueueMailbox", "Render"]),
        "device/vr/windows/compositor_base.cc": (
            "XRCompositorCommon",
            ["BeginSurfaceFrame", "WaitingForSurfaceFrame", "SurfaceFrameReady",
             "FailSurfaceFrame", "MarkFrameSubmitted", "SubmitFrameMissing",
             "MaybeCompositeAndSubmit"]),
        "device/vr/openxr/openxr_render_loop.cc": (
            "OpenXrRenderLoop",
            ["SubmitFrame", "OnSurfaceFrameAvailable", "SurfaceTimedOut"]),
    }
    bodies = []
    for source, (cls, methods) in names.items():
        text = (root / source).read_text()
        for name in methods:
            marker = f" {cls}::{name}("
            require(text.count(marker) == 1, "Unexpected definition " + marker)
            at = text.index(marker)
            # Chromium formats the closing brace at column zero.
            bodies.append(text[text.rindex("\n", 0, at) + 1:text.index("\n}", at) + 2])

    def ordered(path, *markers):
        code = (root / path).read_text()
        for marker in markers:
            _, found, code = code.partition(marker)
            require(found, f"Missing ordered transport operation in {path}: {marker}")

    ordered("chrome/android/chrome_public_apk_tmpl.gni",
            "pacific_vr_only = false", "pacific_vr_only=$pacific_vr_only")
    ordered("chrome/android/java/AndroidManifest.xml",
            'if enable_openxr == "true"', "if pacific_vr_only",
            'android:value="vr_only"', "org.chromium.components.webxr.XrHostActivity")
    ordered("components/webxr/android/openxr_device_provider.cc",
            "SDK_VERSION_NOUGAT", "SDK_VERSION_OREO", '"openxr-surface-texture"',
            "EnsureInitialized()", "CreateContextProvider(", "surface_handle, attributes")
    ordered("components/webxr/android/openxr_platform_helper_android.cc",
            "if (surface_transport_)", "MailboxToSurfaceBridgeFactoryImpl().Create()")
    ordered("components/webxr/mailbox_to_surface_bridge_impl.cc",
            "gl->WaitSyncTokenCHROMIUM", "gl->CreateAndTexStorage2DSharedImageCHROMIUM",
            "UseBoundContext(", "InitializeRenderer()", "AddSurfaceForNativeWidget",
            "ConsumeTexture(gl_, mailbox)", "DrawQuad(sourceTexture", "gl_->SwapBuffers")
    ordered("device/vr/openxr/openxr_render_loop.cc",
            "PrepareSurface(", "GetSurfaceHandle()", "OnContextProviderLost()",
            "ExitPresent(", "BindToCurrentSequence();", "UseBoundContext(",
            "openxr_->OnContextProviderCreated(")
    ordered("device/vr/windows/compositor_base.cc", "void XRCompositorCommon::ExitPresent(",
            "FailSurfaceFrame();", "submit_client_.reset();")
    ordered("device/vr/openxr/openxr_api_wrapper.cc",
            "ReleaseActiveSwapchainImage(", "if (discard)", "layerCount = 0",
            "xrEndFrame(session_")
    ordered("device/vr/android/xr_renderer.cc", "samplerExternalOES",
            "glBindTexture(GL_TEXTURE_EXTERNAL_OES", "glUniformMatrix4fv", "glDrawElements")
    ordered("third_party/blink/renderer/platform/graphics/gpu/xr_frame_transport.cc",
            "EnsureSyncTokenVerified()", "previous_image_ =", "GetMailboxHolder()", "->SubmitFrame(")
    if not compile_tests:
        return
    source = root / "transport.cc"
    template = (HERE / "test/transport.cc").read_text()
    source.write_text(template.replace("// METHODS FROM CHROMIUM", "\n\n".join(bodies)))
    flags = ["-std=c++17", "-Wall", "-Wextra", "-Werror", "-Wno-unused-parameter",
             "-fno-exceptions", "-fno-rtti", "-O2"]
    ndk = Path(os.environ["ANDROID_NDK_HOME"]) / "toolchains/llvm/prebuilt"
    clang, = ndk.glob("*/bin/aarch64-linux-android25-clang++")
    subprocess.run([clang, *flags, "-mcpu=kryo", "-c", source, "-o", root / "transport.o"],
                   check=True)
    subprocess.run([os.environ.get("CXX", "c++"), *flags, source, "-o", root / "transport"],
                   check=True)
    subprocess.run([root / "transport"], check=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    mode = parser.add_mutually_exclusive_group(required=True)
    mode.add_argument("--fetch", action="store_true", help="download the pinned subset from Gitiles or GitHub")
    mode.add_argument("--src", type=Path, help="use a pristine Chromium src directory offline")
    parser.add_argument("--compile", action="store_true", help="check original and patched objects with NDK and JDK")
    parser.add_argument("--export-host", type=Path,
                        help="export only the patched Activity and keep annotation to a new directory")
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as tmp:
        root = Path(tmp)
        prepare(root, args.src)
        audit(root)
        if args.compile:
            compile_check(root, False)
        for patch in ("startup.patch", "surface.patch", "transport.patch"):
            subprocess.run(["patch", "-f", "-F0", "-p1", "-i", HERE / patch],
                           cwd=root, check=True)
        if args.compile:
            compile_check(root, True)
            test_surface(root)
        test_transport(root, args.compile)
        if args.export_host:
            args.export_host.mkdir(parents=True, exist_ok=False)
            for name in (JAVA + "XrHostActivity.java", ANNOTATION):
                out = args.export_host / name
                out.parent.mkdir(parents=True, exist_ok=True)
                out.write_bytes((root / name).read_bytes())
            print("Exported Java host fixture to", args.export_host)
        print("All three patches apply. Full browser presentation still needs an M119 device build.")


if __name__ == "__main__":
    main()
