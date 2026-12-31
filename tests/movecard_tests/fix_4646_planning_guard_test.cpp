/**
 * @file fix_4646_planning_guard_test.cpp
 * @brief #4646: planning a resolve must not note trigger events, send events or chat, or write the card's cost answers.
 *        A resolve is planned again on every answer and may still pause, refuse or be cancelled, so anything planning
 *        records happens once per question or after a cancel. Such work is queued (`deferredNotes`) or runs in a
 *        planned effect's commit closure. This scan reads the planning code and fails on any such call outside a
 *        closure that takes the GameEventStorage (which only runs at commit), apart from the listed guarded writes.
 * @ingroup Tests
 */

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QList>
#include <QRegularExpression>
#include <QString>
#include <QStringList>
#include <gtest/gtest.h>
#include <libcockatrice/rng/rng_abstract.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{

const QString kGameDir =
    QStringLiteral(COCKATRICE_SOURCE_DIR "/libcockatrice_network/libcockatrice/network/server/remote/game/");

/// Blanks comments and the insides of string and character literals, keeping every newline so offsets map to lines.
QString strip(const QString &source)
{
    QString out = source;
    const qsizetype n = source.size();
    qsizetype i = 0;
    const auto blank = [&out](qsizetype from, qsizetype to) {
        for (qsizetype k = from; k < to; ++k) {
            if (out[k] != QLatin1Char('\n')) {
                out[k] = QLatin1Char(' ');
            }
        }
    };
    while (i < n) {
        const QChar c = source[i];
        if (c == QLatin1Char('/') && i + 1 < n && source[i + 1] == QLatin1Char('/')) {
            qsizetype end = source.indexOf(QLatin1Char('\n'), i);
            end = end < 0 ? n : end;
            blank(i, end);
            i = end;
        } else if (c == QLatin1Char('/') && i + 1 < n && source[i + 1] == QLatin1Char('*')) {
            qsizetype end = source.indexOf(QStringLiteral("*/"), i + 2);
            end = end < 0 ? n : end + 2;
            blank(i, end);
            i = end;
        } else if (c == QLatin1Char('"') || c == QLatin1Char('\'')) {
            qsizetype k = i + 1;
            while (k < n && source[k] != c) {
                k += source[k] == QLatin1Char('\\') ? 2 : 1;
            }
            blank(i + 1, qMin(k, n));
            i = k + 1;
        } else {
            ++i;
        }
    }
    return out;
}

qsizetype matching(const QString &text, qsizetype open, QChar opener, QChar closer)
{
    int depth = 0;
    for (qsizetype k = open; k < text.size(); ++k) {
        if (text[k] == opener) {
            ++depth;
        } else if (text[k] == closer && --depth == 0) {
            return k;
        }
    }
    return -1;
}

/// Blanks the bodies of lambdas in [from, to) whose parameters take a GameEventStorage: a planned effect's commit
/// closure or a `deferredNotes` entry, both of which run only when the resolve commits.
QString withoutCommitClosures(const QString &text, qsizetype from, qsizetype to)
{
    static const QRegularExpression lambda(QStringLiteral(R"(\[[^\[\]{};]*\]\s*\()"));
    static const QRegularExpression afterParams(QStringLiteral(R"(^\s*(mutable\s*)?(->\s*[^{;]*)?\{)"));
    QString out = text;
    qsizetype pos = from;
    while (pos < to) {
        const QRegularExpressionMatch m = lambda.match(text, pos);
        if (!m.hasMatch() || m.capturedStart() >= to) {
            break;
        }
        const qsizetype open = m.capturedEnd() - 1;
        const qsizetype close = matching(text, open, QLatin1Char('('), QLatin1Char(')'));
        if (close < 0) {
            break;
        }
        const QRegularExpressionMatch body = afterParams.match(text.mid(close + 1, 400));
        if (body.hasMatch() && text.mid(open, close - open).contains(QLatin1String("GameEventStorage"))) {
            const qsizetype braceOpen = close + 1 + body.capturedEnd() - 1;
            const qsizetype braceClose = matching(text, braceOpen, QLatin1Char('{'), QLatin1Char('}'));
            for (qsizetype k = braceOpen; k <= braceClose && k >= 0; ++k) {
                if (out[k] != QLatin1Char('\n')) {
                    out[k] = QLatin1Char(' ');
                }
            }
            pos = braceClose > 0 ? braceClose : m.capturedEnd();
        } else {
            pos = m.capturedEnd();
        }
    }
    return out;
}

struct Hit
{
    QString file;
    int line;
    QString code;
};

/// Notes a trigger event, sends an event or chat line, or writes a cost answer kept on the card.
const QRegularExpression &forbidden()
{
    static const QRegularExpression re(QStringLiteral(
        R"(\b(notePlayerEvent|noteTriggerEvent|enqueueGameEvent|setXPaid|setOptionalCostPaid|)"
        R"(setBestowed|setBargained|setTeamwork|setGiftPromisedTo)\s*\(|\bEvent_GameSay\b|\bnotice\s*\()"));
    return re;
}

void scanRegion(const QString &file,
                const QString &raw,
                const QString &stripped,
                qsizetype from,
                qsizetype to,
                QList<Hit> &hits)
{
    const QString text = withoutCommitClosures(stripped, from, to);
    const QStringList rawLines = raw.split(QLatin1Char('\n'));
    QRegularExpressionMatchIterator it = forbidden().globalMatch(text, from);
    while (it.hasNext()) {
        const QRegularExpressionMatch m = it.next();
        if (m.capturedStart() >= to) {
            break;
        }
        const int line = static_cast<int>(text.left(m.capturedStart()).count(QLatin1Char('\n'))) + 1;
        hits.append({file, line, rawLines.value(line - 1).trimmed()});
    }
}

/// Every function named plan*, preview* or expand* (planPreMove, expandLink, ...) with a body in @p stripped.
QList<std::pair<qsizetype, qsizetype>> planningBodies(const QString &stripped)
{
    static const QRegularExpression definition(
        QStringLiteral(R"((?m)^[^\n;{}()=]*?\b(?:\w+::)*(?:plan|preview|expand)(?:[A-Z_]\w*)?\s*\()"));
    static const QRegularExpression afterParams(
        QStringLiteral(R"(^\s*(const\s*)?(override\s*)?(noexcept\s*)?(->\s*[^{;]*)?\{)"));
    QList<std::pair<qsizetype, qsizetype>> bodies;
    QRegularExpressionMatchIterator it = definition.globalMatch(stripped);
    while (it.hasNext()) {
        const QRegularExpressionMatch m = it.next();
        const qsizetype open = m.capturedEnd() - 1;
        const qsizetype close = matching(stripped, open, QLatin1Char('('), QLatin1Char(')'));
        if (close < 0) {
            continue;
        }
        const QRegularExpressionMatch body = afterParams.match(stripped.mid(close + 1, 400));
        if (!body.hasMatch()) {
            continue; // a declaration or a call
        }
        const qsizetype braceOpen = close + 1 + body.capturedEnd() - 1;
        const qsizetype braceClose = matching(stripped, braceOpen, QLatin1Char('{'), QLatin1Char('}'));
        if (braceClose > braceOpen) {
            bodies.append({braceOpen, braceClose});
        }
    }
    return bodies;
}

QString readSource(const QString &path)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        ADD_FAILURE() << "cannot read " << path.toStdString();
        return {};
    }
    return QString::fromUtf8(f.readAll());
}

/// A planning region that runs from a function's start to the line where it commits.
struct Prefix
{
    const char *file;
    const char *start;
    const char *commit;
};

const Prefix kPrefixes[] = {
    {"effects/resolve_segment.cpp", "QString runResolveSegment(", "planCommitted = true;"},
    {"server_card_effects.cpp", "QString resolvePermanentSpellImpl(", "ResolveRecord record;"},
    {"server_card_effects.cpp", "QString CardEffectResolver::resolveImpl(",
     "bargainedCommitted = seg.bargainedCommitted;"},
};

/// The writes planning may make: each is undone by a guard unless the resolve commits. @ref count is how many times
/// the exact line appears in the planning regions of @ref file, so a moved or copied write is noticed.
struct Allowed
{
    const char *file;
    const char *code;
    int count;
    const char *reason;
};

const Allowed kAllowed[] = {
    {"effects/link_expand.cpp", "Event_GameSay said;", 1,
     "the random pick's chat line is only built here; a deferredNotes entry sends it at commit"},
    {"effects/link_expand.cpp", "card->setXPaid(chosen);", 1,
     "a late unless cost's X; XPaidGuard (resolve_segment.cpp) and PlanStateGuard restore it unless committed"},
    {"effects/resolve_segment.cpp", "card->setXPaid(before);", 1, "XPaidGuard's restore"},
    {"server_card_effects.cpp", "card->setOptionalCostPaid(before);", 1, "OptionalCostGuard's restore"},
    {"server_card_effects.cpp", "card->setOptionalCostPaid(keys.first() == QLatin1String(\"paid\") ? 1 : 0);", 2,
     "the optional-cost answer; OptionalCostGuard (permanent spells) and PlanStateGuard restore it unless committed"},
    {"server_card_effects.cpp", "card->setBargained(before);", 1, "PlanStateGuard's restore"},
    {"server_card_effects.cpp", "card->setTeamwork(teamworkBefore);", 1, "PlanStateGuard's restore"},
    {"server_card_effects.cpp", "card->setOptionalCostPaid(optionalCostBefore);", 1, "PlanStateGuard's restore"},
    {"server_card_effects.cpp", "card->setXPaid(xPaidBefore);", 1, "PlanStateGuard's restore"},
    {"server_card_effects.cpp", "card->setBargained(paid);", 1, "the bargain answer; PlanStateGuard restores it"},
    {"server_card_effects.cpp", "card->setTeamwork(paid);", 1, "the teamwork answer; PlanStateGuard restores it"},
    {"server_card_effects.cpp", "card->setBestowed(false);", 1,
     "CR 702.103e: a bestowed spell that lost its target is planned as a creature; set back when it pauses or refuses"},
    {"server_card_effects.cpp", "card->setBestowed(true);", 1, "the bestow restore after a pause or refusal"},
};

QList<Hit> scanPlanningCode(int *functionsScanned)
{
    QStringList files;
    for (const char *dir : {"effects"}) {
        QDirIterator it(kGameDir + QLatin1String(dir), {QStringLiteral("*.cpp"), QStringLiteral("*.h")}, QDir::Files);
        while (it.hasNext()) {
            files.append(it.next());
        }
    }
    for (const char *name : {"server_enter_event.cpp", "server_enter_copy.cpp", "server_combat.cpp",
                             "server_card_effects.cpp", "server_rules_support.cpp", "server_trigger_offers.cpp"}) {
        files.append(kGameDir + QLatin1String(name));
    }
    files.sort();
    QList<Hit> hits;
    *functionsScanned = 0;
    for (const QString &path : files) {
        const QString relative = QDir(kGameDir).relativeFilePath(path);
        const QString raw = readSource(path);
        const QString stripped = strip(raw);
        if (relative == QLatin1String("effects/link_expand.cpp")) {
            scanRegion(relative, raw, stripped, 0, stripped.size(), hits); // link expansion is planning throughout
            continue;
        }
        for (const auto &[from, to] : planningBodies(stripped)) {
            ++*functionsScanned;
            scanRegion(relative, raw, stripped, from, to, hits);
        }
        for (const Prefix &prefix : kPrefixes) {
            if (relative != QLatin1String(prefix.file)) {
                continue;
            }
            const qsizetype from = stripped.indexOf(QLatin1String(prefix.start));
            const qsizetype to = from < 0 ? -1 : stripped.indexOf(QLatin1String(prefix.commit), from);
            EXPECT_GE(from, 0) << prefix.file << ": " << prefix.start << " not found";
            EXPECT_GT(to, from) << prefix.file << ": " << prefix.commit << " not found after " << prefix.start;
            if (from >= 0 && to > from) {
                scanRegion(relative, raw, stripped, from, to, hits);
            }
        }
    }
    // A function both named plan* and inside a prefix region is reported twice; count each line once.
    QList<Hit> unique;
    for (const Hit &hit : hits) {
        bool seen = false;
        for (const Hit &other : unique) {
            seen = seen || (other.file == hit.file && other.line == hit.line);
        }
        if (!seen) {
            unique.append(hit);
        }
    }
    return unique;
}

TEST(PlanningGuard, TheScannerSeesDirectCallsAndSkipsCommitClosures)
{
    const QString source =
        QStringLiteral("QString planThing(Server_Game *game)\n"
                       "{\n"
                       "    // game->notePlayerEvent(x); a comment\n"
                       "    say(\"enqueueGameEvent(\");\n"
                       "    deferredNotes.append([game](GameEventStorage &) { game->noteTriggerEvent(e); });\n"
                       "    effect.execute = [=](GameEventStorage &ges, QList<ResolveUndoStep> &) {\n"
                       "        ges.enqueueGameEvent(said, 0);\n"
                       "    };\n"
                       "    auto ask = [&](int n) { card->setXPaid(n); };\n"
                       "    game->notePlayerEvent(rules::TriggerSpec::Event::FacesDilemma, 0);\n"
                       "}\n"
                       "void planned(int);\n"
                       "void execute() { game->notePlayerEvent(x); }\n");
    const QString stripped = strip(source);
    const auto bodies = planningBodies(stripped);
    ASSERT_EQ(bodies.size(), 1);
    QList<Hit> hits;
    scanRegion(QStringLiteral("sample"), source, stripped, bodies[0].first, bodies[0].second, hits);
    ASSERT_EQ(hits.size(), 2);
    EXPECT_EQ(hits[0].line, 9) << "a planning helper lambda is still planning";
    EXPECT_EQ(hits[1].line, 10);
}

TEST(PlanningGuard, PlanningNotesNoEventsAndWritesOnlyGuardedAnswers)
{
    int functionsScanned = 0;
    const QList<Hit> hits = scanPlanningCode(&functionsScanned);
    EXPECT_GE(functionsScanned, 150) << "the plan*/preview*/expand* bodies were not found";
    QList<int> used(std::size(kAllowed), 0);
    for (const Hit &hit : hits) {
        bool allowed = false;
        for (size_t i = 0; i < std::size(kAllowed); ++i) {
            if (hit.file == QLatin1String(kAllowed[i].file) && hit.code == QLatin1String(kAllowed[i].code)) {
                ++used[i];
                allowed = true;
            }
        }
        EXPECT_TRUE(allowed) << hit.file.toStdString() << ":" << hit.line << ": " << hit.code.toStdString()
                             << "\n  planning runs again on every answer and may pause, refuse or be cancelled: queue "
                                "this on deferredNotes or move it into the commit closure (#4646)";
    }
    for (size_t i = 0; i < std::size(kAllowed); ++i) {
        EXPECT_EQ(used[i], kAllowed[i].count) << kAllowed[i].file << ": " << kAllowed[i].code << " ("
                                              << kAllowed[i].reason << ") is no longer where the list says";
    }
}

} // namespace
