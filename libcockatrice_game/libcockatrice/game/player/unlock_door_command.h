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
