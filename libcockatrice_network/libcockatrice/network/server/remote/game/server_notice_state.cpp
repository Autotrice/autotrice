#include "server_notice_state.h"

#include "../server.h"
#include "../server_room.h"
#include "server_abstract_participant.h"
#include "server_card.h"
#include "server_cardzone.h"
#include "server_counter.h"
#include "server_game.h"
#include "server_player.h"
#include "server_rules_support.h"
#include "server_saga.h"

#include <QRegularExpression>
#include <algorithm>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/zone_names.h>

namespace
{
const Server_Card *cardIn(const Server_Game &game, int playerId, const char *zoneName, int cardId)
{
    const Server_AbstractPlayer *player = game.getPlayer(playerId);
    const Server_CardZone *zone = player ? player->getZones().value(QString::fromLatin1(zoneName)) : nullptr;
    if (!zone) {
        return nullptr;
    }
    // Not Server_CardZone::getCard: on a hidden zone (the library) its argument is a position, not a card id.
    for (const Server_Card *card : zone->getCards()) {
        if (card->getId() == cardId) {
            return card;
        }
    }
    return nullptr;
}

const Server_Card *cardIn(const Server_Game &game, int playerId, const QString &zoneName, int cardId)
{
    return cardIn(game, playerId, zoneName.toLatin1().constData(), cardId);
}

/// Whether @p playerId has a card with @p cardId anywhere but on the stack.
bool holdsOffStack(const Server_Game &game, int playerId, int cardId)
{
    const Server_AbstractPlayer *player = game.getPlayer(playerId);
    if (!player) {
        return false;
    }
    const auto &zones = player->getZones();
    return std::any_of(zones.cbegin(), zones.cend(), [cardId](const Server_CardZone *zone) {
        if (zone->getName() == QLatin1String(ZoneNames::STACK)) {
            return false;
        }
        const auto &cards = zone->getCards();
        return std::any_of(cards.cbegin(), cards.cend(),
                           [cardId](const Server_Card *card) { return card->getId() == cardId; });
    });
}

int recordMarkFor(const Server_Game &game, const NoticeSpells &spells)
{
    const int latest = game.nextUndoEntryId() - 1;
    if (spells.minRecordId >= 0) {
        return latest >= spells.minRecordId ? latest : -1;
    }
    return latest;
}

bool undoneBy(int recordMark, int casterId, int cardId, const NoticeSpells &spells)
{
    if (spells.undoneFromRecordId >= 0 && recordMark >= 0 && recordMark >= spells.undoneFromRecordId) {
        return true;
    }
    // Notices flushed before their resolve record existed carry no recordMark; match by the undone spell instead.
    return recordMark < 0 && cardId >= 0 && spells.undone.contains({casterId, cardId});
}
} // namespace

bool NoticeState::isMoveNoticeReason(const QString &reason)
{
    static const QRegularExpression moveReason(
        QStringLiteral("^(?:plot|plotted|foretell|foretold|companion|manual move)\\b"));
    return moveReason.match(reason).hasMatch();
}

void NoticeState::recordRefusal(const Server_Game &game,
                                const Event_GameLogNotice &notice,
                                int playerId,
                                GameEventStorageItem::EventRecipients recipients,
                                int privatePlayerId,
                                int refusedCardId)
{
    const int cardId = notice.has_card_id() ? notice.card_id() : refusedCardId;
    const bool toPrivate = recipients.testFlag(GameEventStorageItem::SendToPrivate);
    const bool toOthers = recipients.testFlag(GameEventStorageItem::SendToOthers);
    // A card id is only unique per player, so a refusal about a card in another zone must not be matched to a spell.
    const bool offStack = !notice.zone_name().empty() && notice.zone_name() != ZoneNames::STACK;
    if (notice.move_notice() || offStack || cardId < 0) {
        return;
    }
    OpenResolveRefusal copy;
    copy.set_card_id(cardId);
    copy.set_card_name(notice.card_name());
    copy.set_reason(notice.reason());

    if (!toPrivate) {
        // The redacted copy follows the full one, about the same actor's refusal. The full one may have gone to another
        // player (a responder who isn't the caster). Card ids are only unique per player, so take the latest one.
        for (auto it = refusedSpells.rbegin(); it != refusedSpells.rend(); ++it) {
            // (No player on the event when it names the card to everyone else: then the latest refusal with this id.)
            if (it->cardId == cardId && it->audienceId != -1 && (playerId < 0 || it->actorId == playerId)) {
                copy.set_player_id(it->ownerId);
                it->others = copy;
                break;
            }
        }
        return;
    }

    // The spell must be the actor's own or have the notice's name; among those, both beats the name, and the name
    // beats the actor.
    const Server_Card *spell = nullptr;
    int ownerId = -1;
    int best = 0;
    for (const auto *player : game.getPlayers()) {
        const Server_Card *card = cardIn(game, player->getPlayerId(), ZoneNames::STACK, cardId);
        if (!card) {
            continue;
        }
        const int score =
            (card->getName().toStdString() == notice.card_name() ? 2 : 0) + (player->getPlayerId() == playerId ? 1 : 0);
        if (score > best) {
            best = score;
            spell = card;
            ownerId = player->getPlayerId();
        }
    }
    // An actor who has that id somewhere else was refused for that card, not for a namesake on another's stack.
    if (!spell || (ownerId != playerId && holdsOffStack(game, playerId, cardId))) {
        return;
    }
    refusedSpells.removeIf([&](const Refusal &r) { return r.ownerId == ownerId && r.cardId == cardId; });
    copy.set_player_id(ownerId);
    Refusal refusal;
    refusal.ownerId = ownerId;
    refusal.actorId = playerId;
    refusal.cardId = cardId;
    refusal.stackName = spell->getName();
    refusal.full = copy;
    if (toOthers) {
        refusal.others = copy;
    } else {
        refusal.audienceId = privatePlayerId;
    }
    refusedSpells.append(refusal);
}

void NoticeState::recordPartial(const Event_GameLogNotice &notice,
                                int playerId,
                                GameEventStorageItem::EventRecipients recipients,
                                int privatePlayerId,
                                const NoticeSpells &spells,
                                int recordMark)
{
    const QString warning = QString::fromStdString(notice.reason()).trimmed();
    if (warning.isEmpty()) {
        return;
    }
    const auto cardName = QString::fromStdString(notice.card_name());
    // The spell being resolved, which an undo names; the notice's own card may be one the spell moved.
    const int cardId = spells.cardId >= 0 ? spells.cardId : notice.has_card_id() ? notice.card_id() : -1;
    const bool toPrivate = recipients.testFlag(GameEventStorageItem::SendToPrivate);
    const bool toOthers = recipients.testFlag(GameEventStorageItem::SendToOthers);
    // The redacted copy follows the full one and must not replace it.
    if (!toPrivate && partial && partial->audienceId != -1 && partial->cardId == cardId &&
        (playerId < 0 || partial->playerId == playerId)) {
        partial->others = Partial::Text{cardName, warning};
        return;
    }
    Partial next;
    next.playerId = playerId;
    next.cardId = cardId;
    next.casterId = spells.casterId >= 0 ? spells.casterId : playerId;
    next.recordMark = recordMark;
    next.full = {cardName, warning};
    if (toPrivate && !toOthers) {
        next.audienceId = privatePlayerId;
    } else {
        next.others = next.full;
    }
    partial = next;
}

void NoticeState::record(const Server_Game &game,
                         const Event_GameLogNotice &notice,
                         int playerId,
                         GameEventStorageItem::EventRecipients recipients,
                         int privatePlayerId,
                         const NoticeSpells &spells)
{
    const auto cardName = QString::fromStdString(notice.card_name());
    switch (notice.notice_type()) {
        case Event_GameLogNotice::RESOLVE_REFUSED:
            recordRefusal(game, notice, playerId, recipients, privatePlayerId, spells.cardId);
            break;
        case Event_GameLogNotice::CARD_RESOLVED:
            // (owner, id): the event's player's own spell, or one whose owner's stack no longer holds it.
            if (notice.has_card_id()) {
                refusedSpells.removeIf([&](const Refusal &r) {
                    return r.cardId == notice.card_id() &&
                           (r.ownerId == playerId || !cardIn(game, r.ownerId, ZoneNames::STACK, r.cardId));
                });
            }
            break;
        case Event_GameLogNotice::CARD_PARTIALLY_RESOLVED:
            recordPartial(notice, playerId, recipients, privatePlayerId, spells, game.nextUndoEntryId() - 1);
            break;
        case Event_GameLogNotice::RESOLVE_UNDONE:
        case Event_GameLogNotice::COMBAT_DAMAGE_UNDONE:
            // Whoever undoes. Recorded since the oldest record taken back, or about one of the resolves taken back
            // (a question that timed out warns before its record exists).
            if (partial && spells.undoneFromRecordId >= 0 &&
                (partial->recordMark >= spells.undoneFromRecordId ||
                 (partial->cardId >= 0 && spells.undone.contains({partial->casterId, partial->cardId})))) {
                partial.reset();
            }
            emptyLibrary.removeIf(
                [&](const EmptyLibrary &e) { return undoneBy(e.recordMark, e.casterId, e.cardId, spells); });
            gameEnds.removeIf(
                [&](const GameEnd &end) { return undoneBy(end.recordMark, end.casterId, end.cardId, spells); });
            break;
        case Event_GameLogNotice::COMMANDER_ZONE_CHANGE: {
            const Server_Card *card =
                notice.has_card_id()
                    ? cardIn(game, playerId, QString::fromStdString(notice.zone_name()), notice.card_id())
                    : nullptr;
            if (!card) {
                break;
            }
            const QString zoneName = QString::fromStdString(notice.zone_name());
            const bool shuffledSinceQueued = zoneName == QLatin1String(ZoneNames::DECK) && spells.shuffleCount >= 0 &&
                                             spells.shuffleCount != shuffleCounts.value(playerId, 0);
            QList<Offer> &offers = commanderReturns[playerId];
            offers.removeIf([&](const Offer &o) { return o.cardId == notice.card_id(); });
            offers.append({notice.card_id(), zoneName, cardName, card->getName(), 0, !shuffledSinceQueued});
            break;
        }
        case Event_GameLogNotice::SBA_SAGA_SACRIFICE: {
            const Server_Card *card = cardIn(game, playerId, ZoneNames::TABLE, notice.card_id());
            if (!card) {
                break;
            }
            QList<Offer> &offers = sagaSacrifices[playerId];
            offers.removeIf([&](const Offer &o) { return o.cardId == notice.card_id(); });
            offers.append({notice.card_id(), {}, cardName, card->getName(), notice.value(), true});
            break;
        }
        case Event_GameLogNotice::GAME_END_EFFECT: {
            // "restarts the game" is only a log line.
            if (notice.reason() != "wins" && notice.reason() != "loses") {
                break;
            }
            const GameEnd end{playerId,
                              cardName,
                              notice.reason() == "wins",
                              recordMarkFor(game, spells),
                              spells.casterId >= 0 ? spells.casterId : playerId,
                              spells.cardId};
            for (const GameEnd &known : gameEnds) {
                if (known.playerId == end.playerId && known.cardName == end.cardName && known.wins == end.wins &&
                    known.recordMark == end.recordMark && known.casterId == end.casterId &&
                    known.cardId == end.cardId) {
                    return;
                }
            }
            gameEnds.append(end);
            break;
        }
        default:
            if (const auto alert = lethalAlertOf(notice.notice_type())) {
                if (*alert == LethalAlert::EMPTY_LIBRARY) {
                    const EmptyLibrary next{playerId, recordMarkFor(game, spells),
                                            spells.casterId >= 0 ? spells.casterId : playerId, spells.cardId};
                    const bool exists =
                        std::any_of(emptyLibrary.cbegin(), emptyLibrary.cend(), [&](const EmptyLibrary &e) {
                            return e.playerId == next.playerId && e.recordMark == next.recordMark &&
                                   e.casterId == next.casterId && e.cardId == next.cardId;
                        });
                    if (!exists) {
                        emptyLibrary.append(next);
                    }
                } else {
                    lethal.insert({playerId, *alert});
                }
            }
            break;
    }
}

void NoticeState::turnStarted(int playerId)
{
    partial.reset();
    commanderReturns.remove(playerId);
}

int NoticeState::libraryShuffleCount(int playerId) const
{
    return shuffleCounts.value(playerId, 0);
}

void NoticeState::libraryShuffled(int playerId)
{
    shuffleCounts[playerId] = shuffleCounts.value(playerId, 0) + 1;
    auto it = commanderReturns.find(playerId);
    if (it == commanderReturns.end()) {
        return;
    }
    for (Offer &offer : *it) {
        if (offer.zoneName == QLatin1String(ZoneNames::DECK)) {
            offer.positionKnown = false;
        }
    }
}

void NoticeState::drawUndone(int playerId)
{
    emptyLibrary.removeIf([&](const EmptyLibrary &e) { return e.playerId == playerId; });
}

void NoticeState::stackCardRemoved(int ownerId, int cardId)
{
    refusedSpells.removeIf([&](const Refusal &r) { return r.ownerId == ownerId && r.cardId == cardId; });
}

void NoticeState::clearPlayer(int playerId)
{
    refusedSpells.removeIf([&](const Refusal &r) { return r.ownerId == playerId; });
    if (partial && partial->playerId == playerId) {
        partial.reset();
    }
    commanderReturns.remove(playerId);
    sagaSacrifices.remove(playerId);
    emptyLibrary.removeIf([&](const EmptyLibrary &e) { return e.playerId == playerId; });
    lethal.removeIf([&](const QPair<int, int> &flag) { return flag.first == playerId; });
    gameEnds.removeIf([&](const GameEnd &end) { return end.playerId == playerId; });
}

void NoticeState::clearAll()
{
    *this = NoticeState();
}

void NoticeState::fill(Event_GameStateChanged &event,
                       const Server_Game &game,
                       const Server_AbstractParticipant *recipient,
                       bool omniscient) const
{
    for (const Refusal &refusal : refusedSpells) {
        const Server_Card *spell = cardIn(game, refusal.ownerId, ZoneNames::STACK, refusal.cardId);
        if (!spell || spell->getName() != refusal.stackName) {
            continue;
        }
        const bool full = omniscient || refusal.audienceId == -1 ||
                          (recipient && game.canSeePrivateEventsFor(recipient, refusal.audienceId));
        if (full) {
            event.add_resolve_refusals()->CopyFrom(refusal.full);
        } else if (refusal.others) {
            event.add_resolve_refusals()->CopyFrom(*refusal.others);
        }
    }

    if (partial) {
        const bool full = omniscient || partial->audienceId == -1 ||
                          (recipient && game.canSeePrivateEventsFor(recipient, partial->audienceId));
        const Partial::Text *text = full ? &partial->full : partial->others ? &*partial->others : nullptr;
        if (text) {
            PartialResolveReminder *reminder = event.mutable_partial_reminder();
            reminder->set_card_name(text->cardName.toStdString());
            reminder->set_player_id(partial->playerId);
            reminder->set_warning(text->warning.toStdString());
        }
    }

    // The offers are the recipient's own to answer.
    const int own = !omniscient && recipient ? recipient->getPlayerId() : -1;
    for (const Offer &offer : commanderReturns.value(own)) {
        const Server_Card *card = cardIn(game, own, offer.zoneName, offer.cardId);
        if (!card || card->getName() != offer.cardAtZone) {
            continue;
        }
        CommanderReturnOffer *out = event.add_commander_returns();
        out->set_card_id(offer.cardId);
        out->set_zone_name(offer.zoneName.toStdString());
        // Omit position once the library has been shuffled so reconnecting cannot leak where the commander landed,
        // while keeping the offer open (e.g., Chaos Warp both puts the commander into the library and shuffles).
        if (offer.positionKnown) {
            const Server_CardZone *zone = card->getZone();
            out->set_position(zone->getCards().indexOf(const_cast<Server_Card *>(card)));
        }
        out->set_card_name(offer.cardName.toStdString());
    }
    const Server_Room *room = game.getRoom();
    const rules::CardScriptLibrary *library =
        room && room->getServer() ? room->getServer()->getCardScriptLibrary() : nullptr;
    auto *controller = qobject_cast<Server_Player *>(game.getPlayer(own));
    for (const Offer &offer : sagaSacrifices.value(own)) {
        const Server_Card *card = cardIn(game, own, ZoneNames::TABLE, offer.cardId);
        if (!card || card->getName() != offer.cardAtZone) {
            continue;
        }
        if (library && controller) {
            const rules::CardFace *printedSaga = serverrules::printedFaceOf(*library, card);
            const rules::CardFace *sagaFace = printedSaga && printedSaga->types.contains(QLatin1String("Saga"))
                                                  ? serverrules::faceOf(*library, card)
                                                  : nullptr;
            if (!sagaFace || !sagaChaptersAwaitingSacrifice(card, *sagaFace, controller)) {
                continue;
            }
        }
        SagaSacrificeOffer *out = event.add_saga_sacrifices();
        out->set_card_id(offer.cardId);
        out->set_card_name(offer.cardName.toStdString());
        out->set_chapters(offer.chapters);
    }

    QList<QPair<int, int>> flags(lethal.begin(), lethal.end());
    QSet<int> emptyPlayers;
    for (const EmptyLibrary &entry : emptyLibrary) {
        if (!emptyPlayers.contains(entry.playerId)) {
            emptyPlayers.insert(entry.playerId);
            flags.append({entry.playerId, LethalAlert::EMPTY_LIBRARY});
        }
    }
    std::sort(flags.begin(), flags.end());
    for (const auto &[playerId, reason] : flags) {
        const auto *player = qobject_cast<const Server_Player *>(game.getPlayer(playerId));
        if (!player || player->getConceded()) {
            continue;
        }
        bool stillTrue = true;
        if (reason == LethalAlert::LIFE) {
            stillTrue = player->hasLifeCounter() && player->getLifeTotal() <= 0;
        } else if (reason == LethalAlert::POISON) {
            const Server_Counter *poison = player->getCounters().value(player->getPoisonCounterId(), nullptr);
            stillTrue = poison && poison->getCount() >= Server_Player::POISON_LETHAL;
        } else if (reason == LethalAlert::COMMANDER_DAMAGE) {
            stillTrue = player->hasLethalCommanderDamage();
        }
        if (stillTrue) {
            LethalAlert *alert = event.add_lethal_alerts();
            alert->set_player_id(playerId);
            alert->set_reason(static_cast<LethalAlert::Reason>(reason));
        }
    }

    QList<const GameEnd *> emittedEnds;
    for (const GameEnd &end : gameEnds) {
        if (!game.getPlayer(end.playerId)) {
            continue;
        }
        const bool duplicate = std::any_of(emittedEnds.cbegin(), emittedEnds.cend(), [&](const GameEnd *seen) {
            return seen->playerId == end.playerId && seen->cardName == end.cardName && seen->wins == end.wins;
        });
        if (duplicate) {
            continue;
        }
        emittedEnds.append(&end);
        GameEndEffectInfo *info = event.add_game_end_effects();
        info->set_player_id(end.playerId);
        info->set_card_name(end.cardName.toStdString());
        info->set_wins(end.wins);
    }
}
