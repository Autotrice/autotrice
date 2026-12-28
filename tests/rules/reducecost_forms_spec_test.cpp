// ReduceCost statics: pins the Valid$/Type$/Amount$ shapes cost_modifier already applies, and the shapes that stay
// manual. Lines are `S:` values as in Forge scripts; scripts are made-up (CR 601.2f).
#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/cost_modifier.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/effects/effect_static.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QStringList reasons(const char *line)
{
    CardFace face;
    return checkStaticLine(face, ScriptAbility::parse(QString::fromLatin1(line)));
}

CostModifier mod(const char *line)
{
    return CostModifier::parse(ScriptAbility::parse(QString::fromLatin1(line)));
}
} // namespace

TEST(ReducecostFormsSpecTest, FaceDownAndCastFromGraveyardFiltersAreSupported)
{
    const char *faceDown = "Mode$ ReduceCost | ValidCard$ Card.faceDown | Type$ Spell | Activator$ You | Amount$ 1";
    EXPECT_TRUE(reasons(faceDown).isEmpty());
    EXPECT_TRUE(mod(faceDown).isSupported());
    const char *fromGrave =
        "Mode$ ReduceCost | ValidCard$ Card.wasCastFromYourGraveyard | Type$ Spell | Activator$ You | Amount$ 2";
    EXPECT_TRUE(reasons(fromGrave).isEmpty());
    EXPECT_EQ(mod(fromGrave).amount, 2);
}

TEST(ReducecostFormsSpecTest, CommaListOfTypesIsSupported)
{
    const char *line = "Mode$ ReduceCost | ValidCard$ Instant,Sorcery | Type$ Spell | Activator$ You | Amount$ 1";
    EXPECT_TRUE(reasons(line).isEmpty());
    const CostModifier m = mod(line);
    EXPECT_EQ(m.applies, CostModifier::Applies::Spell);
    EXPECT_EQ(m.activator, CostModifier::Activator::You);
}

TEST(ReducecostFormsSpecTest, ConditionedAmountIsSupported)
{
    EXPECT_TRUE(
        reasons("Mode$ ReduceCost | ValidCard$ Card | Type$ Spell | Activator$ You | Amount$ 1 | CheckSVar$ X | "
                "SVarCompare$ GE1")
            .isEmpty());
}

TEST(ReducecostFormsSpecTest, OnlyFirstSpellIsSupportedForSpellPrices)
{
    // "The first <kind> spell you cast each turn": the server counts the activator's earlier matching casts.
    const char *line =
        "Mode$ ReduceCost | ValidCard$ Artifact | Activator$ You | Type$ Spell | OnlyFirstSpell$ True | Amount$ 1";
    EXPECT_TRUE(reasons(line).isEmpty());
    EXPECT_TRUE(mod(line).isSupported());
    EXPECT_TRUE(mod(line).onlyFirstSpell);
    const char *raise =
        "Mode$ RaiseCost | ValidCard$ Card | Activator$ Opponent | Type$ Spell | OnlyFirstSpell$ True | Amount$ 1";
    EXPECT_TRUE(reasons(raise).isEmpty());
    EXPECT_TRUE(mod(raise).onlyFirstSpell);
    EXPECT_FALSE(mod("Mode$ ReduceCost | ValidCard$ Artifact | Type$ Spell | Amount$ 1").onlyFirstSpell);
    // A ValidSpell$ beside it narrows which earlier casts use up the first spell, so the pair stays supported.
    const char *validSpell = "Mode$ ReduceCost | OnlyFirstSpell$ True | Type$ Spell | ValidSpell$ "
                             "Spell.Instant,Spell.Sorcery | Activator$ You | Amount$ 3";
    EXPECT_TRUE(reasons(validSpell).isEmpty());
    EXPECT_TRUE(mod(validSpell).onlyFirstSpell);
}

TEST(ReducecostFormsSpecTest, IsTargetingValidSpellIsReadAgainstTheSpellsTargets)
{
    // Head of the Class: `ValidSpell$ Spell.IsTargeting Valid Creature`. The form is supported; the server judges it
    // against the arrows drawn for the spell when it prices the cost.
    const char *line =
        "Mode$ ReduceCost | ValidCard$ Card | Type$ Spell | ValidSpell$ Spell.IsTargeting Valid Creature "
        "| Activator$ You | OnlyFirstSpell$ True | Amount$ 1";
    EXPECT_TRUE(reasons(line).isEmpty());
    const CostModifier m = mod(line);
    EXPECT_TRUE(m.isSupported());
    EXPECT_EQ(m.applies, CostModifier::Applies::Spell);
    EXPECT_TRUE(m.validSpellSelector.isSupported());
    EXPECT_TRUE(m.onlyFirstSpell);

    // Never a guessed No: without target facts the answer is Unknown, with them each target is judged.
    SpellAbilityFacts facts;
    facts.isSpell = true;
    EXPECT_EQ(m.validSpellSelector.matches(facts), Match::Unknown);
    facts.targetsKnown = true;
    EXPECT_EQ(m.validSpellSelector.matches(facts), Match::No);
    CardFacts creature;
    creature.typesKnown = true;
    creature.types = {"Creature"};
    facts.targets = {creature};
    EXPECT_EQ(m.validSpellSelector.matches(facts), Match::Yes);
    CardFacts artifact;
    artifact.typesKnown = true;
    artifact.types = {"Artifact"};
    facts.targets = {artifact};
    EXPECT_EQ(m.validSpellSelector.matches(facts), Match::No);
}

TEST(ReducecostFormsSpecTest, OnlyFirstSpellStaysManualOffASpellPriceOrWithAnotherValue)
{
    EXPECT_EQ(
        reasons("Mode$ ReduceCost | ValidCard$ Artifact | Activator$ You | Type$ Ability | OnlyFirstSpell$ True | "
                "Amount$ 1"),
        QStringList{"static:ReduceCost:cond:OnlyFirstSpell"});
    EXPECT_EQ(reasons("Mode$ ReduceCost | ValidCard$ Artifact | Activator$ You | Type$ Spell | OnlyFirstSpell$ False | "
                      "Amount$ 1"),
              QStringList{"static:ReduceCost:cond:OnlyFirstSpell"});
}

TEST(ReducecostFormsSpecTest, StaticReasonsMatchWhatTheFaceCheckReports)
{
    for (const char *line :
         {"Mode$ ReduceCost | ValidCard$ Card | Type$ Spell | Activator$ You | Amount$ 1",
          "Mode$ ReduceCost | ValidCard$ Card | ValidSpell$ Spell.Buyback | Activator$ You | Amount$ 2",
          "Mode$ RaiseCost | ValidCard$ Card | Type$ Spell | Activator$ Player.Enchanted | Amount$ 1",
          "Mode$ ReduceCost | ValidCard$ Card.Self | Type$ Spell | Amount$ 1 | ValidTarget$ Spell.Blue"}) {
        QStringList expected;
        for (const QString &why : CostModifier::staticReasons(ScriptAbility::parse(QString::fromLatin1(line)))) {
            expected.append(QStringLiteral("static:") +
                            (QString::fromLatin1(line).contains("RaiseCost") ? "RaiseCost" : "ReduceCost") + ":" + why);
        }
        EXPECT_EQ(reasons(line), expected) << line;
    }
}

namespace
{
QStringList effectReasons(const QString &staticLine, const QMap<QString, QString> &extra = {})
{
    QMap<QString, QString> svars = extra;
    svars.insert("Cheap", staticLine);
    const EffectStaticSpec spec =
        EffectStaticSpec::parse(ScriptAbility::parse("SP$ Effect | StaticAbilities$ Cheap | Duration$ EOT"), svars);
    return spec.reasons;
}
} // namespace

TEST(ReducecostFormsSpecTest, EffectHostedCostStaticsAreSupportedLikePrintedOnes)
{
    // Was refused as `static:mode.ReduceCost` whatever the line said.
    EXPECT_TRUE(
        effectReasons("Mode$ ReduceCost | ValidCard$ Creature | Type$ Spell | Activator$ You | Amount$ 1").isEmpty());
    EXPECT_TRUE(
        effectReasons("Mode$ RaiseCost | ValidCard$ Card | Type$ Spell | Activator$ Opponent | Amount$ 2").isEmpty());
    EXPECT_TRUE(effectReasons("Mode$ ReduceCost | ValidCard$ Card | Type$ Spell | Activator$ You | Amount$ X",
                              {{"X", "Count$ValidGraveyard Creature.YouOwn"}})
                    .isEmpty());
    EXPECT_TRUE(effectReasons(
                    "Mode$ ReduceCost | ValidCard$ Card | Type$ Spell | Activator$ You | Color$ W U B R G | Amount$ 1")
                    .isEmpty());
}

TEST(ReducecostFormsSpecTest, EffectHostedCostStaticsKeepTheSameReasons)
{
    EXPECT_EQ(effectReasons(
                  "Mode$ ReduceCost | ValidCard$ Artifact | Type$ Ability | Activator$ You | OnlyFirstSpell$ True | "
                  "Amount$ 1"),
              QStringList{"static:ReduceCost:cond:OnlyFirstSpell"});
    // The server reports a dash cast as a cast mode, so a price that names it is read.
    EXPECT_TRUE(
        effectReasons("Mode$ ReduceCost | ValidCard$ Card | ValidSpell$ Spell.Dash | Activator$ You | Amount$ 2")
            .isEmpty());
    EXPECT_EQ(effectReasons("Mode$ ReduceCost | ValidCard$ Card | Type$ Spell | Activator$ You | Amount$ X",
                            {{"X", "Count$ValidLibrary Dragon.OppOwn"}}),
              QStringList{"static:ReduceCost:amount:X"});
    // Your own library is counted (#3434).
    EXPECT_TRUE(effectReasons("Mode$ ReduceCost | ValidCard$ Card | Type$ Spell | Activator$ You | Amount$ X",
                              {{"X", "Count$ValidLibrary Dragon.YouOwn"}})
                    .isEmpty());
}

TEST(ReducecostFormsSpecTest, SpellTargetsAreReadOnTheStack)
{
    // `ValidTarget$Spell...` names a spell on the stack: its types are read like a card's, and the server
    // additionally requires the target to be a spell (not a permanent with the same types).
    for (const char *line :
         {"Mode$ ReduceCost | ValidCard$ Card.Self | Type$ Spell | Amount$ 1 | Color$ 1 U | "
          "ValidTarget$Spell.Instant,Spell.Sorcery | EffectZone$ All",
          "Mode$ ReduceCost | ValidCard$ Card.Self | Type$ Spell | Amount$ 2 | ValidTarget$Spell.Blue | EffectZone$ "
          "All",
          "Mode$ ReduceCost | ValidCard$ Card.Self | Type$ Spell | Amount$ 2 | ValidTarget$Spell.Creature | "
          "EffectZone$ All",
          "Mode$ RaiseCost | ValidTarget$Spell.Self | Activator$ Player | Type$ Spell | Amount$ 2 | EffectZone$ "
          "Stack"}) {
        EXPECT_TRUE(reasons(line).isEmpty()) << line;
        const CostModifier m = mod(line);
        EXPECT_TRUE(m.hasValidTarget) << line;
        EXPECT_TRUE(m.validTargetSpellOnly) << line;
        EXPECT_TRUE(m.validTarget.isSupported()) << line;
    }
    // A mixed list is not half-applied as spell-only. #2170 reads the Spell base in every selector, so the whole list
    // is matched alternative by alternative; an unreadable alternative still keeps it manual.
    const char *mixed =
        "Mode$ ReduceCost | ValidCard$ Card.Self | Type$ Spell | Amount$ 1 | ValidTarget$Spell.Instant,Creature";
    EXPECT_TRUE(reasons(mixed).isEmpty());
    EXPECT_FALSE(mod(mixed).validTargetSpellOnly);
    EXPECT_FALSE(reasons("Mode$ ReduceCost | ValidCard$ Card.Self | Type$ Spell | Amount$ 1 | "
                         "ValidTarget$Spell.Instant,Creature.NoSuchProperty")
                     .isEmpty());
    // A player target is not a spell.
    EXPECT_FALSE(
        mod("Mode$ ReduceCost | ValidCard$ Card.Self | Type$ Spell | Amount$ 1 | ValidTarget$Player.EnchantedBy")
            .validTargetSpellOnly);
}

TEST(ReducecostFormsSpecTest, PlayerCounterKindsAreRead)
{
    // Any player counter kind, not just the four named ones before: rad counters (Mariposa Military Base).
    const CountExpr rad = CountExpr::parseAmount("Count$YourCountersRAD", {});
    ASSERT_TRUE(rad.isSupported());
    BoardView board;
    PlayerStats you;
    you.you = true;
    you.id = 1;
    you.counters = {{"radiation", 2}}; // the name the server gives a rad counter
    board.playerStats = {you};
    EXPECT_EQ(rad.evaluate(board), 2);

    // Every other count of one player's counters finds them under the same name.
    board.targetPlayerCounters = {{"radiation", 3}};
    EXPECT_EQ(CountExpr::parseAmount("TargetedPlayer$Counters.RAD", {}).evaluate(board), 3);
    board.targetedControllerCounters = {{"radiation", 4}};
    EXPECT_EQ(CountExpr::parseAmount("TargetedController$Counters.RAD", {}).evaluate(board), 4);
    BoardView::TriggeredPlayerView damaged;
    damaged.counters = {{"radiation", 5}};
    board.triggeredTargetPlayer = damaged;
    EXPECT_EQ(CountExpr::parseAmount("TriggeredTarget$Counters.RAD", {}).evaluate(board), 5);
    EXPECT_EQ(CountExpr::parseAmount("PlayerCountPlayers$Counters.RAD", {}).evaluate(board), 2);

    // The ability's own ReduceCost$ reads it too.
    const CostModifier own = CostModifier::fromAbilityParam(
        ScriptAbility::parse("AB$ Draw | Cost$ 5 T | NumCards$ 1 | ReduceCost$ X"), {{"X", "Count$YourCountersRAD"}});
    EXPECT_TRUE(own.isSupported()) << own.reasons.join(",").toStdString();
    EXPECT_TRUE(own.counted);
    EXPECT_EQ(own.count.evaluate(board), 2);

    // "for each counter among players and permanents" adds rad counters up with the rest, and life is not one.
    const CountExpr all = CountExpr::parseAmount("PlayerCountPlayers$Counters.ALL", {});
    ASSERT_TRUE(all.isSupported());
    board.playerStats[0].counters = {{"life", 40}, {"poison", 1}, {"radiation", 2}};
    EXPECT_EQ(all.evaluate(board), 3);

    // Life has its own count (Count$YourLifeTotal), not a counter one.
    EXPECT_FALSE(CountExpr::parseAmount("Count$YourCountersLife", {}).isSupported());
}

TEST(ReducecostFormsSpecTest, LumberingMegaslothIsFullyRead)
{
    const QString folder = qEnvironmentVariable("FORGE_CARDSFOLDER");
    if (folder.isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    CardScriptLibrary library;
    ASSERT_GT(library.index(folder), 0);
    const auto found = library.find(QStringLiteral("Lumbering Megasloth"));
    ASSERT_TRUE(found);
    const CardFace &face = found.script->faces[0];
    int statics = 0;
    for (const ScriptAbility &ab : face.statics) {
        if (!CostModifier::isCostModifier(ab)) {
            continue;
        }
        ++statics;
        const QStringList why = CostModifier::staticReasons(ab, face.svars);
        EXPECT_TRUE(why.isEmpty()) << why.join(",").toStdString();
    }
    EXPECT_GT(statics, 0);
}
