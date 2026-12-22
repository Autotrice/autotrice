#include <gtest/gtest.h>
#include <libcockatrice/rules/player_spec.h>
#include <libcockatrice/rules/target_spec.h>
#include <libcockatrice/rules/valid_selector.h>

using namespace rules;

namespace
{
CardFacts creature()
{
    CardFacts f;
    f.typesKnown = true;
    f.types = {"Creature"};
    f.tokenKnown = true;
    return f;
}

Match test(const QString &selector, const CardFacts &card)
{
    const ValidSelector s = ValidSelector::parse(selector);
    EXPECT_TRUE(s.isSupported()) << selector.toStdString();
    return s.matches(card);
}
} // namespace

TEST(ValidSelectorPlayerProps, ControlledByTriggeredDefendingPlayer)
{
    CardFacts c = creature();
    EXPECT_EQ(test("Creature.ControlledBy TriggeredDefendingPlayer", c), Match::Unknown);
    c.triggeredDefenderKnown = true;
    EXPECT_EQ(test("Creature.ControlledBy TriggeredDefendingPlayer", c), Match::No);
    c.controlledByTriggeredDefender = true;
    EXPECT_EQ(test("Creature.ControlledBy TriggeredDefendingPlayer", c), Match::Yes);
}

TEST(ValidSelectorPlayerProps, ControlledByTriggeredPlayer)
{
    CardFacts c = creature();
    EXPECT_EQ(test("Creature.ControlledBy TriggeredPlayer", c), Match::Unknown);
    c.triggeredPlayerKnown = true;
    EXPECT_EQ(test("Creature.ControlledBy TriggeredPlayer", c), Match::No);
    c.controlledByTriggeredPlayer = true;
    EXPECT_EQ(test("Creature.ControlledBy TriggeredPlayer", c), Match::Yes);
}

TEST(ValidSelectorPlayerProps, ControlledByRemembered)
{
    CardFacts c = creature();
    EXPECT_EQ(test("Creature.ControlledBy Remembered", c), Match::Unknown);
    c.rememberedPlayerKnown = true;
    EXPECT_EQ(test("Creature.ControlledBy Remembered", c), Match::No);
    c.controlledByRememberedPlayer = true;
    EXPECT_EQ(test("Creature.ControlledBy Remembered", c), Match::Yes);
}

TEST(ValidSelectorPlayerProps, Modified)
{
    CardFacts c = creature();
    c.youControl = true;
    EXPECT_EQ(test("Creature.modified+YouCtrl", c), Match::Unknown);
    c.modifiedKnown = true;
    EXPECT_EQ(test("Creature.modified+YouCtrl", c), Match::No);
    EXPECT_EQ(test("Creature.!modified+YouCtrl", c), Match::Yes);
    c.modified = true;
    EXPECT_EQ(test("Creature.modified+YouCtrl", c), Match::Yes);
    EXPECT_EQ(test("Creature.!modified", c), Match::No);
}

// The player property shared by targets, choices and statics: a player controls more lands than the source's
// controller. The board read is the server's (serverrules::controlsMoreLandsThanYou); here the counts are given.
TEST(ValidSelectorPlayerProps, MoreLandsThanYouIsThreeValued)
{
    using Base = ValidSelector::PlayerTerm::Base;
    const ValidSelector::PlayerTerm opponent = ValidSelector::parsePlayerTerm("Opponent.withMoreLandsThanYou");
    EXPECT_EQ(opponent.base, Base::Opponent);
    EXPECT_TRUE(opponent.moreLandsThanYou);
    EXPECT_TRUE(opponent.allows(false));
    EXPECT_FALSE(opponent.allows(true));
    EXPECT_EQ(opponent.moreLands(std::nullopt), Match::Unknown); // the board can't be read: not a No
    EXPECT_EQ(opponent.moreLands(false), Match::No);
    EXPECT_EQ(opponent.moreLands(true), Match::Yes);

    const ValidSelector::PlayerTerm none;
    EXPECT_EQ(none.base, Base::None);
    EXPECT_FALSE(none.isSupported());

    const ValidSelector::PlayerTerm any = ValidSelector::parsePlayerTerm("Player.withMoreLandsThanYou");
    EXPECT_EQ(any.base, Base::Player);
    EXPECT_TRUE(any.moreLandsThanYou);
    EXPECT_TRUE(any.allows(true));
    EXPECT_TRUE(any.allows(false));

    const ValidSelector::PlayerTerm plus = ValidSelector::parsePlayerTerm("Player.Opponent+withMoreLandsThanYou");
    EXPECT_EQ(plus.base, Base::Opponent);
    EXPECT_TRUE(plus.moreLandsThanYou);

    // A plain word carries no property, so it is always Yes; an unknown property is never dropped silently.
    const ValidSelector::PlayerTerm plain = ValidSelector::parsePlayerTerm("Player");
    EXPECT_FALSE(plain.moreLandsThanYou);
    EXPECT_EQ(plain.moreLands(std::nullopt), Match::Yes);
    EXPECT_FALSE(ValidSelector::parsePlayerTerm("Opponent.Active").isSupported());
}

TEST(ValidSelectorPlayerProps, MoreLandsThanYouParsesInTargetAndPlayerSpecs)
{
    const TargetSpec target = TargetSpec::parse("Player.withMoreLandsThanYou");
    EXPECT_TRUE(target.isSupported());
    EXPECT_EQ(target.players, TargetSpec::Any);
    EXPECT_TRUE(target.moreLandsThanYou);
    const TargetSpec opponents = TargetSpec::parse("Opponent.withMoreLandsThanYou");
    EXPECT_TRUE(opponents.isSupported());
    EXPECT_EQ(opponents.players, TargetSpec::OpponentsOnly);
    EXPECT_TRUE(opponents.moreLandsThanYou);
    // A plain player term in the same list lifts the restriction, like Active.
    EXPECT_FALSE(TargetSpec::parse("Opponent.withMoreLandsThanYou,Player").moreLandsThanYou);
    EXPECT_FALSE(TargetSpec::parse("Player,Opponent.withMoreLandsThanYou").moreLandsThanYou);

    using K = PlayerSpec::Kind;
    EXPECT_EQ(PlayerSpec::parse("Opponent.withMoreLandsThanYou").kind, K::MoreLandsThanYou);
    EXPECT_TRUE(PlayerSpec::parse("Player.Opponent+withMoreLandsThanYou").opponentsOnly);
    EXPECT_FALSE(PlayerSpec::parse("Player.withMoreLandsThanYou").opponentsOnly);
    // The base still has to be a player form this parser reads.
    EXPECT_EQ(PlayerSpec::parse("ChosenPlayer.withMoreLandsThanYou").kind, K::Unsupported);
}

// The player term "attacked with creatures this turn" is read only where a target is picked, and a plain player term
// in the same list lifts it.
TEST(ValidSelectorPlayerProps, AttackedWithCreaturesThisTurnParsesInTargetSpecs)
{
    const TargetSpec opponent = TargetSpec::parse("Opponent.attackedWithCreaturesThisTurn");
    EXPECT_TRUE(opponent.isSupported());
    EXPECT_EQ(opponent.players, TargetSpec::OpponentsOnly);
    EXPECT_TRUE(opponent.attackedWithCreaturesThisTurn);
    const TargetSpec any = TargetSpec::parse("Player.attackedWithCreaturesThisTurn");
    EXPECT_TRUE(any.isSupported());
    EXPECT_EQ(any.players, TargetSpec::Any);
    EXPECT_TRUE(any.attackedWithCreaturesThisTurn);
    EXPECT_FALSE(TargetSpec::parse("Opponent.attackedWithCreaturesThisTurn,Player").attackedWithCreaturesThisTurn);
    EXPECT_FALSE(TargetSpec::parse("Player,Opponent.attackedWithCreaturesThisTurn").attackedWithCreaturesThisTurn);
    // Any other Player.<property> is still refused.
    EXPECT_FALSE(TargetSpec::parse("Player.attackedWithNoCreaturesThisTurn").isSupported());
}

