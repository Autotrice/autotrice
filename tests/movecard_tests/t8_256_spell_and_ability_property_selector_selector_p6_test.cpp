/** @file t8_256_spell_and_ability_property_selector_selector_p6_test.cpp
 *  @brief t8-256: spell and ability property selector (part 6): the last forms the shared reader takes
 *         (`Static.isTurnFaceUp`, `Activated.!Loyalty`), the alternative costs that name the spell they are for
 *         (Rooftop Storm, Runeforge Champion) and the compound activation filter. Uses made-up lines only.
 *  @ingroup Tests
 */

#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/alt_cast_spec.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/cast_restriction.h>
#include <libcockatrice/rules/cost_modifier.h>
#include <libcockatrice/rules/spell_ability_selector.h>
#include <libcockatrice/rules/valid_selector.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (every grouped movecard test links it).

namespace
{

rules::ScriptAbility line(const char *text)
{
    return rules::ScriptAbility::parse(QString::fromLatin1(text));
}

rules::CardFacts card(const QStringList &types)
{
    rules::CardFacts facts;
    facts.typesKnown = true;
    facts.types = types;
    return facts;
}

} // namespace

TEST(T8256SpellAndAbilityPropertySelectorSelectorP6ReaderTest, TurnFaceUpIsTheSpecialAction)
{
    using rules::Match;
    using rules::SpellAbilityFacts;
    using rules::SpellAbilitySelector;
    const SpellAbilitySelector selector = SpellAbilitySelector::parse(QStringLiteral("Static.isTurnFaceUp"));
    ASSERT_TRUE(selector.isSupported()) << selector.unsupported.join(',').toStdString();
    ASSERT_TRUE(selector.namesSpecialAction());
    SpellAbilityFacts facts;
    // Outside a special action it is not the turn-up payment.
    EXPECT_EQ(selector.matches(facts), Match::No);
    facts.isSpecialAction = true;
    facts.isTurnFaceUp = true;
    EXPECT_EQ(selector.matches(facts), Match::Yes);
    facts.isTurnFaceUp = false;
    EXPECT_EQ(selector.matches(facts), Match::No);
}

TEST(T8256SpellAndAbilityPropertySelectorSelectorP6ReaderTest, GrantedReduceCostForTurningFaceUpIsPriced)
{
    using rules::CostModifier;
    // A granted static (AddStaticAbility$) that reduces the cost of turning a permanent face up.
    const CostModifier parsed =
        CostModifier::parse(line("Mode$ ReduceCost | ValidSpell$ Static.isTurnFaceUp | Activator$ You | Amount$ 1"));
    EXPECT_TRUE(parsed.isSupported()) << parsed.reasons.join(',').toStdString();
    EXPECT_EQ(parsed.applies, CostModifier::Applies::SpecialAction);
    rules::SpellAbilityFacts facts;
    facts.isSpecialAction = true;
    facts.isTurnFaceUp = true;
    EXPECT_EQ(parsed.validSpellSelector.matches(facts), rules::Match::Yes);
    facts.isTurnFaceUp = false;
    EXPECT_EQ(parsed.validSpellSelector.matches(facts), rules::Match::No);
}

TEST(T8256SpellAndAbilityPropertySelectorSelectorP6ReaderTest, AlternativeCostNamesTheSpellItIsFor)
{
    using rules::AlternativeCostStatic;
    struct Case
    {
        const char *line;
        const char *card;
        QStringList matching;
        QStringList notMatching;
    };
    const Case cases[] = {
        // Rooftop Storm: "you may pay {0} rather than pay the mana cost for Zombie creature spells".
        {"Mode$ AlternativeCost | ValidSA$ Spell | ValidCard$ Creature.Zombie | Cost$ 0 | EffectZone$ All",
         "Creature.Zombie",
         {"Creature", "Zombie"},
         {"Creature", "Elf"}},
        // Runeforge Champion: "you may pay {1} rather than pay the mana cost for Rune spells".
        {"Mode$ AlternativeCost | ValidSA$ Spell | ValidCard$ Card.Rune | Cost$ 1 | EffectZone$ All",
         "Card.Rune",
         {"Artifact", "Rune"},
         {"Artifact", "Equipment"}},
        // A `Spell.<prop>` form is a spell selector too (Spell.Samurai names a creature subtype).
        {"Mode$ AlternativeCost | ValidSA$ Spell.Samurai | Cost$ 2 | EffectZone$ All",
         "Spell.Samurai",
         {"Creature", "Samurai"},
         {"Creature", "Ninja"}},
    };
    for (const Case &one : cases) {
        const AlternativeCostStatic parsed = AlternativeCostStatic::parse(line(one.line), {});
        ASSERT_TRUE(parsed.valid) << one.line;
        EXPECT_TRUE(parsed.isSupported()) << one.line << ": " << parsed.reasons.join(',').toStdString();
        if (QString::fromLatin1(one.card).startsWith(QLatin1String("Spell."))) {
            ASSERT_FALSE(parsed.saSelector.source.isEmpty()) << one.line;
            rules::SpellAbilityFacts facts;
            facts.isSpell = true;
            facts.spell = card(one.matching);
            EXPECT_EQ(parsed.saSelector.matches(facts), rules::Match::Yes) << one.line;
            facts.spell = card(one.notMatching);
            EXPECT_EQ(parsed.saSelector.matches(facts), rules::Match::No) << one.line;
        } else {
            ASSERT_FALSE(parsed.validCardSelector.source.isEmpty()) << one.line;
            EXPECT_EQ(parsed.validCardSelector.matches(card(one.matching)), rules::Match::Yes) << one.line;
            EXPECT_EQ(parsed.validCardSelector.matches(card(one.notMatching)), rules::Match::No) << one.line;
        }
    }
}

TEST(T8256SpellAndAbilityPropertySelectorSelectorP6ReaderTest, PlainAlternativeCostHasNoSpellFilter)
{
    using rules::AlternativeCostStatic;
    const AlternativeCostStatic parsed = AlternativeCostStatic::parse(
        line("Mode$ AlternativeCost | ValidSA$ Spell.Self | Cost$ 0 | EffectZone$ All"), {});
    ASSERT_TRUE(parsed.valid);
    EXPECT_TRUE(parsed.isSupported()) << parsed.reasons.join(',').toStdString();
    EXPECT_TRUE(parsed.validCardSelector.source.isEmpty());
    EXPECT_TRUE(parsed.saSelector.source.isEmpty());
}

TEST(T8256SpellAndAbilityPropertySelectorSelectorP6ReaderTest, CompoundActivatedFilterIsRead)
{
    using rules::CastRestrictionStatic;
    using rules::Match;
    using rules::SpellAbilityFacts;
    const CastRestrictionStatic parsed =
        CastRestrictionStatic::parse(line("Mode$ CantBeActivated | ValidSA$ Activated.!ManaAbility+!Loyalty"));
    EXPECT_TRUE(parsed.isSupported()) << parsed.reasons.join(',').toStdString();
    EXPECT_EQ(parsed.kind, CastRestrictionStatic::CantBeActivated);
    ASSERT_FALSE(parsed.saSelector.source.isEmpty());
    SpellAbilityFacts facts;
    facts.isActivatedAbility = true;
    EXPECT_EQ(parsed.saSelector.matches(facts), Match::Yes); // neither a mana nor a loyalty ability
    facts.isManaAbility = true;
    EXPECT_EQ(parsed.saSelector.matches(facts), Match::No);
    facts.isManaAbility = false;
    facts.isLoyaltyAbility = true;
    EXPECT_EQ(parsed.saSelector.matches(facts), Match::No);
}

TEST(T8256SpellAndAbilityPropertySelectorSelectorP6ReaderTest, ActivationKindsTheCheckCannotReadStayManual)
{
    using rules::CastRestrictionStatic;
    // Cycling is read and enforced since #3469 (cycling_test refuses it under a Stabilizer line).
    const CastRestrictionStatic cycling =
        CastRestrictionStatic::parse(line("Mode$ CantBeActivated | ValidSA$ Activated.Cycling"));
    EXPECT_TRUE(cycling.isSupported()) << cycling.reasons.join(',').toStdString();
    rules::SpellAbilityFacts facts;
    facts.isActivatedAbility = true;
    EXPECT_EQ(cycling.saSelector.matches(facts), rules::Match::No);
    facts.isCyclingAbility = true;
    EXPECT_EQ(cycling.saSelector.matches(facts), rules::Match::Yes);
    // A kind the activation check has no fact for would claim a restriction nothing enforces: it stays a reason.
    for (const char *text : {"Mode$ CantBeActivated | ValidSA$ Activated.Equip",
                             "Mode$ CantBeActivated | ValidSA$ Activated.nonLand,Activated.ManaAbilityCantPaidFor"}) {
        const CastRestrictionStatic parsed = CastRestrictionStatic::parse(line(text));
        EXPECT_FALSE(parsed.isSupported()) << text;
        EXPECT_TRUE(parsed.saSelector.source.isEmpty()) << text;
    }
}
