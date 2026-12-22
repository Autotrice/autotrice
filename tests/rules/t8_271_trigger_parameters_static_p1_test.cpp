// T8-271 (part 1 of 3): Trigger parameters: Static. A `Static$ True` trigger resolves inside its event, without the
// stack, when its chain asks nothing. Part 1 reads the Drawn reveal-then-reflex chains (Primitive Etchings, Rowen),
// the TurnFaceUp and Shuffled events, and the Bookkeeping memory forms a Phase line runs (Storrev, Devkarin Lich).
// Made-up cards unless a real card's line is quoted.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/trigger_spec.h>

using namespace rules;

namespace
{

/// The support reasons of the one trigger on a face with the given SVars, each written `Name:DB$ Api | ...`.
QStringList reasonsFor(const QString &line, const QStringList &svars)
{
    CardFace face;
    face.triggers.append(ScriptAbility::parse(line));
    for (const QString &svar : svars) {
        const qsizetype colon = svar.indexOf(QLatin1Char(':'));
        face.svars.insert(svar.left(colon), svar.mid(colon + 1));
    }
    const FaceSupport support = checkSupport(face);
    return support.abilities.isEmpty() ? QStringList{"none"} : support.abilities[0].reasons;
}

bool runsStatic(const QString &line)
{
    return TriggerSpec::parse(ScriptAbility::parse(line)).staticRuns;
}

const QString kStaticReason = QStringLiteral("trigger-param:%1.Static");

// Primitive Etchings / Rowen, verbatim shape: reveal the drawn card, then a reflexive trigger on what was revealed.
const QString kDrawnReveal = QStringLiteral("Mode$ Drawn | ValidCard$ Card.YouOwn | Number$ 1 | Static$ True | "
                                           "ForReveal$ True | Execute$ DBReveal | TriggerZones$ Battlefield");
const QStringList kDrawnRevealChain{
    QStringLiteral("DBReveal:DB$ Reveal | Defined$ You | RevealDefined$ TriggeredCard | RememberRevealed$ True | "
                   "SubAbility$ DBTrigger"),
    QStringLiteral("DBTrigger:DB$ ImmediateTrigger | ConditionDefined$ Remembered | ConditionPresent$ Card.Creature+"
                   "YouCtrl | SubAbility$ DBCleanup | Execute$ TrigDraw"),
    QStringLiteral("TrigDraw:DB$ Draw"),
    QStringLiteral("DBCleanup:DB$ Cleanup | ClearRemembered$ True")};

// Oblivious Bookworm, verbatim shape: the turned-up card is kept as imprinted.
const QString kTurnFaceUp = QStringLiteral("Mode$ TurnFaceUp | ValidCard$ Permanent.inZoneBattlefield | ValidCause$ "
                                          "SpellAbility.YouCtrl | Execute$ TrigRemember | Static$ True");
const QStringList kImprintChain{QStringLiteral("TrigRemember:DB$ Bookkeeping | ImprintCards$ TriggeredCard")};

// Storrev, Devkarin Lich, verbatim shape: clear memory, then remember the graveyard cards at combat start.
const QString kPhaseBookkeeping = QStringLiteral("Mode$ Phase | Phase$ BeginCombat | Static$ True | ValidPlayer$ "
                                                "Player | TriggerZones$ Battlefield | Execute$ CleanupAndRemember");
const QStringList kRememberAllChain{
    QStringLiteral("CleanupAndRemember:DB$ Cleanup | ClearRemembered$ True | SubAbility$ RememberTargets"),
    QStringLiteral("RememberTargets:DB$ Bookkeeping | RememberZone$ Graveyard | RememberAll$ "
                   "Creature.YouOwn,Planeswalker.YouOwn")};

// Temporal Aperture's shuffle line is Effect-hosted; a plain Shuffled watcher runs a chain that asks nothing.
const QString kShuffled = QStringLiteral("Mode$ Shuffled | ValidPlayer$ You | Execute$ DBDraw | Static$ True");
const QStringList kShuffledChain{QStringLiteral("DBDraw:DB$ Draw | Defined$ You | NumCards$ 1")};

} // namespace

TEST(T8_271TriggerParametersStaticP1, DrawnRevealThenImmediateTriggerRuns)
{
    EXPECT_TRUE(runsStatic(kDrawnReveal));
    EXPECT_EQ(reasonsFor(kDrawnReveal, kDrawnRevealChain), QStringList{});
}

TEST(T8_271TriggerParametersStaticP1, DrawnBookkeepingNoteNumberStaysManual)
{
    // NoteNumber$ is not a memory form the resolve reads: the static reason stays.
    const QStringList reasons =
        reasonsFor(kDrawnReveal, {QStringLiteral("DBReveal:DB$ Bookkeeping | NoteNumber$ X")});
    EXPECT_TRUE(reasons.contains(kStaticReason.arg(QStringLiteral("Drawn")))) << reasons.join(",").toStdString();
}

TEST(T8_271TriggerParametersStaticP1, TurnFaceUpImprintRuns)
{
    EXPECT_TRUE(runsStatic(kTurnFaceUp));
    EXPECT_EQ(reasonsFor(kTurnFaceUp, kImprintChain), QStringList{});
}

TEST(T8_271TriggerParametersStaticP1, PhaseRememberAllRuns)
{
    EXPECT_TRUE(runsStatic(kPhaseBookkeeping));
    EXPECT_EQ(reasonsFor(kPhaseBookkeeping, kRememberAllChain), QStringList{});
}

TEST(T8_271TriggerParametersStaticP1, ShuffledChainRuns)
{
    EXPECT_TRUE(runsStatic(kShuffled));
    const QStringList reasons = reasonsFor(kShuffled, kShuffledChain);
    EXPECT_EQ(reasons, QStringList{}) << reasons.join(",").toStdString();
}
