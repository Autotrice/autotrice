// The second pass of the set-relative selector properties. The first pass
// Also covers `leastPower`, `MostProminentColor`, `AllColors`, `sharesLandTypeWith` and `SharesCMCWith`;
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
    for (const char *sel :
         {"Creature.leastToughness", "Creature.!leastToughness", "Creature.greatestToughness",
          "Creature.leastToughnessControlledByYou", "Creature.leastToughnessControlledByOpponent",
          "Creature.leastToughnessControlledByTargeted", "Creature.leastToughnessControlledByRemembered",
          "Creature.leastToughnessControlledByCardController", "Creature.leastToughnessControlledByTriggeredPlayer",
          "Creature.leastToughnessControlledByTriggeredDefendingPlayer", "Creature.greatestToughnessControlledByYou"}) {
        EXPECT_TRUE(supported(sel)) << sel;
    }
    EXPECT_FALSE(supported("Creature.leastToughnessControlledByBogus"));

    CardFacts f = makeCard();
    f.toughness = 2;
    EXPECT_EQ(test("Creature.leastToughness", f), Match::Unknown); // no board read
    f.mutableBoardRead().powerExtremes.allKnown = true;
    f.mutableBoardRead().powerExtremes.allMinToughness = 2;
    EXPECT_EQ(test("Creature.leastToughness", f), Match::Yes); // a tie is the least too
    f.mutableBoardRead().powerExtremes.allMinToughness = 1;
    EXPECT_EQ(test("Creature.leastToughness", f), Match::No);
    // A greater minimum read makes the card No even when the rest is unknown.
    f.mutableBoardRead().powerExtremes.allKnown = false;
    f.mutableBoardRead().powerExtremes.allMinToughness = 1;
    EXPECT_EQ(test("Creature.leastToughness", f), Match::No);
    f.mutableBoardRead().powerExtremes.allMinToughness = 2;
    EXPECT_EQ(test("Creature.leastToughness", f), Match::Unknown);
    EXPECT_EQ(test("Creature.!leastToughness", f), Match::Unknown); // negation keeps Unknown
}

TEST(SuperlativeSharesSecondPass, GreatestToughness)
{
    CardFacts f = makeCard();
    f.toughness = 4;
    EXPECT_EQ(test("Creature.greatestToughness", f), Match::Unknown);
    f.mutableBoardRead().powerExtremes.allKnown = true;
    f.mutableBoardRead().powerExtremes.allMaxToughness = 4;
    EXPECT_EQ(test("Creature.greatestToughness", f), Match::Yes);
    f.mutableBoardRead().powerExtremes.allMaxToughness = 5;
    EXPECT_EQ(test("Creature.greatestToughness", f), Match::No);
    f.mutableBoardRead().powerExtremes.allKnown = false;
    f.mutableBoardRead().powerExtremes.allMaxToughness = 5;
    EXPECT_EQ(test("Creature.greatestToughness", f), Match::No);
    f.mutableBoardRead().powerExtremes.allMaxToughness = 4;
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
    f.mutableBoardRead().powerExtremes.allKnown = true;
    f.mutableBoardRead().powerExtremes.minToughnessByController.insert(7, 1);
    EXPECT_EQ(test("Creature.leastToughnessControlledByOpponent", f), Match::Yes);
    f.youControl = true;
    f.controllerId = 5;
    f.mutableBoardRead().powerExtremes.minToughnessByController.insert(5, 1);
    EXPECT_EQ(test("Creature.leastToughnessControlledByOpponent", f), Match::No);
    EXPECT_EQ(test("Creature.leastToughnessControlledByYou", f), Match::Yes);

    f.triggeredPlayerKnown = true;
    f.controlledByTriggeredPlayer = true;
    f.mutableBoardRead().powerExtremes.minToughnessByController.insert(5, 0);
    EXPECT_EQ(test("Creature.leastToughnessControlledByTriggeredPlayer", f), Match::No);
    f.mutableBoardRead().powerExtremes.minToughnessByController.insert(5, 1);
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
    f.mutableBoardRead().powerExtremes.cmcAllKnown = true;
    f.mutableBoardRead().powerExtremes.allMinCMC = 3;
    EXPECT_EQ(test("Permanent.lowestCMC", f), Match::Yes);
    f.mutableBoardRead().powerExtremes.allMinCMC = 2;
    EXPECT_EQ(test("Permanent.lowestCMC", f), Match::No);
    f.mutableBoardRead().powerExtremes.cmcAllKnown = false;
    f.mutableBoardRead().powerExtremes.allMinCMC = 2;
    EXPECT_EQ(test("Permanent.lowestCMC", f), Match::No); // a cheaper permanent was read
    f.mutableBoardRead().powerExtremes.allMinCMC = 3;
    EXPECT_EQ(test("Permanent.lowestCMC", f), Match::Unknown);

    // A card that is not a battlefield permanent is never among the compared permanents.
    f.mutableBoardRead().powerExtremes.cmcAllKnown = true;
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
    f.mutableBoardRead().powerExtremes.cmcAllKnown = true;
    f.mutableBoardRead().powerExtremes.greatestCreatureCMC = 5;
    EXPECT_EQ(test("Creature.greatestCMC_Creature", f), Match::Yes);
    f.mutableBoardRead().powerExtremes.greatestCreatureCMC = 6;
    EXPECT_EQ(test("Creature.greatestCMC_Creature", f), Match::No);
    f.mutableBoardRead().powerExtremes.cmcAllKnown = false;
    f.mutableBoardRead().powerExtremes.greatestCreatureCMC = 5;
    EXPECT_EQ(test("Creature.greatestCMC_Creature", f), Match::Unknown);
    f.mutableBoardRead().powerExtremes.greatestCreatureCMC = 6;
    EXPECT_EQ(test("Creature.greatestCMC_Creature", f), Match::No); // a greater creature was read

    // The compared set holds creatures only.
    CardFacts artifact = makeCard({"Artifact"});
    artifact.cmc = 1;
    artifact.mutableBoardRead().powerExtremes.cmcAllKnown = true;
    artifact.mutableBoardRead().powerExtremes.greatestCreatureCMC = 5;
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
    f.mutableBoardRead().powerExtremes.yourYardKnown = true;
    f.mutableBoardRead().powerExtremes.yourYardMaxPower = 2;
    EXPECT_EQ(test("Creature.yardGreatestPower", f), Match::Yes);
    f.mutableBoardRead().powerExtremes.yourYardMaxPower = 3;
    EXPECT_EQ(test("Creature.yardGreatestPower", f), Match::No);
    f.mutableBoardRead().powerExtremes.yourYardKnown = false;
    f.mutableBoardRead().powerExtremes.yourYardMaxPower = 2;
    EXPECT_EQ(test("Creature.yardGreatestPower", f), Match::Unknown);

    // An opponent's graveyard card compares against that graveyard's set.
    CardFacts theirs = makeCard();
    theirs.mutableBoardRead().powerExtremes.yourYardKnown = true;
    theirs.mutableBoardRead().powerExtremes.yourYardMaxPower = 9;
    theirs.mutableBoardRead().powerExtremes.oppYardKnown = true;
    theirs.mutableBoardRead().powerExtremes.oppYardMaxPower = 2;
    EXPECT_EQ(test("Creature.yardGreatestPower", theirs), Match::Yes);

    // A card with no power can't be the greatest.
    CardFacts land = makeCard({"Land"});
    land.powerKnown = false;
    land.mutableBoardRead().powerExtremes.yourYardKnown = true;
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
    f.mutableBoardRead().boardSummary.known = true;
    f.mutableBoardRead().boardSummary.creatureTypesKnown = true;
    f.mutableBoardRead().boardSummary.mostProminentCreatureTypes = {"Elf"};
    EXPECT_EQ(test("Card.MostProminentCreatureType Elf", f), Match::Yes);
    EXPECT_EQ(test("Card.MostProminentCreatureType Human", f), Match::No);
    EXPECT_EQ(test("Card.!MostProminentCreatureType Human", f), Match::Yes);
    // A tie: every tied type is prominent.
    f.mutableBoardRead().boardSummary.mostProminentCreatureTypes = {"Elf", "Human"};
    EXPECT_EQ(test("Card.MostProminentCreatureType Human", f), Match::Yes);
}

TEST(SuperlativeSharesSecondPass, PowerExtremeTriggeredForms)
{
    for (const char *sel :
         {"Creature.leastPowerControlledByTriggeredPlayer", "Creature.leastPowerControlledByTriggeredTarget",
          "Creature.leastPowerControlledByTriggeredDefendingPlayer",
          "Creature.greatestPowerControlledByTriggeredPlayer"}) {
        EXPECT_TRUE(supported(sel)) << sel;
    }

    CardFacts f = makeCard();
    f.power = 1;
    f.controllerId = 4;
    f.mutableBoardRead().powerExtremes.allKnown = true;
    f.mutableBoardRead().powerExtremes.minByController.insert(4, 1);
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
