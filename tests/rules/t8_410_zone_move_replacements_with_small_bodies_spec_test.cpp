// T8-410: Zone-move replacements with small bodies. A Moved line whose ReplaceWith$ body is a plain
// `DB$ ChangeZone | Defined$ ReplacedCard` that only re-buckets the moved card is the card's own zone-move
// replacement. The subject `Card.CastSa Spell.MayPlaySource` names a spell cast through a play permission, which
// the move verdict judges against the cast's sources (CAST-VIA-MAYPLAY): it is not a card selector.
// The scripts here are made-up cards shaped like the real ones (Bösium Strip and friends).

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/replacement_spec.h>

using namespace rules;

namespace
{
ReplacementSpec parseLine(const QString &line, const QString &extra = QString())
{
    const QString text = QStringLiteral("Name:Test\nTypes:Creature\n") + line + QLatin1Char('\n') + extra;
    const CardFace face = CardScript::parse(text).faces[0];
    return ReplacementSpec::parse(face, face.replacements[0]);
}

const char *kMayPlayExileLine =
    "R:Event$ Moved | ValidLKI$ Card.CastSa Spell.MayPlaySource | Origin$ Stack | Destination$ Graveyard | "
    "ReplaceWith$ MoveExile";
const char *kMayPlayExileBody =
    "SVar:MoveExile:DB$ ChangeZone | Defined$ ReplacedCard | Origin$ Stack | Destination$ Exile";
} // namespace

TEST(T8410ZoneMoveReplacements, CastViaMayPlaySubjectIsRead)
{
    // Bösium Strip, Eelectrocute, Glimpse the Cosmos, Jaya Ballard: "if a spell cast this way would be put into a
    // graveyard this turn, exile it instead."
    const ReplacementSpec s = parseLine(kMayPlayExileLine, kMayPlayExileBody);
    EXPECT_EQ(s.kind, ReplacementSpec::MoveBodyLine);
    EXPECT_TRUE(s.isApplied());
    EXPECT_TRUE(s.moveBody.present);
    EXPECT_TRUE(s.moveBody.supported());
    EXPECT_TRUE(s.moveBody.castMayPlay);
    EXPECT_EQ(s.moveBody.newDestination, QLatin1String("Exile"));
}

TEST(T8410ZoneMoveReplacements, CastViaMayPlaySubjectReadsALibraryDestination)
{
    // Quintorius, Loremaster: the resolving spell is put on the bottom of its owner's library instead.
    const ReplacementSpec s =
        parseLine("R:Event$ Moved | ValidLKI$ Card.CastSa Spell.MayPlaySource | Origin$ Stack | Destination$ "
                  "Graveyard | ReplaceWith$ MoveLibrary",
                  "SVar:MoveLibrary:DB$ ChangeZone | Defined$ ReplacedCard | Origin$ Stack | Destination$ Library | "
                  "LibraryPosition$ -1");
    EXPECT_EQ(s.kind, ReplacementSpec::MoveBodyLine);
    EXPECT_TRUE(s.isApplied());
    EXPECT_TRUE(s.moveBody.castMayPlay);
    EXPECT_EQ(s.moveBody.newDestination, QLatin1String("Library"));
    EXPECT_EQ(s.moveBody.libraryPosition, -1);
}

TEST(T8410ZoneMoveReplacements, CastViaMayPlaySubjectStaysManualForOtherEventShapes)
{
    // The subject is not a selector: a move prevention (Kunoros) and a plain graveyard redirect must not read it.
    EXPECT_EQ(parseLine("R:Event$ Moved | ValidLKI$ Card.CastSa Spell.MayPlaySource | Origin$ Stack | Destination$ "
                        "Graveyard | Prevent$ True | Layer$ CantHappen")
                  .kind,
              ReplacementSpec::Unsupported);
    const ReplacementSpec redirect =
        parseLine("R:Event$ Moved | ValidCard$ Card.CastSa Spell.MayPlaySource | Destination$ Graveyard | "
                  "ReplaceWith$ MoveExile",
                  kMayPlayExileBody);
    EXPECT_EQ(redirect.kind, ReplacementSpec::Unsupported);
    EXPECT_FALSE(redirect.isApplied());
}

TEST(T8410ZoneMoveReplacements, CastViaMayPlaySubjectReadsOtherCardPropertiesBesidesTheCast)
{
    // Jaya Ballard: the line lives on an Effect in the command zone (`EffectZone$ Command`).
    const ReplacementSpec s =
        parseLine("R:Event$ Moved | EffectZone$ Command | ValidLKI$ Card.CastSa Spell.MayPlaySource | Origin$ Stack | "
                  "Destination$ Graveyard | ReplaceWith$ JayaMoveExile",
                  "SVar:JayaMoveExile:DB$ ChangeZone | Defined$ ReplacedCard | Origin$ Stack | Destination$ Exile");
    EXPECT_EQ(s.kind, ReplacementSpec::MoveBodyLine);
    EXPECT_TRUE(s.isApplied());
    EXPECT_TRUE(s.moveBody.castMayPlay);
}

TEST(T8410ZoneMoveReplacements, DamagedBySubjectsStayManual)
{
    // Etching of Kumano: "if a creature dealt damage this turn by a source you controlled would die, exile it
    // instead." The `DamagedByCard ...; Emblem ...` subject pair is not read by a Moved line yet.
    const ReplacementSpec s =
        parseLine("R:Event$ Moved | ValidLKI$ Creature.DamagedByCard.YouCtrl;Emblem.YouCtrl | Destination$ Graveyard | "
                  "ReplaceWith$ DBExile | ActiveZones$ Battlefield",
                  "SVar:DBExile:DB$ ChangeZone | Defined$ ReplacedCard | Origin$ Battlefield | Destination$ Exile");
    EXPECT_EQ(s.kind, ReplacementSpec::Unsupported);
    EXPECT_FALSE(s.isApplied());
}

TEST(T8410ZoneMoveReplacements, CastViaMayPlaySubjectReadsRememberedBesideTheCast)
{
    // Intrepid Paleontologist shape: `Card.IsRemembered+CastSa Spell.MayPlaySource` is the cast term plus a plain
    // selector property read by the general selector.
    const ReplacementSpec s =
        parseLine("R:Event$ Moved | EffectZone$ Command | ValidLKI$ Card.IsRemembered+CastSa Spell.MayPlaySource | "
                  "Destination$ Graveyard | ReplaceWith$ MoveExile",
                  kMayPlayExileBody);
    EXPECT_EQ(s.kind, ReplacementSpec::MoveBodyLine);
    EXPECT_TRUE(s.isApplied());
    EXPECT_TRUE(s.moveBody.castMayPlay);
}

TEST(T8410ZoneMoveReplacements, DiscardOrGraveyardLineIsAnEnterPrompt)
{
    // Mox Diamond: "you may discard a land card instead; if you do, put it onto the battlefield, else graveyard".
    const ReplacementSpec s =
        parseLine("R:Event$ Moved | Destination$ Battlefield | ValidCard$ Card.Self | ReplaceWith$ PayBeforeETB",
                  "SVar:PayBeforeETB:DB$ Discard | DiscardValid$ Land | Mode$ TgtChoose | RememberDiscarded$ True | "
                  "Optional$ True | AILogic$ Always | SubAbility$ ToGrave\n"
                  "SVar:ToGrave:DB$ ChangeZone | Origin$ All | Destination$ Graveyard | Defined$ ReplacedCard | "
                  "ConditionCheckSVar$ X | ConditionSVarCompare$ EQ0 | SubAbility$ ToField\n"
                  "SVar:ToField:DB$ ChangeZone | Origin$ All | Destination$ Battlefield | Defined$ ReplacedCard | "
                  "ConditionCheckSVar$ X | ConditionSVarCompare$ EQ1 | SubAbility$ DBCleanup\n"
                  "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"
                  "SVar:X:Remembered$Amount");
    ASSERT_EQ(s.kind, ReplacementSpec::EnterPromptLine);
    EXPECT_EQ(s.enterPrompt.kind, ReplacementSpec::EnterPrompt::Kind::PayBefore);
    EXPECT_TRUE(s.enterPrompt.reasons.isEmpty());
    EXPECT_TRUE(s.enterPrompt.payDiscard);
    EXPECT_EQ(s.enterPrompt.paySelector, QString("Land"));
    EXPECT_EQ(s.enterPrompt.payAmount, 1);
}

TEST(T8410ZoneMoveReplacements, AnyNumberDiscardIsNotAPayBeforePrompt)
{
    const ReplacementSpec s = parseLine(
        "R:Event$ Moved | Destination$ Battlefield | ValidCard$ Card.Self | ReplaceWith$ D",
        "SVar:D:DB$ Discard | DiscardValid$ Creature | AnyNumber$ True | Optional$ True | Mode$ TgtChoose | "
        "RememberDiscarded$ True | SubAbility$ ToGrave\nSVar:ToGrave:DB$ ChangeZone | Origin$ All | Destination$ "
        "Graveyard | Defined$ ReplacedCard");
    EXPECT_NE(s.enterPrompt.kind, ReplacementSpec::EnterPrompt::Kind::PayBefore);
}

TEST(T8410ZoneMoveReplacements, EnterLoseLifeLineIsRead)
{
    const ReplacementSpec s =
        parseLine("R:Event$ Moved | ValidCard$ Card.Self | Destination$ Battlefield | ReplaceWith$ LoseLife | "
                  "ReplacementResult$ Updated",
                  "SVar:LoseLife:DB$ LoseLife | LifeAmount$ LifeTotal\nSVar:LifeTotal:Count$YourLifeTotal");
    EXPECT_EQ(s.kind, ReplacementSpec::EnterLoseLifeLine);
    EXPECT_TRUE(s.isApplied());
    EXPECT_TRUE(s.enterLoseLife.allLife);
    // A target other than the controller, or an unreadable amount, stays manual.
    EXPECT_EQ(parseLine("R:Event$ Moved | ValidCard$ Card.Self | Destination$ Battlefield | ReplaceWith$ L",
                        "SVar:L:DB$ LoseLife | LifeAmount$ X | Defined$ Opponent\nSVar:X:Count$YourLifeTotal")
                  .kind,
              ReplacementSpec::Unsupported);
}
