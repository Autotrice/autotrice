/** @file gap_guard_test.cpp
 *  @brief GAP-LOG-2: source scans that fail when a new refusal / manual-play path bypasses the gap recorder, and the
 *         amount-left-manual report. No Forge scripts and no game needed; deterministic and cheap.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/effect_support_board_eval.h"
#include "game/server_gap_recorder.h"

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
#include <libcockatrice/rules/gap_report.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (every grouped movecard test links it).

// GAP-LOG-2: an amount the server cannot read is reported with its own code, whatever effect asked for it.
namespace
{
void collectGap(void *context, const QString &code, const QString &)
{
    static_cast<QStringList *>(context)->append(code);
}
} // namespace

TEST(GapGuardTest, UnreadableAmountIsReportedWithItsOwnCode)
{
    const QMap<QString, QString> svars{{QStringLiteral("X"), QStringLiteral("Count$NoSuchThing")}};
    EffectPlanContext ctx;
    ctx.svars = &svars;
    QStringList codes;
    rules::GapHandlerScope scope(&collectGap, &codes);
    int out = -1;
    EXPECT_TRUE(effectsupport::evalAmount(QStringLiteral("3"), ctx, &out)); // a plain number is no gap
    EXPECT_EQ(out, 3);
    EXPECT_TRUE(codes.isEmpty());
    EXPECT_FALSE(effectsupport::evalAmount(QStringLiteral("X"), ctx, &out));
    ASSERT_EQ(codes.size(), 1); // a real failure records exactly one entry
    EXPECT_TRUE(codes[0].startsWith(QLatin1String("amount:"))) << codes[0].toStdString();
}

// GAP-LOG-3: a probe that tolerates failure records nothing; the same failure outside the probe still does.
TEST(GapGuardTest, ToleratedProbeRecordsNothing)
{
    const QMap<QString, QString> svars{{QStringLiteral("X"), QStringLiteral("Count$NoSuchThing")}};
    EffectPlanContext ctx;
    ctx.svars = &svars;
    QStringList codes;
    rules::GapHandlerScope scope(&collectGap, &codes);
    int out = -1;
    {
        gaplog::QuietProbe probe;
        EXPECT_FALSE(effectsupport::evalAmount(QStringLiteral("X"), ctx, &out)); // still fails, quietly
    }
    EXPECT_TRUE(codes.isEmpty());
    EXPECT_FALSE(effectsupport::evalAmount(QStringLiteral("X"), ctx, &out));
    EXPECT_EQ(codes.size(), 1);
}

// GAP-LOG-2: the guard. A new refusal / fallback construct must route through the recorder or be listed here with a
// reason. Reads the sources (located from this file), so it is cheap and deterministic.
namespace guard
{

namespace
{

QString repoRoot()
{
#ifdef COCKATRICE_SOURCE_DIR
    return QString::fromUtf8(COCKATRICE_SOURCE_DIR); // set by CMake: independent of the working directory
#else
    QDir dir = QFileInfo(QString::fromUtf8(__FILE__)).absoluteDir(); // tests/movecard_tests
    dir.cdUp();
    dir.cdUp();
    return dir.absolutePath();
#endif
}

QStringList sourcesUnder(const QString &relative)
{
    QStringList out;
    QDirIterator it(QDir(repoRoot()).filePath(relative), QStringList() << QStringLiteral("*.cpp"), QDir::Files,
                    QDirIterator::Subdirectories);
    while (it.hasNext()) {
        out << it.next();
    }
    out.sort();
    // A scan of zero files would pass vacuously (wrong root or working directory), so fail loudly instead.
    EXPECT_FALSE(out.isEmpty()) << "gap guard scanned 0 source files under '"
                                << QDir(repoRoot()).filePath(relative).toStdString()
                                << "'; the source root is wrong, so every scan would pass vacuously";
    return out;
}

QStringList linesOf(const QString &path)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        return {};
    }
    return QString::fromUtf8(f.readAll()).split(QLatin1Char('\n'));
}

bool anyContains(const QStringList &lines, int from, int to, const QStringList &needles)
{
    for (int i = qMax(0, from); i <= qMin(int(lines.size()) - 1, to); ++i) {
        for (const QString &n : needles) {
            if (lines[i].contains(n)) {
                return true;
            }
        }
    }
    return false;
}

const QString kGameDir = QStringLiteral("libcockatrice_network/libcockatrice/network/server/remote/game");
const QString kRulesDir = QStringLiteral("libcockatrice_rules/libcockatrice/rules");
const QStringList kRecorderCalls{QStringLiteral("noteResolveGap"), QStringLiteral("noteResolveGaps"),
                                 QStringLiteral("recordGap"), QStringLiteral("reportGap")};

} // namespace

} // namespace guard

// Every "left for the player by hand" notice (set_reason after a RESOLVE_REFUSED / CARD_PARTIALLY_RESOLVED /
// ZONE_ALL_CAPPED notice type, or whose text says "by hand") must have a recorder call just before it. Allowlist
// key: "<file>|<trimmed set_reason line>" with the reason it needs no gap.
TEST(GapGuardTest, ManualPlayNotesRouteThroughTheRecorder)
{
    const QMap<QString, QString> allowed = {
        // Rules outcomes, not automation gaps (the engine did what the rules say):
        {QStringLiteral(
             "server_mana.cpp|notice.set_reason(QStringLiteral(\"no mana; another card still makes this free "
             "spell cost {%1}: pay it by hand\")"),
         QStringLiteral("a rules outcome: a free spell still owes a cost another card adds; the cost isn't a gap")},
        {QStringLiteral("resolve_segment.cpp|dropNotice.set_reason(QStringLiteral(\"%1: %2\")"),
         QStringLiteral("fizzle / illegal-target / lapsed-condition notice is a rules outcome")},
        // A static offer's chain resolved with a warning (the resolve wrapper already records refused:static when
        // the chain refuses): a completed resolve with a partial warning is the same rules outcome as above.
        {QStringLiteral("server_trigger_offers.cpp|notice.set_reason(warning.toStdString());"),
         QStringLiteral("partial resolve of a static offer; refusals are recorded by the resolve wrapper")},
        // Refusals of a player command (cast, pay, undo, unearth...). The activate/resolve wrappers and the cast checks
        // record the unsupported-shape cases; the rest are rules or permission refusals. GAP-LOG-3 hooked the generic
        // ones with reason codes.
        {QStringLiteral("server_player.cpp|event.set_reason(partialWarning.toStdString());"),
         QStringLiteral("partial resolve warning already recorded by resolve wrapper codes")},
        {QStringLiteral("server_player.cpp|event.set_reason(reason.toStdString());"),
         QStringLiteral("a refusal the resolve wrapper already recorded at its one recording point; this notice "
                        "only shows it to the player")},
        {QStringLiteral("server_trigger_offers.cpp|notice.set_reason(warning.toStdString());"),
         QStringLiteral("the partial-resolve warning repeats the skipped links' codes, each already recorded by the "
                        "resolve wrapper")},
        {QStringLiteral("server_player.cpp|event.set_reason(check.reason.toStdString());"),
         QStringLiteral("checkAbility reason, recorded as code by activate wrapper")},
        {QStringLiteral("server_player.cpp|event.set_reason(result.reason.toStdString());"),
         QStringLiteral("activate result, recorded by activate wrapper")},
        {QStringLiteral("server_player.cpp|notice.set_reason(QStringLiteral(\"the alternative cost was not paid: "
                        "%1\").arg(notPaid).toStdString());"),
         QStringLiteral("player declined to pay; not a gap")},
        {QStringLiteral("server_player.cpp|event.set_reason(\"choose the crew for the Crew cost first (or cancel the "
                        "activation)\");"),
         QStringLiteral("Crew cost still unanswered (#427); the player answers or cancels, not a gap")},
        {QStringLiteral("server_player.cpp|event.set_reason(\"answer the splice offer first\");"),
         QStringLiteral("splice offer still unanswered (#2949); the caster answers or turns it down, not a gap")},
        {QStringLiteral("server_game.cpp|notice.set_reason(whatWaits.toStdString());"),
         QStringLiteral("a pass refused while a trigger waits (#3313); the player clears the trigger, not a gap")},
        {QStringLiteral("server_game.cpp|offerNotice.set_reason(why.toStdString());"),
         QStringLiteral("splice offer cancelled, timed out or its spell gone (#2949); nothing is spliced, not a gap")},
        {QStringLiteral("attach_handler.cpp|notice.set_reason(QStringLiteral(\"fizzled, its target is illegal: "
                        "%1\").arg(reason).toStdString());"),
         QStringLiteral(
             "608.3b: the Aura fizzles and is binned by the server; the rule is applied, nothing is left by hand")},
        {QStringLiteral("zone_handler.cpp|notice.set_reason(reason);"),
         QStringLiteral("CR 400.7 / 702.26b: the ability's source has left or phased out, so its move does nothing; "
                        "nothing is left by hand")},
        {QStringLiteral(
             "server_player.cpp|notice.set_reason(\"companion action already used this game; nothing was paid "
             "for this move\");"),
         QStringLiteral("the companion action is once per game (CR 116.2g): a rules outcome, not a gap")},
        {QStringLiteral("server_player.cpp|notice.set_reason(refusal.toStdString());"),
         QStringLiteral("chosen crew is illegal or too weak (#427); the question stays open, not a gap")},
        {QStringLiteral("server_morph.cpp|event.set_reason(why.join(QStringLiteral(\"; \")).toStdString());"),
         QStringLiteral("the turn-face-up payment failed (short pool or an unpayable cost part): the plan's issues "
                        "are shown to the player, not an automation gap")},
        {QStringLiteral("server_player.cpp|event.set_reason(why.toStdString());"),
         QStringLiteral(
             "ROOM-UNLOCK: not the sender's Room, no such or an unlocked door, bad timing or a short pool: a "
             "refused player action; a Room the server can't read records its own gap")},
        {QStringLiteral("server_ignore_effect.cpp|event.set_reason(why.toStdString());"),
         QStringLiteral("T8-616: no ignorable effect on the permanent, already ignored, or the pool cannot pay: a "
                        "refused player action, not an automation gap")},
    };
    QStringList bad;
    for (const QString &path : guard::sourcesUnder(guard::kGameDir)) {
        const QStringList lines = guard::linesOf(path);
        const QString name = QFileInfo(path).fileName();
        for (int i = 0; i < lines.size(); ++i) {
            if (!lines[i].contains(QLatin1String("set_reason("))) {
                continue;
            }
            const QString stmt = lines[i] + (i + 1 < lines.size() ? lines[i + 1] : QString());
            const bool manualText = stmt.contains(QLatin1String("by hand"));
            const bool manualType =
                guard::anyContains(lines, i - 8, i,
                                   {QStringLiteral("RESOLVE_REFUSED"), QStringLiteral("CARD_PARTIALLY_RESOLVED"),
                                    QStringLiteral("ZONE_ALL_CAPPED")});
            if (!manualText && !manualType) {
                continue;
            }
            if (guard::anyContains(lines, i - 25, i, guard::kRecorderCalls)) {
                continue;
            }
            const QString key = name + QLatin1Char('|') + lines[i].trimmed();
            if (!allowed.contains(key)) {
                bad << key;
            }
        }
    }
    EXPECT_TRUE(bad.isEmpty()) << "manual-play notes with no gap recorder call within 25 lines before them "
                                  "(call gaplog::recordGap / rules::reportGap, or allowlist with a reason):\n"
                               << bad.join(QLatin1Char('\n')).toStdString();
}

// Refusal strings (prompts.refusal / refusal =) may only be assigned in files whose callers record them: the resolve
// wrapper, the activate wrapper or an explicit recorder call. A new file that assigns one must be added here.
TEST(GapGuardTest, RefusalHelpersLiveOnlyWhereTheWrappersRecord)
{
    const QMap<QString, QString> allowed = {
        {QStringLiteral("server_card_effects.cpp"),
         QStringLiteral("CardEffectResolver::resolve wrapper records refused:resolve")},
        {QStringLiteral("link_expand.cpp"), QStringLiteral("runs inside resolve (the wrapper records)")},
        {QStringLiteral("resolve_segment.cpp"), QStringLiteral("runs inside resolve (the wrapper records)")},
        {QStringLiteral("server_abilities.cpp"), QStringLiteral("activateAbility wrapper records refused:activate")},
        {QStringLiteral("server_player.cpp"), QStringLiteral("unearth refusal records refused:unearth")},
        {QStringLiteral("server_morph.cpp"),
         QStringLiteral("turn-face-up refusal records refused:turn-face-up (#439)")},
        {QStringLiteral("repeat_expand.cpp"), QStringLiteral("runs inside resolve (the wrapper records)")},
        {QStringLiteral("zone_handler.cpp"),
         QStringLiteral("runs inside resolve (the wrapper records); undo refusal is not a gap")},
        {QStringLiteral("tap_untap_handler.cpp"),
         QStringLiteral("refusal = \"asked\" is a pending question, not a refusal; the resolver reports it")},
        {QStringLiteral("damage_counter_removal.cpp"),
         QStringLiteral("the resolve wrapper records it for spells, CombatResolver::deal for combat damage")},
        {QStringLiteral("damage_planner.cpp"),
         QStringLiteral("returns the plan's refusal to the resolve wrapper, CombatResolver::deal or "
                        "RedirectDamageEffect, which record it")},
        {QStringLiteral("server_rules_capabilities.cpp"),
         QStringLiteral("checkAbility reason codes, recorded by callers via recordGaps")},
        {QStringLiteral("effect_support_damage.cpp"),
         QStringLiteral("damageRedirect records refused:damage-redirect before it sets the refusal")},
        {QStringLiteral("effect_support_move_verdict.cpp"),
         QStringLiteral("automatedMove hands CantExile / CantSacrifice and blocker refusals back to its caller")},
        {QStringLiteral("replacement_body.cpp"),
         QStringLiteral("planReplacementBody records refused:resolve before it sets the refusal")},
        {QStringLiteral("draw_handler.cpp"),
         QStringLiteral("DrawState::refuse records refused:resolve before it returns the reason")},
        {QStringLiteral("server_combat.cpp"),
         QStringLiteral("deal() records the redirect-with-counter-removal refusal; damageRedirect records the rest")},
    };
    QRegularExpression assign(QStringLiteral(R"(\brefusal\s*=[^=])"));
    QStringList bad;
    for (const QString &path : guard::sourcesUnder(guard::kGameDir)) {
        const QString name = QFileInfo(path).fileName();
        if (name == QLatin1String("server_gap_recorder.cpp")) {
            continue;
        }
        for (const QString &line : guard::linesOf(path)) {
            if (assign.match(line).hasMatch() && !allowed.contains(name)) {
                bad << name + QLatin1Char('|') + line.trimmed();
                break;
            }
        }
    }
    EXPECT_TRUE(bad.isEmpty()) << "new refusal assignment outside the recorded wrappers:\n"
                               << bad.join(QLatin1Char('\n')).toStdString();
    // The wrappers themselves must still record.
    const auto contains = [](const QString &relative, const QString &needle) {
        return guard::linesOf(QDir(guard::repoRoot()).filePath(relative)).join(QLatin1Char('\n')).contains(needle);
    };
    EXPECT_TRUE(
        contains(guard::kGameDir + QStringLiteral("/server_card_effects.cpp"), QStringLiteral("refused:resolve")));
    EXPECT_TRUE(
        contains(guard::kGameDir + QStringLiteral("/server_abilities.cpp"), QStringLiteral("refused:activate")));
    EXPECT_TRUE(contains(guard::kGameDir + QStringLiteral("/server_mana.cpp"), QStringLiteral("refused:mana")));
    EXPECT_TRUE(contains(guard::kRulesDir + QStringLiteral("/valid_selector.cpp"), QStringLiteral("valid:unknown")));
    EXPECT_TRUE(contains(guard::kRulesDir + QStringLiteral("/restricted_mana.cpp"),
                         QStringLiteral("mana-restriction:unknown")));
}

// Handlers never write gap records themselves: they note a refusal for the one recording point, and only
// server_gap_recorder.cpp calls the low-level recorder.
TEST(GapGuardTest, HandlersDoNotWriteGapRecordsDirectly)
{
    QStringList bad;
    for (const QString &path : guard::sourcesUnder(guard::kGameDir)) {
        const QString name = QFileInfo(path).fileName();
        if (name == QLatin1String("server_gap_recorder.cpp") || name == QLatin1String("server_gap_recorder.h")) {
            continue;
        }
        const QStringList lines = guard::linesOf(path);
        for (int i = 0; i < lines.size(); ++i) {
            if (lines[i].contains(QLatin1String("recordGap(")) || lines[i].contains(QLatin1String("recordGaps("))) {
                bad << name + QLatin1Char('|') + lines[i].trimmed();
            }
        }
    }
    EXPECT_TRUE(bad.isEmpty())
        << "handlers must go through the shared point (noteResolveGap / brokers) instead of recordGap:\n"
        << bad.join(QLatin1Char('\n')).toStdString();
}

// A producer of Match::Unknown outside the selector's central exit must report it itself.
TEST(GapGuardTest, MatchUnknownProducersReport)
{
    const QMap<QString, QString> allowed = {
        // matchEnterCause only judges a ValidCause$ alternative; its caller (server_enter_event.cpp) marks the
        // entry uncertain and records the tapped-unknown gap when the line stays manual.
        {QStringLiteral("replacement_spec.cpp|return Match::Unknown;"),
         QStringLiteral("matchEnterCause: the server records the tapped-unknown gap")},
        // LineFilters judges one event for a line; counterBlocker turns an Unknown into a refusal, which is recorded.
        {QStringLiteral("line_filters.cpp|return Match::Unknown;"),
         QStringLiteral("LineFilters: the gate that asked records the refusal")},
    };
    QStringList bad;
    for (const QString &dir : {guard::kRulesDir, guard::kGameDir}) {
        for (const QString &path : guard::sourcesUnder(dir)) {
            const QString name = QFileInfo(path).fileName();
            if (name == QLatin1String("valid_selector.cpp") || name == QLatin1String("restricted_mana.cpp")) {
                continue;
            }
            const QStringList lines = guard::linesOf(path);
            for (int i = 0; i < lines.size(); ++i) {
                if (!lines[i].contains(QLatin1String("return Match::Unknown"))) {
                    continue;
                }
                if (guard::anyContains(lines, i - 3, i, guard::kRecorderCalls)) {
                    continue;
                }
                const QString key = name + QLatin1Char('|') + lines[i].trimmed();
                if (!allowed.contains(key)) {
                    bad << key + QStringLiteral(" (line %1)").arg(i + 1);
                }
            }
        }
    }
    EXPECT_TRUE(bad.isEmpty()) << "Match::Unknown returned without a reportGap just before it:\n"
                               << bad.join(QLatin1Char('\n')).toStdString();
}

// GRANTED-LINES (#4261): an `EndOfTurnBuff`'s granted lines (triggers, abilities, statics, damage lines) are read
// through the shared accessor in server_lost_abilities.cpp and nowhere else, so every reader filters them for ability
// loss the same way (CR 613.1f, 613.7).
TEST(GapGuardTest, EndOfTurnBuffGrantedLinesAreReadOnlyThroughTheSharedAccessor)
{
    const QStringList fields = {QStringLiteral("addTriggers"), QStringLiteral("addAbilities"),
                                QStringLiteral("addStatics"), QStringLiteral("addDamageLines")};
    const QMap<QString, QString> allowed = {
        {QStringLiteral("effects/animate_handler.cpp"), QStringLiteral("writes the buff's granted lines")},
        {QStringLiteral("effects/target_only_handler.cpp"), QStringLiteral("writes the buff's granted lines")},
        {QStringLiteral("effects/zone_handler.cpp"), QStringLiteral("writes the buff's granted lines")},
        {QStringLiteral("server_enter_event.cpp"), QStringLiteral("writes the buff's granted lines")},
        {QStringLiteral("server_lost_abilities.cpp"), QStringLiteral("the shared accessor itself")},
        {QStringLiteral("server_lost_abilities.h"), QStringLiteral("the shared accessor's declaration")},
        {QStringLiteral("server_card_effects.h"), QStringLiteral("EndOfTurnBuff's fields and value equality")},
        {QStringLiteral("game_state_rules.h"), QStringLiteral("snapshot/undo equality")},
    };
    const QDir gameDir(QDir(guard::repoRoot()).filePath(guard::kGameDir));
    QStringList bad;
    QStringList scanned;
    QDirIterator it(gameDir.absolutePath(), QStringList() << QStringLiteral("*.cpp") << QStringLiteral("*.h"),
                    QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        const QString path = it.next();
        const QString relative = gameDir.relativeFilePath(path);
        scanned << relative;
        if (allowed.contains(relative)) {
            continue;
        }
        for (const QString &raw : guard::linesOf(path)) {
            QString code = raw;
            const qsizetype comment = code.indexOf(QLatin1String("//"));
            if (comment >= 0) {
                code.truncate(comment);
            }
            code = code.trimmed();
            if (code.isEmpty() || code.startsWith(QLatin1String("/*")) || code.startsWith(QLatin1Char('*'))) {
                continue;
            }
            for (const QString &field : fields) {
                const QRegularExpression word(QStringLiteral("\\b") + field + QStringLiteral("\\b"));
                if (word.match(code).hasMatch()) {
                    bad << relative + QLatin1Char('|') + code;
                }
            }
        }
    }
    EXPECT_FALSE(scanned.isEmpty()) << "granted-lines guard scanned no sources";
    EXPECT_TRUE(bad.isEmpty()) << "EndOfTurnBuff granted lines read outside liveGrantedLines/grantedLinesOf:\n"
                               << bad.join(QLatin1Char('\n')).toStdString();
    // The readers the guard covers must actually go through the accessor.
    const QStringList readers = {
        QStringLiteral("effect_support_damage.cpp"), QStringLiteral("effects/replacement_body.cpp"),
        QStringLiteral("server_mana.cpp"),           QStringLiteral("server_granted_abilities.cpp"),
        QStringLiteral("server_pt_statics.cpp"),     QStringLiteral("server_play_permissions.cpp"),
        QStringLiteral("server_rules_support.cpp"),  QStringLiteral("server_trigger_offers.cpp"),
    };
    for (const QString &reader : readers) {
        const QString text = guard::linesOf(gameDir.filePath(reader)).join(QLatin1Char('\n'));
        EXPECT_TRUE(text.contains(QLatin1String("liveGrantedLines")) ||
                    text.contains(QLatin1String("hasAnyGrantedLines")) ||
                    text.contains(QLatin1String("grantedLinesOf")))
            << reader.toStdString() << " must read the buff's granted lines through the shared accessor";
    }
}
