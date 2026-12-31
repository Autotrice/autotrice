/** @file t8_255_spell_and_ability_property_selector_selector_p5_test.cpp
 *  @brief t8-255: spell and ability property selector (part 5): the `Spell.Kicked` and `Spell.MayPlaySource` spell
 *         properties the cost modifiers price (Vine Gecko, Urianger Augurelt). Uses made-up lines only.
 *  @ingroup Tests
 */

#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/cost_modifier.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/spell_ability_selector.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (every grouped movecard test links it).

namespace
{

// The real card lines, without their Description$.
const char *kGeckoLine = "Mode$ ReduceCost | OnlyFirstSpell$ True | Type$ Spell | ValidSpell$ Spell.Kicked | "
                         "Activator$ You | Amount$ 1";
const char *kUriangerLine = "Mode$ ReduceCost | ValidCard$ Card | ValidSpell$ Spell.MayPlaySource | Activator$ You | "
                            "Amount$ 2 | Secondary$ True";

rules::CostModifier mod(const char *line)
{
    return rules::CostModifier::parse(rules::ScriptAbility::parse(QString::fromLatin1(line)));
}

} // namespace

TEST(T8255SpellAndAbilityPropertySelectorSelectorP5ReaderTest, KickedIsTheCastFlag)
{
    using rules::Match;
    using rules::SpellAbilityFacts;
    using rules::SpellAbilitySelector;
    const SpellAbilitySelector kicked = SpellAbilitySelector::parse(QStringLiteral("Spell.Kicked"));
    ASSERT_TRUE(kicked.isSupported()) << kicked.unsupported.join(',').toStdString();
    ASSERT_TRUE(kicked.namesSpell());
    SpellAbilityFacts facts;
    facts.isSpell = true;
    // Before the kicker choice is known the answer is Unknown, never a guessed No.
    EXPECT_EQ(kicked.matches(facts), Match::Unknown);
    facts.spell.kickedKnown = true;
    facts.spell.kicked = true;
    EXPECT_EQ(kicked.matches(facts), Match::Yes);
    facts.spell.kicked = false;
    EXPECT_EQ(kicked.matches(facts), Match::No);
}

TEST(T8255SpellAndAbilityPropertySelectorSelectorP5ReaderTest, MayPlaySourceIsTheCastThroughAPermission)
{
    using rules::Match;
    using rules::SpellAbilityFacts;
    using rules::SpellAbilitySelector;
    const SpellAbilitySelector source = SpellAbilitySelector::parse(QStringLiteral("Spell.MayPlaySource"));
    ASSERT_TRUE(source.isSupported()) << source.unsupported.join(',').toStdString();
    SpellAbilityFacts facts;
    facts.isSpell = true;
    EXPECT_EQ(source.matches(facts), Match::Unknown); // the cast facts are not known
    facts.castModesKnown = true;
    EXPECT_EQ(source.matches(facts), Match::No); // an ordinary cast
    facts.castModes.insert(QStringLiteral("MayPlaySource"));
    EXPECT_EQ(source.matches(facts), Match::Yes);
    facts.castModesKnown = false;
    facts.castModes.clear();
    EXPECT_EQ(source.matches(facts), Match::Unknown); // a mode the server did not read is never a guessed No
}

TEST(T8255SpellAndAbilityPropertySelectorSelectorP5ReaderTest, BothCardLinesArePricedSpellFilters)
{
    using rules::CostModifier;
    using rules::Match;
    for (const char *line : {kGeckoLine, kUriangerLine}) {
        const CostModifier parsed = mod(line);
        EXPECT_TRUE(parsed.isSupported()) << line << ": " << parsed.reasons.join(',').toStdString();
        EXPECT_EQ(parsed.applies, CostModifier::Applies::Spell) << line;
        EXPECT_TRUE(parsed.validSpellSelector.isSupported()) << line;
    }
    // The filters are judged against the spell being priced, with the kick and permission facts.
    rules::SpellAbilityFacts kicked;
    kicked.isSpell = true;
    kicked.spell.kickedKnown = true;
    kicked.spell.kicked = true;
    EXPECT_EQ(mod(kGeckoLine).validSpellSelector.matches(kicked), Match::Yes);
    kicked.spell.kicked = false;
    EXPECT_EQ(mod(kGeckoLine).validSpellSelector.matches(kicked), Match::No);

    rules::SpellAbilityFacts source;
    source.isSpell = true;
    source.castModesKnown = true;
    EXPECT_EQ(mod(kUriangerLine).validSpellSelector.matches(source), Match::No);
    source.castModes.insert(QStringLiteral("MayPlaySource"));
    EXPECT_EQ(mod(kUriangerLine).validSpellSelector.matches(source), Match::Yes);
}
