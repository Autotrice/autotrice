// `OwnedBy <player spec>` and its `!` form read a card's owner against the players a selector's
// context names (PlayerSpec). Facts are made up; no card names from any set.

#include <gtest/gtest.h>
#include <libcockatrice/rules/player_spec.h>
#include <libcockatrice/rules/valid_selector.h>

using namespace rules;

namespace
{
constexpr int kYou = 1;
constexpr int kOpponent = 2;
constexpr int kOther = 3;

CardFacts ownedFacts(int ownerId, bool ownerKnown = true)
{
    CardFacts f;
    f.typesKnown = true;
    f.types = {QStringLiteral("Creature")};
    f.ownerKnown = ownerKnown;
    f.ownerId = ownerKnown ? ownerId : -1;
    f.youOwn = ownerKnown && ownerId == kYou;
    return f;
}
} // namespace

TEST(OwnedBySelector, YouAndOpponentReadTheOwner)
{
    const ValidSelector you = ValidSelector::parse(QStringLiteral("Creature.OwnedBy You"));
    ASSERT_TRUE(you.isSupported());
    EXPECT_EQ(you.matches(ownedFacts(kYou)), Match::Yes);
    EXPECT_EQ(you.matches(ownedFacts(kOpponent)), Match::No);
    EXPECT_EQ(you.matches(ownedFacts(kYou, /*ownerKnown=*/false)), Match::Unknown);

    for (const char *form :
         {"Creature.OwnedBy Player.Other", "Creature.OwnedBy Player.Opponent", "Creature.OwnedBy Opponent"}) {
        const ValidSelector s = ValidSelector::parse(QString::fromLatin1(form));
        ASSERT_TRUE(s.isSupported()) << form;
        EXPECT_EQ(s.matches(ownedFacts(kYou)), Match::No) << form;
        EXPECT_EQ(s.matches(ownedFacts(kOpponent)), Match::Yes) << form;
        EXPECT_EQ(s.matches(ownedFacts(kOpponent, /*ownerKnown=*/false)), Match::Unknown) << form;
    }
}

TEST(OwnedBySelector, EveryPlayerNeedsAKnownOwner)
{
    const ValidSelector any = ValidSelector::parse(QStringLiteral("Card.OwnedBy Player"));
    ASSERT_TRUE(any.isSupported());
    EXPECT_EQ(any.matches(ownedFacts(kOpponent)), Match::Yes);
    EXPECT_EQ(any.matches(ownedFacts(kOpponent, /*ownerKnown=*/false)), Match::Unknown);
}

TEST(OwnedBySelector, NamedPlayersReadTheIdsTheContextSupplied)
{
    CardFacts facts = ownedFacts(kOpponent);
    facts.mutableCold().ownedBy.chosen = kOpponent;
    facts.mutableCold().ownedBy.targeted = kOther;
    facts.mutableCold().ownedBy.parentTarget = kOpponent;
    facts.mutableCold().ownedBy.triggered = kOther;
    facts.mutableCold().ownedBy.triggeredTarget = kOpponent;
    facts.mutableCold().ownedBy.triggeredDefender = kOther;

    auto expect = [&facts](const char *form, Match expected) {
        const ValidSelector s = ValidSelector::parse(QString::fromLatin1(form));
        EXPECT_TRUE(s.isSupported()) << form;
        EXPECT_EQ(s.matches(facts), expected) << form;
    };
    expect("Card.OwnedBy Player.Chosen", Match::Yes);
    expect("Card.OwnedBy ParentTarget", Match::Yes);
    expect("Card.OwnedBy Targeted", Match::No);
    expect("Card.OwnedBy TargetedPlayer", Match::No);
    expect("Card.OwnedBy TriggeredPlayer", Match::No);
    expect("Card.OwnedBy TriggeredTarget", Match::Yes);
    expect("Card.OwnedBy TriggeredDefendingPlayer", Match::No);
    // A spec whose id the context does not carry answers Unknown, never No.
    CardFacts missing = ownedFacts(kOpponent);
    EXPECT_EQ(ValidSelector::parse(QStringLiteral("Card.OwnedBy Player.Chosen")).matches(missing), Match::Unknown);
    EXPECT_EQ(ValidSelector::parse(QStringLiteral("Card.OwnedBy TriggeredTarget")).matches(missing), Match::Unknown);
    // Nor does an unknown owner id become a match.
    CardFacts unaddressed = ownedFacts(kOpponent);
    unaddressed.ownerId = -1;
    unaddressed.mutableCold().ownedBy.chosen = kOpponent;
    EXPECT_EQ(ValidSelector::parse(QStringLiteral("Card.OwnedBy Player.Chosen")).matches(unaddressed), Match::Unknown);
}

TEST(OwnedBySelector, NegationKeepsUnknownUnknown)
{
    const ValidSelector notYou = ValidSelector::parse(QStringLiteral("Creature.!OwnedBy You"));
    ASSERT_TRUE(notYou.isSupported());
    EXPECT_EQ(notYou.matches(ownedFacts(kYou)), Match::No);
    EXPECT_EQ(notYou.matches(ownedFacts(kOpponent)), Match::Yes);
    EXPECT_EQ(notYou.matches(ownedFacts(kYou, /*ownerKnown=*/false)), Match::Unknown);

    CardFacts facts = ownedFacts(kOpponent);
    facts.mutableCold().ownedBy.targeted = kOpponent;
    const ValidSelector notTargeted = ValidSelector::parse(QStringLiteral("Card.!OwnedBy Targeted"));
    ASSERT_TRUE(notTargeted.isSupported());
    EXPECT_EQ(notTargeted.matches(facts), Match::No);
    facts.ownerId = kYou;
    EXPECT_EQ(notTargeted.matches(facts), Match::Yes);
    facts.mutableCold().ownedBy.targeted = -1;
    EXPECT_EQ(notTargeted.matches(facts), Match::Unknown);
}

TEST(OwnedBySelector, ReadsBareFormsAndKeepsOtherBaseProps)
{
    // `OwnedBy <spec>` without a base reads as `Card.OwnedBy <spec>`.
    const ValidSelector bare = ValidSelector::parse(QStringLiteral("OwnedBy You"));
    ASSERT_TRUE(bare.isSupported());
    EXPECT_EQ(bare.matches(ownedFacts(kYou)), Match::Yes);
    EXPECT_EQ(bare.matches(ownedFacts(kOpponent)), Match::No);

    // It combines with the other properties of a term.
    const ValidSelector faceUp = ValidSelector::parse(QStringLiteral("Card.faceUp+OwnedBy You"));
    ASSERT_TRUE(faceUp.isSupported());
    CardFacts facts = ownedFacts(kYou);
    facts.faceDownKnown = true;
    facts.faceDown = false;
    EXPECT_EQ(faceUp.matches(facts), Match::Yes);
    facts.faceDown = true;
    EXPECT_EQ(faceUp.matches(facts), Match::No);
}

TEST(OwnedBySelector, OnlyTheFormsTheFactsCarryAreSupported)
{
    for (const char *form : {"Card.OwnedBy TriggeredCardOwner", "Card.OwnedBy TriggeredActivator",
                             "Card.OwnedBy RememberedController", "Card.OwnedBy", "Card.OwnedBy BogusPlayer"}) {
        EXPECT_FALSE(ValidSelector::parse(QString::fromLatin1(form)).isSupported()) << form;
    }
    // The source's remembered players are read from the facts now.
    EXPECT_TRUE(ValidSelector::parse(QStringLiteral("Card.OwnedBy Remembered")).isSupported());
}

TEST(OwnedBySelector, PlayerSpecNamesTheOwnerForms)
{
    for (const char *form :
         {"You", "Player", "Opponent", "Player.Opponent", "Player.Other", "Player.Chosen", "TriggeredTarget",
          "TriggeredDefendingPlayer", "TriggeredPlayer", "Targeted", "ParentTarget"}) {
        EXPECT_TRUE(PlayerSpec::parse(QString::fromLatin1(form)).namesOwner()) << form;
    }
    // Player.Active names the owner too (OwnedBy Player.Active is the active player's card).
    EXPECT_TRUE(PlayerSpec::parse(QStringLiteral("Player.Active")).namesOwner());
    for (const char *form : {"TriggeredCardOwner", "Remembered", "TargetedOwner", "Player.Bogus"}) {
        EXPECT_FALSE(PlayerSpec::parse(QString::fromLatin1(form)).namesOwner()) << form;
    }
}
