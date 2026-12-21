#include "undo_entries.h"

#include "server_card.h"
#include "server_card_effects.h"
#include "server_cardzone.h"
#include "server_game.h"

#include <libcockatrice/protocol/get_pb_extension.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_create_token.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_zone.pb.h>
#include <libcockatrice/utility/zone_names.h>

namespace undoentries
{

namespace
{
QString zoneWord(const QString &zone)
{
    if (zone == ZoneNames::TABLE) {
        return QStringLiteral("the battlefield");
    }
    if (zone == ZoneNames::GRAVE) {
        return QStringLiteral("the graveyard");
    }
    if (zone == ZoneNames::EXILE) {
        return QStringLiteral("exile");
    }
    if (zone == ZoneNames::HAND) {
        return QStringLiteral("hand");
    }
    if (zone == ZoneNames::DECK) {
        return QStringLiteral("the library");
    }
    if (zone == ZoneNames::STACK) {
        return QStringLiteral("the stack");
    }
    return zone;
}

/// The name of a card for a label. @p hidden is set when the name was read from a zone only its owner may look into
/// (hand, library, a face-down card): the entry then names it to its actor and a judge only, like a face-down spell.
QString cardNameIn(Server_Game *game, int playerId, const QString &zoneName, int cardId, bool &hidden)
{
    const Server_AbstractPlayer *player = game->getPlayer(playerId);
    Server_CardZone *zone = player ? player->getZones().value(zoneName, nullptr) : nullptr;
    const Server_Card *card = zone ? zone->getCard(cardId) : nullptr;
    if (!card || card->getFaceDown()) {
        return QStringLiteral("a card");
    }
    if (zone->getType() != ServerInfo_Zone::PublicZone) {
        hidden = true;
    }
    return card->getName();
}
} // namespace

static QString labelWithHiddenFlag(Server_Game *game, int playerId, const GameCommand &command, bool &hidden);

QString labelForCommand(Server_Game *game, int playerId, const GameCommand &command, bool *hidden)
{
    bool nameHidden = false;
    const QString label = labelWithHiddenFlag(game, playerId, command, nameHidden);
    if (hidden) {
        *hidden = nameHidden;
    }
    return label;
}

static QString labelWithHiddenFlag(Server_Game *game, int playerId, const GameCommand &command, bool &hidden)
{
    const auto type = static_cast<GameCommand::GameCommandType>(getPbExtension(command));
    switch (type) {
        case GameCommand::MOVE_CARD: {
            const auto &move = command.GetExtension(Command_MoveCard::ext);
            const QString from = QString::fromStdString(move.start_zone());
            const QString to = QString::fromStdString(move.target_zone());
            const int startId = move.start_player_id() >= 0 ? move.start_player_id() : playerId;
            const int count = move.cards_to_move().card_size();
            const QString name = count > 0
                                     ? cardNameIn(game, startId, from, move.cards_to_move().card(0).card_id(), hidden)
                                     : QStringLiteral("a card");
            const QString what = count > 1 ? QStringLiteral("%1 cards").arg(count) : name;
            if (from == ZoneNames::HAND && to == ZoneNames::TABLE) {
                return QStringLiteral("Play %1").arg(what);
            }
            if (to == ZoneNames::STACK) {
                return QStringLiteral("Cast %1").arg(what);
            }
            return QStringLiteral("Move %1 to %2").arg(what, zoneWord(to));
        }
        case GameCommand::CREATE_TOKEN:
            return QStringLiteral("Create token: %1")
                .arg(QString::fromStdString(command.GetExtension(Command_CreateToken::ext).card_name()));
        case GameCommand::SET_CARD_ATTR: {
            const auto &attr = command.GetExtension(Command_SetCardAttr::ext);
            const QString name =
                cardNameIn(game, playerId, QString::fromStdString(attr.zone()), attr.card_id(), hidden);
            if (attr.attribute() == AttrTapped) {
                return QStringLiteral("%1 %2").arg(attr.attr_value() == "1" ? "Tap" : "Untap", name);
            }
            return QStringLiteral("Change %1").arg(name);
        }
        case GameCommand::DRAW_CARDS:
            return QStringLiteral("Draw");
        case GameCommand::NEXT_TURN:
            return QStringLiteral("Next turn");
        case GameCommand::SET_ACTIVE_PHASE:
            return QStringLiteral("Change phase");
        case GameCommand::FLIP_CARD:
            return QStringLiteral("Flip card");
        case GameCommand::ATTACH_CARD:
            return QStringLiteral("Attach card");
        case GameCommand::CREATE_ARROW:
            return QStringLiteral("Draw arrow");
        case GameCommand::DELETE_ARROW:
            return QStringLiteral("Delete arrow");
        case GameCommand::SET_CARD_COUNTER:
        case GameCommand::INC_CARD_COUNTER:
            return QStringLiteral("Change card counters");
        case GameCommand::SET_COUNTER:
        case GameCommand::INC_COUNTER:
            return QStringLiteral("Change counter");
        case GameCommand::CREATE_COUNTER:
        case GameCommand::DEL_COUNTER:
            return QStringLiteral("Edit counters");
        case GameCommand::SHUFFLE:
            return QStringLiteral("Shuffle");
        default:
            return QStringLiteral("Action");
    }
}

// ---- Scope -------------------------------------------------------------------------------------------------------

Scope::Scope(Server_Game *_game, int _actorId, const QString &_label, bool _labelHidden)
    : game(_game), actorId(_actorId), label(_label), labelHidden(_labelHidden)
{
    if (!game->getAutomateCardEffects() || !game->getGameStarted()) {
        return;
    }
    State &state = game->undoState();
    if (state.scopeDepth > 0) {
        return;
    }
    ++state.scopeDepth;
    before = std::make_shared<gamestate::GameStateSnapshot>(gamestate::GameStateSnapshot::capture(game));
    // What the command destroys must survive it, so the delta can put it back.
    game->snapshotRegistry().hold(before.get(), before->referencedCards());
    resolvesBefore = game->getResolvesRecorded();
}

Scope::~Scope()
{
    finish(false);
}

void Scope::finish(bool keep)
{
    if (!before) {
        return;
    }
    game->undoState().scopeDepth = 0;
    std::shared_ptr<gamestate::GameStateSnapshot> start = std::move(before);
    before.reset();
    if (keep && game->getResolvesRecorded() == resolvesBefore) {
        const gamestate::GameStateSnapshot after = gamestate::GameStateSnapshot::capture(game);
        auto delta = std::make_shared<const gamestate::GameStateDelta>(gamestate::GameStateDelta::diff(*start, after));
        if (!delta->isEmpty()) {
            game->pushSnapshotEntry(actorId, label, std::move(delta), labelHidden);
        }
    }
    game->snapshotRegistry().release(start.get());
}

// ---- keyframes ---------------------------------------------------------------------------------------------------

void captureKeyframe(Server_Game *game)
{
    if (!game->getAutomateCardEffects() || !game->getGameStarted()) {
        return;
    }
    State &state = game->undoState();
    Keyframe frame;
    frame.turn = game->getTurnNumber();
    frame.nextEntryId = game->nextUndoEntryId();
    auto snapshot = std::make_shared<gamestate::GameStateSnapshot>(gamestate::GameStateSnapshot::capture(game));
    game->snapshotRegistry().hold(snapshot.get(), snapshot->referencedCards());
    frame.snapshot = std::move(snapshot);
    state.keyframes.append(frame);
    while (state.keyframes.size() > MAX_KEYFRAMES) {
        game->snapshotRegistry().release(state.keyframes.at(1).snapshot.get()); // the first keyframe stays
        state.keyframes.removeAt(1);
    }
}

void clearKeyframes(Server_Game *game)
{
    State &state = game->undoState();
    for (const Keyframe &frame : std::as_const(state.keyframes)) {
        game->snapshotRegistry().release(frame.snapshot.get());
    }
    state.keyframes.clear();
}

bool restoreKeyframeBefore(Server_Game *game, int entryId)
{
    State &state = game->undoState();
    for (const Keyframe &frame : std::as_const(state.keyframes)) {
        if (frame.nextEntryId == entryId) {
            if (!frame.snapshot->restore(game)) {
                return false;
            }
            // The keyframes taken after the rewind point describe a future that no longer happened: a later rewind
            // must not restore one of them.
            for (auto it = state.keyframes.begin(); it != state.keyframes.end();) {
                if (it->nextEntryId > entryId) {
                    game->snapshotRegistry().release(it->snapshot.get());
                    it = state.keyframes.erase(it);
                } else {
                    ++it;
                }
            }
            return true;
        }
    }
    return false;
}

QString undoEntry(Server_Game *game, const ResolveRecord &entry)
{
    if (!entry.delta || !entry.delta->apply(game)) {
        return QStringLiteral("a card it changed is gone");
    }
    return {};
}

} // namespace undoentries
