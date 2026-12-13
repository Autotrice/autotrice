// WASCAST-SELECTORS: `wasCast`, `wasCastByYou`, `wasCastFromYourGraveyard[ByYou]` answer from the recorded cast zone and
// stay Unknown for a card the server never saw cast.
#include <gtest/gtest.h>
#include <libcockatrice/rules/valid_selector.h>

using namespace rules;

namespace
{
CardFacts spell(bool castKnown, const QString &zone, bool youControl)
{
    CardFacts f;
    f.typesKnown = true;
    f.types = {QStringLiteral("Creature")};
    f.youControl = youControl;
    f.castFromKnown = castKnown;
    f.castFromZone = zone;
    return f;
}
} // namespace

TEST(ValidSelectorWasCast, Supported)
{
    for (const char *text : {"Card.wasCast", "Card.Self+wasCast", "Card.wasCastByYou+Self", "Instant.wasCastByYou",
                             "Card.wasCastFromYourGraveyard", "Card.Self+wasCastFromYourGraveyardByYou",
                             "Card.!wasCast", "Card.YouCtrl+wasCastFromGraveyard"}) {
        EXPECT_TRUE(ValidSelector::parse(QString::fromLatin1(text)).isSupported()) << text;
    }
    EXPECT_FALSE(ValidSelector::parse("Card.wasCastFromTheirHand").isSupported());
}

TEST(ValidSelectorWasCast, WasCast)
{
    const ValidSelector s = ValidSelector::parse("Card.wasCast");
    EXPECT_EQ(s.matches(spell(true, "hand", true)), Match::Yes);
    EXPECT_EQ(s.matches(spell(true, "rfg", false)), Match::Yes);
    EXPECT_EQ(s.matches(spell(false, "", true)), Match::Unknown); // never seen cast: not "was not cast"
    const ValidSelector n = ValidSelector::parse("Card.!wasCast");
    EXPECT_EQ(n.matches(spell(true, "hand", true)), Match::No);
    EXPECT_EQ(n.matches(spell(false, "", true)), Match::Unknown);
}

TEST(ValidSelectorWasCast, ByYou)
{
    const ValidSelector s = ValidSelector::parse("Card.wasCastByYou");
    EXPECT_EQ(s.matches(spell(true, "hand", true)), Match::Yes);
    EXPECT_EQ(s.matches(spell(true, "hand", false)), Match::No);
    EXPECT_EQ(s.matches(spell(false, "", true)), Match::Unknown);
}

TEST(ValidSelectorWasCast, FromYourGraveyard)
{
    for (const char *text : {"Card.wasCastFromYourGraveyard", "Card.wasCastFromYourGraveyardByYou"}) {
        const ValidSelector s = ValidSelector::parse(QString::fromLatin1(text));
        EXPECT_EQ(s.matches(spell(true, "grave", true)), Match::Yes) << text;
        EXPECT_EQ(s.matches(spell(true, "grave", false)), Match::No) << text;
        EXPECT_EQ(s.matches(spell(true, "hand", true)), Match::No) << text;
        EXPECT_EQ(s.matches(spell(false, "", true)), Match::Unknown) << text;
    }
}

TEST(ValidSelectorWasCast, FaceDownAndNameless)
{
    // A face-down spell is still a spell that was cast; the selector reads only the cast record.
    CardFacts f = spell(true, "hand", true);
    f.nameless = true;
    EXPECT_EQ(ValidSelector::parse("Card.wasCast").matches(f), Match::Yes);
}
