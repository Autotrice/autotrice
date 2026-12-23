// t5b-flow-remembered-optional: a registered family's gate on what an earlier link of the same resolve remembered,
// plus the Optional and RepeatEach gate refusals that share this seam. Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QStringList reasonsOf(const char *ability, const char *extra = "")
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:SP$ ") + QString::fromLatin1(ability) +
                         QLatin1Char('\n') + QString::fromLatin1(extra);
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    return s.abilities.size() == 1 ? s.abilities[0].reasons : QStringList{QStringLiteral("no-ability")};
}

bool hasReason(const QStringList &reasons, const QString &prefix)
{
    for (const QString &reason : reasons) {
        if (reason.startsWith(prefix)) {
            return true;
        }
    }
    return false;
}

// A Discard that remembers the cards it takes, then a registered family gated on a count of them.
const char *kRememberThenGate =
    "Discard | Mode$ TgtChoose | NumCards$ 2 | Defined$ You | RememberDiscarded$ True | SubAbility$ DBInv";
} // namespace

// --- a planned remembered set is read when the guard's step is reached
// ------------------------------------------------

TEST(T5FlowRememberedOptional, RememberedCardPropertyGateStandsBehindAPlannedProducer)
{
    const QStringList reasons =
        reasonsOf(kRememberThenGate, "SVar:DBInv:DB$ Investigate | ConditionCheckSVar$ X | "
                                     "ConditionSVarCompare$ GE1\nSVar:X:Remembered$CardManaCost\n");
    EXPECT_FALSE(hasReason(reasons, QStringLiteral("condition:Remembered"))) << reasons.join(',').toStdString();
}

TEST(T5FlowRememberedOptional, RememberedSelectorGateStandsBehindAPlannedProducer)
{
    const QStringList reasons = reasonsOf(kRememberThenGate, "SVar:DBInv:DB$ Investigate | ConditionCheckSVar$ X | "
                                                             "ConditionSVarCompare$ GE1\n"
                                                             "SVar:X:Remembered$Valid Instant,Sorcery\n");
    EXPECT_FALSE(hasReason(reasons, QStringLiteral("condition:Remembered"))) << reasons.join(',').toStdString();
}

TEST(T5FlowRememberedOptional, RememberedDistinctManaCostGateStandsBehindAPlannedProducer)
{
    const QStringList reasons = reasonsOf(kRememberThenGate, "SVar:DBInv:DB$ Investigate | ConditionCheckSVar$ X | "
                                                             "ConditionSVarCompare$ GE6\n"
                                                             "SVar:X:Remembered$DifferentCardManaCost\n");
    EXPECT_FALSE(hasReason(reasons, QStringLiteral("condition:Remembered"))) << reasons.join(',').toStdString();
}

TEST(T5FlowRememberedOptional, RememberedSizeGateStandsBehindAProducer)
{
    EXPECT_EQ(reasonsOf(kRememberThenGate, "SVar:DBInv:DB$ Investigate | ConditionCheckSVar$ X | "
                                           "ConditionSVarCompare$ GE2\nSVar:X:Remembered$Amount\n"),
              QStringList{});
}

// --- shapes the guard cannot read stay manual
// ---------------------------------------------------------------------------

TEST(T5FlowRememberedOptional, RememberedGateWithoutAProducerStaysManual)
{
    const QStringList reasons =
        reasonsOf("Draw | NumCards$ 1 | SubAbility$ DBInv",
                  "SVar:DBInv:DB$ Investigate | ConditionCheckSVar$ X | ConditionSVarCompare$ GE1\n"
                  "SVar:X:Remembered$CardManaCost\n");
    EXPECT_TRUE(hasReason(reasons, QStringLiteral("condition:Remembered"))) << reasons.join(',').toStdString();
}

TEST(T5FlowRememberedOptional, RememberedGateAfterAPendingProducerStaysManual)
{
    // Token remembers the groups it makes: they do not exist while the chain is planned.
    const QStringList reasons =
        reasonsOf("Token | TokenScript$ w_1_1_soldier | RememberTokens$ True | SubAbility$ DBInv",
                  "SVar:DBInv:DB$ Investigate | ConditionCheckSVar$ X | ConditionSVarCompare$ GE1\n"
                  "SVar:X:Remembered$CardManaCost\n");
    EXPECT_TRUE(hasReason(reasons, QStringLiteral("condition:Remembered"))) << reasons.join(',').toStdString();
}

TEST(T5FlowRememberedOptional, RememberedSizeAfterAPlayerRememberingDamageStaysManual)
{
    // The Remembered list holds permanents only, so a size read after damage that may hit a player is a guess.
    const QStringList reasons =
        reasonsOf("DealDamage | ValidTgts$ Any | NumDmg$ 1 | RememberDamaged$ True | SubAbility$ DBInv",
                  "SVar:DBInv:DB$ Investigate | ConditionCheckSVar$ X | ConditionSVarCompare$ GE1\n"
                  "SVar:X:Remembered$Amount\n");
    EXPECT_TRUE(hasReason(reasons, QStringLiteral("condition:Remembered"))) << reasons.join(',').toStdString();
}

TEST(T5FlowRememberedOptional, RememberedConditionWithoutAProducerStaysManual)
{
    const QStringList reasons =
        reasonsOf("Draw | NumCards$ 1 | SubAbility$ DBCheck",
                  "SVar:DBCheck:DB$ Investigate | ConditionDefined$ Remembered | ConditionPresent$ Card | "
                  "ConditionCompare$ GE1\n");
    EXPECT_TRUE(hasReason(reasons, QStringLiteral("condition:Remembered-without-producer")))
        << reasons.join(',').toStdString();
}

TEST(T5FlowRememberedOptional, RememberedConditionAfterAPlannedProducerIsRead)
{
    const QStringList reasons =
        reasonsOf("Discard | Mode$ TgtChoose | NumCards$ 1 | Defined$ You | RememberDiscarded$ True | "
                  "SubAbility$ DBCheck",
                  "SVar:DBCheck:DB$ Investigate | ConditionDefined$ Remembered | ConditionPresent$ Card | "
                  "ConditionCompare$ GE1\n");
    EXPECT_FALSE(hasReason(reasons, QStringLiteral("condition:Remembered-without-producer")))
        << reasons.join(',').toStdString();
}

TEST(T5FlowRememberedOptional, RememberedSelectorOnTheResolvesReferencesStaysManual)
{
    // `Card.IsRemembered` needs the resolve's reference scope, which the guard does not carry.
    const QStringList reasons =
        reasonsOf("PeekAndReveal | Defined$ Player | RememberRevealed$ True | SubAbility$ DBMove",
                  "SVar:DBMove:DB$ Investigate | ConditionCheckSVar$ X | ConditionSVarCompare$ EQ0\n"
                  "SVar:X:Count$ValidLibrary Card.nonCreature+IsRemembered\n");
    EXPECT_TRUE(hasReason(reasons, QStringLiteral("condition:Remembered"))) << reasons.join(',').toStdString();
}

// --- Optional
// ----------------------------------------------------------------------------------------------------------

TEST(T5FlowRememberedOptional, OptionalAfterAPlanTimeGateIsRead)
{
    // The gate counts the board when the link is planned, so the resolver knows it before the link runs: the
    // Optional$ "may" no longer refuses it (the chain expansion asks it, the gate still decides the effect).
    const QStringList reasons =
        reasonsOf("Investigate | Optional$ True | ConditionCheckSVar$ X | ConditionSVarCompare$ GE1",
                  "SVar:X:Count$ResolvedThisTurn\n");
    EXPECT_FALSE(hasReason(reasons, QStringLiteral("condition:Optional"))) << reasons.join(',').toStdString();
}

TEST(T5FlowRememberedOptional, OptionalAskedByTheHandlerAfterTheGateIsSupported)
{
    // Play asks the "may" itself, after the gate, so its Optional$ does not refuse the guard.
    const QStringList reasons =
        reasonsOf("Dig | DigNum$ 1 | ChangeNum$ All | DestinationZone$ Exile | RememberChanged$ True | "
                  "SubAbility$ DBPlay",
                  "SVar:DBPlay:DB$ Play | Defined$ Remembered | ValidSA$ Spell | WithoutManaCost$ True | "
                  "Optional$ True | ConditionCheckSVar$ Z | ConditionSVarCompare$ EQ1\n"
                  "SVar:Z:Remembered$Valid Instant,Sorcery\n");
    EXPECT_FALSE(hasReason(reasons, QStringLiteral("condition:Optional"))) << reasons.join(',').toStdString();
}

// --- RepeatEach / GenericChoice measure their gate while the chain is expanded
// -----------------------------------------

TEST(T5FlowRememberedOptional, SpliceGateReadingRememberedStaysManual)
{
    const QStringList reasons =
        reasonsOf("RepeatEach | RepeatSubAbility$ DBLoop | ConditionCheckSVar$ X | ConditionSVarCompare$ GE1",
                  "SVar:DBLoop:DB$ Draw | NumCards$ 1\nSVar:X:Count$RememberedSize\n");
    EXPECT_TRUE(hasReason(reasons, QStringLiteral("condition:splice-reads-event"))) << reasons.join(',').toStdString();
}

TEST(T5FlowRememberedOptional, SpliceGateReadingTheBoardIsSupported)
{
    const QStringList reasons =
        reasonsOf("RepeatEach | RepeatSubAbility$ DBLoop | ConditionCheckSVar$ X | ConditionSVarCompare$ GE1",
                  "SVar:DBLoop:DB$ Draw | NumCards$ 1\nSVar:X:Count$Valid Creature.YouCtrl\n");
    EXPECT_FALSE(hasReason(reasons, QStringLiteral("condition:splice-reads-event"))) << reasons.join(',').toStdString();
}
