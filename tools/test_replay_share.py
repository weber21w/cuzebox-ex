#!/usr/bin/env python3
"""MATCH_REPLAY SHARE against a stand-in for the lobby's site on loopback.

A small HTTP server plays uzenet.us's POST /api/replays (see uzenet-api in
github.com/weber21w/uzenet-main); a headless emulator shares a replay to it
(NETPLAY_LOBBY LIBRARY points it there). Checks:

  - the replay arrives unchanged, as application/octet-stream, and SHARED
    gives the site's link;
  - a refusal (429) gives the site's reason;
  - an unreachable site fails, and so does a file that is not a replay.

    python3 tools/test_replay_share.py --emulator ./cuzebox --rom GAME.uze
"""
import argparse
import http.server
import json
import os
import shutil
import socket
import struct
import subprocess
import sys
import tempfile
import threading
import time

HEADER = 4544


def fake_replay(path):
    h = bytearray(HEADER)
    h[0:8] = b"CUEXMRP\0"
    struct.pack_into("<II", h, 8, 1, HEADER)
    h[16:24] = b"sharetst"
    struct.pack_into("<II", h, 48, 0x12345678, 65536)
    h[56:64] = b"GAME.UZE"
    struct.pack_into("<III", h, 120, 2, 3, 1765000000)
    h[136:141] = b"HOSTA"
    h[152:158] = b"GUESTB"
    data = bytes(h) + bytes([0x01, 0x03]) + bytes(8) + bytes([0x02, 0xFF, 0x00]) + bytes(range(256)) * 8 + b"\xfe\x00\x01\x00\x00"
    open(path, "wb").write(data)
    return data


class Site(http.server.ThreadingHTTPServer):
    daemon_threads = True

    def __init__(self):
        super().__init__(("127.0.0.1", 0), Handler)
        self.got = []
        self.refuse = False


class Handler(http.server.BaseHTTPRequestHandler):
    def log_message(self, *args):
        pass

    def do_POST(self):
        body = self.rfile.read(int(self.headers.get("Content-Length", "0")))
        self.server.got.append((self.path, self.headers.get("Content-Type"), body))
        if self.server.refuse:
            code, reply = 429, {"error": "Too many replays shared; try again in an hour."}
        elif self.path != "/api/replays" or self.headers.get("Content-Type") != "application/octet-stream":
            code, reply = 400, {"error": "Send the replay file as application/octet-stream."}
        else:
            code, reply = 201, {"id": "k7m2p9xq4t", "url": "/emu_lobby/?replay=k7m2p9xq4t"}
        data = json.dumps(reply).encode()
        self.send_response(code)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(data)))
        self.end_headers()
        self.wfile.write(data)


class Emu:
    def __init__(self, exe, rom, workdir, port):
        self.dir = workdir
        os.makedirs(self.dir)
        self.proc = subprocess.Popen([exe, "--headless", "--api-port", str(port), "--config", os.path.join(self.dir, "config.cfg"), rom],
                                     cwd=self.dir, stdout=open(os.path.join(self.dir, "emu.log"), "w"), stderr=subprocess.STDOUT)
        for _ in range(150):
            try:
                self.sock = socket.create_connection(("127.0.0.1", port), timeout=30)
                break
            except OSError:
                time.sleep(0.2)
        else:
            raise RuntimeError("emulator API did not start")
        self.rx = b""
        self.read()

    def read(self):
        while b"\n" not in self.rx:
            chunk = self.sock.recv(65536)
            if not chunk:
                raise RuntimeError("emulator closed the API connection")
            self.rx += chunk
        line, self.rx = self.rx.split(b"\n", 1)
        return json.loads(line)

    def cmd(self, text):
        self.sock.sendall(text.encode() + b"\n")
        while True:
            reply = self.read()
            if "event" not in reply:
                return reply

    def share(self, path, limit=30):
        start = self.cmd("MATCH_REPLAY SHARE " + path)
        if not start.get("ok"):
            return start
        t0 = time.time()
        st = {}
        while time.time() - t0 < limit:
            st = self.cmd("MATCH_REPLAY SHARED")
            if st.get("state") != "busy":
                break
            time.sleep(0.2)
        return st


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--emulator", required=True)
    ap.add_argument("--rom", required=True)
    ap.add_argument("--api-port", type=int, default=47031)
    ap.add_argument("--keep", action="store_true", help="keep the work folder")
    args = ap.parse_args()
    work = tempfile.mkdtemp(prefix="cuex-share-")
    site = Site()
    threading.Thread(target=site.serve_forever, daemon=True).start()
    base = "http://127.0.0.1:%d" % site.server_address[1]
    emu = None
    ok = True

    def check(cond, what):
        nonlocal ok
        print(("PASS " if cond else "FAIL ") + what, flush=True)
        ok = ok and bool(cond)

    try:
        replay = os.path.join(work, "match one.cmr")      # a space, for the curl command builds
        data = fake_replay(replay)
        emu = Emu(os.path.abspath(args.emulator), os.path.abspath(args.rom), os.path.join(work, "emu"), args.api_port)
        check(emu.cmd("NETPLAY_LOBBY LIBRARY " + base).get("ok"), "library set to " + base)

        st = emu.share(replay)
        check(st.get("state") == "done" and st.get("url") == base + "/emu_lobby/?replay=k7m2p9xq4t", "shared: %s" % st)
        got = site.got[-1] if site.got else (None, None, b"")
        check(got[0] == "/api/replays" and got[1] == "application/octet-stream" and got[2] == data,
              "the site got the replay unchanged (%d of %d bytes, %s)" % (len(got[2]), len(data), got[1]))

        site.refuse = True
        st = emu.share(replay)
        check(st.get("state") == "failed" and "TRY AGAIN IN AN HOUR" in st.get("status", "").upper(), "refused: %s" % st.get("status"))
        site.refuse = False

        other = os.path.join(work, "notes.cmr")
        open(other, "wb").write(b"not a replay" * 400)
        st = emu.share(other)
        check(st.get("state") == "failed" and "NOT A MATCH REPLAY" in st.get("status", ""), "not a replay: %s" % st.get("status"))

        dead = socket.socket()
        dead.bind(("127.0.0.1", 0))
        dead_port = dead.getsockname()[1]
        dead.close()
        emu.cmd("NETPLAY_LOBBY LIBRARY http://127.0.0.1:%d" % dead_port)
        st = emu.share(replay)
        check(st.get("state") == "failed" and "COULD NOT REACH" in st.get("status", ""), "site down: %s" % st.get("status"))
        check(not emu.cmd("NETPLAY_LOBBY LIBRARY http://example.com").get("ok"), "a site in the clear is refused")
    finally:
        if emu is not None:
            emu.proc.terminate()
            try:
                emu.proc.wait(timeout=10)
            except subprocess.TimeoutExpired:
                emu.proc.kill()
        site.shutdown()
        if args.keep:
            print("work folder", work)
        else:
            shutil.rmtree(work, ignore_errors=True)
    print("replay share test: " + ("PASS" if ok else "FAIL"))
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
