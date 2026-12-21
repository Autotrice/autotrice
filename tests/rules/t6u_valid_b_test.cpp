// t6u-valid-b: selector properties that had no parser yet (Plan 6 wave 2, ungrouped).
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/valid_selector.h>

using namespace rules;

namespace
{
CardFacts creature()
{
    CardFacts f;
    f.typesKnown = true;
    f.types = {"Creature"};
    return f;
}

Match match(const char *form, const CardFacts &facts)
{
    return ValidSelector::parse(form).matches(facts);
}
} // namespace

// EffectSource: the card whose effect is resolving (Forge's `ValidCard$ Card.EffectSource`). It is the same
// card `Self` names, read from the source flag the server sets on every card it judges for an effect.
TEST(T6uValidB, EffectSourceIsTheResolvingSource)
{
    EXPECT_TRUE(ValidSelector::parse("Card.EffectSource").isSupported());
    EXPECT_TRUE(ValidSelector::parse("Creature.EffectSource").isSupported());
    EXPECT_TRUE(ValidSelector::parse("Card.!EffectSource").isSupported());

    CardFacts f = creature();
    EXPECT_EQ(match("Card.EffectSource", f), Match::No);
    EXPECT_EQ(match("Card.!EffectSource", f), Match::Yes);
    f.isSource = true;
    EXPECT_EQ(match("Card.EffectSource", f), Match::Yes);
    EXPECT_EQ(match("Card.!EffectSource", f), Match::No);
}

// ExiledWithSourceLKI and ExiledWithEffectSource name the same exile record as ExiledWithSource: the card is in
// exile because the selector's source put it there.
TEST(T6uValidB, ExiledWithSourceSpellings)
{
    for (const char *form : {"Card.ExiledWithSource", "Card.ExiledWithSourceLKI", "Card.ExiledWithEffectSource"}) {
        EXPECT_TRUE(ValidSelector::parse(form).isSupported()) << form;
        const QString negated = QStringLiteral("Card.!") + QString::fromLatin1(form).mid(5);
        const ValidSelector s = ValidSelector::parse(negated);
        EXPECT_TRUE(s.isSupported()) << negated.toStdString() << " unsupported: " << s.unsupported.join(',').toStdString();
    }

    CardFacts f = creature();
    EXPECT_EQ(match("Card.ExiledWithSourceLKI", f), Match::Unknown);
    EXPECT_EQ(match("Card.ExiledWithEffectSource", f), Match::Unknown);
    f.exiledWithSourceKnown = true;
    EXPECT_EQ(match("Card.ExiledWithSourceLKI", f), Match::No);
    EXPECT_EQ(match("Card.ExiledWithEffectSource", f), Match::No);
    EXPECT_EQ(match("Card.!ExiledWithSourceLKI", f), Match::Yes);
    f.exiledWithSource = true;
    EXPECT_EQ(match("Card.ExiledWithSourceLKI", f), Match::Yes);
    EXPECT_EQ(match("Card.ExiledWithEffectSource", f), Match::Yes);
    EXPECT_EQ(match("Card.!ExiledWithEffectSource", f), Match::No);
}

// inRealZoneGraveyard and inZoneLibrary read the zone the caller looked the card up in; without one they answer
// Unknown rather than guessing.
TEST(T6uValidB, RealZoneGraveyardAndLibrary)
{
    EXPECT_TRUE(ValidSelector::parse("Card.inRealZoneGraveyard").isSupported());
    EXPECT_TRUE(ValidSelector::parse("Card.inZoneLibrary").isSupported());

    CardFacts f = creature();
    EXPECT_EQ(match("Card.inRealZoneGraveyard", f), Match::Unknown);
    EXPECT_EQ(match("Card.inZoneLibrary", f), Match::Unknown);
    f.zoneName = "grave";
    EXPECT_EQ(match("Card.inRealZoneGraveyard", f), Match::Yes);
    EXPECT_EQ(match("Card.inZoneLibrary", f), Match::No);
    f.zoneName = "deck";
    EXPECT_EQ(match("Card.inRealZoneGraveyard", f), Match::No);
    EXPECT_EQ(match("Card.inZoneLibrary", f), Match::Yes);
}

// OwnedBy EnchantedController and OwnedBy Player.TriggeredTarget read the owner against a player the facts carry
// (the host's controller, the trigger's damage target).
TEST(T6uValidB, OwnedByEnchantedControllerAndTriggeredTarget)
{
    EXPECT_TRUE(ValidSelector::parse("Card.OwnedBy EnchantedController").isSupported());
    EXPECT_TRUE(ValidSelector::parse("Card.OwnedBy Player.TriggeredTarget").isSupported());

    CardFacts f = creature();
    f.ownerKnown = true;
    f.ownerId = 2;
    EXPECT_EQ(match("Card.OwnedBy EnchantedController", f), Match::Unknown);
    f.sourceHostControllerId = 2;
    EXPECT_EQ(match("Card.OwnedBy EnchantedController", f), Match::Yes);
    f.sourceHostControllerId = 3;
    EXPECT_EQ(match("Card.OwnedBy EnchantedController", f), Match::No);

    f.ownedBy.triggeredTarget = 2;
    EXPECT_EQ(match("Card.OwnedBy Player.TriggeredTarget", f), Match::Yes);
    f.ownedBy.triggeredTarget = 1;
    EXPECT_EQ(match("Card.OwnedBy Player.TriggeredTarget", f), Match::No);
}

// Forms from the same spec list that the current parser already reads: keep them supported.
TEST(T6uValidB, AlreadySupportedFormsStaySupported)
{
    EXPECT_TRUE(ValidSelector::parse("Dragon+YouCtrl").isSupported());
    EXPECT_TRUE(ValidSelector::parse("Card.attacking").isSupported());
    EXPECT_TRUE(ValidSelector::parse("Card.powerLE0").isSupported());

    CardFacts mine = creature();
    mine.types.append(QStringLiteral("Dragon"));
    mine.youControl = true;
    EXPECT_EQ(match("Dragon+YouCtrl", mine), Match::Yes);
    EXPECT_EQ(match("Dragon+YouCtrl", creature()), Match::No);
}
