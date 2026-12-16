// STATIC-OPTIONAL-COST: the Defiler cycle's `Mode$ OptionalCost | Cost$ PayLife<N> | ReduceColor$ <colour>` static is
// vouched for (the server keeps auto-pay off for the spells it covers); other additional-cost shapes stay manual.
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/alt_cast_spec.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/count_expr.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QStringList reasonsOf(const char *staticLine)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Artifact\nS:") + QString::fromLatin1(staticLine) +
                         QLatin1Char('\n');
    return checkSupport(CardScript::parse(text).faces[0]).vetoReasons;
}

bool optionalCostRefused(const char *staticLine)
{
    return reasonsOf(staticLine).contains(QStringLiteral("static:OptionalCost"));
}
} // namespace

TEST(StaticOptionalCostSpecTest, DefilerShapeIsSupported)
{
    for (const char *colour : {"W", "U", "B", "R", "G"}) {
        const QByteArray line =
            QByteArray("Mode$ OptionalCost | ValidCard$ Permanent.Green | ValidSA$ Spell | Activator$ "
                       "You | Cost$ PayLife<2> | ReduceColor$ ") +
            colour + " | Description$ x";
        EXPECT_TRUE(reasonsOf(line.constData()).isEmpty()) << colour;
    }
}

TEST(StaticOptionalCostSpecTest, OtherAdditionalCostsStayManual)
{
    // Not the spell itself: another card's optional cost is not something the server can place.
    EXPECT_TRUE(optionalCostRefused("Mode$ OptionalCost | EffectZone$ All | ValidCard$ Creature.YouCtrl | ValidSA$ "
                                    "Spell | Cost$ Blight<1> | Description$ x"));
    EXPECT_TRUE(optionalCostRefused("Mode$ OptionalCost | EffectZone$ All | ValidCard$ Card.Self | ValidSA$ Spell | "
                                    "Activator$ Opponent | Cost$ 2 R | Description$ x"));
}

TEST(StaticOptionalCostSpecTest, DefilerVariationsStayManual)
{
    // No ReduceColor, a non-colour, other activators / spell kinds, another zone and an unknown param are refused.
    EXPECT_TRUE(
        optionalCostRefused("Mode$ OptionalCost | ValidCard$ Permanent.Green | ValidSA$ Spell | Activator$ You | "
                            "Cost$ PayLife<2>"));
    EXPECT_TRUE(
        optionalCostRefused("Mode$ OptionalCost | ValidCard$ Permanent.Green | ValidSA$ Spell | Activator$ You | "
                            "Cost$ PayLife<2> | ReduceColor$ X"));
    EXPECT_TRUE(
        optionalCostRefused("Mode$ OptionalCost | ValidCard$ Permanent.Green | ValidSA$ Spell | Activator$ Opponent "
                            "| Cost$ PayLife<2> | ReduceColor$ G"));
    EXPECT_TRUE(optionalCostRefused("Mode$ OptionalCost | ValidCard$ Permanent.Green | ValidSA$ Activated | Activator$ "
                                    "You | Cost$ PayLife<2> | ReduceColor$ G"));
    EXPECT_TRUE(
        optionalCostRefused("Mode$ OptionalCost | ValidCard$ Permanent.Green | ValidSA$ Spell | Activator$ You | "
                            "Cost$ PayLife<2> | ReduceColor$ G | EffectZone$ Graveyard"));
    EXPECT_TRUE(
        optionalCostRefused("Mode$ OptionalCost | ValidCard$ Permanent.Green | ValidSA$ Spell | Activator$ You | "
                            "Cost$ PayLife<2> | ReduceColor$ G | Bogus$ 1"));
    EXPECT_TRUE(
        optionalCostRefused("Mode$ OptionalCost | ValidCard$ Permanent.Green | ValidSA$ Spell | Activator$ You | "
                            "Cost$ PayLife<X> | ReduceColor$ G"));
}

// ---- the spell's own "additional cost" form: Card.Self | Spell | EffectZone$ All ----

TEST(StaticOptionalCostSpecTest, OwnSpellFormIsSupportedForAnyCost)
{
    // Made-up faces: whatever the cost is, the payer pays it by hand and the server only keeps auto-pay off.
    for (const char *cost : {"CollectEvidence<6>", "Behold<1/Dragon>", "Reveal<1/Dragon>", "Blight<1>", "Waterbend<10>",
                             "Sac<1/Creature.nonDemon/non-Demon creature>", "2 R", "ExileFromGrave<1/Card>"}) {
        const QByteArray line = QByteArray("Mode$ OptionalCost | EffectZone$ All | ValidCard$ Card.Self | ValidSA$ "
                                           "Spell | Cost$ ") +
                                cost + " | Description$ x";
        EXPECT_FALSE(optionalCostRefused(line.constData())) << cost;
    }
    // EffectZone is optional; AI hints are ignored.
    EXPECT_FALSE(optionalCostRefused("Mode$ OptionalCost | ValidCard$ Card.Self | ValidSA$ Spell | Cost$ Blight<1>"));
    EXPECT_FALSE(optionalCostRefused("Mode$ OptionalCost | EffectZone$ All | ValidCard$ Card.Self | ValidSA$ Spell | "
                                     "Cost$ Blight<1> | AILogic$ x"));
}

TEST(StaticOptionalCostSpecTest, OwnSpellVariationsStayManual)
{
    // Another card, an activated ability, a missing cost, another zone, an activator and an unknown param.
    EXPECT_TRUE(optionalCostRefused("Mode$ OptionalCost | EffectZone$ All | ValidCard$ Creature | ValidSA$ Spell | "
                                    "Cost$ Blight<1>"));
    EXPECT_TRUE(optionalCostRefused("Mode$ OptionalCost | EffectZone$ All | ValidCard$ Card.Self | ValidSA$ "
                                    "Activated | Cost$ Blight<1>"));
    EXPECT_TRUE(optionalCostRefused("Mode$ OptionalCost | EffectZone$ All | ValidCard$ Card.Self | ValidSA$ Spell"));
    EXPECT_TRUE(optionalCostRefused("Mode$ OptionalCost | EffectZone$ Graveyard | ValidCard$ Card.Self | ValidSA$ "
                                    "Spell | Cost$ Blight<1>"));
    EXPECT_TRUE(optionalCostRefused("Mode$ OptionalCost | EffectZone$ All | ValidCard$ Card.Self | ValidSA$ Spell | "
                                    "Activator$ You | Cost$ Blight<1>"));
    EXPECT_TRUE(optionalCostRefused("Mode$ OptionalCost | EffectZone$ All | ValidCard$ Card.Self | ValidSA$ Spell | "
                                    "Cost$ Blight<1> | Bogus$ 1"));
}

// ---- reading whether it was paid ----

namespace
{
ScriptAbility link(const char *text)
{
    return ScriptAbility::parse(QString::fromLatin1(text));
}

CardFace face(const char *extra)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\n"
                                        "S:Mode$ OptionalCost | EffectZone$ All | ValidCard$ Card.Self | ValidSA$ "
                                        "Spell | Cost$ Blight<1>\n") +
                         QString::fromLatin1(extra) + QLatin1Char('\n');
    return CardScript::parse(text).faces[0];
}
} // namespace

TEST(StaticOptionalCostSpecTest, PaidGateReadsTrueAndFalseOnly)
{
    EXPECT_EQ(optionalPaidGateOf(link("DB$ Draw | Condition$ OptionalCost | ConditionOptionalPaid$ True")),
              OptionalPaidGate::IfPaid);
    EXPECT_EQ(optionalPaidGateOf(link("DB$ Draw | Condition$ OptionalCost | ConditionOptionalPaid$ False")),
              OptionalPaidGate::IfNotPaid);
    EXPECT_EQ(optionalPaidGateOf(link("DB$ Draw | Condition$ OptionalCost")), OptionalPaidGate::Unreadable);
    EXPECT_EQ(optionalPaidGateOf(link("DB$ Draw | Condition$ OptionalCost | ConditionOptionalPaid$ Maybe")),
              OptionalPaidGate::Unreadable);
    EXPECT_EQ(optionalPaidGateOf(link("DB$ Draw | Condition$ Kicked")), OptionalPaidGate::None);
    EXPECT_EQ(optionalPaidGateOf(link("DB$ Draw")), OptionalPaidGate::None);
    const ScriptAbility stripped =
        withoutOptionalPaidGate(link("DB$ Draw | NumCards$ 2 | Condition$ OptionalCost | ConditionOptionalPaid$ True"));
    EXPECT_FALSE(stripped.has(QStringLiteral("Condition")));
    EXPECT_FALSE(stripped.has(QStringLiteral("ConditionOptionalPaid")));
    EXPECT_EQ(stripped.param(QStringLiteral("NumCards")), "2");
}

TEST(StaticOptionalCostSpecTest, GatedSpellLinkIsSupportedAndUnreadableGateIsNot)
{
    const QString reason = QStringLiteral("optionalcost:condition");
    const QMap<QString, QString> svars;
    EXPECT_TRUE(checkAbilityLink(link("DB$ GainLife | LifeAmount$ 2 | Condition$ OptionalCost | "
                                      "ConditionOptionalPaid$ True"),
                                 false, &svars, {}, false)
                    .isEmpty());
    EXPECT_TRUE(checkAbilityLink(link("DB$ GainLife | LifeAmount$ 2 | Condition$ OptionalCost | "
                                      "ConditionOptionalPaid$ False"),
                                 false, &svars, {}, false)
                    .isEmpty());
    EXPECT_TRUE(
        checkAbilityLink(link("DB$ GainLife | LifeAmount$ 2 | Condition$ OptionalCost"), false, &svars, {}, false)
            .contains(reason));
}

TEST(StaticOptionalCostSpecTest, FaceThatReadsThePaidAnswer)
{
    EXPECT_TRUE(readsOptionalCostPaid(
        face("A:SP$ GainLife | LifeAmount$ 2 | Condition$ OptionalCost | ConditionOptionalPaid$ True")));
    EXPECT_TRUE(readsOptionalCostPaid(face("A:SP$ Draw | NumCards$ X\nSVar:X:Count$OptionalGenericCostPaid.3.2")));
    EXPECT_FALSE(readsOptionalCostPaid(face("A:SP$ GainLife | LifeAmount$ 2")));
    // No static of its own: nothing to ask about.
    const CardFace none = CardScript::parse(QStringLiteral("Name:T\nManaCost:1\nTypes:Sorcery\n"
                                                           "A:SP$ GainLife | LifeAmount$ 2 | Condition$ OptionalCost | "
                                                           "ConditionOptionalPaid$ True\n"))
                              .faces[0];
    EXPECT_FALSE(readsOptionalCostPaid(none));
}

TEST(StaticOptionalCostSpecTest, PaidCountAnswersOnlyOnceKnown)
{
    const QMap<QString, QString> svars = {{"Y", "Number$4"}};
    const CountExpr expr = CountExpr::parseAmount(QStringLiteral("Count$OptionalGenericCostPaid.3.2"), svars);
    ASSERT_TRUE(expr.isSupported());
    BoardView board;
    EXPECT_EQ(expr.evaluate(board), std::nullopt); // not asked yet: stays manual
    board.optionalCostPaid = true;
    EXPECT_EQ(expr.evaluate(board), 3);
    board.optionalCostPaid = false;
    EXPECT_EQ(expr.evaluate(board), 2);
    EXPECT_FALSE(CountExpr::parseAmount(QStringLiteral("Count$OptionalGenericCostPaid.3"), svars).isSupported());
    const CountExpr named = CountExpr::parseAmount(QStringLiteral("Count$OptionalGenericCostPaid.Y.0"), svars);
    board.optionalCostPaid = true;
    EXPECT_EQ(named.evaluate(board), 4);
}
