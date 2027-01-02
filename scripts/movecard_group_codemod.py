#!/usr/bin/env python3
"""Make movecard tests safe to link into one grouped program (#4729).

Every tests/movecard_tests/*_test.cpp is built into a grouped program (tests/CMakeLists.txt,
cockatrice_add_grouped_tests), so a test file must not define what another one also defines. This deletes a file's own
`RNG_Abstract *rng` (movecard_rng.cpp has the one definition) and a `main()` that only runs GoogleTest (gtest_main
provides it).

It also reports, without changing them, the definitions outside an unnamed namespace that another file of the same
program could clash with (a class, a struct, an enum, a function that isn't inline, a variable that isn't const),
namespace-scope variables whose initializer runs a function (static registration), and any other `main()`.

Running it again changes nothing.

    python scripts/movecard_group_codemod.py            # rewrite the files, list what is left to do by hand
    python scripts/movecard_group_codemod.py --check    # list what it would change or report, exit 1 if anything
    python scripts/movecard_group_codemod.py --report   # also count the files it would change, by kind

Skipped: tests not built with the standard movecard libraries (their names are on the REMOVE_ITEM line of
tests/movecard_tests/CMakeLists.txt, which this reads) and timed tests, which stay programs of their own.
"""

import argparse
import collections
import pathlib
import re
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
TEST_DIR = ROOT / "tests" / "movecard_tests"
TIMED_RE = re.compile(r"(_perf_test|_performance_test|benchmark[a-z_]*)\.cpp$")
NOTE = "// RNG_Abstract *rng is provided by movecard_rng.cpp (every grouped movecard test links it)."
RNG_RE = re.compile(r"^RNG_Abstract \*rng(?: = nullptr)?;[ \t]*(?://[ \t]*(?P<comment>.*?))?[ \t]*$", re.M)
# The parts of an old comment on the definition that say what the test does with `rng`.
USE_RE = re.compile(r"(?:the fixture\b|nothing here\b).*$")
MAIN_RE = re.compile(r"^int[ \t]+main[ \t]*\([^)]*\)\s*\{(?P<body>[^{}]*)\}[ \t]*\n?", re.M)
GTEST_MAIN = "::testing::InitGoogleTest(&argc,argv);returnRUN_ALL_TESTS();"
COMMENT_RE = re.compile(r"//[^\n]*|/\*.*?\*/", re.S)
# Comments, and the literals whose braces and semicolons the scan must not see.
BLANK_RE = re.compile(
    r"""//[^\n]*|/\*.*?\*/|R"(?P<delim>[^\s()\\]*)\(.*?\)(?P=delim)"|"(?:\\.|[^"\\\n])*"|(?<![0-9a-fA-F])'(?:\\.|[^'\\\n])+'""",
    re.S,
)


def skipped_names():
    text = (TEST_DIR / "CMakeLists.txt").read_text(encoding="utf-8")
    match = re.search(r"list\(\s*REMOVE_ITEM\s+MOVECARD_STANDARD_TESTS\s+([^)]*)\)", text)
    if not match:
        sys.exit("movecard_group_codemod: no REMOVE_ITEM line in tests/movecard_tests/CMakeLists.txt")
    return set(match.group(1).split())


def rng_note(match):
    use = USE_RE.search(match.group("comment") or "")
    return f"{NOTE[:-1]}; {use.group(0).rstrip('.')}." if use else NOTE


def rewrite(text):
    """`text` without its `rng` definition and its GoogleTest-only main(), and what was done."""
    done = []
    text, count = RNG_RE.subn(rng_note, text)
    if count:
        done.append("rng")

    def drop_main(match):
        if "".join(COMMENT_RE.sub("", match.group("body")).split()) != GTEST_MAIN:
            return match.group(0)
        done.append("main")
        return ""

    new = MAIN_RE.sub(drop_main, text)
    if new != text:
        text = new.rstrip("\n") + "\n" if not new.endswith("}\n") else new
        text = re.sub(r"\n{3,}", "\n\n", text)
    return text, done


def blank(text):
    """`text` with comments and literals blanked and preprocessor lines removed, newlines kept."""
    text = BLANK_RE.sub(lambda m: ('""' if m.group(0)[0] in "\"'R" else "") + "\n" * m.group(0).count("\n"), text)
    return re.sub(r"^[ \t]*#(?:[^\n]*\\\n)*[^\n]*", lambda m: "\n" * m.group(0).count("\n"), text, flags=re.M)


def statements(code):
    """(offset, statement, in an unnamed namespace, has a body) for each declaration at namespace scope."""
    namespaces = []  # True for each unnamed one
    start = 0
    i = 0
    while i < len(code):
        char = code[i]
        head = code[start:i].strip()
        if char == ";":
            if head:
                yield start, head, any(namespaces), False
            start = i + 1
        elif char == "{":
            namespace = re.fullmatch(r'(?:inline\s+)?namespace(\s+[\w:]+)?|extern\s*""', head)
            if namespace:
                namespaces.append(head == "namespace")
                start = i + 1
            else:
                depth = 1
                j = i + 1
                while j < len(code) and depth:
                    depth += {"{": 1, "}": -1}.get(code[j], 0)
                    j += 1
                # A function body ends its statement; a class or an initializer goes on to its `;`.
                if re.search(r"\)\s*(?:const\s*|noexcept\s*|override\s*|->\s*[\w:<>]+\s*)*$", head) and not re.search(
                    r"=", head.split("(")[0]
                ):
                    yield start, head, any(namespaces), True
                    start = j
                i = j
                continue
        elif char == "}":
            if namespaces:
                namespaces.pop()
            start = i + 1
        i += 1


STATIC_REG_RE = re.compile(r"(^|[=(,{])\s*\[|AddGlobalTestEnvironment|\b\w*[Rr]egister\w*\s*(<[^>]*>)?\(")
ELABORATED_VAR_RE = re.compile(
    r"^(?:class|struct|union|enum\s+(?:class|struct)|enum(?!\s+(?:class|struct)\b))"
    r"\s+[\w:]+(?:\s+[*&]*|\s*[*&]+\s*)(?!final\b)[\w:]+\s*(?:=.*)?$"
)


def matching_brace(text, open_idx):
    depth = 0
    for idx in range(open_idx, len(text)):
        if text[idx] == "{":
            depth += 1
        elif text[idx] == "}":
            depth -= 1
            if depth == 0:
                return idx
    return -1


def problem(head, unnamed, has_body):
    """Why this namespace-scope declaration can clash or runs code at start-up, or None."""
    head = " ".join(head.split())
    if re.match(r"(?:[A-Z_]*TEST[A-Z_]*|INSTANTIATE_\w+|Q_DECLARE_METATYPE)\s*\(", head):
        return None
    if re.match(r"(using|typedef|template|static_assert|namespace)\b", head):
        return None
    if re.match(r"(class|struct|enum(\s+class)?|union)\s+[\w:]+$", head):
        return None  # forward declaration
    brace = head.find("{")
    declarator = head if brace < 0 else head[:brace]
    if re.match(r"(class|struct|union|enum)\b", head) and "(" not in declarator.split("final")[0]:
        if brace >= 0 and not ELABORATED_VAR_RE.match(declarator):
            end = matching_brace(head, brace)
            tail = head[end + 1 :].strip() if end >= 0 else ""
            if tail and STATIC_REG_RE.search(tail):
                return "static registration"
            return None if unnamed else "type"
        if brace < 0 and not ELABORATED_VAR_RE.match(declarator):
            return None if unnamed else "type"
    name_part, _, initializer = declarator.partition("=")
    if brace >= 0 and not initializer.strip() and "(" not in name_part:
        initializer = head[brace:]
    words = name_part.split("(")[0]
    if initializer and STATIC_REG_RE.search(initializer):
        return "static registration"
    if unnamed or re.search(r"\b(static|inline|constexpr|extern)\b", words):
        return None
    if "(" in name_part and not initializer:
        return "function" if has_body else None  # without a body it only declares
    if re.search(r"(^|\s)const\s+[\w:]+(<.*>)?\s*(\[[^\]]*\])?$", words.strip()) or re.search(r"\*\s*const\s+\w+", words):
        return None
    return "variable"


def report(text):
    code = blank(text)
    out = []
    for start, head, unnamed, has_body in statements(code):
        why = problem(head, unnamed, has_body)
        if why:
            line = code.count("\n", 0, start + len(code[start:]) - len(code[start:].lstrip())) + 1
            out.append((line, why, " ".join(head.split())[:100]))
    for match in MAIN_RE.finditer(text):
        if "".join(COMMENT_RE.sub("", match.group("body")).split()) != GTEST_MAIN:
            out.append((text.count("\n", 0, match.start()) + 1, "main", "a main() that does more than run GoogleTest"))
    return out


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n", 1)[0])
    parser.add_argument("--check", action="store_true", help="change nothing; exit 1 if anything would change")
    parser.add_argument("--report", action="store_true", help="also count the files changed, by kind")
    args = parser.parse_args()

    skipped = skipped_names()
    counts = collections.Counter()
    changed = left = 0
    for path in sorted(TEST_DIR.glob("*_test.cpp")):
        if path.stem in skipped or TIMED_RE.search(path.name):
            continue
        with path.open(encoding="utf-8", newline="") as handle:
            raw = handle.read()
        crlf = "\r\n" in raw
        text = raw.replace("\r\n", "\n")
        new, done = rewrite(text)
        name = path.relative_to(ROOT).as_posix()
        if new != text:
            changed += 1
            counts.update(done)
            if args.check:
                print(f"would change {name} ({', '.join(done)})")
            else:
                with path.open("w", encoding="utf-8", newline="") as handle:
                    handle.write(new.replace("\n", "\r\n") if crlf else new)
        for line, why, what in report(new):
            left += 1
            print(f"{name}:{line}: {why}: {what}")

    print(f"{changed} files {'to change' if args.check else 'changed'}, {left} definitions to fix by hand")
    if args.report:
        for kind, count in sorted(counts.items()):
            print(f"  {kind}: {count}")
    return 1 if args.check and (changed or left) else 0


if __name__ == "__main__":
    sys.exit(main())
