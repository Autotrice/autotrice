#!/usr/bin/env python3
"""Move the rules tests' copies of the script-reading helpers onto tests/rules/test_helpers.h (#4655 slice 5).

A copy is replaced by a `using` when it is the same as the shared one apart from comments, white space and the names
of its local variables. A `supported()` that reads its script through a helper of its own (supportOf(), check())
counts when that helper builds the same sorcery. An unused supported() is deleted, as is a helper nothing reads any
more. `face()` / `faceOf()` become parseFace(). Anything else is left alone. Running it twice changes nothing.

    python scripts/rules_helpers_codemod.py            # rewrite tests/rules (and tests/rules/corpus)
    python scripts/rules_helpers_codemod.py --check    # change nothing; exit 1 if a file would change
    python scripts/rules_helpers_codemod.py --report   # also count the copies left alone
"""

import argparse
import collections
import pathlib
import re
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
TEST_DIR = ROOT / "tests" / "rules"
HEADER = "test_helpers.h"

FUNCTION_RE = re.compile(
    r"^((?:static |inline )*(?:const )?[\w:<>]+(?: [\w:<>]+)*[ \*&]+(\w+)\(([^;{]*?)\)\n\{\n.*?^\}\n)", re.M | re.S
)
LOCAL_RE = re.compile(
    r"\b(?:CardFace|QString|QStringList|FaceSupport|AbilitySupport|auto) [&*]?(\w+)\s*[;=:]"
    r"|\((?:const )?(?:char|QString|FaceSupport) [&*](\w+)"
    r"|, (?:const )?(?:char|QString) [&*](\w+)"
)


def normalise(function):
    """The function's tokens, without comments, `rules::`, storage words or the names of its variables."""
    text = re.sub(r"//[^\n]*", "", function).replace("rules::", "")
    name = re.search(r"(\w+)\(", text).group(1)
    renamed = {}
    for groups in LOCAL_RE.findall(text):
        for local in groups:
            if local and local != name:
                renamed.setdefault(local, f"v{len(renamed)}")
    out = []
    previous = ""
    for token in re.findall(r'"(?:\\.|[^"\\])*"|\'(?:\\.|[^\'\\])*\'|\w+|\S', text):
        if token in ("static", "inline"):
            continue
        out.append(token if previous == "." else renamed.get(token, token))
        previous = token
    return " ".join(out)


SORCERY = r"""
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:SP$ ") + QString::fromLatin1(ability) +
                         QLatin1Char('\n') + QString::fromLatin1(extra);
"""
PARAMS = '(const char *ability, const char *extra = "")'
RETURN_SUPPORTED = "    return s.abilities.size() == 1 && s.abilities[0].supported;\n"
FIRST_OF_TEXT = "    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);\n"


def function(head, body):
    return f"{head}\n{{\n{body}}}\n"


def shared_forms():
    """normalised copy -> (namespace, name in the header)"""
    forms = {
        function(f"bool supported{PARAMS}", SORCERY + FIRST_OF_TEXT + RETURN_SUPPORTED): ("", "supported"),
        function(
            f"AbilitySupport abilitySupport{PARAMS}",
            SORCERY + FIRST_OF_TEXT + "    return s.abilities.isEmpty() ? AbilitySupport() : s.abilities[0];\n",
        ): ("", "abilitySupport"),
        function(
            "QString reasonsOf(const FaceSupport &support)",
            '    if (support.abilities.isEmpty()) {\n        return QStringLiteral("<no ability>");\n    }\n'
            "    return support.abilities[0].reasons.join(QLatin1Char(','));\n",
        ): ("first_ability", "reasonsOf"),
        function(
            "QStringList reasonsOf(const char *line, const QMap<QString, QString> *svars = nullptr)",
            "    return checkAbilityLink(ScriptAbility::parse(QString::fromLatin1(line)), false, svars);\n",
        ): ("ability_link", "reasonsOf"),
    }
    for append in ("all.append(a.reasons)", "all << a.reasons", "all += a.reasons"):
        for loop in ("const auto &a", "const AbilitySupport &a"):
            forms[
                function(
                    "QStringList reasonsOf(const char *script)",
                    "    const FaceSupport s = checkSupport(CardScript::parse(QString::fromLatin1(script)).faces[0]);\n"
                    f"    QStringList all;\n    for ({loop} : s.abilities) {{\n        {append};\n    }}\n"
                    "    return all;\n",
                )
            ] = ("whole_script", "reasonsOf")
    return {normalise(source): target for source, target in forms.items()}


SHARED = shared_forms()
# supported() over the shared abilitySupport(), once that one is shared.
THROUGH_FIRST = normalise(function(f"bool supported{PARAMS}", "    return abilitySupport(ability, extra).supported;\n"))
# A helper that returns the support of the shared sorcery, and a supported() that reads it.
WRAPPER = normalise(
    function(f"FaceSupport WRAPPER{PARAMS}", SORCERY + "    return checkSupport(CardScript::parse(text).faces[0]);\n")
)
THROUGH_WRAPPER = normalise(
    function(f"bool supported{PARAMS}", "    const FaceSupport s = WRAPPER(ability, extra);\n" + RETURN_SUPPORTED)
)
FACE_HELPERS = {
    normalise(
        function(
            "CardFace NAME(const char *text)",
            "    return CardScript::parse(QString::fromUtf8(text)).faces.value(0);\n",
        )
    ),
    normalise(function("CardFace NAME(const QString &text)", "    return CardScript::parse(text).faces.value(0);\n")),
}


def uses(text, name):
    """How many times `name(` is called or declared, not counting members."""
    code = re.sub(r"//[^\n]*|\"(?:\\.|[^\"\\])*\"", '""', text)
    return len(re.findall(r"(?<![\w.>:])%s\b(?=\s*[(),])" % name, code))


def using(namespace, name):
    scope = f"{namespace}::" if namespace else ""
    return f"using rules_test::{scope}{name};\n"


def add_include(text):
    line = f'#include "{HEADER}"\n'
    if line in text:
        return text
    last = list(re.finditer(r"^#include [^\n]*\n", text, re.M))[-1]
    return text[: last.end()] + line + text[last.end() :]


def delete(text, function_text):
    return text.replace(function_text + "\n", "", 1) if function_text + "\n" in text else text.replace(function_text, "", 1)


def migrate(text):
    counts = collections.Counter()
    functions = {m.group(1): m.group(2) for m in FUNCTION_RE.finditer(text)}
    wrappers = {
        name
        for source, name in functions.items()
        if normalise(source.replace(f" {name}(", " WRAPPER(", 1)) == WRAPPER
    }
    orphans = set()
    shared_used = False
    for source, name in functions.items():
        form = normalise(source)
        target = SHARED.get(form)
        if name == "supported" and uses(text, name) == 1:
            orphans |= {other for other in functions.values() if other != name and uses(source, other)}
            text = delete(text, source)
            counts["unused supported deleted"] += 1
            continue
        if target is None and form == THROUGH_FIRST:
            if any(SHARED.get(normalise(other)) == ("", "abilitySupport") for other in functions):
                target = ("first_ability", "supported")
        if target is None:
            for wrapper in wrappers:
                if form == THROUGH_WRAPPER.replace(" WRAPPER ", f" {wrapper} "):
                    target = ("", "supported")
                    orphans.add(wrapper)
        if target is not None:
            text = text.replace(source, using(*target), 1)
            counts[f"shared {target[0] or 'rules_test'}::{target[1]}"] += 1
            shared_used = True
            continue
        if name in ("face", "faceOf") and normalise(source.replace(f" {name}(", " NAME(", 1)) in FACE_HELPERS:
            text = text.replace(source, using("", "parseFace"), 1)
            text = re.sub(r"(?<![\w.>:])(?<!CardFace )%s\(" % name, "parseFace(", text)
            counts[f"{name}() -> parseFace()"] += 1
            shared_used = True
    for source, name in functions.items():
        if name in orphans and source in text and uses(text, name) == 1:
            text = delete(text, source)
            counts[f"unused helper deleted"] += 1
    if shared_used:
        text = re.sub(r"^(using rules_test::[\w:]+;\n)(?:\s*\1)+", r"\1", text, flags=re.M)
        text = add_include(text)
    text = re.sub(r"^namespace\n\{\n\s*\} // namespace\n\n?", "", text, flags=re.M)
    return text, counts


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--check", action="store_true", help="change nothing; exit 1 if a file would change")
    parser.add_argument("--report", action="store_true", help="count the copies left alone")
    args = parser.parse_args()

    total = collections.Counter()
    left = collections.Counter()
    changed = 0
    for path in sorted([*TEST_DIR.glob("*.cpp"), *TEST_DIR.glob("corpus/*.cpp")]):
        with open(path, encoding="utf-8", newline="") as f:
            original = f.read()
        text = original.replace("\r\n", "\n")
        new, counts = migrate(text)
        total.update(counts)
        for match in FUNCTION_RE.finditer(new):
            if match.group(2) in ("supported", "reasonsOf", "parseFace", "abilitySupport"):
                left[match.group(2)] += 1
        if new != text:
            changed += 1
            if not args.check:
                if "\r\n" in original:
                    new = new.replace("\n", "\r\n")
                with open(path, "w", encoding="utf-8", newline="") as f:
                    f.write(new)
    print(f"{changed} files {'would change' if args.check else 'changed'}")
    for key, value in sorted(total.items()):
        print(f"  {key}: {value}")
    if args.report:
        print("own copies left:", dict(left))
    return 1 if args.check and changed else 0


if __name__ == "__main__":
    sys.exit(main())
