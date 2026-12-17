"""Validate one full two-process host run from adb logcat -v threadtime."""
from pathlib import Path
import re
import sys


def verify(log, webgl=False):
    # Old logcat buffers may include other apps or earlier test runs.
    # Check the newest session and isolate the two contributing processes.
    start = log.rfind("Acquired Activity with goXrSurface()")
    if start < 0:
        raise ValueError("No XrHostActivity session")
    lines = re.findall(r"^\S+ +\S+ +(\d+) +\d+ +\w +(?:PacificXR|PacificTest)\s*: (.*)$",
                       log[log.rfind("\n", 0, start)+1:], re.MULTILINE)
    if not lines:
        raise ValueError("Expected threadtime logcat output")
    consumer = lines[0][0]
    kind = "WebGL producer" if webgl else "Producer"
    producer = [pid for pid, msg in lines if msg == f"{kind} pid={pid} size=2048x1024"]
    if len(producer) != 1 or producer[0] == consumer:
        raise ValueError("Missing independent producer")
    host = [msg for pid, msg in lines if pid == consumer]
    for msg in (f"Consumer pid={consumer}", "chain=0 packed=1 size=2048x1024 images=3",
                "session state=5", "OES UV scale=1.00,-1.00 offset=0.00,1.00",
                "eye=0 texture=2048x1024 rect=(0.0000 0.0000 0.5000 1.0000)",
                "eye=1 texture=2048x1024 rect=(0.5000 0.0000 0.5000 1.0000)",
                "SurfaceTexture frames latched=600", "Left VR after 600 stereo submissions",
                "Java host shutdown complete"):
        if msg not in host:
            raise ValueError("Missing " + msg)
    if webgl:
        messages = [msg for pid, msg in lines if pid == producer[0]]
        checks = [r"WebGL requests=600$", r"WebView hardware=true viewport=2048x1024$",
                  r"WebGL JS \d+ WebGL [12]\.0 "]
        checks.extend(rf"WebGL JS \d+ draw {i} canvas=2048x1024$" for i in (1, 300, 600))
        for pattern in checks:
            if not any(re.match(pattern, msg) for msg in messages):
                raise ValueError("Missing " + pattern)
    elif (producer[0], "Producer swaps=600") not in lines:
        raise ValueError("Missing 600 producer swaps")
    for sample in (1, 300, 600):
        prefix = f"Stereo sample {sample} "
        matches = [s for s in host if s.startswith(prefix)]
        if len(matches) != 1:
            raise ValueError(f"Missing or duplicate marker pair at {sample}")
        actual = re.findall(r"\d+", matches[0][len(prefix):])
        expected = (242, 51, 31, 20, 242, 97)
        if len(actual) != 6 or any(abs(int(v) - e) > 4 for v, e in zip(actual, expected)):
            raise ValueError("Unexpected stereo markers in " + matches[0])
    for pid, msg in lines:
        if pid in (consumer, producer[0]) and re.search("timeout|timed out|failed|mismatch", msg, re.I):
            raise ValueError(msg)


if __name__ == "__main__":
    webgl = sys.argv[1:2] == ["--webgl"]
    if len(sys.argv) != (3 if webgl else 2):
        sys.exit("Usage: python3 verify.py [--webgl] host.log")
    try:
        verify(Path(sys.argv[-1]).read_text(errors="replace"), webgl)
    except ValueError as error:
        sys.exit(str(error))
    action = "WebGL requests" if webgl else "EGL swaps"
    print(f"Separate producer, 600 {action}, latches and stereo submissions, 3 marker pairs verified.")
