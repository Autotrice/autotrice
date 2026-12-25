// t8-246: trigger parameters, smaller keys (part 1): the ChangesZone keys Adamant$, CheckSVar$ (over the controller's
// library) and ConditionYouCastThisTurn$ are read as the shared intervening-if gate; the keys this part cannot judge
// (CheckOnTriggeredCard$, BecomeMonarch's BeginTurn$, BecomesTargetOnce's Random$) keep their reasons. Scripts are
// made-up cards in Forge syntax; no card names are branched on.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/count_expr.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/trigger_spec.h>

using namespace rules;

namespace
{

TriggerSpec parseTrigger(const char *line)
{
    return TriggerSpec::parse(ScriptAbility::parse(QString::fromUtf8(line)));
}

bool hasModeReason(const TriggerSpec &spec, const QString &key)
{
    return spec.unsupported.contains(QStringLiteral("trigger-param:") + spec.mode + QLatin1Char('.') + key);
}

QString joined(const QStringList &reasons)
{
    return reasons.join(QLatin1Char(','));
}

/// One made-up card with one T: line and the SVars that give its counts.
CardFace faceOf(const QString &triggerLine, const QMap<QString, QString> &svars)
{
    QString text = QStringLiteral("Name:Test\nManaCost:R\nTypes:Creature Human\nPT:2/2\nT:") + triggerLine +
                   QStringLiteral(" | TriggerDescription$ x\n");
    for (auto it = svars.constBegin(); it != svars.constEnd(); ++it) {
        text += QStringLiteral("SVar:") + it.key() + QLatin1Char(':') + it.value() + QLatin1Char('\n');
    }
    return CardScript::parse(text).faces[0];
}

} // namespace

// Clockwork Servant: `Adamant$ Any` on an entering trigger is "at least three mana of one colour was spent".
TEST(T8246TriggerParameters, AdamantAnyIsReadAsAManaCount)
{
    const TriggerSpec spec = parseTrigger(
        "Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Adamant$ Any | "
        "Execute$ TrigDraw");
    EXPECT_TRUE(spec.gate.hasSVarCheck);
    EXPECT_EQ(spec.gate.svarName, QStringLiteral("Count$Adamant.Any.1.0"));
    EXPECT_EQ(spec.gate.svarCompare.op, ConditionCompare::EQ);
    EXPECT_EQ(spec.gate.svarCompare.value, 1);
    EXPECT_FALSE(hasModeReason(spec, QStringLiteral("Adamant"))) << joined(spec.unsupported).toStdString();
}

// The count is 1 when some one colour was spent three times, and 0 otherwise (two of each is no adamant).
TEST(T8246TriggerParameters, AdamantAnyCountsOneColour)
{
    const CountExpr expr = CountExpr::parseAmount(QStringLiteral("Count$Adamant.Any.1.0"), {});
    ASSERT_TRUE(expr.isSupported());
    BoardView board;
    board.manaSpent = QList<int>{0, 0, 0, 3, 0, 0}; // W U B R G C: three red
    EXPECT_EQ(expr.evaluate(board), std::optional<int>(1));
    board.manaSpent = QList<int>{2, 2, 2, 2, 2, 0}; // two of every colour
    EXPECT_EQ(expr.evaluate(board), std::optional<int>(0));
    board.manaSpent = QList<int>{0, 0, 0, 0, 3, 0}; // three green
    EXPECT_EQ(expr.evaluate(board), std::optional<int>(1));
    // No record of the mana spent (a permanent put onto the battlefield): the amount stays unknown.
    board.manaSpent.reset();
    EXPECT_EQ(expr.evaluate(board), std::nullopt);
}

// Frenzied Geistblaster / Inquisitor Captain: `CheckSVar$ X` counts cards in the graveyard, hand AND library. The
// server may look in the controller's own library for a trigger gate, so that is not a blocker.
TEST(T8246TriggerParameters, CheckSVarOverTheLibraryIsMeasured)
{
    const CardFace face = faceOf(
        QStringLiteral("Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | "
                       "CheckSVar$ X | SVarCompare$ GE20 | Execute$ TrigDraw"),
        {{QStringLiteral("X"), QStringLiteral("Count$ValidGraveyard,Library,Hand Instant.YouOwn,Sorcery.YouOwn")},
         {QStringLiteral("TrigDraw"), QStringLiteral("DB$ Draw | NumCards$ 1")}});
    ASSERT_EQ(face.triggers.size(), 1);
    // The server lists the controller's library exactly for a count that looks inside it.
    EXPECT_TRUE(CountExpr::parseAmount(QStringLiteral("X"), face.svars).usesLibraryCards());
    const QStringList reasons = checkTriggerLine(face, face.triggers[0]);
    EXPECT_TRUE(reasons.isEmpty()) << joined(reasons).toStdString();
}

// The gate still refuses a count it cannot measure where the offer is made (a TriggeredPlayer$ count outside a
// Phase trigger).
TEST(T8246TriggerParameters, UnmeasurableCheckSVarKeepsItsReason)
{
    const CardFace face =
        faceOf(QStringLiteral("Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | "
                              "CheckSVar$ X | SVarCompare$ GE1 | Execute$ TrigDraw"),
               {{QStringLiteral("X"), QStringLiteral("TriggeredPlayer$CardsInHand")},
                {QStringLiteral("TrigDraw"), QStringLiteral("DB$ Draw | NumCards$ 1")}});
    ASSERT_EQ(face.triggers.size(), 1);
    const QStringList reasons = checkTriggerLine(face, face.triggers[0]);
    EXPECT_TRUE(reasons.contains(QStringLiteral("trigger-param:ChangesZone.CheckSVar")))
        << joined(reasons).toStdString();
}

// Codespell Cleric: `ConditionYouCastThisTurn$ EQ2` is "the second spell you cast this turn", the turn-history count
// of your casts.
TEST(T8246TriggerParameters, ConditionYouCastThisTurnIsReadAsYourSpellCount)
{
    const TriggerSpec spec =
        parseTrigger("Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | "
                     "ConditionYouCastThisTurn$ EQ2 | Execute$ TrigCounter");
    EXPECT_TRUE(spec.gate.hasSVarCheck);
    EXPECT_EQ(spec.gate.svarName, QStringLiteral("PlayerCountPropertyYou$SpellsCastThisTurn"));
    EXPECT_EQ(spec.gate.svarCompare.op, ConditionCompare::EQ);
    EXPECT_EQ(spec.gate.svarCompare.value, 2);
    EXPECT_FALSE(hasModeReason(spec, QStringLiteral("ConditionYouCastThisTurn")))
        << joined(spec.unsupported).toStdString();
    EXPECT_TRUE(CountExpr::parseAmount(spec.gate.svarName, {}).isSupported());
}

// A compare the gate cannot read keeps the reason (and the trigger manual).
TEST(T8246TriggerParameters, ConditionYouCastThisTurnBadCompareStaysManual)
{
    const TriggerSpec spec =
        parseTrigger("Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | "
                     "ConditionYouCastThisTurn$ Twice | Execute$ TrigCounter");
    EXPECT_FALSE(spec.gate.hasSVarCheck);
    EXPECT_TRUE(hasModeReason(spec, QStringLiteral("ConditionYouCastThisTurn")))
        << joined(spec.unsupported).toStdString();
}

// Knights of the Black Rose: `BeginTurn$ You` is read now (TurnHistory::monarchAtTurnStart); any other word keeps the
// reason.
TEST(T8246TriggerParameters, BecomeMonarchBeginTurnStaysManual)
{
    const TriggerSpec spec = parseTrigger(
        "Mode$ BecomeMonarch | ValidPlayer$ Opponent | BeginTurn$ Opponent | TriggerZones$ Battlefield | Execute$ X");
    EXPECT_TRUE(hasModeReason(spec, QStringLiteral("BeginTurn"))) << joined(spec.unsupported).toStdString();
}

// `Random$ True` on BecomesTargetOnce means the event happened at random, which the targeting event does not record,
// so the key keeps its reason.
TEST(T8246TriggerParameters, BecomesTargetOnceRandomStaysManual)
{
    const TriggerSpec spec = parseTrigger(
        "Mode$ BecomesTargetOnce | ValidTarget$ Card.Self | ValidSource$ Spell | Random$ True | Execute$ X");
    EXPECT_TRUE(hasModeReason(spec, QStringLiteral("Random"))) << joined(spec.unsupported).toStdString();
}

// CheckOnTriggeredCard$ counts on the triggered card, not the host. Only an entering card and one that left the
// battlefield are judged that way; a move between other zones keeps the reason.
TEST(T8246TriggerParameters, CheckOnTriggeredCardStaysManualForOtherMoves)
{
    const TriggerSpec spec =
        parseTrigger("Mode$ ChangesZone | Origin$ Graveyard | Destination$ Exile | ValidCard$ Card.Self | "
                     "CheckOnTriggeredCard$ X GE4 | Execute$ X");
    EXPECT_TRUE(hasModeReason(spec, QStringLiteral("CheckOnTriggeredCard"))) << joined(spec.unsupported).toStdString();
}
