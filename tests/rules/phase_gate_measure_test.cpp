#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/count_expr.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/static_condition.h>

using namespace rules;

namespace
{

QStringList reasonsFor(const QString &text)
{
    const CardScript script = CardScript::parse(text);
    const FaceSupport support = checkSupport(script.faces.first());
    for (const AbilitySupport &line : support.abilities) {
        if (line.source.startsWith(QLatin1String("T:"))) {
            return line.reasons;
        }
    }
    return {};
}

QString phaseCard(const QString &trigger, const QString &svar)
{
    return QStringLiteral("Name:T\nManaCost:1\nTypes:Enchantment\n") + trigger +
           QStringLiteral("\nSVar:Go:DB$ GainLife | LifeAmount$ 1\nSVar:X:") + svar + QLatin1Char('\n');
}

} // namespace

TEST(PhaseGateMeasure, TriggeredPlayerCountsParseAndReadTheBoard)
{
    const CountExpr hand = CountExpr::parseAmount(QStringLiteral("TriggeredPlayer$CardsInHand"), {});
    ASSERT_TRUE(hand.isSupported());
    EXPECT_TRUE(hand.usesTriggeredPlayer());
    const CountExpr life = CountExpr::parseAmount(QStringLiteral("TriggeredPlayer$LifeTotal"), {});
    ASSERT_TRUE(life.isSupported());

    BoardView board;
    EXPECT_FALSE(hand.evaluate(board).has_value()) << "unfilled: unknown";
    board.triggeredPlayerHand = 4;
    board.triggeredPlayerLife = 17;
    EXPECT_EQ(hand.evaluate(board), 4);
    EXPECT_EQ(life.evaluate(board), 17);
    EXPECT_FALSE(CountExpr::parseAmount(QStringLiteral("Number$3"), {}).usesTriggeredPlayer());
}

TEST(PhaseGateMeasure, PhaseGateOnTheTurnPlayersHandIsAutomated)
{
    const QStringList reasons = reasonsFor(
        phaseCard(QStringLiteral(
                      "T:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ Player | TriggerZones$ Battlefield | Execute$ Go | "
                      "CheckSVar$ X | SVarCompare$ GE1"),
                  QStringLiteral("TriggeredPlayer$CardsInHand")));
    EXPECT_FALSE(reasons.contains(QStringLiteral("trigger-param:Phase.CheckSVar"))) << reasons.join(",").toStdString();
}

TEST(PhaseGateMeasure, OtherEventsKeepTheTriggeredPlayerGateManual)
{
    const QStringList reasons = reasonsFor(
        phaseCard(QStringLiteral("T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Creature | "
                                 "TriggerZones$ Battlefield | Execute$ Go | CheckSVar$ X | SVarCompare$ GE1"),
                  QStringLiteral("TriggeredPlayer$CardsInHand")));
    EXPECT_TRUE(reasons.contains(QStringLiteral("trigger-param:ChangesZone.CheckSVar")))
        << reasons.join(",").toStdString();
}

TEST(PhaseGateMeasure, TriggeredPlayerInSecondSVarOrOperandFollowsTheEvent)
{
    const QString phase =
        QStringLiteral("T:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ Player | TriggerZones$ Battlefield | "
                       "Execute$ Go | CheckSVar$ Z | SVarCompare$ GE1 | CheckSecondSVar$ X | SecondSVarCompare$ LE3");
    const QString zone =
        QStringLiteral("T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Creature | "
                       "TriggerZones$ Battlefield | Execute$ Go | CheckSVar$ Z | SVarCompare$ GE1 | "
                       "CheckSecondSVar$ X | SecondSVarCompare$ LE3");
    const QString extra = QStringLiteral("\nSVar:Z:Count$Valid Creature.YouCtrl");
    EXPECT_FALSE(reasonsFor(phaseCard(phase, QStringLiteral("TriggeredPlayer$LifeTotal")) + extra)
                     .contains(QStringLiteral("trigger-param:Phase.CheckSVar")));
    EXPECT_TRUE(reasonsFor(phaseCard(zone, QStringLiteral("TriggeredPlayer$LifeTotal")) + extra)
                    .contains(QStringLiteral("trigger-param:ChangesZone.CheckSVar")));
}

TEST(PhaseGateMeasure, UnmeasurableRejectsTriggeredPlayerOutsideAPhaseGate)
{
    const QMap<QString, QString> svars{{QStringLiteral("X"), QStringLiteral("TriggeredPlayer$CardsInHand")}};
    const CardScript script = CardScript::parse(QStringLiteral(
        "Name:T\nManaCost:1\nTypes:Enchantment\nS:Mode$ Continuous | Affected$ Creature.YouCtrl | AddPower$ 1 | "
        "CheckSVar$ X | SVarCompare$ GE1\nSVar:X:TriggeredPlayer$CardsInHand\n"));
    ASSERT_FALSE(script.faces.isEmpty());
    ASSERT_FALSE(script.faces.first().statics.isEmpty());
    const StaticCondition gate = StaticCondition::parseParams(script.faces.first().statics.first());
    EXPECT_FALSE(gate.unmeasurable(svars).isEmpty());
    EXPECT_TRUE(gate.unmeasurable(svars, true).isEmpty());
}

TEST(PhaseGateMeasure, TriggeredPlayerEffectAmountIsAutomatedOnAPhaseTrigger)
{
    // Phase offers carry the turn player, and the resolving effect's board measures that player's hand.
    const QStringList reasons = reasonsFor(QStringLiteral(
        "Name:T\nManaCost:1\nTypes:Artifact\n"
        "T:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ Opponent | TriggerZones$ Battlefield | Execute$ Go\n"
        "SVar:Go:DB$ DealDamage | Defined$ TriggeredPlayer | NumDmg$ X\nSVar:X:TriggeredPlayer$CardsInHand\n"));
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(",").toStdString();
}

TEST(PhaseGateMeasure, TurnPlayersHandPresenceIsReadAsItsHandSize)
{
    const TriggerSpec spec = TriggerSpec::parse(
        CardScript::parse(phaseCard(QStringLiteral("T:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ Player | "
                                                   "TriggerZones$ Battlefield | Execute$ Go | "
                                                   "IsPresent$ Card.ControlledBy TriggeredPlayer | "
                                                   "PresentZone$ Hand | PresentCompare$ GE5"),
                                    QStringLiteral("Number$0")))
            .faces.first()
            .triggers.first());
    ASSERT_TRUE(spec.supported()) << spec.unsupported.join(",").toStdString();
    BoardView board;
    board.triggeredPlayerHand = 5;
    EXPECT_EQ(spec.gate.evaluate(spec.gate.measure(board, {})), Match::Yes);
    board.triggeredPlayerHand = 4;
    EXPECT_EQ(spec.gate.evaluate(spec.gate.measure(board, {})), Match::No);
}

TEST(PhaseGateMeasure, LibraryPresenceAndLifeAliasesAreAutomated)
{
    const QString head = QStringLiteral("T:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | "
                                        "TriggerZones$ Battlefield | Execute$ Go | ");
    EXPECT_TRUE(reasonsFor(phaseCard(head + QStringLiteral("IsPresent$ Card.YouCtrl | PresentZone$ Library | "
                                                           "PresentCompare$ GE200"),
                                     QStringLiteral("Number$0")))
                    .isEmpty());
    for (const char *expr : {"PlayerCountPropertyYou$LifeLostThisTurn", "Count$LifeYourTeamGainedThisTurn"}) {
        EXPECT_TRUE(reasonsFor(phaseCard(head + QStringLiteral("CheckSVar$ X"), QString::fromLatin1(expr))).isEmpty())
            << expr;
    }
}
