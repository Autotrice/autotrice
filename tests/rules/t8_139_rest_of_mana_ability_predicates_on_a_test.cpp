// t8-139: the mana-ability predicates a selector can name on a card or a targeted permanent:
// hasManaAbility / !hasManaAbility, canProduceManaColor <colour>, canProduceSameManaTypeWith and
// hasAbility Activated[.hasTapCost]. One test per reason this slice is measured on, plus the answers the reader
// gives from CardFacts. Scripts are made-up cards in Forge's syntax; no card name is branched on.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/target_spec.h>
#include <libcockatrice/rules/valid_selector.h>

using namespace rules;

namespace
{

bool supported(const char *ability, const char *extra = "")
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:SP$ ") + QString::fromLatin1(ability) +
                         QLatin1Char('\n') + QString::fromLatin1(extra);
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    return s.abilities.size() == 1 && s.abilities[0].supported;
}

CardFacts cardWith(const QStringList &types)
{
    CardFacts facts;
    facts.typesKnown = true;
    facts.types = types;
    return facts;
}

} // namespace

// `ValidTgts$ Land.Snow,Land.canProduceManaColor Colorless` (Break the Ice).
TEST(T8_139ManaAbilityPredicates, CanProduceManaColorIsRead)
{
    const ValidSelector sel = ValidSelector::parse(QStringLiteral("Land.canProduceManaColor Colorless"));
    EXPECT_TRUE(sel.isSupported()) << sel.unsupported.join(",").toStdString();
    const TargetSpec spec = TargetSpec::parse(QStringLiteral("Land.Snow,Land.canProduceManaColor Colorless"));
    EXPECT_TRUE(spec.unsupported.isEmpty()) << spec.unsupported.join(",").toStdString();
    EXPECT_TRUE(spec.hasCards);
    EXPECT_TRUE(supported("Destroy | ValidTgts$ Land.Snow,Land.canProduceManaColor Colorless"));
}

// `ValidTgts$ Creature.hasAbility Activated.hasTapCost` (Magewright's Stone).
TEST(T8_139ManaAbilityPredicates, HasAbilityActivatedTapCostIsRead)
{
    const ValidSelector sel = ValidSelector::parse(QStringLiteral("Creature.hasAbility Activated.hasTapCost"));
    EXPECT_TRUE(sel.isSupported()) << sel.unsupported.join(",").toStdString();
    const TargetSpec spec = TargetSpec::parse(QStringLiteral("Creature.hasAbility Activated.hasTapCost"));
    EXPECT_TRUE(spec.unsupported.isEmpty()) << spec.unsupported.join(",").toStdString();
    EXPECT_TRUE(supported("Untap | Cost$ 1 T | ValidTgts$ Creature.hasAbility Activated.hasTapCost"));
}

// The plain `Activated` form and its negation are read too.
TEST(T8_139ManaAbilityPredicates, HasAbilityActivatedFormsAreRead)
{
    for (const char *text : {"Creature.hasAbility Activated", "Creature.hasAbility Activated.!hasTapCost",
                             "Creature.!hasAbility Activated.hasTapCost"}) {
        const ValidSelector sel = ValidSelector::parse(QString::fromLatin1(text));
        EXPECT_TRUE(sel.isSupported()) << text << ": " << sel.unsupported.join(",").toStdString();
    }
    // A predicate the shared ability reader does not know stays manual.
    EXPECT_FALSE(ValidSelector::parse(QStringLiteral("Creature.hasAbility Activated.Bogus")).isSupported());
}

// `ValidTgts$ Artifact.!hasManaAbility` (Midnight Arsonist).
TEST(T8_139ManaAbilityPredicates, NegatedHasManaAbilityIsRead)
{
    const ValidSelector sel = ValidSelector::parse(QStringLiteral("Artifact.!hasManaAbility"));
    EXPECT_TRUE(sel.isSupported()) << sel.unsupported.join(",").toStdString();
    const TargetSpec spec = TargetSpec::parse(QStringLiteral("Artifact.!hasManaAbility"));
    EXPECT_TRUE(spec.unsupported.isEmpty()) << spec.unsupported.join(",").toStdString();
    EXPECT_TRUE(supported("Destroy | TargetMin$ 0 | TargetMax$ 1 | ValidTgts$ Artifact.!hasManaAbility"));
}

// `ChangeType$ Artifact.hasManaAbility,Land.Basic` (Moonsilver Key) and `Affected$ Creature.YouCtrl+hasManaAbility`
// (Raggadragga, Goreguts Boss): the bare positive form.
TEST(T8_139ManaAbilityPredicates, HasManaAbilityIsRead)
{
    for (const char *text :
         {"Artifact.hasManaAbility", "Creature.YouCtrl+hasManaAbility", "Creature.YouCtrl+hasManaAbility,Land.Basic"}) {
        const ValidSelector sel = ValidSelector::parse(QString::fromLatin1(text));
        EXPECT_TRUE(sel.isSupported()) << text << ": " << sel.unsupported.join(",").toStdString();
    }
    EXPECT_TRUE(supported("ChangeZone | Origin$ Library | Destination$ Hand | ChangeType$ Artifact.hasManaAbility,"
                          "Land.Basic | ChangeNum$ 1"));
}

// Can the reader answer from the facts? A type it lists is certain, an absent one needs the full picture.
TEST(T8_139ManaAbilityPredicates, HasManaAbilityMatchesFromFacts)
{
    const ValidSelector sel = ValidSelector::parse(QStringLiteral("Artifact.hasManaAbility"));
    CardFacts facts = cardWith({QStringLiteral("Artifact")});
    EXPECT_EQ(sel.matches(facts), Match::Unknown); // nothing read yet
    facts.hasManaAbility = true;
    EXPECT_EQ(sel.matches(facts), Match::Yes);
    facts.hasManaAbility = false;
    facts.manaFactsKnown = true;
    EXPECT_EQ(sel.matches(facts), Match::No);
    facts.manaFactsKnown = false;
    EXPECT_EQ(sel.matches(facts), Match::Unknown);
}

TEST(T8_139ManaAbilityPredicates, NegatedHasManaAbilityMatchesFromFacts)
{
    const ValidSelector sel = ValidSelector::parse(QStringLiteral("Artifact.!hasManaAbility"));
    CardFacts facts = cardWith({QStringLiteral("Artifact")});
    facts.manaFactsKnown = true;
    EXPECT_EQ(sel.matches(facts), Match::Yes);
    facts.hasManaAbility = true;
    EXPECT_EQ(sel.matches(facts), Match::No);
    facts.hasManaAbility = false;
    facts.manaFactsKnown = false;
    EXPECT_EQ(sel.matches(facts), Match::Unknown); // a granted ability could add one
}

TEST(T8_139ManaAbilityPredicates, CanProduceManaColorMatchesFromFacts)
{
    const ValidSelector sel = ValidSelector::parse(QStringLiteral("Land.canProduceManaColor Colorless"));
    CardFacts facts = cardWith({QStringLiteral("Land")});
    EXPECT_EQ(sel.matches(facts), Match::Unknown);
    facts.producedMana = {QStringLiteral("C")};
    EXPECT_EQ(sel.matches(facts), Match::Yes); // a listed type is certain even when the list may be short
    facts.producedMana = {QStringLiteral("G")};
    facts.producedManaKnown = true;
    EXPECT_EQ(sel.matches(facts), Match::No);
    facts.producedManaKnown = false;
    EXPECT_EQ(sel.matches(facts), Match::Unknown);
}

TEST(T8_139ManaAbilityPredicates, HasAbilityTapCostMatchesFromFacts)
{
    const ValidSelector tap = ValidSelector::parse(QStringLiteral("Creature.hasAbility Activated.hasTapCost"));
    const ValidSelector any = ValidSelector::parse(QStringLiteral("Creature.hasAbility Activated"));
    CardFacts facts = cardWith({QStringLiteral("Creature")});
    EXPECT_EQ(tap.matches(facts), Match::Unknown);
    EXPECT_EQ(any.matches(facts), Match::Unknown);
    facts.activatedAbilitiesKnown = true;
    EXPECT_EQ(tap.matches(facts), Match::No);
    EXPECT_EQ(any.matches(facts), Match::No);
    facts.hasActivatedAbility = true;
    facts.hasTapAbility = true;
    EXPECT_EQ(tap.matches(facts), Match::Yes);
    EXPECT_EQ(any.matches(facts), Match::Yes);
    facts.hasTapAbility = false;
    EXPECT_EQ(tap.matches(facts), Match::No);
    facts.activatedAbilitiesKnown = false;
    EXPECT_EQ(tap.matches(facts), Match::Unknown);
}

TEST(T8_139ManaAbilityPredicates, HasAbilityNotTapCostMatchesFromFacts)
{
    // Each form asks for its own kind of activated ability, not for the absence of the other kind.
    const ValidSelector notTap = ValidSelector::parse(QStringLiteral("Creature.hasAbility Activated.!hasTapCost"));
    const ValidSelector tap = ValidSelector::parse(QStringLiteral("Creature.hasAbility Activated.hasTapCost"));
    CardFacts facts = cardWith({QStringLiteral("Creature")});
    facts.activatedAbilitiesKnown = true;
    EXPECT_EQ(notTap.matches(facts), Match::No); // no activated ability at all
    EXPECT_EQ(tap.matches(facts), Match::No);
    facts.hasNonTapActivatedAbility = true;
    EXPECT_EQ(notTap.matches(facts), Match::Yes);
    EXPECT_EQ(tap.matches(facts), Match::No);
    facts.hasTapAbility = true; // one of each kind: both forms hold
    EXPECT_EQ(notTap.matches(facts), Match::Yes);
    EXPECT_EQ(tap.matches(facts), Match::Yes);
    facts.activatedAbilitiesKnown = false;
    facts.hasNonTapActivatedAbility = false;
    EXPECT_EQ(notTap.matches(facts), Match::Unknown);
}

TEST(T8_139ManaAbilityPredicates, CanProduceSameManaTypeWithMatchesFromFacts)
{
    const ValidSelector sel = ValidSelector::parse(QStringLiteral("Land.canProduceSameManaTypeWith"));
    EXPECT_TRUE(sel.isSupported()) << sel.unsupported.join(",").toStdString();
    CardFacts facts = cardWith({QStringLiteral("Land")});
    facts.hasManaAbility = true;
    facts.manaFactsKnown = true;
    facts.producedMana = {QStringLiteral("G")};
    facts.producedManaKnown = true;
    EXPECT_EQ(sel.matches(facts), Match::Unknown); // the other card was not read
    facts.sourceProducedMana = {QStringLiteral("R")};
    facts.sourceProducedManaKnown = true;
    EXPECT_EQ(sel.matches(facts), Match::No);
    facts.sourceProducedMana = {QStringLiteral("W"), QStringLiteral("G")};
    EXPECT_EQ(sel.matches(facts), Match::Yes);
    facts.hasManaAbility = false;
    EXPECT_EQ(sel.matches(facts), Match::No); // a card with no mana ability never shares a type
}
