#!/usr/bin/env python3
"""Watching a lobby match live, end to end, with three headless emulators.

A hosts a public match on a lobby server on loopback (uzenet-relay from
github.com/weber21w/uzenet-main), B joins, and both play it with scripted pads
(SET_INPUT) for --seconds. C, a spectator, starts watching a few seconds in
(so it starts behind and must catch up). Then:

  - the lobby lists the match as one that can be watched;
  - both players hear that one spectator is watching, and the lobby list says
    so (only the host, with --old-relay);
  - C catches up and watches live, a little behind the players;
  - when the players leave, C plays to the end of what was played, without
    differing from the host's fingerprints, and its length matches the host's
    saved replay.

    python3 tools/test_spectate.py --emulator ./cuzebox --rom GAME.uze \\
        --relay ../uzenet-main/uzenet-relay/uzenet-relay
"""
import argparse
import glob
import os
import random
import re
import shutil
import subprocess
import sys
import tempfile
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from test_match_replay import Emu, parse_replay  # noqa: E402


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--emulator", required=True)
    ap.add_argument("--rom", required=True)
    ap.add_argument("--relay", required=True, help="uzenet-relay binary")
    ap.add_argument("--seconds", type=float, default=40.0, help="how long the match is played")
    ap.add_argument("--late", type=float, default=12.0, help="seconds into the match the spectator starts")
    ap.add_argument("--port", type=int, default=43831, help="lobby port; API ports follow 47031..47033")
    ap.add_argument("--keep", action="store_true", help="keep the work folder")
    ap.add_argument("--old-relay", action="store_true",
                    help="a relay from before watcher counts: only the host hears how many watch")
    args = ap.parse_args()
    emulator, rom = os.path.abspath(args.emulator), os.path.abspath(args.rom)
    work = tempfile.mkdtemp(prefix="cuex-spectate-")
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
        a = Emu(emulator, rom, os.path.join(work, "host"), 47031)
        procs.append(a.proc)
        b = Emu(emulator, rom, os.path.join(work, "guest"), 47032)
        procs.append(b.proc)
        c = Emu(emulator, rom, os.path.join(work, "spectator"), 47033)
        procs.append(c.proc)
        for emu, name in ((a, "HOSTA"), (b, "GUESTB"), (c, "WATCHER")):
            emu.cmd("NETPLAY_LOBBY SERVER 127.0.0.1:%d" % args.port)
            emu.cmd("NETPLAY_LOBBY NAME " + name)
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
        check(sa.get("session_started") and sb.get("session_started"), "match started in public room " + code)
        if not ok:
            return 1
        rnd = random.Random(11)
        pads = [0x001, 0x002, 0x008, 0x010, 0x020, 0x040, 0x080, 0x100, 0x200, 0x0C0, 0x050, 0x0A0]
        t0 = time.time()
        watching = False
        listed = None
        states = set()
        behind = []
        spectators = 0
        guest_spectators = 0
        while time.time() - t0 < args.seconds:
            a.cmd("SET_INPUT 0 %d %d" % (rnd.choice(pads), rnd.randint(3, 25)))
            b.cmd("SET_INPUT 1 %d %d" % (rnd.choice(pads), rnd.randint(3, 25)))
            if not watching and time.time() - t0 >= args.late:
                listed = c.cmd("NETPLAY_LOBBY LIST WATCH")
                reply = c.cmd("MATCH_REPLAY WATCH " + code)
                check(reply.get("ok"), "spectator starts watching %s: %s" % (code, reply))
                watching = True
            if watching:
                st = c.cmd("MATCH_REPLAY STATUS")
                states.add(st.get("spectate"))
                if st.get("spectate") == "watching":
                    np = a.cmd("NETPLAY_STATUS")
                    behind.append((np.get("runtime", {}).get("frame", 0), st.get("frame", 0)))
                spectators = max(spectators, a.cmd("MATCH_REPLAY STATUS").get("spectators", 0))
                guest_spectators = max(guest_spectators, b.cmd("MATCH_REPLAY STATUS").get("spectators", 0))
            time.sleep(rnd.uniform(0.1, 0.4))
        matches = (listed or {}).get("matches", [])
        check(any(m.get("code") == code and m.get("watchable") and m.get("in_progress") for m in matches),
              "the lobby lists the match to watch: %s" % [(m.get("code"), m.get("watchable")) for m in matches])
        check(spectators == 1, "the host hears of %d spectator(s)" % spectators)
        if not args.old_relay:
            check(guest_spectators == 1, "the guest hears of %d spectator(s)" % guest_spectators)
            relisted = c.cmd("NETPLAY_LOBBY LIST WATCH").get("matches", [])
            check([m.get("watchers") for m in relisted if m.get("code") == code] == [1],
                  "the lobby list says 1 watching: %s" % [(m.get("code"), m.get("watchers")) for m in relisted])
        check("catching_up" in states and "watching" in states, "the spectator caught up, then watched: %s" % sorted(s for s in states if s))
        lag = [(h - s) / 60.0 for h, s in behind[-10:] if h]
        print("spectator behind the host by (s):", ["%.1f" % x for x in lag])
        check(lag and max(lag) < 6.0, "live: a few seconds behind at most")
        b.cmd("NETPLAY_LOBBY LEAVE")
        a.cmd("NETPLAY_LOBBY LEAVE")
        t1 = time.time()
        st = {}
        while time.time() - t1 < 60:
            st = c.cmd("MATCH_REPLAY STATUS")
            if not st.get("playing"):
                break
            time.sleep(0.3)
        status = st.get("status", "")
        check("THE MATCH ENDED" in status and "DIFFERS" not in status, "the spectator watched to the end: %s" % status)
        found = glob.glob(os.path.join(a.dir, "replays", "*.cmr"))
        check(len(found) == 1, "the host still saved its replay")
        if found:
            frames = len(parse_replay(found[0])["frames"])
            m = re.search(r"\((\d+):(\d\d)\)", status)
            watched = int(m.group(1)) * 60 + int(m.group(2)) if m else -1
            check(abs(watched - frames // 60) <= 1, "it watched %d s of the host's %d s" % (watched, frames // 60))
        log = open(os.path.join(c.dir, "emu.log"), errors="replace").read()
        check("differs" not in log, "no fingerprint differed")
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
    print("spectate test: " + ("PASS" if ok else "FAIL"))
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
