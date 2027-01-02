/** @file block_guard_test.cpp
 *  @brief #4653, #4841, #4863: unified static source guards latching reusable-block migrations so new code cannot
 *         bypass shared helpers (handlerStep, resolveRefusedNotice, confirmPrompt/twoOptionPrompt,
 *         addEotBuffsWithUndo/addEndStepDutyWithUndo, ctx.leaving, zone_words.h, removeCounters, makeNotice,
 *         createTokens, setCardTapped, and direct changeLife). No Forge scripts and no game needed.
 *  @ingroup Tests
 */

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QMap>
#include <QRegularExpression>
#include <QString>
#include <QStringList>
#include <gtest/gtest.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/rules_primitives.h>
#include <libcockatrice/rules/zone_move_spec.h>
#include <libcockatrice/rules/zone_words.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (every grouped movecard test links it).

namespace
{

const QString kGameDir = QStringLiteral("libcockatrice_network/libcockatrice/network/server/remote/game");

QString repoRoot()
{
#ifdef COCKATRICE_SOURCE_DIR
    return QString::fromUtf8(COCKATRICE_SOURCE_DIR);
#else
    QDir dir = QFileInfo(QString::fromUtf8(__FILE__)).absoluteDir();
    dir.cdUp();
    dir.cdUp();
    return dir.absolutePath();
#endif
}

QStringList gameFiles()
{
    const QString root = QDir(repoRoot()).filePath(kGameDir);
    QStringList files;
    QDirIterator it(root, QStringList() << QStringLiteral("*.cpp") << QStringLiteral("*.h"), QDir::Files,
                    QDirIterator::Subdirectories);
    while (it.hasNext()) {
        files.append(it.next());
    }
    files.sort();
    EXPECT_FALSE(files.isEmpty()) << "block guard scanned 0 source files under " << root.toStdString();
    return files;
}

QString relativeGamePath(const QString &path)
{
    return QDir(QDir(repoRoot()).filePath(kGameDir)).relativeFilePath(path);
}

QStringList readLines(const QString &path)
{
    QFile file(path);
    EXPECT_TRUE(file.open(QIODevice::ReadOnly)) << path.toStdString();
    if (!file.isOpen()) {
        return {};
    }
    return QString::fromUtf8(file.readAll()).split(QLatin1Char('\n'));
}

QStringList stripComments(const QStringList &raw)
{
    QStringList out;
    out.reserve(raw.size());
    bool inBlock = false;
    for (const QString &line : raw) {
        QString s;
        s.reserve(line.size());
        QChar quote;
        for (qsizetype i = 0; i < line.size();) {
            const QChar c = line[i];
            if (inBlock) {
                if (c == QLatin1Char('*') && i + 1 < line.size() && line[i + 1] == QLatin1Char('/')) {
                    inBlock = false;
                    i += 2;
                } else {
                    ++i;
                }
                continue;
            }
            if (!quote.isNull()) {
                s.append(c);
                if (c == QLatin1Char('\\') && i + 1 < line.size()) {
                    s.append(line[i + 1]);
                    i += 2;
                    continue;
                }
                if (c == quote) {
                    quote = QChar();
                }
                ++i;
                continue;
            }
            if (c == QLatin1Char('"') || c == QLatin1Char('\'')) {
                quote = c;
                s.append(c);
                ++i;
                continue;
            }
            if (c == QLatin1Char('/') && i + 1 < line.size() && line[i + 1] == QLatin1Char('/')) {
                break;
            }
            if (c == QLatin1Char('/') && i + 1 < line.size() && line[i + 1] == QLatin1Char('*')) {
                inBlock = true;
                i += 2;
                continue;
            }
            s.append(c);
            ++i;
        }
        out.append(s);
    }
    return out;
}

/// Replaces string and char literal contents with empty quotes so token scans ignore quoted words.
QString stripStrings(const QString &line)
{
    QString out;
    out.reserve(line.size());
    QChar quote;
    for (qsizetype i = 0; i < line.size();) {
        const QChar c = line[i];
        if (!quote.isNull()) {
            if (c == QLatin1Char('\\') && i + 1 < line.size()) {
                i += 2;
                continue;
            }
            if (c == quote) {
                quote = QChar();
            }
            ++i;
            continue;
        }
        if (c == QLatin1Char('"') || c == QLatin1Char('\'')) {
            quote = c;
            out.append(c);
            out.append(c);
            ++i;
            continue;
        }
        out.append(c);
        ++i;
    }
    return out;
}

int countRegex(const QString &text, const QRegularExpression &rx)
{
    int count = 0;
    auto it = rx.globalMatch(text);
    while (it.hasNext()) {
        it.next();
        ++count;
    }
    return count;
}

struct AllowEntry
{
    int count = 0;
    const char *reason = "";
};

void expectExactCounts(const char *label, const QMap<QString, int> &found, const QMap<QString, AllowEntry> &allowed)
{
    QStringList problems;
    for (auto it = found.cbegin(); it != found.cend(); ++it) {
        const auto exp = allowed.constFind(it.key());
        if (exp == allowed.constEnd()) {
            problems.append(QStringLiteral("  %1: %2 unexpected occurrence(s)").arg(it.key()).arg(it.value()));
        } else if (it.value() != exp->count) {
            problems.append(QStringLiteral("  %1: expected %2, found %3 (%4)")
                                .arg(it.key())
                                .arg(exp->count)
                                .arg(it.value())
                                .arg(QLatin1String(exp->reason)));
        }
    }
    for (auto it = allowed.cbegin(); it != allowed.cend(); ++it) {
        if (!found.contains(it.key())) {
            problems.append(QStringLiteral("  %1: stale allowlist entry (expected %2, found 0; remove it)")
                                .arg(it.key())
                                .arg(it->count));
        }
    }
    EXPECT_TRUE(problems.isEmpty()) << label << " drifted:\n" << problems.join(QLatin1Char('\n')).toStdString();
}

QMap<QString, int> scanCodeCounts(const QStringList &files, const QRegularExpression &rx)
{
    QMap<QString, int> found;
    for (const QString &path : files) {
        int total = 0;
        for (const QString &line : stripComments(readLines(path))) {
            total += countRegex(stripStrings(line), rx);
        }
        if (total > 0) {
            found.insert(relativeGamePath(path), total);
        }
    }
    return found;
}

int countHandlerKindAssignments(const QStringList &codeLines)
{
    static const QRegularExpression assign(QStringLiteral(R"((?<![=!<>])=(?!=)\s*ResolveUndoStep::Handler\b)"));
    int total = 0;
    for (const QString &line : codeLines) {
        total += countRegex(stripStrings(line), assign);
    }
    return total;
}

int countRawTwoOptionPrompts(const QStringList &codeLines)
{
    static const QRegularExpression confirmKind(QStringLiteral(R"(\bPromptSpec::Confirm\b)"));
    static const QRegularExpression optionsInit(QStringLiteral(R"(\.options\s*=\s*\{)"));
    static const QRegularExpression twoOptionCall(QStringLiteral(R"(\b(twoOptionPrompt|confirmPrompt)\s*\()"));
    static const QRegularExpression pairEntry(QStringLiteral(R"(\{[^{}]*,[^{}]*\})"));
    int total = 0;
    for (int i = 0; i < codeLines.size(); ++i) {
        const QString &line = codeLines[i];
        const QString code = stripStrings(line);
        if (confirmKind.match(code).hasMatch() && !twoOptionCall.match(code).hasMatch()) {
            // Confirm literals passed straight into twoOptionPrompt on the previous line belong to the shared helper.
            const QString prev = i > 0 ? stripStrings(codeLines[i - 1]) : QString();
            if (!twoOptionCall.match(prev).hasMatch()) {
                ++total;
            }
        }
        if (optionsInit.match(code).hasMatch()) {
            QString block;
            for (int k = i; k < qMin(int(codeLines.size()), i + 6); ++k) {
                block += QLatin1Char(' ') + codeLines[k];
                if (codeLines[k].contains(QLatin1Char(';'))) {
                    break;
                }
            }
            const qsizetype eq = block.indexOf(QLatin1Char('='));
            const QString rhs = eq >= 0 ? block.mid(eq + 1).trimmed() : QString();
            if (rhs.startsWith(QLatin1Char('{'))) {
                const qsizetype end = rhs.lastIndexOf(QLatin1Char('}'));
                const QString body = end > 0 ? rhs.mid(1, end - 1) : QString();
                if (countRegex(body, pairEntry) == 2) {
                    ++total;
                }
            }
        }
    }
    return total;
}

int countRawZoneWordPairs(const QStringList &codeLines)
{
    static const QRegularExpression zoneWord(
        QStringLiteral(R"rx("(Battlefield|Graveyard|Exile|Hand|Library|Stack|Command|Sideboard)")rx"));
    static const QRegularExpression zoneName(QStringLiteral(R"(\bZoneNames::[A-Z]+\b)"));
    // A zone list built by hand, with one statement between the word and its zone.
    static const QRegularExpression appendsName(QStringLiteral(R"(\bappend\s*\(.*\bZoneNames::[A-Z]+\b)"));
    int total = 0;
    for (int i = 0; i < codeLines.size(); ++i) {
        const QString &line = codeLines[i];
        const bool hasWord = zoneWord.match(line).hasMatch();
        const bool hasName = zoneName.match(line).hasMatch();
        if (hasWord && hasName) {
            ++total;
            continue;
        }
        if (i + 1 < codeLines.size()) {
            const QString &next = codeLines[i + 1];
            const bool pairForward = hasWord && zoneName.match(next).hasMatch() &&
                                     (next.contains(QLatin1String("return")) || line.contains(QLatin1Char('?')) ||
                                      line.contains(QLatin1Char(':')));
            const bool pairReverse = hasName && zoneWord.match(next).hasMatch() &&
                                     (next.contains(QLatin1String("return")) || line.contains(QLatin1Char('?')) ||
                                      line.contains(QLatin1Char(':')));
            const bool pairAppend =
                hasWord && (appendsName.match(next).hasMatch() ||
                            (i + 2 < codeLines.size() && appendsName.match(codeLines[i + 2]).hasMatch()));
            if (pairForward || pairReverse || pairAppend) {
                ++total;
            }
        }
    }
    return total;
}

QString signatureAbove(const QStringList &lines, int open)
{
    const auto startsAfter = [](const QString &line) {
        return line.trimmed().isEmpty() || line.endsWith(QLatin1Char(';')) || line.endsWith(QLatin1Char('}')) ||
               line.endsWith(QLatin1Char('{')) || line.endsWith(QLatin1Char(':')) ||
               line.trimmed().startsWith(QLatin1String("//"));
    };
    int first = open - 1;
    while (first > 0 && !startsAfter(lines[first - 1])) {
        --first;
    }
    return lines.mid(first, open - first).join(QLatin1Char(' '));
}

/// Direct counter writes that lower a count (paired with ADirectCounterWriteNeedsAReason in
/// replacement_gate_retire_test.cpp, #4863), keyed by "<relative-path>|<function>".
QMap<QString, int> loweringCounterWrites(const QString &relativePath, const QStringList &lines)
{
    static const QRegularExpression write(QStringLiteral(
        R"(\bmutators::setCardCounter(ByType)?\(|(->|\.)(cmd(Set|Inc)CardCounter|setCounter(ByType|WithType)?|incrementCounter)\()"));
    static const QRegularExpression functionName(QStringLiteral(R"(([\w:~]+)\s*\()"));
    static const QRegularExpression signedPart(QStringLiteral(R"( - (-|\(-|[^,;]*(\bdelta\b|\btoInt\()))"));
    const auto endsStatement = [](const QString &line) {
        return line.endsWith(QLatin1Char(';')) || line.endsWith(QLatin1Char('}')) || line.endsWith(QLatin1Char('{'));
    };
    const auto callFrom = [&lines](int i, qsizetype start) {
        QString call = lines[i].mid(start);
        for (int k = i + 1; k < lines.size() && call.count(QLatin1Char('(')) > call.count(QLatin1Char(')')); ++k) {
            call += QLatin1Char(' ') + lines[k].trimmed();
        }
        return call;
    };
    QMap<QString, int> out;
    QString function;
    QString commandValue;
    for (int i = 0; i < lines.size(); ++i) {
        const QString &line = lines[i];
        if ((line == QLatin1String("{") || line == QLatin1String("    {")) && i > 0 && !endsStatement(lines[i - 1])) {
            const auto named = functionName.match(signatureAbove(lines, i));
            if (named.hasMatch()) {
                function = named.captured(1);
                commandValue.clear();
            }
        }
        if (const qsizetype value = line.indexOf(QLatin1String("set_counter_value(")); value >= 0) {
            commandValue = callFrom(i, value);
        }
        const auto found = write.match(line);
        if (!found.hasMatch() || line.trimmed().startsWith(QLatin1String("//"))) {
            continue;
        }
        const QString call =
            found.captured(3).startsWith(QLatin1String("cmd")) ? commandValue : callFrom(i, found.capturedStart());
        const bool raising = !call.contains(QLatin1String(" - ")) || call.contains(QLatin1String(" + ")) ||
                             signedPart.match(call).hasMatch();
        if (!raising) {
            ++out[relativePath + QLatin1Char('|') + function];
        }
    }
    return out;
}

TEST(BlockGuardTest, HandlerStepIsTheOnlyBuilderOfHandlerUndoSteps)
{
    // Self-check: assignments are caught; comparisons and switch labels pass.
    EXPECT_EQ(countHandlerKindAssignments(
                  {QStringLiteral("ResolveUndoStep step;"), QStringLiteral("step.kind = ResolveUndoStep::Handler;")}),
              1);
    EXPECT_EQ(countHandlerKindAssignments({QStringLiteral("ResolveUndoStep s{.kind = ResolveUndoStep::Handler};")}), 1);
    EXPECT_EQ(countHandlerKindAssignments({QStringLiteral("if (step.kind == ResolveUndoStep::Handler)"),
                                           QStringLiteral("case ResolveUndoStep::Handler:")}),
              0);

    const QStringList files = gameFiles();
    QMap<QString, int> found;
    for (const QString &path : files) {
        const int n = countHandlerKindAssignments(stripComments(readLines(path)));
        if (n > 0) {
            found.insert(relativeGamePath(path), n);
        }
    }
    const QMap<QString, AllowEntry> allowed = {
        {QStringLiteral("effect_handler.cpp"), {1, "effecthandlers::handlerStep itself"}},
    };
    expectExactCounts("raw ResolveUndoStep::Handler assignment", found, allowed);
}

TEST(BlockGuardTest, ResolveRefusedNoticeIsTheOnlyBuilder)
{
    const QStringList files = gameFiles();
    static const QRegularExpression anyRefused(QStringLiteral(R"(\bRESOLVE_REFUSED\b)"));
    static const QRegularExpression rawSet(
        QStringLiteral(R"(set_notice_type\s*\(\s*Event_GameLogNotice::RESOLVE_REFUSED\s*\))"));

    const QMap<QString, AllowEntry> allowedAny = {
        {QStringLiteral("server_gap_recorder.h"), {1, "gaplog::resolveRefusedNotice itself"}},
        {QStringLiteral("server_notice_state.cpp"), {1, "case label inspecting an existing notice"}},
        {QStringLiteral("server_player.cpp"),
         {2, "one notice_type() comparison and one enum arg forwarded to refuseCast"}},
    };
    const QMap<QString, AllowEntry> allowedSet = {
        {QStringLiteral("server_gap_recorder.h"), {1, "gaplog::resolveRefusedNotice itself"}},
    };
    expectExactCounts("RESOLVE_REFUSED", scanCodeCounts(files, anyRefused), allowedAny);
    expectExactCounts("set_notice_type(RESOLVE_REFUSED)", scanCodeCounts(files, rawSet), allowedSet);
}

TEST(BlockGuardTest, TwoOptionPromptsUseTheSharedHelper)
{
    // Self-check: hand-built Confirm and 2-option initializers are caught; shared helpers pass.
    EXPECT_EQ(countRawTwoOptionPrompts({QStringLiteral("spec.kind = PromptSpec::Confirm;")}), 1);
    EXPECT_EQ(countRawTwoOptionPrompts({QStringLiteral(R"(p.options = {{"a", "A"}, {"b", "B"}};)")}), 1);
    EXPECT_EQ(countRawTwoOptionPrompts({QStringLiteral("const PromptSpec p = twoOptionPrompt("),
                                        QStringLiteral(R"(PromptSpec::Confirm, id, QStringLiteral("q"), a, b);)")}),
              0);

    const QStringList files = gameFiles();
    QMap<QString, int> found;
    for (const QString &path : files) {
        const QString rel = relativeGamePath(path);
        if (rel == QLatin1String("server_prompt.h")) {
            continue;
        }
        const int n = countRawTwoOptionPrompts(stripComments(readLines(path)));
        if (n > 0) {
            found.insert(rel, n);
        }
    }
    const QMap<QString, AllowEntry> allowed = {
        {QStringLiteral("effects/link_expand.cpp"),
         {4, "3 retry option rewrites preserving spec fields + 1 Confirm whose responder/options are built below"}},
        {QStringLiteral("effects/peek_reveal_handler.cpp"),
         {1, "conditional 1-or-2 option confirm so hidden peeks do not leak matches"}},
    };
    expectExactCounts("hand-built two-option / Confirm PromptSpec", found, allowed);
}

TEST(BlockGuardTest, EotBuffsAndEndStepDutiesRouteThroughSharedHelpers)
{
    const QStringList files = gameFiles();

    // Raw BuffStore::addEotBuffs is private; only detail::addEotBuffs (undo restores) and buff store internals call it.
    static const QRegularExpression rawAddEotBuffs(QStringLiteral(R"((?<!detail::)\baddEotBuffs\s*\()"));
    const QMap<QString, AllowEntry> allowedRawBuffs = {
        {QStringLiteral("effect_handler.cpp"),
         {2, "effecthandlers::detail::addEotBuffs definition and call into BuffStore"}},
        {QStringLiteral("effect_handler.h"), {1, "effecthandlers::detail::addEotBuffs declaration"}},
        {QStringLiteral("server_buff_store.cpp"), {2, "BuffStore::addEotBuffs definition and replaceEotBuffs"}},
        {QStringLiteral("server_buff_store.h"), {2, "private declaration and namespace-detail forward decl"}},
    };
    expectExactCounts("raw addEotBuffs(", scanCodeCounts(files, rawAddEotBuffs), allowedRawBuffs);

    // detail::addEotBuffs is strictly for undo restores (and effect_handler.cpp itself).
    static const QRegularExpression detailAddEotBuffs(QStringLiteral(R"(\bdetail::addEotBuffs\s*\()"));
    const QMap<QString, AllowEntry> allowedDetailBuffs = {
        {QStringLiteral("effect_handler.cpp"), {2, "shared buff helpers forwarding to BuffStore"}},
        {QStringLiteral("effects/goad_handler.cpp"), {1, "undo restores ended goad buff with its timestamp"}},
        {QStringLiteral("effects/prevent_damage_handler.cpp"),
         {1, "undo restores previous prevention shield with its timestamp"}},
        {QStringLiteral("effects/regenerate_handler.cpp"), {1, "undo restores regeneration shield with its timestamp"}},
        {QStringLiteral("effects/set_state_handler.cpp"), {1, "undo restores ended buffs on turn face down"}},
        {QStringLiteral("server_buff_store.h"), {1, "friend declaration granting access to private addEotBuffs"}},
    };
    expectExactCounts("detail::addEotBuffs(", scanCodeCounts(files, detailAddEotBuffs), allowedDetailBuffs);

    // addBuffsRecordedByCaller is allowlisted so new callers prefer addEotBuffsWithUndo.
    static const QRegularExpression callerRecordedBuffs(QStringLiteral(R"(\baddBuffsRecordedByCaller\s*\()"));
    const QMap<QString, AllowEntry> allowedCallerRecorded = {
        {QStringLiteral("effect_handler.cpp"), {1, "helper definition"}},
        {QStringLiteral("effect_handler.h"), {1, "helper declaration"}},
        {QStringLiteral("effects/copy_permanent_handler.cpp"),
         {2, "buffs tied to created tokens whose undo removes the tokens"}},
        {QStringLiteral("effects/gain_control_handler.cpp"), {1, "recorded in GainControl undo step"}},
        {QStringLiteral("server_enter_event.cpp"), {1, "recorded by caller's undo step"}},
        {QStringLiteral("server_etb_counters.cpp"), {1, "recorded by caller's undo step"}},
        {QStringLiteral("server_mana.cpp"), {1, "mana/cost path with its own ManaRecord undo"}},
        {QStringLiteral("server_player.cpp"), {1, "Unearth haste buff recorded in ManaRecord"}},
    };
    expectExactCounts("addBuffsRecordedByCaller(", scanCodeCounts(files, callerRecordedBuffs), allowedCallerRecorded);

    // Server_Game::addEndStepDuty remains public while phases_handler.cpp is owned by parallel work and other callers
    // record their own undo data; new callers must use addEndStepDutyWithUndo.
    static const QRegularExpression rawAddDuty(QStringLiteral(R"(\baddEndStepDuty\s*\()"));
    const QMap<QString, AllowEntry> allowedRawDuty = {
        {QStringLiteral("effect_handler.cpp"), {1, "effecthandlers::addEndStepDutyWithUndo itself"}},
        {QStringLiteral("effects/animate_handler.cpp"), {1, "records endStepDuties list in its own undo step"}},
        {QStringLiteral("effects/copy_permanent_handler.cpp"), {1, "duty attached to a created token"}},
        {QStringLiteral("effects/effect_static_handler.cpp"),
         {1, "records endStepDutyPlayer/Card/Source in its own undo step"}},
        {QStringLiteral("effects/phases_handler.cpp"), {1, "deferred while phases_handler.cpp has parallel work"}},
        {QStringLiteral("effects/step_effects.cpp"),
         {2, "CardCounterOp records removeDuty in undoStep; CreateTokensOp duty follows its token"}},
        {QStringLiteral("server_etb_counters.cpp"), {1, "may-flash sacrifice duty on permanent entry"}},
        {QStringLiteral("server_game.cpp"), {1, "Server_Game::addEndStepDuty definition"}},
        {QStringLiteral("server_game.h"), {1, "Server_Game::addEndStepDuty declaration"}},
        {QStringLiteral("server_player.cpp"), {1, "Unearth exile duty recorded in ManaRecord"}},
    };
    expectExactCounts("addEndStepDuty(", scanCodeCounts(files, rawAddDuty), allowedRawDuty);

    // Both shared helpers remain actively used.
    static const QRegularExpression withUndoBuffs(QStringLiteral(R"(\baddEotBuffsWithUndo\s*\()"));
    static const QRegularExpression withUndoDuty(QStringLiteral(R"(\baddEndStepDutyWithUndo\s*\()"));
    EXPECT_GT(scanCodeCounts(files, withUndoBuffs).size(), 2);
    EXPECT_GT(scanCodeCounts(files, withUndoDuty).size(), 2);
}

TEST(BlockGuardTest, LeavingChecksUseCtxLeaving)
{
    static const QRegularExpression rawCall(QStringLiteral(R"(\bisLeaving\s*\()"));
    expectExactCounts("raw isLeaving() call", scanCodeCounts(gameFiles(), rawCall), {});

    static const QRegularExpression anyRef(QStringLiteral(R"(\bisLeaving\b)"));
    expectExactCounts("EffectPlanContext::isLeaving reference", scanCodeCounts(gameFiles(), anyRef), {});

    static const QRegularExpression privateField(QStringLiteral(R"(\bleavingPredicate\b)"));
    const QMap<QString, AllowEntry> allowedField = {
        {QStringLiteral("effect_handler.h"),
         {8, "private EffectPlanContext::leavingPredicate declaration and its safe accessors"}},
    };
    expectExactCounts("EffectPlanContext::leavingPredicate access", scanCodeCounts(gameFiles(), privateField),
                      allowedField);
}

TEST(BlockGuardTest, ZoneWordsReadTheSharedTableAndNoRawTableLiteral)
{
    // #4841: every entry in the one zone-word table maps cleanly both ways.
    for (const rules::zonewords::Entry &entry : rules::zonewords::kEntries) {
        const QString forge = QString::fromLatin1(entry.forge);
        const QString server = QString::fromLatin1(entry.server);
        EXPECT_EQ(rules::serverZoneOfForgeWord(forge), server) << entry.forge;
        EXPECT_EQ(rules::ZoneMoveSpec::serverZoneName(forge), server) << entry.forge;
        const bool isSideboard = server == QLatin1String(ZoneNames::SIDEBOARD);
        EXPECT_EQ(rules::forgeZoneToServerZone(forge), isSideboard ? QString() : server) << entry.forge;
        EXPECT_EQ(rules::forgeWordOf(server), isSideboard ? QString() : forge) << entry.server;
        EXPECT_EQ(rules::forgeWordOrSelf(server), isSideboard ? server : forge) << entry.server;
        EXPECT_EQ(rules::lowerForgeWordOrSelf(server), isSideboard ? server : forge.toLower()) << entry.server;
    }

    // Self-check: a hand-paired zone word + ZoneNames:: or raw "table" is caught; shared lookup passes.
    EXPECT_EQ(countRawZoneWordPairs(
                  {QStringLiteral(R"(if (z == "Graveyard"))"), QStringLiteral("    return ZoneNames::GRAVE;")}),
              1);
    EXPECT_EQ(countRawZoneWordPairs({QStringLiteral(R"(if (z == "Stack") {)"), QStringLiteral("    saw = true;"),
                                     QStringLiteral("    zones.append(ZoneNames::STACK);")}),
              1);
    EXPECT_EQ(countRawZoneWordPairs(
                  {QStringLiteral(R"(const QString z = rules::forgeZoneToServerZoneIn(w, {"Graveyard"});)")}),
              0);

    const QStringList files = gameFiles();
    QMap<QString, int> pairs;
    QMap<QString, int> rawTable;
    static const QRegularExpression rawTableLit(QStringLiteral(R"rx("table")rx"));
    for (const QString &path : files) {
        const QStringList lines = stripComments(readLines(path));
        const QString rel = relativeGamePath(path);
        if (const int n = countRawZoneWordPairs(lines); n > 0) {
            pairs.insert(rel, n);
        }
        int tableCount = 0;
        for (const QString &line : lines) {
            tableCount += countRegex(line, rawTableLit);
        }
        if (tableCount > 0) {
            rawTable.insert(rel, tableCount);
        }
    }

    const QMap<QString, AllowEntry> allowedPairs = {
        {QStringLiteral("effect_support_move_verdict.cpp"),
         {2, "destination argument may be either Forge word Exile or ZoneNames::EXILE"}},
        {QStringLiteral("effects/link_condition_gate.cpp"),
         {1, "allowed zone-word list passed directly to rules::serverZoneOfForgeWordOr"}},
        {QStringLiteral("server_abilities.cpp"),
         {1, "checks sourceZone == ZoneNames::GRAVE alongside activationZone().contains(\"Graveyard\")"}},
        {QStringLiteral("server_mana.cpp"),
         {1, "passes Graveyard/Hand to move verdict helper alongside ZoneNames::EXILE; owned by parallel work"}},
        {QStringLiteral("server_play_permissions.cpp"),
         {1, "rules::forgeWordOf intentionally returns empty for ZoneNames::SIDEBOARD"}},
    };
    const QMap<QString, AllowEntry> allowedTable = {
        {QStringLiteral("effects/library_look_handler.cpp"),
         {5, "step.data map key named \"table\", not a zone name literal"}},
        {QStringLiteral("effects/phases_handler.cpp"),
         {2, "event.set_zone_name(\"table\"); deferred while phases_handler.cpp has parallel work"}},
    };
    expectExactCounts("hand-rolled Forge zone word paired with ZoneNames::", pairs, allowedPairs);
    expectExactCounts("raw \"table\" string literal", rawTable, allowedTable);
}

TEST(BlockGuardTest, LoweringCounterWritesNeedAReason)
{
    // #4863 self-check: a direct `before - n` write in an unlisted function is caught; removeCounters passes.
    const QStringList badSample = {
        QStringLiteral("void NewHandler::execute()"),
        QStringLiteral("{"),
        QStringLiteral("    mutators::setCardCounterByType(ges, pid, table, card, type, before - 1);"),
        QStringLiteral("}"),
    };
    EXPECT_EQ(loweringCounterWrites(QStringLiteral("sample.cpp"), badSample),
              (QMap<QString, int>{{QStringLiteral("sample.cpp|NewHandler::execute"), 1}}));

    const QStringList goodSample = {
        QStringLiteral("void NewHandler::execute()"),
        QStringLiteral("{"),
        QStringLiteral("    effecthandlers::removeCounters(ges, p, table, card, type, 1, &undo);"),
        QStringLiteral("}"),
    };
    EXPECT_TRUE(loweringCounterWrites(QStringLiteral("sample.cpp"), goodSample).isEmpty());

    QMap<QString, int> found;
    for (const QString &path : gameFiles()) {
        found.insert(loweringCounterWrites(relativeGamePath(path), readLines(path)));
    }
    const QMap<QString, AllowEntry> allowed = {
        {QStringLiteral("effect_support.cpp|removeCounters"), {1, "the shared removeCounters implementation itself"}},
        {QStringLiteral("effects/set_state_handler.cpp|undoTurnFaceUp"),
         {1, "undo restore of turn-face-up counters (no trigger, no undo step)"}},
        {QStringLiteral("server_card_effects.cpp|runEndStepDuties"),
         {1, "end-step duty removal that builds its own CardCounter undo step directly"}},
        {QStringLiteral("server_mana.cpp|ManaTapper::apply"),
         {1, "xRemoved < 0 branch (subtracts a negative, raising the counter); server_mana.cpp has parallel work"}},
    };
    expectExactCounts("direct lowering counter write (#4863)", found, allowed);
}

TEST(BlockGuardTest, NoticesTokensCountersAndTapsRouteThroughTheirBlocks)
{
    const QStringList files = gameFiles();

    // Raw Event_GameLogNotice declarations (latching #4885 makeNotice migration).
    static const QRegularExpression rawNotice(QStringLiteral(R"(\bEvent_GameLogNotice\s+[a-zA-Z_]\w*\s*;)"));
    const QMap<QString, AllowEntry> allowedNotices = {
        {QStringLiteral("effect_support.cpp"), {1, "effecthandlers::makeNotice itself"}},
        {QStringLiteral("resolve_pause.cpp"), {1, "sets custom prompt/pause notice fields"}},
        {QStringLiteral("server_combat.cpp"), {1, "combat log notice outside effects/"}},
        {QStringLiteral("server_game.cpp"), {1, "game-level notice outside effects/"}},
        {QStringLiteral("server_gap_recorder.h"), {1, "gaplog::resolveRefusedNotice itself"}},
        {QStringLiteral("server_morph.cpp"), {1, "morph refusal notice outside effects/"}},
        {QStringLiteral("server_player.cpp"), {13, "player command refusal/status notices outside effects/"}},
        {QStringLiteral("server_sba.cpp"), {1, "SBA notice outside effects/"}},
        {QStringLiteral("undo_entries.cpp"), {1, "undo notice outside effects/"}},
    };
    expectExactCounts("raw Event_GameLogNotice declaration", scanCodeCounts(files, rawNotice), allowedNotices);

    // Raw createTokenCard calls (latching #4885 createTokens migration; non-token objects stay on createTokenCard).
    static const QRegularExpression rawTokenCard(QStringLiteral(R"(\bcreateTokenCard\s*\()"));
    const QMap<QString, AllowEntry> allowedTokenCards = {
        {QStringLiteral("effect_support_offer_lifecycle.cpp"), {1, "creates synthetic trigger offer on stack"}},
        {QStringLiteral("effects/copy_permanent_handler.cpp"), {1, "token copy of an existing permanent"}},
        {QStringLiteral("effects/copy_spell_handler.cpp"), {1, "creates spell copy on stack"}},
        {QStringLiteral("effects/designation_handler.cpp"), {5, "dungeon/monarch/initiative markers and offers"}},
        {QStringLiteral("effects/effect_static_handler.cpp"), {1, "creates emblem in command zone"}},
        {QStringLiteral("effects/immediate_trigger_handler.cpp"), {1, "creates synthetic trigger offer on stack"}},
        {QStringLiteral("effects/make_card_handler.cpp"), {1, "creates conjured/made card object"}},
        {QStringLiteral("effects/play_handler.cpp"), {1, "creates spell copy on stack"}},
        {QStringLiteral("effects/ring_tempts_handler.cpp"), {1, "creates The Ring emblem in command zone"}},
        {QStringLiteral("effects/zone_handler.cpp"), {1, "creates return offer on stack"}},
        {QStringLiteral("server_abstract_player.cpp"), {2, "definition and manual Command_CreateToken path"}},
        {QStringLiteral("server_abstract_player.h"), {1, "declaration"}},
        {QStringLiteral("server_commander_party.cpp"), {1, "creates commander party emblem in command zone"}},
        {QStringLiteral("server_etb_counters.cpp"), {1, "creates token copy on entry"}},
        {QStringLiteral("server_game.cpp"), {1, "creates emblem in command zone"}},
        {QStringLiteral("server_player.cpp"), {1, "creates prepared spell copy on stack"}},
    };
    expectExactCounts("raw createTokenCard(", scanCodeCounts(files, rawTokenCard), allowedTokenCards);

    // Raw AttrTapped accesses (latching #4885 setCardTapped migration).
    static const QRegularExpression rawAttrTapped(QStringLiteral(R"(\bAttrTapped\b)"));
    const QMap<QString, AllowEntry> allowedAttrTapped = {
        {QStringLiteral("effect_support_card_snapshot.cpp"), {1, "snapshot restore sets raw attribute"}},
        {QStringLiteral("effects/phases_handler.cpp"), {1, "event field; phases_handler.cpp has parallel work"}},
        {QStringLiteral("server_abstract_player.cpp"),
         {9, "protocol command handling, manual untap checks, and card copy"}},
        {QStringLiteral("server_card.cpp"), {2, "card attribute setter switch and static untap check"}},
        {QStringLiteral("server_mutators.cpp"), {1, "mutators::setCardTapped itself"}},
        {QStringLiteral("server_turn_service.cpp"), {1, "turn-start untap-all command"}},
        {QStringLiteral("undo_entries.cpp"), {1, "undo entry attribute check"}},
    };
    expectExactCounts("raw AttrTapped", scanCodeCounts(files, rawAttrTapped), allowedAttrTapped);

    // Raw Command_SetCardCounter constructions (latching #4885 counter block migration).
    static const QRegularExpression rawCmdCounter(QStringLiteral(R"(\bCommand_SetCardCounter\s+[a-zA-Z_]\w*\s*;)"));
    const QMap<QString, AllowEntry> allowedCmdCounter = {
        {QStringLiteral("effect_support.cpp"), {1, "shared counter helper itself"}},
        {QStringLiteral("effect_support_card_snapshot.cpp"), {1, "snapshot restore"}},
        {QStringLiteral("effects/proliferate_handler.cpp"), {1, "proliferate undo/off-board write"}},
        {QStringLiteral("effects/resolve_undo.cpp"), {1, "undo restore"}},
        {QStringLiteral("effects/step_effects.cpp"), {1, "token counter write on creation"}},
    };
    expectExactCounts("raw Command_SetCardCounter", scanCodeCounts(files, rawCmdCounter), allowedCmdCounter);

    // Direct Server_Player::changeLife calls: undo reverts must pass Server_Player::UndoBypass.
    static const QRegularExpression untaggedChangeLife(
        QStringLiteral(R"(->changeLife\s*\((?!\s*(?:Server_Player::)?UndoBypass\b))"));
    const QMap<QString, AllowEntry> allowedUntaggedChangeLife = {
        {QStringLiteral("server_mana.cpp"),
         {1, "reverts alt life gain with undo=false; switching to UndoBypass changes event/history behavior"}},
        {QStringLiteral("server_mutators.cpp"), {1, "mutators::changeLife itself"}},
    };
    expectExactCounts("untagged direct ->changeLife(", scanCodeCounts(files, untaggedChangeLife),
                      allowedUntaggedChangeLife);

    static const QRegularExpression taggedChangeLife(
        QStringLiteral(R"(->changeLife\s*\(\s*(?:Server_Player::)?UndoBypass\b)"));
    const QMap<QString, AllowEntry> allowedTaggedChangeLife = {
        {QStringLiteral("effects/life_handler.cpp"), {1, "undoLifeStep (UndoBypass)"}},
        {QStringLiteral("server_combat.cpp"), {1, "CombatResolver::undo (UndoBypass)"}},
    };
    expectExactCounts("UndoBypass ->changeLife(", scanCodeCounts(files, taggedChangeLife), allowedTaggedChangeLife);

    static const QRegularExpression undoBypassRef(QStringLiteral(R"(\bUndoBypass\b)"));
    const QMap<QString, AllowEntry> allowedUndoBypass = {
        {QStringLiteral("effects/life_handler.cpp"), {1, "undoLifeStep (UndoBypass)"}},
        {QStringLiteral("server_combat.cpp"), {1, "CombatResolver::undo (UndoBypass)"}},
        {QStringLiteral("server_player.cpp"), {1, "UndoBypass changeLife overload definition"}},
        {QStringLiteral("server_player.h"), {3, "UndoBypass tag definition and overload declaration"}},
    };
    expectExactCounts("UndoBypass reference", scanCodeCounts(files, undoBypassRef), allowedUndoBypass);
}

} // namespace
