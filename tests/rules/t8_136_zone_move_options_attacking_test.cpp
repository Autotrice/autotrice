// T8-136 zone-move options: Attacking. The shared ChangeZone reader accepts the Attacking$ forms the server
// resolves: a targeted / Defined$ Self return from a graveyard that enters attacking (GainControl$ included, the
// taker is the attacker), and `Attacking$ TriggeredTarget` (the player the trigger's target was). Scripts are
// made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{

QStringList linkReasons(const QString &ability)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:SP$ ") + ability + QLatin1Char('\n');
    return checkAbilityLink(CardScript::parse(text).faces[0].abilities[0]);
}

bool has(const QStringList &reasons, const char *reason)
{
    return reasons.contains(QString::fromLatin1(reason));
}

} // namespace

TEST(T8ZoneMoveOptionsAttacking, TargetedGraveyardReturnEntersAttackingWithGainControl)
{
    // Chorale of the Void: put target creature card from defending player's graveyard onto the battlefield under
    // your control tapped and attacking.
    const QStringList reasons =
        linkReasons(QStringLiteral("ChangeZone | Origin$ Graveyard | Destination$ Battlefield | ValidTgts$ "
                                   "Creature.OwnedBy TriggeredDefendingPlayer | Tapped$ True | Attacking$ True | "
                                   "GainControl$ True"));
    EXPECT_FALSE(has(reasons, "param:ChangeZone.Attacking")) << reasons.join(',').toStdString();
}

TEST(T8ZoneMoveOptionsAttacking, AttackingStillNeedsTheBattlefield)
{
    const QStringList reasons =
        linkReasons(QStringLiteral("ChangeZone | Origin$ Graveyard | Destination$ Hand | ValidTgts$ Creature | "
                                   "Tapped$ True | Attacking$ True | GainControl$ True"));
    EXPECT_TRUE(has(reasons, "param:ChangeZone.Attacking")) << reasons.join(',').toStdString();
}

TEST(T8ZoneMoveOptionsAttacking, TriggeredTargetDefenderIsRead)
{
    // Shark Shredder, Killer Clone: it enters attacking the player the combat damage went to.
    const QStringList reasons =
        linkReasons(QStringLiteral("ChangeZone | Origin$ Graveyard | Destination$ Battlefield | GainControl$ True | "
                                   "ValidTgts$ Creature | TargetsWithDefinedController$ TriggeredTarget | "
                                   "TargetMin$ 0 | TargetMax$ 1 | Tapped$ True | Attacking$ TriggeredTarget"));
    EXPECT_FALSE(has(reasons, "param:ChangeZone.Attacking")) << reasons.join(',').toStdString();
}

TEST(T8ZoneMoveOptionsAttacking, TriggeredTargetStillNeedsTheBattlefield)
{
    const QStringList reasons =
        linkReasons(QStringLiteral("ChangeZone | Origin$ Graveyard | Destination$ Hand | ValidTgts$ Creature | "
                                   "Attacking$ TriggeredTarget"));
    EXPECT_TRUE(has(reasons, "param:ChangeZone.Attacking")) << reasons.join(',').toStdString();
}

TEST(T8ZoneMoveOptionsAttacking, TriggeredTargetIsOnlyReadFromAGraveyard)
{
    // The resolver only joins the combat from a graveyard return, so the support check must not accept another
    // origin (it would report the card automated while the resolve refuses it).
    const QStringList reasons =
        linkReasons(QStringLiteral("ChangeZone | Origin$ Exile | Destination$ Battlefield | ValidTgts$ Creature | "
                                   "Attacking$ TriggeredTarget"));
    EXPECT_TRUE(has(reasons, "param:ChangeZone.Attacking")) << reasons.join(',').toStdString();
}

TEST(T8ZoneMoveOptionsAttacking, UnknownAttackingValueStaysManual)
{
    for (const char *value : {"DefendingPlayer", "RememberedPlayer", "TargetedPlayer"}) {
        const QStringList reasons =
            linkReasons(QStringLiteral("ChangeZone | Origin$ Graveyard | Destination$ Battlefield | ValidTgts$ "
                                       "Creature | Attacking$ ") +
                        QString::fromLatin1(value));
        EXPECT_TRUE(has(reasons, "param:ChangeZone.Attacking")) << value << ' ' << reasons.join(',').toStdString();
    }
}

TEST(T8ZoneMoveOptionsAttacking, SelfReturnFromGraveyardWithGainControlAttacks)
{
    const QStringList reasons =
        linkReasons(QStringLiteral("ChangeZone | Defined$ Self | Origin$ Graveyard | Destination$ Battlefield | "
                                   "Attacking$ True | GainControl$ True"));
    EXPECT_FALSE(has(reasons, "param:ChangeZone.Attacking")) << reasons.join(',').toStdString();
}
