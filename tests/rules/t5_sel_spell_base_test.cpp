// T5A-SEL-SPELL-BASE: the `Spell` base and the stack ability bases in `ValidTgts$`, and the stack-object
// answers they read. A `ValidTgts$` names what a link may target, and a link's target may be a spell or an
// ability on the stack (a counterspell, a copy effect, a ChangeZone from the stack), so TargetSpec reads
// those bases. Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/target_spec.h>
#include <libcockatrice/rules/valid_selector.h>

using namespace rules;

namespace
{
CardFacts cardFacts(const QStringList &types)
{
    CardFacts facts;
    facts.typesKnown = true;
    facts.types = types;
    return facts;
}

QString reasonsOf(const TargetSpec &spec)
{
    return spec.unsupported.join(QStringLiteral(","));
}
} // namespace

TEST(T5SelSpellBase, SpellBaseIsReadForValidTgts)
{
    const TargetSpec spec = TargetSpec::parse(QStringLiteral("Spell"));
    EXPECT_TRUE(spec.isSupported()) << reasonsOf(spec).toStdString();
    EXPECT_TRUE(spec.hasCards);
    EXPECT_EQ(spec.cardTerms, QStringList{QStringLiteral("Spell")});
}

TEST(T5SelSpellBase, SpellBaseMatchesACardSpellOnTheStack)
{
    const TargetSpec spec = TargetSpec::parse(QStringLiteral("Spell"));
    CardFacts spell = cardFacts({QStringLiteral("Instant")});
    spell.onStackZone = true;
    EXPECT_EQ(spec.cards.matches(spell), Match::Yes);
    // A permanent on the battlefield is not a spell.
    EXPECT_EQ(spec.cards.matches(cardFacts({QStringLiteral("Creature")})), Match::No);
    // An ability token on the stack is not a spell either.
    spell.abilityOnStack = true;
    EXPECT_EQ(spec.cards.matches(spell), Match::No);
}

TEST(T5SelSpellBase, SpellWithCardPropsIsRead)
{
    for (const char *form : {"Spell.Sorcery", "Spell.Sorcery+YouCtrl", "Spell.Creature+YouCtrl",
                             "Spell.Instant+YouCtrl", "Spell.nonCreature", "Spell.Legendary"}) {
        const TargetSpec spec = TargetSpec::parse(QString::fromLatin1(form));
        EXPECT_TRUE(spec.isSupported()) << form << ": " << reasonsOf(spec).toStdString();
    }
}

TEST(T5SelSpellBase, StackAbilityBasesAreRead)
{
    for (const char *form : {"Activated", "Activated.OppCtrl", "Ability", "Triggered"}) {
        const TargetSpec spec = TargetSpec::parse(QString::fromLatin1(form));
        EXPECT_TRUE(spec.isSupported()) << form << ": " << reasonsOf(spec).toStdString();
    }
}

TEST(T5SelSpellBase, ActivatedBaseMatchesOnlyAnActivatedAbilityToken)
{
    const TargetSpec spec = TargetSpec::parse(QStringLiteral("Activated"));
    CardFacts token;
    token.onStackZone = true;
    token.abilityOnStack = true;
    token.activatedAbilityOnStack = true;
    EXPECT_EQ(spec.cards.matches(token), Match::Yes);
    // A triggered ability token is not activated.
    token.activatedAbilityOnStack = false;
    EXPECT_EQ(spec.cards.matches(token), Match::No);
    // A spell is not an ability.
    token.abilityOnStack = false;
    EXPECT_EQ(spec.cards.matches(token), Match::No);
}

TEST(T5SelSpellBase, TypeBasesAreUnchanged)
{
    for (const char *form : {"Creature", "Instant", "Sorcery", "Equipment", "Land", "Permanent.Artificer+YouCtrl"}) {
        const TargetSpec spec = TargetSpec::parse(QString::fromLatin1(form));
        EXPECT_TRUE(spec.isSupported()) << form << ": " << reasonsOf(spec).toStdString();
    }
}

TEST(T5SelSpellBase, SpellBaseStaysRefusedOutsideAStackAwareCall)
{
    // #2170 reads the `Spell` base for every caller: away from the stack it is an instant or sorcery card, so a caller
    // that judges a card which may still be in hand no longer refuses it.
    EXPECT_TRUE(ValidSelector::parse(QStringLiteral("Spell.Blue")).isSupported());
    EXPECT_TRUE(ValidSelector::parse(QStringLiteral("Spell.Blue"), true, false, false, false, true).isSupported());
}
