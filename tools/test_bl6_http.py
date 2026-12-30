#!/usr/bin/env python3
"""Bootloader 6 ROM list, live.bin and downloads against a local HTTP server."""
import json, os, shlex, subprocess, sys, tempfile, threading, time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
data = lambda n: bytes((i * 7 + (i >> 8)) & 255 for i in range(n))
FIRST = data(200000)


def roms():
    def rom(i, rid, name, **k):
        return dict(dict(id=i, room_rom_id=rid, build=i, title=rid, description='x "y" {[,:]} \\', file_name=name,
                         file_size=70000, published=True, channel="experimental", category="games", rom_crc="0"), **k)
    out = [rom(1, "FIRST", "first.uze", build=7, title='A "quoted" title that is longer than a console keeps',
               file_size=len(FIRST), channel="official", rom_crc="EE16BA5D"),
           rom(2, "SECOND", "FIRST.UZE"), rom(3, "THIRD", "a much too long name.uze", category="emulators"),
           rom(4, "HIDDEN", "HIDDEN.UZE", published=False)]
    out += [rom(i, f"FILL{i}", f"FILL{i}.UZE") for i in range(5, 60)]
    return out + [rom(60, "LATEOFF", "LATEOFF.UZE", channel="official")]


class Handler(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"
    mode, cuts, ranges = "", 0, []

    def log_message(self, *a): pass

    def reply(self, body, status=200, total=None, cut=None):
        self.send_response(status)
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        body = body if cut is None else body[:cut]
        for i in range(0, len(body), 4096):
            self.wfile.write(body[i:i + 4096])
            if len(body) < 100000: time.sleep(.003)
        if cut is not None: self.wfile.flush(); self.connection.close()

    def do_GET(self):
        cls, p, rng = Handler, self.path, self.headers.get("Range")
        try:
            if p == "/api/roms" and cls.mode != "legacy":
                self.reply(json.dumps({"format": "X", "nested": {"id": 9}, "roms": roms()}).encode())
            elif p == "/base/live.bin": self.reply(b"RULIV1\0\0\1\0\1\0" + b"DOOM".ljust(28, b"\0"))
            elif p == "/api/roms/1/download":
                start = int(rng[6:-1]) if rng else 0
                cls.ranges.append(start)
                cut = 60000 if cls.mode == "cut" and cls.cuts < 2 else None
                cls.cuts += cut is not None
                if cls.mode == "norange" or not start: self.reply(FIRST, 200, cut=cut)
                else: self.reply(FIRST[start:], 206, cut=cut)
            elif p == "/base/catalog.rum" and cls.mode == "legacy":
                self.reply(b"RUCAT3\0\0\1\0" + b"OLDROM".ljust(64, b"\0"))
            elif p == "/base/OLD.UZE": self.reply(data(3000)[int(rng[6:-1]) if rng else 0:], 206 if rng else 200)
            else: self.reply(b"", 404)
        except (BrokenPipeError, ConnectionResetError, ValueError, OSError):
            self.close_connection = True


with tempfile.TemporaryDirectory(prefix="cuex-bl6-http-") as tmp:
    exe = str(Path(tmp) / "t")
    flags = shlex.split(subprocess.check_output(["sdl2-config", "--cflags", "--libs"], text=True))
    subprocess.run(["gcc", "-std=gnu99", "-O1", "-Wall", *os.environ.get("BL6_HTTP_CFLAGS", "").split(), "-Wno-unused-function", "-I" + str(ROOT / "third_party/uzenet/include"),
                    str(ROOT / "tests/uzenet/bl6_http_regression.c"), "-o", exe, *flags, "-lcurl"], check=True)
    srv = ThreadingHTTPServer(("127.0.0.1", 0), Handler)
    threading.Thread(target=srv.serve_forever, daemon=True).start()
    env = dict(os.environ, CUZEBOX_BL6_UPDATER_URL=f"http://127.0.0.1:{srv.server_port}/base/", no_proxy="*")
    for mode in ("urls", "down", "range", "norange", "cut", "legacy"):
        Handler.mode, Handler.cuts, Handler.ranges = mode, 0, []
        subprocess.run([exe, mode], env=env, check=True, timeout=60)
        if mode == "range": assert Handler.ranges == [0, 150000], Handler.ranges  # one stream each, not one per block
        if mode == "cut": assert Handler.cuts == 2 and Handler.ranges[1] > 0, Handler.ranges
        print("PASS:", mode)
    srv.shutdown()
