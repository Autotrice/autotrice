/** @file train_t8_360_acting_player_reader_validtgts_p1_test.cpp
 *  @brief `Effect` links with `ValidTgts$` whose `RememberObjects$` is a `&` set holding `Targeted`
 *         (`ParentTarget & Targeted`, `Self & Targeted`, `Targeted & TriggeredTarget`): the support check no longer
 *         raises `param:Effect.ValidTgts`. Scripts are the Forge lines of the cards named in each test.
 *  @ingroup Tests
 */

#include <QString>
#include <QStringList>
#include <gtest/gtest.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{

QStringList faceReasons(const QString &lines)
{
    const rules::CardScript script =
        rules::CardScript::parse(QStringLiteral("Name:Sample\nManaCost:1\nTypes:Creature Test\nPT:1/1\n") + lines);
    QStringList all;
    for (const rules::AbilitySupport &a : rules::checkSupport(script.faces.first()).abilities) {
        all.append(a.reasons);
    }
    return all;
}

bool raisesValidTgts(const QStringList &reasons)
{
    for (const QString &reason : reasons) {
        if (reason.contains(QLatin1String("ValidTgts"))) {
            return true;
        }
    }
    return false;
}

} // namespace

// Ravener / Dulcet Sirens: the parent's creature and the targeted opponent are remembered together.
TEST(ActingPlayerReaderValidTgtsP1, ParentTargetAndTargetedPlayerIsRead)
{
    const QStringList reasons = faceReasons(
        "A:AB$ TargetOnly | Cost$ U T | ValidTgts$ Creature | SubAbility$ DBEffect\n"
        "SVar:DBEffect:DB$ Effect | ValidTgts$ Opponent | RememberObjects$ ParentTarget & Targeted | "
        "StaticAbilities$ MustAttack\n"
        "SVar:MustAttack:Mode$ MustAttack | ValidCreature$ Creature.IsRemembered | MustAttack$ Player.IsRemembered | "
        "Description$ This creature attacks this player this turn if able.\n");
    EXPECT_FALSE(raisesValidTgts(reasons)) << reasons.join(", ").toStdString();
    EXPECT_FALSE(reasons.contains(QStringLiteral("valid:Player"))) << reasons.join(", ").toStdString();
}

// Martha Jones: the source and up to one other target creature.
TEST(ActingPlayerReaderValidTgtsP1, SelfAndTargetedCreatureIsRead)
{
    const QStringList reasons =
        faceReasons("A:AB$ Effect | Cost$ T | ValidTgts$ Creature.Other+YouCtrl | TargetMin$ 0 | TargetMax$ 1 | "
                    "RememberObjects$ Self & Targeted | ExileOnMoved$ Battlefield | StaticAbilities$ Unblockable\n"
                    "SVar:Unblockable:Mode$ CantBlockBy | ValidAttacker$ Creature.IsRemembered | Description$ x\n");
    EXPECT_FALSE(raisesValidTgts(reasons)) << reasons.join(", ").toStdString();
}

// Silver Surfer, Galactus's Herald: the target creature and the damaged player.
TEST(ActingPlayerReaderValidTgtsP1, TargetedAndTriggeredTargetIsRead)
{
    const QStringList reasons = faceReasons(
        "T:Mode$ DamageDone | ValidSource$ Card.Self | ValidTarget$ Player | CombatDamage$ True | Execute$ TrigEffect\n"
        "SVar:TrigEffect:DB$ Effect | ValidTgts$ Creature | StaticAbilities$ MustAttack | "
        "RememberObjects$ Targeted & TriggeredTarget | ExileOnMoved$ Battlefield | "
        "Duration$ UntilTheEndOfYourNextTurn\n"
        "SVar:MustAttack:Mode$ MustAttack | ValidCreature$ Creature.IsRemembered | MustAttack$ Player.IsRemembered | "
        "Description$ x\n");
    EXPECT_FALSE(raisesValidTgts(reasons)) << reasons.join(", ").toStdString();
}

// A target nothing reads still stays manual: no Targeted part in the set.
TEST(ActingPlayerReaderValidTgtsP1, TargetNothingReadsStaysManual)
{
    const QStringList reasons =
        faceReasons("A:AB$ Effect | Cost$ T | ValidTgts$ Creature | RememberObjects$ Self | StaticAbilities$ S\n"
                    "SVar:S:Mode$ CantBlockBy | ValidAttacker$ Creature.IsRemembered | Description$ x\n");
    EXPECT_TRUE(raisesValidTgts(reasons)) << reasons.join(", ").toStdString();
}

// Dulcet Sirens: `MustAttack$ Remembered` reads the remembered player of a `ParentTarget & Targeted` set.
TEST(ActingPlayerReaderValidTgtsP1, MustAttackRememberedIsRead)
{
    const QStringList reasons = faceReasons(
        "A:AB$ TargetOnly | Cost$ U T | ValidTgts$ Creature | SubAbility$ DBEffect\n"
        "SVar:DBEffect:DB$ Effect | ValidTgts$ Opponent | RememberObjects$ ParentTarget & Targeted | "
        "StaticAbilities$ MustAttack\n"
        "SVar:MustAttack:Mode$ MustAttack | ValidCreature$ Creature.IsRemembered | MustAttack$ Remembered | "
        "Description$ x\n");
    EXPECT_FALSE(raisesValidTgts(reasons)) << reasons.join(", ").toStdString();
}

// Martha Jones / Lockjaw: with "up to one" and none chosen, the Self part must still be acted on, so the link
// has to be one the resolver treats as naming itself beside its targets (no skip on an empty target list).
TEST(ActingPlayerReaderValidTgtsP1, SelfAndTargetedWithTargetMinZeroIsSupported)
{
    const QStringList reasons =
        faceReasons("A:AB$ Effect | Cost$ T | ValidTgts$ Creature.Other | TargetMin$ 0 | TargetMax$ 1 | "
                    "RememberObjects$ Self & Targeted | StaticAbilities$ Unblockable | SubAbility$ DBImm\n"
                    "SVar:DBImm:DB$ ImmediateTrigger | Execute$ TrigDraw | ConditionDefined$ Self | "
                    "ConditionPresent$ Card | ConditionCompare$ GE1\n"
                    "SVar:TrigDraw:DB$ Draw | Defined$ You | NumCards$ 1\n"
                    "SVar:Unblockable:Mode$ CantBlockBy | ValidAttacker$ Creature.IsRemembered | Description$ x\n");
    EXPECT_FALSE(raisesValidTgts(reasons)) << reasons.join(", ").toStdString();
}
