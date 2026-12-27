// Branch BranchConditionSVar, cards A: Faramir's "attacked you this turn" count reads the triggered player's attacks;
// Grisly Sigil and Haunting Voyage are accepted; Goblin Welder (a Remembered/Imprinted SVar$ sum) is accepted
// (t8-1032). Scripts are trimmed copies of the Forge cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/count_expr.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QStringList reasonsOf(const QString &text)
{
    const CardScript script = CardScript::parse(text);
    QStringList all;
    for (const AbilitySupport &ability : checkSupport(script.faces.first()).abilities) {
        all << ability.reasons;
    }
    return all;
}
} // namespace

TEST(BranchConditionSVarA, FaramirsAttackedYouCountIsAccepted)
{
    const QStringList reasons = reasonsOf(QStringLiteral(
        "Name:Faramir\nManaCost:2 W U\nTypes:Legendary Creature Human Noble\nPT:3/3\n"
        "T:Mode$ Phase | Phase$ End of Turn | ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ TrigChooseOpp\n"
        "SVar:TrigChooseOpp:DB$ ChoosePlayer | Defined$ You | Choices$ Opponent | SubAbility$ DBDelayTrig\n"
        "SVar:DBDelayTrig:DB$ DelayedTrigger | Mode$ Phase | Phase$ End of Turn | ValidPlayer$ "
        "Player.IsTriggerRemembered "
        "| RememberObjects$ ChosenPlayer | SubAbility$ DBCleanup | Execute$ TrigBranch\n"
        "SVar:TrigBranch:DB$ Branch | BranchConditionSVar$ X | BranchConditionSVarCompare$ GE1 | TrueSubAbility$ "
        "DBToken "
        "| FalseSubAbility$ DBDraw\n"
        "SVar:DBDraw:DB$ Draw\n"
        "SVar:DBToken:DB$ Token | TokenScript$ w_1_1_human_soldier | TokenAmount$ 3\n"
        "SVar:DBCleanup:DB$ Cleanup | ClearChosenPlayer$ True\n"
        "SVar:X:PlayerCountDefinedTriggeredPlayer$HasPropertyattackedYouTheirCurrentTurn\n"));
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(' ').toStdString();
}

TEST(BranchConditionSVarA, AttackedYouTheirCurrentTurnParsesAsACount)
{
    const CountExpr expr = CountExpr::parseAmount(
        QStringLiteral("PlayerCountDefinedTriggeredPlayer$HasPropertyattackedYouTheirCurrentTurn"), {});
    EXPECT_TRUE(expr.isSupported());
    EXPECT_TRUE(expr.usesTriggeredPlayerNamed());
}

TEST(BranchConditionSVarA, GrislySigilTargetedDamageConditionIsAccepted)
{
    const QStringList reasons = reasonsOf(
        QStringLiteral("Name:Grisly Sigil\nManaCost:B\nTypes:Sorcery\n"
                       "A:SP$ Branch | ValidTgts$ Creature,Planeswalker | TgtPrompt$ Choose | BranchConditionSVar$ X | "
                       "TrueSubAbility$ Damage3 | FalseSubAbility$ Damage1\n"
                       "SVar:Damage3:DB$ DealDamage | Defined$ Targeted | NumDmg$ 3 | SubAbility$ DBGain3Life\n"
                       "SVar:Damage1:DB$ DealDamage | Defined$ Targeted | NumDmg$ 1 | SubAbility$ DBGain1Life\n"
                       "SVar:DBGain3Life:DB$ GainLife | LifeAmount$ 3\nSVar:DBGain1Life:DB$ GainLife | LifeAmount$ 1\n"
                       "SVar:X:Targeted$Valid Card.wasDealtNonCombatDamageThisTurn\n"));
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(' ').toStdString();
}

TEST(BranchConditionSVarA, HauntingVoyageForetoldBranchIsAccepted)
{
    const QStringList reasons = reasonsOf(QStringLiteral(
        "Name:Haunting Voyage\nManaCost:4 B B\nTypes:Sorcery\n"
        "A:SP$ ChooseType | Defined$ You | Type$ Creature | SubAbility$ DBBranch\n"
        "SVar:DBBranch:DB$ Branch | BranchConditionSVar$ X | BranchConditionSVarCompare$ GE1 | TrueSubAbility$ "
        "ReturnAll "
        "| FalseSubAbility$ ReturnUpToTwo | StackDescription$ None\n"
        "SVar:ReturnUpToTwo:DB$ ChangeZone | ChangeType$ Creature.ChosenType+YouOwn | Origin$ Graveyard | "
        "Destination$ Battlefield | ChangeNum$ 2 | Hidden$ True\n"
        "SVar:ReturnAll:DB$ ChangeZoneAll | ChangeType$ Creature.ChosenType+YouOwn | Origin$ Graveyard | "
        "Destination$ Battlefield\n"
        "SVar:X:Count$Foretold.1.0\nK:Foretell:5 B B\n"));
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(' ').toStdString();
}

TEST(BranchConditionSVarA, GoblinWelderRememberedImprintedSumIsAccepted)
{
    const QStringList reasons = reasonsOf(QStringLiteral(
        "Name:Goblin Welder\nManaCost:R\nTypes:Creature Goblin Artificer\nPT:1/1\n"
        "A:AB$ TargetOnly | Cost$ T | ValidTgts$ Artifact | RememberObjects$ ThisTargetedCard | SubAbility$ "
        "DBTargetYard\n"
        "SVar:DBTargetYard:DB$ TargetOnly | ValidTgts$ Artifact | TargetsWithDefinedController$ "
        "ParentTargetedController "
        "| TgtZone$ Graveyard | ImprintCards$ ThisTargetedCard | SubAbility$ DBBranch\n"
        "SVar:DBBranch:DB$ Branch | BranchConditionSVar$ TargetCheck | BranchConditionSVarCompare$ GE2 | "
        "TrueSubAbility$ DBSacrifice | FalseSubAbility$ DBCleanup\n"
        "SVar:DBSacrifice:DB$ SacrificeAll | ValidCards$ Card.IsRemembered | SubAbility$ DBReturn\n"
        "SVar:DBReturn:DB$ ChangeZone | Defined$ Imprinted | Origin$ Graveyard | Destination$ Battlefield | "
        "SubAbility$ "
        "DBCleanup\n"
        "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True | ClearImprinted$ True\n"
        "SVar:TargetCheck:SVar$CheckRemem/Plus.CheckImprint\n"
        "SVar:CheckRemem:Remembered$Valid Artifact.sharesControllerWith Imprinted\n"
        "SVar:CheckImprint:Imprinted$Valid Artifact.sharesControllerWith Remembered\n"));
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(' ').toStdString();
}
