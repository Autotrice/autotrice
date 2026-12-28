// t5a-sel-card-state-flags: plain card state/history flags in Valid$ selectors.
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/valid_selector.h>

using namespace rules;

namespace
{
CardFacts creature()
{
    CardFacts f;
    f.typesKnown = true;
    f.types = {QStringLiteral("Creature")};
    f.keywordsKnown = true;
    return f;
}

Match match(const char *form, const CardFacts &facts)
{
    return ValidSelector::parse(form).matches(facts);
}
} // namespace

TEST(T5SelCardStateFlags, PlainFlagsParse)
{
    for (const char *form :
         {"Creature.Damaged", "Card.dealtDamagetoAny", "Card.!dealtDamagetoAny", "Card.Party", "Permanent.Curse",
          "Creature.IsSaddled", "Card.DoubleFaced", "Creature.NoAbilities", "Card.IsRenowned", "Card.Transformed",
          "Card.milledThisTurn", "Creature.hasKeywordEnchant:Creature", "Creature.hasKeywordLandwalk:Island",
          "Card.withoutSuspend", "Card.withTypeCycling", "Aura.Other.YouOwn"}) {
        const ValidSelector s = ValidSelector::parse(form);
        EXPECT_TRUE(s.isSupported()) << form << " unsupported: " << s.unsupported.join(',').toStdString();
    }
}

TEST(T5SelCardStateFlags, DamagedReadsMarkedDamage)
{
    CardFacts f = creature();
    EXPECT_EQ(match("Creature.Damaged", f), Match::Unknown);
    f.dealtDamageKnown = true;
    EXPECT_EQ(match("Creature.Damaged", f), Match::No);
    f.dealtDamage = true;
    EXPECT_EQ(match("Creature.Damaged", f), Match::Yes);
}

TEST(T5SelCardStateFlags, DealtDamageToAnyReadsTheTurnHistory)
{
    CardFacts f = creature();
    EXPECT_EQ(match("Card.dealtDamagetoAny", f), Match::Unknown);
    f.dealtDamageByKnown = true;
    EXPECT_EQ(match("Card.dealtDamagetoAny", f), Match::No);
    EXPECT_EQ(match("Card.!dealtDamagetoAny", f), Match::Yes);
    f.dealtDamageByThisTurn = true;
    EXPECT_EQ(match("Card.dealtDamagetoAny", f), Match::Yes);
    EXPECT_EQ(match("Card.!dealtDamagetoAny", f), Match::No);
    // Damage dealt in an earlier turn still counts.
    f.dealtDamageByThisTurn = false;
    f.dealtDamageEarlier = true;
    EXPECT_EQ(match("Card.dealtDamagetoAny", f), Match::Yes);
}

TEST(T5SelCardStateFlags, PartyIsOneOfTheFourClasses)
{
    for (const char *partyClass : {"Cleric", "Rogue", "Warrior", "Wizard"}) {
        CardFacts f = creature();
        f.types.append(QLatin1String(partyClass));
        EXPECT_EQ(match("Card.Party", f), Match::Yes) << partyClass;
    }
    CardFacts soldier = creature();
    soldier.types.append(QStringLiteral("Soldier"));
    EXPECT_EQ(match("Card.Party", soldier), Match::No);
    CardFacts unknown;
    EXPECT_EQ(match("Card.Party", unknown), Match::Unknown);
}

TEST(T5SelCardStateFlags, CurseIsASubtype)
{
    CardFacts f;
    f.typesKnown = true;
    f.types = {QStringLiteral("Enchantment"), QStringLiteral("Aura"), QStringLiteral("Curse")};
    EXPECT_EQ(match("Permanent.Curse", f), Match::Yes);
    f.types.removeLast();
    EXPECT_EQ(match("Permanent.Curse", f), Match::No);
}

TEST(T5SelCardStateFlags, IsSaddledReadsTheTurnRecord)
{
    CardFacts f = creature();
    EXPECT_EQ(match("Creature.IsSaddled", f), Match::Unknown);
    f.saddledThisTurnKnown = true;
    EXPECT_EQ(match("Creature.IsSaddled", f), Match::No);
    f.saddledThisTurn = true;
    EXPECT_EQ(match("Creature.IsSaddled", f), Match::Yes);
}

TEST(T5SelCardStateFlags, ParameterisedHasKeywordForms)
{
    CardFacts f = creature();
    f.keywords = {QStringLiteral("Enchant:Creature:creature"), QStringLiteral("Landwalk:Island")};
    EXPECT_EQ(match("Creature.hasKeywordEnchant:Creature", f), Match::Yes);
    EXPECT_EQ(match("Creature.hasKeywordEnchant:Land", f), Match::No);
    EXPECT_EQ(match("Creature.hasKeywordLandwalk:Island", f), Match::Yes);
    EXPECT_EQ(match("Creature.hasKeywordLandwalk:Forest", f), Match::No);
    f.keywordsKnown = false;
    EXPECT_EQ(match("Creature.hasKeywordEnchant:Creature", f), Match::Unknown);
}

TEST(T5SelCardStateFlags, DottedPropertiesAreReadAsTheirParts)
{
    // `Aura.Other.YouOwn`: the base is Aura, then two properties separated by a dot.
    CardFacts f;
    f.typesKnown = true;
    f.types = {QStringLiteral("Enchantment"), QStringLiteral("Aura")};
    f.ownerKnown = true;
    f.youOwn = true;
    f.isSource = false;
    EXPECT_EQ(match("Aura.Other.YouOwn", f), Match::Yes);
    f.youOwn = false;
    EXPECT_EQ(match("Aura.Other.YouOwn", f), Match::No);
}

TEST(T5SelCardStateFlags, CyclingKeywords)
{
    // Type cycling is a keyword like any other; suspend is one too.
    CardFacts f = creature();
    f.keywords = {QStringLiteral("TypeCycling:Basic:2")};
    EXPECT_EQ(match("Card.withTypeCycling", f), Match::Yes);
    EXPECT_EQ(match("Card.withCycling", f), Match::No);
    f.keywords = {QStringLiteral("Flying")};
    EXPECT_EQ(match("Card.withoutSuspend", f), Match::Yes);
    f.keywords = {QStringLiteral("Suspend:2")};
    EXPECT_EQ(match("Card.withoutSuspend", f), Match::No);
    f.keywordsKnown = false;
    EXPECT_EQ(match("Card.withoutSuspend", f), Match::Unknown);
}

TEST(T5SelCardStateFlags, DoubleFacedAndTransformed)
{
    CardFacts f = creature();
    EXPECT_EQ(match("Card.DoubleFaced", f), Match::Unknown);
    f.doubleFacedKnown = true;
    EXPECT_EQ(match("Card.DoubleFaced", f), Match::No);
    f.doubleFaced = true;
    EXPECT_EQ(match("Card.DoubleFaced", f), Match::Yes);

    EXPECT_EQ(match("Card.Transformed", f), Match::Unknown);
    f.transformedKnown = true;
    EXPECT_EQ(match("Card.Transformed", f), Match::No);
    f.transformed = true;
    EXPECT_EQ(match("Card.Transformed", f), Match::Yes);
}

TEST(T5SelCardStateFlags, NoAbilities)
{
    CardFacts f = creature();
    EXPECT_EQ(match("Creature.NoAbilities", f), Match::Unknown);
    f.noAbilitiesKnown = true;
    f.noAbilities = true;
    EXPECT_EQ(match("Creature.NoAbilities", f), Match::Yes);
    f.noAbilities = false;
    EXPECT_EQ(match("Creature.NoAbilities", f), Match::No);
}

TEST(T5SelCardStateFlags, IsRenowned)
{
    CardFacts f = creature();
    EXPECT_EQ(match("Card.IsRenowned", f), Match::Unknown);
    f.renownedKnown = true;
    EXPECT_EQ(match("Card.IsRenowned", f), Match::No);
    f.renowned = true;
    EXPECT_EQ(match("Card.IsRenowned", f), Match::Yes);
}

TEST(T5SelCardStateFlags, MilledThisTurn)
{
    CardFacts f = creature();
    EXPECT_EQ(match("Card.milledThisTurn", f), Match::Unknown);
    f.milledThisTurnKnown = true;
    EXPECT_EQ(match("Card.milledThisTurn", f), Match::No);
    f.milledThisTurn = true;
    EXPECT_EQ(match("Card.milledThisTurn", f), Match::Yes);
}
