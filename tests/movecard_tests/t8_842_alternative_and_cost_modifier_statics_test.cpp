/** @file t8_842_alternative_and_cost_modifier_statics_test.cpp
 *  @brief AlternativeCost and ReduceCost statics: support checks on made-up copies of the scripts, and the
 *         ReduceCost tally that counts only the targets matching a selector.
 *  @ingroup Tests
 */

#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/cost_modifier.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/effects/effect_static.h>
#include <libcockatrice/rules/script_support.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{
QString reasonsOf(const char *text)
{
    const rules::CardScript script = rules::CardScript::parse(QString::fromUtf8(text));
    const rules::FaceSupport support = rules::checkSupport(script.faces.first());
    QStringList all = support.vetoReasons;
    for (const auto &ab : support.abilities) {
        all += ab.reasons;
    }
    return all.join(QLatin1Char(','));
}
} // namespace

// Battlefield Thaumaturge: one less for each creature the spell targets.
TEST(T8842Statics, ReduceCostPerTargetedCreatureIsRead)
{
    EXPECT_EQ(reasonsOf("Name:A\nManaCost:1 U\nTypes:Creature Human Wizard\n"
                        "S:Mode$ ReduceCost | ValidCard$ Instant.YouCtrl,Sorcery.YouCtrl | Relative$ True | Type$ Spell | "
                        "Amount$ ReduceCost | EffectZone$ All | Description$ x\n"
                        "SVar:ReduceCost:TargetedObjectsDistinct$Valid Creature.inZoneBattlefield\n")
                  .toStdString(),
              "");
}

TEST(T8842Statics, TargetedSelectorTallyKeepsItsSelector)
{
    const rules::CardScript script = rules::CardScript::parse(
        QStringLiteral("Name:A\nManaCost:1 U\nTypes:Creature\n"
                       "S:Mode$ ReduceCost | ValidCard$ Instant.YouCtrl | Relative$ True | Type$ Spell | Amount$ R | "
                       "EffectZone$ All\nSVar:R:TargetedObjectsDistinct$Valid Creature.inZoneBattlefield\n"));
    const rules::ScriptAbility &line = script.faces.first().statics.first();
    const rules::CostModifier mod = rules::CostModifier::parse(line, script.faces.first().svars);
    EXPECT_TRUE(mod.reasons.isEmpty());
    EXPECT_EQ(mod.tally, rules::CostModifier::Tally::TargetedObjectsDistinct);
    EXPECT_TRUE(mod.tallyFiltered);
}

TEST(T8842Statics, UnreadableSelectorStaysRefused)
{
    EXPECT_NE(reasonsOf("Name:A\nManaCost:1 U\nTypes:Creature\n"
                        "S:Mode$ ReduceCost | ValidCard$ Instant.YouCtrl | Relative$ True | Type$ Spell | Amount$ R | "
                        "EffectZone$ All\nSVar:R:TargetedObjectsDistinct$Valid Creature.withFoo$Bar\n")
                  .toStdString(),
              "");
}

// Fist of Suns / Jodah / Leyline of Mutation: a battlefield permanent's cost for your spells.
TEST(T8842Statics, FiveColorCostForYourSpellsIsRead)
{
    EXPECT_EQ(reasonsOf("Name:A\nManaCost:1 U\nTypes:Artifact\n"
                        "S:Mode$ AlternativeCost | ValidSA$ Spell | ValidPlayer$ You | Cost$ W U B R G | "
                        "Description$ x\n")
                  .toStdString(),
              "");
}

// Dream Halls: a battlefield permanent's discard cost for any spell is read.
TEST(T8842Statics, DiscardCostForAnySpellIsRead)
{
    EXPECT_EQ(reasonsOf("Name:A\nManaCost:3 U U\nTypes:Enchantment\n"
                        "S:Mode$ AlternativeCost | ValidSA$ Spell | Cost$ Discard<1/Card.SharesColorWith/color sharing> | "
                        "Description$ x\n")
                  .toStdString(),
              "");
}

// Still refused: a Command-zone source (Vanguard), two discard picks (Foil), and activated-ability alternatives.
TEST(T8842Statics, UnrunnableFormsStayRefused)
{
    EXPECT_EQ(reasonsOf("Name:A\nTypes:Vanguard\n"
                        "S:Mode$ AlternativeCost | ValidSA$ Spell | ValidPlayer$ You | Cost$ W U B R G | "
                        "EffectZone$ Command\n")
                  .toStdString(),
              "static:AlternativeCost:other-spells");
    EXPECT_EQ(reasonsOf("Name:A\nManaCost:1 U\nTypes:Instant\n"
                        "S:Mode$ AlternativeCost | ValidSA$ Spell.Self | EffectZone$ All | "
                        "Cost$ Discard<1/Island> Discard<1/Card.Other>\n")
                  .toStdString(),
              "static:AlternativeCost:cost:several-picks");
    EXPECT_EQ(reasonsOf("Name:A\nTypes:Creature\n"
                        "S:Mode$ AlternativeCost | ValidSA$ Activated.Equip | ValidPlayer$ You | Cost$ 0\n")
                  .toStdString(),
              "static:AlternativeCost");
}
