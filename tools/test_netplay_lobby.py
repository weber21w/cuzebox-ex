#!/usr/bin/env python3
"""Two headless emulators matched through an emulator lobby server.

Starts a lobby (uzenet-relay from github.com/weber21w/uzenet-main, or
tools/uzenet_relay_mock.py is NOT enough: it has no lobby) on loopback unless
--lobby names a running one, then:

B starts with no game loaded. A small HTTP server here stands in for the lobby
site's game library (/api/roms) and offers A's ROM.

  B: NETPLAY_LOBBY QUICK           nobody is waiting and no game is loaded: it says so
  A: NETPLAY_LOBBY CHAT <text>     B reads it with NETPLAY_LOBBY CHATLOG
  A: NETPLAY_LOBBY QUICK           nobody is waiting: opens a match for the loaded ROM (announced in the chat)
  B: NETPLAY_LOBBY ASK <game>      "wants to play <game>"; a second ask within a minute is refused
  B: (with --gui-shot) GUI OPEN BROWSE_GAMES and a screenshot of it; A's PLAY_ONLINE too
  B: NETPLAY_LOBBY LIST            finds A's match (same version)
  B: NETPLAY_LOBBY QUICK           gets A's game from the library, checks and loads it, joins
  both READY, A START, both run the match for a few seconds.

    python3 tools/test_netplay_lobby.py --emulator ./cuzebox --rom GAME.uze \\
        --relay ../uzenet-main/uzenet-relay/uzenet-relay
"""
import argparse
import hashlib
import http.server
import json
import os
import shutil
import signal
import socket
import subprocess
import sys
import tempfile
import threading
import time
import zlib


def other_build(blob):
    """The same .uze with one program byte changed and its header CRC fixed:
    another build of the game, which the lobby must not pair with the host's.
    None when the header's CRC is not the usual CRC-32."""
    n = int.from_bytes(blob[8:12], "little")
    prog = bytearray(blob[512:512 + n])
    if n == 0 or zlib.crc32(bytes(prog)) != int.from_bytes(blob[334:338], "little"):
        return None
    prog[-1] ^= 0xFF
    out = bytearray(blob)
    out[512:512 + n] = prog
    out[334:338] = zlib.crc32(bytes(prog)).to_bytes(4, "little")
    return bytes(out)


class Library(http.server.ThreadingHTTPServer):
    """The lobby site's game library (/api/roms) with one game, A's ROM."""

    def __init__(self, rom_path):
        with open(rom_path, "rb") as f:
            self.blob = f.read()
        self.file_name = os.path.basename(rom_path)
        self.title = ""          # set once the lobby shows the game's title
        self.downloads = 0
        super().__init__(("127.0.0.1", 0), LibraryHandler)
        threading.Thread(target=self.serve_forever, daemon=True).start()

    @property
    def url(self):
        return "http://127.0.0.1:%d" % self.server_address[1]


class LibraryHandler(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        lib = self.server
        if self.path == "/api/roms":
            # As the site sends it, with quotes and keys inside a description.
            body = json.dumps({"format": "UZENET-OFFICIAL-ROM-SET", "format_version": 3, "roms": [
                {"id": 4, "room_rom_id": "OTHERGAM", "title": "Some other game", "description": 'not {"id": 9, "title": "x"}',
                 "file_name": "OTHER.UZE", "file_size": 3, "sha256": "0" * 64},
                {"id": 7, "room_rom_id": "TESTGAME", "build": 1, "title": lib.title, "description": "the host's game",
                 "file_name": lib.file_name, "file_size": len(lib.blob), "sha256": hashlib.sha256(lib.blob).hexdigest()},
            ]}).encode()
        elif self.path == "/api/roms/7/download":
            body = lib.blob
            lib.downloads += 1
        else:
            self.send_error(404)
            return
        self.send_response(200)
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def log_message(self, *a):
        pass


def free_port(kind):
    s = socket.socket(socket.AF_INET, kind)
    s.bind(("127.0.0.1", 0))
    p = s.getsockname()[1]
    s.close()
    return p


class Emu:
    def __init__(self, name, args, workdir, gui=False, with_rom=True):
        self.name = name
        self.dir = os.path.join(workdir, name)
        os.makedirs(self.dir)
        rom = os.path.join(self.dir, os.path.basename(args.rom))
        if with_rom:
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
                                     ["--api-port", str(self.port), "--config", os.path.join(self.dir, "config.cfg")] +
                                     ([rom] if with_rom else []),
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
    ap.add_argument("--gui-shot", metavar="FILE.png", help="save the guest's Browse games window (with chat) here, and the host's Play online window as FILE_host.png")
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
        library = Library(args.rom)
        a = Emu("host", args, work, gui=bool(args.gui_shot))
        emus.append(a)
        b = Emu("guest", args, work, gui=bool(args.gui_shot), with_rom=False)
        emus.append(b)
        for e in emus:
            r = e.cmd("NETPLAY_LOBBY SERVER " + lobby)
            assert r.get("ok") and r.get("lobby_server") == lobby, r
        version = r["version"]
        print("lobby %s, version %s" % (lobby, version))
        # Games come from https://<lobby host> unless set; here, the stand-in library.
        assert b.cmd("NETPLAY_LOBBY LIBRARY")["library"] == "https://127.0.0.1"
        lib = b.cmd("NETPLAY_LOBBY LIBRARY " + library.url)
        assert lib["ok"] and lib["available"] == 1 and lib["library"] == library.url, lib
        # Quick match with nobody waiting and no game to host.
        q = b.cmd("NETPLAY_LOBBY QUICK")
        assert not q["ok"] and q["state"] == "failed" and "NOBODY IS WAITING" in q["status"], q
        print("quick match, nobody waiting:", q["status"])

        # Lobby chat: what one says, the other reads, under the sender's name.
        said = a.cmd("NETPLAY_LOBBY CHAT anyone up for a match?")
        assert said["ok"] and said["messages"][-1]["text"] == "anyone up for a match?", said
        log = b.cmd("NETPLAY_LOBBY CHATLOG %d" % (said["latest"] - 1))
        assert log["ok"] and [(m["name"], m["text"]) for m in log["messages"]] == \
            [(a.player, "anyone up for a match?")], log
        print("chat: %s said %r" % (a.player, log["messages"][0]["text"]))

        assert a.cmd("NETPLAY_LOBBY NOTE best of 3")["note"] == "best of 3"
        # Quick match with nobody waiting: the host's loaded game goes up for the next player.
        q = a.cmd("NETPLAY_LOBBY QUICK")
        assert q["ok"] and q["state"] == "hosting", q
        print("quick match on the host:", q["status"])
        code = a.wait("room code", lambda s: s["relay_ready"] and s["room_code"])["room_code"]
        print("host opened match", code)
        # The lobby announces it in the chat, with the code to join.
        posts = [m for m in b.cmd("NETPLAY_LOBBY CHATLOG")["messages"] if m.get("match")]
        assert posts and posts[-1]["code"] == code and posts[-1]["name"] == a.player \
            and posts[-1]["text"].endswith("best of 3 - room " + code), posts
        print("chat: %s %s" % (posts[-1]["name"], posts[-1]["text"]))
        # The library knows the game by the title the lobby shows.
        library.title = posts[-1]["text"][len("is hosting "):].split(" - ")[0]
        # Looking for a match: the guest asks for the host's game; once a minute.
        asked = b.cmd("NETPLAY_LOBBY ASK " + library.title)
        assert asked["ok"], asked
        wanted = [m for m in a.cmd("NETPLAY_LOBBY CHATLOG")["messages"] if m.get("wanted")]
        assert wanted and wanted[-1]["name"] == b.player and wanted[-1]["text"].startswith("wants to play "), wanted
        print("chat: %s %s" % (wanted[-1]["name"], wanted[-1]["text"]))
        again = b.cmd("NETPLAY_LOBBY ASK " + library.title)
        assert not again["ok"] and "TOO FAST" in again["status"], again
        # (Both emulators share 127.0.0.1, which the relay counts as one player,
        # so taken names are tested in uzenet-relay's own tests.)
        if args.gui_shot:
            # By eye: the guest's Browse games window with the chat, and the
            # host's Play online window while its quick match is hosting.
            def shot(e, window, path):
                assert e.cmd("SCREENSHOT_SETTINGS SET INCLUDE_GUI 1").get("ok") is not False
                opened = e.cmd("GUI OPEN " + window)
                assert opened.get("ok"), opened
                time.sleep(4)   # the window fetches the list and the chat over a few frames
                assert e.cmd("GUI SHOT")["ok"]
                deadline = time.time() + 10
                while not e.cmd("GUI SHOT_STATUS")["path"]:
                    assert time.time() < deadline, "the GUI screenshot was not saved"
                    time.sleep(0.2)
                shutil.copy(os.path.join(e.dir, e.cmd("GUI SHOT_STATUS")["path"]), path)
                e.cmd("GUI CLOSE " + window)
                print(window.replace("_", " ").capitalize(), "window saved to", path)
            shot(b, "BROWSE_GAMES", args.gui_shot)
            stem, ext = os.path.splitext(args.gui_shot)
            shot(a, "PLAY_ONLINE", stem + "_host" + ext)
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

        def quick(e):
            q = e.cmd("NETPLAY_LOBBY QUICK")
            assert q["ok"] and q["state"] in ("busy", "joined"), q
            print("quick match on the %s: %s" % (e.name, q["status"]))
            deadline = time.time() + 30
            while q["state"] == "busy":
                assert time.time() < deadline, "the quick match did not finish: %s" % json.dumps(q)
                time.sleep(0.25)
                q = e.cmd("NETPLAY_LOBBY QUICK_STATUS")
            print("quick match on the %s: %s" % (e.name, q["status"]))
            return q

        # The library has another build of the game than the host: refused.
        original = library.blob
        changed = other_build(original)
        if changed:
            library.blob = changed
            q = quick(b)
            assert q["state"] == "failed" and "ANOTHER BUILD" in q["status"], q
            assert not b.status()["enabled"], "joined with another build"
            library.blob = original
        else:
            print("(skipped the other-build check: this ROM's header CRC is not CRC-32)")
        # Quick match on the guest: the waiting match is another game than the
        # one loaded, so it comes from the library, checked, then the guest joins.
        q = quick(b)
        assert q["state"] == "joined" and q["code"] == code, q
        assert os.path.basename(os.path.dirname(q["rom"])) == "uzenet-library", q
        with open(os.path.join(b.dir, q["rom"]) if not os.path.isabs(q["rom"]) else q["rom"], "rb") as f:
            assert f.read() == library.blob, "the downloaded game differs from the library's"
        assert library.downloads == (2 if changed else 1), library.downloads
        print("guest got %s from the library: %s" % (library.title, q["rom"]))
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
        if "library" in locals():
            library.shutdown()
        if args.keep:
            print("work folder", work)
        else:
            shutil.rmtree(work, ignore_errors=True)


if __name__ == "__main__":
    sys.exit(main())
