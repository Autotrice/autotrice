/**
 * @file unlock_door_command.h
 * @ingroup GameLogicActions
 * @brief Header-only helpers for the paid "unlock a door" menu entry, free of widgets so a test can use them.
 */

#ifndef COCKATRICE_UNLOCK_DOOR_COMMAND_H
#define COCKATRICE_UNLOCK_DOOR_COMMAND_H

#include <QString>
#include <QStringList>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/utility/zone_names.h>

namespace unlock_door
{

/// The door a player can still pay to unlock: the half of a two-door card's name ("A // B") that is not in
/// @p unlockedDoors. Empty when the name has no two halves or no half is locked.
inline QString lockedDoor(const QString &cardName, const QStringList &unlockedDoors)
{
    const QStringList doors = cardName.split(QStringLiteral(" // "));
    if (doors.size() != 2) {
        return {};
    }
    for (const QString &door : doors) {
        if (!unlockedDoors.contains(door)) {
            return door;
        }
    }
    return {};
}

/// Whether the paid unlock entry is offered: a face-up Room (@p cardType) that @p controlledByYou still has a locked
/// door for. The server refuses everything else, so this only keeps the menu honest.
inline bool canOffer(const QString &cardType,
                     const QString &cardName,
                     const QStringList &unlockedDoors,
                     bool faceDown,
                     bool controlledByYou)
{
    return controlledByYou && !faceDown && cardType.contains(QStringLiteral("Room")) &&
           !lockedDoor(cardName, unlockedDoors).isEmpty();
}

/// The unlocked doors a client remembers after the server reports the Room showing @p face. A new face is a door just
/// unlocked. A face both doors already list is the server's undo of a paid unlock, which puts the Room back on the
/// face it showed before and sends no other word: only that face stays unlocked. An empty face unlocks none.
inline QStringList afterFaceEvent(QStringList unlockedDoors, const QString &face)
{
    if (face.isEmpty()) {
        return {};
    }
    if (!unlockedDoors.contains(face)) {
        unlockedDoors.append(face);
    } else if (unlockedDoors.size() >= 2) {
        return {face};
    }
    return unlockedDoors;
}

/// The command that pays for and unlocks @p door of the Room @p cardId on the battlefield.
inline Command_ActivateAbility makeCommand(int cardId, const QString &door)
{
    Command_ActivateAbility cmd;
    cmd.set_zone(ZoneNames::TABLE);
    cmd.set_card_id(cardId);
    cmd.set_unlock_door(door.toStdString());
    cmd.set_pay_cost(true);
    return cmd;
}

} // namespace unlock_door

#endif
