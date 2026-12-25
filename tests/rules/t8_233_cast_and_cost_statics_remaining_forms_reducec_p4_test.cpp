/** @file t8_233_cast_and_cost_statics_remaining_forms_reducec_p4_test.cpp
 *  @brief Cast and cost statics, remaining forms (part 4): RaiseCost caster words, target counts, player ValidTarget.
 *  @ingroup Tests
 */

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/cost_modifier.h>
#include <libcockatrice/rules/effect_registry.h>

using namespace rules;

namespace
{
QStringList coverageReasons(const char *line, const QMap<QString, QString> &svars = {})
{
    CardFace face;
    face.svars = svars;
    return checkStaticLine(face, ScriptAbility::parse(QString::fromLatin1(line)));
}
CostModifier mod(const char *line, const QMap<QString, QString> &svars = {})
{
    return CostModifier::parse(ScriptAbility::parse(QString::fromLatin1(line)), svars);
}
} // namespace

TEST(CostRaiseP4, RememberedCaster)
{
    const char *line = "Mode$ RaiseCost | ValidCard$ Card | Activator$ Player.IsRemembered | Type$ Spell | Amount$ 2";
    EXPECT_TRUE(coverageReasons(line).isEmpty()) << coverageReasons(line).join(",").toStdString();
}

TEST(CostRaiseP4, EnchantedCaster)
{
    const char *line = "Mode$ RaiseCost | EffectZone$ Battlefield | ValidCard$ Card.NamedCard | Type$ Spell | "
                       "Activator$ Player.EnchantedBy | Amount$ 2";
    EXPECT_TRUE(coverageReasons(line).isEmpty()) << coverageReasons(line).join(",").toStdString();
}

TEST(CostRaiseP4, TargetCountDistinct)
{
    const char *line = "Mode$ RaiseCost | Activator$ Opponent | Type$ Spell | Amount$ X | Relative$ True";
    const QMap<QString, QString> sv{{"X", "TargetedObjectsDistinct$Amount"}};
    EXPECT_TRUE(coverageReasons(line, sv).isEmpty()) << coverageReasons(line, sv).join(",").toStdString();
}

TEST(CostRaiseP4, TargetsBeyondTheFirst)
{
    const char *line = "Mode$ RaiseCost | ValidCard$ Card.Self | Type$ Spell | Amount$ IncreaseCost | Relative$ True | "
                       "EffectZone$ All";
    const QMap<QString, QString> sv{{"IncreaseCost", "TargetedObjects$Amount/Minus.1"}};
    EXPECT_TRUE(coverageReasons(line, sv).isEmpty()) << coverageReasons(line, sv).join(",").toStdString();
}

TEST(CostRaiseP4, TargetsYouOrYourPermanents)
{
    const char *line = "Mode$ RaiseCost | ValidTarget$ You,Card.YouCtrl+inZoneBattlefield | Activator$ Opponent | "
                       "Type$ Spell | Amount$ 2";
    EXPECT_TRUE(coverageReasons(line).isEmpty()) << coverageReasons(line).join(",").toStdString();
}

TEST(CostRaiseP4, ParsedFields)
{
    EXPECT_EQ(mod("Mode$ RaiseCost | Activator$ Player.EnchantedBy | Type$ Spell | Amount$ 2").activator,
              CostModifier::Activator::EnchantedBy);
    const CostModifier beyond = mod("Mode$ RaiseCost | ValidCard$ Card.Self | Type$ Spell | Amount$ IncreaseCost | "
                                    "Relative$ True",
                                    {{"IncreaseCost", "TargetedObjects$Amount/Minus.1"}});
    ASSERT_TRUE(beyond.isSupported());
    EXPECT_EQ(beyond.tally, CostModifier::Tally::TargetedObjects);
    EXPECT_EQ(beyond.tallyOffset, -1);
    const CostModifier distinct =
        mod("Mode$ RaiseCost | Type$ Spell | Amount$ X | Relative$ True", {{"X", "TargetedObjectsDistinct$Amount"}});
    EXPECT_EQ(distinct.tally, CostModifier::Tally::TargetedObjectsDistinct);
    EXPECT_TRUE(mod("Mode$ RaiseCost | ValidTarget$ You,Card.YouCtrl | Type$ Spell | Amount$ 2").validTargetController);
}

// Without Relative$ the count would be read from the wrong side: stays manual.
TEST(CostRaiseP4, TargetCountNeedsRelative)
{
    EXPECT_FALSE(
        mod("Mode$ RaiseCost | Type$ Spell | Amount$ X", {{"X", "TargetedObjectsDistinct$Amount"}}).isSupported());
}

// Officious Interrogation: {W}{U} more for each target beyond the first, not generic mana.
TEST(CostRaiseP4, CostManaScalesWithAmount)
{
    const CostModifier m = mod("Mode$ RaiseCost | ValidCard$ Card.Self | Type$ Spell | Cost$ W U | "
                               "Amount$ IncreaseCost | Relative$ True | EffectZone$ All",
                               {{"IncreaseCost", "TargetedObjects$Amount/Minus.1"}});
    ASSERT_TRUE(m.isSupported());
    EXPECT_TRUE(m.scaleAddMana);
    CostModifier two = m;
    two.amount = 2; // the server fills in the target tally
    const Cost base = Cost::parse(QStringLiteral("2 B"));
    const Cost priced = applyCostModifiers(base, {two});
    EXPECT_EQ(priced.mana.manaValue(), base.mana.manaValue() + 4);
    EXPECT_EQ(applyCostModifiers(base, {m}).mana.manaValue(), base.mana.manaValue()); // amount 0: unchanged
    CostModifier flat = mod("Mode$ RaiseCost | Type$ Spell | Cost$ W U");
    EXPECT_FALSE(flat.scaleAddMana);
}
