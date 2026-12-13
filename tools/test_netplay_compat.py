#!/usr/bin/env python3
"""tools/netplay_compat.py: what changes the netplay key, and keeping it."""
import contextlib
import io
import os
from pathlib import Path
import re
import sys
import tempfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import netplay_compat as nc  # noqa: E402

fails = 0


def check(cond, what):
    global fails
    if not cond:
        print("FAIL:", what)
        fails += 1


n = nc.normalize
# Comments, indentation, trailing spaces and blank lines do not matter.
check(n("int a;\n") == n("  int a; /* note */\n\n// more\n"), "comments and layout ignored")
check(n("int\ta  =  1;") == n("int a = 1;"), "runs of spaces are one space")
check(n("x = 1; /* a\nb */ y = 2;") == n("x = 1;\ny = 2;"), "multi-line comment is a space")
check(n("int f(void){ return 1; }") == n("int f(void)\n{\n\treturn 1;\n}\n"), "line breaks in code are spaces")
check(n("#define A(x) (x) \\\n  + 1\nint b;") != n("#define A(x) (x) \\\n  + 1 int b;"), "a continued directive ends at its last line")
# Different code stays different.
check(n("a + +b") != n("a ++b"), "a space between tokens is kept")
check(n("x = 1;") != n("x = 2;"), "code change")
check(n('s = "/* not a comment */";') != n("s = ;"), "comment marks inside a string are code")
check(n('s = "a  b";') != n('s = "a b";'), "spaces inside a string are code")
check(n("c = '/';") != n("c = '*';"), "character literals are code")
check(n("#define A 1\nint b;") != n("#define A 1 int b;"), "a directive still ends at its line break")
check(n("x = \"unclosed;\ny") != n("x = unclosed;\ny"), "an unmatched quote is not dropped")


def run(*args):
    out = io.StringIO()
    with contextlib.redirect_stdout(out):
        rc = nc.main(list(args))
    return rc, out.getvalue()


with tempfile.TemporaryDirectory(prefix="netplay-compat-") as tmp:
    nc.ROOT = tmp
    core = Path(tmp) / "cu_core.c"
    header = Path(tmp) / nc.HEADER
    core.write_text("int step(int a){ return a + 1; }\n")
    check(run("--check")[0] == 1, "no header fails the check")
    run()
    key = re.search(r'ID "(\w+)"', header.read_text()).group(1)
    check(run("--check")[0] == 0, "fresh header passes")

    core.write_text("/* Adds one. */\nint step(int a){\n    return a + 1; // next\n}\n")
    check(run("--check")[0] == 0, "a comment and reformat keep the header current")

    core.write_text("int step(int a){ return a + 2; }\n")
    rc, out = run("--check")
    check(rc == 1 and "--same-emulation" in out, "a code change fails and names both choices")
    check(run("--same-emulation")[0] == 2, "--same-emulation needs a reason")
    run("--same-emulation", "only", "*/", "host-side code")
    text = header.read_text()
    check(re.search(r'ID "(\w+)"', text).group(1) == key, "--same-emulation keeps the key")
    check("only * / host-side code" in text and text.count("*/") == 1, "the reason is recorded and cannot end the comment")
    check(run("--check")[0] == 0, "kept key passes the check")

    core.write_text("int step(int a){ return a + 3; }\n")
    run()
    text = header.read_text()
    check(re.search(r'ID "(\w+)"', text).group(1) != key, "a plain run after a code change makes a new key")
    check("kept across" not in text, "a new key starts with no kept changes")
    check(run("--check")[0] == 0, "new key passes the check")

    header.write_text(text.replace('#define NETPLAY_COMPAT_ID', '#define  NETPLAY_COMPAT_ID'))
    check(run("--check")[0] == 1, "a hand-edited header fails")

if fails:
    print("netplay_compat: %d FAILED" % fails)
    sys.exit(1)
print("netplay_compat: PASS")
