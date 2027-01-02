// Shares-with colour references (a nested `Valid <selector>`, `TopOfLibrary`, `TriggeredProduced`),
// the plain `ExiledWithSource` contexts, and the exile record read by `GainsTriggerAbsOf$`. Scripts are made-up
// cards; the CardFacts are built by hand to judge the selector itself.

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

CardFacts coloredCard(const QStringList &types, const QStringList &colors, bool youControl = false)
{
    CardFacts facts;
    facts.typesKnown = true;
    facts.youControl = youControl;
    facts.types = types;
    facts.colorsKnown = true;
    facts.colors = colors;
    return facts;
}
} // namespace

// `SharesColorWith Valid <selector>` (Jaded Response, Ringsight): the reference set carries the colours of the
// cards the nested selector matched, which the server fills.
TEST(T8_236SelectorSharesP3, SharesColorWithValidSelectorReadsTheSetsColors)
{
    const ValidSelector sel = ValidSelector::parse(QStringLiteral("Card.SharesColorWith Valid Creature.YouCtrl"));
    EXPECT_TRUE(sel.isSupported()) << sel.unsupported.join(QStringLiteral(",")).toStdString();
    EXPECT_EQ(sel.shareValidRefs(), QStringList{QStringLiteral("Valid Creature.YouCtrl")});

    CardFacts card = coloredCard({QStringLiteral("Instant")}, {QStringLiteral("Blue")});
    CardFacts::CardSetRef ref;
    ref.colors.known = true;
    ref.colors.colors = {QStringLiteral("Blue")};
    card.mutableCold().selectorRefs.insert(QStringLiteral("Valid Creature.YouCtrl"), ref);
    EXPECT_EQ(sel.matches(card), Match::Yes);
    ref.colors.colors = {QStringLiteral("Red")};
    card.mutableCold().selectorRefs.insert(QStringLiteral("Valid Creature.YouCtrl"), ref);
    EXPECT_EQ(sel.matches(card), Match::No);
    card.mutableCold().selectorRefs.clear();
    EXPECT_EQ(sel.matches(card), Match::Unknown); // the reference was not supplied
}

// The legendary-creature form of the same reference (Ringsight).
TEST(T8_236SelectorSharesP3, SharesColorWithValidLegendaryCreature)
{
    const ValidSelector sel =
        ValidSelector::parse(QStringLiteral("Card.SharesColorWith Valid Creature.Legendary+YouCtrl"));
    EXPECT_TRUE(sel.isSupported()) << sel.unsupported.join(QStringLiteral(",")).toStdString();

    CardFacts card = coloredCard({QStringLiteral("Sorcery")}, {QStringLiteral("Black")});
    CardFacts::CardSetRef ref;
    ref.colors.known = true;
    ref.colors.colors = {QStringLiteral("Blue"), QStringLiteral("Black")};
    card.mutableCold().selectorRefs.insert(QStringLiteral("Valid Creature.Legendary+YouCtrl"), ref);
    EXPECT_EQ(sel.matches(card), Match::Yes);
}

// `SharesColorWith TopOfLibrary` (Crown of Convergence): the reference is the top card of the source controller's
// library, read by the server from the live library.
TEST(T8_236SelectorSharesP3, SharesColorWithTopOfLibrary)
{
    const ValidSelector sel = ValidSelector::parse(QStringLiteral("Creature.YouCtrl+SharesColorWith TopOfLibrary"));
    EXPECT_TRUE(sel.isSupported()) << sel.unsupported.join(QStringLiteral(",")).toStdString();

    CardFacts card = coloredCard({QStringLiteral("Creature")}, {QStringLiteral("White")}, true);
    EXPECT_EQ(sel.matches(card), Match::Unknown); // no top card read
    card.mutableBoardContext().topOfLibraryColorRef.known = true;
    card.mutableBoardContext().topOfLibraryColorRef.colors = {QStringLiteral("White")};
    EXPECT_EQ(sel.matches(card), Match::Yes);
    card.mutableBoardContext().topOfLibraryColorRef.colors = {QStringLiteral("Red")};
    EXPECT_EQ(sel.matches(card), Match::No);
    // A colourless top card shares no colour with anything.
    card.mutableBoardContext().topOfLibraryColorRef.colors.clear();
    EXPECT_EQ(sel.matches(card), Match::No);
}

// `SharesColorWith TriggeredProduced` (C.A.M.P.): the reference is the mana the triggering tap produced.
TEST(T8_236SelectorSharesP3, SharesColorWithTriggeredProduced)
{
    const ValidSelector sel = ValidSelector::parse(QStringLiteral("Card.SharesColorWith TriggeredProduced"));
    EXPECT_TRUE(sel.isSupported()) << sel.unsupported.join(QStringLiteral(",")).toStdString();

    CardFacts card = coloredCard({QStringLiteral("Creature")}, {QStringLiteral("Green")});
    EXPECT_EQ(sel.matches(card), Match::Unknown); // no produced mana read
    card.triggeredProducedManaKnown = true;
    card.mutableCold().triggeredProducedMana = QStringLiteral("G");
    EXPECT_EQ(sel.matches(card), Match::Yes);
    card.mutableCold().triggeredProducedMana = QStringLiteral("UB");
    EXPECT_EQ(sel.matches(card), Match::No);
    // Colourless mana shares no colour.
    card.mutableCold().triggeredProducedMana = QStringLiteral("C");
    EXPECT_EQ(sel.matches(card), Match::No);
}

// `GainsAbilitiesOf$ Land.ExiledWithSource | GainsAbilitiesOfZones$ Exile` (Steward of the Harvest): the exile
// record answers ExiledWithSource for a card in exile.
TEST(T8_236SelectorSharesP3, GainsAbilitiesOfLandExiledWithSourceInExileIsSupported)
{
    const QString text =
        QStringLiteral("Name:Test Steward\nManaCost:3 G\nTypes:Creature Human\n"
                       "S:Mode$ Continuous | Affected$ Creature.YouCtrl | EffectZone$ Battlefield | "
                       "GainsAbilitiesOf$ Land.ExiledWithSource | GainsAbilitiesOfZones$ Exile | Description$ x\n");
    const FaceSupport s = check(text);
    EXPECT_FALSE(s.vetoedByStatic) << s.vetoReasons.join(QStringLiteral(", ")).toStdString();
}

// `GainsTriggerAbsOf$ Card.ExiledWithSource` beside `GainsAbilitiesOfZones$ Exile` (Idris, Soul of the TARDIS):
// the same exile record serves the triggered abilities.
TEST(T8_236SelectorSharesP3, GainsTriggerAbsOfExiledWithSourceInExileIsSupported)
{
    const QString text =
        QStringLiteral("Name:Test Idris\nManaCost:1 U R\nTypes:Legendary Creature Human\n"
                       "S:Mode$ Continuous | AffectedDefined$ Self | EffectZone$ Battlefield | "
                       "GainsAbilitiesOf$ Card.ExiledWithSource | GainsTriggerAbsOf$ Card.ExiledWithSource | "
                       "GainsAbilitiesOfZones$ Exile | Description$ x\n");
    const FaceSupport s = check(text);
    EXPECT_FALSE(s.vetoedByStatic) << s.vetoReasons.join(QStringLiteral(", ")).toStdString();
}

// Without the exile zones the link is not recorded for the static, so it stays manual (no behaviour change).
TEST(T8_236SelectorSharesP3, GainsTriggerAbsOfExiledWithSourceNeedsTheExileZones)
{
    const QString text = QStringLiteral("Name:Test Idris\nManaCost:1 U R\nTypes:Legendary Creature Human\n"
                                        "S:Mode$ Continuous | AffectedDefined$ Self | EffectZone$ Battlefield | "
                                        "GainsTriggerAbsOf$ Card.ExiledWithSource | Description$ x\n");
    const FaceSupport s = check(text);
    EXPECT_TRUE(s.vetoedByStatic);
}
