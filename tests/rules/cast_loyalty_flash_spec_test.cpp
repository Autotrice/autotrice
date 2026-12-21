// W23-1: NumLoyaltyAct (Twice/Additional) and the cmcGT form of CantBeCast.
// Scripts are made-up cards; lines are `S:` values as they appear in Forge scripts (CR 606.3, 101.2).

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/cast_restriction.h>
#include <libcockatrice/rules/cost_modifier.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>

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

TEST(CastLoyaltyFlashSpecTest, TwiceIsRead)
{
    const CastRestrictionStatic s =
        parse("Mode$ NumLoyaltyAct | ValidCard$ Planeswalker.YouCtrl | Twice$ True | Description$ twice");
    EXPECT_EQ(s.kind, CastRestrictionStatic::NumLoyaltyAct);
    EXPECT_TRUE(s.isSupported());
    EXPECT_TRUE(s.loyaltyTwice);
    EXPECT_EQ(s.loyaltyAdditional, 0);
    EXPECT_TRUE(coverageReasons("Mode$ NumLoyaltyAct | ValidCard$ Planeswalker.YouCtrl | Twice$ True").isEmpty());
}

TEST(CastLoyaltyFlashSpecTest, AdditionalIsRead)
{
    const CastRestrictionStatic s = parse("Mode$ NumLoyaltyAct | ValidCard$ Planeswalker.YouCtrl | Additional$ 1");
    EXPECT_TRUE(s.isSupported());
    EXPECT_FALSE(s.loyaltyTwice);
    EXPECT_EQ(s.loyaltyAdditional, 1);
    EXPECT_TRUE(coverageReasons("Mode$ NumLoyaltyAct | ValidCard$ Planeswalker.YouCtrl | Additional$ 2").isEmpty());
}

TEST(CastLoyaltyFlashSpecTest, ConditionIsRead)
{
    const char *line = "Mode$ NumLoyaltyAct | CheckSVar$ X | ValidCard$ Planeswalker.YouCtrl | Twice$ True";
    EXPECT_TRUE(parse(line).condition.conditional);
}

TEST(CastLoyaltyFlashSpecTest, MalformedLoyaltyStaysManual)
{
    // Needs exactly one of Twice$ / Additional$, a real number, and a ValidCard$.
    EXPECT_FALSE(coverageReasons("Mode$ NumLoyaltyAct | ValidCard$ Planeswalker.YouCtrl").isEmpty());
    EXPECT_FALSE(coverageReasons("Mode$ NumLoyaltyAct | ValidCard$ Planeswalker.YouCtrl | Twice$ True | Additional$ 1")
                     .isEmpty());
    EXPECT_FALSE(coverageReasons("Mode$ NumLoyaltyAct | ValidCard$ Planeswalker.YouCtrl | Additional$ 0").isEmpty());
    EXPECT_FALSE(coverageReasons("Mode$ NumLoyaltyAct | ValidCard$ Planeswalker.YouCtrl | Additional$ X").isEmpty());
    EXPECT_FALSE(coverageReasons("Mode$ NumLoyaltyAct | Twice$ True").isEmpty());
    // Twice$/Additional$ mean nothing on the other modes.
    EXPECT_FALSE(coverageReasons("Mode$ CantBeCast | ValidCard$ Card | Twice$ True").isEmpty());
}

TEST(CastLoyaltyFlashSpecTest, EffectSourceAndOnlySourceAbsAreRead)
{
    // An Effect-hosted line naming its own source (Comet, Kaito): the selector is the plain card and the server
    // compares it with the line's source.
    const CastRestrictionStatic s = parse(
        "Mode$ NumLoyaltyAct | ValidCard$ Card.EffectSource | Additional$ 2 | OnlySourceAbs$ True");
    EXPECT_TRUE(s.isSupported()) << s.reasons.join(',').toStdString();
    EXPECT_TRUE(s.effectSource);
    EXPECT_TRUE(s.onlySourceAbs);
    EXPECT_EQ(s.loyaltyAdditional, 2);
    EXPECT_TRUE(
        coverageReasons("Mode$ NumLoyaltyAct | ValidCard$ Card.EffectSource | Additional$ 2 | OnlySourceAbs$ True")
            .isEmpty());
    // A value other than True is not the source-only limit.
    EXPECT_FALSE(coverageReasons("Mode$ NumLoyaltyAct | ValidCard$ Card.EffectSource | Additional$ 2 | OnlySourceAbs$ False")
                     .isEmpty());
}

TEST(CastLoyaltyFlashSpecTest, CmcGreaterThanLandsIsRead)
{
    using G = CastRestrictionStatic::CmcGreater;
    const CastRestrictionStatic lands =
        parse("Mode$ CantBeCast | ValidCard$ Card.nonCreature+nonLand | Caster$ Opponent | cmcGT$ Land");
    EXPECT_TRUE(lands.isSupported());
    EXPECT_EQ(lands.cmcGreater, G::CasterLands);
    const CastRestrictionStatic fixed = parse("Mode$ CantBeCast | ValidCard$ Card | Caster$ Player | cmcGT$ 3");
    EXPECT_TRUE(fixed.isSupported());
    EXPECT_EQ(fixed.cmcGreater, G::Fixed);
    EXPECT_EQ(fixed.cmcFixed, 3);
    EXPECT_TRUE(coverageReasons("Mode$ CantBeCast | ValidCard$ Card | Caster$ Opponent | cmcGT$ Land").isEmpty());
}

TEST(CastLoyaltyFlashSpecTest, CmcGreaterStillManualForTurnsAndActivations)
{
    // `Turns` (turns begun) has no counter to read; cmcGT$ means nothing for an activation.
    EXPECT_FALSE(coverageReasons("Mode$ CantBeCast | ValidCard$ Card | cmcGT$ Turns | Caster$ Opponent").isEmpty());
    EXPECT_FALSE(coverageReasons("Mode$ CantBeCast | ValidCard$ Card | cmcGT$ -1").isEmpty());
    EXPECT_FALSE(coverageReasons("Mode$ CantBeActivated | ValidCard$ Card | cmcGT$ Land").isEmpty());
}

TEST(CastLoyaltyFlashSpecTest, DeferredFormsStayManual)
{
    // An unknown selector property stays manual (NamedCard is read since E7; CantRegenerate since
    // static-cantregenerate).
    EXPECT_TRUE(coverageReasons("Mode$ CantRegenerate | ValidCard$ Creature").isEmpty());
    EXPECT_FALSE(coverageReasons("Mode$ CantBeCast | ValidCard$ Card.NamedCardFoo | Caster$ Player").isEmpty());
}
