#include "server_exiled_with.h"

#include "effects/exiled_with.h"
#include "server_abstract_player.h"
#include "server_card.h"
#include "server_cardzone.h"
#include "server_effect_statics.h"
#include "server_game.h"
#include "server_granted_abilities.h"
#include "server_rules_support.h"

#include <algorithm>
#include <libcockatrice/rules/ability_grant.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effects/effect_static.h>
#include <libcockatrice/utility/zone_names.h>

namespace serverrules
{

namespace
{

/// The front face's name of the token script @p key, or empty.
QString tokenCardOf(const rules::CardScriptLibrary &library, const QString &key)
{
    const auto script = key.isEmpty() ? nullptr : library.findToken(key);
    return script && !script->faces.isEmpty() ? script->faces.first().name : QString();
}

/// The token script @p host's text comes from, or empty: its own, or the one it is a copy of.
QString tokenScriptOf(const Server_Card *host)
{
    return host->getCopyOf().isEmpty() ? host->getTokenScript() : host->getCopyMods().copyTokenScript;
}

/// A merged permanent has the text of every component. Only one that reads what it exiled matters here.
std::optional<QString> linkedCardOfMerged(const rules::CardScriptLibrary &library, const Server_Card *host)
{
    QString only;
    for (int i = 0; i <= host->getMergedCards().size(); ++i) {
        const Server_Card *component = host->mergedComponent(i);
        const auto lookup = component ? library.find(component->getName()) : rules::CardScriptLibrary::Lookup();
        if (!lookup ||
            std::none_of(lookup.script->faces.cbegin(), lookup.script->faces.cend(),
                         [](const rules::CardFace &face) { return effecthandlers::faceReadsExiledWith(&face); })) {
            continue;
        }
        const QString name = lookup.script->faces.first().name;
        if (!only.isEmpty() && only != name) {
            return std::nullopt;
        }
        only = name;
    }
    return only;
}

/// The face whose text box @p host has through a live exchange (Exchange of Words), or nullptr.
const rules::CardFace *swappedTextOf(const Server_Card *host)
{
    const Server_CardZone *zone = host ? host->getZone() : nullptr;
    if (!zone || !zone->getPlayer() || zone->getName() != QLatin1String(ZoneNames::TABLE)) {
        return nullptr;
    }
    return swappedTextBoxFaceOf(zone->getPlayer()->getGame(), host);
}

/// @p card, or the card @p host's exchanged text box is printed on when @p card is @p host's own: the exchanged face
/// has the partner's text but keeps the host's name.
QString throughSwappedText(const rules::CardScriptLibrary &library, const Server_Card *host, const QString &card)
{
    const rules::CardFace *swapped = swappedTextOf(host);
    return swapped && card == linkedCardOf(library, printedFaceOf(library, host)) ? linkedCardOf(library, swapped)
                                                                                  : card;
}

} // namespace

QString linkedCardOf(const rules::CardScriptLibrary &library, const rules::CardFace *face)
{
    const auto lookup = face ? library.find(face->name) : rules::CardScriptLibrary::Lookup();
    return lookup ? lookup.script->faces.first().name : QString();
}

std::optional<QString> linkedCardOf(const rules::CardScriptLibrary &library, const Server_Card *host)
{
    if (!host) {
        return QString();
    }
    if (const rules::CardFace *swapped = swappedTextOf(host)) {
        return linkedCardOf(library, swapped);
    }
    if (host->isMerged() && host->getCopyOf().isEmpty()) {
        return linkedCardOfMerged(library, host);
    }
    const QString token = tokenCardOf(library, tokenScriptOf(host));
    return token.isEmpty() ? linkedCardOf(library, printedFaceOf(library, host)) : token;
}

std::optional<QString>
linkedCardOfAbility(const rules::CardScriptLibrary &library, const Server_Card *spell, const Server_Card *host)
{
    if (!spell || !(spell->isOfferedTrigger() || spell->isOfferedAbility())) {
        return linkedCardOf(library, host ? host : spell);
    }
    if (spell->isOfferedAbility() && spell->getOfferedAbility() == rules::kGrantedAbilityOffer) {
        return linkedCardOf(library, grantedAbilityLineOf(library, spell).face);
    }
    if (const FaceChoice choice = chooseFace(library, spell)) {
        const QString card = linkedCardOf(library, &choice.script->faces[choice.face]);
        if (!card.isEmpty()) {
            // A trigger is already named after the card its text is printed on.
            return spell->isOfferedAbility() ? throughSwappedText(library, host, card) : card;
        }
    }
    // The ability of a token is named after the token, which no card script is.
    return host ? tokenCardOf(library, tokenScriptOf(host)) : QString();
}

ExiledWithReader exiledWithReaderOfAbility(Server_Game *game,
                                           const rules::CardScriptLibrary *library,
                                           const Server_Card *spell,
                                           const Server_Card *host)
{
    ExiledWithReader reader;
    const bool offered = spell && (spell->isOfferedTrigger() || spell->isOfferedAbility());
    reader.host = host;
    reader.hostSerial = offered && spell->getOfferedTriggerSource() == host && spell->getOfferedSourceSerial() != 0
                            ? spell->getOfferedSourceSerial()
                            : (host ? host->getSerial() : 0);
    reader.hostId = host ? host->getId() : -1;
    reader.hostChanges = offered && spell->getOfferedTriggerSource() == host ? spell->getOfferedSourceZoneChanges()
                                                                             : (host ? host->getZoneChanges() : -1);
    if (library) {
        reader.card = linkedCardOfAbility(*library, spell, host);
    }
    // A delayed trigger names the object that made it, which may be a spell (including a destroyed token copy on the
    // stack): its records are found by that object's id.
    if (offered && spell->isOfferedTrigger() && rules::isEffectTriggerOffer(spell->getOfferedTrigger())) {
        const int effectId = rules::effectIdOfOffer(spell->getOfferedTrigger());
        for (const EffectStatic &entry : game->getEffectStatics()) {
            if (entry.delayed && entry.id == effectId) {
                if (entry.sourceCardId >= 0) {
                    reader.byIdOnly = true;
                    reader.hostId = entry.sourceCardId;
                    reader.hostChanges = entry.sourceZoneChanges;
                }
                break;
            }
        }
    }
    return reader;
}

ExiledWithReader exiledWithReaderOfText(Server_Game *game,
                                        const rules::CardScriptLibrary &library,
                                        const Server_Card *host,
                                        const rules::CardFace *face)
{
    ExiledWithReader reader;
    if (!game || !host) {
        return reader;
    }
    reader.host = host;
    reader.hostSerial = host->getSerial();
    if (host->getZone() && host->getZone()->getName() == QLatin1String(ZoneNames::TABLE)) {
        reader.hostId = host->getId();
        reader.hostChanges = host->getZoneChanges();
    } else {
        lastExilingObject(game->getEffectStatics(), host, reader.hostId, reader.hostChanges);
    }
    const bool merged = host->isMerged() && host->getCopyOf().isEmpty();
    const QString printedOn = merged ? QString() : throughSwappedText(library, host, linkedCardOf(library, face));
    reader.card = printedOn.isEmpty() ? linkedCardOf(library, host) : printedOn;
    return reader;
}

bool readsExiledWithRecord(const ExiledWithReader &reader, const EffectStatic &entry)
{
    if (!entry.exiledWith || !reader.card) {
        return false;
    }
    if (!reader.card->isEmpty() && !entry.exiledByCard.isEmpty() && *reader.card != entry.exiledByCard) {
        return false; // another card's ability exiled it (CR 607.2a)
    }
    if (reader.byIdOnly) {
        return entry.sourceCardId == reader.hostId &&
               (reader.hostChanges < 0 || entry.sourceZoneChanges < 0 || entry.sourceZoneChanges == reader.hostChanges);
    }
    const bool sameHost = reader.hostSerial != 0 && entry.sourceSerial != 0 ? entry.sourceSerial == reader.hostSerial
                                                                            : isEffectSource(entry, reader.host);
    return sameHost && (reader.hostChanges >= 0 && entry.sourceZoneChanges >= 0
                            ? entry.sourceZoneChanges == reader.hostChanges
                            : reader.host && entry.sourceCardId == reader.hostId);
}

QList<Server_Card *> exiledWithCards(Server_Game *game, const ExiledWithReader &reader, bool *recorded)
{
    QList<Server_Card *> cards;
    if (recorded) {
        *recorded = false;
    }
    if (!game) {
        return cards;
    }
    const QList<EffectStatic> entries = game->getEffectStatics();
    for (const EffectStatic &entry : entries) {
        if (!readsExiledWithRecord(reader, entry)) {
            continue;
        }
        if (recorded) {
            *recorded = true;
        }
        // Nothing remembered: a known-empty record, of a token that ceased to exist (CR 111.7).
        if (entry.remembered.isEmpty() || !rememberedObjectPresent(game, entry.remembered.first())) {
            continue;
        }
        if (Server_Card *card = rememberedCard(game, entry.remembered.first())) {
            cards.append(card);
        }
    }
    return cards;
}

std::optional<QSet<const Server_Card *>> exiledWithHost(Server_Game *game,
                                                        const rules::CardScriptLibrary &library,
                                                        const Server_Card *host,
                                                        const rules::CardFace *face)
{
    const ExiledWithReader reader = exiledWithReaderOfText(game, library, host, face);
    if (!reader.card) {
        return std::nullopt;
    }
    QSet<const Server_Card *> out;
    for (const Server_Card *card : exiledWithCards(game, reader)) {
        out.insert(card);
    }
    return out;
}

} // namespace serverrules
