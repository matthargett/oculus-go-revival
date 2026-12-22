#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-3-Clause
"""Check a pinned source patch in a temporary tree and run its lifecycle logic."""
from pathlib import Path
import hashlib
import os
import subprocess
import sys
import tempfile

HERE = Path(__file__).resolve().parent


def function(source, name):
    start = source.index(name)
    return source[start:source.index("\n}", start)+2] + "\n"


def test(source):
    with tempfile.TemporaryDirectory() as temp:
        target = Path(temp)
        for row in (HERE / "inputs.sha256").read_text().splitlines():
            digest, path = row.split()
            data = (source / path).read_bytes()
            if hashlib.sha256(data).hexdigest() != digest:
                raise ValueError("unrecognized Chromium file " + path)
            copy = target / path
            copy.parent.mkdir(parents=True, exist_ok=True)
            copy.write_bytes(data)

        subprocess.run(["git", "apply", "--whitespace=error",
                        str(HERE / "immersive-delivery.patch")], cwd=temp, check=True)
        modules = target / "third_party/blink/renderer/modules"
        player = (modules / "mediastream/web_media_player_ms.cc").read_text()
        session = (modules / "xr/xr_session.cc").read_text()
        drawing = (modules / "xr/xr_media_drawing_context.cc").read_text()
        # Guard the wiring as well as testing arithmetic in the host harness.
        for action in ("ForceEnd", "UpdateVisibilityState", "ApplyPendingRenderState"):
            assert "ReleaseInactiveMediaLayers();" in function(session, "void XRSession::" + action + "(")
        assert "session_->SetMediaLayerPlayer" in function(drawing, "void XRMediaDrawingContext::OnFrameStart(")
        assert "context && context == video_->GetExecutionContext()" in drawing
        assert "frame_closed_ = true" in function(player, "void WebMediaPlayerMS::SuspendForFrameClosed(")
        assert "frame_closed_ = false" in function(player, "void WebMediaPlayerMS::OnPageShown(")
        assert "hidden_without_picture_in_picture_ = !in_picture_in_picture" in player

        # Compile the patched functions rather than maintaining a second copy
        # of the decisions in Python. Lightweight test doubles omit Blink tasks.
        functions = function(player, "bool WebMediaPlayerMS::ShouldSuspendFrameDelivery()")
        functions += function(player, "void WebMediaPlayerMS::OnImmersiveMediaLayerChanged(")
        functions += function(session, "void XRSession::SetMediaLayerPlayer(")
        functions += function(session, "void XRSession::ReleaseInactiveMediaLayers(")
        (target / "logic.inc").write_text(functions)
        subprocess.run([os.environ.get("CXX", "c++"), "-std=c++20", "-Wall", "-Wextra",
                        "-Werror", "-I", temp, str(HERE / "lifecycle-test.cc"),
                        "-o", "check"], cwd=temp, check=True)
        subprocess.run(["./check"], cwd=temp, check=True)
        print("Seven source pins, patch application and host lifecycle checks passed.")


if __name__ == "__main__":
    if len(sys.argv) != 2:
        raise SystemExit("usage: python3 -B test.py /path/to/chromium/src")
    test(Path(sys.argv[1]))
