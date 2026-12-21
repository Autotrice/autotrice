/**
 * @file t6u_static_granted_d_test.cpp
 * @brief u-static-granted-d: static modes and parameters from the ungrouped bucket that a shared reader now reads
 *        (ManaConvert hosted from the command zone, NumLoyaltyAct naming its own Effect source).
 * Scripts are made-up cards; lines are `S:` values as they appear in Forge scripts.
 */

#include <QMap>
#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/cast_restriction.h>
#include <libcockatrice/rules/lose_abilities.h>
#include <libcockatrice/rules/mana_convert_spec.h>

using namespace rules;

namespace
{
ManaConvertStatic manaConvert(const char *params)
{
    const ScriptAbility line =
        ScriptAbility::parse(QStringLiteral("Mode$ ManaConvert | ") + QString::fromLatin1(params));
    return ManaConvertStatic::parse(line);
}

CastRestrictionStatic castRestriction(const char *params)
{
    return CastRestrictionStatic::parse(ScriptAbility::parse(QString::fromLatin1(params)));
}
} // namespace

TEST(T6uStaticGrantedD, ManaConvertWorksFromTheCommandZone)
{
    // A conspiracy in the command zone: "you may spend mana as though it were mana of any color".
    const ManaConvertStatic conspiracy =
        manaConvert("EffectZone$ Command | ValidPlayer$ You | ValidSA$ Spell | ManaConversion$ AnyType->AnyColor");
    EXPECT_TRUE(conspiracy.present);
    EXPECT_TRUE(conspiracy.reasons.isEmpty()) << conspiracy.reasons.join(',').toStdString();
    EXPECT_TRUE(conspiracy.isSupported());
}

TEST(T6uStaticGrantedD, ManaConvertStillRefusesAZoneTheWalkDoesNotHostFrom)
{
    // Only the battlefield and the command zone are read; the hand is not.
    const ManaConvertStatic fromHand =
        manaConvert("EffectZone$ Hand | ValidPlayer$ You | ManaConversion$ AnyType->AnyColor");
    EXPECT_FALSE(fromHand.reasons.isEmpty());
    EXPECT_TRUE(fromHand.reasons.contains(QStringLiteral("effect-zone.Hand")));
}

TEST(T6uStaticGrantedD, NumLoyaltyActNamesItsOwnEffectSource)
{
    const CastRestrictionStatic spec =
        castRestriction("Mode$ NumLoyaltyAct | ValidCard$ Card.EffectSource | Additional$ 2 | OnlySourceAbs$ True");
    EXPECT_TRUE(spec.isSupported()) << spec.reasons.join(',').toStdString();
    EXPECT_TRUE(spec.effectSource);
    EXPECT_TRUE(spec.onlySourceAbs);
    EXPECT_EQ(spec.loyaltyAdditional, 2);
    EXPECT_FALSE(spec.loyaltyTwice);
}

TEST(T6uStaticGrantedD, LoseAbilitiesReadsTheCombatRestrictionBesideIt)
{
    // "another target permanent loses all abilities and can't attack or block": the hidden keyword is the combat
    // restriction's, judged from the same line.
    const ScriptAbility line = ScriptAbility::parse(QStringLiteral(
        "Mode$ Continuous | Affected$ Card.IsRemembered | AddHiddenKeyword$ CARDNAME can't attack or block. | "
        "RemoveAllAbilities$ True"));
    const LoseAbilitiesStatic lose = LoseAbilitiesStatic::parse(line, {});
    EXPECT_TRUE(lose.present);
    EXPECT_TRUE(lose.supported()) << lose.unsupported.join(',').toStdString();
}

TEST(T6uStaticGrantedD, LoseAbilitiesKeepsAnUnreadHiddenKeywordManual)
{
    const ScriptAbility line = ScriptAbility::parse(
        QStringLiteral("Mode$ Continuous | Affected$ Card.IsRemembered | AddHiddenKeyword$ CARDNAME is awesome. | "
                       "RemoveAllAbilities$ True"));
    EXPECT_FALSE(LoseAbilitiesStatic::parse(line, {}).supported());
}

TEST(T6uStaticGrantedD, NumLoyaltyActKeepsTheOtherSourceFormsManual)
{
    // `!EffectSource` is the negation, which nothing would enforce.
    const CastRestrictionStatic negated =
        castRestriction("Mode$ NumLoyaltyAct | ValidCard$ Card.!EffectSource | Twice$ True");
    EXPECT_FALSE(negated.reasons.isEmpty());
    // OnlySourceAbs$ has to be True to be the source-only limit.
    const CastRestrictionStatic notTrue =
        castRestriction("Mode$ NumLoyaltyAct | ValidCard$ Planeswalker.YouCtrl | Additional$ 1 | OnlySourceAbs$ False");
    EXPECT_FALSE(notTrue.reasons.isEmpty());
    EXPECT_FALSE(notTrue.onlySourceAbs);
}
