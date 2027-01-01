/** @file t8_057_cast_and_cost_statics_remaining_forms_alternat_test.cpp
 *  @brief Cast and cost statics, remaining forms: the AlternativeCost shapes that share a reader (Land Grant's
 *         whole-hand reveal, Archive Trap's opponent-search count, Inferno Trap's damage-source count). Lines are
 *         `S:` values in Forge's script syntax; the cards themselves are not copied.
 *  @ingroup Tests
 */

#include <gtest/gtest.h>
#include <libcockatrice/rules/alt_cast_spec.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/count_expr.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/turn_history.h>
#include <memory>

using namespace rules;

namespace
{
AlternativeCostStatic alt(const char *line, const QMap<QString, QString> &svars = {})
{
    return AlternativeCostStatic::parse(ScriptAbility::parse(QString::fromLatin1(line)), svars);
}

QStringList coverageReasons(const char *line, const QMap<QString, QString> &svars = {})
{
    CardFace face;
    face.svars = svars;
    return checkStaticLine(face, ScriptAbility::parse(QString::fromLatin1(line)));
}

BoardView boardWithHistory(const std::shared_ptr<TurnHistory> &history)
{
    BoardView view;
    view.viewerId = 0;
    view.opponentIds = {1, 2};
    view.turnHistory = history;
    return view;
}
} // namespace

// Reveal<1/Hand> shows the whole hand and moves nothing: it is a no-op payment, so Land Grant's alternative cost is
// readable. A typed Reveal is a pick like any other card cost (see classify_cost_part_test); "two cards that share a
// color" is no card filter and stays manual.
TEST(T8_057AlternativeCost, WholeHandRevealIsANoOpPayment)
{
    const char *line = "Mode$ AlternativeCost | ValidSA$ Spell | ValidCard$ Card.Self | ValidPlayer$ You | "
                       "Cost$ Reveal<1/Hand> | EffectZone$ All | CheckSVar$ X | SVarCompare$ EQ0";
    const QMap<QString, QString> svars = {{"X", "Count$ValidHand Land.YouOwn"}};
    EXPECT_TRUE(coverageReasons(line, svars).isEmpty()) << coverageReasons(line, svars).join(',').toStdString();
    const AlternativeCostStatic parsed = alt(line, svars);
    ASSERT_TRUE(parsed.isSupported()) << parsed.reasons.join(", ").toStdString();
    EXPECT_TRUE(parsed.picks.isEmpty());
    EXPECT_TRUE(parsed.cost.parts.isEmpty());

    const AlternativeCostStatic typed =
        alt("Mode$ AlternativeCost | ValidSA$ Spell.Self | EffectZone$ All | Cost$ Reveal<2/SameColor>");
    EXPECT_FALSE(typed.isSupported());
}

// `Count$SearchedLibrary.Opponent` is Archive Trap's gate: each opponent's search this turn is one entry, read from
// the turn history the search effect notes.
TEST(T8_057SearchedLibrary, OpponentSearchesAreCounted)
{
    auto history = std::make_shared<TurnHistory>();
    history->searchedLibrary = {{0, 1}, {1, 2}, {2, 1}};
    const BoardView view = boardWithHistory(history);
    const auto eval = [&view](const char *text) {
        const CountExpr expr = CountExpr::parseAmount(QString::fromLatin1(text), {});
        EXPECT_TRUE(expr.isSupported()) << text << ' ' << expr.unsupported.join(',').toStdString();
        return expr.evaluate(view);
    };
    EXPECT_EQ(eval("Count$SearchedLibrary.Opponent"), 3);
    EXPECT_EQ(eval("Count$SearchedLibrary.You"), 1);
    EXPECT_EQ(eval("Count$SearchedLibrary"), 4);
    // Without a history the count stays unknown rather than answering zero.
    EXPECT_FALSE(
        CountExpr::parseAmount("Count$SearchedLibrary.Opponent", {}).evaluate(boardWithHistory(nullptr)).has_value());
}

TEST(T8_057SearchedLibrary, ArchiveTrapAltCostIsSupported)
{
    const char *line = "Mode$ AlternativeCost | ValidSA$ Spell.Self | EffectZone$ All | Cost$ 0 | CheckSVar$ "
                       "TrapTrigger";
    const QMap<QString, QString> svars = {{"TrapTrigger", "Count$SearchedLibrary.Opponent"}};
    EXPECT_TRUE(coverageReasons(line, svars).isEmpty()) << coverageReasons(line, svars).join(',').toStdString();
    EXPECT_TRUE(alt(line, svars).isSupported());
}

// Inferno Trap's gate counts the creatures that damaged you this turn; the damage-event reader already answers it,
// so the alternative cost stays supported.
TEST(T8_057InfernoTrap, DamageSourceCountIsSupported)
{
    const char *line = "Mode$ AlternativeCost | ValidSA$ Spell.Self | EffectZone$ All | Cost$ R | CheckSVar$ "
                       "CreaturesDmg | SVarCompare$ GE2";
    const QMap<QString, QString> svars = {{"CreaturesDmg", "Count$NumDamageThisTurn Creature You"}};
    EXPECT_TRUE(CountExpr::parseAmount("Count$NumDamageThisTurn Creature You", {}).isSupported());
    EXPECT_TRUE(coverageReasons(line, svars).isEmpty()) << coverageReasons(line, svars).join(',').toStdString();
    EXPECT_TRUE(alt(line, svars).isSupported());
}
