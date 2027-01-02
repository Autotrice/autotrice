/** @file t5_repl_untap_turn_test.cpp
 *  @brief t5b-repl-untap-turn: a permanent's "doesn't untap" line may carry a StaticCondition gate
 *         (`CheckSVar$`/`SVarCompare$`, `Condition$`) and a card-state selector word (`attackedLastTurn`), so the
 *         line holds only while the condition holds. Uses made-up scripts in the shapes the Forge cards use.
 *  @ingroup Tests
 */

#include <gtest/gtest.h>
#include <libcockatrice/rules/effects/effect_static.h>
#include <libcockatrice/rules/replacement_spec.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
ReplacementSpec parseLine(const QString &line)
{
    CardFace f;
    f.replacements.append(ScriptAbility::parse(line));
    return ReplacementSpec::parse(f, f.replacements[0]);
}

CardFacts creatureFacts()
{
    CardFacts facts;
    facts.typesKnown = true;
    facts.types = QStringList{QStringLiteral("Creature")};
    facts.isSource = true; // `Card.Self` reads the facts of the permanent carrying the line
    return facts;
}
} // namespace

// Walking Dream: the creature doesn't untap during your untap step while an opponent controls two or more creatures.
TEST(ReplUntapTurn, CheckSVarGateIsPlanned)
{
    const ReplacementSpec s = parseLine("Event$ Untap | ActiveZones$ Battlefield | ValidCard$ Card.Self | "
                                        "ValidStepTurnToController$ You | Layer$ CantHappen | CheckSVar$ X | "
                                        "SVarCompare$ GE2");
    EXPECT_EQ(s.kind, ReplacementSpec::UntapPrevention);
    EXPECT_TRUE(s.isApplied());
    EXPECT_TRUE(s.untapBlock().condition.conditional);
    EXPECT_TRUE(s.untapBlock().condition.hasSVarCheck);
    EXPECT_TRUE(s.untapBlock().condition.isSupported()) << s.untapBlock().condition.reasons.join(",").toStdString();
    EXPECT_EQ(s.untapBlock().condition.svarName, QStringLiteral("X"));
    EXPECT_EQ(s.untapBlock().condition.svarCompare.value, 2);
}

// A named `Condition$` is a gate too (Fall from Favor's monarch form uses a selector, but the gate form is shared).
TEST(ReplUntapTurn, NamedConditionGateIsPlanned)
{
    const ReplacementSpec s = parseLine("Event$ Untap | ActiveZones$ Battlefield | ValidCard$ Creature.Bear | "
                                        "ValidStepTurnToController$ You | Layer$ CantHappen | Condition$ Monarch");
    EXPECT_EQ(s.kind, ReplacementSpec::UntapPrevention);
    EXPECT_TRUE(s.untapBlock().condition.conditional);
    EXPECT_EQ(s.untapBlock().condition.named, QStringLiteral("Monarch"));
}

// A condition the shared reader can't measure keeps the line manual instead of holding wrongly.
TEST(ReplUntapTurn, UnreadableConditionStaysManual)
{
    const ReplacementSpec s = parseLine("Event$ Untap | ActiveZones$ Battlefield | ValidCard$ Creature.Bear | "
                                        "ValidStepTurnToController$ You | Layer$ CantHappen | Condition$ SolidTurn");
    EXPECT_EQ(s.kind, ReplacementSpec::Unsupported);
}

// Goblin Rock Sled: it doesn't untap during your untap step if it attacked during your last turn.
TEST(ReplUntapTurn, AttackedLastTurnSelfIsPlanned)
{
    const ReplacementSpec s =
        parseLine("Event$ Untap | ActiveZones$ Battlefield | ValidCard$ Card.Self+attackedLastTurn | "
                  "ValidStepTurnToController$ You | Layer$ CantHappen");
    EXPECT_EQ(s.kind, ReplacementSpec::UntapPrevention);
    CardFacts facts = creatureFacts();
    facts.attackedLastTurnKnown = true;
    facts.attackedLastTurn = true;
    EXPECT_EQ(s.untapBlock().validCard.matches(facts), Match::Yes);
    facts.attackedLastTurn = false;
    EXPECT_EQ(s.untapBlock().validCard.matches(facts), Match::No);
    facts.attackedLastTurnKnown = false;
    EXPECT_EQ(s.untapBlock().validCard.matches(facts), Match::Unknown);
}

// Tangle Kelp: the enchanted creature doesn't untap if it attacked during its controller's last turn.
TEST(ReplUntapTurn, AttachedByAttackedLastTurnIsPlanned)
{
    const ReplacementSpec s =
        parseLine("Event$ Untap | ActiveZones$ Battlefield | ValidCard$ Creature.AttachedBy+attackedLastTurn | "
                  "ValidStepTurnToController$ You | Layer$ CantHappen");
    EXPECT_EQ(s.kind, ReplacementSpec::UntapPrevention);
    EXPECT_TRUE(s.untapBlock().validCard.isSupported());
}

// An Effect's untap hold may carry the same gate; the server judges it from the Effect's side.
TEST(ReplUntapTurn, EffectUntapLineWithGateIsPlanned)
{
    const QMap<QString, QString> svars{
        {"DontUntap", "Event$ Untap | ValidCard$ Card.IsRemembered | ValidStepTurnToController$ You | "
                      "Layer$ CantHappen | CheckSVar$ X | SVarCompare$ GE1"},
        {"X", "Count$Valid Creature.YouCtrl"}};
    const EffectStaticSpec effect = EffectStaticSpec::parse(
        ScriptAbility::parse("DB$ Effect | ReplacementEffects$ DontUntap | RememberObjects$ Targeted"), svars);
    EXPECT_TRUE(effect.supported()) << effect.reasons.join(",").toStdString();
    EXPECT_TRUE(effect.replacements.contains(QStringLiteral("DontUntap")));
}

// The counter-removal body (`ReplaceWith$ RepRemoveCounter`) replaces the untap with a counter change: a different
// seam than the hold, so the line stays manual.
TEST(ReplUntapTurn, CounterRemovalBodyStaysManual)
{
    const ReplacementSpec s =
        parseLine("Event$ Untap | ActiveZones$ Battlefield | ValidCard$ Permanent.counters_GE1_WIND | "
                  "ValidStepTurnToController$ You | ReplaceWith$ RepRemoveCounter");
    EXPECT_EQ(s.kind, ReplacementSpec::Unsupported);
}

// Already-supported shapes keep working: a bare line blocks every untap, a step line only the untap step.
TEST(ReplUntapTurn, ExistingShapesUnchanged)
{
    EXPECT_EQ(parseLine("Event$ Untap | ActiveZones$ Battlefield | ValidCard$ Creature.Bear | Layer$ CantHappen").kind,
              ReplacementSpec::UntapPrevention);
    EXPECT_EQ(
        parseLine("Event$ Untap | ValidCard$ Card.Self | ValidStepTurnToController$ You | Layer$ CantHappen").kind,
        ReplacementSpec::SelfDoesntUntap);
    EXPECT_EQ(parseLine("Event$ Untap | ValidCard$ Creature.Bear | Layer$ CantHappen | IsPresent$ Creature.YouCtrl | "
                        "PresentCompare$ GE2")
                  .kind,
              ReplacementSpec::UntapPrevention);
}
