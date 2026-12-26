/** @file t8_132_amount_and_count_reader_branchconditionsvar_test.cpp
 *  @brief T8-132: a Branch's `BranchConditionSVar$` reads the shared CountExpr forms: `Count$Foretold.A.B` (the
 *         spell's foretold flag); Faramir's attacked-you count stays manual. Made-up cards that reuse Forge's script
 * text.
 *  @ingroup Tests
 */

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/count_expr.h>
#include <libcockatrice/rules/script_support.h>

using rules::BoardView;
using rules::CountExpr;

namespace
{

QStringList reasonsOf(const QString &text)
{
    const rules::FaceSupport support = rules::checkSupport(rules::CardScript::parse(text).faces.value(0));
    QStringList all;
    for (const auto &ability : support.abilities) {
        all << ability.reasons;
    }
    return all;
}

const QString kForetoldSpell =
    "Name:A\nManaCost:B\nTypes:Sorcery\nA:SP$ Branch | BranchConditionSVar$ X | BranchConditionSVarCompare$ GE1 | "
    "TrueSubAbility$ D2 | FalseSubAbility$ D1\nSVar:D2:DB$ Draw | NumCards$ 2\nSVar:D1:DB$ Draw | NumCards$ 1\n"
    "SVar:X:Count$Foretold.1.0\n";

} // namespace

TEST(T8132Branch, ForetoldCountIsReadByTheBranch)
{
    EXPECT_FALSE(reasonsOf(kForetoldSpell).contains("param:Branch.BranchConditionSVar"));
}

TEST(T8132Branch, ForetoldCountFollowsTheSpellsFlag)
{
    const CountExpr expr = CountExpr::parseAmount("Count$Foretold.1.0", {});
    ASSERT_TRUE(expr.isSupported());
    BoardView board;
    EXPECT_EQ(expr.evaluate(board), std::nullopt); // no record: stays manual
    board.foretold = true;
    EXPECT_EQ(expr.evaluate(board), 1);
    board.foretold = false;
    EXPECT_EQ(expr.evaluate(board), 0);
}

TEST(T8132Branch, FaramirStaysManual)
{
    // The attacked-you history set also holds attacks on the player's planeswalkers and battles, which CR 508.1k
    // excludes, so this count is not read: the Branch stays manual rather than guessing.
    const CountExpr expr =
        CountExpr::parseAmount("PlayerCountDefinedTriggeredPlayer$HasPropertyattackedYouTheirCurrentTurn", {});
    EXPECT_FALSE(expr.isSupported());
    const QString script =
        "Name:F\nManaCost:B\nTypes:Creature Elf\nPT:1/1\n"
        "T:Mode$ Phase | Phase$ End of Turn | ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ TrigChooseOpp | "
        "TriggerDescription$ x\n"
        "SVar:TrigChooseOpp:DB$ ChoosePlayer | Defined$ You | Choices$ Opponent | SubAbility$ DBDelayTrig\n"
        "SVar:DBDelayTrig:DB$ DelayedTrigger | Mode$ Phase | Phase$ End of Turn | ValidPlayer$ "
        "Player.IsTriggerRemembered "
        "| RememberObjects$ ChosenPlayer | Execute$ TrigBranch | TriggerDescription$ x\n"
        "SVar:TrigBranch:DB$ Branch | BranchConditionSVar$ X | BranchConditionSVarCompare$ GE1 | TrueSubAbility$ D2 | "
        "FalseSubAbility$ D1\nSVar:D2:DB$ Draw | NumCards$ 2\nSVar:D1:DB$ Draw | NumCards$ 1\n"
        "SVar:X:PlayerCountDefinedTriggeredPlayer$HasPropertyattackedYouTheirCurrentTurn\n";
    EXPECT_TRUE(reasonsOf(script).contains("param:Branch.BranchConditionSVar"));
}

TEST(T8132Branch, GrislySigilTargetDealtNoncombatDamageIsRead)
{
    const QString script =
        "Name:G\nManaCost:B\nTypes:Instant\n"
        "A:SP$ Branch | ValidTgts$ Creature,Planeswalker | BranchConditionSVar$ X | TrueSubAbility$ Damage3 | "
        "FalseSubAbility$ Damage1\n"
        "SVar:Damage3:DB$ DealDamage | Defined$ Targeted | NumDmg$ 3 | SubAbility$ DBGain3Life\n"
        "SVar:Damage1:DB$ DealDamage | Defined$ Targeted | NumDmg$ 1 | SubAbility$ DBGain1Life\n"
        "SVar:DBGain3Life:DB$ GainLife | LifeAmount$ 3\nSVar:DBGain1Life:DB$ GainLife | LifeAmount$ 1\n"
        "SVar:X:Targeted$Valid Card.wasDealtNonCombatDamageThisTurn\n";
    EXPECT_FALSE(reasonsOf(script).contains("param:Branch.BranchConditionSVar"));
}

TEST(T8132Branch, ExploredThisTurnIsRead)
{
    const QString script = "Name:H\nManaCost:B\nTypes:Instant\n"
                           "A:SP$ Branch | BranchConditionSVar$ PlayerCountPropertyYou$ExploredThisTurn | "
                           "TrueSubAbility$ DBSeek | FalseSubAbility$ DBDraw\n"
                           "SVar:DBSeek:DB$ Seek | Type$ Merfolk\nSVar:DBDraw:DB$ Draw\n";
    EXPECT_FALSE(reasonsOf(script).contains("param:Branch.BranchConditionSVar"));
}

TEST(T8132Branch, TargetAttackingBattleStaysUnsupported)
{
    const QString script =
        "Name:R\nManaCost:B\nTypes:Instant\n"
        "A:SP$ Branch | ValidTgts$ Creature.attacking | BranchConditionSVar$ X | TrueSubAbility$ PutCounter | "
        "FalseSubAbility$ Pump\n"
        "SVar:PutCounter:DB$ PutCounter | Defined$ Targeted | CounterType$ P1P1\n"
        "SVar:Pump:DB$ Pump | Defined$ Targeted | NumAtt$ +1 | NumDef$ +1\n"
        "SVar:X:Targeted$Valid Card.attackingBattle\n";
    // attackingBattle needs server combat-target type tracking; must remain flagged.
    EXPECT_TRUE(reasonsOf(script).contains("param:Branch.BranchConditionSVar"));
}
