// T5B-UNLESS-PAYERS: UnlessPayer$ reads the payer from a target or from the trigger record.
// TargetedController / Targeted / TargetedOrController name the chain's latest target, also on a link that takes no
// target of its own (the parent's target is kept for the whole resolve); ParentTarget is that target's player or
// controller; and TriggeredTargetController is the controller of the thing a damage trigger was aimed at.
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{

QStringList reasonsOf(const QString &abilities)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:B\nTypes:Sorcery\n") + abilities;
    const FaceSupport support = checkSupport(CardScript::parse(text).faces[0]);
    EXPECT_EQ(support.abilities.size(), 1) << abilities.toStdString();
    return support.abilities.isEmpty() ? support.vetoReasons : support.abilities[0].reasons;
}

} // namespace

TEST(UnlessPayers, TargetedControllerReadsTheChainsLatestTarget)
{
    // Chain of Vapor: the parent takes the target, the copy link pays for it with its controller's land. (The copy
    // link has other unsupported parameters, so only the payer is judged here.)
    EXPECT_TRUE(reasonsOf("A:SP$ TargetOnly | ValidTgts$ Permanent.nonLand | SubAbility$ DBCopy\n"
                          "SVar:DBCopy:DB$ CopySpellAbility | Defined$ Parent | Controller$ TargetedController | "
                          "UnlessPayer$ TargetedController | UnlessCost$ Sac<1/Land> | UnlessSwitched$ True")
                    .filter(QStringLiteral("unless:payer:"))
                    .isEmpty());
    // Counter's default payer (Thrull Wizard's PayB): no target of its own, the parent link targeted the spell.
    EXPECT_EQ(reasonsOf("A:SP$ TargetOnly | ValidTgts$ Card | SubAbility$ DBCounter\n"
                        "SVar:DBCounter:DB$ Counter | Defined$ Targeted | UnlessCost$ 2"),
              QStringList{});
    // Chain Lightning writes TargetedOrController: the targeted player, or the targeted card's controller.
    EXPECT_EQ(reasonsOf("A:SP$ TargetOnly | ValidTgts$ Any | SubAbility$ DBCounter\n"
                        "SVar:DBCounter:DB$ Counter | Defined$ Targeted | UnlessPayer$ TargetedOrController | "
                        "UnlessCost$ R R"),
              QStringList{});
}

TEST(UnlessPayers, TargetedReadsTheChainsLatestTarget)
{
    // Flay: the parent discards from the targeted player, the sub-link pays for them.
    EXPECT_EQ(reasonsOf("A:SP$ Discard | ValidTgts$ Player | NumCards$ 1 | Mode$ Random | SubAbility$ DBDiscard\n"
                        "SVar:DBDiscard:DB$ Discard | Defined$ Targeted | NumCards$ 1 | Mode$ Random | "
                        "UnlessCost$ 1 | UnlessPayer$ Targeted"),
              QStringList{});
}

TEST(UnlessPayers, ParentTargetIsTheLatestTargetsPlayerOrController)
{
    // Remorseless Punishment: ParentTarget is the player the parent link targeted.
    EXPECT_EQ(reasonsOf("A:SP$ TargetOnly | ValidTgts$ Opponent | SubAbility$ DBLose\n"
                        "SVar:DBLose:DB$ LoseLife | LifeAmount$ 2 | UnlessCost$ Discard<1/Card> | "
                        "UnlessPayer$ ParentTarget"),
              QStringList{});
}

TEST(UnlessPayers, TriggeredTargetControllerPaysFromTheTriggerRecord)
{
    EXPECT_EQ(reasonsOf("T:Mode$ DamageDone | ValidSource$ Card.Self | ValidTarget$ Creature | Execute$ Trig\n"
                        "SVar:Trig:DB$ LoseLife | Defined$ TriggeredTargetController | LifeAmount$ 2 | "
                        "UnlessCost$ 2 | UnlessPayer$ TriggeredTargetController"),
              QStringList{});
    // A trigger that records no target keeps the payer manual.
    EXPECT_TRUE(reasonsOf("T:Mode$ Attacks | ValidCard$ Card.Self | Execute$ Trig\n"
                          "SVar:Trig:DB$ GainLife | LifeAmount$ 2 | UnlessCost$ 2 | "
                          "UnlessPayer$ TriggeredTargetController")
                    .contains(QStringLiteral("unless:payer:TriggeredTargetController")));
}

TEST(UnlessPayers, NoEarlierTargetKeepsThePayerManual)
{
    // A lone link with no target of its own has nobody to read.
    EXPECT_EQ(
        checkAbilityLink(ScriptAbility::parse("DB$ GainLife | LifeAmount$ 2 | UnlessCost$ 2 | UnlessPayer$ Targeted")),
        QStringList{QStringLiteral("unless:payer:Targeted")});
}

TEST(UnlessPayers, SeveralParentTargetsStayManual)
{
    // One payer is asked, so a parent that may take several targets has no one controller to read.
    EXPECT_TRUE(reasonsOf("A:SP$ TargetOnly | ValidTgts$ Creature | TargetMax$ 2 | SubAbility$ DBCopy\n"
                          "SVar:DBCopy:DB$ CopySpellAbility | UnlessPayer$ TargetedController | UnlessCost$ 1")
                    .contains(QStringLiteral("unless:payer:TargetedController")));
}
