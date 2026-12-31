#!/usr/bin/env python3
"""Build the portable firmware and exercise the emulator's UART/GPIO adapter."""
import argparse
import os
import hashlib
import json
from pathlib import Path
import shutil
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--sanitize', action='store_true',
                        help='Run adapter and portable tests under ASan/UBSan')
    args = parser.parse_args()
    vendor = ROOT / "third_party/uzenet"
    snapshot = json.loads((vendor / "snapshot.json").read_text())
    included = {p.relative_to(vendor).as_posix()
                for folder in ("src", "include") for p in (vendor / folder).iterdir()
                if p.suffix in (".c", ".h")}
    assert included == set(snapshot["files"]), "unpinned or missing portable firmware source"
    for name, digest in snapshot["files"].items():
        data = (vendor / name).read_bytes()
        if snapshot.get("hash_format") == "sha256-lf":
            data = data.replace(b"\r\n", b"\n")
        assert hashlib.sha256(data).hexdigest() == digest, name
    cc = shutil.which("cc") or shutil.which("gcc")
    if not cc:
        raise SystemExit("A native C compiler is required")
    with tempfile.TemporaryDirectory(prefix="cuzebox-uzenet-") as tmp:
        work = Path(tmp)
        sources = sorted((vendor / "src").glob("*.c"))
        common = [cc, "-std=gnu17", "-O2", "-Wall", "-Wextra", "-DENABLE_UZENET=1",
                  "-DENABLE_ESP=1", "-DCOPROC_MODEL_CYCLES=1", "-I"+str(ROOT), "-I"+str(vendor/"include")]
        if args.sanitize:
            common += ['-g', '-O1', '-fsanitize=address,undefined',
                       '-fno-omit-frame-pointer', '-fno-pie', '-no-pie']
        env = dict(os.environ)
        if args.sanitize:
            env.update(ASAN_OPTIONS='detect_leaks=1:halt_on_error=1',
                       UBSAN_OPTIONS='halt_on_error=1:print_stacktrace=1')
        sdl = subprocess.check_output(["pkg-config", "--cflags", "sdl2"], text=True).split()
        # The emulator build always has the module flash model (ENABLE_ESP_ROM);
        # the plain variants cover the RAM fallback of the coprocessor region.
        for tls, rom in ((False, False), (True, False), (False, True), (True, True)):
            exe = work / ("adapter" + ("-tls" if tls else "") + ("-rom" if rom else ""))
            subprocess.run(common + sdl + (["-DENABLE_OPENSSL=1"] if tls else []) +
                           (["-DENABLE_ESP_ROM=1"] if rom else []) +
                           [str(ROOT/"tests/uzenet/adapter_regression.c")] +
                           ([str(ROOT/"cu_esp_rom.c")] if rom else []) +
                           [str(p) for p in sources] + (["-lcrypto", "-lssl"] if tls else []) +
                           ["-o", str(exe)], check=True)
            subprocess.run([str(exe)], cwd=work, env=env, check=True)
        fixtures = ROOT/'tests/uzenet/portable'
        relay = ['un_relay', 'un_client', 'un_direct', 'un_pace', 'un_oob']
        gameplay = relay + ['un_wire', 'un_game']
        cases = [('boot_pace', ['un_boot_pace'], False),
                 ('boot_stream', ['un_boot_stream'], False),
                 ('direct', relay, True), ('pace', gameplay, True),
                 ('uv3', relay + ['un_room_core', 'un_voice_core'], True),
                 ('endpoint', gameplay + ['un_endpoint', 'un_services', 'un_scores'], True)]
        for name, modules, crypto in cases:
            exe = work/('portable-'+name)
            command = common + [str(fixtures/('test_'+name+'.c'))]
            command += [str(vendor/'src'/(module+'.c')) for module in modules]
            if crypto:
                command += [str(fixtures/'relay_crypto.c'), '-lcrypto']
            subprocess.run(command + ['-o', str(exe)], check=True)
            subprocess.run([str(exe)], cwd=work, env=env, check=True)
    print("PASS: pinned firmware hashes, adapter with/without TLS and the module flash model, portable route/pacing/endpoint/boot regressions" +
          (" under ASan/UBSan" if args.sanitize else ""))


if __name__ == "__main__":
    main()
