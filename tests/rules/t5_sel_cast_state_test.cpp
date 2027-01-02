// Cast-record flags in Valid$ selectors (kicked, madness, PromisedGift, IsUnearthed,
// ThisTurnCast, activated) plus the wasCast forms that already read the cast zone.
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
    return f;
}

Match match(const char *form, const CardFacts &facts)
{
    return ValidSelector::parse(form).matches(facts);
}
} // namespace

TEST(T5SelCastState, CastRecordPropsParse)
{
    for (const char *form :
         {"Card.kicked", "Card.madness", "Card.PromisedGift", "Permanent.IsUnearthed", "Card.ThisTurnCast",
          "Planeswalker.activated", "Card.wasCast", "Card.wasCastByYou", "Creature.wasCastByYou+ThisTurnCast"}) {
        const ValidSelector s = ValidSelector::parse(form);
        EXPECT_TRUE(s.isSupported()) << form << " unsupported: " << s.unsupported.join(',').toStdString();
    }
}

TEST(T5SelCastState, KickedReadsTheKickerRecord)
{
    CardFacts f = creature();
    EXPECT_EQ(match("Creature.kicked", f), Match::Unknown);
    f.kickedKnown = true;
    EXPECT_EQ(match("Creature.kicked", f), Match::No);
    f.kicked = true;
    EXPECT_EQ(match("Creature.kicked", f), Match::Yes);
}

TEST(T5SelCastState, MadnessReadsTheMadnessCastRecord)
{
    CardFacts f = creature();
    EXPECT_EQ(match("Card.madness", f), Match::Unknown);
    f.madnessKnown = true;
    EXPECT_EQ(match("Card.madness", f), Match::No);
    f.madness = true;
    EXPECT_EQ(match("Card.madness", f), Match::Yes);
}

TEST(T5SelCastState, PromisedGiftReadsTheGiftRecord)
{
    CardFacts f = creature();
    EXPECT_EQ(match("Card.PromisedGift", f), Match::Unknown);
    f.promisedGiftKnown = true;
    EXPECT_EQ(match("Card.PromisedGift", f), Match::No);
    EXPECT_EQ(match("Card.!PromisedGift", f), Match::Yes);
    f.promisedGift = true;
    EXPECT_EQ(match("Card.PromisedGift", f), Match::Yes);
    EXPECT_EQ(match("Card.!PromisedGift", f), Match::No);
}

TEST(T5SelCastState, IsUnearthedReadsTheUnearthRecord)
{
    CardFacts f = creature();
    EXPECT_EQ(match("Permanent.IsUnearthed", f), Match::Unknown);
    f.unearthedKnown = true;
    EXPECT_EQ(match("Permanent.IsUnearthed", f), Match::No);
    f.unearthed = true;
    EXPECT_EQ(match("Permanent.IsUnearthed", f), Match::Yes);
}

TEST(T5SelCastState, ThisTurnCastReadsTheTurnHistory)
{
    CardFacts f = creature();
    EXPECT_EQ(match("Card.ThisTurnCast", f), Match::Unknown);
    f.castThisTurnKnown = true;
    EXPECT_EQ(match("Card.ThisTurnCast", f), Match::No);
    f.castThisTurn = true;
    EXPECT_EQ(match("Card.ThisTurnCast", f), Match::Yes);
    // Cycle of Life's shape: a creature you cast this turn.
    f.youControl = true;
    f.castFromKnown = true;
    f.mutableCold().castFromZone = QStringLiteral("hand");
    EXPECT_EQ(match("Creature.wasCastByYou+ThisTurnCast", f), Match::Yes);
}

TEST(T5SelCastState, ActivatedReadsTheActivationRecord)
{
    CardFacts f;
    f.typesKnown = true;
    f.types = {QStringLiteral("Planeswalker")};
    EXPECT_EQ(match("Planeswalker.activated", f), Match::Unknown);
    f.activatedKnown = true;
    EXPECT_EQ(match("Planeswalker.activated", f), Match::No);
    f.activatedThisTurn = true;
    EXPECT_EQ(match("Planeswalker.activated", f), Match::Yes);
}

TEST(T5SelCastState, WasCastReadsTheCastZone)
{
    CardFacts f = creature();
    EXPECT_EQ(match("Card.wasCast", f), Match::Unknown);
    f.castFromKnown = true;
    f.mutableCold().castFromZone = QStringLiteral("hand");
    EXPECT_EQ(match("Card.wasCast", f), Match::Yes);
    EXPECT_EQ(match("Card.wasCastFromHand", f), Match::Yes);
    EXPECT_EQ(match("Card.wasCastFromGraveyard", f), Match::No);
}
