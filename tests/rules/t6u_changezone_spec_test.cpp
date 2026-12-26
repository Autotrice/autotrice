// ChangeZone with Origin$ Sideboard ("outside the game"): the wish family.
// Ability lines below are copied from Forge scripts as test input; the cards are not copied.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/zone_move_spec.h>

using namespace rules;
using Zone = ZoneMoveSpec::Zone;

namespace
{
bool supported(const char *ability, const char *extra = "")
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:SP$ ChangeZone | ") +
                         QString::fromLatin1(ability) + QLatin1Char('\n') + QString::fromLatin1(extra);
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    return s.abilities.size() == 1 && s.abilities[0].supported;
}

ZoneMoveSpec parseLine(const char *text)
{
    return ZoneMoveSpec::parse(ScriptAbility::parse(QString::fromLatin1(text)));
}
} // namespace

TEST(T6uChangezoneTest, ZoneMoveSpecReadsSideboardOnBothEnds)
{
    const ZoneMoveSpec from = parseLine("SP$ ChangeZone | Origin$ Sideboard | Destination$ Hand | ChangeType$ Card");
    EXPECT_TRUE(from.unsupported.isEmpty());
    EXPECT_EQ(from.origins, QList<Zone>{Zone::Sideboard});
    EXPECT_EQ(from.destination, Zone::Hand);

    const ZoneMoveSpec to = parseLine("SP$ ChangeZone | Origin$ Graveyard | Destination$ Sideboard | ValidTgts$ Card");
    EXPECT_TRUE(to.unsupported.isEmpty());
    EXPECT_EQ(to.destination, Zone::Sideboard);
}

TEST(T6uChangezoneTest, WishIntoHandIsSupported)
{
    // Burning Wish / Cunning Wish / Death Wish and the rest of the simple wishes.
    EXPECT_TRUE(supported("Origin$ Sideboard | Destination$ Hand | ChangeType$ Sorcery.YouOwn | ChangeNum$ 1 | "
                          "Hidden$ True"));
    // Research-style: several cards shuffled into the library.
    EXPECT_TRUE(supported("Origin$ Sideboard | Destination$ Library | Shuffle$ True | ChangeType$ Card.YouOwn | "
                          "ChangeNum$ 4 | Hidden$ True"));
    // A draft-pool wish exiling with the card remembered for a later link.
    EXPECT_TRUE(supported("Origin$ Sideboard | Destination$ Exile | ChangeType$ Creature.YouOwn | ChangeNum$ 1 | "
                          "Optional$ True | RememberChanged$ True"));
    // The reveal flag only says the picked card is shown.
    EXPECT_TRUE(supported("Reveal$ True | Origin$ Sideboard | Destination$ Hand | ChangeType$ Instant.YouOwn | "
                          "ChangeNum$ 1 | Hidden$ True"));
}

TEST(T6uChangezoneTest, SideboardWishWithUnreadParametersStaysManual)
{
    // DifferentNames$ is a repeat-per-name search the pick does not do.
    EXPECT_FALSE(supported("Origin$ Sideboard | ChangeType$ Card.YouOwn | ChangeNum$ 2 | Exactly$ True | "
                           "DifferentNames$ True | Hidden$ True | Reveal$ True"));
    // Taking control only reads a move onto the battlefield.
    EXPECT_FALSE(supported("Origin$ Sideboard | Destination$ Hand | ChangeType$ Card.YouOwn | ChangeNum$ 1 | "
                           "GainControl$ True | Hidden$ True"));
    // One pick from outside the game or exile is read since #4072 (Karn, the Great Creator), but only to the hand.
    EXPECT_TRUE(supported("Origin$ Sideboard,Exile | Destination$ Hand | ChangeType$ Artifact.YouOwn | "
                          "ChangeNum$ 1 | Hidden$ True"));
    EXPECT_FALSE(supported("Origin$ Sideboard,Exile | Destination$ Battlefield | ChangeType$ Artifact.YouOwn | "
                           "ChangeNum$ 1 | Hidden$ True"));
}
