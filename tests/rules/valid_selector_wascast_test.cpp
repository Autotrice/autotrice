// WASCAST-SELECTORS: `wasCast`, `wasCastByYou`, `wasCastFromYourGraveyard[ByYou]` answer from the recorded cast zone
// and stay Unknown for a card the server never saw cast.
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
}

// CS4: the cast origin readers added on top of the WASCAST-SELECTORS ones.
TEST(ValidSelectorWasCast, CastOriginReadersAreSupported)
{
    for (const char *text :
         {"Card.wasCastFromTheirHand", "Card.!wasCastFromTheirHand", "Instant.wasCastFromTheirHand",
          "Card.wasCastFromYourLibrary", "Creature.wasCastFromYourLibrary", "Card.Self+wasCastFromGraveyardByYou",
          "Creature.YouCtrl+Other+wasCastFromGraveyardByYou", "Card.Self+wasCastFromCommand"}) {
        EXPECT_TRUE(ValidSelector::parse(QString::fromLatin1(text)).isSupported()) << text;
    }
}

TEST(ValidSelectorWasCast, FromTheirHand)
{
    const ValidSelector s = ValidSelector::parse("Card.wasCastFromTheirHand");
    EXPECT_EQ(s.matches(spell(true, "hand", true)), Match::Yes);
    EXPECT_EQ(s.matches(spell(true, "hand", false)), Match::Yes); // their hand is the caster's, whoever "you" is
    EXPECT_EQ(s.matches(spell(true, "grave", true)), Match::No);
    EXPECT_EQ(s.matches(spell(true, "rfg", true)), Match::No);
    EXPECT_EQ(s.matches(spell(false, "", true)), Match::Unknown);
    const ValidSelector n = ValidSelector::parse("Card.!wasCastFromTheirHand");
    EXPECT_EQ(n.matches(spell(true, "hand", true)), Match::No);
    EXPECT_EQ(n.matches(spell(true, "deck", true)), Match::Yes);
    EXPECT_EQ(n.matches(spell(false, "", true)), Match::Unknown);
}

TEST(ValidSelectorWasCast, FromYourLibrary)
{
    const ValidSelector s = ValidSelector::parse("Instant.wasCastFromYourLibrary");
    CardFacts f = spell(true, "deck", true);
    f.types = {QStringLiteral("Instant")};
    EXPECT_EQ(s.matches(f), Match::Yes);
    f.youControl = false;
    EXPECT_EQ(s.matches(f), Match::No);
    f.youControl = true;
    f.castFromZone = QStringLiteral("hand");
    EXPECT_EQ(s.matches(f), Match::No);
    f.castFromKnown = false;
    EXPECT_EQ(s.matches(f), Match::Unknown);
}

TEST(ValidSelectorWasCast, FromGraveyardByYouAndFromCommand)
{
    const ValidSelector g = ValidSelector::parse("Card.wasCastFromGraveyardByYou");
    EXPECT_EQ(g.matches(spell(true, "grave", true)), Match::Yes);
    EXPECT_EQ(g.matches(spell(true, "grave", false)), Match::No);
    EXPECT_EQ(g.matches(spell(true, "rfg", true)), Match::No);
    EXPECT_EQ(g.matches(spell(false, "", true)), Match::Unknown);
    const ValidSelector c = ValidSelector::parse("Card.wasCastFromCommand");
    EXPECT_EQ(c.matches(spell(true, "command", true)), Match::Yes);
    EXPECT_EQ(c.matches(spell(true, "hand", true)), Match::No);
    EXPECT_EQ(c.matches(spell(false, "", true)), Match::Unknown);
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
