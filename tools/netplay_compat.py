#!/usr/bin/env python3
"""Netplay compatibility key: which CUzeboxEX releases can play each other.

Two builds can play online only when they emulate identically. The key comes
from the sources that decide that, the console emulation and the rollback/save
state code. Builds with the same key pair in the lobby even when their release
names differ.

netplay_compat.h records two things:

- NETPLAY_COMPAT_SOURCE: a hash of those sources without their comments and
  layout, so a comment or a reformat changes nothing. CI checks it is current.
- NETPLAY_COMPAT_ID: the key. Normally it is a new one whenever the source
  hash changes. When a change cannot alter what a game sees, frame by frame
  (code only the host side runs, such as saving held SD files to the computer,
  or a message's text), --same-emulation keeps the key, so the new release
  still plays the one before. Say why: the reason goes in the header and the
  review. A wrong call is not silent: netplay fingerprints the machine every
  second, reports a desync and repairs it from the host's state.

    python3 tools/netplay_compat.py                      new key if the core changed
    python3 tools/netplay_compat.py --same-emulation WHY keep the key, record the source
    python3 tools/netplay_compat.py --check              fail if the header is out of date (CI)

The emulator adds NETPLAY_VERSION and its netplay feature flags to the key at
run time, so a change to the netplay wire format splits builds too. Raise
EPOCH below to split them for any other reason (for example a change in
main.c that alters timing or input handling between frames).
"""
import glob
import hashlib
import os
import re
import sys

EPOCH = 1

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
HEADER = "netplay_compat.h"
PATTERNS = [
    "cu_*.c", "cu_*.h", "types.h",
    "rollback.c", "rollback.h", "savestate.c", "savestate.h",
    "third_party/uzenet/src/*.c", "third_party/uzenet/include/*.h",
]
# C source pieces, in order: string and character literals (kept whole, so
# "/*" inside one is not a comment), comments, whitespace, runs of other
# characters, and any single character left (an unmatched quote).
TOKEN = re.compile(r'"(?:\\.|[^"\\\n])*"|\'(?:\\.|[^\'\\\n])*\'|/\*.*?\*/|//[^\n]*|\s+|[^\s"\'/]+|.', re.S)


def core_files():
    files = set()
    for pattern in PATTERNS:
        files.update(glob.glob(os.path.join(ROOT, pattern)))
    return sorted(os.path.relpath(f, ROOT).replace(os.sep, "/") for f in files)


WORD = set("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_.'\"")
OPS = set("+-*/%&|^<>=!#:")


def glued(a, b):
    """Whether removing the space between characters a and b could change the
    code: two words ("int a", "L \"s\"") or two operators ("a + +b")."""
    return (a in WORD and b in WORD) or (a in OPS and b in OPS)


def normalize(text):
    """C source without its comments or layout: a comment, spaces, tabs and
    line breaks are dropped, except one space where two tokens would otherwise
    run together, and the line break that ends a preprocessor directive.
    Strings keep their spaces."""
    # Lines of tokens, a comment counting as a space ("a/**/b" is "a b").
    lines, cur, space = [], [], False
    for tok in TOKEN.findall(text):
        if tok.startswith("//"):
            continue                       # its line break follows as its own token
        if tok.startswith("/*") or tok.isspace():
            space = True
            if "\n" in tok and not tok.startswith("/*"):
                lines.append(cur)
                cur = []
            continue
        if space and cur:
            cur.append(" ")
        space = False
        cur.append(tok)
    lines.append(cur)
    out = []

    def add(tok):
        if out and out[-1] == " " and not glued(out[-2][-1], tok[0]):
            out.pop()
        out.append(tok)

    directive = False
    for line in lines:
        if not line:
            continue
        if directive or line[0].startswith("#"):
            if out and out[-1] == " ":
                out.pop()
            if out and out[-1] != "\n":
                out.append("\n")
            for tok in line:
                add(tok)
            directive = line[-1].endswith("\\")  # continued on the next line
            out.append("\n")
        else:
            if out and out[-1] != "\n":
                out.append(" ")
            for tok in line:
                add(tok)
    if out and out[-1] == " ":
        out.pop()
    return "".join(out)


def source_hash():
    h = hashlib.sha256(("epoch %d\n" % EPOCH).encode())
    for name in core_files():
        with open(os.path.join(ROOT, name), "rb") as f:
            data = f.read().decode("utf-8", "replace")
        data = normalize(data).encode()
        h.update(("%s %d\n" % (name, len(data))).encode())
        h.update(data)
    return h.hexdigest()[:16]


def header_text(key, source, kept):
    notes = "".join(" *   %s\n" % k for k in kept)
    return (
        "/* Generated by tools/netplay_compat.py; do not edit. Run it again after\n"
        " * changing the emulation core (CI checks this). Builds with the same id\n"
        " * emulate identically, so the lobby pairs them across release names.\n"
        + (" * The id was kept across these changes (--same-emulation):\n" + notes if kept else "")
        + " */\n"
        "#ifndef NETPLAY_COMPAT_H\n"
        "#define NETPLAY_COMPAT_H\n"
        "#define NETPLAY_COMPAT_ID \"%s\"\n"
        "#define NETPLAY_COMPAT_SOURCE \"%s\"\n"
        "#endif\n" % (key, source)
    )


def read_header(path):
    """(text, key, source, kept reasons) of the current header, or Nones."""
    try:
        with open(path, "r", newline="") as f:
            text = f.read().replace("\r\n", "\n")
    except OSError:
        return None, None, None, []
    key = re.search(r'#define NETPLAY_COMPAT_ID "([0-9a-f]+)"', text)
    source = re.search(r'#define NETPLAY_COMPAT_SOURCE "([0-9a-f]+)"', text)
    kept = re.findall(r"^ \*   (.+)$", text, re.M)
    return text, key.group(1) if key else None, source.group(1) if source else None, kept


def main(argv):
    path = os.path.join(ROOT, HEADER)
    old_text, key, recorded, kept = read_header(path)
    source = source_hash()
    if "--check" in argv:
        if (key is None) or (recorded != source) or (old_text != header_text(key, recorded, kept)):
            print("FAIL: %s is out of date: the emulation core changed. Run\n"
                  "  python3 tools/netplay_compat.py                       for a new key (the safe choice), or\n"
                  "  python3 tools/netplay_compat.py --same-emulation WHY  if the change cannot alter what a game sees"
                  % HEADER)
            return 1
        print("OK: %s matches the emulation core (key %s)" % (HEADER, key))
        return 0
    if "--same-emulation" in argv:
        i = argv.index("--same-emulation")
        reason = " ".join(argv[i + 1:]).strip()
        if (not reason) or (key is None):
            print("--same-emulation needs the reason, and an existing key to keep")
            return 2
        reason = re.sub(r"\s+", " ", reason).replace("*/", "* /")
        if recorded != source:
            kept = kept + ["%s: %s" % (source[:8], reason)]
        text = header_text(key, source, kept)
    elif recorded == source and key is not None:
        text = header_text(key, source, kept)
    else:
        text = header_text(source[:8], source, [])
    if old_text != text:
        with open(path, "w", newline="\n") as f:
            f.write(text)
        print("wrote %s (key %s)" % (HEADER, re.search(r'ID "([0-9a-f]+)"', text).group(1)))
    else:
        print("%s is up to date" % HEADER)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
