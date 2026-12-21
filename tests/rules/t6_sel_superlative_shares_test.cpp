// t6-sel-superlative-shares: the second pass of the set-relative selector properties. The first pass
// (t5a) added `leastPower`, `MostProminentColor`, `AllColors`, `sharesLandTypeWith` and `SharesCMCWith`;
// this pass adds the toughness superlatives (`leastToughness` / `greatestToughness`, with the
// `ControlledBy` qualifiers), the battlefield mana-value extremes (`lowestCMC`,
// `greatestCMC_Creature`), the graveyard power extreme (`yardGreatestPower`) and
// `MostProminentCreatureType <type>`. Each reads one board read filled by the server; a comparison
// against a set that was not read stays Unknown rather than "everything".

#include <gtest/gtest.h>
#include <libcockatrice/rules/valid_selector.h>

using namespace rules;

namespace
{
CardFacts makeCard(const QStringList &types = {"Creature", "Bear"})
{
    CardFacts f;
    f.typesKnown = true;
    f.types = types;
    f.nameKnown = true;
    f.name = QStringLiteral("Test Bear");
    f.powerKnown = true;
    f.power = 2;
    f.toughness = 2;
    f.cmcKnown = true;
    f.cmc = 2;
    f.colorsKnown = true;
    f.colors = {"Green"};
    return f;
}

Match test(const char *text, const CardFacts &card)
{
    return ValidSelector::parse(QString::fromLatin1(text)).matches(card);
}

bool supported(const char *text)
{
    return ValidSelector::parse(QString::fromLatin1(text)).isSupported();
}
} // namespace

TEST(SuperlativeSharesSecondPass, LeastToughness)
{
    for (const char *sel : {"Creature.leastToughness", "Creature.!leastToughness", "Creature.greatestToughness",
                            "Creature.leastToughnessControlledByYou", "Creature.leastToughnessControlledByOpponent",
                            "Creature.leastToughnessControlledByTargeted", "Creature.leastToughnessControlledByRemembered",
                            "Creature.leastToughnessControlledByCardController",
                            "Creature.leastToughnessControlledByTriggeredPlayer",
                            "Creature.leastToughnessControlledByTriggeredDefendingPlayer",
                            "Creature.greatestToughnessControlledByYou"}) {
        EXPECT_TRUE(supported(sel)) << sel;
    }
    EXPECT_FALSE(supported("Creature.leastToughnessControlledByBogus"));

    CardFacts f = makeCard();
    f.toughness = 2;
    EXPECT_EQ(test("Creature.leastToughness", f), Match::Unknown); // no board read
    f.powerExtremes.allKnown = true;
    f.powerExtremes.allMinToughness = 2;
    EXPECT_EQ(test("Creature.leastToughness", f), Match::Yes); // a tie is the least too
    f.powerExtremes.allMinToughness = 1;
    EXPECT_EQ(test("Creature.leastToughness", f), Match::No);
    // A greater minimum read makes the card No even when the rest is unknown.
    f.powerExtremes.allKnown = false;
    f.powerExtremes.allMinToughness = 1;
    EXPECT_EQ(test("Creature.leastToughness", f), Match::No);
    f.powerExtremes.allMinToughness = 2;
    EXPECT_EQ(test("Creature.leastToughness", f), Match::Unknown);
    EXPECT_EQ(test("Creature.!leastToughness", f), Match::Unknown); // negation keeps Unknown
}

TEST(SuperlativeSharesSecondPass, GreatestToughness)
{
    CardFacts f = makeCard();
    f.toughness = 4;
    EXPECT_EQ(test("Creature.greatestToughness", f), Match::Unknown);
    f.powerExtremes.allKnown = true;
    f.powerExtremes.allMaxToughness = 4;
    EXPECT_EQ(test("Creature.greatestToughness", f), Match::Yes);
    f.powerExtremes.allMaxToughness = 5;
    EXPECT_EQ(test("Creature.greatestToughness", f), Match::No);
    f.powerExtremes.allKnown = false;
    f.powerExtremes.allMaxToughness = 5;
    EXPECT_EQ(test("Creature.greatestToughness", f), Match::No);
    f.powerExtremes.allMaxToughness = 4;
    EXPECT_EQ(test("Creature.greatestToughness", f), Match::Unknown);
}

TEST(SuperlativeSharesSecondPass, ToughnessControlledBy)
{
    CardFacts f = makeCard();
    f.toughness = 1;
    f.controllerId = 7;
    f.sourceControllerId = 5;
    f.youControlKnown = true;
    f.youControl = false; // an opponent's creature

    EXPECT_EQ(test("Creature.leastToughnessControlledByOpponent", f), Match::Unknown); // nothing read yet
    f.powerExtremes.allKnown = true;
    f.powerExtremes.minToughnessByController.insert(7, 1);
    EXPECT_EQ(test("Creature.leastToughnessControlledByOpponent", f), Match::Yes);
    f.youControl = true;
    f.controllerId = 5;
    f.powerExtremes.minToughnessByController.insert(5, 1);
    EXPECT_EQ(test("Creature.leastToughnessControlledByOpponent", f), Match::No);
    EXPECT_EQ(test("Creature.leastToughnessControlledByYou", f), Match::Yes);

    f.triggeredPlayerKnown = true;
    f.controlledByTriggeredPlayer = true;
    f.powerExtremes.minToughnessByController.insert(5, 0);
    EXPECT_EQ(test("Creature.leastToughnessControlledByTriggeredPlayer", f), Match::No);
    f.powerExtremes.minToughnessByController.insert(5, 1);
    EXPECT_EQ(test("Creature.leastToughnessControlledByTriggeredPlayer", f), Match::Yes);

    f.triggeredDefenderKnown = true;
    f.controlledByTriggeredDefender = false;
    EXPECT_EQ(test("Creature.leastToughnessControlledByTriggeredDefendingPlayer", f), Match::No);
}

TEST(SuperlativeSharesSecondPass, LowestCMC)
{
    for (const char *sel : {"Permanent.nonLand+lowestCMC", "Card.!lowestCMC"}) {
        EXPECT_TRUE(supported(sel)) << sel;
    }

    CardFacts f = makeCard({"Artifact"});
    f.cmc = 3;
    EXPECT_EQ(test("Permanent.lowestCMC", f), Match::Unknown); // no board read
    f.powerExtremes.cmcAllKnown = true;
    f.powerExtremes.allMinCMC = 3;
    EXPECT_EQ(test("Permanent.lowestCMC", f), Match::Yes);
    f.powerExtremes.allMinCMC = 2;
    EXPECT_EQ(test("Permanent.lowestCMC", f), Match::No);
    f.powerExtremes.cmcAllKnown = false;
    f.powerExtremes.allMinCMC = 2;
    EXPECT_EQ(test("Permanent.lowestCMC", f), Match::No); // a cheaper permanent was read
    f.powerExtremes.allMinCMC = 3;
    EXPECT_EQ(test("Permanent.lowestCMC", f), Match::Unknown);

    // A card that is not a battlefield permanent is never among the compared permanents.
    f.powerExtremes.cmcAllKnown = true;
    f.offBattlefield = true;
    EXPECT_EQ(test("Permanent.lowestCMC", f), Match::No);
}

TEST(SuperlativeSharesSecondPass, GreatestCreatureCMC)
{
    EXPECT_TRUE(supported("Creature.greatestCMC_Creature"));
    EXPECT_TRUE(supported("Card.!greatestCMC_Creature"));

    CardFacts f = makeCard();
    f.cmc = 5;
    EXPECT_EQ(test("Creature.greatestCMC_Creature", f), Match::Unknown);
    f.powerExtremes.cmcAllKnown = true;
    f.powerExtremes.greatestCreatureCMC = 5;
    EXPECT_EQ(test("Creature.greatestCMC_Creature", f), Match::Yes);
    f.powerExtremes.greatestCreatureCMC = 6;
    EXPECT_EQ(test("Creature.greatestCMC_Creature", f), Match::No);
    f.powerExtremes.cmcAllKnown = false;
    f.powerExtremes.greatestCreatureCMC = 5;
    EXPECT_EQ(test("Creature.greatestCMC_Creature", f), Match::Unknown);
    f.powerExtremes.greatestCreatureCMC = 6;
    EXPECT_EQ(test("Creature.greatestCMC_Creature", f), Match::No); // a greater creature was read

    // The compared set holds creatures only.
    CardFacts artifact = makeCard({"Artifact"});
    artifact.cmc = 1;
    artifact.powerExtremes.cmcAllKnown = true;
    artifact.powerExtremes.greatestCreatureCMC = 5;
    EXPECT_EQ(test("Creature.greatestCMC_Creature", artifact), Match::No);
}

TEST(SuperlativeSharesSecondPass, YardGreatestPower)
{
    EXPECT_TRUE(supported("Creature.yardGreatestPower"));
    EXPECT_TRUE(supported("Creature.!yardGreatestPower"));

    CardFacts f = makeCard();
    f.youOwn = true;
    f.ownerKnown = true;
    EXPECT_EQ(test("Creature.yardGreatestPower", f), Match::Unknown); // no graveyard read
    f.powerExtremes.yourYardKnown = true;
    f.powerExtremes.yourYardMaxPower = 2;
    EXPECT_EQ(test("Creature.yardGreatestPower", f), Match::Yes);
    f.powerExtremes.yourYardMaxPower = 3;
    EXPECT_EQ(test("Creature.yardGreatestPower", f), Match::No);
    f.powerExtremes.yourYardKnown = false;
    f.powerExtremes.yourYardMaxPower = 2;
    EXPECT_EQ(test("Creature.yardGreatestPower", f), Match::Unknown);

    // An opponent's graveyard card compares against that graveyard's set.
    CardFacts theirs = makeCard();
    theirs.powerExtremes.yourYardKnown = true;
    theirs.powerExtremes.yourYardMaxPower = 9;
    theirs.powerExtremes.oppYardKnown = true;
    theirs.powerExtremes.oppYardMaxPower = 2;
    EXPECT_EQ(test("Creature.yardGreatestPower", theirs), Match::Yes);

    // A card with no power can't be the greatest.
    CardFacts land = makeCard({"Land"});
    land.powerKnown = false;
    land.powerExtremes.yourYardKnown = true;
    EXPECT_EQ(test("Creature.yardGreatestPower", land), Match::No);
}

TEST(SuperlativeSharesSecondPass, MostProminentCreatureType)
{
    for (const char *sel : {"Card.MostProminentCreatureType Elf", "Card.!MostProminentCreatureType Elf",
                            "Creature.MostProminentCreatureType Human+YouCtrl"}) {
        EXPECT_TRUE(supported(sel)) << sel;
    }
    EXPECT_FALSE(supported("Card.MostProminentCreatureType Bogus"));

    CardFacts f = makeCard();
    EXPECT_EQ(test("Card.MostProminentCreatureType Elf", f), Match::Unknown); // no board read
    f.boardSummary.known = true;
    f.boardSummary.creatureTypesKnown = true;
    f.boardSummary.mostProminentCreatureTypes = {"Elf"};
    EXPECT_EQ(test("Card.MostProminentCreatureType Elf", f), Match::Yes);
    EXPECT_EQ(test("Card.MostProminentCreatureType Human", f), Match::No);
    EXPECT_EQ(test("Card.!MostProminentCreatureType Human", f), Match::Yes);
    // A tie: every tied type is prominent.
    f.boardSummary.mostProminentCreatureTypes = {"Elf", "Human"};
    EXPECT_EQ(test("Card.MostProminentCreatureType Human", f), Match::Yes);
}

TEST(SuperlativeSharesSecondPass, PowerExtremeTriggeredForms)
{
    for (const char *sel :
         {"Creature.leastPowerControlledByTriggeredPlayer", "Creature.leastPowerControlledByTriggeredTarget",
          "Creature.leastPowerControlledByTriggeredDefendingPlayer", "Creature.greatestPowerControlledByTriggeredPlayer"}) {
        EXPECT_TRUE(supported(sel)) << sel;
    }

    CardFacts f = makeCard();
    f.power = 1;
    f.controllerId = 4;
    f.powerExtremes.allKnown = true;
    f.powerExtremes.minByController.insert(4, 1);
    EXPECT_EQ(test("Creature.leastPowerControlledByTriggeredPlayer", f), Match::Unknown);
    f.triggeredPlayerKnown = true;
    f.controlledByTriggeredPlayer = true;
    EXPECT_EQ(test("Creature.leastPowerControlledByTriggeredPlayer", f), Match::Yes);
    f.controlledByTriggeredPlayer = false;
    EXPECT_EQ(test("Creature.leastPowerControlledByTriggeredPlayer", f), Match::No);

    f.triggeredDefenderKnown = true;
    f.controlledByTriggeredDefender = true;
    EXPECT_EQ(test("Creature.leastPowerControlledByTriggeredDefendingPlayer", f), Match::Yes);
}
