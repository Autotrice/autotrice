#include <gtest/gtest.h>
#include <libcockatrice/rules/replacement_spec.h>

using namespace rules;

namespace
{
const char *kExile = "DB$ ChangeZone | Hidden$ True | Origin$ All | Destination$ Exile | Defined$ ReplacedCard";

ReplacementSpec parseLine(const QString &line, const QString &svar = QString::fromLatin1(kExile))
{
    CardFace f;
    f.replacements.append(ScriptAbility::parse(line));
    const QString name = f.replacements[0].param(QStringLiteral("ReplaceWith")).trimmed();
    f.svars.insert(name.isEmpty() ? QStringLiteral("Exile") : name, svar);
    return ReplacementSpec::parse(f, f.replacements[0]);
}
} // namespace

TEST(ReplacementMovedExile, OtherCreatureIsAHolderExcludingRedirect)
{
    const ReplacementSpec s = parseLine("Event$ Moved | ActiveZones$ Battlefield | Origin$ Battlefield | Destination$ "
                                        "Graveyard | ValidLKI$ Creature.Other | "
                                        "ReplaceWith$ Exile");
    EXPECT_EQ(s.kind, ReplacementSpec::GraveyardRedirect) << s.redirect().reasons.join(",").toStdString();
    EXPECT_TRUE(s.redirect().excludeHolder);
    EXPECT_FALSE(s.redirect().selfOnly);
    EXPECT_EQ(s.redirect().newDestination, "Exile");

    const ReplacementSpec withProps = parseLine("Event$ Moved | ActiveZones$ Battlefield | Destination$ Graveyard | "
                                                "ValidCard$ Creature.Other+OppCtrl | ReplaceWith$ Exile");
    EXPECT_EQ(withProps.kind, ReplacementSpec::GraveyardRedirect);
    EXPECT_TRUE(withProps.redirect().excludeHolder);

    // Alternatives that mention Other, and lines without it, stay as before.
    const ReplacementSpec alts = parseLine("Event$ Moved | ActiveZones$ Battlefield | Destination$ Graveyard | "
                                           "ValidCard$ Creature.Other,Land | ReplaceWith$ Exile");
    EXPECT_NE(alts.kind, ReplacementSpec::GraveyardRedirect);
    const ReplacementSpec plain = parseLine(
        "Event$ Moved | ActiveZones$ Battlefield | Destination$ Graveyard | ValidCard$ Creature | ReplaceWith$ Exile");
    EXPECT_EQ(plain.kind, ReplacementSpec::GraveyardRedirect);
    EXPECT_FALSE(plain.redirect().excludeHolder);
}

TEST(ReplacementMovedExile, StillManualForms)
{
    // Command-zone holders, a Cycling$ gate and entering-the-battlefield exiles are not graveyard redirects.
    EXPECT_NE(parseLine("Event$ Moved | ActiveZones$ Command | Destination$ Graveyard | ValidCard$ Card.Creature | "
                        "ReplaceWith$ Exile")
                  .kind,
              ReplacementSpec::GraveyardRedirect);
    EXPECT_NE(parseLine("Event$ Moved | ValidCard$ Card.YouOwn+withCycling | Destination$ Graveyard | Cycling$ False | "
                        "ReplaceWith$ Exile | ActiveZones$ Battlefield")
                  .kind,
              ReplacementSpec::GraveyardRedirect);
    EXPECT_NE(parseLine("Event$ Moved | ActiveZones$ Battlefield | Destination$ Battlefield | ValidCard$ "
                        "Creature.!token+!wasCast | "
                        "ReplaceWith$ Exile")
                  .kind,
              ReplacementSpec::GraveyardRedirect);
}

TEST(ReplacementMovedExile, RevealedShuffleIntoLibraryIsAMoveBody)
{
    // Moved.DBShuffle: Blightsteel Colossus style. The reveal is cosmetic; the card is shuffled into the library.
    const ReplacementSpec s =
        parseLine("Event$ Moved | Destination$ Graveyard | ValidCard$ Card.Self | ReplaceWith$ DBShuffle",
                  "DB$ ChangeZone | Hidden$ True | Origin$ All | Destination$ Library | Defined$ ReplacedCard | "
                  "Reveal$ True | Shuffle$ True");
    EXPECT_EQ(s.kind, ReplacementSpec::MoveBodyLine) << s.moveBody().reasons.join(",").toStdString();
    EXPECT_TRUE(s.moveBody().selfOnly);
    EXPECT_TRUE(s.moveBody().shuffle);
    EXPECT_EQ(s.moveBody().newDestination, "Library");
    EXPECT_TRUE(s.moveBody().fromZone.isEmpty());
}

TEST(ReplacementMovedExile, LibraryPositionIsReadForAnUnshuffledMove)
{
    // Moved.MoveLibrary: Quintorius style, put on the bottom (the reveal is what keeps it out of GraveyardRedirect).
    const ReplacementSpec bottom =
        parseLine("Event$ Moved | ValidCard$ Card.Creature | Origin$ Stack | Destination$ Graveyard | "
                  "ReplaceWith$ MoveLibrary",
                  "DB$ ChangeZone | Defined$ ReplacedCard | Origin$ Stack | Destination$ Library | Reveal$ True | "
                  "LibraryPosition$ -1");
    EXPECT_EQ(bottom.kind, ReplacementSpec::MoveBodyLine) << bottom.moveBody().reasons.join(",").toStdString();
    EXPECT_EQ(bottom.moveBody().libraryPosition, -1);
    EXPECT_FALSE(bottom.moveBody().shuffle);
    EXPECT_EQ(bottom.moveBody().fromZone, "Stack");

    const ReplacementSpec top =
        parseLine("Event$ Moved | Destination$ Graveyard | ValidCard$ Card.Self | ReplaceWith$ MoveLibrary",
                  "DB$ ChangeZone | Defined$ ReplacedCard | Destination$ Library | Reveal$ True");
    EXPECT_EQ(top.kind, ReplacementSpec::MoveBodyLine) << top.moveBody().reasons.join(",").toStdString();
    EXPECT_EQ(top.moveBody().libraryPosition, 0);

    // A position other than top or bottom is not read.
    EXPECT_NE(parseLine("Event$ Moved | Destination$ Graveyard | ValidCard$ Card.Self | ReplaceWith$ MoveLibrary",
                        "DB$ ChangeZone | Defined$ ReplacedCard | Destination$ Library | LibraryPosition$ 2")
                  .kind,
              ReplacementSpec::MoveBodyLine);
    // The plain shape stays the graveyard redirect it already was.
    EXPECT_EQ(parseLine("Event$ Moved | Destination$ Graveyard | ValidCard$ Card.Self | ReplaceWith$ MoveLibrary",
                        "DB$ ChangeZone | Defined$ ReplacedCard | Destination$ Library | LibraryPosition$ -1")
                  .kind,
              ReplacementSpec::GraveyardRedirect);
}

TEST(ReplacementMovedExile, StackSpellExiledInsteadOfGraveyardIsAMoveBody)
{
    // Moved.MoveExile: Glimpse the Cosmos style, the resolving spell goes to exile.
    const ReplacementSpec s = parseLine(
        "Event$ Moved | ValidLKI$ Card.Creature | Origin$ Stack | Destination$ Graveyard | ReplaceWith$ MoveExile",
        "DB$ ChangeZone | Defined$ ReplacedCard | Origin$ Stack | Destination$ Exile | Reveal$ True");
    EXPECT_EQ(s.kind, ReplacementSpec::MoveBodyLine) << s.moveBody().reasons.join(",").toStdString();
    EXPECT_EQ(s.moveBody().newDestination, "Exile");
    EXPECT_EQ(s.moveBody().fromZone, "Stack");
    EXPECT_FALSE(s.moveBody().selfOnly);
    EXPECT_EQ(s.origins, QStringList{"Stack"});
}

TEST(ReplacementMovedExile, TheBodyOriginFiltersWhenTheLineNamesNoZone)
{
    // No Origin$ on the line: the body's Origin$ says where the card comes from, so a hand-to-stack move is not caught.
    const ReplacementSpec s =
        parseLine("Event$ Moved | Destination$ Graveyard | ValidCard$ Card.Self | ReplaceWith$ Exile",
                  "DB$ ChangeZone | Origin$ Battlefield | Destination$ Exile | Defined$ ReplacedCard | "
                  "Reveal$ True");
    EXPECT_EQ(s.kind, ReplacementSpec::MoveBodyLine) << s.moveBody().reasons.join(",").toStdString();
    EXPECT_EQ(s.origins, QStringList{"Battlefield"});
    EXPECT_TRUE(s.matchesMove("Battlefield", "Graveyard"));
    EXPECT_FALSE(s.matchesMove("Hand", "Stack"));
}

TEST(ReplacementMovedExile, GlobalSelectorAndOpponentOwnershipAreRead)
{
    const ReplacementSpec s = parseLine(
        "Event$ Moved | ActiveZones$ Battlefield | Destination$ Graveyard | ValidCard$ Card.!token+OppOwn | "
        "ReplaceWith$ Exile",
        "DB$ ChangeZone | Hidden$ True | Origin$ All | Destination$ Exile | Defined$ ReplacedCard | Reveal$ True");
    EXPECT_EQ(s.kind, ReplacementSpec::MoveBodyLine) << s.moveBody().reasons.join(",").toStdString();
    EXPECT_FALSE(s.moveBody().selfOnly);
    EXPECT_TRUE(s.moveBody().ownerFilterOpponent);

    const ReplacementSpec other =
        parseLine("Event$ Moved | ActiveZones$ Battlefield | Origin$ Battlefield | Destination$ Graveyard | "
                  "ValidLKI$ Creature.Other | ReplaceWith$ Exile",
                  "DB$ ChangeZone | Origin$ All | Destination$ Exile | Defined$ ReplacedCard | Reveal$ True");
    EXPECT_EQ(other.kind, ReplacementSpec::MoveBodyLine) << other.moveBody().reasons.join(",").toStdString();
    EXPECT_TRUE(other.moveBody().excludeHolder);
}

TEST(ReplacementMovedExile, CyclingGateIsRead)
{
    // Abandoned Sarcophagus: the line skips the card a cycling ability discarded.
    const ReplacementSpec s = parseLine(
        "Event$ Moved | Destination$ Graveyard | Cycling$ False | ValidCard$ Card.Creature | ReplaceWith$ Exile");
    EXPECT_EQ(s.kind, ReplacementSpec::MoveBodyLine) << s.moveBody().reasons.join(",").toStdString();
    EXPECT_TRUE(s.moveBody().notCycled);

    // Cycling$ True (or any other value) is not the "wasn't cycled" gate.
    EXPECT_NE(parseLine("Event$ Moved | Destination$ Graveyard | Cycling$ True | ValidCard$ Card.Creature | "
                        "ReplaceWith$ Exile")
                  .kind,
              ReplacementSpec::MoveBodyLine);
}

TEST(ReplacementMovedExile, AnEffectHeldLineFromTheCommandZoneIsRead)
{
    // Yawgmoth's Will style: the SVar line is held by an Effect; the Command zone only says where its source sits.
    const ReplacementSpec s =
        parseLine("Event$ Moved | ActiveZones$ Command | Destination$ Graveyard | ValidCard$ Card.!token+YouOwn | "
                  "ReplaceWith$ Exile");
    EXPECT_EQ(s.kind, ReplacementSpec::MoveBodyLine) << s.moveBody().reasons.join(",").toStdString();
}

TEST(ReplacementMovedExile, AFollowUpLinkIsReadWithTheMovedCardAsRemembered)
{
    // S2a1: the body's second link runs after the move; ReplacedCard is the moved card (Remembered) there.
    CardFace f;
    f.replacements.append(
        ScriptAbility::parse("Event$ Moved | Destination$ Graveyard | ValidCard$ Card.Self | ReplaceWith$ X"));
    f.svars.insert("X", "DB$ ChangeZone | Defined$ ReplacedCard | Origin$ All | Destination$ Exile | "
                        "RememberChanged$ True | SubAbility$ Delay");
    f.svars.insert("Delay", "DB$ DelayedTrigger | Mode$ Phase | Phase$ End of Turn | Execute$ Back | "
                            "RememberObjects$ ReplacedCard");
    f.svars.insert("Back", "DB$ ChangeZone | Defined$ Remembered | Origin$ Exile | Destination$ Battlefield");
    const ReplacementSpec s = ReplacementSpec::parse(f, f.replacements[0]);
    EXPECT_EQ(s.kind, ReplacementSpec::MoveBodyLine) << s.moveBody().reasons.join(",").toStdString();
    EXPECT_TRUE(s.moveBody().rememberChanged);
    EXPECT_TRUE(s.moveBody().hasFollowUp());
    EXPECT_EQ(s.moveBody().followUpSvar, QStringLiteral("Delay"));
}

TEST(ReplacementMovedExile, FollowUpsTheBodyPlannerCannotRunStayRefused)
{
    const auto kind = [](const QString &sub) {
        CardFace f;
        f.replacements.append(
            ScriptAbility::parse("Event$ Moved | Destination$ Graveyard | ValidCard$ Card.Self | ReplaceWith$ X"));
        f.svars.insert("X", "DB$ ChangeZone | Defined$ ReplacedCard | Destination$ Exile | SubAbility$ Next");
        f.svars.insert("Next", sub);
        return ReplacementSpec::parse(f, f.replacements[0]).kind;
    };
    // No handler for Draw, no such link, a loop, and a target of its own.
    EXPECT_NE(kind("DB$ Draw | NumCards$ 1"), ReplacementSpec::MoveBodyLine);
    EXPECT_NE(kind("DB$ Missing"), ReplacementSpec::MoveBodyLine);
    EXPECT_NE(kind("DB$ Token | TokenScript$ x | SubAbility$ Next"), ReplacementSpec::MoveBodyLine);
    EXPECT_NE(kind("DB$ Token | TokenScript$ x | ValidTgts$ Creature"), ReplacementSpec::MoveBodyLine);
    // automated by #2116: a GainLife follow-up is planned by the replacement body planner.
    EXPECT_EQ(kind("DB$ GainLife | LifeAmount$ 2"), ReplacementSpec::MoveBodyLine);
}

TEST(ReplacementMovedExile, UnsupportedMoveBodiesStayRefused)
{
    const auto kind = [](const QString &line, const QString &svar) { return parseLine(line, svar).kind; };
    const QString base = "Event$ Moved | Destination$ Graveyard | ValidCard$ Card.Self | ReplaceWith$ X";

    // A body with another link, or another API, is not a plain move.
    EXPECT_NE(kind(base, "DB$ ChangeZone | Defined$ ReplacedCard | Destination$ Exile | SubAbility$ DBGain"),
              ReplacementSpec::MoveBodyLine);
    EXPECT_NE(kind(base, "DB$ ChooseCard | Defined$ ReplacedCard"), ReplacementSpec::MoveBodyLine);
    EXPECT_NE(kind(base, "DB$ ChangeZone | Defined$ ReplacedCard | Destination$ Hand"), ReplacementSpec::MoveBodyLine);
    // RememberChanged without a follow-up is not a move body.
    EXPECT_NE(kind(base, "DB$ ChangeZone | Defined$ ReplacedCard | Destination$ Exile | RememberChanged$ True"),
              ReplacementSpec::MoveBodyLine);
    // Shuffling into exile, or a position for exile, makes no sense.
    EXPECT_NE(kind(base, "DB$ ChangeZone | Defined$ ReplacedCard | Destination$ Exile | Shuffle$ True"),
              ReplacementSpec::MoveBodyLine);
    EXPECT_NE(kind(base, "DB$ ChangeZone | Defined$ ReplacedCard | Destination$ Exile | LibraryPosition$ -1"),
              ReplacementSpec::MoveBodyLine);
    // The card must be the replaced one.
    EXPECT_NE(kind(base, "DB$ ChangeZone | Defined$ Self | Destination$ Exile"), ReplacementSpec::MoveBodyLine);
    // Other line parameters the server does not read.
    EXPECT_NE(kind("Event$ Moved | Destination$ Graveyard | ValidCard$ Card.Self | Fizzle$ False | ReplaceWith$ X",
                   "DB$ ChangeZone | Defined$ ReplacedCard | Destination$ Exile"),
              ReplacementSpec::MoveBodyLine);
    EXPECT_NE(kind("Event$ Moved | ActiveZones$ Graveyard | Destination$ Graveyard | ValidCard$ Card.Self | "
                   "ReplaceWith$ X",
                   "DB$ ChangeZone | Defined$ ReplacedCard | Destination$ Exile"),
              ReplacementSpec::MoveBodyLine);
    // An entering card sent to the graveyard instead is not a move body. (Entering exiled instead, Containment
    // Priest style, is automated by #1972; see T5ReplMovedRedirect.EnteringCreatureIsExiledInstead.)
    EXPECT_NE(kind("Event$ Moved | ActiveZones$ Battlefield | Destination$ Battlefield | "
                   "ValidCard$ Creature.!token+!wasCast | ReplaceWith$ X",
                   "DB$ ChangeZone | Hidden$ True | Origin$ All | Destination$ Graveyard | Defined$ ReplacedCard"),
              ReplacementSpec::MoveBodyLine);
    EXPECT_EQ(kind("Event$ Moved | ActiveZones$ Battlefield | Destination$ Battlefield | "
                   "ValidCard$ Creature.!token+!wasCast | ReplaceWith$ X",
                   "DB$ ChangeZone | Hidden$ True | Origin$ All | Destination$ Exile | Defined$ ReplacedCard"),
              ReplacementSpec::MoveBodyLine);
}
