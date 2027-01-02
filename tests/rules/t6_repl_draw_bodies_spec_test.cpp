// T6-REPL-DRAW-BODIES: second pass over the Draw run-chain allow-list. Each case quotes the shape a
// real Forge card uses (the SVar names are the cards' own), with made-up card text around it.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/replacement_spec.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
struct Line
{
    CardFace face;
    ReplacementSpec spec;
};

Line line(const QString &text, const QStringList &svars = {})
{
    Line out;
    out.face = CardScript::parse(QStringLiteral("Name:Test\nManaCost:1\nTypes:Enchantment\n") + text).faces[0];
    for (const QString &svar : svars) {
        const int colon = svar.indexOf(QLatin1Char(':'));
        out.face.svars.insert(svar.left(colon), svar.mid(colon + 1));
    }
    out.spec = ReplacementSpec::parse(out.face, out.face.replacements[0]);
    return out;
}

bool bodySupported(const QString &lineText, const QStringList &svars)
{
    const Line l = line(lineText, svars);
    return l.spec.bodySupported(l.face);
}

const QString kDrawLine = QStringLiteral("R:Event$ Draw | ActiveZones$ Battlefield | ValidPlayer$ You | ");
} // namespace

// Archmage Ascension: "as long as CARDNAME has six or more quest counters, if you would draw a card, you may
// instead search your library for a card". The board gate is not the empty-library check, so it is kept as a
// static condition the draw gate measures.
TEST(T6ReplDrawBodies, DrawLineWithABoardGateIsSupported)
{
    const Line tutor = line(kDrawLine + QStringLiteral("ReplaceWith$ Tutor | IsPresent$ Card.Self+counters_GE6_QUEST | "
                                                       "Optional$ True"),
                            {QStringLiteral("Tutor:DB$ ChangeZone | Origin$ Library | Destination$ Hand")});
    ASSERT_TRUE(tutor.spec.runChain() != nullptr);
    EXPECT_TRUE(tutor.spec.runChain()->condition.conditional);
    EXPECT_TRUE(tutor.spec.bodySupported(tutor.face));
}

// The gate is read from the holder's board, so a selector the condition code cannot measure keeps it manual.
TEST(T6ReplDrawBodies, DrawLineWithAnUnmeasurableGateStaysManual)
{
    const Line unreadable =
        line(kDrawLine + QStringLiteral("ReplaceWith$ AddLife | CheckSVar$ X | SVarCompare$ GE1"),
             {QStringLiteral("AddLife:DB$ GainLife | LifeAmount$ 3"), QStringLiteral("X:Count$NoSuchThing")});
    EXPECT_FALSE(unreadable.spec.bodySupported(unreadable.face));
}

// A bare `Card.YouOwn` is not a board gate: without its zone and compare it may be a malformed empty-library
// check, so it stays manual (replacement_spec_test pins the same rule).
TEST(T6ReplDrawBodies, BareOwnedCardPresenceStaysManual)
{
    const Line bare = line(kDrawLine + QStringLiteral("IsPresent$ Card.YouOwn | ReplaceWith$ AddLife"),
                           {QStringLiteral("AddLife:DB$ GainLife | LifeAmount$ 3")});
    EXPECT_FALSE(bare.spec.runChain() != nullptr);
    EXPECT_FALSE(bare.spec.bodySupported(bare.face));
}

// The empty-library check keeps its own path (the draw gate defers it while the library may run out).
TEST(T6ReplDrawBodies, EmptyLibraryGateStillReadsTheDrawGateForm)
{
    const Line empty = line(kDrawLine + QStringLiteral("IsPresent$ Card.YouOwn | PresentZone$ Library | "
                                                       "PresentCompare$ EQ0 | ReplaceWith$ AddLife"),
                            {QStringLiteral("AddLife:DB$ GainLife | LifeAmount$ 3")});
    EXPECT_TRUE(empty.spec.bodySupported(empty.face));
    EXPECT_FALSE(empty.spec.runChain()->condition.conditional);
}

// Eruth, Tormented Prophet: the exile remembers the cards for the Effect that lets them be played.
TEST(T6ReplDrawBodies, DigRememberingIntoAnEffectStaysManual)
{
    EXPECT_FALSE(bodySupported(kDrawLine + QStringLiteral("ReplaceWith$ ExileTwo"),
                               {QStringLiteral("ExileTwo:DB$ Dig | Defined$ You | DigNum$ 2 | ChangeNum$ All | "
                                               "DestinationZone$ Exile | RememberChanged$ True | "
                                               "SubAbility$ DBEffect"),
                                QStringLiteral("DBEffect:DB$ Effect | RememberObjects$ RememberedCard | "
                                               "StaticAbilities$ Play | SubAbility$ DBCleanup | "
                                               "ForgetOnMoved$ Exile"),
                                QStringLiteral("Play:Mode$ Continuous | MayPlay$ True | Affected$ "
                                               "Card.IsRemembered | AffectedZone$ Exile"),
                                QStringLiteral("DBCleanup:DB$ Cleanup | ClearRemembered$ True")}));
}
