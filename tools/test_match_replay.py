#!/usr/bin/env python3
"""Match replays end to end, with two headless emulators.

A hosts a match on a lobby server on loopback (uzenet-relay from
github.com/weber21w/uzenet-main), B joins, and both play it with scripted pads
(SET_INPUT) for --seconds. Then:

  - each saved one replay in replays/, and the two hold the same inputs and
    the host's fingerprints (read here independently of match_replay.c);
  - A watches its replay, B its own and A's: each plays to the end without
    differing from the host's fingerprints;
  - A watches A's replay with every button released: it must report
    "REPLAY DIFFERS FROM THE MATCH".

    python3 tools/test_match_replay.py --emulator ./cuzebox --rom GAME.uze \\
        --relay ../uzenet-main/uzenet-relay/uzenet-relay

Use a game for two players that reacts to its pads (and whose demo does not
ignore them), such as a fighting game.
"""
import argparse
import glob
import json
import os
import random
import shutil
import socket
import struct
import subprocess
import sys
import tempfile
import time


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


def parse_replay(path):
    """Frames (button tuples), fingerprints and counts, per match-replay-format.md."""
    d = open(path, "rb").read()
    assert d[:8] == b"CUEXMRP\0", "magic"
    version, hsize = struct.unpack_from("<II", d, 8)
    assert (version, hsize) == (1, 4544), (version, hsize)
    players = struct.unpack_from("<I", d, 120)[0]
    names = [d[136 + i * 16:152 + i * 16].split(b"\0")[0].decode() for i in range(8)]
    pos, prev, frames, hashes, events, repairs, end = hsize, [0] * players, [], {}, 0, 0, None
    results = []
    while pos < len(d):
        kind = d[pos]
        if kind == 0x01:
            mask = d[pos + 1]
            pos += 2
            for i in range(players):
                if mask >> i & 1:
                    prev[i] = struct.unpack_from("<I", d, pos)[0]
                    pos += 4
            frames.append(tuple(prev))
        elif kind == 0x02:
            frames.extend([tuple(prev)] * (d[pos + 1] | d[pos + 2] << 8))
            pos += 3
        elif kind == 0x03:
            pos += 5 + d[pos + 4]
            events += 1
        elif kind == 0x04:
            frame, value = struct.unpack_from("<II", d, pos + 1)
            hashes[frame] = value
            pos += 9
        elif kind == 0x05:
            pos += 9 + struct.unpack_from("<I", d, pos + 5)[0]
            repairs += 1
        elif kind == 0x06:
            results.append((struct.unpack_from("<I", d, pos + 1)[0], d[pos + 5]))
            pos += 6
        elif kind == 0xFE:
            end = struct.unpack_from("<I", d, pos + 1)[0]
            pos += 5
        else:
            raise ValueError("unknown record %#x at %d" % (kind, pos))
    assert end == len(frames), ("end record", end, len(frames))
    return {"players": players, "names": names, "frames": frames, "hashes": hashes, "events": events, "repairs": repairs,
            "results": results}


def released(path, out):
    """The replay with every button released."""
    d = bytearray(open(path, "rb").read())
    players = struct.unpack_from("<I", d, 120)[0]
    pos = struct.unpack_from("<I", d, 12)[0]
    while pos < len(d):
        kind = d[pos]
        if kind == 0x01:
            mask = d[pos + 1]
            pos += 2
            for i in range(players):
                if mask >> i & 1:
                    struct.pack_into("<I", d, pos, 0)
                    pos += 4
        elif kind == 0x02:
            pos += 3
        elif kind == 0x03:
            pos += 5 + d[pos + 4]
        elif kind == 0x04:
            pos += 9
        elif kind == 0x05:
            pos += 9 + struct.unpack_from("<I", d, pos + 5)[0]
        elif kind == 0x06:
            pos += 6
        else:
            pos += 5
    open(out, "wb").write(d)


def watch(emu, path, limit, stop_on_differ=False):
    reply = emu.cmd("MATCH_REPLAY PLAY " + os.path.abspath(path))
    if not reply.get("ok"):
        return reply
    t0 = time.time()
    status = {}
    while time.time() - t0 < limit:
        status = emu.cmd("MATCH_REPLAY STATUS")
        if not status.get("playing") or (stop_on_differ and "DIFFERS" in status.get("status", "")):
            break
        time.sleep(0.3)
    emu.cmd("MATCH_REPLAY STOP")
    return status


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--emulator", required=True)
    ap.add_argument("--rom", required=True)
    ap.add_argument("--relay", required=True, help="uzenet-relay binary")
    ap.add_argument("--seconds", type=float, default=30.0, help="how long the match is played")
    ap.add_argument("--port", type=int, default=43830, help="lobby port; API ports follow 47021, 47022")
    ap.add_argument("--keep", action="store_true", help="keep the work folder")
    args = ap.parse_args()
    emulator, rom = os.path.abspath(args.emulator), os.path.abspath(args.rom)
    work = tempfile.mkdtemp(prefix="cuex-replay-")
    procs = []
    ok = True

    def check(cond, what):
        nonlocal ok
        print(("PASS " if cond else "FAIL ") + what, flush=True)
        ok = ok and bool(cond)

    try:
        procs.append(subprocess.Popen([args.relay, "--bind", "127.0.0.1", "--port", str(args.port), "--state-dir", work],
                                      stdout=open(os.path.join(work, "relay.log"), "w"), stderr=subprocess.STDOUT))
        time.sleep(0.5)
        a = Emu(emulator, rom, os.path.join(work, "host"), 47021)
        procs.append(a.proc)
        b = Emu(emulator, rom, os.path.join(work, "guest"), 47022)
        procs.append(b.proc)
        for emu, name in ((a, "HOSTA"), (b, "GUESTB")):
            emu.cmd("NETPLAY_LOBBY SERVER 127.0.0.1:%d" % args.port)
            emu.cmd("NETPLAY_LOBBY NAME " + name)
        a.cmd("NETPLAY_LOBBY HOST PRIVATE")
        code = ""
        for _ in range(50):
            code = a.cmd("NETPLAY_STATUS").get("room_code", "")
            if code:
                break
            time.sleep(0.2)
        b.cmd("NETPLAY_LOBBY JOIN " + code)
        t0 = time.time()
        while time.time() - t0 < 30:
            sa, sb = a.cmd("NETPLAY_STATUS"), b.cmd("NETPLAY_STATUS")
            if sa.get("session_started") and sb.get("session_started"):
                break
            if sa.get("connected"):
                a.cmd("NETPLAY_LOBBY READY 1")
                b.cmd("NETPLAY_LOBBY READY 1")
                a.cmd("NETPLAY_LOBBY START")
            time.sleep(0.3)
        check(sa.get("session_started") and sb.get("session_started"), "match started in room " + code)
        if not ok:
            return 1
        rnd = random.Random(7)
        pads = [0x001, 0x002, 0x008, 0x010, 0x020, 0x040, 0x080, 0x100, 0x200, 0x0C0, 0x050, 0x0A0]
        t0 = time.time()
        while time.time() - t0 < args.seconds:
            a.cmd("SET_INPUT 0 %d %d" % (rnd.choice(pads), rnd.randint(3, 25)))
            b.cmd("SET_INPUT 1 %d %d" % (rnd.choice(pads), rnd.randint(3, 25)))
            time.sleep(rnd.uniform(0.1, 0.4))
        b.cmd("NETPLAY_LOBBY LEAVE")
        a.cmd("NETPLAY_LOBBY LEAVE")
        time.sleep(2)
        files = {}
        for emu in (a, b):
            found = glob.glob(os.path.join(emu.dir, "replays", "*.cmr"))
            check(len(found) == 1, "%s saved one replay %s" % (os.path.basename(emu.dir), [os.path.basename(f) for f in found]))
            if found:
                files[emu] = found[0]
        if len(files) != 2:
            return 1
        ra, rb = parse_replay(files[a]), parse_replay(files[b])
        common = min(len(ra["frames"]), len(rb["frames"]))
        held = sum(1 for f in ra["frames"] if any(f))
        print("host's replay: %d frames, %d with buttons held, %d fingerprints, names %s; guest's: %d frames, %d fingerprints, %d repairs" %
              (len(ra["frames"]), held, len(ra["hashes"]), ra["names"][:2], len(rb["frames"]), len(rb["hashes"]), rb["repairs"]))
        check(ra["frames"][:common] == rb["frames"][:common] and common > args.seconds * 50, "both replays hold the same inputs")
        shared = set(ra["hashes"]) & set(rb["hashes"])
        check(len(shared) >= args.seconds * 0.8 and all(ra["hashes"][f] == rb["hashes"][f] for f in shared), "both hold the host's fingerprints")
        check(held > common // 4, "the pads were pressed")
        check(ra["names"][:2] == ["HOSTA", "GUESTB"], "player names")
        limit = args.seconds * 3 + 60
        for emu, path, what in ((a, files[a], "host watches its replay"), (b, files[b], "guest watches its replay"),
                                (b, files[a], "guest watches the host's replay")):
            st = watch(emu, path, limit)
            check("FINISHED" in st.get("status", "") and "DIFFERS" not in st.get("status", ""), "%s: %s" % (what, st.get("status")))
        bad = os.path.join(work, "released.cmr")
        released(files[a], bad)
        st = watch(a, bad, limit, stop_on_differ=True)
        check("DIFFERS" in st.get("status", ""), "with the buttons released it differs: %s" % st.get("status"))
    finally:
        for p in procs:
            p.terminate()
        for p in procs:
            try:
                p.wait(timeout=10)
            except subprocess.TimeoutExpired:
                p.kill()
        if args.keep:
            print("work folder", work)
        else:
            shutil.rmtree(work, ignore_errors=True)
    print("match replay test: " + ("PASS" if ok else "FAIL"))
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
