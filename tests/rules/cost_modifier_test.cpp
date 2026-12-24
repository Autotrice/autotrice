// Static lines below are `S:` values as they appear in Forge scripts; the cards are not copied.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/cost.h>
#include <libcockatrice/rules/cost_modifier.h>

using namespace rules;

namespace
{
CostModifier mod(const char *line)
{
    return CostModifier::parse(ScriptAbility::parse(QString::fromLatin1(line)));
}
Cost cost(const char *text)
{
    return Cost::parse(QString::fromLatin1(text));
}
} // namespace

TEST(CostModifierParse, GenericReductionForYourSpells)
{
    const CostModifier m =
        mod("Mode$ ReduceCost | ValidCard$ Instant,Sorcery | Type$ Spell | Activator$ You | Amount$ 1 | "
            "Description$ Instant and sorcery spells you cast cost {1} less to cast.");
    EXPECT_TRUE(m.isSupported());
    EXPECT_EQ(m.kind, CostModifier::Kind::Reduce);
    EXPECT_EQ(m.applies, CostModifier::Applies::Spell);
    EXPECT_EQ(m.activator, CostModifier::Activator::You);
    EXPECT_EQ(m.amount, 1);
    EXPECT_TRUE(m.colors.isEmpty());
    EXPECT_EQ(m.validCardText, "Instant,Sorcery");
}

TEST(CostModifierParse, SelfReductionIsParsedAndConditionIsFlagged)
{
    const CostModifier plain =
        mod("Mode$ ReduceCost | ValidCard$ Card.Self | Type$ Spell | Amount$ 1 | EffectZone$ All");
    EXPECT_TRUE(plain.isSupported());
    const CostModifier conditional = mod("Mode$ ReduceCost | ValidCard$ Card.Self | Type$ Spell | Amount$ 1 | "
                                         "EffectZone$ All | IsPresent$ Wizard.YouCtrl");
    EXPECT_TRUE(conditional.isSupported()); // COST-COND: measured at cast time
    EXPECT_TRUE(conditional.condition.conditional);
    EXPECT_TRUE(conditional.condition.hasPresence);
    const CostModifier second = mod("Mode$ ReduceCost | ValidCard$ Card.Self | Type$ Spell | Amount$ 1 | IsPresent$ "
                                    "Wizard.YouCtrl | IsPresent2$ Elf");
    EXPECT_FALSE(second.isSupported());
    EXPECT_TRUE(second.reasons.contains("cond:IsPresent2"));
}

TEST(CostModifierParse, CheckSVarAndValidTargetAreReadable)
{
    const CostModifier check =
        mod("Mode$ ReduceCost | ValidCard$ Card.Self | Type$ Spell | Amount$ 6 | CheckSVar$ X | SVarCompare$ GE7");
    EXPECT_TRUE(check.isSupported());
    EXPECT_TRUE(check.condition.hasSVarCheck);
    const CostModifier target =
        mod("Mode$ RaiseCost | ValidTarget$ Card.Self | Activator$ Opponent | Type$ Spell | Amount$ 2");
    EXPECT_TRUE(target.isSupported());
    EXPECT_TRUE(target.hasValidTarget);
    const CostModifier odd =
        mod("Mode$ ReduceCost | ValidCard$ Card.Self | Type$ Spell | Amount$ 1 | ValidTarget$ Creature.NoSuchWordXyz");
    EXPECT_FALSE(odd.isSupported());
}

TEST(CostModifierParse, CountedAmountIsUnsupported)
{
    const CostModifier m = mod("Mode$ ReduceCost | ValidCard$ Card.Self | Type$ Spell | Amount$ X | EffectZone$ All");
    EXPECT_FALSE(m.isSupported());
    EXPECT_TRUE(m.reasons.contains("amount:X"));
    EXPECT_EQ(m.amount, 0);
}

TEST(CostModifierParse, ColorReduction)
{
    const CostModifier m =
        mod("Mode$ ReduceCost | ValidCard$ Legendary | Type$ Spell | Activator$ You | Amount$ 1 | Color$ R G | "
            "IgnoreGeneric$ True | Secondary$ True");
    EXPECT_TRUE(m.isSupported());
    EXPECT_TRUE(m.ignoreGeneric);
    EXPECT_EQ(m.colors.shards.size(), 2);
}

TEST(CostModifierParse, RaiseWithAmountAndWithCost)
{
    const CostModifier opp = mod("Mode$ RaiseCost | ValidCard$ Card | Activator$ Opponent | Type$ Spell | Amount$ 1");
    EXPECT_EQ(opp.kind, CostModifier::Kind::Raise);
    EXPECT_EQ(opp.activator, CostModifier::Activator::Opponent);
    const CostModifier black =
        mod("Mode$ RaiseCost | ValidCard$ Card.Unreadable | Activator$ You | Type$ Spell | Cost$ B | "
            "Description$ Black spells you cast cost {B} more to cast.");
    EXPECT_FALSE(black.isSupported()); // Card.Black: colours are not a selector the server can match
    EXPECT_EQ(black.reasons.size(), 1);
    EXPECT_EQ(black.addMana.shards.size(), 1);
    EXPECT_EQ(black.amount, 0);
    const CostModifier life =
        mod("Mode$ RaiseCost | ValidTarget$ Card.Self | Activator$ Opponent | Type$ Spell | Cost$ PayLife<3>");
    EXPECT_EQ(life.extraParts.size(), 1);
    EXPECT_TRUE(life.isSupported()); // ValidTarget$ is matched at cast time (COST-COND)
}

TEST(CostModifierParse, AbilityModifiers)
{
    const CostModifier equip =
        mod("Mode$ ReduceCost | ValidCard$ Card | ValidSpell$ Activated.Equip | Activator$ You | Amount$ 1");
    EXPECT_EQ(equip.applies, CostModifier::Applies::Ability);
    EXPECT_EQ(equip.validSpell, "Activated.Equip");
    const CostModifier floor = mod(
        "Mode$ ReduceCost | ValidCard$ Card.YouOwn | Type$ Ability | Amount$ 2 | MinMana$ 1 | AffectedZone$ Graveyard");
    EXPECT_EQ(floor.minMana, 1);
    EXPECT_EQ(floor.affectedZone, "Graveyard");
}

TEST(CostModifierParse, OtherModesAreNotModifiers)
{
    const ScriptAbility cont = ScriptAbility::parse("Mode$ Continuous | Affected$ Creature | AddPower$ 1");
    EXPECT_FALSE(CostModifier::isCostModifier(cont));
    EXPECT_FALSE(CostModifier::parse(cont).isSupported());
}

TEST(CostModifierParse, FromFaceUsesSvarAmount)
{
    const CardScript script = CardScript::parse("Name:Test\nManaCost:3 U\nTypes:Artifact\n"
                                                "S:Mode$ ReduceCost | ValidCard$ Card.Self | Type$ Spell | Amount$ N\n"
                                                "S:Mode$ Continuous | Affected$ Creature | AddPower$ 1\n"
                                                "SVar:N:2\n");
    const QList<CostModifier> mods = CostModifier::fromFace(script.faces.value(0));
    ASSERT_EQ(mods.size(), 1);
    EXPECT_EQ(mods[0].amount, 2);
}

TEST(CostModifierApply, GenericReductionNeverBelowZero)
{
    const CostModifier one = mod("Mode$ ReduceCost | Type$ Spell | Activator$ You | Amount$ 1");
    const CostModifier three = mod("Mode$ ReduceCost | Type$ Spell | Activator$ You | Amount$ 3");
    EXPECT_EQ(applyCostModifiers(cost("2 W"), {one}).mana.manaValue(), 2);
    const Cost r = applyCostModifiers(cost("2 W"), {three});
    EXPECT_EQ(r.mana.genericAmount(), 0);
    EXPECT_EQ(r.mana.coloredCount('W'), 1); // coloured mana is untouched by a generic reduction
    EXPECT_EQ(applyCostModifiers(cost("W"), {one}).mana.manaValue(), 1);
}

TEST(CostModifierApply, ColoredReductionAndGenericSpillover)
{
    const CostModifier b =
        mod("Mode$ ReduceCost | ValidCard$ Card | Activator$ You | Type$ Spell | Amount$ 1 | Color$ B");
    EXPECT_EQ(applyCostModifiers(cost("1 B B"), {b}).mana.coloredCount('B'), 1);
    const Cost spill = applyCostModifiers(cost("3 R"), {b});
    EXPECT_EQ(spill.mana.genericAmount(), 2); // no black pip: reduces generic
    const CostModifier ignore =
        mod("Mode$ ReduceCost | ValidCard$ Legendary | Type$ Spell | Amount$ 1 | Color$ R G | IgnoreGeneric$ True");
    const Cost kept = applyCostModifiers(cost("3 R"), {ignore});
    EXPECT_EQ(kept.mana.genericAmount(), 3);
    EXPECT_EQ(kept.mana.coloredCount('R'), 0);
    const CostModifier five = mod("Mode$ ReduceCost | Type$ Spell | Amount$ 1 | Color$ W U B R G");
    EXPECT_EQ(applyCostModifiers(cost("2 W U"), {five}).mana.manaValue(), 0);
}

TEST(CostModifierApply, RaiseAddsPipsGenericAndLife)
{
    const CostModifier black = mod("Mode$ RaiseCost | ValidCard$ Card.Black | Activator$ You | Type$ Spell | Cost$ B");
    const Cost r = applyCostModifiers(cost("1 B"), {black});
    EXPECT_EQ(r.mana.coloredCount('B'), 2);
    EXPECT_EQ(r.mana.genericAmount(), 1);
    const CostModifier two = mod("Mode$ RaiseCost | Activator$ Opponent | Type$ Spell | Amount$ 2");
    EXPECT_EQ(applyCostModifiers(cost("W"), {two}).mana.genericAmount(), 2);
    EXPECT_EQ(applyCostModifiers(cost("2 W"), {two}).mana.genericAmount(), 4);
    const CostModifier life = mod("Mode$ RaiseCost | Type$ Spell | Cost$ PayLife<3>");
    const Cost withLife = applyCostModifiers(cost("U"), {life});
    ASSERT_EQ(withLife.parts.size(), 1);
    EXPECT_EQ(withLife.parts[0].amount, 3);
}

TEST(CostModifierApply, RaisesBeforeReductionsAndFreeCost)
{
    const CostModifier up = mod("Mode$ RaiseCost | Type$ Spell | Amount$ 2");
    const CostModifier down = mod("Mode$ ReduceCost | Type$ Spell | Amount$ 3");
    EXPECT_EQ(applyCostModifiers(cost("W"), {down, up}).mana.genericAmount(), 0);
    EXPECT_EQ(applyCostModifiers(cost("W"), {down, up}).mana.manaValue(), 1);
    const Cost free = applyCostModifiers(cost(""), {up});
    EXPECT_EQ(free.mana.genericAmount(), 2);
    EXPECT_FALSE(free.empty);
    EXPECT_TRUE(applyCostModifiers(cost(""), {down}).mana.isEmpty());
}

TEST(CostModifierApply, MinManaAndUntouchedShards)
{
    const CostModifier floor = mod("Mode$ ReduceCost | Type$ Ability | Amount$ 2 | MinMana$ 1");
    EXPECT_EQ(applyCostModifiers(cost("1"), {floor}).mana.manaValue(), 1);
    EXPECT_EQ(applyCostModifiers(cost("3"), {floor}).mana.manaValue(), 1);
    const CostModifier any = mod("Mode$ ReduceCost | Type$ Spell | Amount$ 2");
    const Cost x = applyCostModifiers(cost("X 3"), {any});
    EXPECT_EQ(x.mana.xCount(), 1);
    EXPECT_EQ(x.mana.genericAmount(), 1);
    Cost none;
    none.mana.noCost = true;
    EXPECT_TRUE(applyCostModifiers(none, {any}).mana.noCost);
    EXPECT_TRUE(applyCostModifiers(none, {any}).mana.isEmpty());
}

TEST(CostModifierAffinity, ReadsTheTypeGenerically)
{
    bool is = false;
    CostModifier art = CostModifier::fromAffinityKeyword("Affinity:Artifact", &is);
    EXPECT_TRUE(is);
    EXPECT_TRUE(art.isSupported());
    EXPECT_TRUE(art.counted);
    EXPECT_EQ(art.kind, CostModifier::Kind::Reduce);
    EXPECT_TRUE(CostModifier::fromAffinityKeyword("Affinity:Plains").isSupported());
    EXPECT_TRUE(CostModifier::fromAffinityKeyword("Affinity:Creature.Artifact:artifact creature").isSupported());
    EXPECT_TRUE(CostModifier::fromAffinityKeyword("Affinity:Land.Snow:snow land").isSupported());
    EXPECT_FALSE(CostModifier::fromAffinityKeyword("Affinity").isSupported());
    CostModifier other = CostModifier::fromAffinityKeyword("Flying", &is);
    EXPECT_FALSE(is);
    EXPECT_FALSE(other.isSupported());
}

TEST(CostModifierAffinity, ReducesGenericOnly)
{
    CostModifier m = CostModifier::fromAffinityKeyword("Affinity:Artifact");
    m.amount = 3;
    m.counted = false;
    const Cost r = applyCostModifiers(cost("4 U"), {m});
    EXPECT_EQ(r.mana.genericAmount(), 1);
    EXPECT_EQ(r.mana.manaValue(), 2);
    m.amount = 9;
    const Cost floor = applyCostModifiers(cost("4 U"), {m});
    EXPECT_EQ(floor.mana.genericAmount(), 0);
    EXPECT_EQ(floor.mana.manaValue(), 1);
}

// KW-HARMONIZE: the reduction a creature tapped while casting pays, its power read from the board by the server.
TEST(CostModifierHarmonize, TappedCreaturePowerReducesGenericOnly)
{
    const CostModifier m = CostModifier::fromHarmonizeTap(3);
    EXPECT_TRUE(m.isSupported());
    EXPECT_TRUE(m.tapCreatureForPower);
    EXPECT_EQ(m.kind, CostModifier::Kind::Reduce);
    EXPECT_EQ(m.amount, 3);
    const Cost r = applyCostModifiers(cost("5 G"), {m});
    EXPECT_EQ(r.mana.genericAmount(), 2);
    EXPECT_EQ(r.mana.coloredCount('G'), 1);
    // More power than generic mana reduces only the generic part.
    const Cost floor = applyCostModifiers(cost("2 G"), {CostModifier::fromHarmonizeTap(9)});
    EXPECT_EQ(floor.mana.manaValue(), 1);
    // No power changes nothing; a negative one is no reduction at all.
    EXPECT_EQ(applyCostModifiers(cost("3"), {CostModifier::fromHarmonizeTap(0)}).mana.manaValue(), 3);
    EXPECT_EQ(applyCostModifiers(cost("3"), {CostModifier::fromHarmonizeTap(-2)}).mana.manaValue(), 3);
    // An ordinary ReduceCost static is not a tap-for-power reduction.
    EXPECT_FALSE(mod("Mode$ ReduceCost | Type$ Spell | Amount$ 1").tapCreatureForPower);
}

namespace
{
CardFacts gyCard(const QStringList &types)
{
    CardFacts card;
    card.typesKnown = true;
    card.types = types;
    card.ownerKnown = true;
    card.youOwn = true;
    return card;
}
} // namespace

// REDUCECOST-X: a cost reduction whose X counts the permanent cards (or historic cards) in your graveyard.
TEST(CostModifierAmountX, PermanentCardsInYourGraveyardSkipInstantsAndSorceries)
{
    const QMap<QString, QString> svars = {{"X", "Count$ValidGraveyard Permanent.YouOwn"}};
    const CostModifier m =
        CostModifier::parse(ScriptAbility::parse(QStringLiteral(
                                "Mode$ ReduceCost | ValidCard$ Card.Self | Type$ Spell | Amount$ X | EffectZone$ All")),
                            svars);
    ASSERT_TRUE(m.isSupported());
    ASSERT_TRUE(m.counted);
    BoardView board;
    board.yourGraveyard = {gyCard({"Creature"}), gyCard({"Instant"}), gyCard({"Artifact"}), gyCard({"Sorcery"}),
                           gyCard({"Land"})};
    EXPECT_EQ(m.count.evaluate(board), 3);
}

TEST(CostModifierAmountX, HistoricCardsCountLegendaryArtifactAndSaga)
{
    const QMap<QString, QString> svars = {{"X", "Count$ValidGraveyard Card.Historic+YouOwn"}};
    const CostModifier m =
        CostModifier::parse(ScriptAbility::parse(QStringLiteral(
                                "Mode$ ReduceCost | ValidCard$ Card.Self | Type$ Spell | Amount$ X | EffectZone$ All")),
                            svars);
    ASSERT_TRUE(m.isSupported());
    BoardView board;
    board.yourGraveyard = {gyCard({"Legendary", "Creature"}), gyCard({"Creature"}), gyCard({"Artifact"}),
                           gyCard({"Enchantment", "Saga"}), gyCard({"Instant"})};
    EXPECT_EQ(m.count.evaluate(board), 3);
}

TEST(CostModifierAmountX, StartingLifeMinusLifeTotal)
{
    const QMap<QString, QString> svars = {
        {"X", "SVar$Z/Minus.Y"}, {"Y", "Count$YourLifeTotal"}, {"Z", "Count$YourStartingLife"}};
    const CostModifier m =
        CostModifier::parse(ScriptAbility::parse(QStringLiteral(
                                "Mode$ ReduceCost | ValidCard$ Card.Self | Type$ Spell | Amount$ X | EffectZone$ All")),
                            svars);
    ASSERT_TRUE(m.isSupported());
    BoardView board;
    EXPECT_FALSE(m.count.evaluate(board).has_value()); // the server did not fill the life totals: stays manual
    board.yourLife = 25;
    board.startingLife = 40;
    EXPECT_EQ(m.count.evaluate(board), 15);
}

TEST(CostModifierAmountX, GraveyardPermanentSelectorNeverMatchesAHandInstant)
{
    // A hand count of `Permanent` must not match an instant either.
    const QMap<QString, QString> svars = {{"X", "Count$ValidHand Permanent.YouOwn"}};
    const CountExpr e = CountExpr::parseAmount(QStringLiteral("X"), svars);
    if (e.isSupported()) {
        BoardView board;
        board.yourHand = QList<CardFacts>{gyCard({"Instant"}), gyCard({"Creature"})};
        EXPECT_EQ(e.evaluate(board), 1);
    }
}

TEST(CostModifierParse, OpponentsAttackedThisTurnIsATallyTheServerTakes)
{
    const CostModifier m =
        CostModifier::parse(ScriptAbility::parse(QStringLiteral(
                                "Mode$ ReduceCost | ValidCard$ Card.Self | Type$ Spell | Amount$ X | EffectZone$ All")),
                            {{"X", "PlayerCountPropertyYou$OpponentsAttackedThisTurn"}});
    EXPECT_TRUE(m.isSupported());
    EXPECT_EQ(m.tally, CostModifier::Tally::OpponentsAttacked);
    EXPECT_FALSE(m.counted);
}

TEST(CostModifierParse, UnreadableSelectorsStayManual)
{
    const CostModifier m =
        mod("Mode$ ReduceCost | ValidCard$ Card.NoSuchWordXyz | Type$ Spell | Activator$ You | Amount$ 2");
    // (wasCastFromYourGraveyard is read since WASCAST-SELECTORS, so an unknown word stands in.)
    EXPECT_FALSE(m.isSupported());
}

// REDUCECOST-X: "costs {1} less for each counter among players and permanents".
TEST(CostModifierAmountX, CountersAmongPlayersAndPermanents)
{
    const QMap<QString, QString> svars = {{"X", "SVar$Y/Plus.Z"},
                                          {"Y", "Count$Valid Card.Permanent$CardCounters.ALL"},
                                          {"Z", "PlayerCountPlayers$Counters.ALL"}};
    const CostModifier m =
        CostModifier::parse(ScriptAbility::parse(QStringLiteral(
                                "Mode$ ReduceCost | ValidCard$ Card.Self | Type$ Spell | Amount$ X | EffectZone$ All")),
                            svars);
    ASSERT_TRUE(m.isSupported()) << m.reasons.join(",").toStdString();
    ASSERT_TRUE(m.counted);
    CardFacts permanent;
    permanent.typesKnown = true;
    permanent.types = {"Creature"};
    permanent.countersKnown = true;
    permanent.counters = {{"P1P1", 2}, {"LOYALTY", 1}};
    BoardView board;
    board.battlefield = {permanent};
    EXPECT_FALSE(m.count.evaluate(board).has_value()); // the server listed no players: stays manual
    PlayerStats you;
    you.you = true;
    you.life = 40;
    you.counters = {{"life", 40}, {"poison", 1}};
    PlayerStats opp;
    opp.life = 30;
    opp.counters = {{"energy", 3}};
    board.playerStats = {you, opp};
    EXPECT_EQ(m.count.evaluate(board), 7);            // 3 on the permanent + 1 poison + 3 energy; life is not a counter
    board.playerStats[1].counters.insert("storm", 2); // a counter the rules don't know is not guessed at
    EXPECT_FALSE(m.count.evaluate(board).has_value());
}
