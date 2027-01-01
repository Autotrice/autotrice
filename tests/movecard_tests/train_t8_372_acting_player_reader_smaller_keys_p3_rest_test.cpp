/** @file train_t8_372_acting_player_reader_smaller_keys_p3_rest_test.cpp
 *  @brief EffectOwner$ player forms (Moonhold, Oracle en-Vec, Chandra, Roaring Flame): the support check
 *         no longer raises an EffectOwner reason. FlipCoin Flipper$ Player (Goblin Assassin) is pinned as still manual.
 *         Scripts are the Forge lines of the cards named.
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

TEST(ActingPlayerReaderSmallerKeysP3Rest, OracleEnVecTargetedPlayerOwner)
{
    const QStringList reasons = faceReasons(QStringLiteral(
        "Name:Oracle en-Vec\n"
        "ManaCost:1 W\n"
        "Types:Creature Human Wizard\n"
        "PT:1/1\n"
        "A:AB$ ChooseCard | Cost$ T | ValidTgts$ Opponent | MinAmount$ 0 | Amount$ X | Choices$ Creature | "
        "ControlledByPlayer$ Chooser | ChoiceTitle$ Choose any number of creatures you control | PlayerTurn$ True | "
        "Reveal$ True | RevealTitle$ Creatures chosen by opponent. | AILogic$ NextTurnAttacker | SubAbility$ "
        "DBOracleEffect | StackDescription$ REP Target opponent_{p:Targeted} & that player's_{p:Targeted}'s & . "
        "Activate only during your turn._. | SpellDescription$ Target opponent chooses any number of creatures they "
        "control. During that player's next turn, the chosen creatures attack if able, and other creatures can't "
        "attack. At the beginning of that turn's end step, destroy each of the chosen creatures that didn't attack "
        "this turn. Activate only during your turn.\n"
        "SVar:X:Count$Valid Creature.TargetedPlayerCtrl\n"
        "SVar:DBOracleEffect:DB$ Effect | EffectOwner$ TargetedPlayer | StaticAbilities$ ForceAttack,ForbidAttack | "
        "Triggers$ TrigDestroy | Duration$ UntilTheEndOfYourNextTurn | SubAbility$ DBCleanup\n"
        "SVar:ForceAttack:Mode$ MustAttack | AffectedZone$ Battlefield | ValidCreature$ "
        "Creature.YouCtrl+ChosenCardStrict | Description$ During your next turn, creatures chosen with EFFECTSOURCE "
        "attack if able.\n"
        "SVar:ForbidAttack:Mode$ CantAttack | ValidCard$ Creature.YouCtrl+!ChosenCardStrict | Description$ During your "
        "next turn, creatures NOT chosen with EFFECTSOURCE can't attack.\n"
        "SVar:TrigDestroy:Mode$ Phase | Phase$ End of Turn | ValidPlayer$ You | TriggerZones$ Command | Execute$ "
        "DBDestroy | TriggerDescription$ At the beginning of your next turn's end step, destroy each creature chosen "
        "with EFFECTSOURCE that didn't attack that turn.\n"
        "SVar:DBDestroy:DB$ DestroyAll | ValidCards$ Creature.ChosenCardStrict+!attackedThisTurn\n"
        "SVar:DBCleanup:DB$ Cleanup | ClearChosenCard$ True\n"
        "Oracle:{T}: Target opponent chooses any number of creatures they control. During that player's next turn, the "
        "chosen creatures attack if able, and other creatures can't attack. At the beginning of that turn's end step, "
        "destroy each of the chosen creatures that didn't attack this turn. Activate only during your turn.\n"));
    EXPECT_FALSE(anyContains(reasons, QStringLiteral("EffectOwner"))) << reasons.join(", ").toStdString();
}

TEST(ActingPlayerReaderSmallerKeysP3Rest, MoonholdTargetedOwner)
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

TEST(ActingPlayerReaderSmallerKeysP3Rest, ChandraRoaringFlameOwner)
{
    const QStringList reasons = faceReasons(QStringLiteral(
        "Name:Chandra, Fire of Kaladesh\n"
        "ManaCost:1 R R\n"
        "Types:Legendary Creature Human Shaman\n"
        "PT:2/2\n"
        "T:Mode$ SpellCast | ValidCard$ Card.Red | ValidActivatingPlayer$ You | TriggerZones$ Battlefield | Execute$ "
        "TrigUntap | TriggerDescription$ Whenever you cast a red spell, untap CARDNAME.\n"
        "SVar:TrigUntap:DB$ Untap | Defined$ Self\n"
        "A:AB$ DealDamage | Cost$ T | ValidTgts$ Player,Planeswalker | TgtPrompt$ Select target player or planeswalker "
        "| NumDmg$ 1 | SubAbility$ DBTransform | AILogic$ PingAfterAttack | SpellDescription$ CARDNAME deals 1 damage "
        "to target player or planeswalker. If NICKNAME has dealt 3 or more damage this turn, exile her, then return "
        "her to the battlefield transformed under her owner's control.\n"
        "SVar:DBTransform:DB$ ChangeZone | Origin$ Battlefield | Destination$ Exile | RememberChanged$ True | "
        "SubAbility$ DBReturn | ConditionCheckSVar$ X | ConditionSVarCompare$ GE3 | StackDescription$ If CARDNAME has "
        "dealt 3 or more damage this turn, exile her, then return her to the battlefield transformed under her owner's "
        "control.\n"
        "SVar:DBReturn:DB$ ChangeZone | Defined$ Remembered | Origin$ Exile | Destination$ Battlefield | Transformed$ "
        "True | SubAbility$ DBCleanup | StackDescription$ None\n"
        "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"
        "SVar:X:Count$TotalDamageDoneByThisTurn\n"
        "AlternateMode:DoubleFaced\n"
        "Oracle:Whenever you cast a red spell, untap Chandra, Fire of Kaladesh.\\n{T}: Chandra, Fire of Kaladesh deals "
        "1 damage to target player or planeswalker. If Chandra has dealt 3 or more damage this turn, exile her, then "
        "return her to the battlefield transformed under her owner's control.\n"
        "\n"
        "ALTERNATE\n"
        "\n"
        "Name:Chandra, Roaring Flame\n"
        "ManaCost:no cost\n"
        "Colors:red\n"
        "Types:Legendary Planeswalker Chandra\n"
        "Loyalty:4\n"
        "A:AB$ DealDamage | Cost$ AddCounter<1/LOYALTY> | ValidTgts$ Player,Planeswalker | TgtPrompt$ Select target "
        "player or planeswalker | Planeswalker$ True | NumDmg$ 2 | SpellDescription$ CARDNAME deals 2 damage to target "
        "player or planeswalker.\n"
        "A:AB$ DealDamage | Cost$ SubCounter<2/LOYALTY> | ValidTgts$ Creature | Planeswalker$ True | NumDmg$ 2 | "
        "SpellDescription$ CARDNAME deals 2 damage to target creature.\n"
        "A:AB$ DealDamage | Cost$ SubCounter<7/LOYALTY> | Defined$ Player.Opponent | Planeswalker$ True | Ultimate$ "
        "True | NumDmg$ 6 | RememberDamaged$ True | SubAbility$ DBUltimateEmblem | SpellDescription$ CARDNAME deals 6 "
        "damage to each opponent. Each player dealt damage this way gets an emblem with \"At the beginning of your "
        "upkeep, this emblem deals 3 damage to you.\"\n"
        "SVar:DBUltimateEmblem:DB$ Effect | Name$ Emblem — Chandra, Roaring Flame | Image$ "
        "emblem_chandra_roaring_flame | Triggers$ FlameTrigger | Duration$ Permanent | AILogic$ Always | EffectOwner$ "
        "Player.IsRemembered | SubAbility$ DBCleanup\n"
        "SVar:FlameTrigger:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | TriggerZones$ Command | Execute$ "
        "TrigDealDamage | TriggerDescription$ At the beginning of your upkeep, CARDNAME deals 3 damage to you.\n"
        "SVar:TrigDealDamage:DB$ DealDamage | Defined$ You | NumDmg$ 3\n"
        "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"
        "Oracle:[+1]: Chandra, Roaring Flame deals 2 damage to target player or planeswalker.\\n[-2]: Chandra, Roaring "
        "Flame deals 2 damage to target creature.\\n[-7]: Chandra, Roaring Flame deals 6 damage to each opponent. Each "
        "player dealt damage this way gets an emblem with \"At the beginning of your upkeep, this emblem deals 3 "
        "damage to you.\"\n"));
    EXPECT_FALSE(anyContains(reasons, QStringLiteral("EffectOwner"))) << reasons.join(", ").toStdString();
}

// Flipper$ Player needs a per-player flip loop with per-player results (FlippedTails, ClearCoinFlips): the server has
// none, so the real card stays manual rather than run wrongly.
TEST(ActingPlayerReaderSmallerKeysP3Rest, GoblinAssassinFlipperStaysManual)
{
    const QStringList reasons = faceReasons(QStringLiteral(
        "Name:Goblin Assassin\n"
        "ManaCost:3 R R\n"
        "Types:Creature Goblin Assassin\n"
        "PT:2/2\n"
        "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self,Goblin.Other | Execute$ "
        "AssassinsFlip | TriggerDescription$ Whenever CARDNAME or another Goblin enters, each player flips a coin. "
        "Each player whose coin comes up tails sacrifices a creature.\n"
        "SVar:AssassinsFlip:DB$ FlipCoin | Flipper$ Player | NoCall$ True | RememberResult$ True | SubAbility$ "
        "Assassination\n"
        "SVar:Assassination:DB$ Sacrifice | Defined$ FlippedTails | SacValid$ Creature | Amount$ 1 | SubAbility$ "
        "ResetFlips\n"
        "SVar:ResetFlips:DB$ Cleanup | ClearCoinFlips$ True\n"
        "Oracle:Whenever Goblin Assassin or another Goblin enters, each player flips a coin. Each player whose coin "
        "comes up tails sacrifices a creature.\n"));
    EXPECT_TRUE(anyContains(reasons, QStringLiteral("Flipper"))) << reasons.join(", ").toStdString();
}
