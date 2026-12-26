/** @file t8_847_attach_choices_and_animate_keys_test.cpp
 *  @brief T8-847: Attach `Choices$` read from a parent target, and Branch conditions on targeted/triggered values.
 *         Made-up scripts in Forge syntax.
 *  @ingroup Tests
 */

#include <gtest/gtest.h>
#include <libcockatrice/rules/count_expr.h>
#include <libcockatrice/rules/turn_history.h>
#include <memory>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{
QStringList allReasons(const QString &text)
{
    const CardFace face = CardScript::parse(text).faces[0];
    const FaceSupport support = checkSupport(face);
    QStringList out;
    for (const auto &a : support.abilities) {
        out += a.reasons;
    }
    out += support.vetoReasons;
    return out;
}
} // namespace

const char *const kWatcher =
"Name:Test Watcher\nManaCost:2 W U\nTypes:Creature Human\nPT:3/3\n"
        "T:Mode$ Phase | Phase$ End of Turn | ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ TrigChooseOpp | TriggerDescription$ x\n"
        "SVar:TrigChooseOpp:DB$ ChoosePlayer | Defined$ You | Choices$ Opponent | SubAbility$ DBDelayTrig\n"
        "SVar:DBDelayTrig:DB$ DelayedTrigger | Mode$ Phase | Phase$ End of Turn | ValidPlayer$ Player.IsTriggerRemembered | RememberObjects$ ChosenPlayer | SubAbility$ DBCleanup | Execute$ TrigBranch | TriggerDescription$ x\n"
        "SVar:TrigBranch:DB$ Branch | BranchConditionSVar$ X | BranchConditionSVarCompare$ GE1 | TrueSubAbility$ DBToken | FalseSubAbility$ DBDraw\n"
        "SVar:DBDraw:DB$ Draw\nSVar:DBToken:DB$ Token | TokenScript$ w_1_1_human_soldier | TokenAmount$ 3\n"
        "SVar:DBCleanup:DB$ Cleanup | ClearChosenPlayer$ True\n"
        "SVar:X:PlayerCountDefinedTriggeredPlayer$HasPropertyattackedYouTheirCurrentTurn\n";

TEST(T8_847Branch, AttackedYouTheirCurrentTurnInADelayedTriggerIsSupported)
{
    const QStringList reasons = allReasons(QString::fromLatin1(kWatcher));
    EXPECT_FALSE(reasons.contains("param:Branch.BranchConditionSVar")) << reasons.join(",").toStdString();
}

TEST(T8_847Branch, AttackedYouTheirCurrentTurnReadsTheTurnsAttacks)
{
    const CountExpr expr =
        CountExpr::parseAmount("PlayerCountDefinedTriggeredPlayer$HasPropertyattackedYouTheirCurrentTurn", {});
    ASSERT_TRUE(expr.isSupported()) << expr.unsupported.join(',').toStdString();
    EXPECT_TRUE(expr.usesTriggeredPlayer());
    BoardView board;
    board.viewerId = 1;
    EXPECT_EQ(expr.evaluate(board), std::nullopt); // no triggered player, no history: unknown
    board.triggeredPlayerId = 2;
    auto history = std::make_shared<TurnHistory>();
    board.turnHistory = history;
    EXPECT_EQ(expr.evaluate(board), 0);
    // An attack on someone else, or on a planeswalker of yours (not "you"), doesn't count.
    history->attackedOpponentsByPlayer[2][3].insert({1, 0});
    EXPECT_EQ(expr.evaluate(board), 0);
    history->attackedOpponentsByPlayer[2][1].insert({2, 0});
    EXPECT_EQ(expr.evaluate(board), 0);
    history->attackedDirectlyByPlayer[2][1].insert({3, 0});
    EXPECT_EQ(expr.evaluate(board), 1);
    // Someone else's attack on you is not the triggered player's.
    board.triggeredPlayerId = 3;
    EXPECT_EQ(expr.evaluate(board), 0);
}

// The count reads only the triggered player's attack record; a battle attack, a remembered/imprinted cross-reference
// and the intensity count stay refused (no battle attack target, no intensity record, no cross-list selector).
TEST(T8_847Branch, UnmodelledConditionsStayRefused)
{
    for (const char *cond : {"Targeted$Valid Card.attackingBattle", "Count$Intensity",
                             "SVar$CheckRemem/Plus.CheckImprint"}) {
        const QStringList reasons = allReasons(
            QString("Name:Test Refused\nManaCost:R\nTypes:Creature Goblin\nPT:1/1\n"
                    "A:AB$ Branch | Cost$ T | BranchConditionSVar$ X | TrueSubAbility$ DBDraw | FalseSubAbility$ DBDraw\n"
                    "SVar:DBDraw:DB$ Draw\nSVar:X:%1\n")
                .arg(cond));
        EXPECT_FALSE(reasons.isEmpty()) << cond;
    }
}
