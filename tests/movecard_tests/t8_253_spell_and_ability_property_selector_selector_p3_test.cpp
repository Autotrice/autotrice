/** @file t8_253_spell_and_ability_property_selector_selector_p3_test.cpp
 *  @brief t8-253: spell and ability property selector (part 3): the foretell special action (`Static.Foretelling`)
 *         read by the cost modifiers, and the Station payment kinds of `Mode$ TapPowerValue`. Uses made-up scripts
 *         only.
 *  @ingroup Tests
 */

#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/cost_modifier.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/spell_ability_selector.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{

QStringList reasons(const char *line)
{
    return rules::CostModifier::staticReasons(rules::ScriptAbility::parse(QString::fromLatin1(line)));
}

rules::CostModifier mod(const char *line)
{
    return rules::CostModifier::parse(rules::ScriptAbility::parse(QString::fromLatin1(line)));
}

/// The support reasons of one `Mode$ TapPowerValue` static on an otherwise plain creature.
QStringList tapPowerReasons(const char *validSa)
{
    const auto script = rules::CardScript::parse(
        QStringLiteral("Name:Test Unit\nTypes:Creature Pilot\nPT:1/1\n"
                       "S:Mode$ TapPowerValue | ValidSA$ %1 | ValidCard$ Card.Self | Value$ 2\n")
            .arg(QString::fromLatin1(validSa)));
    return rules::checkSupport(script.faces.first()).vetoReasons;
}

TEST(T8253SpellAndAbilityPropertySelectorSelectorP3Test, ForetellingIsTheForetellSpecialAction)
{
    using rules::Match;
    using rules::SpellAbilityFacts;
    using rules::SpellAbilitySelector;
    const SpellAbilitySelector foretelling = SpellAbilitySelector::parse(QStringLiteral("Static.Foretelling"));
    ASSERT_TRUE(foretelling.isSupported());
    EXPECT_TRUE(foretelling.namesSpecialAction());
    EXPECT_FALSE(foretelling.namesSpell());
    SpellAbilityFacts foretell;
    foretell.isSpecialAction = true;
    foretell.specialAction = SpellAbilityFacts::SpecialAction::Foretell;
    EXPECT_EQ(foretelling.matches(foretell), Match::Yes);
    // Turning a permanent face up is a different special action.
    SpellAbilityFacts turnUp;
    turnUp.isSpecialAction = true;
    turnUp.isTurnFaceUp = true;
    turnUp.turnUpKeyword = QStringLiteral("Morph");
    EXPECT_EQ(foretelling.matches(turnUp), Match::No);
    EXPECT_EQ(SpellAbilitySelector::parse(QStringLiteral("Static.MorphUp")).matches(foretell), Match::No);
    // A spell is no special action.
    SpellAbilityFacts spell;
    spell.isSpell = true;
    EXPECT_EQ(foretelling.matches(spell), Match::No);
}

TEST(T8253SpellAndAbilityPropertySelectorSelectorP3Test, AForetellCostStaticIsPricedButUnpricedActionsStayManual)
{
    using rules::CostModifier;
    const CostModifier charger = mod("Mode$ ReduceCost | ValidSpell$ Static.Foretelling | Activator$ You | Amount$ 1");
    EXPECT_TRUE(charger.isSupported()) << charger.reasons.join(',').toStdString();
    EXPECT_EQ(charger.applies, CostModifier::Applies::SpecialAction);
    EXPECT_TRUE(reasons("Mode$ ReduceCost | ValidSpell$ Static.Foretelling | Activator$ You | Amount$ 1").isEmpty());
    // Plotting is a special action the server does not price (no plot payment exists), so it stays a reason.
    EXPECT_TRUE(reasons("Mode$ ReduceCost | ValidSpell$ Static.Plotting | AffectedZone$ Hand | Activator$ You | "
                        "Amount$ 2")
                    .contains(QStringLiteral("validSpell:Static.Plotting")));
    // A face-down spell is priced as a flat {3} without cost changes, so the filter is not applied either.
    EXPECT_TRUE(reasons("Mode$ ReduceCost | ValidCard$ Creature | ValidSpell$ Spell.isCastFaceDown | Activator$ You | "
                        "Amount$ 1")
                    .contains(QStringLiteral("validSpell:Spell.isCastFaceDown")));
}

TEST(T8253SpellAndAbilityPropertySelectorSelectorP3Test, TapPowerValueReadsTheStationForms)
{
    const QStringList plain = tapPowerReasons("Activated.Station");
    EXPECT_TRUE(plain.isEmpty()) << plain.join(',').toStdString();
    const QStringList spacecraft = tapPowerReasons("Activated.Station+Spacecraft");
    EXPECT_TRUE(spacecraft.isEmpty()) << spacecraft.join(',').toStdString();
    const QStringList combined = tapPowerReasons("Activated.Station+Spacecraft,Activated.Crew+Vehicle");
    EXPECT_TRUE(combined.isEmpty()) << combined.join(',').toStdString();
    EXPECT_FALSE(tapPowerReasons("Activated.Station+Bogus").isEmpty());
}

TEST(T8253SpellAndAbilityPropertySelectorSelectorP3Test, AUnionOfSpellAndAbilityPricesOnlyItsSpellHalf)
{
    using rules::CostModifier;
    const CostModifier tithe =
        mod("Mode$ RaiseCost | ValidCard$ Card | Activator$ Opponent | ValidSpell$ Spell,Activated.!ManaAbility | "
            "Amount$ 1 | Condition$ PlayerTurn");
    // The ability half is never charged, so the static stays manual; the spell half is still priced.
    EXPECT_FALSE(tithe.isSupported());
    EXPECT_EQ(tithe.reasons, QStringList{QStringLiteral("validSpell:Spell,Activated.!ManaAbility")});
    EXPECT_TRUE(tithe.pricesSpells());
    EXPECT_EQ(tithe.applies, CostModifier::Applies::Any);
    // Anything else unread stops the spell half too.
    const CostModifier unread =
        mod("Mode$ RaiseCost | ValidCard$ Card | Activator$ Opponent | ValidSpell$ Spell,Activated.!ManaAbility | "
            "Amount$ Nonsense");
    EXPECT_FALSE(unread.pricesSpells());
}

} // namespace
