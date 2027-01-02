#include "server_journal.h"

#include "server_abstract_player.h"
#include "server_card.h"
#include "server_cardzone.h"
#include "server_game.h"
#include "server_rules_support.h"
#include "server_turn_service.h"

#include <libcockatrice/protocol/get_pb_extension.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/utility/zone_names.h>

namespace
{
void addRef(const Server_Game *game, int playerId, const QString &zoneName, int cardId, QList<JournalRef> &out)
{
    JournalRef ref;
    ref.playerId = playerId;
    ref.zone = zoneName;
    ref.cardId = cardId;
    const Server_AbstractPlayer *player = game->getPlayer(playerId);
    Server_CardZone *zone = player ? player->getZones().value(zoneName, nullptr) : nullptr;
    if (const Server_Card *card = zone ? zone->getCard(cardId) : nullptr) {
        ref.name = serverrules::publicIdentityOf(card).name;
        ref.zoneChanges = card->getZoneChanges();
    } else {
        ref.zoneChanges = -1; // not there: a replay can never match it
    }
    out.append(ref);
}
} // namespace

bool ServerJournal::isGated(const GameCommand &command)
{
    switch (static_cast<GameCommand::GameCommandType>(getPbExtension(command))) {
        case GameCommand::MOVE_CARD:
            return command.GetExtension(Command_MoveCard::ext).target_zone() == ZoneNames::STACK;
        case GameCommand::ACTIVATE_ABILITY:
        case GameCommand::RESOLVE_CARD:
        case GameCommand::PROMPT_RESPONSE:
            return true;
        case GameCommand::PAY_COST:
            return !command.GetExtension(Command_PayCost::ext).preview();
        default:
            return false;
    }
}

ServerJournal::Pending ServerJournal::begin(const Server_Game *game, int senderId, const GameCommand &command)
{
    Pending pending;
    if (!isGated(command)) {
        return pending;
    }
    pending.gated = true;
    pending.offersBefore = offerKeys(game);
    switch (static_cast<GameCommand::GameCommandType>(getPbExtension(command))) {
        case GameCommand::MOVE_CARD: {
            const Command_MoveCard &move = command.GetExtension(Command_MoveCard::ext);
            const int from = move.has_start_player_id() ? move.start_player_id() : senderId;
            for (int i = 0; i < move.cards_to_move().card_size(); ++i) {
                addRef(game, from, QString::fromStdString(move.start_zone()), move.cards_to_move().card(i).card_id(),
                       pending.refs);
            }
            break;
        }
        case GameCommand::ACTIVATE_ABILITY: {
            const Command_ActivateAbility &act = command.GetExtension(Command_ActivateAbility::ext);
            addRef(game, act.player_id() >= 0 ? act.player_id() : senderId, QString::fromStdString(act.zone()),
                   act.card_id(), pending.refs);
            break;
        }
        case GameCommand::RESOLVE_CARD:
            addRef(game, senderId, ZoneNames::STACK, command.GetExtension(Command_ResolveCard::ext).card_id(),
                   pending.refs);
            break;
        case GameCommand::PAY_COST:
            addRef(game, senderId, ZoneNames::STACK, command.GetExtension(Command_PayCost::ext).card_id(),
                   pending.refs);
            break;
        default:
            break;
    }
    if (!pending.refs.isEmpty()) {
        pending.cardName = pending.refs.first().name;
    }
    return pending;
}

void ServerJournal::record(const Server_Game *game, int senderId, const GameCommand &command, const Pending &pending)
{
    if (running || !pending.gated) {
        return;
    }
    if (turn != game->turn().getTurnNumber()) {
        entries.clear();
        turn = game->turn().getTurnNumber();
    }
    JournalEntry entry;
    entry.senderId = senderId;
    entry.command = command;
    entry.refs = pending.refs;
    entry.cardName = pending.cardName;
    for (const QPair<int, int> &key : offerKeys(game)) {
        if (!pending.offersBefore.contains(key)) {
            ++entry.newOffers;
        }
    }
    entry.opensPrompt = game->getPendingResolve() != nullptr;
    entries.append(entry);
    if (entries.size() > MaxEntries) {
        entries.removeFirst();
    }
}

void ServerJournal::expire(const Server_Game *game)
{
    if (turn != game->turn().getTurnNumber()) {
        entries.clear();
        turn = game->turn().getTurnNumber();
    }
}

void ServerJournal::clear()
{
    entries.clear();
    turn = -1;
}

QList<QPair<int, int>> ServerJournal::offerKeys(const Server_Game *game)
{
    QList<QPair<int, int>> keys;
    const QMap<int, Server_AbstractPlayer *> players = game->getPlayers();
    for (const Server_AbstractPlayer *player : players) {
        const Server_CardZone *stack = player->getZones().value(ZoneNames::STACK, nullptr);
        for (const Server_Card *card : stack ? stack->getCards() : QList<Server_Card *>()) {
            if (card->isOfferedTrigger() || card->isOfferedAbility()) {
                keys.append({player->getPlayerId(), card->getId()});
            }
        }
    }
    return keys;
}
