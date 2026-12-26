// t8-121: CastWithFlash Phases/PlayerTurn/Condition$ Ferocious and CantBeActivated Activator$ Player.EnchantedBy.
// Made-up scripts; lines are `S:` values as they appear in Forge scripts.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/cast_restriction.h>
#include <libcockatrice/rules/cost_modifier.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/static_condition.h>

using namespace rules;

namespace
{
CastRestrictionStatic parse(const char *line)
{
    return CastRestrictionStatic::parse(ScriptAbility::parse(QString::fromLatin1(line)));
}
QStringList coverageReasons(const char *line)
{
    CardFace face;
    return checkStaticLine(face, ScriptAbility::parse(QString::fromLatin1(line)));
}
} // namespace

TEST(T8121CastStaticsTest, EndOfTurnOpponentTurnFlashIsRead)
{
    const char *line = "Mode$ CastWithFlash | Phases$ End of Turn | PlayerTurn$ Opponent | ValidSA$ Spell";
    const CastRestrictionStatic s = parse(line);
    EXPECT_TRUE(s.isSupported());
    EXPECT_EQ(s.flashPhase, 10);
    EXPECT_EQ(s.turnOwner, CastRestrictionStatic::TurnOwner::Opponent);
    EXPECT_TRUE(coverageReasons(line).isEmpty());
}

TEST(T8121CastStaticsTest, PhaseAndTurnOnLoyaltyFlashStayManual)
{
    EXPECT_FALSE(parse("Mode$ CastWithFlash | Phases$ End of Turn | ValidSA$ Activated.Loyalty").isSupported());
    EXPECT_FALSE(parse("Mode$ CastWithFlash | PlayerTurn$ Opponent | ValidSA$ Activated.Loyalty").isSupported());
}

TEST(T8121CastStaticsTest, OtherPhaseAndTurnWordsStayManual)
{
    EXPECT_FALSE(parse("Mode$ CastWithFlash | Phases$ Upkeep | ValidSA$ Spell").isSupported());
    EXPECT_FALSE(parse("Mode$ CastWithFlash | PlayerTurn$ Maybe | ValidSA$ Spell").isSupported());
    EXPECT_FALSE(parse("Mode$ CantBeCast | PlayerTurn$ Opponent | ValidSA$ Spell").isSupported());
}

TEST(T8121CastStaticsTest, FerociousConditionIsRead)
{
    const char *line = "Mode$ CastWithFlash | ValidCard$ Card.Self | ValidSA$ Spell | EffectZone$ All | Caster$ You | "
                       "Condition$ Ferocious";
    const CastRestrictionStatic s = parse(line);
    EXPECT_TRUE(s.isSupported());
    EXPECT_EQ(s.condition.named, QStringLiteral("Ferocious"));
    EXPECT_TRUE(coverageReasons(line).isEmpty());
}

TEST(T8121CastStaticsTest, FerociousMeasuresPowerFourCreature)
{
    BoardView board;
    CardFacts big;
    big.types = {"Creature"};
    big.typesKnown = true;
    big.youControl = true;
    big.power = 4;
    big.powerKnown = true;
    CardFacts small = big;
    small.power = 3;
    const StaticCondition cond =
        parse("Mode$ CastWithFlash | ValidSA$ Spell | Caster$ You | Condition$ Ferocious").condition;
    board.battlefield = {small};
    EXPECT_EQ(cond.evaluate(cond.measure(board, {})), Match::No);
    board.battlefield = {small, big};
    EXPECT_EQ(cond.evaluate(cond.measure(board, {})), Match::Yes);
}

TEST(T8121CastStaticsTest, EnchantedActivatorIsRead)
{
    const char *line =
        "Mode$ CantBeActivated | Activator$ Player.EnchantedBy | ValidSA$ Activated.!ManaAbility+!Loyalty";
    const CastRestrictionStatic s = parse(line);
    EXPECT_TRUE(s.isSupported());
    EXPECT_EQ(s.casterSuffix, CastRestrictionStatic::CasterSuffix::EnchantedBy);
    EXPECT_TRUE(coverageReasons(line).isEmpty());
}
