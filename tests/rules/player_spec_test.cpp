#include <gtest/gtest.h>
#include <libcockatrice/rules/player_spec.h>
#include <libcockatrice/rules/repeat_each.h>

using rules::PlayerSpec;
using Kind = PlayerSpec::Kind;

TEST(PlayerSpecTest, ReadsEveryFormTheResolverKnows)
{
    EXPECT_EQ(PlayerSpec::parse("You").kind, Kind::You);
    EXPECT_EQ(PlayerSpec::parse(" Player ").kind, Kind::Each);
    EXPECT_EQ(PlayerSpec::parse("Opponent").kind, Kind::Opponents);
    EXPECT_EQ(PlayerSpec::parse("Player.Opponent").kind, Kind::Opponents);
    EXPECT_EQ(PlayerSpec::parse("ChosenPlayer").kind, Kind::ChosenPlayer);
    EXPECT_EQ(PlayerSpec::parse("Player.Chosen").kind, Kind::ChosenPlayer);
    EXPECT_EQ(PlayerSpec::parse("TargetedController").kind, Kind::TargetedController);
    EXPECT_EQ(PlayerSpec::parse("TriggeredPlayer").kind, Kind::TriggeredPlayer);
    EXPECT_EQ(PlayerSpec::parse("TriggeredActivator").kind, Kind::TriggeredActivator);
    EXPECT_EQ(PlayerSpec::parse("TriggeredCardController").kind, Kind::TriggeredCardController);
    EXPECT_EQ(PlayerSpec::parse("TriggeredCardOwner").kind, Kind::TriggeredCardOwner);
    EXPECT_EQ(PlayerSpec::parse("TriggeredDefendingPlayer").kind, Kind::TriggeredDefendingPlayer);
    EXPECT_EQ(PlayerSpec::parse("TriggeredAttackerController").kind, Kind::TriggeredAttackerController);
    EXPECT_EQ(PlayerSpec::parse("TriggeredTarget").kind, Kind::TriggeredTarget);
    EXPECT_EQ(PlayerSpec::parse("EnchantedPlayer").kind, Kind::EnchantedPlayer);
    EXPECT_EQ(PlayerSpec::parse("EnchantedController").kind, Kind::EnchantedController);
    EXPECT_EQ(PlayerSpec::parse("Player.EnchantedController").kind, Kind::EnchantedController);
    EXPECT_EQ(PlayerSpec::parse("EnchantedOwner").kind, Kind::EnchantedOwner);
    EXPECT_EQ(PlayerSpec::parse("EquippedController").kind, Kind::EquippedController);
    EXPECT_EQ(PlayerSpec::parse("EquippedOwner").kind, Kind::EquippedOwner);
    EXPECT_EQ(PlayerSpec::parse("Targeted").kind, Kind::TargetedPlayer);
    EXPECT_EQ(PlayerSpec::parse("TargetedPlayer").kind, Kind::TargetedPlayer);
    EXPECT_EQ(PlayerSpec::parse("TargetedOwner").kind, Kind::TargetedOwner);
    EXPECT_EQ(PlayerSpec::parse("TargetedOrController").kind, Kind::TargetedOrController);
    EXPECT_EQ(PlayerSpec::parse("Player.ActivePlayer").kind, Kind::ActivePlayer);
    EXPECT_EQ(PlayerSpec::parse("Player.Active").kind, Kind::ActivePlayer);
}

TEST(PlayerSpecTest, RememberedPlayerCarriesTheIterationId)
{
    const PlayerSpec spec = PlayerSpec::parse(QStringLiteral("%1:2").arg(rules::kRememberedPlayer));
    EXPECT_EQ(spec.kind, Kind::RememberedPlayer);
    EXPECT_EQ(spec.rememberedId, 2);
}

TEST(PlayerSpecTest, UnknownFormsAreUnsupportedAndKeepTheirName)
{
    for (const char *form : {"Targeted & You", "", "Opponents", "you", "Player.Bogus"}) {
        const PlayerSpec spec = PlayerSpec::parse(form);
        EXPECT_EQ(spec.kind, Kind::Unsupported) << form;
        EXPECT_EQ(spec.form, QString(form)) << form;
    }
}

TEST(PlayerSpecTest, PlayerOtherIsEveryPlayerButTheCaster)
{
    EXPECT_EQ(PlayerSpec::parse("Player.Other").kind, Kind::Opponents); // CHANGEZONE-V5
}

TEST(PlayerSpecTest, OnlyTheTriggeredKindsReadTheOffer)
{
    EXPECT_TRUE(PlayerSpec::parse("TriggeredActivator").usesTriggered());
    EXPECT_TRUE(PlayerSpec::parse("TriggeredCardOwner").usesTriggered());
    EXPECT_FALSE(PlayerSpec::parse("You").usesTriggered());
    EXPECT_FALSE(PlayerSpec::parse("ChosenPlayer").usesTriggered());
    EXPECT_FALSE(PlayerSpec::parse("EnchantedPlayer").usesTriggered());
    EXPECT_FALSE(PlayerSpec::parse("EnchantedController").usesTriggered());
}
