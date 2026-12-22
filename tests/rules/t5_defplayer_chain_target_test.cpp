// T5-DEFPLAYER-CHAIN-TARGET: Defined$ Targeted / TargetedPlayer / ThisTargetedPlayer / TargetedOwner /
// TargetedController / TargetedAndYou / ParentTarget name a player the chain's latest target supplies, read once
// for every effect family (definedresolver::resolvePlayers) instead of a patch per API. A link's own ValidTgts$
// supplies them too: the player words when it may target a player, the owner when it may target a card.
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

QString joined(const QStringList &reasons)
{
    return reasons.join(QStringLiteral(", "));
}

bool supported(const QString &abilities)
{
    return reasonsOf(abilities).isEmpty();
}

} // namespace

TEST(DefPlayerChainTarget, RegisteredFamiliesReadAnEarlierTarget)
{
    // Each family checks its link without the chain, so the shared post-pass judges these forms from the target an
    // earlier link of the chain took.
    for (const char *tail :
         {"DB$ Connive | Defined$ Targeted", "DB$ SkipPhase | Defined$ TargetedPlayer | Step$ Untap",
          "DB$ Shuffle | Defined$ Targeted", "DB$ PeekAndReveal | Defined$ TargetedAndYou | NoPeek$ True",
          "DB$ Dig | Defined$ Targeted | DigNum$ 1 | ChangeNum$ All | DestinationZone$ Exile"}) {
        const QString face = QStringLiteral("A:SP$ TargetOnly | ValidTgts$ Opponent | SubAbility$ DBTail\n"
                                            "SVar:DBTail:%1\n")
                                 .arg(QString::fromLatin1(tail));
        EXPECT_TRUE(supported(face)) << tail << " -> " << joined(reasonsOf(face)).toStdString();
    }
}

TEST(DefPlayerChainTarget, APlayerTargetOfTheLinkSuppliesThePlayerWords)
{
    EXPECT_TRUE(supported("A:SP$ RevealHand | ValidTgts$ Opponent | Defined$ Targeted"));
    EXPECT_TRUE(supported("A:SP$ Dig | ValidTgts$ Opponent | Defined$ Targeted | DigNum$ 1 | ChangeNum$ All | "
                          "DestinationZone$ Exile"));
    EXPECT_TRUE(supported("A:SP$ Draw | ValidTgts$ Player | Defined$ ThisTargetedPlayer | NumCards$ 1"));
    EXPECT_TRUE(supported("A:SP$ LoseLife | ValidTgts$ Player | Defined$ TargetedPlayer | LifeAmount$ 1"));
}

TEST(DefPlayerChainTarget, ACardTargetSuppliesItsOwnerAndController)
{
    EXPECT_TRUE(supported("A:SP$ Destroy | ValidTgts$ Creature | SubAbility$ DBGain\n"
                          "SVar:DBGain:DB$ GainLife | Defined$ TargetedOwner | LifeAmount$ 2"));
    EXPECT_TRUE(supported("A:SP$ TargetOnly | ValidTgts$ Creature | SubAbility$ DBLose\n"
                          "SVar:DBLose:DB$ LoseLife | Defined$ TargetedController | LifeAmount$ 2"));
    // The player words name a player: a card target doesn't supply them.
    const QStringList cardTarget =
        reasonsOf("A:SP$ Draw | ValidTgts$ Creature | Defined$ TargetedPlayer | NumCards$ 1");
    EXPECT_TRUE(cardTarget.contains(QStringLiteral("defined:Draw.TargetedPlayer"))) << joined(cardTarget).toStdString();
    // ... and the owner names a card: a player target doesn't supply that.
    const QStringList playerTarget =
        reasonsOf("A:SP$ LoseLife | ValidTgts$ Player | Defined$ TargetedOwner | LifeAmount$ 1");
    EXPECT_TRUE(playerTarget.contains(QStringLiteral("defined:LoseLife.TargetedOwner")))
        << joined(playerTarget).toStdString();
}

TEST(DefPlayerChainTarget, BuiltInEffectsReadTheChainTarget)
{
    // The supported-API path judges the same forms: a player the link or an earlier link targeted.
    EXPECT_TRUE(supported("A:SP$ TargetOnly | ValidTgts$ Opponent | SubAbility$ DBDraw\n"
                          "SVar:DBDraw:DB$ Draw | Defined$ TargetedPlayer | NumCards$ 1"));
    EXPECT_TRUE(supported("A:SP$ PeekAndReveal | ValidTgts$ Opponent | NoPeek$ True | SubAbility$ DBDamage\n"
                          "SVar:DBDamage:DB$ DamageAll | ValidCards$ Creature.TargetedPlayerCtrl | "
                          "ValidPlayers$ Targeted | NumDmg$ 1"));
    EXPECT_TRUE(supported("A:SP$ ChangeZone | ValidTgts$ Creature.OppOwn | Origin$ Graveyard | "
                          "Destination$ Battlefield | SubAbility$ DBMill\n"
                          "SVar:DBMill:DB$ Mill | Defined$ TargetedOwner | NumCards$ 1"));
    EXPECT_TRUE(supported("A:SP$ TargetOnly | ValidTgts$ Opponent | SubAbility$ DBChoice\n"
                          "SVar:DBChoice:DB$ GenericChoice | Defined$ TargetedController | Choices$ A,B\n"
                          "SVar:A:DB$ Nothing\nSVar:B:DB$ Nothing\n"));
}

TEST(DefPlayerChainTarget, ParentTargetReadsTheLatestTargetingLink)
{
    // An untargeted link between the target and the reader doesn't clear the parent.
    EXPECT_TRUE(supported("A:SP$ TargetOnly | ValidTgts$ Opponent | SubAbility$ DBMill\n"
                          "SVar:DBMill:DB$ Mill | NumCards$ 1 | Defined$ You | SubAbility$ DBLose\n"
                          "SVar:DBLose:DB$ LoseLife | Defined$ ParentTarget | LifeAmount$ 2"));
}

TEST(DefPlayerChainTarget, ParentTargetStaysManualWhenTheParentTakesSeveral)
{
    const QStringList reasons = reasonsOf("A:SP$ Draw | ValidTgts$ Player | TargetMax$ 2 | SubAbility$ DBLose\n"
                                          "SVar:DBLose:DB$ LoseLife | Defined$ ParentTarget | LifeAmount$ 1");
    EXPECT_TRUE(reasons.contains(QStringLiteral("defined:LoseLife.ParentTarget"))) << joined(reasons).toStdString();
}

TEST(DefPlayerChainTarget, ParentTargetStaysManualBesideItsOwnTarget)
{
    const QStringList reasons = reasonsOf("A:SP$ LoseLife | ValidTgts$ Player | Defined$ ParentTarget | LifeAmount$ 1");
    EXPECT_TRUE(reasons.contains(QStringLiteral("defined:LoseLife.ParentTarget"))) << joined(reasons).toStdString();
}

TEST(DefPlayerChainTarget, GenericChoiceReadsTheChainTarget)
{
    // The chooser may be the target this link or an earlier one took (Tempest Efreet, Bronze Tablet shapes).
    const QStringList targeted = reasonsOf("A:SP$ TargetOnly | ValidTgts$ Opponent | SubAbility$ DBChoice\n"
                                           "SVar:DBChoice:DB$ GenericChoice | Defined$ Targeted | Choices$ A,B\n"
                                           "SVar:A:DB$ Nothing\nSVar:B:DB$ Nothing\n");
    EXPECT_FALSE(targeted.contains(QStringLiteral("defined:GenericChoice.Targeted"))) << joined(targeted).toStdString();
    const QStringList owner = reasonsOf("A:SP$ TargetOnly | ValidTgts$ Permanent | SubAbility$ DBChoice\n"
                                        "SVar:DBChoice:DB$ GenericChoice | Defined$ TargetedOwner | Choices$ A,B\n"
                                        "SVar:A:DB$ Nothing\nSVar:B:DB$ Nothing\n");
    EXPECT_FALSE(owner.contains(QStringLiteral("defined:GenericChoice.TargetedOwner"))) << joined(owner).toStdString();
}

TEST(DefPlayerChainTarget, ABranchSplicedAfterTheLinkSeesItsTarget)
{
    // GenericChoice modes and Clash branches run after the link, so their parent is the link's own target.
    const QStringList mode = reasonsOf("A:SP$ GenericChoice | ValidTgts$ Opponent | Choices$ ModeDamage\n"
                                       "SVar:ModeDamage:DB$ Mill | NumCards$ 1 | Defined$ You | SubAbility$ DBDamage\n"
                                       "SVar:DBDamage:DB$ DealDamage | Defined$ ParentTarget | NumDmg$ 1");
    EXPECT_FALSE(mode.contains(QStringLiteral("defined:DealDamage.ParentTarget"))) << joined(mode).toStdString();
    const QStringList clash = reasonsOf("A:SP$ Clash | ValidTgts$ Player | WinSubAbility$ DBWin\n"
                                        "SVar:DBWin:DB$ Discard | Defined$ Targeted | NumCards$ 1 | Mode$ TgtChoose");
    EXPECT_FALSE(clash.contains(QStringLiteral("defined:Discard.Targeted"))) << joined(clash).toStdString();
}

TEST(DefPlayerChainTarget, UnreadPlayerFormsStayManual)
{
    // No target of this link or an earlier one.
    const QStringList noTarget = reasonsOf("A:SP$ LoseLife | Defined$ Targeted | LifeAmount$ 1");
    EXPECT_TRUE(noTarget.contains(QStringLiteral("defined:LoseLife.Targeted"))) << joined(noTarget).toStdString();
    // ParentTargetedController is the controller of the parent link's one target (t8-064), which the
    // resolver reads (T5-TARGET-KEYS, shared with TargetsWithDefinedController$).
    const QStringList controller = reasonsOf("A:SP$ TargetOnly | ValidTgts$ Creature | SubAbility$ DBShuffle\n"
                                             "SVar:DBShuffle:DB$ Shuffle | Defined$ ParentTargetedController");
    EXPECT_FALSE(controller.contains(QStringLiteral("defined:Shuffle.ParentTargetedController")))
        << joined(controller).toStdString();
    // Without a parent target there is nobody to name.
    const QStringList noParent = reasonsOf("A:SP$ Shuffle | Defined$ ParentTargetedController");
    EXPECT_TRUE(noParent.contains(QStringLiteral("defined:Shuffle.ParentTargetedController")))
        << joined(noParent).toStdString();
}
