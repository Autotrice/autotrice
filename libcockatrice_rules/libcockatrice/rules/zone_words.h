#ifndef RULES_ZONE_WORDS_H
#define RULES_ZONE_WORDS_H

#include <QString>
#include <libcockatrice/utility/zone_names.h>

namespace rules
{
/// Forge's zone word ("Battlefield", "Graveyard", ...) for a server zone name, or empty when Forge has no word for it
/// (a sideboard, anything unknown).
inline QString forgeWordOf(const QString &serverZone)
{
    if (serverZone == QLatin1String(ZoneNames::TABLE)) {
        return QStringLiteral("Battlefield");
    }
    if (serverZone == QLatin1String(ZoneNames::GRAVE)) {
        return QStringLiteral("Graveyard");
    }
    if (serverZone == QLatin1String(ZoneNames::EXILE)) {
        return QStringLiteral("Exile");
    }
    if (serverZone == QLatin1String(ZoneNames::HAND)) {
        return QStringLiteral("Hand");
    }
    if (serverZone == QLatin1String(ZoneNames::DECK)) {
        return QStringLiteral("Library");
    }
    if (serverZone == QLatin1String(ZoneNames::STACK)) {
        return QStringLiteral("Stack");
    }
    if (serverZone == QLatin1String(ZoneNames::COMMAND)) {
        return QStringLiteral("Command");
    }
    return {};
}
} // namespace rules

#endif // RULES_ZONE_WORDS_H
