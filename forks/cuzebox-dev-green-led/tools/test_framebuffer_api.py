#!/usr/bin/env python3
"""Regression checks for headless/game framebuffer API and web debugger wiring."""

from __future__ import annotations

import subprocess
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent


def main() -> int:
    main_c = (ROOT / "main.c").read_text()
    main_h = (ROOT / "mainui.h").read_text()
    gui = (ROOT / "guicore.c").read_text()
    api = (ROOT / "api_server.c").read_text()
    web = (ROOT / "web_server.c").read_text()
    bridge = (ROOT / "tools/cuzebox_web_debugger.py").read_text()
    dbg = (ROOT / "tools/web_debugger/debugger.html").read_text()
    css = (ROOT / "tools/web_debugger/common.css").read_text()

    assert "mainui_capture_framebuffer_bmp" in main_h
    assert "main_capture_bmp_region(8U, 20U, 624U, 225U" in main_c
    assert "deterministic 32-bit RGB layout" in gui and "guicore_build_palette();" in gui and "#ifdef HEADLESS" in gui
    assert all(cmd in api for cmd in ("FRAMEBUFFER_CAPTURE", "FRAMEBUFFER_READ", "FRAMEBUFFER_CLEAR"))
    assert '"framebuffer_width\\\":624' in api and '"headless\\\":%u' in api
    assert '"/api/framebuffer.bmp"' in web and '"/api/framebuffer-download"' in web
    assert '"/api/framebuffer.bmp"' in bridge and '"/api/framebuffer-download"' in bridge
    assert "Live Uzebox framebuffer" in dbg and "runFramesBatch" in dbg and "refreshFramebuffer" in dbg
    assert ".framebuffer-panel" in css

    # The generated C header is checked in; rebuilding it must be a no-op.
    assets = ROOT / "web_assets.h"
    before = assets.read_bytes()
    subprocess.run(["python3", str(ROOT / "tools/web_assets_to_c.py")], cwd=ROOT, check=True, stdout=subprocess.DEVNULL)
    assert assets.read_bytes() == before

    print("framebuffer API/web debugger regression: PASS")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
