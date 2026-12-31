#!/usr/bin/env python3
"""Move movecard tests onto the shared test doubles in tests/movecard_tests/movecard_test_fixture.h (#4655).

Most tests in tests/movecard_tests/ paste the same LowestRng, QuietRng, QuietUserInterface and ScriptedServer into
their own unnamed namespace, and so do the fixture headers some of them share (*_fixture.h). For each such class
whose text is the same, byte for byte, as CANONICAL below, this replaces the class with `using movecard_test::<Name>;`
at the same place and includes the shared header. A class that differs in any way (an extra member, a client that
keeps what it is sent) is left alone, so a test that needs something else keeps it.

Running it again changes nothing. A new test written with the old copy still builds; running this moves it too.

    python scripts/movecard_fixture_codemod.py            # rewrite the files
    python scripts/movecard_fixture_codemod.py --check    # list what it would change, exit 1 if anything
    python scripts/movecard_fixture_codemod.py --report   # also count the copies it leaves alone, by class

Skipped: files with two copies of a class, tests not built with the standard movecard libraries (their names are on
the REMOVE_ITEM line of tests/movecard_tests/CMakeLists.txt, which this reads), timed tests (a time limit must not
depend on code compiled elsewhere), files git stores with CRLF line endings, and files given with --skip.
"""

import argparse
import collections
import pathlib
import re
import subprocess
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
TEST_DIR = ROOT / "tests" / "movecard_tests"
HEADER = "movecard_test_fixture.h"
INCLUDE = f'#include "{HEADER}"\n'

_RNG = """\
class {name} : public RNG_Abstract
{{
public:
    unsigned int rand(int min, int) override
    {{
        return static_cast<unsigned int>(min);
    }}
}};
"""

CANONICAL = {
    "LowestRng": _RNG.format(name="LowestRng"),
    "QuietRng": _RNG.format(name="QuietRng"),
    "QuietUserInterface": """\
class QuietUserInterface : public Server_AbstractUserInterface
{
public:
    QuietUserInterface(Server *_server, const ServerInfo_User &_userInfo) : Server_AbstractUserInterface(_server)
    {
        setUserInfo(_userInfo);
    }
    int getLastCommandTime() const override
    {
        return 0;
    }
    bool addSaidMessageSize(int) override
    {
        return true;
    }
    void sendProtocolItem(const Response &) override
    {
    }
    void sendProtocolItem(const SessionEvent &) override
    {
    }
    void sendProtocolItem(const GameEventContainer &) override
    {
    }
    void sendProtocolItem(const RoomEvent &) override
    {
    }
};
""",
    "ScriptedServer": """\
class ScriptedServer : public FakeServer
{
public:
    rules::CardScriptLibrary library;
    const rules::CardScriptLibrary *getCardScriptLibrary() const override
    {
        return &library;
    }
};
""",
}

# A class definition at the start of a line, up to the first `};` at the start of a line.
CLASS_RE = {name: re.compile(r"^class %s\b[^\n]*\n\{\n.*?^\};\n" % name, re.M | re.S) for name in CANONICAL}
TIMED_RE = re.compile(r"(_perf_test|_performance_test|benchmark[a-z_]*)\.cpp$")


def nonstandard_tests():
    """Test names on the REMOVE_ITEM line: built with their own sources or libraries, not the fixture library."""
    text = (TEST_DIR / "CMakeLists.txt").read_text(encoding="utf-8")
    match = re.search(r"list\(REMOVE_ITEM MOVECARD_STANDARD_TESTS([^)]*)\)", text)
    return set(match.group(1).split()) if match else set()


def stored_with_crlf():
    """Files git stores with CRLF (or mixed) endings. Writing them back as LF would rewrite every line."""
    try:
        out = subprocess.run(["git", "ls-files", "--eol", "--", str(TEST_DIR)], cwd=ROOT, capture_output=True,
                             text=True, check=True).stdout
    except (OSError, subprocess.CalledProcessError):
        return None
    return {pathlib.Path(line.split("\t", 1)[1]).name for line in out.splitlines() if not line.startswith("i/lf")}


def add_include(text):
    """Put the include in the file's block of quoted includes, in the order clang-format sorts them."""
    if INCLUDE in text:
        return text
    lines = text.splitlines(keepends=True)
    quoted = [i for i, line in enumerate(lines) if line.startswith('#include "')]
    if not quoted:
        raise ValueError("no quoted includes")
    first = quoted[0]
    last = first
    while last + 1 < len(lines) and lines[last + 1].startswith('#include "'):
        last += 1
    at = last + 1
    for i in range(first, last + 1):
        if lines[i] > INCLUDE:
            at = i
            break
    lines.insert(at, INCLUDE)
    return "".join(lines)


def migrate(text):
    """The new text and the classes moved, or (text, []) when nothing is moved."""
    moved = []
    for name, canonical in CANONICAL.items():
        copies = CLASS_RE[name].findall(text)
        if len(copies) != 1 or copies[0] != canonical:
            continue
        text = text.replace(canonical, f"using movecard_test::{name};\n", 1)
        moved.append(name)
    if moved:
        text = add_include(text)
    return text, moved


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--check", action="store_true", help="change nothing; exit 1 if a file would change")
    parser.add_argument("--report", action="store_true", help="count the copies left alone")
    parser.add_argument("--skip", nargs="*", default=[], help="file names to leave alone (e.g. ones open PRs change)")
    parser.add_argument("files", nargs="*", help="only these files (default: every *_test.cpp and *_fixture.h in movecard_tests)")
    args = parser.parse_args()

    skip = set(args.skip) | {f"{name}.cpp" for name in nonstandard_tests()}
    files = [pathlib.Path(f) for f in args.files] or sorted(
        [*TEST_DIR.glob("*_test.cpp"), *(h for h in TEST_DIR.glob("*_fixture.h") if h.name != HEADER)]
    )
    crlf_files = stored_with_crlf()
    changed = 0
    moved_count = collections.Counter()
    left = collections.Counter()
    for path in files:
        if path.name in skip or TIMED_RE.search(path.name):
            continue
        with open(path, encoding="utf-8", newline="") as f:
            text = f.read()
        # Git stores these files with LF, though a checkout may have CRLF: compare and write LF. A file git stores with
        # CRLF is left alone (or every CRLF file, without git).
        if "\r\n" in text and (crlf_files is None or path.name in crlf_files):
            print(f"{path.name}: stored with CRLF line endings, skipped", file=sys.stderr)
            continue
        text = text.replace("\r\n", "\n")
        new, moved = migrate(text)
        for name in CANONICAL:
            if name not in moved and CLASS_RE[name].search(new):
                left[name] += 1
        if not moved:
            continue
        changed += 1
        moved_count.update(moved)
        if args.check:
            print(f"{path.name}: {', '.join(moved)}")
        else:
            with open(path, "w", encoding="utf-8", newline="") as f:
                f.write(new)

    verb = "would change" if args.check else "changed"
    print(f"{verb} {changed} files: " + ", ".join(f"{n} {moved_count[n]}" for n in CANONICAL), file=sys.stderr)
    if args.report:
        print("copies left (they differ from the shared class): " + ", ".join(f"{n} {left[n]}" for n in CANONICAL),
              file=sys.stderr)
    return 1 if args.check and changed else 0


if __name__ == "__main__":
    sys.exit(main())
