#!/usr/bin/env python3
"""AUDIO_CAPTURE and AUDIO_SCOPE on a headless emulator.

Runs a synthetic cartridge, hand-assembled here so no AVR toolchain is
needed: every scan line (or every 1/2, 1/3 of one at the higher DAC rates)
it writes OCR2A with a value 73 above the last one, mod 256. Any sample the
capture loses, repeats or pads therefore breaks the +73 chain.

Usage: test_audio_capture_api.py path/to/cuzebox
"""
import os
import pathlib
import socket
import struct
import subprocess
import sys
import tempfile
import wave
import zlib

from cuzebox_api import CUzeBoxApi

ROOT = pathlib.Path(__file__).resolve().parent.parent
STEP = 73  # The ROM subtracts 183, i.e. adds 73 mod 256


def dac_rom(rate):
    """Words of: sync pulse on PB0 once per line, OCR2A += 73 `rate` times."""
    nop, ret = 0x0000, []
    w = ret.append
    w(0xE001)                # ldi r16,1
    w(0x9300); w(0x00B1)     # sts TCCR2B,r16
    w(0xB904)                # out DDRB,r16
    w(0xE123)                # ldi r18,19
    if rate != 1:            # Guest audio-rate hint (see audio_rate docs)
        v = 0x86 | (rate << 8)
        w(0xC004); w(0x4355); w(0x4848); w(v); w(v ^ 0xFFFF)
    loop = len(ret)
    slots = [1820] if rate == 1 else [910, 910] if rate == 2 else [606, 607, 607]
    for i, cycles in enumerate(slots):
        if i == 0:
            w(0x9828)        # cbi PORTB,0
        else:
            w(nop); w(nop)
        w(0x5B27)            # subi r18,183
        w(0x9320); w(0x00B3) # sts OCR2A,r18
        used = 5
        if i == 0:
            ret.extend([nop] * 61)
            w(0x9A28)        # sbi PORTB,0
            used = 68
        ret.extend([nop] * (cycles - used - (2 if i == rate - 1 else 0)))
    w(0xC000 | ((loop - len(ret) - 1) & 0x0FFF))  # rjmp loop
    data = struct.pack("<%dH" % len(ret), *ret)
    header = bytearray(512)
    header[:7] = b"UZEBOX\x01"
    struct.pack_into("<I", header, 8, len(data))
    struct.pack_into("<I", header, 334, zlib.crc32(data))
    return bytes(header) + data


def chain_ok(samples):
    return all(((b - a) & 255) == STEP for a, b in zip(samples, samples[1:]))


class Emu:
    def __init__(self, exe, work, rom):
        cfg = work / "config.cfg"
        cfg.write_text('ResidentBootloader=0\nSerialRoute="0"\nEspEmulationModel="0"\n', encoding="utf-8")
        with socket.socket() as probe:
            probe.bind(("127.0.0.1", 0))
            port = probe.getsockname()[1]
        self.log = (work / "emulator.log").open("w")
        self.proc = subprocess.Popen([str(exe), "--headless", "--unthrottled", "--paused", "--config", str(cfg),
                                      "--api-port", str(port), str(rom)], cwd=work, stdout=self.log, stderr=self.log,
                                     env=dict(os.environ, SDL_VIDEODRIVER="dummy", SDL_AUDIODRIVER="dummy"))
        self.api = CUzeBoxApi(port=port, timeout=30)
        self.api.wait_ready(20)

    def __call__(self, text):
        reply = self.api.command(text)
        assert reply.get("ok"), (text, reply)
        return reply

    def frames(self, n):
        self("RUN_FRAMES %d" % n)
        self.api.wait_run_complete(60)

    def close(self):
        try:
            self.api.command("QUIT")
        except Exception:
            pass
        self.api.close()
        try:
            self.proc.wait(5)
        except subprocess.TimeoutExpired:
            self.proc.kill()
            self.proc.wait()
        self.log.close()


def check_rate1(exe, work):
    rom = work / "dac1.uze"
    rom.write_bytes(dac_rom(1))
    emu = Emu(exe, work, rom)
    try:
        # The scope reports only samples that really exist.
        assert emu("AUDIO_SCOPE SOURCE 4096")["count"] == 0, "scope padded a fresh ring"
        assert emu("AUDIO_CAPTURE STATUS")["recording"] == 0
        assert "AUDIO_CAPTURE" in " ".join(emu("HELP")["commands"])
        emu.frames(3)
        st = emu("AUDIO_SCOPE STATUS")
        assert st["source_count"] == st["source_guest_total"] > 0, st  # Start-up frames vary in length
        # Larger scope reads than before (was 4096 / 1024 at most).
        emu.frames(40)
        assert emu("AUDIO_SCOPE SOURCE 100000")["count"] == 8192
        assert chain_ok(emu("AUDIO_SCOPE SOURCE 8192")["samples"])

        # One gapless capture over a long run, read back in pages.
        emu("AUDIO_CAPTURE START SOURCE 10")
        emu.frames(300)
        paused_count = emu("AUDIO_CAPTURE STATUS")["source_count"]
        emu("STEP_FRAME")
        emu.api.wait_run_complete(10)
        st = emu("AUDIO_CAPTURE STOP")
        assert st["recording"] == 0 and st["frame_count"] == 301, st
        per = paused_count // 300  # This ROM has no vertical sync: frames end on a timeout
        assert per > 200 and st["source_count"] == paused_count + per == 301 * per, (st, paused_count)
        assert st["source_rate"] == 15734 and st["rate_changes"] == 0, st
        hexed = emu.api.read_audio_capture("SOURCE")
        dec, pos = [], 0
        while True:
            r = emu("AUDIO_CAPTURE READ SOURCE %d" % pos)
            if not r["count"]:
                break
            dec += r["samples"]
            pos = r["next"]
        assert hexed == dec and len(dec) == st["source_count"], (len(hexed), len(dec))
        assert chain_ok(dec), "capture lost, repeated or padded a sample"
        rows = emu.api.read_audio_capture_frames()
        assert len(rows) == 301
        assert all(a[1] + a[2] == b[1] for a, b in zip(rows, rows[1:])), "frame table has a gap"
        assert [r[0] for r in rows] == list(range(rows[0][0], rows[0][0] + 301)), "frame numbers"
        assert all(r[2] == per and r[4] == 15734 for r in rows)
        # Stopped captures stay put while the emulator keeps running.
        emu.frames(10)
        assert emu("AUDIO_CAPTURE STATUS")["source_count"] == len(dec)

        stats = emu("AUDIO_CAPTURE STATS SOURCE")
        assert stats["count"] == len(dec) and stats["silent"] == 0, stats
        assert stats["changes"] == len(dec) - 1 and stats["first_change"] == 1, stats
        assert stats["min"] == min(dec) and stats["max"] == max(dec), stats
        part = emu("AUDIO_CAPTURE STATS SOURCE 262 262")
        assert part["count"] == 262 and part["start"] == 262, part

        wav = work / "source.wav"
        r = emu("AUDIO_CAPTURE SAVE SOURCE %s" % wav)
        assert r["count"] == len(dec) and r["rate"] == 15734, r
        with wave.open(str(wav)) as f:
            assert (f.getnchannels(), f.getsampwidth(), f.getframerate()) == (1, 1, 15734)
            assert list(f.readframes(f.getnframes())) == dec

        # Running out of room stops cleanly, still gapless.
        # (Room is sized for the 3x DAC rate, so at 1x the frame table fills first.)
        emu("AUDIO_CAPTURE START SOURCE 1")
        emu.frames(240)
        st = emu("AUDIO_CAPTURE STATUS")
        assert st["recording"] == 0 and (st["source_full"] or st["frames_full"]), st
        assert st["source_count"] <= st["source_capacity"], st
        assert st["source_count"] == st["frame_count"] * per, st
        assert chain_ok(emu.api.read_audio_capture("SOURCE"))

        # Errors and CLEAR
        for bad in ("AUDIO_CAPTURE START 0", "AUDIO_CAPTURE START 601", "AUDIO_CAPTURE START LOUD",
                    "AUDIO_CAPTURE READ", "AUDIO_CAPTURE READ SOURCE 0 10 OCT", "AUDIO_CAPTURE SAVE SOURCE"):
            assert not emu.api.command(bad).get("ok"), bad
        emu("AUDIO_CAPTURE CLEAR")
        st = emu("AUDIO_CAPTURE STATUS")
        assert st["source_capacity"] == 0 and st["source_count"] == 0, st
        assert not emu.api.command("AUDIO_CAPTURE SAVE SOURCE %s" % wav).get("ok")
        assert emu("AUDIO_CAPTURE READ SOURCE 0 10")["count"] == 0
    finally:
        emu.close()
    print("PASS: AUDIO_CAPTURE SOURCE gapless at 15734 Hz, READ/FRAMES/STATS/SAVE/full/CLEAR")


def check_rate3(exe, work):
    rom = work / "dac3.uze"
    rom.write_bytes(dac_rom(3))
    emu = Emu(exe, work, rom)
    try:
        emu.frames(5)  # Let the guest rate switch settle
        out_before = emu("AUDIO_SCOPE STATUS")["output_capture"]
        st = emu("AUDIO_CAPTURE START BOTH 5")
        assert st["source_armed"] and st["output_armed"] and st["output_rate"] > 0, st
        assert emu("AUDIO_SCOPE STATUS")["output_capture"] == 1  # START BOTH arms the scope output
        emu.frames(120)
        st = emu("AUDIO_CAPTURE STOP")
        assert emu("AUDIO_SCOPE STATUS")["output_capture"] == out_before, "STOP must restore the scope"
        src = emu.api.read_audio_capture("SOURCE")
        assert st["source_rate"] == 3 * 15734 and len(src) == st["source_count"], st
        assert chain_ok(src), "rate-3 capture lost a sample"
        rows = emu.api.read_audio_capture_frames()
        assert len(rows) == 120 and all(a[1] + a[2] == b[1] for a, b in zip(rows, rows[1:]))
        assert all(a[3] <= b[3] for a, b in zip(rows, rows[1:])), "output_start must not go backwards"
        out = emu.api.read_audio_capture("OUTPUT")
        assert len(out) == 2 * st["output_count"], (len(out), st)
        seconds = len(src) / (3.0 * 15734)
        assert abs(st["output_count"] - seconds * st["output_rate"]) < 0.01 * st["output_count"], st
        s = emu("AUDIO_CAPTURE STATS OUTPUT")
        assert s["count"] == st["output_count"] and s["silent"] == 0, s
        wav = work / "output.wav"
        emu("AUDIO_CAPTURE SAVE OUTPUT %s" % wav)
        with wave.open(str(wav)) as f:
            assert (f.getnchannels(), f.getsampwidth(), f.getframerate()) == (2, 2, st["output_rate"])
            frames = f.readframes(f.getnframes())
            assert list(struct.unpack("<%dh" % (len(frames) // 2), frames)) == out
        # The helper does the whole dance.
        quick = emu.api.capture_audio(30)
        rows = emu.api.read_audio_capture_frames()
        assert len(rows) == 30 and len(quick) == sum(r[2] for r in rows) and chain_ok(quick), len(quick)
    finally:
        emu.close()
    print("PASS: AUDIO_CAPTURE BOTH gapless at 47202 Hz, output frames, WAV, capture_audio helper")


def main():
    exe = pathlib.Path(sys.argv[1]).resolve()
    (ROOT / "_obj_").mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="audio-capture-", dir=ROOT / "_obj_") as temp:
        work = pathlib.Path(temp)
        check_rate1(exe, work)
        check_rate3(exe, work)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
