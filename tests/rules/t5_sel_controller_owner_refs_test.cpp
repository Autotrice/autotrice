// ControlledBy / OwnedBy / EnteredUnder <player spec> and the *PlayerCtrl /
// *PlayerOwn shorthands, resolved through PlayerSpec.

#include <gtest/gtest.h>
#include <libcockatrice/rules/valid_selector.h>

using namespace rules;

namespace
{
CardFacts permanent()
{
    CardFacts f;
    f.typesKnown = true;
    f.types = {"Creature"};
    f.controllerId = 2;
    return f;
}

bool supported(const char *text)
{
    return ValidSelector::parse(QString::fromLatin1(text)).isSupported();
}

Match matches(const char *text, const CardFacts &facts)
{
    return ValidSelector::parse(QString::fromLatin1(text)).matches(facts);
}
} // namespace

TEST(T5SelControllerOwnerRefs, ControlledByResolvesThroughPlayerSpec)
{
    for (const char *text :
         {"ControlledBy You", "ControlledBy Opponent", "ControlledBy Player", "ControlledBy Targeted",
          "ControlledBy TargetedPlayer", "ControlledBy TargetedController", "ControlledBy TargetedOrController",
          "ControlledBy ChosenPlayer", "ControlledBy ParentTarget",
          // Forge spells the parent target's controller this way in Searing Blaze.
          "ControlledBy ParentTargetedController", "ControlledBy TriggeredTarget",
          "ControlledBy Player.TriggeredTarget", "ControlledBy TriggeredPlayer",
          "ControlledBy TriggeredDefendingPlayer", "ControlledBy TriggeredCardController",
          "ControlledBy TriggeredTargetController", "ControlledBy TriggeredSourceSAController",
          "ControlledBy Remembered", "ControlledBy ActivePlayer", "ControlledBy NextOpponentToYourLeft",
          "ControlledBy DelayTriggerRemembered",
          // The base card word plus the property.
          "Creature.ControlledBy TriggeredTarget", "Artifact.ControlledBy TriggeredTarget",
          "Creature.!ControlledBy You"}) {
        EXPECT_TRUE(supported(text)) << text;
    }
}

TEST(T5SelControllerOwnerRefs, PlayerCtrlAndPlayerOwnShorthands)
{
    for (const char *text :
         {"Creature.EnchantedPlayerCtrl",
          // Forge matches the word by prefix, so Curse of Clinging Webs' `EnchantedPlayerCtr` is the Ctrl form.
          "Creature.EnchantedPlayerCtr+!token", "Land.EnchantedPlayerCtrl", "Card.EnchantedControllerCtrl",
          "Creature.DefendingPlayerCtrl", "Creature.TargetedPlayerCtrl", "Creature.RememberedPlayerCtrl",
          "Creature.ActivePlayerCtrl", "Card.RememberedPlayerOwn", "Card.EnchantedPlayerOwn",
          "Card.TargetedPlayerOwn"}) {
        EXPECT_TRUE(supported(text)) << text;
    }
}

TEST(T5SelControllerOwnerRefs, CombatDamageHistoryOfTheControllerIsRead)
{
    // Damage by the ability's own source is read (Steel Hellkite), but only where the facts say it.
    const char *bySource = "Creature.ControlledBy Player.wasDealtCombatDamageThisTurnBySource";
    EXPECT_TRUE(supported("ControlledBy Player.wasDealtCombatDamageThisTurnBySource"));
    CardFacts f = permanent();
    EXPECT_EQ(matches(bySource, f), Match::Unknown);
    f.controllerDamagedBySourceKnown = true;
    EXPECT_EQ(matches(bySource, f), Match::No);
    f.controllerDamagedBySource = true;
    EXPECT_EQ(matches(bySource, f), Match::Yes);
    // That many matching creatures is read (Admiral Beckett Brass).
    EXPECT_TRUE(supported("ControlledBy Player.wasDealtCombatDamageThisTurnBy Creature.Pirate GE3"));
}

TEST(T5SelControllerOwnerRefs, NextOpponentToYourLeftReadsTheSeat)
{
    CardFacts f = permanent();
    EXPECT_EQ(matches("Creature.ControlledBy NextOpponentToYourLeft", f), Match::Unknown);
    f.mutableCold().nextOpponentLeftId = 2;
    EXPECT_EQ(matches("Creature.ControlledBy NextOpponentToYourLeft", f), Match::Yes);
    f.mutableCold().nextOpponentLeftId = 3;
    EXPECT_EQ(matches("Creature.ControlledBy NextOpponentToYourLeft", f), Match::No);
}

TEST(T5SelControllerOwnerRefs, DelayTriggerRememberedReadsTheRememberedPlayers)
{
    CardFacts f = permanent();
    EXPECT_EQ(matches("Creature.ControlledBy DelayTriggerRemembered", f), Match::Unknown);
    f.rememberedPlayerKnown = true;
    f.controlledByRememberedPlayer = true;
    EXPECT_EQ(matches("Creature.ControlledBy DelayTriggerRemembered", f), Match::Yes);
    f.controlledByRememberedPlayer = false;
    EXPECT_EQ(matches("Creature.ControlledBy DelayTriggerRemembered", f), Match::No);
}

TEST(T5SelControllerOwnerRefs, ChoosingPlayerIsNotGuessed)
{
    // The server doesn't record who chose (Fatal Lore, Misfortune: an opponent does), so nobody's permanents match.
    CardFacts f = permanent();
    EXPECT_EQ(matches("Creature.ControlledBy ChoosingPlayer", f), Match::Unknown);
    f.youControl = true;
    EXPECT_EQ(matches("Creature.ControlledBy ChoosingPlayer", f), Match::Unknown);
}

TEST(T5SelControllerOwnerRefs, ControlledByYouAndOpponents)
{
    CardFacts f = permanent();
    EXPECT_EQ(matches("Creature.ControlledBy You", f), Match::No);
    EXPECT_EQ(matches("Creature.ControlledBy Opponent", f), Match::Yes);
    f.youControl = true;
    EXPECT_EQ(matches("Creature.ControlledBy You", f), Match::Yes);
    EXPECT_EQ(matches("Creature.ControlledBy Opponent", f), Match::No);
    EXPECT_EQ(matches("Creature.!ControlledBy You", f), Match::No);
    f.youControl = false;
    EXPECT_EQ(matches("Creature.!ControlledBy You", f), Match::Yes);
}

TEST(T5SelControllerOwnerRefs, ControlledByTriggeredTarget)
{
    CardFacts f = permanent();
    EXPECT_EQ(matches("Creature.ControlledBy Player.TriggeredTarget", f), Match::Unknown);
    f.triggeredTargetKnown = true;
    f.controlledByTriggeredTarget = true;
    EXPECT_EQ(matches("Creature.ControlledBy Player.TriggeredTarget", f), Match::Yes);
    f.controlledByTriggeredTarget = false;
    EXPECT_EQ(matches("Creature.ControlledBy Player.TriggeredTarget", f), Match::No);
}

TEST(T5SelControllerOwnerRefs, SpawnerFormReadsSpawnerPlayers)
{
    CardFacts f = permanent();
    // The non-spawner fact must not answer the Spawner> form.
    f.triggeredTargetKnown = true;
    f.controlledByTriggeredTarget = true;
    EXPECT_EQ(matches("Creature.ControlledBy Spawner>TriggeredTarget", f), Match::Unknown);
    f.spawnerTargetKnown = true;
    f.controlledBySpawnerTarget = true;
    EXPECT_EQ(matches("Creature.ControlledBy Spawner>TriggeredTarget", f), Match::Yes);
    f.controlledBySpawnerTarget = false;
    EXPECT_EQ(matches("Creature.ControlledBy Spawner>TriggeredTarget", f), Match::No);
}

TEST(T5SelControllerOwnerRefs, SpawnerPlayerFormReadsSpawnerPlayer)
{
    // Develop read spawnerPlayerKnown for `Spawner>TriggeredPlayer`; the trigger's own player must not answer it.
    CardFacts f = permanent();
    f.triggeredPlayerKnown = true;
    f.controlledByTriggeredPlayer = true;
    EXPECT_EQ(matches("Creature.ControlledBy Spawner>TriggeredPlayer", f), Match::Unknown);
    f.spawnerPlayerKnown = true;
    f.controlledBySpawnerPlayer = false;
    EXPECT_EQ(matches("Creature.ControlledBy Spawner>TriggeredPlayer", f), Match::No);
    f.controlledBySpawnerPlayer = true;
    EXPECT_EQ(matches("Creature.ControlledBy Spawner>TriggeredPlayer", f), Match::Yes);
    f = permanent();
    f.spawnerDefenderKnown = true;
    f.controlledBySpawnerDefender = true;
    EXPECT_EQ(matches("Creature.ControlledBy Spawner>TriggeredDefendingPlayer", f), Match::Yes);
}

TEST(T5SelControllerOwnerRefs, SpawnerFormsWithoutSpawnerFactsAreRefused)
{
    // These would read the trigger's own ids, which are the wrong players for a reflexive trigger.
    for (const char *text :
         {"Creature.ControlledBy Spawner>TriggeredCardController",
          "Creature.ControlledBy Spawner>TriggeredSourceController", "Creature.EnteredUnder Spawner>TriggeredPlayer",
          "Creature.EnteredUnder Spawner>TriggeredTarget"}) {
        EXPECT_FALSE(supported(text)) << text;
    }
}

TEST(T5SelControllerOwnerRefs, PropertyFormBaseAndNegationAreRefused)
{
    for (const char *text : {"Creature.ControlledBy Opponent.Chosen", "Creature.ControlledBy You.Chosen",
                             "Card.OwnedBy Opponent.EnchantedBy", "Creature.EnteredUnder Opponent.Chosen",
                             "Creature.ControlledBy Opponent.!IsRemembered"}) {
        EXPECT_FALSE(supported(text)) << text;
    }
    // The every-player base reads as the plain kind.
    EXPECT_TRUE(supported("Creature.ControlledBy Player.Chosen"));
}

TEST(T5SelControllerOwnerRefs, EnchantedPlayerAndController)
{
    CardFacts f = permanent();
    f.controllerId = 7;
    EXPECT_EQ(matches("Creature.EnchantedPlayerCtrl", f), Match::Unknown); // no source read
    f.sourceKnown = true;
    f.mutableCold().sourceEnchantedPlayerId = 7;
    EXPECT_EQ(matches("Creature.EnchantedPlayerCtrl", f), Match::Yes);
    f.mutableCold().sourceEnchantedPlayerId = 8;
    EXPECT_EQ(matches("Creature.EnchantedPlayerCtrl", f), Match::No);
    // An Aura on a permanent (not a player) is a firm No.
    f.mutableCold().sourceEnchantedPlayerId = -1;
    EXPECT_EQ(matches("Creature.EnchantedPlayerCtrl", f), Match::No);

    f.mutableCold().sourceHostControllerId = 7;
    EXPECT_EQ(matches("Creature.EnchantedControllerCtrl", f), Match::Yes);
    f.mutableCold().sourceHostControllerId = 8;
    EXPECT_EQ(matches("Creature.EnchantedControllerCtrl", f), Match::No);
}

TEST(T5SelControllerOwnerRefs, EnteredUnder)
{
    CardFacts f = permanent();
    f.sourceControllerId = 7;
    EXPECT_EQ(matches("Creature.EnteredUnder You", f), Match::Unknown);
    f.enteredUnderId = 7;
    EXPECT_EQ(matches("Creature.EnteredUnder You", f), Match::Yes);
    EXPECT_EQ(matches("Creature.EnteredUnder Opponent", f), Match::No);
    EXPECT_EQ(matches("Creature.EnteredUnder Player", f), Match::Yes);
    f.enteredUnderId = 8;
    EXPECT_EQ(matches("Creature.EnteredUnder You", f), Match::No);
    EXPECT_EQ(matches("Creature.EnteredUnder Opponent", f), Match::Yes);
}

TEST(T5SelControllerOwnerRefs, RememberedAndEnchantedOwners)
{
    CardFacts f = permanent();
    f.ownerKnown = true;
    f.ownerId = 4;
    EXPECT_EQ(matches("Card.RememberedPlayerOwn", f), Match::Unknown);
    f.mutableCold().rememberedPlayerIds = {4};
    EXPECT_EQ(matches("Card.RememberedPlayerOwn", f), Match::Yes);
    f.mutableCold().rememberedPlayerIds = {5};
    EXPECT_EQ(matches("Card.RememberedPlayerOwn", f), Match::No);

    f.mutableCold().sourceEnchantedPlayerId = 4;
    EXPECT_EQ(matches("Card.EnchantedPlayerOwn", f), Match::Yes);
    f.mutableCold().sourceEnchantedPlayerId = 6;
    EXPECT_EQ(matches("Card.EnchantedPlayerOwn", f), Match::No);
    f.ownerKnown = false;
    EXPECT_EQ(matches("Card.EnchantedPlayerOwn", f), Match::Unknown);
}

TEST(T5SelControllerOwnerRefs, TargetedOwnerPrefersTheGenericId)
{
    CardFacts f = permanent();
    f.ownerKnown = true;
    f.ownerId = 3;
    // The older callers set only the boolean pair.
    f.ownedByTargetKnown = true;
    f.ownedByTarget = true;
    EXPECT_EQ(matches("Card.TargetedPlayerOwn", f), Match::Yes);
    // A resolved id is read through PlayerSpec.
    f.mutableCold().ownedBy.targeted = 5;
    EXPECT_EQ(matches("Card.TargetedPlayerOwn", f), Match::No);
    f.mutableCold().ownedBy.targeted = 3;
    EXPECT_EQ(matches("Card.TargetedPlayerOwn", f), Match::Yes);
}

TEST(T5SelControllerOwnerRefs, RememberedPlayerControlKeepsItsFact)
{
    CardFacts f = permanent();
    EXPECT_EQ(matches("Creature.RememberedPlayerCtrl", f), Match::Unknown);
    f.rememberedPlayerKnown = true;
    f.controlledByRememberedPlayer = true;
    EXPECT_EQ(matches("Creature.RememberedPlayerCtrl", f), Match::Yes);
    f.controlledByRememberedPlayer = false;
    EXPECT_EQ(matches("Creature.RememberedPlayerCtrl", f), Match::No);
}

TEST(T5SelControllerOwnerRefs, DefendingPlayerCtrl)
{
    CardFacts f = permanent();
    EXPECT_EQ(matches("Creature.DefendingPlayerCtrl", f), Match::Unknown);
    f.triggeredDefenderKnown = true;
    f.controlledByTriggeredDefender = true;
    EXPECT_EQ(matches("Creature.DefendingPlayerCtrl", f), Match::Yes);
}

TEST(T5SelControllerOwnerRefs, TriggeredControllerIds)
{
    CardFacts f = permanent();
    f.controllerId = 5;
    EXPECT_EQ(matches("Card.ControlledBy TriggeredCardController", f), Match::Unknown);
    f.mutableCold().triggeredCardControllerId = 5;
    EXPECT_EQ(matches("Card.ControlledBy TriggeredCardController", f), Match::Yes);
    f.mutableCold().triggeredCardControllerId = 6;
    EXPECT_EQ(matches("Card.ControlledBy TriggeredCardController", f), Match::No);

    f.mutableCold().triggeredTargetControllerId = 5;
    EXPECT_EQ(matches("Card.ControlledBy TriggeredTargetController", f), Match::Yes);
    f.mutableCold().triggeredSourceControllerId = 5;
    EXPECT_EQ(matches("Card.ControlledBy TriggeredSourceSAController", f), Match::Yes);
}
