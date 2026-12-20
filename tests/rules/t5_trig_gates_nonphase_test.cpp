// T5B-TRIG-GATES-NONPHASE: the shared intervening-if gate (CR 603.4) on every trigger mode, not only Phase:
// IsPresent$ with PresentCompare$ / PresentZone$ / PresentPlayer$ / PresentDefined$, IsPresent2$ with
// PresentCompare2$, CheckSVar$ / SVarCompare$, the life gate and the turn words. Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/count_expr.h>
#include <libcockatrice/rules/static_condition.h>
#include <libcockatrice/rules/trigger_spec.h>

using namespace rules;

namespace
{

TriggerSpec specOf(const QString &params)
{
    return TriggerSpec::parse(ScriptAbility::parse(params));
}

bool hasModeReason(const TriggerSpec &spec, const QString &key)
{
    return spec.unsupported.contains(QStringLiteral("trigger-param:") + spec.mode + QLatin1Char('.') + key);
}

} // namespace

TEST(TrigGatesNonPhase, PresenceGateIsSharedByEveryMode)
{
    const QStringList triggers = {
        QStringLiteral("Mode$ Always | IsPresent$ Creature.YouCtrl | Execute$ X"),
        QStringLiteral("Mode$ Attacks | ValidCard$ Card.Self | IsPresent$ Creature.YouCtrl | Execute$ X"),
        QStringLiteral("Mode$ AttackersDeclared | IsPresent$ Creature.YouCtrl | Execute$ X"),
        QStringLiteral("Mode$ AttackerBlocked | ValidCard$ Card.Self | IsPresent$ Creature.YouCtrl | Execute$ X"),
        QStringLiteral("Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | ValidCard$ Card.Self | "
                       "IsPresent$ Creature.YouCtrl | Execute$ X"),
        QStringLiteral("Mode$ ChangesZoneAll | IsPresent$ Creature.YouCtrl | Execute$ X"),
        QStringLiteral("Mode$ Cycled | IsPresent$ Creature.YouCtrl | Execute$ X"),
        QStringLiteral("Mode$ DamageDone | IsPresent$ Creature.YouCtrl | Execute$ X"),
        QStringLiteral("Mode$ DamageDoneOnce | IsPresent$ Creature.YouCtrl | Execute$ X"),
        QStringLiteral("Mode$ Drawn | IsPresent$ Creature.YouCtrl | Execute$ X"),
        QStringLiteral("Mode$ LifeLost | IsPresent$ Creature.YouCtrl | Execute$ X"),
        QStringLiteral("Mode$ Scry | IsPresent$ Creature.YouCtrl | Execute$ X"),
        QStringLiteral("Mode$ SpellCast | ValidCard$ Card | IsPresent$ Creature.YouCtrl | Execute$ X"),
        QStringLiteral("Mode$ Surveil | IsPresent$ Creature.YouCtrl | Execute$ X"),
        QStringLiteral("Mode$ Phase | Phase$ Upkeep | IsPresent$ Creature.YouCtrl | Execute$ X"),
    };
    for (const QString &trigger : triggers) {
        const TriggerSpec spec = specOf(trigger);
        EXPECT_TRUE(spec.gate.hasPresence) << trigger.toStdString();
        EXPECT_FALSE(hasModeReason(spec, QStringLiteral("IsPresent"))) << trigger.toStdString();
    }
}

TEST(TrigGatesNonPhase, PresentZoneAndPlayerNarrowTheCount)
{
    const TriggerSpec spec =
        specOf(QStringLiteral("Mode$ Attacks | ValidCard$ Card.Self | IsPresent$ Creature | PresentZone$ Graveyard | "
                              "PresentPlayer$ Opponent | Execute$ X"));
    EXPECT_TRUE(spec.gate.hasPresence);
    EXPECT_EQ(spec.gate.presentZone, QStringLiteral("Graveyard"));
    EXPECT_EQ(spec.gate.presentPlayer, QStringLiteral("Opponent"));
    EXPECT_FALSE(hasModeReason(spec, QStringLiteral("PresentZone")));
    EXPECT_FALSE(hasModeReason(spec, QStringLiteral("PresentPlayer")));

    const TriggerSpec compare = specOf(
        QStringLiteral("Mode$ AttackersDeclared | IsPresent$ Creature.YouCtrl | PresentCompare$ GE2 | Execute$ X"));
    EXPECT_TRUE(compare.gate.hasPresence);
    EXPECT_EQ(compare.gate.presentCompare.op, ConditionCompare::GE);
    EXPECT_EQ(compare.gate.presentCompare.value, 2);
    EXPECT_FALSE(hasModeReason(compare, QStringLiteral("PresentCompare")));

    // A zone the board cannot see and a player word it cannot judge keep their reasons.
    const TriggerSpec stack = specOf(QStringLiteral("Mode$ Drawn | IsPresent$ Card | PresentZone$ Stack | Execute$ X"));
    EXPECT_TRUE(hasModeReason(stack, QStringLiteral("PresentZone")));
    const TriggerSpec who = specOf(QStringLiteral("Mode$ Drawn | IsPresent$ Card | PresentPlayer$ Player.Active | "
                                                  "Execute$ X"));
    EXPECT_TRUE(hasModeReason(who, QStringLiteral("PresentPlayer")));
}

TEST(TrigGatesNonPhase, PresentDefinedSelfLooksOnlyAtTheSource)
{
    const TriggerSpec self = specOf(QStringLiteral(
        "Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | ValidCard$ Card.Self | IsPresent$ "
        "Card.untapped | PresentDefined$ Self | Execute$ X"));
    EXPECT_TRUE(self.gate.hasPresence);
    EXPECT_TRUE(self.gate.presentSelfOnly);
    EXPECT_FALSE(hasModeReason(self, QStringLiteral("PresentDefined")));

    const TriggerSpec other = specOf(QStringLiteral("Mode$ Drawn | IsPresent$ Card | PresentDefined$ Remembered | "
                                                    "Execute$ X"));
    EXPECT_FALSE(other.gate.presentSelfOnly);
    EXPECT_TRUE(hasModeReason(other, QStringLiteral("PresentDefined")));

    // Scry / Surveil list neither Present* form, so the shared gate reads them there too.
    for (const char *mode : {"Mode$ Scry | IsPresent$ Card.Self | PresentDefined$ Self | Execute$ X",
                             "Mode$ Surveil | IsPresent$ Card.Self | PresentDefined$ Self | Execute$ X"}) {
        const TriggerSpec spec = specOf(QString::fromLatin1(mode));
        EXPECT_TRUE(spec.gate.presentSelfOnly) << mode;
        EXPECT_FALSE(hasModeReason(spec, QStringLiteral("PresentDefined"))) << mode;
    }
}

TEST(TrigGatesNonPhase, SecondPresenceIsReadOnNonPhaseModes)
{
    const TriggerSpec spec = specOf(QStringLiteral(
        "Mode$ AttackerBlocked | ValidCard$ Card.Self | IsPresent2$ Creature.YouCtrl | PresentCompare2$ GE2 | "
        "Execute$ X"));
    EXPECT_TRUE(spec.gate.secondPresence);
    EXPECT_FALSE(hasModeReason(spec, QStringLiteral("IsPresent2")));
    EXPECT_FALSE(hasModeReason(spec, QStringLiteral("PresentCompare2")));

    const TriggerSpec phase =
        specOf(QStringLiteral("Mode$ Phase | Phase$ Upkeep | IsPresent$ Creature.YouCtrl | IsPresent2$ Land.YouCtrl | "
                              "PresentCompare2$ EQ0 | Execute$ X"));
    EXPECT_TRUE(phase.gate.secondPresence);
    EXPECT_FALSE(hasModeReason(phase, QStringLiteral("IsPresent2")));
    EXPECT_FALSE(hasModeReason(phase, QStringLiteral("PresentCompare2")));
}

TEST(TrigGatesNonPhase, LifeGateIsReadOffPhaseToo)
{
    for (const char *mode : {"Mode$ Always | LifeTotal$ You | LifeAmount$ LE5 | Execute$ X",
                             "Mode$ Drawn | LifeTotal$ You | LifeAmount$ GE40 | Execute$ X",
                             "Mode$ Phase | Phase$ Upkeep | LifeTotal$ You | LifeAmount$ LE5 | Execute$ X"}) {
        const TriggerSpec spec = specOf(QString::fromLatin1(mode));
        EXPECT_TRUE(spec.gate.hasSVarCheck) << mode;
        EXPECT_EQ(spec.gate.svarName, QStringLiteral("Count$YourLifeTotal")) << mode;
        EXPECT_FALSE(hasModeReason(spec, QStringLiteral("LifeTotal"))) << mode;
        EXPECT_FALSE(hasModeReason(spec, QStringLiteral("LifeAmount"))) << mode;
    }

    const TriggerSpec low = specOf(QStringLiteral("Mode$ Always | LifeTotal$ You | LifeAmount$ LE5 | Execute$ X"));
    BoardView board;
    board.yourLife = 4;
    EXPECT_EQ(low.gate.evaluate(low.gate.measure(board, {})), Match::Yes);
    board.yourLife = 6;
    EXPECT_EQ(low.gate.evaluate(low.gate.measure(board, {})), Match::No);

    // Another player's life is not the controller's count, so it stays manual.
    const TriggerSpec other = specOf(QStringLiteral("Mode$ Always | LifeTotal$ Opponent | LifeAmount$ LE5 | "
                                                    "Execute$ X"));
    EXPECT_TRUE(hasModeReason(other, QStringLiteral("LifeTotal")));
}

TEST(TrigGatesNonPhase, LifeGateReadsAnSVarOperand)
{
    // `LifeAmount$ GEW` compares with the SVar W (Count$YourStartingLife), like `Count$YourLifeTotal`.
    const TriggerSpec spec =
        specOf(QStringLiteral("Mode$ Phase | Phase$ Upkeep | LifeTotal$ You | LifeAmount$ GEW | Execute$ X"));
    EXPECT_TRUE(spec.gate.hasSVarCheck);
    EXPECT_EQ(spec.gate.svarCompare.operandSVar, QStringLiteral("W"));
    EXPECT_FALSE(hasModeReason(spec, QStringLiteral("LifeTotal")));
    EXPECT_FALSE(hasModeReason(spec, QStringLiteral("LifeAmount")));
}

TEST(TrigGatesNonPhase, LifeGateAnswersAModeWithNoOtherCondition)
{
    // Always needs some condition; the life pair is one, so its "no condition" complaint is answered.
    const TriggerSpec spec = specOf(QStringLiteral("Mode$ Always | LifeTotal$ You | LifeAmount$ LE5 | Execute$ X"));
    EXPECT_TRUE(spec.supported()) << spec.unsupported.join(",").toStdString();
}

TEST(TrigGatesNonPhase, LifeGateTakesTheSecondExpressionSlot)
{
    const TriggerSpec spec = specOf(QStringLiteral(
        "Mode$ Drawn | CheckSVar$ X | SVarCompare$ GE2 | LifeTotal$ You | LifeAmount$ LE5 | Execute$ Y"));
    EXPECT_TRUE(spec.gate.hasSVarCheck);
    EXPECT_TRUE(spec.gate.hasSecondSVarCheck);
    EXPECT_EQ(spec.gate.svarName, QStringLiteral("X"));
    EXPECT_EQ(spec.gate.secondSvarName, QStringLiteral("Count$YourLifeTotal"));
    EXPECT_FALSE(hasModeReason(spec, QStringLiteral("LifeTotal")));
}

TEST(TrigGatesNonPhase, AliasesNeverReplaceAModeOwnGateParameter)
{
    // One condition per kind: a mode that already writes CheckSVar$ keeps CheckOnTriggeredCard manual.
    const TriggerSpec spec = specOf(QStringLiteral(
        "Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | CheckSVar$ Y | "
        "SVarCompare$ EQ1 | CheckOnTriggeredCard$ X GE4 | Execute$ Z"));
    EXPECT_EQ(spec.gate.svarName, QStringLiteral("Y"));
    EXPECT_TRUE(hasModeReason(spec, QStringLiteral("CheckOnTriggeredCard")));
}

TEST(TrigGatesNonPhase, CheckOnTriggeredCardIsACountCompare)
{
    const TriggerSpec spec = specOf(
        QStringLiteral("Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | ValidCard$ Card.Self | "
                       "CheckOnTriggeredCard$ X GE4 | Execute$ Y"));
    EXPECT_TRUE(spec.gate.hasSVarCheck);
    EXPECT_EQ(spec.gate.svarName, QStringLiteral("X"));
    EXPECT_EQ(spec.gate.svarCompare.op, ConditionCompare::GE);
    EXPECT_EQ(spec.gate.svarCompare.value, 4);
    EXPECT_FALSE(hasModeReason(spec, QStringLiteral("CheckOnTriggeredCard")));

    // A shape without a compare is not the gate's.
    const TriggerSpec bad = specOf(
        QStringLiteral("Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | ValidCard$ Card.Self | "
                       "CheckOnTriggeredCard$ X | Execute$ Y"));
    EXPECT_TRUE(hasModeReason(bad, QStringLiteral("CheckOnTriggeredCard")));
}

TEST(TrigGatesNonPhase, EffectConditionWordsRideTheGate)
{
    const TriggerSpec svar = specOf(QStringLiteral(
        "Mode$ SpellCast | ValidCard$ Card | ConditionCheckSVar$ X | ConditionSVarCompare$ EQ0 | Execute$ Y"));
    EXPECT_TRUE(svar.gate.hasSVarCheck);
    EXPECT_EQ(svar.gate.svarName, QStringLiteral("X"));
    EXPECT_FALSE(hasModeReason(svar, QStringLiteral("ConditionCheckSVar")));
    EXPECT_FALSE(hasModeReason(svar, QStringLiteral("ConditionSVarCompare")));

    const TriggerSpec present = specOf(
        QStringLiteral("Mode$ Phase | Phase$ End of Turn | ConditionPresent$ Card.YouOwn | ConditionZone$ Graveyard | "
                       "ConditionCompare$ GE7 | Execute$ X"));
    EXPECT_TRUE(present.gate.hasPresence);
    EXPECT_EQ(present.gate.presentZone, QStringLiteral("Graveyard"));
    EXPECT_EQ(present.gate.presentCompare.op, ConditionCompare::GE);
    EXPECT_EQ(present.gate.presentCompare.value, 7);
    EXPECT_FALSE(hasModeReason(present, QStringLiteral("ConditionPresent")));
    EXPECT_FALSE(hasModeReason(present, QStringLiteral("ConditionZone")));
    EXPECT_FALSE(hasModeReason(present, QStringLiteral("ConditionCompare")));
}

TEST(TrigGatesNonPhase, YouCastThisTurnIsACastCount)
{
    const TriggerSpec spec =
        specOf(QStringLiteral("Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | "
                              "ConditionYouCastThisTurn$ EQ2 | Execute$ X"));
    EXPECT_TRUE(spec.gate.hasSVarCheck);
    EXPECT_EQ(spec.gate.svarName, QStringLiteral("Count$ThisTurnCast_Card.YouCtrl"));
    EXPECT_EQ(spec.gate.svarCompare.op, ConditionCompare::EQ);
    EXPECT_EQ(spec.gate.svarCompare.value, 2);
    EXPECT_FALSE(hasModeReason(spec, QStringLiteral("ConditionYouCastThisTurn")));
}

TEST(TrigGatesNonPhase, OpponentTurnIsTheTurnCondition)
{
    const TriggerSpec spec = specOf(QStringLiteral("Mode$ Drawn | OpponentTurn$ True | Execute$ X"));
    EXPECT_EQ(spec.gate.named, QStringLiteral("NotPlayerTurn"));
    EXPECT_FALSE(hasModeReason(spec, QStringLiteral("OpponentTurn")));

    BoardView board;
    board.yourTurn = false;
    EXPECT_EQ(spec.gate.evaluate(spec.gate.measure(board, {})), Match::Yes);
    board.yourTurn = true;
    EXPECT_EQ(spec.gate.evaluate(spec.gate.measure(board, {})), Match::No);
}

TEST(TrigGatesNonPhase, CheckSVarIsReadOnEveryMode)
{
    const QStringList triggers = {
        QStringLiteral("Mode$ Always | CheckSVar$ X | SVarCompare$ GE2 | Execute$ Y"),
        QStringLiteral("Mode$ Attacks | ValidCard$ Card.Self | CheckSVar$ X | SVarCompare$ GE2 | Execute$ Y"),
        QStringLiteral("Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | ValidCard$ Card.Self | "
                       "CheckSVar$ X | SVarCompare$ GE2 | Execute$ Y"),
        QStringLiteral("Mode$ ChangesZoneAll | CheckSVar$ X | SVarCompare$ GE2 | Execute$ Y"),
        QStringLiteral("Mode$ Cycled | CheckSVar$ X | SVarCompare$ GE2 | Execute$ Y"),
        QStringLiteral("Mode$ DamageDone | CheckSVar$ X | SVarCompare$ GE2 | Execute$ Y"),
        QStringLiteral("Mode$ DamageDoneOnce | CheckSVar$ X | SVarCompare$ GE2 | Execute$ Y"),
        QStringLiteral("Mode$ SpellCast | ValidCard$ Card | CheckSVar$ X | SVarCompare$ GE2 | Execute$ Y"),
    };
    for (const QString &trigger : triggers) {
        const TriggerSpec spec = specOf(trigger);
        EXPECT_TRUE(spec.gate.hasSVarCheck) << trigger.toStdString();
        EXPECT_FALSE(hasModeReason(spec, QStringLiteral("CheckSVar"))) << trigger.toStdString();
    }

    // The count named by the SVar is measured from the board the gate sees.
    const TriggerSpec spec = specOf(QStringLiteral("Mode$ ChangesZone | Origin$ Battlefield | Destination$ "
                                                   "Graveyard | ValidCard$ Card.Self | CheckSVar$ X | "
                                                   "SVarCompare$ GE2 | Execute$ Y"));
    const QMap<QString, QString> svars{{QStringLiteral("X"), QStringLiteral("Count$Valid Creature.YouCtrl")}};
    BoardView board;
    for (int i = 0; i < 2; ++i) {
        CardFacts creature;
        creature.typesKnown = true;
        creature.types = {QStringLiteral("Creature")};
        creature.youControl = true;
        board.battlefield.append(creature);
    }
    EXPECT_EQ(spec.gate.evaluate(spec.gate.measure(board, svars)), Match::Yes);
    board.battlefield.removeLast();
    EXPECT_EQ(spec.gate.evaluate(spec.gate.measure(board, svars)), Match::No);
}

TEST(TrigGatesNonPhase, NamedConditionOnChangesZone)
{
    const TriggerSpec spec = specOf(
        QStringLiteral("Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | ValidCard$ Card.Self | "
                       "Condition$ PlayerTurn | Execute$ X"));
    EXPECT_EQ(spec.gate.named, QStringLiteral("PlayerTurn"));
    EXPECT_FALSE(hasModeReason(spec, QStringLiteral("Condition")));

    BoardView board;
    board.yourTurn = true;
    EXPECT_EQ(spec.gate.evaluate(spec.gate.measure(board, {})), Match::Yes);
    board.yourTurn = false;
    EXPECT_EQ(spec.gate.evaluate(spec.gate.measure(board, {})), Match::No);
}

TEST(TrigGatesNonPhase, WhatThisGateCannotJudgeStaysManual)
{
    // Revolt$ None is the inverse of the revolt condition, not a gate.
    EXPECT_TRUE(hasModeReason(specOf(QStringLiteral("Mode$ Phase | Phase$ End of Turn | Revolt$ None | Execute$ X")),
                              QStringLiteral("Revolt")));
    // A player-level "most life" / "most cards" needs numbers the trigger board does not carry.
    EXPECT_TRUE(hasModeReason(
        specOf(QStringLiteral("Mode$ Phase | Phase$ Upkeep | APlayerHasMoreLifeThanEachOther$ True | Execute$ X")),
        QStringLiteral("APlayerHasMoreLifeThanEachOther")));
    EXPECT_TRUE(hasModeReason(
        specOf(QStringLiteral("Mode$ Phase | Phase$ Upkeep | APlayerHasMostCardsInHand$ True | Execute$ X")),
        QStringLiteral("APlayerHasMostCardsInHand")));
    // A presence count over a defined set other than Self (ConditionDefined$) is not read yet.
    const TriggerSpec defined = specOf(QStringLiteral("Mode$ Phase | Phase$ Upkeep | ConditionPresent$ Card | "
                                                      "ConditionZone$ Exile | ConditionDefined$ Remembered | Execute$ X"));
    EXPECT_TRUE(hasModeReason(defined, QStringLiteral("ConditionZone")))
        << defined.unsupported.join(",").toStdString();
}

TEST(TrigGatesNonPhase, PhaseNamedConditionsRideTheGate)
{
    // Hellbent$ True on a Phase trigger is the named Hellbent condition.
    const TriggerSpec hellbent = specOf(QStringLiteral("Mode$ Phase | Phase$ Upkeep | Hellbent$ True | Execute$ X"));
    EXPECT_EQ(hellbent.gate.named, QStringLiteral("Hellbent"));
    EXPECT_FALSE(hasModeReason(hellbent, QStringLiteral("Hellbent")));

    BoardView board;
    board.yourHandSize = 0;
    EXPECT_EQ(hellbent.gate.evaluate(hellbent.gate.measure(board, {})), Match::Yes);
    board.yourHandSize = 1;
    EXPECT_EQ(hellbent.gate.evaluate(hellbent.gate.measure(board, {})), Match::No);

    // A second, unreadable part keeps the trigger manual, but Hellbent is judged and is not named as a blocker.
    const TriggerSpec mixed = specOf(QStringLiteral(
        "Mode$ Phase | Phase$ End of Turn | Hellbent$ True | IsPresent$ Card.Self+!IsSolved | Execute$ X"));
    EXPECT_EQ(mixed.gate.named, QStringLiteral("Hellbent"));
    EXPECT_FALSE(hasModeReason(mixed, QStringLiteral("Hellbent")));
    EXPECT_TRUE(hasModeReason(mixed, QStringLiteral("IsPresent")));
}
