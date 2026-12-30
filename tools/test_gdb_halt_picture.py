#!/usr/bin/env python3
"""A debugger halt in the middle of a frame must not damage the picture.

Usage: python3 tools/test_gdb_halt_picture.py ./cuzebox
Runs test/roms/Basic.hex, takes a screenshot, halts and resumes many times
through the GDB stub, and expects the same picture afterwards.
"""
import socket
import subprocess
import sys
import tempfile
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path[:0] = [str(ROOT / "tools"), str(ROOT / "test/gdb")]
from cuzebox_api import CUzeboxEXApi          # noqa: E402
from rsp_client import RSPClient              # noqa: E402
from test_screenshot_png import decode        # noqa: E402


def port():
    with socket.socket() as s:
        s.bind(("127.0.0.1", 0))
        return s.getsockname()[1]


emu = str(Path(sys.argv[1]).resolve())
api_port, gdb_port = port(), port()
with tempfile.TemporaryDirectory(prefix="cuex-gdb-halt-") as tmp, open(Path(tmp) / "log", "w") as log:
    (Path(tmp) / "config.cfg").write_text("ApiServer=0\nScreenshotBypassFilters=1\nScreenshotIncludeGui=0\n")
    proc = subprocess.Popen([emu, "--headless", "--api-port", str(api_port), f"--gdb={gdb_port}",
                             str(ROOT / "test/roms/Basic.hex")], cwd=tmp, stdout=log, stderr=subprocess.STDOUT)
    try:
        api = CUzeboxEXApi(port=api_port)
        api.wait_ready(30)

        def shot(name):
            path = Path(tmp) / name
            result = api.command("SCREENSHOT " + path.as_posix())
            assert result.get("ok"), result
            return decode(path)

        def frame(): return api.command("GET_STATE")["frame"]

        def settle(n):
            end, limit = frame() + n, time.monotonic() + 40
            while frame() < end:
                assert time.monotonic() < limit, "emulation is not running"
                time.sleep(.02)

        assert api.command("SCREENSHOT_SETTINGS PRESET WIDTH256").get("ok")
        settle(90)
        # The ROM blinks a cursor: learn its pictures first
        seen = {}
        for i in range(24):
            picture = shot(f"before{i}.png")
            assert any(picture[1]), "the ROM drew nothing"
            seen[repr(picture[0]) + str(hash(bytes(picture[1])))] = picture
            settle(3)
        if "-v" in sys.argv:
            first, *rest = seen.values()
            for other in rest:
                d = [k // 3 for k in range(len(first[1])) if first[1][k] != other[1][k]]
                w = first[0][0]
                print("differs: rows", min(d) // w, max(d) // w, "columns", min(k % w for k in d), max(k % w for k in d))
        assert len(seen) <= 2, f"{len(seen)} different pictures without a halt"
        gdb = RSPClient("127.0.0.1", gdb_port)
        gdb.interrupt()                       # attaching may have halted it already
        gdb.read_packet(timeout=2)
        gdb.send("c")
        stops = 0
        for i in range(25):
            gdb.interrupt()
            assert gdb.read_packet(timeout=10)[:1] in ("T", "S", b"T", b"S")
            stops += 1
            time.sleep(.003 * (i % 7))
            gdb.send("c")
            time.sleep(.03)
        for i in range(10):
            settle(3)
            picture = shot(f"after{i}.png")
            assert repr(picture[0]) + str(hash(bytes(picture[1]))) in seen, "the picture changed after halts"
        gdb.close()
        assert proc.poll() is None
        print(f"PASS: picture unchanged by {stops} debugger halts")
    finally:
        proc.terminate()
        try: proc.wait(10)
        except subprocess.TimeoutExpired: proc.kill()
