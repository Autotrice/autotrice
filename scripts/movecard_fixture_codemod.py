#!/usr/bin/env python3
"""Move movecard tests onto the shared test doubles in tests/movecard_tests/movecard_test_fixture.h (#4655).

Most tests in tests/movecard_tests/ paste the same LowestRng, QuietRng, QuietUserInterface and ScriptedServer into
their own unnamed namespace, and so do the fixture headers some of them share (*_fixture.h). For each such class
that is the same as one of VARIANTS below, this replaces the class with `using movecard_test::<Name>;` (or
`using <Local> = movecard_test::<Name>;` when the test calls it something else) at the same place and includes the
shared header. "The same" ignores comments, white space, and the names of the parameters and of the class. A class
that differs in any other way (another member, another body) is left alone, so a test that needs something else
keeps it.

Running it again changes nothing. A new test written with the old copy still builds; running this moves it too.

    python scripts/movecard_fixture_codemod.py            # rewrite the files
    python scripts/movecard_fixture_codemod.py --check    # list what it would change, exit 1 if anything
    python scripts/movecard_fixture_codemod.py --report   # also count the copies it leaves alone, by class

Skipped: files with two copies of a class, tests not built with the standard movecard libraries (their names are on
the REMOVE_ITEM line of tests/movecard_tests/CMakeLists.txt, which this reads), timed tests (a time limit must not
depend on code compiled elsewhere), and files given with --skip.
"""

import argparse
import collections
import difflib
import pathlib
import re
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
TEST_DIR = ROOT / "tests" / "movecard_tests"
HEADER = "movecard_test_fixture.h"
INCLUDE = f'#include "{HEADER}"\n'

def _rng(members="", body="        return static_cast<unsigned int>(min);\n"):
    return (
        "class X : public RNG_Abstract\n{\npublic:\n" + members +
        "    unsigned int rand(int min, int) override\n    {\n" + body + "    }\n};\n"
    )


def _ui(on_events="", members="", events_param="const GameEventContainer &"):
    return """\
class X : public Server_AbstractUserInterface
{
public:
    X(Server *_server, const ServerInfo_User &_userInfo) : Server_AbstractUserInterface(_server)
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
    void sendProtocolItem(%s) override
    {
%s    }
%s    void sendProtocolItem(const RoomEvent &) override
    {
    }
};
""" % (events_param, on_events, members)


def _server(before="", after="", extra="", library="rules::CardScriptLibrary", result="return &library;"):
    return (
        "class X : public FakeServer\n{\npublic:\n" + extra + "    " + library + " library;\n" + before +
        "    const rules::CardScriptLibrary *getCardScriptLibrary() const override\n    {\n        " + result +
        "\n    }\n" + after + "};\n"
    )


def _timeout(seconds):
    return "    int getPromptTimeoutSeconds() const override\n    {\n        return %d;\n    }\n" % seconds


_EACH_EVENT = "for (const GameEvent &event : p.event_list()) {\n%s}\n"
_NOTICE = "if (event.HasExtension(Event_GameLogNotice::ext)) {\n%s}\n"
_APPEND_NOTICE = "notices.append(event.GetExtension(Event_GameLogNotice::ext).notice_type());\n"
_EVENTS = "const GameEventContainer &p"

_NOTICES = [_ui(_EACH_EVENT % (_NOTICE % _APPEND_NOTICE), members, _EVENTS) for members in ["    QList<int> notices;\n"]]
_REFUSALS = [
    _ui(
        _EACH_EVENT % (_NOTICE % (
            "const Event_GameLogNotice &notice = event.GetExtension(Event_GameLogNotice::ext);\n"
            "notices.append(notice.notice_type());\n"
            "if (notice.notice_type() == Event_GameLogNotice::RESOLVE_REFUSED) {\n"
            "refusals.append(QString::fromStdString(notice.reason()));\n}\n"
        )),
        "    QList<int> notices;\n    QStringList refusals;\n",
        _EVENTS,
    )
]
_REVEALS = [
    _ui(
        _EACH_EVENT % (
            "if (event.HasExtension(Event_RevealCards::ext)) {\n"
            "const auto &reveal = event.GetExtension(Event_RevealCards::ext);\n"
            "reveals.append({event.player_id(), reveal.cards_size()});\n}\n" + _NOTICE % _APPEND_NOTICE
        ),
        "    QList<int> notices;\n    QList<std::pair<int, int>> reveals;\n",
        _EVENTS,
    )
]


def _keeps(member):
    return [_ui(_EACH_EVENT % ("%s.append(event);\n" % member), "    QList<GameEvent> %s;\n" % member, _EVENTS)]


_HAS_LIBRARY = "    bool hasLibrary = true;\n"
_USING_ADD_ROOM = "    using Server::addRoom;\n"
_OR_NULL = "return hasLibrary ? &library : nullptr;"

# The shared class (as written after `using movecard_test::`) and the class texts it replaces.
VARIANTS = {
    "LowestRng": [("LowestRng", _rng())],
    "CountingRng": [
        ("CountingRng", _rng("    int calls = 0;\n", "        ++calls;\n        return static_cast<unsigned int>(min);\n"))
    ],
    "QueuedRng": [
        ("QueuedRng", _rng(
            "    std::deque<int> queue;\n",
            "if (queue.empty()) {\nreturn static_cast<unsigned int>(min);\n}\n"
            "const int next = queue.front();\nqueue.pop_front();\nreturn static_cast<unsigned int>(next);\n",
        ))
    ],
    "ListQueuedRng": [
        ("ListQueuedRng", _rng(
            "    QList<unsigned int> queued;\n",
            "return queued.isEmpty() ? static_cast<unsigned int>(min) : queued.takeFirst();\n",
        ))
    ],
    "QuietUserInterface": [("QuietUserInterface", _ui())],
    "NoticeRecordingUserInterface": [("NoticeRecordingUserInterface", t) for t in _NOTICES],
    "RefusalRecordingUserInterface": [("RefusalRecordingUserInterface", t) for t in _REFUSALS],
    "RevealRecordingUserInterface": [("RevealRecordingUserInterface", t) for t in _REVEALS],
    "SeenEventsUserInterface": [("SeenEventsUserInterface", t) for t in _keeps("seen")],
    "SentEventsUserInterface": [("SentEventsUserInterface", t) for t in _keeps("sent")],
    "ScriptedServer": [
        ("ScriptedServer", _server(library=library, **shape))
        for library in ("rules::CardScriptLibrary", "CardScriptLibrary")
        for shape in (
            {},
            {"extra": _USING_ADD_ROOM},
            {"before": _HAS_LIBRARY, "result": _OR_NULL},
            {"before": _HAS_LIBRARY, "result": _OR_NULL, "extra": _USING_ADD_ROOM},
        )
    ],
}
for _seconds in (1, 3, 5):
    VARIANTS["PromptTimeoutScriptedServer<%d>" % _seconds] = [
        ("PromptTimeoutScriptedServer", _server(**shape))
        for shape in (
            {"before": _timeout(_seconds)},
            {"after": _timeout(_seconds)},
            {"before": _HAS_LIBRARY + _timeout(_seconds), "result": _OR_NULL},
            {"before": _HAS_LIBRARY, "after": _timeout(_seconds), "result": _OR_NULL},
        )
    ]

# The test double names a test file may define, and the shared class its plain copy becomes.
NAMES = ("LowestRng", "QuietRng", "QuietUserInterface", "ScriptedServer")

# A class definition at the start of a line, up to the first `};` at the start of a line.
CLASS_RE = {name: re.compile(r"^class %s\b[^\n]*\n\{\n.*?^\};\n" % name, re.M | re.S) for name in NAMES}
TIMED_RE = re.compile(r"(_perf_test|_performance_test|benchmark[a-z_]*)\.cpp$")


def nonstandard_tests():
    """Test names on the REMOVE_ITEM line: built with their own sources or libraries, not the fixture library."""
    text = (TEST_DIR / "CMakeLists.txt").read_text(encoding="utf-8")
    match = re.search(r"list\(REMOVE_ITEM MOVECARD_STANDARD_TESTS([^)]*)\)", text)
    return set(match.group(1).split()) if match else set()


def with_endings_of(original, new):
    """`new` (LF only) with each line it shares with `original` ended as it was there."""
    old = original.splitlines(keepends=True)
    lines = new.splitlines(keepends=True)
    ending = "\r\n" if sum(line.endswith("\r\n") for line in old) * 2 > len(old) else "\n"
    out = []
    matcher = difflib.SequenceMatcher(None, [line.replace("\r\n", "\n") for line in old], lines, autojunk=False)
    for tag, i1, i2, j1, j2 in matcher.get_opcodes():
        if tag == "equal":
            out += old[i1:i2]
        else:
            out += [line.replace("\n", ending) for line in lines[j1:j2]]
    return "".join(out)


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


def normalise(text, name):
    """A class's text without what two copies of the same class may differ in."""
    text = re.sub(r"//[^\n]*|/\*.*?\*/", "", text, flags=re.S)
    text = re.sub(r"\b%s\b" % name, "X", text)
    for pattern, new in (
        (r"const GameEventContainer &(\w+)", "p_container"),
        (r"const GameEvent &(\w+) :", "p_event"),
        (r"X\(Server \*(\w+),", "p_server"),
        (r"const ServerInfo_User &(\w+)\)", "p_user"),
    ):
        match = re.search(pattern, text)
        if match:
            text = re.sub(r"\b%s\b" % match.group(1), new, text)
    return "".join(text.split())


def shared_classes():
    """Normalised class text -> the shared class that replaces it. QuietRng's plain copy keeps its own name."""
    known = {}
    for shared, shapes in VARIANTS.items():
        for _, template in shapes:
            known[normalise(template, "X")] = shared
    return known


KNOWN = shared_classes()


def migrate(text):
    """The new text and (local name, shared class) for each class moved."""
    moved = []
    for name in NAMES:
        copies = CLASS_RE[name].findall(text)
        if len(copies) != 1:
            continue
        shared = KNOWN.get(normalise(copies[0], name))
        if shared is None:
            continue
        if shared == "LowestRng" and name == "QuietRng":
            shared = "QuietRng"
        line = f"using movecard_test::{name};\n" if shared == name else f"using {name} = movecard_test::{shared};\n"
        text = text.replace(copies[0], line, 1)
        moved.append((name, shared))
    if moved:
        text = add_include(text)
    return text, moved


# ---- MoveCardTestBase ------------------------------------------------------------------------------------------------


def tokens(code):
    """A regex for `code` that allows any white space between its tokens. `@name@` is a named group."""
    out = []
    for part in re.findall(r"@\w+(?::[^@]*)?@|\w+|\S", code):
        if part.startswith("@"):
            name, _, pattern = part[1:-1].partition(":")
            out.append(f"(?P<{name}>{pattern or '.+?'})")
        else:
            out.append(re.escape(part))
    return r"\s*".join(out)


FIXTURE_RE = re.compile(r"^class (\w+) : public ::testing::Test\n\{\n(.*?)^\};\n", re.M | re.S)
MEMBERS_RE = re.compile(
    r"\A(?P<access>protected|public):\n"
    + r"    (?P<rng>\w+) testRng;\n"
    + r"    (?P<server>[\w:<>]+) server;\n"
    + re.escape('    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};\n')
    + r"    ServerInfo_User users\[(?P<count>\w+)\];\n"
    + r"    (?P<ui>\w+) \*uis\[(?P=count)\] = \{\};\n"
    + r"    Server_Game \*game = nullptr;\n"
    + r"    Server_Player \*players\[(?P=count)\] = \{\};\n"
)
METHOD_RE = re.compile(r"^    (?:static )?void (\w+)\(([^()]*(?:\([^()]*\)[^()]*)*)\)(?: override)?\n    \{\n(.*?)^    \}\n\n?", re.M | re.S)
CLIENTS = tokens(
    "for (int i = 0; i < @count:\\w+@; ++i) {"
    " users[i].set_name(std::string(1, char('A' + i)));"
    " users[i].set_user_level(ServerInfo_User::IsRegistered);"
    " uis[i] = new @ui:\\w+@(&server, users[i]); }"
)
TEAR_DOWN = tokens("delete game; for (auto *ui : uis) { delete ui; } rng = nullptr;")
START_RE = re.compile(
    tokens(
        "GameConfig config{.creatorInfo = users[0], .gameId = 1, .description = QString(), .password = QString(),"
        " .maxPlayers = @max:\\w+@, .gameTypes = QList<int>(), .onlyBuddies = false, .onlyRegistered = false,"
        " .spectatorsAllowed = false, .spectatorsNeedPassword = false, .spectatorsCanTalk = false,"
        " .spectatorsSeeEverything = false, .startingLifeTotal = @life:\\w+@, .shareDecklistsOnLoad = false,"
        " .shufflePlayers = false, .commanderRules = @commander:\\w+@, .automateCardEffects = @automate:\\w+@};"
        " game = new Server_Game(config, &room);"
    )
    + r"\s*(?:(?P<rc>ResponseContainer rc[({]\w+[)}];)\s*)?"
    + "(?:"
    + tokens("for (auto *ui : uis) { game->addPlayer(ui, rc, GameRoleInfo{}, false); }")
    + "|"
    + tokens("for (int i = 0; i < @added:\\w+@; ++i) { game->addPlayer(uis[i], rc, GameRoleInfo{}, false); }")
    + r")\s*"
    + tokens(
        "const auto all = game->getPlayers(); for (int i = 0; i < @seated:\\w+@; ++i) {"
        " players[i] = qobject_cast<Server_Player *>(all.value(i)); ASSERT_NE(players[i], nullptr);"
        " Command_DeckSelect cmd; cmd.set_deck(@deck:(?:\\w+|makeDeck\\([^;]*?\\))@); GameEventStorage ges;"
        " ASSERT_EQ(players[i]->cmdDeckSelect(cmd, rc, ges), Response::RespOk); players[i]->setReadyStart(true); }"
        ' QMetaObject::invokeMethod(game, "doStartGameIfReady", Qt::DirectConnection, Q_ARG(bool, false));'
        " ASSERT_TRUE(game->getGameStarted()); keepAllOpeningHands(game);"
    )
    + r"[ \t]*\n",
    re.S,
)
LOCAL_RC_RE = re.compile(r"^[ \t]*(ResponseContainer rc[({]\w+[)}];)\n", re.M)


def seated_start(body, count):
    """`body` with the statements that build and start a game replaced by startSeatedGame(), or None."""
    match = START_RE.search(body)
    if not match or "//" in match.group(0):
        return None
    seats, added, seated = match.group("max"), match.group("added"), match.group("seated")
    if seated != seats or (added or count) != seats:
        return None
    deck = match.group("deck")
    if re.search(r"\bi\b", deck):
        return None
    head, tail = body[: match.start()], body[match.end() :]
    for name, declaration in (("all", "auto all"), ("cmd", "cmd;"), ("config", "config"), ("ges", "ges;")):
        if re.search(r"\b%s\b" % name, tail) and declaration not in tail:
            return None
    local = match.group("rc")
    earlier = LOCAL_RC_RE.search(head)
    if earlier:
        local = earlier.group(1)
        head = head[: earlier.start()] + head[earlier.end() :]
    uses_rc = re.search(r"\brc\b", head + tail)
    # A local container the rest of the method doesn't read goes; a member one is still the one the game answers to.
    if local and uses_rc:
        head += f"        {local}\n"
    pass_rc = ", rc" if uses_rc or not local else ""

    options = [f".deck = {deck}"]
    if match.group("commander") != "false":
        options.append(f".commander = {match.group('commander')}")
    if match.group("automate") != "true":
        options.append(f".automate = {match.group('automate')}")
    if match.group("life") != "40":
        options.append(f".life = {match.group('life')}")
    if seats != count:
        options.append(f".seats = {seats}")
    call = f"startSeatedGame({{{', '.join(options)}}}{pass_rc});\n"
    head = head.rstrip(" ")
    if tail.strip():
        tail = "        if (HasFatalFailure()) {\n            return;\n        }\n" + tail
    return head + "        " + call + tail


def migrate_fixture(name, body):
    """The class rewritten onto MoveCardTestBase, or (None, why not)."""
    members = MEMBERS_RE.match(body)
    if not members:
        return None, "members"
    count, client = members.group("count"), members.group("ui")
    methods = {m.group(1): m for m in METHOD_RE.finditer(body)}
    set_up, tear_down = methods.get("SetUp"), methods.get("TearDown")
    if not tear_down or not re.fullmatch(r"\s*" + TEAR_DOWN + r"\s*", tear_down.group(3)):
        return None, "TearDown"
    if not set_up:
        return None, "SetUp"
    text = set_up.group(3)
    clients = re.search(r"^[ \t]*" + CLIENTS + r"[ \t]*\n", text, re.M)
    installs = re.search(r"^[ \t]*rng = &testRng;\n", text, re.M)
    if not clients or not installs or clients.group("count") != count or clients.group("ui") != client:
        return None, "SetUp"
    before = (text[: installs.start()] + text[installs.end() : clients.start()]).strip("\n")
    after = text[clients.end() :].strip("\n")
    if re.search(r"\b(rng|uis|users)\b", before):
        return None, "SetUp"

    edits = [(tear_down.start(), tear_down.end(), "")]
    if before or after:
        parts = [part for part in (before, "        MoveCardTestBase::SetUp();", after) if part]
        replacement = "    void SetUp() override\n    {\n" + "\n".join(parts) + "\n    }\n\n"
    else:
        replacement = ""
    edits.append((set_up.start(), set_up.end(), replacement))
    started = 0
    for method in methods.values():
        if method.group(1) in ("SetUp", "TearDown") or "GameConfig config" not in method.group(3):
            continue
        new_body = seated_start(method.group(3), count)
        if new_body is not None:
            edits.append((method.start(3), method.end(3), new_body))
            started += 1
    for start, end, replacement in sorted(edits, reverse=True):
        body = body[:start] + replacement + body[end:]
    body = members.group("access") + ":\n" + body[members.end() :].lstrip("\n")
    base = f"movecard_test::MoveCardTestBase<{count}, {members.group('rng')}, {client}, {members.group('server')}>"
    body = re.sub(r"\n\n\Z", "\n", body)
    return f"class {name} : public {base}\n{{\n{body}}};\n", started


def migrate_fixtures(text):
    """The new text, and a count of what was moved and why the rest wasn't."""
    counts = collections.Counter()

    def rewrite(match):
        new, result = migrate_fixture(match.group(1), match.group(2))
        if new is None:
            counts[f"left: {result}"] += 1
            return match.group(0)
        counts["fixtures"] += 1
        counts["startGame"] += result
        return new

    new = FIXTURE_RE.sub(rewrite, text)
    if counts["fixtures"]:
        new = add_include(new)
    return new, counts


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
    changed = 0
    fixtures = collections.Counter()
    moved_count = collections.Counter()
    left = collections.Counter()
    for path in files:
        if path.name in skip or TIMED_RE.search(path.name):
            continue
        with open(path, encoding="utf-8", newline="") as f:
            text = f.read()
        # A checkout may have CRLF, and git stores a few of these files with it (or with both): match as LF.
        original = text
        text = text.replace("\r\n", "\n")
        new, moved = migrate(text)
        new, counts = migrate_fixtures(new)
        fixtures.update(counts)
        for name in NAMES:
            if CLASS_RE[name].search(new):
                left[name] += 1
        if new == text:
            continue
        changed += 1
        moved_count.update(shared for _, shared in moved)
        if args.check:
            what = [shared for _, shared in moved] + (["MoveCardTestBase"] if counts["fixtures"] else [])
            print(f"{path.name}: {', '.join(what)}")
        else:
            with open(path, "w", encoding="utf-8", newline="") as f:
                f.write(with_endings_of(original, new))

    verb = "would change" if args.check else "changed"
    print(f"{verb} {changed} files: " + ", ".join(f"{n} {moved_count[n]}" for n in VARIANTS), file=sys.stderr)
    if args.report:
        print("copies left (they differ from the shared class): " + ", ".join(f"{n} {left[n]}" for n in NAMES),
              file=sys.stderr)
    print(f"moved {fixtures['fixtures']} fixtures to MoveCardTestBase ({fixtures['startGame']} with their game start)",
          file=sys.stderr)
    if args.report:
        print("fixtures left, by the first part that differs: "
              + ", ".join(f"{k[6:]} {v}" for k, v in sorted(fixtures.items()) if k.startswith("left: ")), file=sys.stderr)
    return 1 if args.check and changed else 0


if __name__ == "__main__":
    sys.exit(main())
