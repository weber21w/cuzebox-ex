#!/usr/bin/env python3
"""Two headless emulators matched through an emulator lobby server.

Starts a lobby (uzenet-relay from github.com/weber21w/uzenet-main, or
tools/uzenet_relay_mock.py is NOT enough: it has no lobby) on loopback unless
--lobby names a running one, then:

B starts with no game loaded. A small HTTP server here stands in for the lobby
site's game library (/api/roms) and offers A's ROM, listed with its CRC as
the site does. E is a third emulator with another build of the same game
(one byte changed), which the library does not have.

  B: NETPLAY_LOBBY LIBRARY <url>   only https://, or http:// to this computer
  B: NETPLAY_LOBBY QUICK           nobody is waiting and no game is loaded: it says so
  A: NETPLAY_LOBBY CHAT <text>     B reads it with NETPLAY_LOBBY CHATLOG
  E: NETPLAY_LOBBY HOST            the oldest waiting match, of a build nobody can get
  A: NETPLAY_LOBBY QUICK           E's game cannot be had: opens a match for its own ROM instead
  B: NETPLAY_LOBBY ASK <game>      "wants to play <game>"; a second ask within a minute is refused
  B: (with --gui-shot) GUI OPEN BROWSE_GAMES and a screenshot of it; A's PLAY_ONLINE too
  B: NETPLAY_LOBBY LIST            finds A's match (same version)
  B: NETPLAY_LOBBY QUICK           the library has A's build: skips E's older match,
                                   downloads A's game, joins A
  both READY, A START, both run the match for a few seconds (with --gui-shot,
  A's log has the "joined your match" alert).
  B: NETPLAY_LOBBY LEAVE           both are offered a rematch (QUICK_STATUS can_rematch)
  B, then A: NETPLAY_LOBBY REMATCH A reopens the room unlisted, B rejoins, they play again.
  L (no game loaded, its own copy of E's build in its ROM folder): QUICK joins
  E's match with that copy, skipping A's match (being played), nothing downloaded.
  C1, C2 host a custom build that no library has. Two players without a game:
  - W (relay only, as in a browser; --emulator2 if given): the library lists
    another build without its CRC: downloaded, refused by its CRC, and W plays
    C1's copy, sent over the match connection; they play.
  - N: the library lists another build with its CRC: nothing downloaded, N
    plays C2's copy, which is not saved to disk.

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


def header_crc(blob):
    return int.from_bytes(blob[334:338], "little")


def other_build(blob, which=0):
    """The same .uze with one program byte changed (which: 0 the last, 1 the
    one before...) and its header CRC fixed: another build of the game, which
    the lobby must not pair with the host's. None when the header's CRC is not
    the usual CRC-32."""
    n = int.from_bytes(blob[8:12], "little")
    prog = bytearray(blob[512:512 + n])
    if n <= which or zlib.crc32(bytes(prog)) != header_crc(blob):
        return None
    prog[-1 - which] ^= 0xFF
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
        self.with_crc = True     # False: as a site from before rom_crc was listed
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
            roms = [
                {"id": 4, "room_rom_id": "OTHERGAM", "title": "Some other game", "description": 'not {"id": 9, "title": "x"}',
                 "file_name": "OTHER.UZE", "file_size": 3, "sha256": "0" * 64, "rom_crc": "1234ABCD"},
                {"id": 7, "room_rom_id": "TESTGAME", "build": 1, "title": lib.title, "description": "the host's game",
                 "file_name": lib.file_name, "file_size": len(lib.blob), "sha256": hashlib.sha256(lib.blob).hexdigest(),
                 "rom_crc": "%08X" % header_crc(lib.blob)},
            ]
            if not lib.with_crc:
                for r in roms:
                    del r["rom_crc"]
            body = json.dumps({"format": "UZENET-OFFICIAL-ROM-SET", "format_version": 3, "roms": roms}).encode()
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
    def __init__(self, name, args, workdir, gui=False, with_rom=True, rom_blob=None, emulator=None, relay_only=False):
        self.name = name
        self.dir = os.path.join(workdir, name)
        os.makedirs(self.dir)
        rom = os.path.join(self.dir, os.path.basename(args.rom))
        if rom_blob is not None:
            with open(rom, "wb") as f:
                f.write(rom_blob)
        elif with_rom:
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
        if relay_only:   # as a browser plays: everything through the relay
            env = dict(env or os.environ, CZ_NETPLAY_NO_DIRECT="1")
        wrap = ["xvfb-run", "-a", "-s", "-screen 0 1280x1024x24"] if gui and shutil.which("xvfb-run") else []
        self.wrapped = bool(wrap)
        self.proc = subprocess.Popen(wrap +[os.path.abspath(emulator or args.emulator)] + ([] if gui else ["--headless"]) +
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

    def log_text(self):
        self.log.flush()
        with open(self.log.name, errors="replace") as f:
            return f.read()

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
    ap.add_argument("--emulator2", help="the same emulator built under another release name (VER_NAME): "
                    "the last player uses it, to show that compatible releases pair")
    args = ap.parse_args()
    if not args.relay and not args.lobby:
        ap.error("give --relay or --lobby")

    work = tempfile.mkdtemp(prefix="cuex-lobby-")
    relay = None
    emus = []
    others = []      # E, which hosts the match nobody can get the game of
    with open(args.rom, "rb") as f:
        original = f.read()
    early_build = other_build(original, 1)    # E's game
    library_build = other_build(original, 0)  # a third build, for the library
    if early_build is None or library_build is None or other_build(original, 2) is None:
        print("this ROM's header CRC is not CRC-32, so other builds of it cannot be made")
        return 1
    try:
        if args.relay:
            port = free_port(socket.SOCK_DGRAM)
            relay_log = open(os.path.join(work, "relay.log"), "w")
            # Every emulator here is 127.0.0.1: no limit on rooms per address.
            relay = subprocess.Popen([args.relay, "--bind", "127.0.0.1", "--port", str(port), "--state-dir", work,
                                      "--max-rooms-per-ip", "0"],
                                     stdout=relay_log, stderr=subprocess.STDOUT)
            lobby = "127.0.0.1:%d" % port
        else:
            lobby = args.lobby
        library = Library(args.rom)
        a = Emu("host", args, work, gui=bool(args.gui_shot))
        emus.append(a)
        b = Emu("guest", args, work, gui=bool(args.gui_shot), with_rom=False)
        emus.append(b)
        early = Emu("early", args, work, rom_blob=early_build)
        others.append(early)
        for e in emus + others:
            r = e.cmd("NETPLAY_LOBBY SERVER " + lobby)
            assert r.get("ok") and r.get("lobby_server") == lobby, r
        version = r["netplay_version"]   # release name + compatibility key
        print("lobby %s, version %s" % (lobby, version))
        # Games come from https://<lobby host> unless set; here, the stand-in library.
        assert b.cmd("NETPLAY_LOBBY LIBRARY")["library"] == "https://127.0.0.1"
        # Only https, or http to this computer: a game from the library runs here.
        for bad in ("http://example.com", "http://127.0.0.1.example.com", "ftp://127.0.0.1", "https://"):
            refused = b.cmd("NETPLAY_LOBBY LIBRARY " + bad)
            assert not refused["ok"] and "https" in refused["error"], (bad, refused)
        assert b.cmd("NETPLAY_LOBBY LIBRARY")["library"] == "https://127.0.0.1"
        for e in (a, b):
            lib = e.cmd("NETPLAY_LOBBY LIBRARY " + library.url)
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

        def quick(e):
            q = e.cmd("NETPLAY_LOBBY QUICK")
            assert q["ok"] and q["state"] in ("busy", "joined", "hosting"), q
            print("quick match on the %s: %s" % (e.name, q["status"]))
            deadline = time.time() + 30
            while q["state"] == "busy":
                assert time.time() < deadline, "the quick match did not finish: %s" % json.dumps(q)
                time.sleep(0.25)
                q = e.cmd("NETPLAY_LOBBY QUICK_STATUS")
                if q["state"] != "busy":
                    print("quick match on the %s: %s" % (e.name, q["status"]))
            return q

        # E's match waits first: another build of the game, which nobody here can get.
        assert early.cmd("NETPLAY_LOBBY HOST")["ok"]
        early_code = early.wait("room code", lambda s: s["relay_ready"] and s["room_code"])["room_code"]
        print("%s opened match %s with another build (CRC %08X)" % (early.name, early_code, header_crc(early_build)))

        assert a.cmd("NETPLAY_LOBBY NOTE best of 3")["note"] == "best of 3"
        # Quick match where no waiting game can be had: the host's loaded game goes up instead.
        q = quick(a)
        assert q["state"] == "hosting" and "NO WAITING GAME YOU CAN GET" in q["status"], q
        assert library.downloads == 0, library.downloads
        code = a.wait("room code", lambda s: s["relay_ready"] and s["room_code"])["room_code"]
        print("host opened match", code)
        # The lobby announces a new match in the chat, with the code to join:
        # one per sender address a minute, and every emulator here is
        # 127.0.0.1, so E's match is announced and A's is not.
        posts = [m for m in b.cmd("NETPLAY_LOBBY CHATLOG")["messages"] if m.get("match")]
        assert len(posts) == 1 and posts[0]["code"] == early_code and posts[0]["name"] == early.player \
            and posts[0]["text"].endswith(" - room " + early_code), posts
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
        assert [m["code"] for m in listing["matches"]][:2] == [early_code, code], listing   # oldest first

        def rom_file(e, q):
            return q["rom"] if os.path.isabs(q["rom"]) else os.path.join(e.dir, q["rom"])

        # The library has A's build: quick match skips E's older match (no
        # copy here, not in the library), gets A's game, checks it, joins.
        q = quick(b)
        assert q["state"] == "joined" and q["code"] == code, q
        assert os.path.basename(os.path.dirname(q["rom"])) == "uzenet-library", q
        with open(rom_file(b, q), "rb") as f:
            assert f.read() == original, "the downloaded game differs from the library's"
        assert library.downloads == 1, library.downloads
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

        def play(host, guest, seconds):
            for e in (host, guest):
                assert e.cmd("NETPLAY_LOBBY READY 1")["ok"]
            deadline = time.time() + 15
            while not host.cmd("NETPLAY_LOBBY START")["ok"]:
                if time.time() > deadline:
                    raise AssertionError("host could not start: %s" % json.dumps(host.status()))
                time.sleep(0.5)
            for e in (host, guest):
                e.wait("session start", lambda s: s["session_started"] and s["runtime"]["active"])
            start = {e.name: e.status()["runtime"]["frame"] for e in (host, guest)}
            time.sleep(seconds)
            for e in (host, guest):
                st = e.status()
                frames = st["runtime"]["frame"] - start[e.name]
                print("%s played %d frames, ping %s ms, notice '%s'" % (e.name, frames, st["ping_ms"], st["notice"]))
                assert st["connected"] and st["session_started"], st
                assert frames > seconds * 30, "%s barely advanced" % e.name
                assert "SYNC" not in st["notice"].upper(), st["notice"]

        play(a, b, args.seconds)

        # Rematch: the guest leaves; both are told the match ended and either
        # may ask first. The host reopens the room unlisted, the guest rejoins.
        assert b.cmd("NETPLAY_LOBBY LEAVE")["ok"]
        for e, other in ((a, b), (b, a)):
            r = e.wait("the match to end", lambda s: not s["connected"], timeout=20)
            deadline = time.time() + 10
            while not e.cmd("NETPLAY_LOBBY QUICK_STATUS")["can_rematch"]:
                assert time.time() < deadline, "%s: no rematch offered" % e.name
                time.sleep(0.25)
            r = e.cmd("NETPLAY_LOBBY QUICK_STATUS")
            assert r["opponent"] == other.player, r
            print("%s can play %s again (%s)" % (e.name, r["opponent"], r["ended"]))
        r = b.cmd("NETPLAY_LOBBY REMATCH")   # the guest first: it waits for the room
        assert r["ok"] and r["state"] == "rematch", r
        time.sleep(3)
        r = a.cmd("NETPLAY_LOBBY REMATCH")
        assert r["ok"] and r["state"] == "rematch" and r["code"] == code, r
        assert not [m for m in early.cmd("NETPLAY_LOBBY LIST")["matches"] if m["code"] == code], "rematch room is listed"
        for e in (a, b):
            e.wait("rematch connection", lambda s: s["connected"] and s["compat_ok"] and s["room_code"] == code, timeout=30)
        play(a, b, 2.0)
        print("rematch played in room", code)

        def host_copy_check(guest, host_emu, crc):
            # The guest had no copy: the host sent its game over the match
            # connection, and it is the host's exact build.
            st = guest.wait("the host's game", lambda s: s["rom_crc"] == "%08X" % crc, timeout=60)
            assert st["peer_rom_crc"] == "%08X" % crc, st
            print("%s got %s's game over the connection (CRC %s)" % (guest.name, host_emu.name, st["rom_crc"]))

        # L has its own copy of E's build, under another name in its ROM
        # folder, and no game loaded: quick match finds the copy, skips A's
        # match (being played) and joins E's without downloading anything.
        late = Emu("late", args, work, with_rom=False)
        others.append(late)
        os.makedirs(os.path.join(late.dir, "roms"))
        with open(os.path.join(late.dir, "roms", "MYCOPY.UZE"), "wb") as f:
            f.write(early_build)
        assert late.cmd("NETPLAY_LOBBY SERVER " + lobby)["ok"]
        assert late.cmd("NETPLAY_LOBBY LIBRARY " + library.url)["ok"]
        q = quick(late)
        assert q["state"] == "joined" and q["code"] == early_code, q
        assert os.path.basename(q["rom"]) == "MYCOPY.UZE", q
        assert library.downloads == 1, library.downloads
        st = late.wait("connection", lambda s: s["connected"] and s["compat_ok"])
        print("late joined %s's match with its own copy (%s), peer %s" % (early.name, q["rom"], st["peer_name"]))

        # A custom build of the game, on no server: two players host it.
        custom_build = other_build(original, 2)
        hosts = []
        for name in ("custom1", "custom2"):
            h = Emu(name, args, work, rom_blob=custom_build)
            others.append(h)
            assert h.cmd("NETPLAY_LOBBY SERVER " + lobby)["ok"]
            assert h.cmd("NETPLAY_LOBBY HOST")["ok"]
            h.code = h.wait("room code", lambda s: s["relay_ready"] and s["room_code"])["room_code"]
            hosts.append(h)
            time.sleep(1.1)   # listed oldest first
        # W has no game and a library listing another build without its CRC:
        # it downloads that by title, its CRC refuses it, and W plays the
        # host's copy instead. Relay only, as in a browser; with --emulator2,
        # another release name of the same emulator.
        library.blob = library_build
        library.with_crc = False
        wrong = Emu("wrongbuild", args, work, with_rom=False, relay_only=True, emulator=args.emulator2)
        others.append(wrong)
        r = wrong.cmd("NETPLAY_LOBBY SERVER " + lobby)
        assert r["ok"], r
        assert wrong.cmd("NETPLAY_LOBBY LIBRARY " + library.url)["ok"]
        if args.emulator2:
            # Another release name, the same compatibility key: they pair.
            theirs = r["netplay_version"]
            assert theirs != version and theirs.split("+")[-1] == version.split("+")[-1], (theirs, version)
            print("%s runs %s, the hosts %s" % (wrong.name, theirs, version))
        q = quick(wrong)
        assert q["state"] == "joined" and q["code"] == hosts[0].code and "ANOTHER BUILD" in q["status"] \
            and "COPY" in q["status"], q
        assert library.downloads == 2, library.downloads
        # It loaded the library's build first, and is now on the host's.
        assert wrong.status()["rom_crc"] in ("%08X" % header_crc(library_build), "%08X" % header_crc(custom_build))
        wrong.wait("connection", lambda s: s["connected"] and s["compat_ok"], timeout=60)
        host_copy_check(wrong, hosts[0], header_crc(custom_build))
        play(hosts[0], wrong, 2.0)
        # N has no game and the library lists another build with its CRC:
        # nothing is downloaded, and N plays the host's copy.
        library.with_crc = True
        nocopy = Emu("nocopy", args, work, with_rom=False)
        others.append(nocopy)
        assert nocopy.cmd("NETPLAY_LOBBY SERVER " + lobby)["ok"]
        assert nocopy.cmd("NETPLAY_LOBBY LIBRARY " + library.url)["ok"]
        q = quick(nocopy)
        assert q["state"] == "joined" and q["code"] == hosts[1].code and "COPY" in q["status"], q
        assert library.downloads == 2, library.downloads
        nocopy.wait("connection", lambda s: s["connected"] and s["compat_ok"], timeout=60)
        host_copy_check(nocopy, hosts[1], header_crc(custom_build))
        assert not os.path.exists(os.path.join(nocopy.dir, "roms")) or \
            custom_build not in [open(os.path.join(dp, f), "rb").read() for dp, _, fs in os.walk(nocopy.dir) for f in fs
                                 if f.upper().endswith(".UZE")], "the host's copy was saved"
        print("PASS")
        return 0
    finally:
        for e in emus + others:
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
