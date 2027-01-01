/** @file train_t8_372_acting_player_reader_smaller_keys_p3_test.cpp
 *  @brief EffectOwner$ player forms, Activator$ Player.Owner, ExchangeControl Optional$ True and FlipCoin Flipper$:
 *         the support check no longer raises their reasons. Scripts are the Forge lines of the cards named.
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

TEST(ActingPlayerReaderSmallerKeysP3, ChandraRoaringFlameEmblemOwnerIsRead)
{
    const QStringList reasons = faceReasons(QStringLiteral(
        "Name:Chandra, Roaring Flame\nManaCost:no cost\nTypes:Legendary Planeswalker Chandra\nLoyalty:4\n"
        "A:AB$ DealDamage | Cost$ SubCounter<7/LOYALTY> | Defined$ Player.Opponent | Planeswalker$ True | "
        "Ultimate$ True | NumDmg$ 6 | RememberDamaged$ True | SubAbility$ DBUltimateEmblem\n"
        "SVar:DBUltimateEmblem:DB$ Effect | Name$ Emblem | Triggers$ FlameTrigger | Duration$ Permanent | "
        "AILogic$ Always | EffectOwner$ Player.IsRemembered | SubAbility$ DBCleanup\n"
        "SVar:FlameTrigger:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | TriggerZones$ Command | "
        "Execute$ TrigDealDamage | TriggerDescription$ At the beginning of your upkeep, this deals 3 damage to you.\n"
        "SVar:TrigDealDamage:DB$ DealDamage | Defined$ You | NumDmg$ 3\n"
        "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"));
    EXPECT_FALSE(anyContains(reasons, QStringLiteral("EffectOwner"))) << reasons.join(", ").toStdString();
}

TEST(ActingPlayerReaderSmallerKeysP3, EffectOwnerIsRememberedNeedsRememberedPlayers)
{
    // A creature-only RememberDamaged remembers cards, not players: nobody for `Player.IsRemembered` to name.
    const QStringList reasons = faceReasons(QStringLiteral(
        "Name:Test Burner\nManaCost:R\nTypes:Sorcery\n"
        "A:SP$ DealDamage | ValidTgts$ Creature | NumDmg$ 2 | RememberDamaged$ True | SubAbility$ DBEmblem\n"
        "SVar:DBEmblem:DB$ Effect | Name$ Emblem | Triggers$ FlameTrigger | Duration$ Permanent | "
        "EffectOwner$ Player.IsRemembered\n"
        "SVar:FlameTrigger:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | TriggerZones$ Command | "
        "Execute$ TrigDealDamage\nSVar:TrigDealDamage:DB$ DealDamage | Defined$ You | NumDmg$ 3\n"));
    EXPECT_TRUE(anyContains(reasons, QStringLiteral("EffectOwner"))) << reasons.join(", ").toStdString();
}

TEST(ActingPlayerReaderSmallerKeysP3, MoonholdTargetedOwnerIsRead)
{
    const QStringList reasons = faceReasons(QStringLiteral(
        "Name:Moonhold\nManaCost:2 RW\nTypes:Instant\n"
        "A:SP$ Effect | Name$ No Lands | ValidTgts$ Player | IsCurse$ True | StaticAbilities$ STCantPlayLand | "
        "EffectOwner$ Targeted | AILogic$ BeginningOfOppTurn | ConditionManaSpent$ R | SubAbility$ WPaid\n"
        "SVar:WPaid:DB$ Effect | Name$ No Creatures | IsCurse$ True | StaticAbilities$ STCantPlayCreats | "
        "EffectOwner$ Targeted | AILogic$ BeginningOfOppTurn | ConditionManaSpent$ W\n"
        "SVar:STCantPlayLand:Mode$ CantPlayLand | Player$ You | Description$ You can't play lands this turn.\n"
        "SVar:STCantPlayCreats:Mode$ CantBeCast | ValidCard$ Creature | Caster$ You | Description$ x\n"));
    EXPECT_FALSE(anyContains(reasons, QStringLiteral("EffectOwner"))) << reasons.join(", ").toStdString();
}

TEST(ActingPlayerReaderSmallerKeysP3, PersonalIncarnationActivatorOwnerIsRead)
{
    const QStringList reasons = faceReasons(QStringLiteral(
        "Name:Personal Incarnation\nManaCost:3 W W W\nTypes:Creature Avatar Incarnation\nPT:6/6\n"
        "A:AB$ Effect | Cost$ 0 | Activator$ Player.Owner | Name$ Redirection | ReplacementEffects$ RedirectDamage | "
        "Duration$ UntilHostLeavesPlayOrEOT | EffectOwner$ CardOwner\n"
        "SVar:RedirectDamage:Event$ DamageDone | ValidTarget$ Creature.EffectSource | ReplaceWith$ RedirectDmg | "
        "DamageTarget$ You | Description$ x\n"
        "SVar:RedirectDmg:DB$ ReplaceSplitDamage | DamageTarget$ You\n"));
    EXPECT_FALSE(anyContains(reasons, QStringLiteral("Activator"))) << reasons.join(", ").toStdString();
}

TEST(ActingPlayerReaderSmallerKeysP3, ExchangeControlOptionalTrueIsRead)
{
    const QStringList reasons = faceReasons(QStringLiteral(
        "Name:Arteeoh\nManaCost:1 B G U\nTypes:Legendary Artifact Creature Robot\nPT:3/3\n"
        "T:Mode$ DamageDone | ValidSource$ Card.Self | ValidTarget$ Player | CombatDamage$ True | "
        "TriggerZones$ Battlefield | Execute$ TrigExchange | TriggerDescription$ x\n"
        "SVar:TrigExchange:DB$ ExchangeControl | ValidTgts$ Artifact.Other | TargetMin$ 2 | TargetMax$ 2 | "
        "Optional$ True | AILogic$ TrigTwoTargets\n"));
    EXPECT_FALSE(anyContains(reasons, QStringLiteral("ExchangeControl.Optional"))) << reasons.join(", ").toStdString();
}

TEST(ActingPlayerReaderSmallerKeysP3, FlipCoinFlipperStaysManual)
{
    const QStringList reasons = faceReasons(
        QStringLiteral("Name:Goblin Assassin\nManaCost:3 R R\nTypes:Creature Goblin Assassin\nPT:2/2\n"
                       "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ "
                       "AssassinsFlip | "
                       "TriggerDescription$ x\n"
                       "SVar:AssassinsFlip:DB$ FlipCoin | Flipper$ Player | NoCall$ True | RememberResult$ True | "
                       "SubAbility$ Assassination\n"
                       "SVar:Assassination:DB$ Sacrifice | Defined$ FlippedTails | SacValid$ Creature | Amount$ 1 | "
                       "SubAbility$ ResetFlips\n"
                       "SVar:ResetFlips:DB$ Cleanup | ClearCoinFlips$ True\n"));
    // Each player flipping their own coin needs a per-player flip loop on the server: stays manual.
    EXPECT_TRUE(anyContains(reasons, QStringLiteral("Flipper"))) << reasons.join(", ").toStdString();
}

TEST(ActingPlayerReaderSmallerKeysP3, UnknownEffectOwnerStaysRefused)
{
    const QStringList reasons =
        faceReasons(QStringLiteral("Name:Sample\nManaCost:U\nTypes:Sorcery\n"
                                   "A:SP$ Effect | EffectOwner$ Somebody | StaticAbilities$ S | Duration$ Permanent\n"
                                   "SVar:S:Mode$ CantPlayLand | Player$ You | Description$ x\n"));
    EXPECT_TRUE(anyContains(reasons, QStringLiteral("Effect.EffectOwner")));
}
