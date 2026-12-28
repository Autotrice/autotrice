// Static lines below are `S:` values as they appear in Forge scripts; the cards are not copied.

#include <QDirIterator>
#include <QFile>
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

// #4455: a parameter nobody reads may be a condition, so its line is not one the server applies.
TEST(CostModifierParse, AnUnreadParameterIsAReason)
{
    const QString line = QStringLiteral("Mode$ %1 | ValidCard$ Card | Type$ Spell | Amount$ 1 | %2");
    const auto reasons = [&](const char *mode, const char *rest) {
        const ScriptAbility s = ScriptAbility::parse(line.arg(QString::fromLatin1(mode), QString::fromLatin1(rest)));
        return (s.api == QLatin1String("SetCost") ? CostModifier::parseSetCost(s) : CostModifier::parse(s)).reasons;
    };
    EXPECT_EQ(reasons("ReduceCost", "OnlyIfRaining$ True"), QStringList{"cond:OnlyIfRaining"});
    EXPECT_EQ(reasons("RaiseCost", "OnlyIfRaining$ True"), QStringList{"cond:OnlyIfRaining"});
    EXPECT_EQ(reasons("SetCost", "RaiseTo$ True | OnlyIfRaining$ True"), QStringList{"set-cost:cond:OnlyIfRaining"});
    EXPECT_EQ(reasons("ReduceCost", "Cost$ PayLife<1>"), QStringList{"cond:Cost"}); // read on a raise only
    EXPECT_EQ(reasons("ReduceCost", "FirstForetell$ True"), QStringList{"cond:FirstForetell"});
    EXPECT_EQ(reasons("RaiseCost", "UnlessValidTarget$ True"),
              QStringList{"cond:UnlessValidTarget"}); // no target named
    EXPECT_EQ(reasons("RaiseCost", "ForEachShard$ Black"), QStringList{"cond:ForEachShard"});
    EXPECT_FALSE(reasons("ReduceCost", "PlayerTurn$ Opponent").isEmpty());
    EXPECT_FALSE(reasons("ReduceCost", "Phases$ Teatime").isEmpty());
    EXPECT_TRUE(reasons("ReduceCost", "Description$ x | Secondary$ True").isEmpty());
}

TEST(CostModifierParse, TurnPhaseAndUnlessTargetAreConditions)
{
    const CostModifier end = mod("Mode$ ReduceCost | ValidCard$ Card.Self | Type$ Spell | Amount$ 2 | Phases$ End of "
                                 "Turn | PlayerTurn$ You | EffectZone$ All");
    ASSERT_TRUE(end.isSupported()) << end.reasons.join(',').toStdString();
    BoardView board;
    EXPECT_EQ(end.condition.evaluate(end.condition.measure(board, {})), Match::Unknown);
    for (const bool yours : {false, true}) {
        for (const int phase : {3, 10}) {
            board.yourTurn = yours;
            board.currentPhase = phase;
            EXPECT_EQ(end.condition.evaluate(end.condition.measure(board, {})),
                      yours && phase == 10 ? Match::Yes : Match::No);
        }
    }
    const CostModifier unless = mod("Mode$ RaiseCost | ValidCard$ Card | ValidTarget$ Creature.YouCtrl | "
                                    "UnlessValidTarget$ True | Type$ Spell | Amount$ 8");
    EXPECT_TRUE(unless.isSupported());
    EXPECT_TRUE(unless.unlessValidTarget);
}

// Lists every cost parameter in the card scripts nobody reads. A new one here needs a reader or has to stay by hand.
TEST(CostModifierParse, RealCostLinesHaveNoOtherUnreadParameter)
{
    const QString folder = qEnvironmentVariable("FORGE_CARDSFOLDER");
    if (folder.isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    QStringList unread;
    int lines = 0;
    QDirIterator it(folder, {QStringLiteral("*.txt")}, QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        QFile file(it.next());
        ASSERT_TRUE(file.open(QIODevice::ReadOnly));
        const CardScript script = CardScript::parse(QString::fromUtf8(file.readAll()));
        for (const CardFace &face : script.faces) {
            QList<ScriptAbility> all = face.statics;
            for (const QString &svar : face.svars) {
                if (svar.startsWith(QLatin1String("Mode$"))) {
                    all.append(ScriptAbility::parse(svar));
                }
            }
            for (const ScriptAbility &line : all) {
                const bool setCost = line.api == QLatin1String("SetCost");
                if (!setCost && !CostModifier::isCostModifier(line)) {
                    continue;
                }
                ++lines;
                const CostModifier read =
                    setCost ? CostModifier::parseSetCost(line, face.svars) : CostModifier::parse(line, face.svars);
                for (const QString &reason : read.reasons) {
                    const QString key = reason.section(QLatin1String("cond:"), 1);
                    // Relative$ is read; what stays by hand there is a count of something paid while casting.
                    if (reason.contains(QLatin1String("cond:")) && line.has(key) && key != QLatin1String("Relative")) {
                        unread << face.name + QLatin1Char(' ') + key;
                    }
                }
            }
        }
    }
    EXPECT_GT(lines, 600);
    unread.removeAll(QStringLiteral("Drought ForEachShard"));
    EXPECT_TRUE(unread.isEmpty()) << unread.join(QLatin1Char('\n')).toStdString();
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
