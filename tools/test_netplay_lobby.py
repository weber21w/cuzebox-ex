#!/usr/bin/env python3
"""Two headless emulators matched through an emulator lobby server.

Starts a lobby (uzenet-relay from github.com/weber21w/uzenet-main, or
tools/uzenet_relay_mock.py is NOT enough: it has no lobby) on loopback unless
--lobby names a running one, then:

  A: NETPLAY_LOBBY CHAT <text>     B reads it with NETPLAY_LOBBY CHATLOG
  A: NETPLAY_LOBBY HOST            opens a match for the loaded ROM (announced in the chat)
  B: NETPLAY_LOBBY ASK             "wants to play <game>"; a second ask within a minute is refused
  B: (with --gui-shot) GUI OPEN BROWSE_GAMES and a screenshot of it
  B: NETPLAY_LOBBY LIST            finds A's match (same game and version)
  B: NETPLAY_LOBBY JOIN <code>     joins through the relay
  both READY, A START, both run the match for a few seconds.

    python3 tools/test_netplay_lobby.py --emulator ./cuzebox --rom GAME.uze \\
        --relay ../uzenet-main/uzenet-relay/uzenet-relay
"""
import argparse
import json
import os
import shutil
import signal
import socket
import subprocess
import sys
import tempfile
import time


def free_port(kind):
    s = socket.socket(socket.AF_INET, kind)
    s.bind(("127.0.0.1", 0))
    p = s.getsockname()[1]
    s.close()
    return p


class Emu:
    def __init__(self, name, args, workdir, gui=False):
        self.name = name
        self.dir = os.path.join(workdir, name)
        os.makedirs(self.dir)
        rom = os.path.join(self.dir, os.path.basename(args.rom))
        shutil.copy(args.rom, rom)
        self.port = free_port(socket.SOCK_STREAM)
        self.log = open(os.path.join(self.dir, "emu.log"), "w")
        # Each player's name, which the other side should show.
        self.player = name.capitalize() + "Player"
        with open(os.path.join(self.dir, "config.cfg"), "w") as f:
            f.write("NetplayName=%s\n" % self.player)
        # --headless has no GUI; for a GUI screenshot run with a window, on a
        # virtual X display (xvfb-run) when there is one, and no sound.
        env = dict(os.environ, SDL_AUDIODRIVER="dummy") if gui else None
        wrap = ["xvfb-run", "-a", "-s", "-screen 0 1280x1024x24"] if gui and shutil.which("xvfb-run") else []
        self.wrapped = bool(wrap)
        self.proc = subprocess.Popen(wrap +[os.path.abspath(args.emulator)] + ([] if gui else ["--headless"]) +
                                     ["--api-port", str(self.port), "--config", os.path.join(self.dir, "config.cfg"), rom],
                                     cwd=self.dir, stdout=self.log, stderr=subprocess.STDOUT, env=env,
                                     start_new_session=bool(wrap))   # close() stops xvfb-run and the emulator
        deadline = time.time() + 20
        while True:
            try:
                self.sock = socket.create_connection(("127.0.0.1", self.port), timeout=10)
                break
            except OSError:
                if time.time() > deadline or self.proc.poll() is not None:
                    raise RuntimeError("%s: API did not start, see %s" % (name, self.log.name))
                time.sleep(0.2)
        self.rx = b""
        assert "hello" in self.read()  # greeting

    def cmd(self, line):
        self.sock.sendall(line.encode() + b"\n")
        return self.read()

    def read(self):
        while b"\n" not in self.rx:
            chunk = self.sock.recv(65536)
            if not chunk:
                raise RuntimeError("%s: API closed" % self.name)
            self.rx += chunk
        reply, self.rx = self.rx.split(b"\n", 1)
        return json.loads(reply)

    def status(self):
        return self.cmd("NETPLAY_STATUS")

    def wait(self, what, pred, timeout=20):
        deadline = time.time() + timeout
        while time.time() < deadline:
            st = self.status()
            if pred(st):
                return st
            time.sleep(0.25)
        raise AssertionError("%s: timed out waiting for %s; last status %s" % (self.name, what, json.dumps(st)))

    def close(self):
        try:
            self.cmd("NETPLAY_LOBBY LEAVE")
        except Exception:
            pass
        if self.wrapped:
            os.killpg(self.proc.pid, signal.SIGTERM)   # xvfb-run, Xvfb and the emulator
        else:
            self.proc.terminate()
        try:
            self.proc.wait(5)
        except subprocess.TimeoutExpired:
            self.proc.kill()
        if self.wrapped:
            try:   # Xvfb can outlive xvfb-run
                os.killpg(self.proc.pid, signal.SIGKILL)
            except ProcessLookupError:
                pass
        self.log.close()


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--emulator", default="./cuzebox")
    ap.add_argument("--rom", required=True)
    ap.add_argument("--relay", help="uzenet-relay binary to run on loopback")
    ap.add_argument("--lobby", help="use this running lobby server (host:port) instead")
    ap.add_argument("--seconds", type=float, default=5.0, help="how long to play the match")
    ap.add_argument("--keep", action="store_true", help="keep the work folder")
    ap.add_argument("--gui-shot", metavar="FILE.png", help="save the guest's Browse games window (with chat) here")
    args = ap.parse_args()
    if not args.relay and not args.lobby:
        ap.error("give --relay or --lobby")

    work = tempfile.mkdtemp(prefix="cuex-lobby-")
    relay = None
    emus = []
    try:
        if args.relay:
            port = free_port(socket.SOCK_DGRAM)
            relay_log = open(os.path.join(work, "relay.log"), "w")
            relay = subprocess.Popen([args.relay, "--bind", "127.0.0.1", "--port", str(port), "--state-dir", work],
                                     stdout=relay_log, stderr=subprocess.STDOUT)
            lobby = "127.0.0.1:%d" % port
        else:
            lobby = args.lobby
        a = Emu("host", args, work)
        emus.append(a)
        b = Emu("guest", args, work, gui=bool(args.gui_shot))
        emus.append(b)
        for e in emus:
            r = e.cmd("NETPLAY_LOBBY SERVER " + lobby)
            assert r.get("ok") and r.get("lobby_server") == lobby, r
        version = r["version"]
        print("lobby %s, version %s" % (lobby, version))

        # Lobby chat: what one says, the other reads, under the sender's name.
        said = a.cmd("NETPLAY_LOBBY CHAT anyone up for a match?")
        assert said["ok"] and said["messages"][-1]["text"] == "anyone up for a match?", said
        log = b.cmd("NETPLAY_LOBBY CHATLOG %d" % (said["latest"] - 1))
        assert log["ok"] and [(m["name"], m["text"]) for m in log["messages"]] == \
            [(a.player, "anyone up for a match?")], log
        print("chat: %s said %r" % (a.player, log["messages"][0]["text"]))

        assert a.cmd("NETPLAY_LOBBY NOTE best of 3")["note"] == "best of 3"
        assert a.cmd("NETPLAY_LOBBY HOST")["ok"]
        code = a.wait("room code", lambda s: s["relay_ready"] and s["room_code"])["room_code"]
        print("host opened match", code)
        # The lobby announces it in the chat, with the code to join.
        posts = [m for m in b.cmd("NETPLAY_LOBBY CHATLOG")["messages"] if m.get("match")]
        assert posts and posts[-1]["code"] == code and posts[-1]["name"] == a.player \
            and posts[-1]["text"].endswith("best of 3 - room " + code), posts
        print("chat: %s %s" % (posts[-1]["name"], posts[-1]["text"]))
        # Looking for a match: the guest asks for the loaded game; once a minute.
        asked = b.cmd("NETPLAY_LOBBY ASK")
        assert asked["ok"], asked
        wanted = [m for m in a.cmd("NETPLAY_LOBBY CHATLOG")["messages"] if m.get("wanted")]
        assert wanted and wanted[-1]["name"] == b.player and wanted[-1]["text"].startswith("wants to play "), wanted
        print("chat: %s %s" % (wanted[-1]["name"], wanted[-1]["text"]))
        again = b.cmd("NETPLAY_LOBBY ASK")
        assert not again["ok"] and "TOO FAST" in again["status"], again
        # (Both emulators share 127.0.0.1, which the relay counts as one player,
        # so taken names are tested in uzenet-relay's own tests.)
        if args.gui_shot:
            # The Browse games window with the chat, by eye.
            assert b.cmd("SCREENSHOT_SETTINGS SET INCLUDE_GUI 1").get("ok") is not False
            opened = b.cmd("GUI OPEN BROWSE_GAMES")
            assert opened.get("ok"), opened
            time.sleep(4)   # the window fetches the list and the chat over a few frames
            assert b.cmd("GUI SHOT")["ok"]
            deadline = time.time() + 10
            while not b.cmd("GUI SHOT_STATUS")["path"]:
                assert time.time() < deadline, "the GUI screenshot was not saved"
                time.sleep(0.2)
            shutil.copy(os.path.join(b.dir, b.cmd("GUI SHOT_STATUS")["path"]), args.gui_shot)
            b.cmd("GUI CLOSE BROWSE_GAMES")
            print("Browse games window saved to", args.gui_shot)
        invite = a.cmd("NETPLAY_LOBBY INVITE")
        assert invite.get("ok") and invite["code"] == code, invite
        # The lobby page is on the lobby host's website, without the UDP port.
        assert invite["link"] == "https://%s/emu_lobby/?code=%s" % (lobby.rsplit(":", 1)[0], code), invite
        print("invite link", invite["link"])

        listing = b.cmd("NETPLAY_LOBBY LIST")
        print("guest sees", json.dumps(listing))
        assert listing["ok"], listing
        match = [m for m in listing["matches"] if m["code"] == code]
        assert match, "host's match is not listed for the guest"
        assert match[0]["version"] == version, match
        assert match[0]["note"] == "best of 3", match

        assert b.cmd("NETPLAY_LOBBY JOIN " + code)["ok"]
        for e in emus:
            st = e.wait("connection", lambda s: s["connected"] and s["compat_ok"])
            print("%s connected: relay=%s direct=%s peer=%s ping=%s" % (e.name, st["relay_mode"], st["direct_established"],
                                                                         st["peer_name"], st["ping_ms"]))
        # Each side learns the other's name.
        for e, other in ((a, b), (b, a)):
            e.wait("the other player's name", lambda s: s["peer_name"] == other.player)
        # The match is in progress, so it leaves the waiting list.
        assert not [m for m in b.cmd("NETPLAY_LOBBY LIST")["matches"] if m["code"] == code]

        for e in emus:
            assert e.cmd("NETPLAY_LOBBY READY 1")["ok"]
        deadline = time.time() + 15
        while not a.cmd("NETPLAY_LOBBY START")["ok"]:
            if time.time() > deadline:
                raise AssertionError("host could not start: %s" % json.dumps(a.status()))
            time.sleep(0.5)
        for e in emus:
            e.wait("session start", lambda s: s["session_started"] and s["runtime"]["active"])
        start = {e.name: e.status()["runtime"]["frame"] for e in emus}
        time.sleep(args.seconds)
        for e in emus:
            st = e.status()
            frames = st["runtime"]["frame"] - start[e.name]
            print("%s played %d frames, ping %s ms, notice '%s'" % (e.name, frames, st["ping_ms"], st["notice"]))
            assert st["connected"] and st["session_started"], st
            assert frames > args.seconds * 30, "%s barely advanced" % e.name
            assert "SYNC" not in st["notice"].upper(), st["notice"]
        print("PASS")
        return 0
    finally:
        for e in emus:
            e.close()
        if relay:
            relay.terminate()
            relay.wait()
        if args.keep:
            print("work folder", work)
        else:
            shutil.rmtree(work, ignore_errors=True)


if __name__ == "__main__":
    sys.exit(main())
