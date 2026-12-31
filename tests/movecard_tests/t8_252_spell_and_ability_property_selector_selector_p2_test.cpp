/** @file t8_252_spell_and_ability_property_selector_selector_p2_test.cpp
 *  @brief t8-252: spell and ability property selector (part 2): the cast modes a cost can run
 *         (`Spell.Flashback`, `Spell.Bargain`, `Spell.Buyback`) and the special action `Static.MorphUp`, read by the
 *         cost modifiers. Uses made-up scripts only.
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

QStringList reasons(const char *line)
{
    return rules::CostModifier::staticReasons(rules::ScriptAbility::parse(QString::fromLatin1(line)));
}

rules::CostModifier mod(const char *line)
{
    return rules::CostModifier::parse(rules::ScriptAbility::parse(QString::fromLatin1(line)));
}

TEST(T8252SpellAndAbilityPropertySelectorSelectorP2Test, CastModesAreReadAgainstTheCast)
{
    using rules::Match;
    using rules::SpellAbilityFacts;
    using rules::SpellAbilitySelector;
    for (const char *mode : {"Spell.Flashback", "Spell.Bargain", "Spell.Buyback"}) {
        EXPECT_TRUE(SpellAbilitySelector::parse(QString::fromLatin1(mode)).isSupported()) << mode;
    }
    const SpellAbilitySelector flashback = SpellAbilitySelector::parse(QStringLiteral("Spell.Flashback"));
    SpellAbilityFacts cast;
    cast.isSpell = true;
    cast.castModesKnown = true;
    EXPECT_EQ(flashback.matches(cast), Match::No);
    cast.castModes.insert(QStringLiteral("Flashback"));
    EXPECT_EQ(flashback.matches(cast), Match::Yes);
    // A cast mode that may or may not be running is Unknown, never a guessed No.
    SpellAbilityFacts unclear = cast;
    unclear.castModes.clear();
    unclear.castModesUnclear.insert(QStringLiteral("Flashback"));
    EXPECT_EQ(flashback.matches(unclear), Match::Unknown);
    // Nothing read about the cast: Unknown too.
    SpellAbilityFacts unread;
    unread.isSpell = true;
    EXPECT_EQ(flashback.matches(unread), Match::Unknown);
    // A mode beside an ordinary property is a conjunction.
    const SpellAbilitySelector both = SpellAbilitySelector::parse(QStringLiteral("Spell.Flashback+Instant"));
    ASSERT_TRUE(both.isSupported());
    rules::CardFacts instant;
    instant.typesKnown = true;
    instant.types = {QStringLiteral("Instant")};
    cast.spell = instant;
    EXPECT_EQ(both.matches(cast), Match::Yes);
    // Negation.
    const SpellAbilitySelector notFlashback = SpellAbilitySelector::parse(QStringLiteral("Spell.!Flashback"));
    EXPECT_TRUE(notFlashback.isSupported());
    EXPECT_EQ(notFlashback.matches(cast), Match::No);
}

TEST(T8252SpellAndAbilityPropertySelectorSelectorP2Test, MorphUpIsReadAsASpecialAction)
{
    using rules::Match;
    using rules::SpellAbilityFacts;
    using rules::SpellAbilitySelector;
    const SpellAbilitySelector morphUp = SpellAbilitySelector::parse(QStringLiteral("Static.MorphUp"));
    ASSERT_TRUE(morphUp.isSupported());
    EXPECT_TRUE(morphUp.namesSpecialAction());
    EXPECT_FALSE(morphUp.namesSpell());
    SpellAbilityFacts turnUp;
    turnUp.isSpecialAction = true;
    turnUp.isTurnFaceUp = true;
    turnUp.turnUpKeyword = QStringLiteral("Morph");
    EXPECT_EQ(morphUp.matches(turnUp), Match::Yes);
    turnUp.turnUpKeyword = QStringLiteral("Disguise");
    EXPECT_EQ(morphUp.matches(turnUp), Match::No);
    turnUp.turnUpKeyword.clear();
    EXPECT_EQ(morphUp.matches(turnUp), Match::Unknown);
    SpellAbilityFacts spell;
    spell.isSpell = true;
    EXPECT_EQ(morphUp.matches(spell), Match::No);
}

TEST(T8252SpellAndAbilityPropertySelectorSelectorP2Test, CostModifierReadsTheFourForms)
{
    using rules::CostModifier;
    struct Case
    {
        const char *line;
        CostModifier::Applies applies;
    };
    const Case cases[] = {
        {"Mode$ RaiseCost | ValidCard$ Card | ValidSpell$ Spell.Flashback | Activator$ Opponent | Amount$ 2",
         CostModifier::Applies::Spell},
        {"Mode$ RaiseCost | ValidCard$ Creature.faceDown | ValidSpell$ Static.MorphUp | Amount$ 2",
         CostModifier::Applies::SpecialAction},
        {"Mode$ ReduceCost | ValidSpell$ Spell.Bargain | Type$ Spell | ValidCard$ Card.Self | Amount$ 2",
         CostModifier::Applies::Spell},
        {"Mode$ ReduceCost | ValidCard$ Card | ValidSpell$ Spell.Buyback | Activator$ Player | Amount$ 2",
         CostModifier::Applies::Spell},
    };
    for (const Case &one : cases) {
        const CostModifier parsed = mod(one.line);
        EXPECT_TRUE(parsed.isSupported()) << one.line << ": " << parsed.reasons.join(',').toStdString();
        EXPECT_EQ(parsed.applies, one.applies) << one.line;
    }
}

TEST(T8252SpellAndAbilityPropertySelectorSelectorP2Test, FormsTheServerCannotRunStillKeepTheirReason)
{
    // Cast modes this server never offers: a permission or a price naming one would never apply, so it stays manual.
    for (const char *mode : {"Spell.Teamwork"}) {
        const QString word = QString::fromLatin1(mode);
        EXPECT_FALSE(rules::SpellAbilitySelector::parse(word).isSupported()) << mode;
        const QByteArray line =
            (QStringLiteral("Mode$ ReduceCost | ValidCard$ Card | Activator$ You | Amount$ 1 | ValidSpell$ ") + word)
                .toLatin1();
        EXPECT_TRUE(reasons(line.constData()).contains(QStringLiteral("validSpell:") + word)) << mode;
        EXPECT_FALSE(mod(line.constData()).isSupported()) << mode;
    }
    // Blitz is offered since #2978, so its word is read. A price naming it is not applied yet (#2983;
    // CostChangeTest.ADashOrBlitzDiscountDoesNotApplyToAnOrdinaryCast covers it). Dash is offered and read the same
    // way.
    EXPECT_TRUE(rules::SpellAbilitySelector::parse(QStringLiteral("Spell.Blitz")).isSupported());
    EXPECT_TRUE(rules::SpellAbilitySelector::parse(QStringLiteral("Spell.Dash")).isSupported());
    // A union of a spell and an ability filter is priced for a spell only; its ability half is paid by hand, so the
    // static stays manual (#2598).
    const rules::CostModifier unionMod =
        mod("Mode$ RaiseCost | ValidCard$ Card | Activator$ Opponent | ValidSpell$ Spell,Activated.!ManaAbility | "
            "Amount$ 1");
    EXPECT_FALSE(unionMod.isSupported());
    EXPECT_EQ(unionMod.reasons, QStringList{QStringLiteral("validSpell:Spell,Activated.!ManaAbility")});
    EXPECT_TRUE(unionMod.pricesSpells());
    EXPECT_EQ(unionMod.applies, rules::CostModifier::Applies::Any);
}

} // namespace
