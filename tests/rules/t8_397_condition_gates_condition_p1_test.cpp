// t8-397 Condition gates (part 1): the shared LinkGate reads `Condition$` cast flags (`Kicked <n>`) and
// named conditions from the count table (`Revolt`) on any chain link. Scripts are made-up Forge syntax,
// except the two card shapes the coverage dump listed (Illuminate, Decommission).

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/link_condition.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/static_condition.h>
#include <libcockatrice/rules/turn_history.h>

using namespace rules;

namespace
{
LinkGate gate(const char *text)
{
    return LinkGate::parse(ScriptAbility::parse(text));
}

ScriptAbility link(const char *text)
{
    return ScriptAbility::parse(text);
}

FaceSupport support(const QString &text)
{
    return checkSupport(CardScript::parse(text).faces[0]);
}
} // namespace

TEST(T8_397ConditionGatesConditionP1, KickedCountIsACastFlag)
{
    const LinkGate g = gate("DB$ DealDamage | NumDmg$ 1 | Condition$ Kicked 1");
    EXPECT_TRUE(g.present);
    EXPECT_TRUE(g.isSupported()) << g.reasons.join(' ').toStdString();
    EXPECT_EQ(g.named.named, QStringLiteral("Kicked 1"));
    // Fixed when the spell was cast: no earlier link of the resolve can change it.
    EXPECT_TRUE(g.reads.facts.isEmpty());
    // The resolver owns the key: the effect is judged without it.
    EXPECT_FALSE(
        LinkGate::without(link("DB$ DealDamage | NumDmg$ 1 | Condition$ Kicked 1")).has(QStringLiteral("Condition")));
    // The bare `Kicked` stays with the cast-time reader (alt_cast_spec).
    EXPECT_FALSE(gate("DB$ Draw | NumCards$ 1 | Condition$ Kicked").present);
}

TEST(T8_397ConditionGatesConditionP1, KickedCountReadsTheRecordedKicks)
{
    StaticCondition condition = StaticCondition::parseParams(link("DB$ DealDamage | NumDmg$ 1 | Condition$ Kicked 2"));
    ASSERT_EQ(condition.named, QStringLiteral("Kicked 2"));
    BoardView board;
    EXPECT_EQ(condition.evaluate(condition.measure(board, {})), Match::Unknown); // a manual cast: unknown
    board.timesKicked = 1;
    EXPECT_EQ(condition.evaluate(condition.measure(board, {})), Match::No);
    board.timesKicked = 2;
    EXPECT_EQ(condition.evaluate(condition.measure(board, {})), Match::Yes);
}

TEST(T8_397ConditionGatesConditionP1, RevoltIsTheTurnHistoryCount)
{
    const LinkGate g = gate("DB$ GainLife | LifeAmount$ 3 | Condition$ Revolt");
    EXPECT_TRUE(g.present);
    EXPECT_TRUE(g.isSupported()) << g.reasons.join(' ').toStdString();
    EXPECT_EQ(g.named.named, QStringLiteral("Revolt"));
    // It counts this turn's history, so an earlier link may change it.
    EXPECT_FALSE(g.reads.facts.isEmpty());

    const StaticCondition condition = g.named;
    auto history = std::make_shared<TurnHistory>();
    BoardView board;
    board.turnHistory = history;
    board.viewerId = 1;
    EXPECT_EQ(condition.evaluate(condition.measure(board, {})), Match::No);
    TurnMove move;
    move.from = QStringLiteral("table");
    move.to = QStringLiteral("grave");
    move.controllerId = 1;
    move.facts.typesKnown = true;
    move.facts.types = {QStringLiteral("Creature")};
    history->addMove(move);
    EXPECT_EQ(condition.evaluate(condition.measure(board, {})), Match::Yes);
    // Without the turn history the count is unknown, never false.
    EXPECT_EQ(condition.evaluate(condition.measure(BoardView{}, {})), Match::Unknown);
}

TEST(T8_397ConditionGatesConditionP1, IlluminateIsSupported)
{
    // The card the dump listed: both kicker-gated links read `Kicked 1` / `Kicked 2`.
    const QString text = QStringLiteral(
        "Name:Illuminate\nManaCost:X R\nTypes:Sorcery\nK:Kicker:2 R:3 U\n"
        "A:SP$ DealDamage | ValidTgts$ Creature | NumDmg$ X | SubAbility$ DmgController\n"
        "SVar:DmgController:DB$ DealDamage | Defined$ TargetedController | NumDmg$ X | SubAbility$ DrawYou | "
        "Condition$ Kicked 1\n"
        "SVar:DrawYou:DB$ Draw | NumCards$ X | Defined$ You | Condition$ Kicked 2\n"
        "SVar:X:Count$xPaid\n");
    const FaceSupport s = support(text);
    ASSERT_EQ(s.abilities.size(), 1);
    EXPECT_TRUE(s.abilities[0].supported) << s.abilities[0].reasons.join(", ").toStdString();
}

TEST(T8_397ConditionGatesConditionP1, DecommissionIsSupported)
{
    // The GainLife link behind a Destroy reads `Condition$ Revolt`: it is measured when the step runs.
    const QString text = QStringLiteral("Name:Decommission\nManaCost:2 W\nTypes:Instant\n"
                                        "A:SP$ Destroy | ValidTgts$ Artifact,Enchantment | SubAbility$ DBGainLife\n"
                                        "SVar:DBGainLife:DB$ GainLife | Condition$ Revolt | LifeAmount$ 3\n");
    const FaceSupport s = support(text);
    ASSERT_EQ(s.abilities.size(), 1);
    EXPECT_TRUE(s.abilities[0].supported) << s.abilities[0].reasons.join(", ").toStdString();
}

TEST(T8_397ConditionGatesConditionP1, BargainStaysManualUntilTheSacrificeIsRecorded)
{
    // Rowan's Grim Search: `Condition$ Bargain` reads whether the bargain cost was paid, which the server does
    // not record (K:Bargain has no cost reader). The reason stays; the PR names it Still manual.
    const LinkGate g = gate("DB$ Dig | DigNum$ 4 | Condition$ Bargain");
    EXPECT_TRUE(g.present);
    EXPECT_FALSE(g.isSupported());
    EXPECT_TRUE(g.reasons.contains(QStringLiteral("param:Dig.Condition"))) << g.reasons.join(' ').toStdString();
    EXPECT_TRUE(g.reasons.contains(QStringLiteral("condition:Bargain"))) << g.reasons.join(' ').toStdString();
}
