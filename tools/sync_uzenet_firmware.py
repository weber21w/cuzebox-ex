#!/usr/bin/env python3
"""Sync or check the vendored UzeNet portable firmware against an uzenet-main checkout.

The emulator carries two copies of the portable firmware core:
  third_party/uzenet/{src,include}   native build (pinned by snapshot.json)
  browser_firmware/{src,include}     emscripten build
Both must match uzenet-main's custom-firmware/{src,include} for the files they
carry. tools/test_uzenet.py only checks the copies against snapshot.json, so it
cannot see upstream moving on; this tool compares them with upstream itself.

  sync_uzenet_firmware.py --check UZENET_MAIN   report drift, exit 1 if any
  sync_uzenet_firmware.py UZENET_MAIN           copy upstream files in and
                                                refresh snapshot.json

UZENET_MAIN is the uzenet-main checkout (or its custom-firmware directory).
Only files the emulator already vendors are updated; new upstream files are
listed so they can be added deliberately.
"""
import argparse
import datetime
import hashlib
import json
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
VENDOR = ROOT / "third_party/uzenet"
BROWSER = ROOT / "browser_firmware"
FOLDERS = ("src", "include")


def lf(data):
    return data.replace(b"\r\n", b"\n")


def firmware_dir(path):
    path = Path(path).resolve()
    for candidate in (path / "custom-firmware", path):
        if (candidate / "src").is_dir() and (candidate / "include").is_dir():
            return candidate
    raise SystemExit(f"{path}: not an uzenet-main checkout (no custom-firmware/src)")


def upstream_commit(fw):
    try:
        return subprocess.check_output(["git", "-C", str(fw), "rev-parse", "HEAD"],
                                       text=True, stderr=subprocess.DEVNULL).strip()
    except (OSError, subprocess.CalledProcessError):
        return None


def vendored(copy_root):
    for folder in FOLDERS:
        base = copy_root / folder
        if base.is_dir():
            for p in sorted(base.iterdir()):
                if p.suffix in (".c", ".h"):
                    yield f"{folder}/{p.name}", p


def compare(fw):
    drift, missing = [], []
    for copy_root in (VENDOR, BROWSER):
        for rel, path in vendored(copy_root):
            up = fw / rel
            if not up.is_file():
                missing.append(path.relative_to(ROOT).as_posix())
            elif lf(path.read_bytes()) != lf(up.read_bytes()):
                drift.append((path, up))
    carried = {rel for rel, _ in vendored(VENDOR)} | {rel for rel, _ in vendored(BROWSER)}
    new = sorted(f"{folder}/{p.name}" for folder in FOLDERS for p in (fw / folder).iterdir()
                 if p.suffix in (".c", ".h") and f"{folder}/{p.name}" not in carried)
    return drift, missing, new


def refresh_snapshot(fw):
    snap_path = VENDOR / "snapshot.json"
    snap = json.loads(snap_path.read_text())
    snap["files"] = {rel: hashlib.sha256(lf(p.read_bytes())).hexdigest()
                     for rel, p in vendored(VENDOR)}
    snap["hash_format"] = "sha256-lf"
    snap["snapshot_date"] = datetime.date.today().isoformat()
    commit = upstream_commit(fw)
    if commit:
        snap["source_commit"] = commit
    snap_path.write_text(json.dumps(snap, indent=2) + "\n")


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("uzenet_main", help="uzenet-main checkout or its custom-firmware directory")
    ap.add_argument("--check", action="store_true", help="report drift only; exit 1 if any")
    args = ap.parse_args()
    fw = firmware_dir(args.uzenet_main)
    drift, missing, new = compare(fw)
    for path, _ in drift:
        print(f"{'DRIFT' if args.check else 'SYNC '} {path.relative_to(ROOT).as_posix()}")
    for name in missing:
        print(f"GONE  {name} (no longer upstream; remove it deliberately)")
    if args.check:
        for name in new:
            print(f"NEW   {name} (upstream only; not vendored)")
        print(f"{len(drift)} drifted, {len(missing)} gone upstream")
        return 1 if drift or missing else 0
    for path, up in drift:
        path.write_bytes(lf(up.read_bytes()))
    refresh_snapshot(fw)
    print(f"synced {len(drift)} file(s); snapshot.json refreshed")
    return 0


if __name__ == "__main__":
    sys.exit(main())
