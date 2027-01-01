#include "server_effect_statics.h"

#include "effect_handler.h"
#include "server_card.h"
#include "server_card_effects.h"
#include "server_cardzone.h"
#include "server_combat.h"
#include "server_eval_cache.h"
#include "server_game.h"
#include "server_granted_abilities.h"
#include "server_player.h"
#include "server_response_containers.h"
#include "server_rules_support.h"

#include <algorithm>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effects/effect_static.h>
#include <libcockatrice/rules/link_specs/effect_statics_link_spec.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/token_effect.h>
#include <libcockatrice/rules/valid_selector.h>
#include <libcockatrice/utility/zone_names.h>
#include <optional>

namespace serverrules
{

Server_Card *findCardInAnyZone(Server_Game *game, int playerId, int cardId)
{
    auto *player = qobject_cast<Server_Player *>(game->getPlayers().value(playerId, nullptr));
    if (!player || player->getConceded()) {
        return nullptr;
    }
    for (Server_CardZone *zone : player->getZones()) {
        // Hidden zones index by position, not id, so look at ids explicitly.
        for (Server_Card *card : zone->getCards()) {
            if (card->getId() == cardId) {
                return card;
            }
        }
    }
    return nullptr;
}

void recordObjects(Server_Game *game, EffectStatic &entry)
{
    if (!entry.sourceRecorded) {
        Server_Card *source = entry.sourceCard ? findEffectSource(game, entry)
                                               : findCardInAnyZone(game, entry.sourcePlayerId, entry.sourceCardId);
        // A restored record (an undo) keeps the serial it had: a card that only shares its id is not the source.
        if (source && (entry.sourceSerial == 0 || entry.sourceSerial == source->getSerial())) {
            entry.sourceCard = source;
            entry.sourceObject = source;
            entry.sourceRecorded = true;
            entry.sourceSerial = source->getSerial();
        }
    }
    for (QList<RememberedObject> *list : {&entry.remembered, &entry.imprinted}) {
        for (RememberedObject &object : *list) {
            Server_Card *card = object.recorded ? nullptr : findCardByObject(game, object.card);
            if (!card || (object.serial != 0 && object.serial != card->getSerial())) {
                continue;
            }
            object.object = card;
            object.recorded = true;
            object.serial = card->getSerial();
            if (object.zoneChanges < 0 && card->getId() == object.cardId && card->getZone()->getName() == object.zone) {
                object.zoneChanges = card->getZoneChanges();
            }
        }
    }
}

const Server_Card *liveDelayedSource(Server_Game *game, const EffectStatic &entry)
{
    if (!entry.sourceCard || (entry.sourceRecorded && entry.sourceObject.isNull())) {
        return nullptr;
    }
    const Server_Card *card = findEffectSource(game, entry);
    const Server_CardZone *zone = card ? card->getZone() : nullptr;
    if (!zone || zone->getName() != QLatin1String(ZoneNames::TABLE)) {
        return nullptr;
    }
    return entry.lkiZoneChanges < 0 || card->getZoneChanges() == entry.lkiZoneChanges ? card : nullptr;
}

void refreshSourceLki(Server_Game *game, const rules::CardScriptLibrary &library, EffectStatic &entry)
{
    if (!entry.delayed) {
        return;
    }
    if (entry.lkiZoneChanges >= 0) {
        // Stamped already: only the same object still on the battlefield updates it.
        const Server_Card *card = liveDelayedSource(game, entry);
        if (!card) {
            return;
        }
    }
    const Server_Card *card = entry.sourceCard ? findEffectSource(game, entry) : nullptr;
    const Server_CardZone *zone = card ? card->getZone() : nullptr;
    if (!zone || zone->getName() != QLatin1String(ZoneNames::TABLE)) {
        return;
    }
    const rules::CardFacts facts = factsOf(library, card, true, true);
    entry.lkiZoneChanges = card->getZoneChanges();
    entry.lkiPower = facts.powerKnown ? std::optional<int>(facts.power) : std::nullopt;
    entry.lkiToughness = facts.powerKnown ? std::optional<int>(facts.toughness) : std::nullopt;
    entry.lkiCounters = facts.countersKnown ? std::optional<QMap<QString, int>>(facts.counters) : std::nullopt;
}

Server_Card *rememberedCard(Server_Game *game, const RememberedObject &object)
{
    const auto inLiveZone = [game](const Server_Card *card) {
        const Server_CardZone *zone = card ? card->getZone() : nullptr;
        const Server_AbstractPlayer *player = zone ? zone->getPlayer() : nullptr;
        return player && !player->getConceded() && player->getGame() == game;
    };
    if (object.recorded && !object.object.isNull()) {
        auto *card = qobject_cast<Server_Card *>(object.object.data());
        if (card && (object.serial == 0 || card->getSerial() == object.serial) && inLiveZone(card)) {
            return card; // the common case: the recorded object is still in a live zone
        }
    }
    if (object.serial != 0) {
        return findCardBySerial(game, object.serial); // never by address: a new card may hold a deleted one's
    }
    return object.recorded && object.object.isNull() ? nullptr : findCardByObject(game, object.card);
}

Server_Card *sameObject(Server_Game *game, const RememberedObject &object)
{
    Server_Card *card = game ? rememberedCard(game, object) : ::sameObject(object);
    const Server_CardZone *zone = card ? card->getZone() : nullptr;
    if (!zone || zone->getName() != object.zone ||
        (object.zoneChanges >= 0 && card->getZoneChanges() != object.zoneChanges)) {
        return nullptr;
    }
    return card;
}

bool rememberedObjectPresent(Server_Game *game, const RememberedObject &object)
{
    const Server_Card *card = rememberedCard(game, object);
    return card && card->getZone()->getName() == object.zone &&
           (object.zoneChanges >= 0 ? card->getZoneChanges() == object.zoneChanges : card->getId() == object.cardId);
}

bool rememberedObjectCast(Server_Game *game, const RememberedObject &object)
{
    if (object.zone == QLatin1String(ZoneNames::STACK) || object.zoneChanges < 0) {
        return false;
    }
    const Server_Card *card = rememberedCard(game, object);
    const Server_CardZone *zone = card ? card->getZone() : nullptr;
    return zone && zone->getName() == QLatin1String(ZoneNames::STACK) &&
           card->getZoneChanges() - object.zoneChanges == 1;
}

namespace
{
/// A card an Effect remembered on the stack (`RememberObjects$ TriggeredCard`) or in a graveyard (`Targeted` by a
/// return-from-graveyard link of the same chain) that has since entered a battlefield: the same object, one zone
/// change on from when it was remembered. The enter replacement the effect carries (Winter Soldier's +1/+1 counter)
/// reads it after the move.
bool rememberedSpellEntered(Server_Game *game, const RememberedObject &object)
{
    if ((object.zone != QLatin1String(ZoneNames::STACK) && object.zone != QLatin1String(ZoneNames::GRAVE)) ||
        object.zoneChanges < 0) {
        return false;
    }
    const Server_Card *card = rememberedCard(game, object);
    const Server_CardZone *zone = card ? card->getZone() : nullptr;
    return zone && zone->getName() == QLatin1String(ZoneNames::TABLE) &&
           card->getZoneChanges() - object.zoneChanges == 1;
}
} // namespace

void markRemembered(rules::CardFacts &facts, const EffectStaticSource &source, const Server_Card *card)
{
    if (source.remembers) {
        facts.rememberedKnown = true;
        facts.isRemembered = source.remembered.contains(card);
    }
    if (source.imprints) {
        facts.imprintedKnown = true;
        facts.isImprinted = source.imprinted.contains(card);
    }
    if (source.remembersPlayer) {
        const Server_CardZone *zone = card ? card->getZone() : nullptr;
        facts.rememberedPlayerKnown = true;
        facts.rememberedPlayerIds = source.rememberedPlayers;
        facts.controlledByRememberedPlayer =
            zone && zone->getPlayer() && source.rememberedPlayers.contains(zone->getPlayer()->getPlayerId());
    }
}

void markTriggerRemembered(rules::CardFacts &facts,
                           Server_Game *game,
                           int effectId,
                           const Server_Card *subject,
                           const QString &originZone,
                           const QString &destinationZone,
                           int eventZoneChanges)
{
    for (const EffectStatic &entry : game->getEffectStatics()) {
        if (entry.id != effectId || (!entry.remembers && !entry.imprints)) {
            continue;
        }
        // One zone change since it was remembered: this move (a token is destroyed before its count moves on).
        // An event that moves nothing (an attack, a block) names no origin: the card is where it is now.
        const QString zone = !originZone.isEmpty()           ? originZone
                             : subject && subject->getZone() ? subject->getZone()->getName()
                                                             : QString();
        // The remembered card may be recorded at either end of this move: a trigger set up after its card already
        // moved (the DelayedTrigger resolves after the ChangeZone that brought it in) remembers it where it arrived,
        // and one that watches the card leave remembers it where it was.
        const auto inZone = [&](const RememberedObject &object) {
            return object.zone == zone || (!destinationZone.isEmpty() && object.zone == destinationZone);
        };
        const auto holds = [&](const QList<RememberedObject> &list) {
            return std::any_of(list.cbegin(), list.cend(), [&](const RememberedObject &object) {
                const bool sameSubject =
                    subject && (object.serial != 0 ? object.serial == subject->getSerial() : object.card == subject);
                return sameSubject && !(object.serial == 0 && object.recorded && object.object.isNull()) &&
                       inZone(object) &&
                       (object.zoneChanges < 0 ||
                        // The leaving event names the count the card had as it left: that is the object it
                        // remembered (or the one after, when it was recorded where it arrived). A source that left
                        // and came back within one resolve is two changes on by the time the trigger is offered.
                        (eventZoneChanges >= 0
                             ? (object.zoneChanges == eventZoneChanges || object.zoneChanges == eventZoneChanges + 1)
                             : subject->getZoneChanges() - object.zoneChanges <= 1));
            });
        };
        if (entry.remembers) {
            facts.rememberedKnown = true;
            facts.isRemembered = holds(entry.remembered);
        }
        if (entry.imprints) {
            facts.imprintedKnown = true;
            facts.isImprinted = holds(entry.imprinted);
        }
        return;
    }
}

void expireEndOfCombatEffects(Server_Game *game, int fromPhase, int toPhase)
{
    constexpr int beginOfCombat = combat::FIRST_PHASE - 1;
    const bool inCombat = fromPhase >= beginOfCombat && fromPhase <= combat::LAST_PHASE;
    const bool leaves = toPhase < beginOfCombat || toPhase > combat::LAST_PHASE;
    if (!inCombat || !(leaves || (fromPhase == combat::LAST_PHASE && toPhase < fromPhase))) {
        return;
    }
    GameEventStorage ges;
    // CombatMana$ True ("until end of combat, you don't lose this mana") is over with the combat phase; the pool
    // emptying that follows this call drops it.
    for (Server_Player *player : serverrules::livePlayers(game)) {
        player->endCombatMana();
    }
    game->sweepDurations({DurationMoment::EndOfCombat}, ges);
}

namespace
{
/// The card a bound `ForgetOnCast$` effect is bound to while it still sits on the stack as the object it was bound to.
const Server_Card *boundSpellOf(Server_Game *game, const EffectStatic &entry)
{
    if (!entry.castBound) {
        return nullptr;
    }
    const Server_Card *spell = rememberedCard(game, entry.boundSpell);
    const Server_CardZone *zone = spell ? spell->getZone() : nullptr;
    return zone && zone->getName() == QLatin1String(ZoneNames::STACK) ? spell : nullptr;
}

QList<EffectStaticSource> buildEffectSources(Server_Game *game, const rules::CardScriptLibrary &library, bool scoped)
{
    QList<EffectStaticSource> sources;
    for (const EffectStatic &entry : game->getEffectStatics()) {
        if (entry.forgetOnCast.isEmpty() == scoped) {
            continue; // a `ForgetOnCast$` effect is read through scopedEffectStaticSources only
        }
        if (!entry.duration.appliesAt(game->turn().getActivePlayer(), game->turn().getTurnNumber())) {
            continue; // waits for its player's next turn ("during that player's next turn")
        }
        const Server_Card *scopedTo = scoped ? boundSpellOf(game, entry) : nullptr;
        if (scoped && !scopedTo) {
            continue; // waiting for its spell (or spent): applies to nothing
        }
        auto *controller = qobject_cast<Server_Player *>(game->getPlayers().value(entry.controllerId, nullptr));
        const Server_Card *card = effectSourceCard(game, entry);
        const bool detached = !card && entry.detachedSource && !entry.sourceName.isEmpty();
        if (!controller || controller->getConceded() || (!card && !detached)) {
            continue;
        }
        const rules::CardFace *face = card ? entryFaceOf(library, card, entry) : detachedFaceOf(library, entry);
        const QString displayName = card ? card->getName() : entry.sourceName;
        for (const QString &name : entry.statics) {
            if (!face || !face->svars.contains(name)) {
                continue;
            }
            const rules::ScriptAbility ability = rules::effectStaticLine(face->svars.value(name));
            if (!ability.isValid() || ability.kind != QLatin1String("Mode")) {
                continue;
            }
            // Detached (retired token) sources only emit statics whose server readers are null-card-safe.
            if (detached && ability.api != QLatin1String("CantPreventDamage") &&
                ability.api != QLatin1String("CantBeActivated")) {
                continue;
            }
            QString what = rules::EffectStaticsLinkSpec(ability).description().trimmed();
            if (what.isEmpty()) {
                what = ability.api;
            }
            EffectStaticSource source{controller,
                                      card,
                                      face,
                                      ability,
                                      QStringLiteral("%1: %2").arg(displayName, what),
                                      displayName,
                                      entry.remembers,
                                      {},
                                      entry.remembersPlayer,
                                      {},
                                      entry.timestamp};
            for (const RememberedObject &object : entry.remembered) {
                if (rememberedObjectPresent(game, object)) {
                    source.remembered.append(object.card);
                } else if (rememberedObjectCast(game, object)) {
                    source.rememberedCast.append(object.card);
                } else if (object.zone == QLatin1String(ZoneNames::TABLE) && object.zoneChanges >= 0) {
                    const Server_Card *left = rememberedCard(game, object);
                    if (left && left->getZoneChanges() - object.zoneChanges == 1) {
                        source.rememberedLeft.append(left);
                    }
                }
            }
            for (int playerId : entry.rememberedPlayers) {
                auto *rememberedPlayer = qobject_cast<Server_Player *>(game->getPlayers().value(playerId, nullptr));
                if (rememberedPlayer && !rememberedPlayer->getConceded()) {
                    source.rememberedPlayers.append(playerId);
                }
            }
            source.chosenNumber = entry.chosenNumber;
            source.chosenColor = entry.chosenColor;
            source.chosenName = entry.chosenName;
            source.rememberedNames = entry.rememberedNames;
            source.chosenPlayerId = entry.chosenPlayerId;
            source.imprints = entry.imprints;
            for (const RememberedObject &object : entry.imprinted) {
                if (rememberedObjectPresent(game, object)) {
                    source.imprinted.append(object.card);
                }
            }
            source.scopedTo = scopedTo;
            sources.append(source);
        }
    }
    return sources;
}
} // namespace

QList<EffectStaticSource> scopedEffectStaticSources(Server_Game *game, const rules::CardScriptLibrary &library)
{
    return buildEffectSources(game, library, true);
}

QList<EffectStaticSource> effectStaticSources(Server_Game *game, const rules::CardScriptLibrary &library)
{
    BoardEvalCache *cache = activeEvalCache(game, library);
    if (cache && cache->effectStatics) {
        return *cache->effectStatics;
    }
    QList<EffectStaticSource> sources = buildEffectSources(game, library, false);
    if (cache) {
        cache->effectStatics = sources;
    }
    return sources;
}

PermanentMemory permanentMemoryOf(const Server_Card *permanent)
{
    PermanentMemory memory;
    if (!permanent || !permanent->isRememberedKnown()) {
        return memory;
    }
    memory.known = true;
    for (Server_Card *card : permanent->getRememberedCards()) {
        memory.cards.append(card);
    }
    memory.players = permanent->getRememberedPlayers();
    return memory;
}

QList<EffectReplacementSource> effectReplacementSources(Server_Game *game, const rules::CardScriptLibrary &library)
{
    QList<EffectReplacementSource> sources;
    for (const EffectStatic &entry : game->getEffectStatics()) {
        if (entry.replacements.isEmpty()) {
            continue;
        }
        auto *controller = qobject_cast<Server_Player *>(game->getPlayers().value(entry.controllerId, nullptr));
        const Server_Card *card = effectSourceCard(game, entry);
        if (!controller || controller->getConceded() || !card) {
            continue;
        }
        const rules::CardFace *face = entryFaceOf(library, card, entry);
        EffectReplacementSource source{controller, card, face, {}, {}, {}, {}, {}};
        source.effectId = entry.id;
        source.rememberedCount = int(entry.remembered.size());
        source.leftCopyOrigin = entry.leftCopyOrigin;
        source.chosenNumber = entry.chosenNumber;
        source.chosenColor = entry.chosenColor;
        source.chosenName = entry.chosenName;
        for (const QString &name : entry.replacements) {
            const rules::EffectReplacementLine read =
                face ? rules::effectReplacementLine(face->svars.value(name), face->svars)
                     : rules::EffectReplacementLine();
            if (read.line.isValid()) {
                source.lines.append(read.line);
                source.needsRemembered.append({read.sourceRemembered, read.targetRemembered});
                source.needsRememberedCard.append(read.cardRemembered);
                source.needsImprinted.append({read.sourceImprinted, read.targetImprinted});
                source.retiresEffect.append(read.retiresEffect);
                source.gainsLife.append(read.gainsLife);
                source.needsRememberedPlayer.append(read.playerRemembered);
                source.needsSourceForm.append({read.sourceNotRemembered, read.sourceControllerRemembered});
                source.needsTargetController.append(read.targetOrControllerRemembered);
            }
        }
        for (const RememberedObject &object : entry.remembered) {
            if (rememberedObjectPresent(game, object) || rememberedSpellEntered(game, object)) {
                source.remembered.append(object.card);
            }
        }
        for (const RememberedObject &object : entry.imprinted) {
            if (rememberedObjectPresent(game, object)) {
                source.imprinted.append(object.card);
            }
        }
        for (int playerId : entry.rememberedPlayers) {
            auto *rememberedPlayer = qobject_cast<Server_Player *>(game->getPlayers().value(playerId, nullptr));
            if (rememberedPlayer && !rememberedPlayer->getConceded()) {
                source.rememberedPlayers.append(playerId);
            }
        }
        if (face && source.lines.size() == entry.replacements.size()) {
            sources.append(source);
        }
    }
    // R6a: replacement lines Continuous statics grant to other permanents (`AddReplacementEffect$`). The receiver is
    // the card the line is read for; the grantor's face holds its SVars. Only applied kinds are kept (the rules
    // report the rest as manual).
    const bool mayGrant = [&]() {
        if (BoardEvalCache *cache = activeEvalCache(game, library)) {
            ensureStaticIndex(*cache);
            return cache->anyReplacementGrantor;
        }
        for (const Server_Player *player : livePlayers(game)) {
            for (const Server_Card *card : serverrules::permanentsOf(player)) {
                const rules::CardFace *face = card->getFaceDown() ? nullptr : printedFaceOf(library, card);
                for (const rules::ScriptAbility &line : face ? face->statics : QList<rules::ScriptAbility>()) {
                    if (rules::EffectStaticsLinkSpec(line).hasAddReplacementEffect() ||
                        rules::EffectStaticsLinkSpec(line).hasAddReplacementEffects()) {
                        return true;
                    }
                }
            }
        }
        return false;
    }();
    if (mayGrant) {
        const StaticGrants grants(game, library, false, false, false, false, true);
        if (!grants.empty()) {
            for (Server_Player *player : livePlayers(game)) {
                for (const Server_Card *receiver : serverrules::permanentsOf(player)) {
                    if (receiver->getFaceDown() || receiver->isOfferedTrigger()) {
                        continue;
                    }
                    QList<rules::ScriptAbility> lines;
                    const rules::CardFace *face = nullptr;
                    for (const GrantedStatic &granted : grants.of(receiver)) {
                        if (granted.uncertain || !granted.face || !granted.ability.isValid()) {
                            continue;
                        }
                        lines.append(granted.ability);
                        face = granted.face;
                    }
                    if (lines.isEmpty() || !face) {
                        continue;
                    }
                    EffectReplacementSource source{player, receiver, face, {}, {}, {}, {}, {}};
                    source.lines = lines;
                    for (int i = 0; i < lines.size(); ++i) {
                        source.needsRemembered.append({false, false});
                        source.needsImprinted.append({false, false});
                        source.retiresEffect.append(false);
                        source.gainsLife.append(false);
                        source.needsSourceForm.append({false, false});
                        source.needsTargetController.append(false);
                    }
                    sources.append(source);
                }
            }
        }
    }
    return sources;
}

Server_Card *findCardByObject(Server_Game *game, const Server_Card *card)
{
    for (Server_Player *player : serverrules::livePlayers(game)) {
        for (Server_CardZone *zone : player->getZones()) {
            for (Server_Card *candidate : zone->getCards()) {
                if (candidate == card) {
                    return candidate;
                }
            }
        }
    }
    return nullptr;
}

/// @p card, or the merged component or stashed card it carries, whose serial is @p serial (a mutated-under or stashed
/// commander is still in the game, CR 903.3).
static Server_Card *serialInCardOrParts(Server_Card *card, quintptr serial)
{
    if (!card) {
        return nullptr;
    }
    if (card->getSerial() == serial) {
        return card;
    }
    for (Server_Card *component : card->getMergedCards()) {
        if (Server_Card *found = serialInCardOrParts(component, serial)) {
            return found;
        }
    }
    return serialInCardOrParts(card->getStashedCard(), serial);
}

Server_Card *findCardBySerial(Server_Game *game, quintptr serial, bool includeConceded)
{
    if (!game || serial == 0) {
        return nullptr;
    }
    for (Server_AbstractPlayer *abstractPlayer : game->getPlayers()) {
        auto *player = qobject_cast<Server_Player *>(abstractPlayer);
        if (!player || (player->getConceded() && !includeConceded)) {
            continue;
        }
        for (Server_CardZone *zone : player->getZones()) {
            for (Server_Card *candidate : zone->getCards()) {
                if (candidate->getSerial() == serial) {
                    return candidate;
                }
            }
        }
    }
    return nullptr;
}

Server_Card *findCommanderBySerial(Server_Game *game, quintptr serial)
{
    if (!game || serial == 0) {
        return nullptr;
    }
    for (Server_AbstractPlayer *abstractPlayer : game->getPlayers()) {
        auto *player = qobject_cast<Server_Player *>(abstractPlayer);
        if (!player) {
            continue;
        }
        for (Server_CardZone *zone : player->getZones()) {
            for (Server_Card *candidate : zone->getCards()) {
                if (Server_Card *found = serialInCardOrParts(candidate, serial)) {
                    return found;
                }
            }
        }
    }
    return nullptr;
}

Server_Card *findEffectSource(Server_Game *game, const EffectStatic &entry)
{
    if (entry.sourceSerial != 0) {
        return findCardBySerial(game, entry.sourceSerial);
    }
    return entry.sourceCard ? findCardByObject(game, entry.sourceCard) : nullptr;
}

bool isEffectSource(const EffectStatic &entry, const Server_Card *card)
{
    if (!card) {
        return false;
    }
    return entry.sourceSerial != 0 ? entry.sourceSerial == card->getSerial() : entry.sourceCard == card;
}

bool isRememberedCard(const RememberedObject &object, const Server_Card *card)
{
    if (!card) {
        return false;
    }
    return object.serial != 0 ? object.serial == card->getSerial() : object.card == card;
}

Server_Card *effectSourceCard(Server_Game *game, const EffectStatic &entry)
{
    const bool deleted = entry.sourceRecorded && entry.sourceObject.isNull();
    Server_Card *source = deleted ? nullptr : findEffectSource(game, entry);
    if (entry.hostZoneChanges >= 0) {
        const Server_CardZone *zone = source ? source->getZone() : nullptr;
        const bool holds = zone && zone->getName() == QLatin1String(ZoneNames::TABLE) &&
                           source->getZoneChanges() == entry.hostZoneChanges;
        if (holds && entry.duration.kind == Duration::Kind::WhileSource) {
            // AsLongAsControl / UntilUntaps: the source must also stay under its controller / stay tapped.
            const int controller = zone->getPlayer() ? zone->getPlayer()->getPlayerId() : -1;
            if ((entry.duration.sourceController >= 0 && controller != entry.duration.sourceController) ||
                (entry.duration.sourceTapped && !source->getTapped())) {
                return nullptr;
            }
        }
        return holds ? source : nullptr;
    }
    if (!source && entry.spellCopy) {
        // Never by id: the copy is gone for good, and the snapshot's zone lives as long as its owner plays.
        const auto *owner =
            qobject_cast<Server_Player *>(game->getPlayers().value(entry.spellCopy->getOwnerPlayerId(), nullptr));
        return owner && !owner->getConceded() ? entry.spellCopy.get() : nullptr;
    }
    if (source || entry.delayed) {
        return source;
    }
    return findCardInAnyZone(game, entry.sourcePlayerId, entry.sourceCardId);
}

std::shared_ptr<Server_Card> snapshotSpellCopy(const Server_Card *copy)
{
    Server_Player *owner = copy->getZone() ? qobject_cast<Server_Player *>(copy->getZone()->getPlayer()) : nullptr;
    Server_CardZone *graveyard = owner ? owner->getZones().value(ZoneNames::GRAVE) : nullptr;
    if (!graveyard) {
        return nullptr;
    }
    auto card =
        std::make_shared<Server_Card>(CardRef{copy->getName(), copy->getProviderId()}, copy->getId(), 0, 0, graveyard);
    card->setOwnerPlayerId(owner->getPlayerId());
    card->moveToThread(owner->thread());
    card->setActiveFace(copy->getActiveFace());
    card->setColor(copy->getColor());
    card->setTokenScript(copy->getTokenScript());
    card->setCopyOf(copy->getCopyOf());
    card->setCopyMods(copy->getCopyMods());
    card->setChosenType(copy->getChosenType());
    card->setChosenColor(copy->getChosenColor());
    card->setChosenName(copy->getChosenName());
    card->setChosenNumber(copy->getChosenNumber(), copy->getChosenNumberSecret());
    return card;
}

const rules::CardFace *
entryFaceOf(const rules::CardScriptLibrary &library, const Server_Card *card, const EffectStatic &entry)
{
    if (!entry.faceName.isEmpty() && !entry.faceScript.isEmpty()) {
        const auto lookup = library.find(entry.faceScript);
        if (lookup) {
            for (const rules::CardFace &face : lookup.script->faces) {
                if (face.name == entry.faceName) {
                    return &face;
                }
            }
            // KW-FUSE: an effect a fused spell made names the whole card ("A // B"), the face that holds both halves.
            if (lookup.script->isSplit() && entry.faceName == lookup.script->cockatriceName()) {
                if (const auto fused = fusedScriptOf(lookup.script)) {
                    return &fused->faces[0];
                }
            }
        }
    }
    return printedFaceOf(library, card);
}

const rules::CardFace *detachedFaceOf(const rules::CardScriptLibrary &library, const EffectStatic &entry)
{
    if (!entry.detachedSource) {
        return nullptr;
    }
    if (!entry.sourceTokenScript.isEmpty()) {
        const auto token = library.findToken(entry.sourceTokenScript);
        return token && !token->faces.isEmpty() ? &token->faces[0] : nullptr;
    }
    const QString scriptName = !entry.sourceCopyOf.isEmpty() ? entry.sourceCopyOf : entry.sourceName;
    if (scriptName.isEmpty()) {
        return nullptr;
    }
    const auto lookup = library.find(scriptName);
    if (!lookup || lookup.script->faces.isEmpty()) {
        return nullptr;
    }
    if (!entry.sourceActiveFace.isEmpty()) {
        for (const rules::CardFace &face : lookup.script->faces) {
            if (face.name == entry.sourceActiveFace) {
                return &face;
            }
        }
        if (lookup.script->isSplit() && entry.sourceActiveFace == lookup.script->cockatriceName()) {
            if (const auto fused = fusedScriptOf(lookup.script)) {
                return &fused->faces[0];
            }
        }
    }
    return lookup.face >= 0 ? &lookup.script->faces[lookup.face] : nullptr;
}

QList<EffectTriggerSource> effectTriggerSources(Server_Game *game, const rules::CardScriptLibrary &library)
{
    QList<EffectTriggerSource> sources;
    for (const EffectStatic &entry : game->getEffectStatics()) {
        if (entry.triggers.isEmpty() || !entry.armed || entry.fired) {
            continue;
        }
        // A boon offers one use at a time (BoonAmount$ is spent per offer), so no second offer is made while the
        // first is still on a stack: the same pending-offer test the delayed triggers use.
        if (entry.boon && game->delayedOfferPending(entry.id)) {
            continue;
        }
        auto *controller = qobject_cast<Server_Player *>(game->getPlayers().value(entry.controllerId, nullptr));
        Server_Card *card = effectSourceCard(game, entry);
        const bool detached = !card && entry.detachedSource && !entry.sourceName.isEmpty();
        if (!controller || controller->getConceded() || (!card && !detached)) {
            continue;
        }
        const rules::CardFace *face = card ? entryFaceOf(library, card, entry) : detachedFaceOf(library, entry);
        bool complete = face != nullptr;
        for (const QString &name : entry.triggers) {
            complete = complete && face->svars.contains(name);
        }
        if (complete) {
            // A card that left the battlefield has lost its active face, so an emblem made by a back face (an MDFC
            // planeswalker's -7) names that face from the entry's own face; the offer token must carry it.
            QString activeFace = card ? card->getActiveFace() : entry.sourceActiveFace;
            const QString sourceName = card ? card->getName() : entry.sourceName;
            if (activeFace.isEmpty() && !face->name.isEmpty()) {
                // KW-FUSE: the fused face carries the whole card's name ("A // B"), equal to the source's own, yet
                // it is still a face the offer must name once the card has left the stack and lost its active face.
                bool fusedFace = false;
                if (face->name == sourceName) {
                    const auto lookup = library.find(sourceName);
                    if (lookup) {
                        const auto fused = fusedScriptOf(lookup.script);
                        fusedFace = fused && face == &fused->faces[0];
                    }
                }
                if (face->name != sourceName || fusedFace) {
                    activeFace = face->name;
                }
            }
            sources.append({entry.id, controller, card, face, entry.triggers, entry.spentTriggers, entry.isPermanent(),
                            entry.delayed, entry.extraTurnDelayed, entry.delayedExecute, sourceName,
                            card ? card->getProviderId() : entry.sourceProviderId, activeFace, entry.chosenName,
                            entry.chosenColor});
        }
    }
    return sources;
}

namespace
{
int holderIdOf(const Server_Card *card)
{
    const Server_CardZone *zone = card ? card->getZone() : nullptr;
    return zone && zone->getPlayer() ? zone->getPlayer()->getPlayerId() : -1;
}

/// The one way a card is named in an effect line: every line goes to the whole table, so a face-down card is
/// "a face-down card" in the prose, and its name is left out of the typed fields.
QString publicName(const Server_Card *card)
{
    return effecthandlers::nameOf(card);
}

bool isFaceDownSource(const Server_Card *card)
{
    return card && card->getFaceDown();
}

/// @p name is what the line calls the source; "a face-down card" (what publicName says) is not a name.
void setEffectSource(EffectStaticInfo &info, const Server_Card *card, const QString &name)
{
    if (const int holder = holderIdOf(card); holder >= 0) {
        info.set_source_player_id(holder);
        info.set_source_card_id(card->getId());
    }
    if (!name.isEmpty() && !isFaceDownSource(card) && name != QLatin1String("a face-down card")) {
        info.set_source_card_name(name.toStdString());
    }
}

void setEffectSubject(EffectStaticInfo &info, const Server_Card *card)
{
    if (const int holder = holderIdOf(card); holder >= 0) {
        info.set_subject_player_id(holder);
        info.set_subject_card_id(card->getId());
    }
    if (card && !card->getFaceDown()) {
        info.set_subject_card_name(publicName(card).toStdString());
    }
}

EffectStaticLine effectLine(EffectStaticInfo::Kind kind, const QString &text)
{
    EffectStaticLine line;
    line.info.set_kind(kind);
    line.text = text;
    return line;
}
} // namespace

QList<EffectStaticLine> effectStaticLines(Server_Game *game, const rules::CardScriptLibrary &library)
{
    QList<EffectStaticLine> lines;
    for (const EffectStaticSource &source : effectStaticSources(game, library)) {
        // A face-down source's rules text would name it as well as its name would.
        const bool hidden = isFaceDownSource(source.card);
        EffectStaticLine line = effectLine(EffectStaticInfo::STATIC,
                                           hidden ? QStringLiteral("%1: effect in force").arg(publicName(source.card))
                                                  : source.description);
        setEffectSource(line.info, source.card, source.sourceName);
        QString what = hidden ? QString() : rules::EffectStaticsLinkSpec(source.ability).description().trimmed();
        what.replace(QLatin1String("CARDNAME"), source.sourceName);
        line.info.set_card_text(what.toStdString());
        lines.append(line);
    }
    for (const EffectStatic &entry : game->getEffectStatics()) {
        if (entry.exileLink && !entry.remembered.isEmpty() && rememberedObjectPresent(game, entry.remembered.first())) {
            const Server_Card *source = effectSourceCard(game, entry);
            EffectStaticLine line = effectLine(EffectStaticInfo::EXILE_LINK,
                                               QStringLiteral("%1: %2 stays exiled until it leaves the battlefield")
                                                   .arg(source ? publicName(source) : QStringLiteral("(source)"),
                                                        publicName(entry.remembered.first().card)));
            setEffectSource(line.info, source, publicName(source));
            setEffectSubject(line.info, entry.remembered.first().card);
            lines.append(line);
        }
    }
    for (const EffectReplacementSource &source : effectReplacementSources(game, library)) {
        for (const rules::ScriptAbility &ability : source.lines) {
            const QString name = publicName(source.card);
            QString what = isFaceDownSource(source.card)
                               ? QString()
                               : rules::EffectStaticsLinkSpec(ability).description().trimmed();
            what.replace(QLatin1String("CARDNAME"), name);
            EffectStaticLine line = effectLine(
                EffectStaticInfo::REPLACEMENT,
                QStringLiteral("%1: %2").arg(name, what.isEmpty() ? QStringLiteral("replacement effect") : what));
            setEffectSource(line.info, source.card, name);
            line.info.set_card_text(what.toStdString());
            lines.append(line);
        }
    }
    for (const EffectTriggerSource &source : effectTriggerSources(game, library)) {
        const QString firstSvar = source.face->svars.value(source.triggers.value(0));
        const rules::ScriptAbility parsed = source.extraTurnDelayed
                                                ? rules::extraTurnDelayedTriggerLine(firstSvar, source.delayedExecute)
                                                : rules::ScriptAbility::parse(firstSvar);
        const QString displayName = source.card ? publicName(source.card) : source.sourceName;
        QString what = isFaceDownSource(source.card)
                           ? QString()
                           : rules::EffectStaticsLinkSpec(parsed).triggerDescription().trimmed();
        what.replace(QLatin1String("CARDNAME"), displayName);
        const QString cardText = what;
        if (what.isEmpty()) {
            what = source.delayed     ? QStringLiteral("delayed trigger")
                   : source.permanent ? QStringLiteral("emblem")
                                      : QStringLiteral("trigger until end of turn");
        }
        EffectStaticLine line = effectLine(source.delayed     ? EffectStaticInfo::DELAYED_TRIGGER
                                           : source.permanent ? EffectStaticInfo::EMBLEM
                                                              : EffectStaticInfo::TRIGGER,
                                           QStringLiteral("%1: %2").arg(displayName, what));
        setEffectSource(line.info, source.card, displayName);
        line.info.set_card_text(cardText.toStdString());
        lines.append(line);
    }
    // Fog and Goad live as end-of-turn buffs on the game: listed so a reconnecting client sees them still in force.
    for (const EndOfTurnBuff &buff : game->buffs().getEotBuffs()) {
        const QString source = buff.sourceName.isEmpty() ? QStringLiteral("(effect)") : buff.sourceName;
        if (buff.combatFog) {
            EffectStaticLine line =
                effectLine(EffectStaticInfo::COMBAT_FOG,
                           QStringLiteral("%1: all combat damage this turn is prevented").arg(source));
            setEffectSource(line.info, nullptr, buff.sourceName);
            lines.append(line);
        }
        if (buff.goadedBy >= 0) {
            Server_Player *owner =
                qobject_cast<Server_Player *>(game->getPlayers().value(buff.targetPlayerId, nullptr));
            Server_CardZone *table = owner ? owner->getZones().value(ZoneNames::TABLE) : nullptr;
            const Server_Card *goaded = table ? table->getCard(buff.targetCardId) : nullptr;
            if (goaded) {
                EffectStaticLine line =
                    effectLine(EffectStaticInfo::GOAD,
                               QStringLiteral("%1: goaded (attacks each combat if able, and not the goader if able)")
                                   .arg(publicName(goaded)));
                setEffectSource(line.info, nullptr, buff.sourceName);
                line.info.set_source_player_id(buff.goadedBy);
                setEffectSubject(line.info, goaded);
                lines.append(line);
            }
        }
    }
    for (const EndStepDuty &duty : game->getEndStepDuties()) {
        const Server_Card *token = game->endStepDutyCard(duty);
        if (token) {
            const char *what = duty.what() == EndStepDuty::What::Exile            ? "exiled"
                               : duty.what() == EndStepDuty::What::Sacrifice      ? "sacrificed"
                               : duty.what() == EndStepDuty::What::RemoveCounters ? "stripped of its counters"
                               : duty.what() == EndStepDuty::What::ReturnToHand   ? "returned to its owner's hand"
                                                                                  : "destroyed";
            const char *when = duty.when() == EndStepDuty::When::EndOfCombat   ? "at end of combat"
                               : duty.when() == EndStepDuty::When::YourEndStep ? "at your next end step"
                               : duty.when() == EndStepDuty::When::YourUpkeep  ? "at your next upkeep"
                               : duty.when() == EndStepDuty::When::Cleanup     ? "in the cleanup step"
                                                                           : "at the beginning of the next end step";
            // A duty a permanent holds on itself (may-flash sacrifice, AtEOT$) records its own name as the source.
            const QString from =
                isFaceDownSource(token) && duty.source == token->getName() ? publicName(token) : duty.source;
            EffectStaticLine line =
                effectLine(EffectStaticInfo::END_STEP_DUTY, QStringLiteral("%1: %2 (from %3) is %4 %5")
                                                                .arg(publicName(token), publicName(token), from,
                                                                     QLatin1String(what), QLatin1String(when)));
            setEffectSource(line.info, nullptr, from);
            if (duty.creatorId >= 0) {
                line.info.set_source_player_id(duty.creatorId);
            }
            setEffectSubject(line.info, token);
            line.info.set_duty_what(
                duty.what() == EndStepDuty::What::Exile            ? EffectStaticInfo::DUTY_EXILE
                : duty.what() == EndStepDuty::What::Sacrifice      ? EffectStaticInfo::DUTY_SACRIFICE
                : duty.what() == EndStepDuty::What::RemoveCounters ? EffectStaticInfo::DUTY_REMOVE_COUNTERS
                : duty.what() == EndStepDuty::What::ReturnToHand   ? EffectStaticInfo::DUTY_RETURN_TO_HAND
                                                                   : EffectStaticInfo::DUTY_DESTROY);
            line.info.set_duty_when(duty.when() == EndStepDuty::When::EndOfCombat ? EffectStaticInfo::WHEN_END_OF_COMBAT
                                    : duty.when() == EndStepDuty::When::YourEndStep
                                        ? EffectStaticInfo::WHEN_YOUR_END_STEP
                                    : duty.when() == EndStepDuty::When::YourUpkeep ? EffectStaticInfo::WHEN_YOUR_UPKEEP
                                    : duty.when() == EndStepDuty::When::Cleanup    ? EffectStaticInfo::WHEN_CLEANUP
                                                                                : EffectStaticInfo::WHEN_NEXT_END_STEP);
            if (from != QLatin1String("a face-down card")) {
                line.info.set_duty_source(from.toStdString());
            }
            lines.append(line);
        }
    }
    return lines;
}

QStringList effectDescriptions(Server_Game *game, const rules::CardScriptLibrary &library)
{
    QStringList texts;
    for (const EffectStaticLine &line : effectStaticLines(game, library)) {
        texts.append(line.text);
    }
    return texts;
}

namespace
{
/// Sets the binding of the effect @p id, keeping its place in the list (the list is only reachable whole).
void replaceEntry(Server_Game *game, int id, bool bound, const RememberedObject &spell)
{
    const QList<EffectStatic> &entries = game->getEffectStatics();
    for (int i = 0; i < entries.size(); ++i) {
        if (entries[i].id == id) {
            EffectStatic entry = entries[i];
            entry.castBound = bound;
            entry.boundSpell = spell;
            game->removeEffectStaticById(id);
            game->insertEffectStaticAt(i, entry);
            return;
        }
    }
}
} // namespace

void bindForgetOnCast(Server_Game *game,
                      const rules::CardScriptLibrary &library,
                      const Server_Player *caster,
                      Server_Card *spell)
{
    if (!game || !caster || !spell || spell->getFaceDown()) {
        return;
    }
    bool changed = false;
    std::optional<rules::SpellFacts> spellFacts;
    const QList<EffectStatic> candidates = game->getEffectStatics(); // a copy: binding rewrites the list
    for (const EffectStatic &constEntry : candidates) {
        if (constEntry.forgetOnCast.isEmpty() || constEntry.castBound ||
            constEntry.controllerId != caster->getPlayerId()) {
            continue;
        }
        if (!spellFacts) {
            spellFacts = spellFactsOf(library, spell, true);
        }
        rules::CardFacts facts = spellFacts->card;
        facts.youControl = true;
        facts.isSource = false;
        if (const Server_Card *host = effectSourceCard(game, constEntry)) {
            facts.sourceChosenType = host->getChosenType();
        }
        const rules::ValidSelector selector = rules::ValidSelector::parse(constEntry.forgetOnCast);
        if (!selector.isSupported() || selector.matches(facts) != rules::Match::Yes) {
            continue; // an Unknown answer leaves the effect waiting: it is not bound to a spell it may not name
        }
        replaceEntry(game, constEntry.id, true, recordObject(spell));
        changed = true;
    }
    if (changed) {
        invalidateActiveEvalCache(game);
    }
}

void unbindForgetOnCast(Server_Game *game, const Server_Card *spell)
{
    bool changed = false;
    const QList<EffectStatic> entries = game->getEffectStatics();
    for (const EffectStatic &entry : entries) {
        if (entry.castBound && (entry.boundSpell.serial != 0 ? entry.boundSpell.serial == spell->getSerial()
                                                             : entry.boundSpell.card == spell)) {
            replaceEntry(game, entry.id, false, {});
            changed = true;
        }
    }
    if (changed) {
        invalidateActiveEvalCache(game);
    }
}

void endSpentForgetOnCast(Server_Game *game)
{
    const QList<EffectStatic> entries = game->getEffectStatics();
    for (int i = entries.size() - 1; i >= 0; --i) {
        const EffectStatic &entry = entries[i];
        if (!entry.castBound || boundSpellOf(game, entry)) {
            continue;
        }
        game->removeEffectStaticById(entry.id);
        invalidateActiveEvalCache(game);
        if (game->getCommandResolveDepth() > 0 && game->hasResolveHistory() &&
            game->lastResolveRecord().kind == ResolveRecord::Spell) {
            ResolveUndoStep step =
                effecthandlers::handlerStep(QStringLiteral("EffectStatic"), entry.controllerId, entry.sourceCardId);
            step.data.insert(QStringLiteral("ended"), true);
            step.data.insert(QStringLiteral("endedIndex"), i);
            step.data.insert(QStringLiteral("endedMoment"), game->effectsNextMoment());
            step.data.insert(QStringLiteral("endedEntry"), QVariant::fromValue(entry));
            game->addToResolve(game->getResolveDepth(), {}, {step});
        }
    }
}

QList<EffectAbilitySource>
effectAbilitiesOf(Server_Game *game, const rules::CardScriptLibrary &library, const Server_Card *emblem)
{
    QList<EffectAbilitySource> result;
    const Server_CardZone *zone = emblem ? emblem->getZone() : nullptr;
    if (!game || !zone || !zone->getPlayer()) {
        return result;
    }
    const int controllerId = zone->getPlayer()->getPlayerId();
    for (const EffectStatic &entry : game->getEffectStatics()) {
        if (entry.abilities.isEmpty() || entry.emblemCardId != emblem->getId() || entry.controllerId != controllerId) {
            continue;
        }
        Server_Card *card = effectSourceCard(game, entry);
        const rules::CardFace *face = card ? entryFaceOf(library, card, entry) : nullptr;
        if (!face) {
            continue;
        }
        for (const QString &name : entry.abilities) {
            if (!face->svars.contains(name)) {
                continue;
            }
            const rules::ScriptAbility line = rules::ScriptAbility::parse(face->svars.value(name));
            if (line.isValid()) {
                result.append({face, name, line, entry.id});
            }
        }
    }
    return result;
}

bool isEffectEmblemCard(Server_Game *game, const Server_Card *card)
{
    const Server_CardZone *zone = card ? card->getZone() : nullptr;
    if (!game || !zone || !zone->getPlayer()) {
        return false;
    }
    const int controllerId = zone->getPlayer()->getPlayerId();
    for (const EffectStatic &entry : game->getEffectStatics()) {
        if (entry.emblemCardId == card->getId() && entry.controllerId == controllerId) {
            return true;
        }
    }
    return false;
}

ResolveUndoStep effectEndedStep(Server_Game *game, const EffectStatic &entry, int index)
{
    ResolveUndoStep step =
        effecthandlers::handlerStep(QStringLiteral("EffectStatic"), entry.controllerId, entry.sourceCardId);
    step.data.insert(QStringLiteral("ended"), true);
    step.data.insert(QStringLiteral("endedIndex"), index);
    step.data.insert(QStringLiteral("endedMoment"), game->effectsNextMoment());
    step.data.insert(QStringLiteral("endedEntry"), QVariant::fromValue(entry));
    return step;
}

bool witherDamageActive(Server_Game *game, const rules::CardScriptLibrary &library)
{
    BoardEvalCache *cache = activeEvalCache(game, library);
    if (cache && cache->witherDamage) {
        return *cache->witherDamage;
    }
    const auto keep = [cache](bool active) {
        if (cache) {
            cache->witherDamage = active;
        }
        return active;
    };
    for (Server_Player *player : serverrules::livePlayers(game)) {
        for (const Server_Card *holder : permanentsOf(player)) {
            if (holder->getFaceDown()) {
                continue;
            }
            const rules::CardFace *face = faceOf(library, holder);
            for (const rules::ScriptAbility &line : face ? face->statics : QList<rules::ScriptAbility>()) {
                if (rules::isWitherDamageStatic(line)) {
                    return keep(true);
                }
            }
        }
    }
    return keep(false);
}

} // namespace serverrules
