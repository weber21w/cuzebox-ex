#!/usr/bin/env python3
"""Match results and lobby rankings, end to end, with two headless emulators.

A hosts a lobby match on a lobby server on loopback (uzenet-relay from
github.com/weber21w/uzenet-main), B joins, and both play it with scripted
pads. Results are given with MATCH_REPLAY RESULT, which acts as the game's
0x87 hint would. Then:

  - a result shows in MATCH_REPLAY STATUS once its frame is final;
  - one repeated within five seconds is counted once;
  - the guest's results are its own: only the host reports to the lobby;
  - the host's replay holds its results;
  - the lobby's rankings, for the game and for all games, count the match
    as played, with the host's win and draw.

    python3 tools/test_rankings.py --emulator ./cuzebox --rom GAME.uze \\
        --relay ../uzenet-main/uzenet-relay/uzenet-relay
"""
import argparse
import glob
import os
import random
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
    ap.add_argument("--port", type=int, default=43841, help="lobby port; API ports follow 47041..47042")
    ap.add_argument("--keep", action="store_true", help="keep the work folder")
    args = ap.parse_args()
    emulator, rom = os.path.abspath(args.emulator), os.path.abspath(args.rom)
    work = tempfile.mkdtemp(prefix="cuex-rankings-")
    procs = []
    ok = True

    def check(cond, what):
        nonlocal ok
        print(("PASS " if cond else "FAIL ") + what, flush=True)
        ok = ok and bool(cond)

    try:
        procs.append(subprocess.Popen([args.relay, "--bind", "127.0.0.1", "--port", str(args.port), "--state-dir", work,
                                       "--played-seconds", "5"],
                                      stdout=open(os.path.join(work, "relay.log"), "w"), stderr=subprocess.STDOUT))
        time.sleep(0.5)
        a = Emu(emulator, rom, os.path.join(work, "host"), 47041)
        procs.append(a.proc)
        b = Emu(emulator, rom, os.path.join(work, "guest"), 47042)
        procs.append(b.proc)
        for emu, name in ((a, "HOSTA"), (b, "GUESTB")):
            emu.cmd("NETPLAY_LOBBY SERVER 127.0.0.1:%d" % args.port)
            emu.cmd("NETPLAY_LOBBY NAME " + name)
        empty = a.cmd("NETPLAY_LOBBY RANKINGS")
        check(empty.get("ok") and empty.get("total") == 0, "no rankings yet: %s" % empty.get("status"))
        a.cmd("NETPLAY_LOBBY HOST")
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
        if not ok:
            return 1
        rnd = random.Random(5)
        pads = [0x001, 0x002, 0x008, 0x010, 0x020, 0x040, 0x080, 0x100, 0x200]

        def play(seconds):
            t = time.time()
            while time.time() - t < seconds:
                a.cmd("SET_INPUT 0 %d %d" % (rnd.choice(pads), rnd.randint(3, 25)))
                b.cmd("SET_INPUT 1 %d %d" % (rnd.choice(pads), rnd.randint(3, 25)))
                time.sleep(rnd.uniform(0.1, 0.3))

        play(4)
        a.cmd("MATCH_REPLAY RESULT 1")
        play(0.5)
        a.cmd("MATCH_REPLAY RESULT 2")  # the game repeating itself: the same result
        play(2)
        st = a.cmd("MATCH_REPLAY STATUS")
        check(st.get("result") == 1, "host: player 1 won (%s at frame %s)" % (st.get("result"), st.get("result_frame")))
        check(b.cmd("MATCH_REPLAY STATUS").get("result") == 0, "the guest's game gave no result")
        b.cmd("MATCH_REPLAY RESULT 2")
        play(6)
        a.cmd("MATCH_REPLAY RESULT 3")
        play(2)
        check(a.cmd("MATCH_REPLAY STATUS").get("result") == 3, "host: then a draw")
        check(b.cmd("MATCH_REPLAY STATUS").get("result") == 2, "guest: its own result, not reported")
        b.cmd("NETPLAY_LOBBY LEAVE")
        a.cmd("NETPLAY_LOBBY LEAVE")
        time.sleep(1.0)
        found = glob.glob(os.path.join(a.dir, "replays", "*.cmr"))
        results = [r for _, r in parse_replay(found[0])["results"]] if found else []
        check(results == [1, 3], "the host's replay holds its results: %s" % results)
        ranks = a.cmd("NETPLAY_LOBBY RANKINGS")
        rows = [(p["name"], p["played"], p["wins"], p["losses"], p["draws"]) for p in ranks.get("players", [])]
        print("rankings:", ranks.get("status"), rows)
        check(rows == [("HOSTA", 1, 1, 0, 1), ("GUESTB", 1, 0, 1, 1)], "the lobby ranks the game's players")
        everything = b.cmd("NETPLAY_LOBBY RANKINGS ALL")
        check([p["name"] for p in everything.get("players", [])] == ["HOSTA", "GUESTB"] and everything.get("total") == 2,
              "and all games: %s" % everything.get("status"))
        log = open(os.path.join(work, "relay.log"), errors="replace").read()
        check(log.count("Result in room") == 2, "the lobby took two results")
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
    print("rankings test: " + ("PASS" if ok else "FAIL"))
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
