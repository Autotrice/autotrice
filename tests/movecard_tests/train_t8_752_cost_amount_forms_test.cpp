/** @file train_t8_752_cost_amount_forms_test.cpp
 *  @brief `Draw<X/You>` as a trigger cost with `SVar:X:TriggeredPlayersTargets$Amount` (Hordewing Skaab): the count of
 *         players a damage batch hit is read, and only where the trigger records them. A trigger without that record
 *         (an enters trigger) keeps the cost manual. Scripts are the Forge lines of the card named.
 *  @ingroup Tests
 */

#include "server_test_helpers.h"

#include <QString>
#include <QStringList>
#include <gtest/gtest.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/count_expr.h>
#include <libcockatrice/rules/script_support.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (every grouped movecard test links it).

namespace
{

QStringList faceReasons(const QString &text)
{
    const rules::CardScript script = rules::CardScript::parse(text);
    QStringList all;
    for (const auto &face : script.faces) {
        for (const rules::AbilitySupport &a : rules::checkSupport(face).abilities) {
            all.append(a.reasons);
        }
    }
    return all;
}

QString skaab(const QString &trigger)
{
    return QStringLiteral("Name:Test Skaab\nManaCost:4 U\nTypes:Creature Zombie Horror\nPT:3/3\n") + trigger +
           QStringLiteral("SVar:TrigDraw:AB$ Discard | Cost$ Draw<X/You> | Defined$ You | Mode$ TgtChoose | "
                          "NumCards$ X\nSVar:X:TriggeredPlayersTargets$Amount\n");
}

const char *kDamage = "T:Mode$ DamageAll | ValidSource$ Creature.Zombie+YouCtrl | ValidTarget$ Opponent | "
                      "CombatDamage$ True | TriggerZones$ Battlefield | Execute$ TrigDraw | OptionalDecider$ You | "
                      "TriggerDescription$ x\n";
const char *kEnters = "T:Mode$ ChangesZone | ValidCard$ Card.Self | Origin$ Any | Destination$ Battlefield | "
                      "Execute$ TrigDraw | TriggerDescription$ x\n";

} // namespace

TEST(CostAmountForms, DrawCostReadsThePlayersADamageBatchHit)
{
    const QStringList reasons = faceReasons(skaab(QString::fromLatin1(kDamage)));
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(", ").toStdString();
}

TEST(CostAmountForms, DrawCostStaysManualWithoutADamageRecord)
{
    const QStringList reasons = faceReasons(skaab(QString::fromLatin1(kEnters)));
    EXPECT_FALSE(reasons.isEmpty());
}

TEST(CostAmountForms, TargetPlayersCountEvaluatesFromTheBoard)
{
    QMap<QString, QString> svars = {{QStringLiteral("X"), QStringLiteral("TriggeredPlayersTargets$Amount")}};
    const rules::CountExpr expr = rules::CountExpr::parseAmount(QStringLiteral("X"), svars);
    ASSERT_TRUE(expr.isSupported());
    EXPECT_TRUE(expr.usesTriggerTargetPlayersCount());
    rules::BoardView board;
    EXPECT_FALSE(expr.evaluate(board).has_value());
    board.triggerTargetPlayersCount = 2;
    EXPECT_EQ(expr.evaluate(board), std::optional<int>(2));
}

TEST(CostAmountForms, RemoveAnyCounterOfSeveralStaysManual)
{
    const QStringList reasons = faceReasons(QStringLiteral(
        "Name:Test Overseer\nManaCost:2 W\nTypes:Creature Human\nPT:3/3\n"
        "T:Mode$ Phase | Phase$ BeginCombat | ValidPlayer$ You | Execute$ TrigImm | TriggerZones$ Battlefield | "
        "TriggerDescription$ x\n"
        "SVar:TrigImm:AB$ ImmediateTrigger | Cost$ RemoveAnyCounter<3/QUEST/Permanent/permanents> | Execute$ TrigAll\n"
        "SVar:TrigAll:DB$ PutCounterAll | ValidCards$ Creature.YouCtrl | CounterType$ P1P1 | CounterNum$ 1\n"));
    EXPECT_FALSE(reasons.isEmpty());
}
