/** @file special_cost_restriction_test.cpp
 *  @brief F4-S7: restricted mana judged for cycling/unearth (abilities) and for the special actions of foretelling and
 *         turning a card face up (CR 116.2b, 702.143a): `Static.isTurnFaceUp`, `Static.MorphUp`, `Static.Foretelling`.
 *  @ingroup Tests
 */
#include <gtest/gtest.h>
#include <libcockatrice/rules/restricted_mana.h>

using namespace rules;

namespace
{
SpendPurpose purposeOf(SpendPurpose::Kind kind)
{
    SpendPurpose p;
    p.kind = kind;
    p.facts.youControl = true;
    return p;
}

SpendPurpose turnUp(const QString &keyword, bool creatureKnown = true)
{
    SpendPurpose p = purposeOf(SpendPurpose::TurnFaceUp);
    p.facts.typesKnown = creatureKnown;
    if (creatureKnown) {
        p.facts.types = {QStringLiteral("Creature")};
    }
    p.turnUpKeyword = keyword;
    return p;
}

Match allows(const QString &text, const SpendPurpose &p)
{
    return ManaRestriction::parse(text).allows(p);
}
} // namespace

TEST(SpecialCostRestriction, StaticWordsAreReadable)
{
    for (const char *text : {"Static.isTurnFaceUp", "Static.MorphUp", "Static.Foretelling", "Static.isTurnFaceUp+Creature"}) {
        EXPECT_TRUE(ManaRestriction::parse(text).isReadable()) << text;
    }
    for (const char *text : {"Static.Equip", "Static.ManifestUp", "Static.Unlock", "Static.CumulativeUpkeep",
                             "Static.", "Static.Creature"}) {
        EXPECT_FALSE(ManaRestriction::parse(text).isReadable()) << text;
        EXPECT_EQ(allows(text, turnUp("Morph")), Match::Unknown) << text;
        EXPECT_EQ(allows(text, purposeOf(SpendPurpose::Foretell)), Match::Unknown) << text;
    }
}

TEST(SpecialCostRestriction, TurnFaceUpIsYesOnlyForTurningUp)
{
    EXPECT_EQ(allows("Static.isTurnFaceUp", turnUp("Morph")), Match::Yes);
    EXPECT_EQ(allows("Static.isTurnFaceUp", turnUp("Disguise")), Match::Yes);
    EXPECT_EQ(allows("Static.isTurnFaceUp", purposeOf(SpendPurpose::Foretell)), Match::No);
    EXPECT_EQ(allows("Static.isTurnFaceUp", purposeOf(SpendPurpose::Ability)), Match::No);
    EXPECT_EQ(allows("Static.isTurnFaceUp", purposeOf(SpendPurpose::Spell)), Match::No);
    EXPECT_EQ(allows("Static.isTurnFaceUp", purposeOf(SpendPurpose::Other)), Match::Unknown);
}

TEST(SpecialCostRestriction, CreatureNeedsKnownFacts)
{
    EXPECT_EQ(allows("Static.isTurnFaceUp+Creature", turnUp("Morph")), Match::Yes);
    EXPECT_EQ(allows("Static.isTurnFaceUp+Creature", turnUp("Morph", false)), Match::Unknown);
    EXPECT_EQ(allows("Static.isTurnFaceUp+Creature", purposeOf(SpendPurpose::Foretell)), Match::No);
}

TEST(SpecialCostRestriction, MorphUpIsMorphOnly)
{
    EXPECT_EQ(allows("Static.MorphUp", turnUp("Morph")), Match::Yes);
    EXPECT_EQ(allows("Static.MorphUp", turnUp("Disguise")), Match::Unknown);
    EXPECT_EQ(allows("Static.MorphUp", turnUp(QString())), Match::Unknown);
    EXPECT_EQ(allows("Static.MorphUp", purposeOf(SpendPurpose::Foretell)), Match::No);
}

TEST(SpecialCostRestriction, Foretelling)
{
    EXPECT_EQ(allows("Static.Foretelling", purposeOf(SpendPurpose::Foretell)), Match::Yes);
    EXPECT_EQ(allows("Static.Foretelling", turnUp("Morph")), Match::No);
    EXPECT_EQ(allows("Static.Foretelling", purposeOf(SpendPurpose::Ability)), Match::No);
    EXPECT_EQ(allows("Static.Foretelling+Creature", purposeOf(SpendPurpose::Foretell)), Match::Unknown)
        << "a card in hand is hidden: its type is not said";
}

TEST(SpecialCostRestriction, ASpecialActionIsNeitherASpellNorAnActivatedAbility)
{
    for (const SpendPurpose::Kind kind : {SpendPurpose::TurnFaceUp, SpendPurpose::Foretell}) {
        const SpendPurpose p = purposeOf(kind);
        EXPECT_EQ(allows("Spell", p), Match::No);
        EXPECT_EQ(allows("Spell.Creature", p), Match::No);
        EXPECT_EQ(allows("Activated", p), Match::No);
        EXPECT_EQ(allows("Activated.Creature", p), Match::No);
        EXPECT_EQ(allows("nonSpell", p), Match::Yes);
        EXPECT_EQ(allows("CantCastSpellFromHand", p), Match::Yes);
        EXPECT_EQ(allows("CantCastNonArtifactSpells", p), Match::Yes);
        EXPECT_EQ(allows("Spell,Static.isTurnFaceUp,Static.Foretelling", p), Match::Yes);
    }
    EXPECT_EQ(allows("Spell", purposeOf(SpendPurpose::Other)), Match::Unknown);
}

TEST(SpecialCostRestriction, CyclingAndUnearthAreActivatedAbilities)
{
    SpendPurpose p = purposeOf(SpendPurpose::Ability);
    p.facts.typesKnown = true;
    p.facts.types = {QStringLiteral("Creature")};
    EXPECT_EQ(allows("Activated", p), Match::Yes);
    EXPECT_EQ(allows("Activated.Creature", p), Match::Yes);
    EXPECT_EQ(allows("Spell", p), Match::No);
    EXPECT_EQ(allows("Activated.inZoneBattlefield", p), Match::No) << "cycled from hand, not on the battlefield";
    EXPECT_EQ(allows("nonSpell", p), Match::Yes);
}

TEST(SpecialCostRestriction, CostFactsApplyToSpecialActions)
{
    SpendPurpose p = purposeOf(SpendPurpose::TurnFaceUp);
    EXPECT_EQ(allows("CostContainsX", p), Match::Unknown);
    p.costKnown = true;
    EXPECT_EQ(allows("CostContainsX", p), Match::No);
    p.costHasX = true;
    EXPECT_EQ(allows("CostContainsX", p), Match::Yes);
}

TEST(SpecialCostRestriction, Describe)
{
    EXPECT_EQ(ManaRestriction::parse("Static.isTurnFaceUp").describe(), "turning a permanent face up");
    EXPECT_EQ(ManaRestriction::parse("Static.isTurnFaceUp+Creature").describe(), "turning a creature face up");
    EXPECT_EQ(ManaRestriction::parse("Static.MorphUp").describe(), "turning a morph face up");
    EXPECT_EQ(ManaRestriction::parse("Static.Foretelling").describe(), "foretelling a card");
    EXPECT_EQ(ManaRestriction::parse("Spell.Creature,Static.isTurnFaceUp+Creature").describe(),
              "creature spells or turning a creature face up");
}
