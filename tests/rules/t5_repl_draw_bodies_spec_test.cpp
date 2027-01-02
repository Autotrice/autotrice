// T5b-REPL-DRAW-BODIES: the Draw run-chain allow-list and the `Defined$` player words a replacement body names.
// Scripts are made-up cards unless a real card's line and body are quoted.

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

TEST(T5ReplDrawBodies, PreventLineSkipsTheDraw)
{
    // Living Conundrum: once the library is empty, the draw is skipped instead.
    const Line skip = line(QStringLiteral("R:Event$ Draw | ActiveZones$ Battlefield | ValidPlayer$ You | "
                                          "IsPresent$ Card.YouOwn | PresentZone$ Library | PresentCompare$ EQ0 | "
                                          "Prevent$ True"));
    EXPECT_EQ(skip.spec.kind, ReplacementSpec::DrawAmountLine);
    EXPECT_TRUE(skip.spec.drawAmount().prevent);
    EXPECT_TRUE(skip.spec.isApplied());
    EXPECT_FALSE(checkSupport(skip.face).vetoedByReplacement);

    // Possessed Portal: any player's draw is skipped.
    const Line any = line(QStringLiteral("R:Event$ Draw | ActiveZones$ Battlefield | ValidPlayer$ Player | "
                                         "Prevent$ True"));
    EXPECT_TRUE(any.spec.drawAmount().prevent);
    EXPECT_FALSE(checkSupport(any.face).vetoedByReplacement);
}

TEST(T5ReplDrawBodies, OptionalPreventIsKeptForTheMayPrompt)
{
    // Obstinate Familiar: "you may skip that draw" is asked by the draw gate, so the line is read (t8-339).
    const Line may = line(QStringLiteral("R:Event$ Draw | ActiveZones$ Battlefield | ValidPlayer$ You | "
                                         "Optional$ True | Prevent$ True"));
    EXPECT_TRUE(may.spec.drawAmount().prevent);
    EXPECT_TRUE(may.spec.drawAmount().optional);
    EXPECT_FALSE(checkSupport(may.face).vetoedByReplacement);

    // A condition the draw gate cannot measure.
    const Line present = line(QStringLiteral("R:Event$ Draw | ActiveZones$ Battlefield | ValidPlayer$ You | "
                                             "IsPresent$ Creature.YouCtrl | Prevent$ True"));
    EXPECT_FALSE(present.spec.drawAmount().prevent);
    EXPECT_TRUE(checkSupport(present.face).vetoedByReplacement);
}

TEST(T5ReplDrawBodies, PutCounterBodiesAreSupported)
{
    // Ormos, Archive Keeper: an empty library turns the draw into five +1/+1 counters on the holder.
    EXPECT_TRUE(bodySupported(kDrawLine + QStringLiteral("IsPresent$ Card.YouOwn | PresentZone$ Library | "
                                                         "PresentCompare$ EQ0 | ReplaceWith$ AddCounters"),
                              {QStringLiteral("AddCounters:DB$ PutCounter | CounterType$ P1P1 | CounterNum$ 5 | "
                                              "Defined$ Self")}));
    // Pursuit of Knowledge: may put a study counter on the holder instead.
    EXPECT_TRUE(bodySupported(kDrawLine + QStringLiteral("Optional$ True | ReplaceWith$ Counter"),
                              {QStringLiteral("Counter:DB$ PutCounter | Defined$ Self | CounterNum$ 1 | "
                                              "CounterType$ STUDY")}));
}

TEST(T5ReplDrawBodies, TokenBodyIsSupported)
{
    // Hullbreacher: an opponent's draw makes a Treasure for the holder.
    EXPECT_TRUE(bodySupported(QStringLiteral("R:Event$ Draw | ActiveZones$ Battlefield | ValidPlayer$ Opponent | "
                                             "NotFirstCardInDrawStep$ True | ReplaceWith$ RepTreasure"),
                              {QStringLiteral("RepTreasure:DB$ Token | TokenScript$ c_a_treasure_sac")}));
}

TEST(T5ReplDrawBodies, ChangeZoneBodiesAreSupported)
{
    // Asmodeus the Archfiend: the draw exiles the top card face down instead.
    EXPECT_TRUE(bodySupported(kDrawLine + QStringLiteral("ReplaceWith$ ExileTop"),
                              {QStringLiteral("ExileTop:DB$ ChangeZone | Defined$ TopOfLibrary | Origin$ Library | "
                                              "Destination$ Exile | ExileFaceDown$ True")}));
    // Archmage Ascension: search the library for a card.
    EXPECT_TRUE(bodySupported(kDrawLine + QStringLiteral("ReplaceWith$ Tutor"),
                              {QStringLiteral("Tutor:DB$ ChangeZone | Origin$ Library | Destination$ Hand")}));
    // An API the draw body does not plan keeps the line manual.
    EXPECT_FALSE(bodySupported(kDrawLine + QStringLiteral("ReplaceWith$ Eff"),
                               {QStringLiteral("Eff:DB$ Effect | StaticAbilities$ X")}));
}

TEST(T5ReplDrawBodies, DigBodyNamesTheReplacedPlayer)
{
    // Uba Mask: any player's draw exiles that card face up instead.
    EXPECT_TRUE(bodySupported(QStringLiteral("R:Event$ Draw | ActiveZones$ Battlefield | ValidPlayer$ Player | "
                                             "ReplaceWith$ ExileTop"),
                              {QStringLiteral("ExileTop:DB$ Dig | Defined$ ReplacedPlayer | DigNum$ 1 | ChangeNum$ "
                                              "All | DestinationZone$ Exile | NoReveal$ True")}));
}

TEST(T5ReplDrawBodies, DrawBodyNamesPlayersBeyondYouAndReplacedPlayer)
{
    // The draw gate's own DrawBody reads You / ReplacedPlayer (and both); the chain path reads the rest.
    EXPECT_TRUE(bodySupported(kDrawLine + QStringLiteral("ReplaceWith$ EachDraws"),
                              {QStringLiteral("EachDraws:DB$ Draw | Defined$ Player | NumCards$ 1")}));
    EXPECT_TRUE(bodySupported(kDrawLine + QStringLiteral("ReplaceWith$ OppDraws"),
                              {QStringLiteral("OppDraws:DB$ Draw | Defined$ Opponent | NumCards$ 1")}));
    EXPECT_TRUE(bodySupported(kDrawLine + QStringLiteral("ReplaceWith$ TargetDraws"),
                              {QStringLiteral("TargetDraws:DB$ Draw | Defined$ ReplacedTarget | NumCards$ 1")}));
    // A player word nobody can resolve in a replacement body keeps it manual.
    EXPECT_FALSE(bodySupported(kDrawLine + QStringLiteral("ReplaceWith$ ChosenDraws"),
                               {QStringLiteral("ChosenDraws:DB$ Draw | Defined$ Player.Chosen | NumCards$ 1")}));
}

TEST(T5ReplDrawBodies, ConditionalOrUnplannedBodiesStayManual)
{
    // Chains of Mephistopheles: the follow-up links read what the discard remembered, which is only known at resolve.
    EXPECT_FALSE(bodySupported(QStringLiteral("R:Event$ Draw | ActiveZones$ Battlefield | ValidPlayer$ Player | "
                                              "NotFirstCardInDrawStep$ True | ReplaceWith$ DiscardOne"),
                               {QStringLiteral("DiscardOne:DB$ Discard | Defined$ ReplacedPlayer | Mandatory$ True | "
                                               "NumCards$ 1 | Mode$ TgtChoose | RememberDiscarded$ True | "
                                               "SubAbility$ DBDraw"),
                                QStringLiteral("DBDraw:DB$ Draw | Defined$ ReplacedPlayer | ConditionDefined$ "
                                               "Remembered | ConditionPresent$ Card | ConditionCompare$ GE1 | "
                                               "NumCards$ 1 | SubAbility$ MillOne"),
                                QStringLiteral("MillOne:DB$ Mill | NumCards$ 1 | Defined$ ReplacedPlayer | "
                                               "ConditionDefined$ Remembered | ConditionPresent$ Card | "
                                               "ConditionCompare$ EQ0 | SubAbility$ DBCleanup"),
                                QStringLiteral("DBCleanup:DB$ Cleanup | ClearRemembered$ True")}));
    // A link with a target of its own is not planned by a replacement body.
    EXPECT_FALSE(bodySupported(kDrawLine + QStringLiteral("ReplaceWith$ Target"),
                               {QStringLiteral("Target:DB$ Draw | ValidTgts$ Player | NumCards$ 1")}));
}

TEST(T5ReplDrawBodies, ReturnOrLoseTheGameBodyIsSupported)
{
    // Out of the Tombs: a creature comes back instead of the draw; when none did, you lose the game.
    EXPECT_TRUE(bodySupported(kDrawLine + QStringLiteral("IsPresent$ Card.YouOwn | PresentZone$ Library | "
                                                         "PresentCompare$ EQ0 | ReplaceWith$ Reanimate"),
                              {QStringLiteral("Reanimate:DB$ ChangeZone | Origin$ Graveyard | Destination$ "
                                              "Battlefield | ChangeType$ Creature.YouOwn | ChangeNum$ 1 | "
                                              "Mandatory$ True | Hidden$ True | RememberChanged$ True | "
                                              "SubAbility$ DBLoseGame"),
                               QStringLiteral("DBLoseGame:DB$ LosesGame | Defined$ You | ConditionDefined$ "
                                              "Remembered | ConditionPresent$ Card | ConditionCompare$ EQ0 | "
                                              "SubAbility$ DBCleanup"),
                               QStringLiteral("DBCleanup:DB$ Cleanup | ClearRemembered$ True")}));
}
