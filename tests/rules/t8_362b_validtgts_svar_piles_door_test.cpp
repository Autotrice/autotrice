/** @file t8_362b_validtgts_svar_piles_door_test.cpp
 *  @brief `ValidTgts$` on StoreSVar (Rhystic Lightning), TwoPiles (Fell the Mighty-style target player) and
 *         UnlockDoor: the support check no longer raises `param:<Api>.ValidTgts`.
 *  @ingroup Tests
 */

#include <QString>
#include <QStringList>
#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

namespace
{

QStringList faceReasons(const QString &lines)
{
    const rules::CardScript script = rules::CardScript::parse(
        QStringLiteral("Name:Sample\nManaCost:1\nTypes:Instant\n") + lines);
    QStringList all;
    for (const rules::AbilitySupport &a : rules::checkSupport(script.faces.first()).abilities) {
        all.append(a.reasons);
    }
    return all;
}

bool raises(const QStringList &reasons, const QString &needle)
{
    for (const QString &reason : reasons) {
        if (reason.contains(needle)) {
            return true;
        }
    }
    return false;
}

} // namespace

// Rhystic Lightning: the store's arrow is read by the UnlessPayer / the sub link.
TEST(T8362bValidTgts, StoreSvarTargetReadByUnlessPayer)
{
    const QStringList reasons = faceReasons(
        "A:SP$ StoreSVar | SVar$ RhysticPaid | Type$ Number | Expression$ 0 | UnlessPayer$ TargetedOrController | "
        "UnlessCost$ 2 | ValidTgts$ Any | SubAbility$ DBDmg\n"
        "SVar:DBDmg:DB$ DealDamage | Defined$ Targeted | NumDmg$ X\n"
        "SVar:RhysticPaid:Number$1\n"
        "SVar:X:Count$Compare RhysticPaid EQ1.2.4\n");
    EXPECT_FALSE(raises(reasons, QStringLiteral("ValidTgts"))) << reasons.join(", ").toStdString();
}

// Fell the Mighty / Fact or Fiction style: the target player's creatures are separated.
TEST(T8362bValidTgts, TwoPilesTargetPlayer)
{
    const QStringList reasons = faceReasons(
        "A:SP$ TwoPiles | ValidTgts$ Player | Separator$ You | ChosenPile$ DBDestroy | ValidCards$ Creature | "
        "Zone$ Battlefield | AILogic$ Worst\n"
        "SVar:DBDestroy:DB$ DestroyAll | ValidCards$ Creature.IsRemembered | NoRegen$ True\n");
    EXPECT_FALSE(raises(reasons, QStringLiteral("TwoPiles.ValidTgts"))) << reasons.join(", ").toStdString();
}

TEST(T8362bValidTgts, TwoPilesTargetOpponent)
{
    const QStringList reasons = faceReasons(
        "A:SP$ TwoPiles | ValidTgts$ Opponent | Separator$ You | ChosenPile$ DBDestroy | ValidCards$ Creature | "
        "Zone$ Battlefield | AILogic$ Worst\n"
        "SVar:DBDestroy:DB$ DestroyAll | ValidCards$ Creature.IsRemembered | NoRegen$ True\n");
    EXPECT_FALSE(raises(reasons, QStringLiteral("TwoPiles.ValidTgts"))) << reasons.join(", ").toStdString();
}

TEST(T8362bValidTgts, UnlockDoorTargetRoom)
{
    const QStringList reasons = faceReasons(
        "A:AB$ UnlockDoor | Cost$ T | Mode$ LockOrUnlock | ValidTgts$ Room.YouCtrl | TgtPrompt$ Choose target Room "
        "you control | SorcerySpeed$ True\n");
    EXPECT_FALSE(raises(reasons, QStringLiteral("UnlockDoor"))) << reasons.join(", ").toStdString();
}

TEST(T8362bValidTgts, UnlockDoorOptionalTarget)
{
    const QStringList reasons = faceReasons(
        "A:SP$ Draw\nSVar:TrigUnlock:DB$ UnlockDoor | Mode$ Unlock | ValidTgts$ Room.YouCtrl | TgtPrompt$ Choose "
        "target Room you control | TargetMin$ 0 | TargetMax$ 1\n"
        "T:Mode$ ChangesZone | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ TrigUnlock\n");
    EXPECT_FALSE(raises(reasons, QStringLiteral("UnlockDoor"))) << reasons.join(", ").toStdString();
}

// Peek-and-separate: the targeted opponent separates (`Separator$ TargetedPlayer`) on the link's own target.
TEST(T8362bValidTgts, TwoPilesSeparatorTargetedPlayer)
{
    const QStringList reasons = faceReasons(
        "A:SP$ TwoPiles | Defined$ You | Separator$ TargetedPlayer | Chooser$ You | ValidTgts$ Opponent | "
        "DefinedCards$ Remembered | ChosenPile$ DBHand | UnchosenPile$ DBGrave | Zone$ Library | FaceDown$ One\n"
        "SVar:DBHand:DB$ ChangeZoneAll | ChangeType$ Card.IsRemembered | Origin$ Library | Destination$ Hand\n"
        "SVar:DBGrave:DB$ ChangeZoneAll | ChangeType$ Card.IsRemembered | Origin$ Library | Destination$ Graveyard\n");
    EXPECT_FALSE(raises(reasons, QStringLiteral("TwoPiles.ValidTgts"))) << reasons.join(", ").toStdString();
    EXPECT_FALSE(raises(reasons, QStringLiteral("defined:TwoPiles"))) << reasons.join(", ").toStdString();
}

// A card target is a second subject the piles do not read: still manual.
TEST(T8362bValidTgts, TwoPilesCardTargetStaysManual)
{
    const QStringList reasons = faceReasons(
        "A:SP$ TwoPiles | ValidTgts$ Creature | Separator$ You | ChosenPile$ DBDestroy | ValidCards$ Creature | "
        "Zone$ Battlefield\n"
        "SVar:DBDestroy:DB$ DestroyAll | ValidCards$ Creature.IsRemembered\n");
    EXPECT_TRUE(raises(reasons, QStringLiteral("TwoPiles.ValidTgts"))) << reasons.join(", ").toStdString();
}
