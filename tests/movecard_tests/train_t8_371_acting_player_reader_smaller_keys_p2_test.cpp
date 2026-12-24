/** @file train_t8_371_acting_player_reader_smaller_keys_p2_test.cpp
 *  @brief AlternativeDecider$ ThisTargetedOwner, DelayedTrigger OptionalDecider$ You and DealDamage
 *         OptionalDecider$ TargetedController / ParentTargetedController: the support check no longer raises
 *         their reasons. Scripts are the Forge lines of the cards named in each test.
 *  @ingroup Tests
 */

#include "game/server_card.h"
#include "server_test_helpers.h"

#include <QString>
#include <QStringList>
#include <gtest/gtest.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{

QStringList faceReasons(const QString &text)
{
    const rules::CardScript script = rules::CardScript::parse(text);
    QStringList all;
    for (const rules::AbilitySupport &a : rules::checkSupport(script.faces.first()).abilities) {
        all.append(a.reasons);
    }
    return all;
}

bool anyContains(const QStringList &reasons, const QString &needle)
{
    for (const QString &r : reasons) {
        if (r.contains(needle)) {
            return true;
        }
    }
    return false;
}

} // namespace

TEST(ActingPlayerReaderSmallerKeysP2, ThisTargetedOwnerDeciderIsRead)
{
    // Jailbreak Scheme's ChangeZone mode.
    const QStringList reasons = faceReasons(
        QStringLiteral("Name:Jailbreak Scheme\nManaCost:U\nTypes:Sorcery\n"
                       "A:SP$ ChangeZone | ValidTgts$ Artifact,Creature | AlternativeDecider$ ThisTargetedOwner | "
                       "Origin$ Battlefield | Destination$ Library | DestinationAlternative$ Library | "
                       "LibraryPositionAlternative$ -1\n"));
    EXPECT_FALSE(anyContains(reasons, QStringLiteral("AlternativeDecider"))) << reasons.join(", ").toStdString();
}

TEST(ActingPlayerReaderSmallerKeysP2, UnknownAlternativeDeciderStaysRefused)
{
    const QStringList reasons =
        faceReasons(QStringLiteral("Name:Sample\nManaCost:U\nTypes:Sorcery\n"
                                   "A:SP$ ChangeZone | ValidTgts$ Creature | AlternativeDecider$ Somebody | "
                                   "Origin$ Battlefield | Destination$ Library | DestinationAlternative$ Library | "
                                   "LibraryPositionAlternative$ -1\n"));
    EXPECT_TRUE(anyContains(reasons, QStringLiteral("ChangeZone.AlternativeDecider")));
}

TEST(ActingPlayerReaderSmallerKeysP2, DelayedTriggerOptionalDeciderYouIsRead)
{
    // Scattering Stroke's delayed "you may add mana".
    const QStringList reasons = faceReasons(QStringLiteral(
        "Name:Scattering Stroke\nManaCost:2 U U\nTypes:Instant\n"
        "A:SP$ Counter | TargetType$ Spell | ValidTgts$ Card | SubAbility$ DBDelTrig\n"
        "SVar:DBDelTrig:DB$ DelayedTrigger | Mode$ Phase | Phase$ Main1,Main2 | ValidPlayer$ You | "
        "Execute$ AddMana | OptionalDecider$ You | TriggerDescription$ At the beginning of your next main phase, "
        "you may add mana.\n"
        "SVar:AddMana:DB$ Mana | Produced$ C | Amount$ 1\n"));
    EXPECT_FALSE(anyContains(reasons, QStringLiteral("DelayedTrigger.OptionalDecider")))
        << reasons.join(", ").toStdString();
}

TEST(ActingPlayerReaderSmallerKeysP2, DealDamageOptionalDeciderTargetedControllerIsRead)
{
    // Requiem Monolith: the creature's controller may have the artifact deal 1 damage to it.
    const QStringList reasons = faceReasons(QStringLiteral(
        "Name:Requiem Monolith\nManaCost:2 B\nTypes:Artifact\n"
        "A:AB$ Animate | Cost$ T | ValidTgts$ Creature | SubAbility$ DBDamage | SorcerySpeed$ True\n"
        "SVar:DBDamage:DB$ DealDamage | Defined$ Targeted | NumDmg$ 1 | OptionalDecider$ TargetedController\n"));
    EXPECT_FALSE(anyContains(reasons, QStringLiteral("DealDamage.OptionalDecider")))
        << reasons.join(", ").toStdString();
}

TEST(ActingPlayerReaderSmallerKeysP2, DealDamageOptionalDeciderOtherPlayersStayRefused)
{
    const QStringList reasons =
        faceReasons(QStringLiteral("Name:Sample\nManaCost:B\nTypes:Sorcery\n"
                                   "A:SP$ DealDamage | ValidTgts$ Creature | NumDmg$ 1 | OptionalDecider$ Opponent\n"));
    EXPECT_TRUE(anyContains(reasons, QStringLiteral("DealDamage.OptionalDecider")));
}

TEST(ActingPlayerReaderSmallerKeysP2, GrantedDelayedTriggerOptionalDeciderYouIsRead)
{
    // Breathkeeper Seraph: the granted death trigger creates a delayed return the controller may decline.
    const QStringList reasons = faceReasons(QStringLiteral(
        "Name:Breathkeeper Seraph\nManaCost:4 W W\nTypes:Creature Angel\nPT:4/4\nK:Flying\nK:Soulbond\n"
        "S:Mode$ Continuous | Affected$ Creature.PairedWith,Creature.Self+Paired | AddTrigger$ DeathTrigger | "
        "AddSVar$ DelayedReturn,TrigReturn | Description$ Paired creatures have a death trigger.\n"
        "SVar:DeathTrigger:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | ValidCard$ Card.Self | "
        "Execute$ DelayedReturn | TriggerDescription$ When this creature dies, you may return it.\n"
        "SVar:DelayedReturn:DB$ DelayedTrigger | Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | "
        "OptionalDecider$ You | Execute$ TrigReturn | RememberObjects$ TriggeredNewCardLKICopy | "
        "TriggerDescription$ You may return it at the beginning of your next upkeep.\n"
        "SVar:TrigReturn:DB$ ChangeZone | Defined$ DelayTriggerRememberedLKI | Origin$ Graveyard | "
        "Destination$ Battlefield\n"));
    EXPECT_FALSE(anyContains(reasons, QStringLiteral("DelayedTrigger.OptionalDecider")))
        << reasons.join(", ").toStdString();
}
