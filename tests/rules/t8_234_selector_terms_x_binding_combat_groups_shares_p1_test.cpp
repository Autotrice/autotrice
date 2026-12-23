// t8-234 part 1: shares-with references to a nested `Valid <selector>`, plain `ExiledWithSource` contexts and
// the glued `DamagedBy<selector>` form. Scripts are made-up cards; the CardFacts are built by hand to judge the
// selector itself.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/valid_selector.h>

using namespace rules;

namespace
{
FaceSupport check(const QString &face)
{
    return checkSupport(CardScript::parse(face).faces[0]);
}

CardFacts typedCard(const QStringList &types, bool youControl = false)
{
    CardFacts facts;
    facts.typesKnown = true;
    facts.youControl = youControl;
    facts.types = types;
    return facts;
}
} // namespace

// Forge glues the nested selector on (`DamagedBySpider.YouCtrl`): the damager's facts judge the nested selector.
TEST(T8_234SelectorSharesP1, GluedDamagedByNestedSelectorIsSupported)
{
    const ValidSelector sel = ValidSelector::parse(QStringLiteral("Creature.Other+DamagedBySpider.YouCtrl"));
    EXPECT_TRUE(sel.isSupported()) << sel.unsupported.join(QStringLiteral(",")).toStdString();

    CardFacts victim = typedCard({QStringLiteral("Creature")});
    victim.damagedByKnown = true;
    auto spider = std::make_shared<CardFacts>(typedCard({QStringLiteral("Creature"), QStringLiteral("Spider")}, true));
    victim.damagedBySources.append(spider);
    EXPECT_EQ(sel.matches(victim), Match::Yes);

    // A Spider you don't control does not match `YouCtrl`.
    CardFacts other = typedCard({QStringLiteral("Creature")});
    other.damagedByKnown = true;
    other.damagedBySources.append(
        std::make_shared<CardFacts>(typedCard({QStringLiteral("Creature"), QStringLiteral("Spider")}, false)));
    EXPECT_EQ(sel.matches(other), Match::No);
}

// `sharesCreatureTypeWith Valid Creature.YouCtrl` names a reference that is itself a selector.
TEST(T8_234SelectorSharesP1, SharesCreatureTypeWithValidSelector)
{
    const ValidSelector sel =
        ValidSelector::parse(QStringLiteral("Creature+!sharesCreatureTypeWith Valid Creature.YouCtrl"));
    EXPECT_TRUE(sel.isSupported()) << sel.unsupported.join(QStringLiteral(",")).toStdString();
    EXPECT_EQ(sel.shareValidRefs(), QStringList{QStringLiteral("Valid Creature.YouCtrl")});

    CardFacts card = typedCard({QStringLiteral("Creature"), QStringLiteral("Elf")});
    auto fill = [&card](const QStringList &types) {
        CardFacts::CardSetRef ref;
        ref.types.known = true;
        ref.types.types = types;
        card.selectorRefs.insert(QStringLiteral("Valid Creature.YouCtrl"), ref);
    };
    fill({QStringLiteral("Creature"), QStringLiteral("Elf"), QStringLiteral("Warrior")});
    EXPECT_EQ(sel.matches(card), Match::No); // shares Elf: the negated test fails
    fill({QStringLiteral("Creature"), QStringLiteral("Goblin")});
    EXPECT_EQ(sel.matches(card), Match::Yes); // no shared subtype
    card.selectorRefs.clear();
    EXPECT_EQ(sel.matches(card), Match::Unknown); // the reference was not supplied
}

// `sharesLandTypeWith Valid Land.YouCtrl` is the land-type form of the same reference.
TEST(T8_234SelectorSharesP1, SharesLandTypeWithValidSelector)
{
    const ValidSelector sel = ValidSelector::parse(QStringLiteral("Land.Basic+!sharesLandTypeWith Valid Land.YouCtrl"));
    EXPECT_TRUE(sel.isSupported()) << sel.unsupported.join(QStringLiteral(",")).toStdString();
    EXPECT_EQ(sel.shareValidRefs(), QStringList{QStringLiteral("Valid Land.YouCtrl")});

    CardFacts card = typedCard({QStringLiteral("Land"), QStringLiteral("Basic"), QStringLiteral("Forest")});
    CardFacts::CardSetRef ref;
    ref.types.known = true;
    ref.types.types = {QStringLiteral("Land"), QStringLiteral("Forest")};
    card.selectorRefs.insert(QStringLiteral("Valid Land.YouCtrl"), ref);
    EXPECT_EQ(sel.matches(card), Match::No); // shares Forest
    ref.types.types = {QStringLiteral("Land"), QStringLiteral("Island")};
    card.selectorRefs.insert(QStringLiteral("Valid Land.YouCtrl"), ref);
    EXPECT_EQ(sel.matches(card), Match::Yes);
}

// A plain `ExiledWithSource` term reads the exiled-with record of the source.
TEST(T8_234SelectorSharesP1, PlainExiledWithSourceReadsTheRecord)
{
    const ValidSelector sel = ValidSelector::parse(QStringLiteral("Creature.ExiledWithSource"));
    CardFacts card = typedCard({QStringLiteral("Creature")});
    card.exiledWithSourceKnown = true;
    card.exiledWithSource = true;
    EXPECT_EQ(sel.matches(card), Match::Yes);
    card.exiledWithSource = false;
    EXPECT_EQ(sel.matches(card), Match::No);
    // Unread record: unanswerable, never "no".
    EXPECT_EQ(sel.matches(typedCard({QStringLiteral("Creature")})), Match::Unknown);
}
