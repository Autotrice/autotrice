// I1: CantBeCast forms. Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/cast_restriction.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
CastRestrictionStatic parse(const char *line)
{
    return CastRestrictionStatic::parse(ScriptAbility::parse(QString::fromLatin1(line)));
}
QStringList reasons(const char *line)
{
    CardFace face;
    return checkStaticLine(face, ScriptAbility::parse(QString::fromLatin1(line)));
}
} // namespace

TEST(CantBeCastFormsSpecTest, OpponentWhoAttackedIsRead)
{
    const auto s = parse("Mode$ CantBeCast | ValidCard$ Card | Caster$ Opponent.attackedWithCreaturesThisTurn");
    EXPECT_TRUE(s.isSupported());
    EXPECT_TRUE(s.casterAttackedThisTurn);
    EXPECT_EQ(s.who, ValidSelector::PlayerWord::Opponent);
    EXPECT_TRUE(
        reasons("Mode$ CantBeCast | ValidCard$ Card | Caster$ Opponent.attackedWithCreaturesThisTurn").isEmpty());
}

TEST(CantBeCastFormsSpecTest, YouWhoAttackedIsRead)
{
    const auto s = parse("Mode$ CantBeCast | ValidCard$ Card | Caster$ You.attackedWithCreaturesThisTurn");
    EXPECT_TRUE(s.isSupported());
    EXPECT_TRUE(s.casterAttackedThisTurn);
    EXPECT_EQ(s.who, ValidSelector::PlayerWord::You);
}

TEST(CantBeCastFormsSpecTest, PlainCasterDoesNotSetTheAttackFlag)
{
    EXPECT_FALSE(parse("Mode$ CantBeCast | ValidCard$ Card | Caster$ Opponent").casterAttackedThisTurn);
}

TEST(CantBeCastFormsSpecTest, UnreadableAttackQualifiersStayManual)
{
    // Player word has no controller side, activations are not read, and the other attack words stay manual.
    EXPECT_FALSE(
        reasons("Mode$ CantBeCast | ValidCard$ Card | Caster$ Player.attackedWithCreaturesThisTurn").isEmpty());
    EXPECT_FALSE(reasons("Mode$ CantBeActivated | ValidCard$ Card | Activator$ Opponent.attackedWithCreaturesThisTurn")
                     .isEmpty());
    EXPECT_FALSE(reasons("Mode$ CantBeCast | ValidCard$ Card | Caster$ Player.attackedBySourceThisCombat").isEmpty());
    EXPECT_FALSE(reasons("Mode$ CantBeCast | ValidCard$ Card | Caster$ Player.EnchantedBy").isEmpty());
}
