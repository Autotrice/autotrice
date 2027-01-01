#ifndef RULES_ZONE_WORDS_H
#define RULES_ZONE_WORDS_H

#include <QString>
#include <libcockatrice/utility/zone_names.h>

namespace rules
{
namespace zonewords
{
/// The one table of Forge zone words and the server zone each names. Every zone-word mapper below reads it.
struct Entry
{
    const char *forge;
    const char *server;
};
inline constexpr Entry kEntries[] = {
    {"Battlefield", ZoneNames::TABLE}, {"Graveyard", ZoneNames::GRAVE},     {"Exile", ZoneNames::EXILE},
    {"Hand", ZoneNames::HAND},         {"Library", ZoneNames::DECK},        {"Stack", ZoneNames::STACK},
    {"Command", ZoneNames::COMMAND},   {"Sideboard", ZoneNames::SIDEBOARD},
};
} // namespace zonewords

/// The server zone name a Forge zone word (exactly spelled, untrimmed) names, sideboard included; empty for any other
/// word (`Ante`, `Any`, `All`, nonsense).
inline QString serverZoneOfForgeWord(const QString &forgeWord)
{
    for (const zonewords::Entry &entry : zonewords::kEntries) {
        if (forgeWord == QLatin1String(entry.forge)) {
            return QString::fromLatin1(entry.server);
        }
    }
    return {};
}

/// serverZoneOfForgeWord(), or @p fallback when the word names no zone. For a reader whose parser guarantees the
/// word, or whose effect has a rules reason for one default zone.
inline QString serverZoneOfForgeWordOr(const QString &forgeWord, const char *fallback)
{
    const QString zone = serverZoneOfForgeWord(forgeWord);
    return zone.isEmpty() ? QString::fromLatin1(fallback) : zone;
}

/// Forge's zone word ("Battlefield", "Graveyard", ...) for a server zone name, or empty when Forge has no word for it
/// (a sideboard, anything unknown).
inline QString forgeWordOf(const QString &serverZone)
{
    for (const zonewords::Entry &entry : zonewords::kEntries) {
        if (serverZone == QLatin1String(entry.server) && serverZone != QLatin1String(ZoneNames::SIDEBOARD)) {
            return QString::fromLatin1(entry.forge);
        }
    }
    return {};
}

/// forgeWordOf(), or @p serverZone itself when Forge has no word for it.
inline QString forgeWordOrSelf(const QString &serverZone)
{
    const QString word = forgeWordOf(serverZone);
    return word.isEmpty() ? serverZone : word;
}

/// The lower-case zone word a `ValidCard` zone list spells (`battlefield`, `graveyard`, `library`), or @p serverZone
/// itself when Forge has no word for it.
inline QString lowerForgeWordOrSelf(const QString &serverZone)
{
    const QString word = forgeWordOf(serverZone);
    return word.isEmpty() ? serverZone : word.toLower();
}
} // namespace rules

#endif // RULES_ZONE_WORDS_H
