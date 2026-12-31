/** @file t8_254_spell_and_ability_property_selector_selector_p4_test.cpp
 *  @brief t8-254: spell and ability property selector (part 4): the lines the shared reader lets out of the manual
 *         dump -- `CastWithFlash` for equip activations (`Activated.Equip`), Hero spells (`Spell.Hero`), commander
 *         targets (`Spell.IsTargeting Valid Card.IsCommander`) and `CantBeBeamedUp`'s `Spell.KeywordSource`. Uses
 *         made-up scripts only.
 *  @ingroup Tests
 */

#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/cast_restriction.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/spell_ability_selector.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (every grouped movecard test links it).

namespace
{

/// The support reasons of one static line on an otherwise plain artifact.
QStringList reasonsOf(const QString &line)
{
    const auto script = rules::CardScript::parse(QStringLiteral("Name:Test Unit\nTypes:Artifact\n") + line);
    return rules::checkSupport(script.faces.first()).vetoReasons;
}

rules::CastRestrictionStatic restriction(const QString &line)
{
    return rules::CastRestrictionStatic::parse(rules::ScriptAbility::parse(line));
}

} // namespace

TEST(T8254SpellAndAbilityPropertySelectorSelectorP4Test, KeywordSourceBeamUpFilterIsVouchedFor)
{
    // Scotty, Miracle Worker: nothing in the engine beams a permanent up, so the exact word is accepted.
    const QStringList scotty = reasonsOf(QStringLiteral(
        "S:Mode$ CantBeBeamedUp | ValidCard$ Card.Self | ValidSA$ Spell.KeywordSource | Secondary$ True"));
    EXPECT_TRUE(scotty.isEmpty()) << scotty.join(',').toStdString();
    // Any other word after Spell. still has no reader here: it stays a reason.
    EXPECT_FALSE(
        reasonsOf(
            QStringLiteral("S:Mode$ CantBeBeamedUp | ValidCard$ Card.Self | ValidSA$ Spell.Bogus | Secondary$ True"))
            .isEmpty());
}

TEST(T8254SpellAndAbilityPropertySelectorSelectorP4Test, EquipActivationsAreReadForCastWithFlash)
{
    using rules::CastRestrictionStatic;
    // Leonin Shikari: "You may activate equip abilities any time you could cast an instant."
    const QString line = QStringLiteral("S:Mode$ CastWithFlash | ValidSA$ Activated.Equip | Caster$ You");
    const CastRestrictionStatic spec = restriction(QStringLiteral("Mode$ CastWithFlash | ValidSA$ Activated.Equip | "
                                                                  "Caster$ You"));
    EXPECT_TRUE(spec.isSupported()) << spec.reasons.join(',').toStdString();
    EXPECT_EQ(spec.sa, CastRestrictionStatic::SaKind::Equip);
    const QStringList reasons = reasonsOf(line);
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(',').toStdString();

    // The selector reads the equip kind against the activation.
    using rules::Match;
    using rules::SpellAbilityFacts;
    const auto equip = rules::SpellAbilitySelector::parse(QStringLiteral("Activated.Equip"));
    ASSERT_TRUE(equip.isSupported());
    SpellAbilityFacts facts;
    facts.isActivatedAbility = true;
    facts.isEquipAbility = true;
    EXPECT_EQ(equip.matches(facts), Match::Yes);
    facts.isEquipAbility = false;
    EXPECT_EQ(equip.matches(facts), Match::No);

    // For CantBeActivated the same word is not run yet: the reason stays rather than accepting a line the server
    // would not enforce.
    EXPECT_FALSE(reasonsOf(QStringLiteral("S:Mode$ CantBeActivated | ValidSA$ Activated.Equip")).isEmpty());
}

TEST(T8254SpellAndAbilityPropertySelectorSelectorP4Test, HeroSpellsAreRead)
{
    using rules::Match;
    using rules::SpellAbilityFacts;
    // Blur of Heroism: "You may cast Hero spells as though they had flash."
    const QStringList reasons =
        reasonsOf(QStringLiteral("S:Mode$ CastWithFlash | ValidCard$ Card | ValidSA$ Spell.Hero | Caster$ You"));
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(',').toStdString();
    const auto hero = rules::SpellAbilitySelector::parse(QStringLiteral("Spell.Hero"));
    ASSERT_TRUE(hero.isSupported());
    SpellAbilityFacts facts;
    facts.isSpell = true;
    facts.spell.typesKnown = true;
    facts.spell.types = {QStringLiteral("Creature"), QStringLiteral("Hero")};
    EXPECT_EQ(hero.matches(facts), Match::Yes);
    facts.spell.types = {QStringLiteral("Creature"), QStringLiteral("Soldier")};
    EXPECT_EQ(hero.matches(facts), Match::No);
}

TEST(T8254SpellAndAbilityPropertySelectorSelectorP4Test, CommanderTargetsAreRead)
{
    using rules::Match;
    using rules::SpellAbilityFacts;
    // Timely Ward: "You may cast this spell as though it had flash if it targets a commander."
    const QStringList reasons = reasonsOf(QStringLiteral(
        "S:Mode$ CastWithFlash | ValidCard$ Card.Self | ValidSA$ Spell.IsTargeting Valid Card.IsCommander | "
        "EffectZone$ All | Caster$ You"));
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(',').toStdString();
    const auto targeting =
        rules::SpellAbilitySelector::parse(QStringLiteral("Spell.IsTargeting Valid Card.IsCommander"));
    ASSERT_TRUE(targeting.isSupported());
    SpellAbilityFacts facts;
    facts.isSpell = true;
    rules::CardFacts commander;
    commander.commanderKnown = true;
    commander.isCommander = true;
    rules::CardFacts ordinary;
    ordinary.commanderKnown = true;
    ordinary.isCommander = false;
    // Before targets are chosen the fact is Unknown, never a guessed No.
    EXPECT_EQ(targeting.matches(facts), Match::Unknown);
    facts.targetsKnown = true;
    facts.targets = {ordinary};
    EXPECT_EQ(targeting.matches(facts), Match::No);
    facts.targets = {ordinary, commander};
    EXPECT_EQ(targeting.matches(facts), Match::Yes);
}
