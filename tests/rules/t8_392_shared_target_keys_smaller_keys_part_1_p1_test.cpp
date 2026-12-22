// t8-392 part 1 (Shared target keys: smaller keys): the shared target-key gate reads the forms this part's cards
// use - ParentTargetedController on a later link of a chain, a damage trigger's TriggeredDefendingPlayer, and
// TargetsWithControllerProperty$ cmcLECardsInGraveyard. Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/target_spec.h>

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

// The controller of the parent link's one target is named explicitly, so it is read beside this link's own
// ValidTgts$ (Breaking of the Fellowship, Mutiny).
TEST(SharedTargetKeysSmaller, ParentTargetedControllerReadsTheParentTarget)
{
    const QString face = QStringLiteral("A:SP$ TargetOnly | ValidTgts$ Creature.OppCtrl | SubAbility$ DBDmg\n"
                                        "SVar:DBDmg:DB$ DealDamage | ValidTgts$ Creature | TargetUnique$ True | "
                                        "TargetsWithDefinedController$ ParentTargetedController | NumDmg$ 2\n");
    EXPECT_TRUE(supported(face)) << joined(reasonsOf(face)).toStdString();

    // No targeted parent link: nobody to name.
    const QString bare = QStringLiteral(
        "A:SP$ DealDamage | ValidTgts$ Creature | TargetsWithDefinedController$ ParentTargetedController | NumDmg$ 2");
    EXPECT_TRUE(reasonsOf(bare).contains(QStringLiteral("param:DealDamage.TargetsWithDefinedController")))
        << joined(reasonsOf(bare)).toStdString();
}

// A DamageDone trigger's offer records the damaged player (or the planeswalker's controller) as its defending
// player, so the shared reader accepts TriggeredDefendingPlayer there (Storm the Citadel).
TEST(SharedTargetKeysSmaller, DamageTriggersFillTheDefendingPlayer)
{
    const QString damage = QStringLiteral(
        "T:Mode$ DamageDone | ValidSource$ Card.Self | ValidTarget$ Player,Planeswalker | CombatDamage$ True | "
        "Execute$ TrigDestroy | TriggerZones$ Battlefield\n"
        "SVar:TrigDestroy:DB$ Destroy | ValidTgts$ Artifact,Enchantment | "
        "TargetsWithDefinedController$ TriggeredDefendingPlayer\n");
    EXPECT_TRUE(supported(damage)) << joined(reasonsOf(damage)).toStdString();

    // A trigger whose record has no defending player keeps it manual.
    const QString phase = QStringLiteral(
        "T:Mode$ Phase | Phase$ Draw | ValidPlayer$ You | Execute$ TrigDestroy | TriggerZones$ Battlefield\n"
        "SVar:TrigDestroy:DB$ Destroy | ValidTgts$ Artifact,Enchantment | "
        "TargetsWithDefinedController$ TriggeredDefendingPlayer\n");
    EXPECT_TRUE(reasonsOf(phase).contains(QStringLiteral("param:Destroy.TargetsWithDefinedController")))
        << joined(reasonsOf(phase)).toStdString();
}

// TargetsWithControllerProperty$ shapes the targets by a property of their controller; the one property the
// server can judge is the target's mana value against its controller's graveyard (Drown in the Loch).
TEST(SharedTargetKeysSmaller, ControllerPropertyIsRead)
{
    EXPECT_EQ(parseControllerProperty(QStringLiteral("cmcLECardsInGraveyard")),
              ControllerProperty::ManaValueAtMostGraveyard);
    EXPECT_EQ(parseControllerProperty(QStringLiteral("cmcLECardsInHand")), ControllerProperty::None);
    EXPECT_TRUE(controllerPropertyMatches(ControllerProperty::ManaValueAtMostGraveyard, 2, 2));
    EXPECT_TRUE(controllerPropertyMatches(ControllerProperty::ManaValueAtMostGraveyard, 1, 3));
    EXPECT_FALSE(controllerPropertyMatches(ControllerProperty::ManaValueAtMostGraveyard, 3, 2));

    EXPECT_TRUE(supported(QStringLiteral(
        "A:SP$ Destroy | ValidTgts$ Creature | TargetsWithControllerProperty$ cmcLECardsInGraveyard")));
    EXPECT_TRUE(supported(QStringLiteral("A:SP$ Counter | TargetType$ Spell | ValidTgts$ Card | "
                                        "TargetsWithControllerProperty$ cmcLECardsInGraveyard")));
    // A property the server cannot judge is not dropped.
    EXPECT_FALSE(supported(QStringLiteral(
        "A:SP$ Destroy | ValidTgts$ Creature | TargetsWithControllerProperty$ cmcLECardsInHand")));
    // The property constrains the targets it names.
    EXPECT_FALSE(
        supported(QStringLiteral("A:SP$ Destroy | TargetsWithControllerProperty$ cmcLECardsInGraveyard")));
}
