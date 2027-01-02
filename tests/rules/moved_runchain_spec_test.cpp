// C2a: Event$ Moved RunChain: `Event$ Moved | Destination$ Battlefield | ReplaceWith$ <DB$ ChangeZone>` lines parse
// into ReplacementSpec::enterRedirect when no move body reads them (#1972 reads exile/shuffle bodies as MoveBodyLine).
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/replacement_spec.h>

using namespace rules;

namespace
{
ReplacementSpec parseLine(const QString &line, const QString &body)
{
    CardFace f;
    f.replacements.append(ScriptAbility::parse(line));
    f.svars.insert("Body", body);
    return ReplacementSpec::parse(f, f.replacements[0]);
}

const QString kExile =
    QStringLiteral("DB$ ChangeZone | Hidden$ True | Origin$ All | Destination$ Exile | Defined$ ReplacedCard");
const QString kLine = QStringLiteral(
    "Event$ Moved | ActiveZones$ Battlefield | Destination$ Battlefield | ValidCard$ Creature.!token+!wasCast | "
    "ReplaceWith$ Body");
} // namespace

// automated by #1972: an entering line whose body sends the card to exile or the library is read as a move body
// (moveVerdict applies it), so the kind is MoveBodyLine and the enterRedirect fallback is not tried.
TEST(MovedRunchainSpecTest, EnterExileIsReadAsAMoveBody)
{
    const ReplacementSpec s = parseLine(kLine, kExile);
    EXPECT_EQ(s.kind, ReplacementSpec::MoveBodyLine) << s.moveBody().reasons.join(",").toStdString();
    EXPECT_EQ(s.moveBody().newDestination, "Exile");
    EXPECT_FALSE(s.moveBody().shuffle);
    EXPECT_FALSE(s.enterRedirect().present);
}

TEST(MovedRunchainSpecTest, EnterShuffleIsParsed)
{
    const ReplacementSpec s =
        parseLine(kLine, QStringLiteral("DB$ ChangeZone | Hidden$ True | Origin$ All | Destination$ Library | Defined$ "
                                        "ReplacedCard | Reveal$ True | Shuffle$ True"));
    EXPECT_EQ(s.kind, ReplacementSpec::MoveBodyLine) << s.moveBody().reasons.join(",").toStdString();
    EXPECT_EQ(s.moveBody().newDestination, "Library");
    EXPECT_TRUE(s.moveBody().shuffle);
    EXPECT_FALSE(s.enterRedirect().present);
}

TEST(MovedRunchainSpecTest, OtherShapesAreNotParsed)
{
    // Library without a shuffle, an extra body key, another defined card, a self line, an unknown line key.
    EXPECT_FALSE(parseLine(kLine, "DB$ ChangeZone | Origin$ All | Destination$ Library | Defined$ ReplacedCard")
                     .enterRedirect()
                     .present);
    EXPECT_FALSE(parseLine(kLine, kExile + " | ChangeNum$ 2").enterRedirect().present);
    EXPECT_FALSE(parseLine(kLine, "DB$ ChangeZone | Destination$ Exile | Defined$ Self").enterRedirect().present);
    EXPECT_FALSE(
        parseLine(kLine, "DB$ ChangeZone | Destination$ Hand | Defined$ ReplacedCard").enterRedirect().present);
    EXPECT_FALSE(
        parseLine(QString(kLine).replace("ValidCard$ Creature.!token+!wasCast", "ValidCard$ Card.Self"), kExile)
            .enterRedirect()
            .present);
    EXPECT_FALSE(parseLine(kLine + " | ValidCause$ Spell", kExile).enterRedirect().present);
    EXPECT_FALSE(parseLine(QString(kLine).replace("Destination$ Battlefield |", "Destination$ Graveyard |"), kExile)
                     .enterRedirect()
                     .present);
}

TEST(MovedRunchainSpecTest, GraveyardRedirectKeepsItsKind)
{
    // The existing graveyard form is taken by the redirect parser before this one is tried.
    const ReplacementSpec s =
        parseLine("Event$ Moved | ValidCard$ Card.Self | Destination$ Graveyard | ReplaceWith$ Body", kExile);
    EXPECT_EQ(s.kind, ReplacementSpec::GraveyardRedirect);
    EXPECT_FALSE(s.enterRedirect().present);
}
