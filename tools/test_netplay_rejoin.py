#!/usr/bin/env python3
"""A dropped connection during a lobby match, end to end, with two headless
emulators and a lobby server (uzenet-relay from github.com/weber21w/uzenet-main)
on loopback.

The guest reaches the lobby server through a small UDP proxy in this test, and
both play through the server (direct punching is off, so all traffic passes
the proxy). After a few seconds of play the proxy stops forwarding for
--drop seconds, then forwards again from a new port, as when a player's
connection drops and comes back on another network. Then:

  - both emulators say they are waiting for the other player;
  - the match goes on after the drop, both sides past the frame it stopped at,
    without the game differing between them;
  - the lobby server saw the guest come back from its new address;
  - a second drop longer than the wait ends the match on both sides.

    python3 tools/test_netplay_rejoin.py --emulator ./cuzebox --rom GAME.uze \\
        --relay ../uzenet-main/uzenet-relay/uzenet-relay
"""
import argparse
import os
import random
import select
import shutil
import socket
import subprocess
import sys
import tempfile
import threading
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from test_match_replay import Emu  # noqa: E402


class DropProxy(threading.Thread):
    """Forwards UDP between one client and the lobby server. drop() stops
    forwarding; resume() forwards again from a new port."""

    def __init__(self, listen_port, server_port):
        super().__init__(daemon=True)
        self.front = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        self.front.bind(("127.0.0.1", listen_port))
        self.server = ("127.0.0.1", server_port)
        self.back = self._new_back()
        self.retired = []
        self.client = None
        self.dropping = False
        self.running = True
        self.lock = threading.Lock()

    @staticmethod
    def _new_back():
        s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        s.bind(("127.0.0.1", 0))
        return s

    def drop(self):
        self.dropping = True

    def resume(self, new_port=True):
        with self.lock:
            if new_port:
                # The old socket is left open (the loop may still hold it) but
                # no longer read: the server's packets to it go nowhere.
                self.retired.append(self.back)
                self.back = self._new_back()
            self.dropping = False

    def run(self):
        while self.running:
            with self.lock:
                back = self.back
            try:
                ready, _, _ = select.select([self.front, back], [], [], 0.1)
            except (OSError, ValueError):
                continue
            for s in ready:
                try:
                    data, addr = s.recvfrom(2048)
                except OSError:
                    continue
                if self.dropping:
                    continue
                with self.lock:
                    back = self.back
                if s is self.front:
                    self.client = addr
                    back.sendto(data, self.server)
                elif s is back and self.client:
                    self.front.sendto(data, self.client)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--emulator", required=True)
    ap.add_argument("--rom", required=True)
    ap.add_argument("--relay", required=True, help="uzenet-relay binary")
    ap.add_argument("--drop", type=float, default=12.0, help="seconds the first drop lasts (under 30)")
    ap.add_argument("--port", type=int, default=43841, help="lobby port; the proxy is the next, API ports 47041..47042")
    ap.add_argument("--keep", action="store_true", help="keep the work folder")
    args = ap.parse_args()
    emulator, rom = os.path.abspath(args.emulator), os.path.abspath(args.rom)
    work = tempfile.mkdtemp(prefix="cuex-rejoin-")
    procs = []
    proxy = None
    ok = True

    def check(cond, what):
        nonlocal ok
        print(("PASS " if cond else "FAIL ") + what, flush=True)
        ok = ok and bool(cond)

    rnd = random.Random(7)
    pads = [0x001, 0x002, 0x008, 0x010, 0x020, 0x040, 0x080, 0x100, 0x200, 0x0C0, 0x050, 0x0A0]

    def play(a, b, seconds, watch=None):
        t0 = time.monotonic()
        while time.monotonic() - t0 < seconds:
            a.cmd("SET_INPUT 0 %d %d" % (rnd.choice(pads), rnd.randint(3, 25)))
            b.cmd("SET_INPUT 1 %d %d" % (rnd.choice(pads), rnd.randint(3, 25)))
            if watch:
                watch()
            time.sleep(rnd.uniform(0.1, 0.4))

    def frame(e):
        return e.cmd("NETPLAY_STATUS").get("runtime", {}).get("frame", 0)

    try:
        procs.append(subprocess.Popen([args.relay, "--bind", "127.0.0.1", "--port", str(args.port), "--state-dir", work],
                                      stdout=open(os.path.join(work, "relay.log"), "w"), stderr=subprocess.STDOUT))
        proxy = DropProxy(args.port + 1, args.port)
        proxy.start()
        time.sleep(0.5)
        os.environ["CZ_NETPLAY_NO_DIRECT"] = "1"     # everything through the server (and the proxy)
        a = Emu(emulator, rom, os.path.join(work, "host"), 47041)
        procs.append(a.proc)
        b = Emu(emulator, rom, os.path.join(work, "guest"), 47042)
        procs.append(b.proc)
        a.cmd("NETPLAY_LOBBY SERVER 127.0.0.1:%d" % args.port)
        b.cmd("NETPLAY_LOBBY SERVER 127.0.0.1:%d" % (args.port + 1))
        a.cmd("NETPLAY_LOBBY NAME HOSTA")
        b.cmd("NETPLAY_LOBBY NAME GUESTB")
        a.cmd("NETPLAY_LOBBY HOST PUBLIC")
        code = ""
        for _ in range(50):
            code = a.cmd("NETPLAY_STATUS").get("room_code", "")
            if code:
                break
            time.sleep(0.2)
        b.cmd("NETPLAY_LOBBY JOIN " + code)
        t0 = time.time()
        sa = sb = {}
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
        check(not sa.get("direct_established") and not sb.get("direct_established"), "played through the lobby server")
        if not ok:
            return 1
        play(a, b, 8)

        # The guest's connection drops, then comes back from a new port.
        before = max(frame(a), frame(b))
        proxy.drop()
        quiet = {"a": 0, "b": 0}
        stalled = []

        def watch_quiet():
            qa, qb = a.cmd("NETPLAY_STATUS"), b.cmd("NETPLAY_STATUS")
            quiet["a"] = max(quiet["a"], qa.get("peer_quiet_ms", 0))
            quiet["b"] = max(quiet["b"], qb.get("peer_quiet_ms", 0))
            stalled.append(qa.get("session_started") and qb.get("session_started"))

        play(a, b, args.drop, watch_quiet)
        check(quiet["a"] >= 5000 and quiet["b"] >= 5000,
              "both waited for the other past the old 5 s limit (%d ms, %d ms)" % (quiet["a"], quiet["b"]))
        check(all(stalled), "the match stayed open during the %.0f s drop" % args.drop)
        stuck = max(frame(a), frame(b))
        proxy.resume(new_port=True)
        play(a, b, 10)
        sa, sb = a.cmd("NETPLAY_STATUS"), b.cmd("NETPLAY_STATUS")
        fa, fb = sa.get("runtime", {}).get("frame", 0), sb.get("runtime", {}).get("frame", 0)
        check(sa.get("session_started") and sb.get("session_started"), "the match goes on after the drop")
        check(fa > stuck + 300 and fb > stuck + 300,
              "both played on: frames %d, %d (%d before the drop, %d when it ended)" % (fa, fb, before, stuck))
        check(sa.get("peer_quiet_ms", 1) == 0 and sb.get("peer_quiet_ms", 1) == 0, "neither is waiting any more")
        relay_log = open(os.path.join(work, "relay.log"), errors="replace").read()
        check("moved to" in relay_log, "the lobby server saw the guest come back from a new address")
        for e, who in ((a, "host"), (b, "guest")):
            log = open(os.path.join(e.dir, "emu.log"), errors="replace").read()
            check("differs" not in log and "OUT OF SYNC" not in log, "the %s's game did not differ" % who)

        # A drop longer than the wait ends the match.
        # Timed by the emulators' own peer_quiet_ms: the wall clock may step.
        proxy.drop()
        t1 = time.monotonic()
        ended = False
        longest = 0
        while time.monotonic() - t1 < 45:
            sa, sb = a.cmd("NETPLAY_STATUS"), b.cmd("NETPLAY_STATUS")
            if not sa.get("session_started") and not sb.get("session_started"):
                ended = True
                break
            longest = max(longest, min(sa.get("peer_quiet_ms", 0), sb.get("peer_quiet_ms", 0)))
            time.sleep(0.5)
        check(ended and longest >= 28000, "a longer drop ends the match on both sides, after waiting %.1f s" % (longest / 1000.0))
    finally:
        if proxy:
            proxy.running = False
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
    print("rejoin test: " + ("PASS" if ok else "FAIL"))
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
