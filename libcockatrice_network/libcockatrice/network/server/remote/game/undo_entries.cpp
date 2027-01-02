#include "undo_entries.h"

#include "effect_support_token_planner.h"
#include "resolve_pause.h"
#include "server_card.h"
#include "server_card_effects.h"
#include "server_cardzone.h"
#include "server_game.h"
#include "server_player.h"
#include "server_turn_service.h"

#include <algorithm>
#include <libcockatrice/protocol/get_pb_extension.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_create_token.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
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
/// (hand, library): the entry then names it to its actor and a judge only, like a face-down spell.
QString cardNameIn(Server_Game *game,
                   int playerId,
                   const QString &zoneName,
                   int cardId,
                   bool &hidden,
                   CardIdentity *identity = nullptr)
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
    if (identity) {
        identity->name = card->getName();
        identity->providerId = card->getProviderId();
    }
    return card->getName();
}
} // namespace

static QString
labelWithHiddenFlag(Server_Game *game, int playerId, const GameCommand &command, bool &hidden, CardIdentity *card);

QString labelForCommand(Server_Game *game, int playerId, const GameCommand &command, bool *hidden, CardIdentity *card)
{
    bool nameHidden = false;
    const QString label = labelWithHiddenFlag(game, playerId, command, nameHidden, card);
    if (hidden) {
        *hidden = nameHidden;
    }
    return label;
}

static QString
labelWithHiddenFlag(Server_Game *game, int playerId, const GameCommand &command, bool &hidden, CardIdentity *card)
{
    const auto type = static_cast<GameCommand::GameCommandType>(getPbExtension(command));
    switch (type) {
        case GameCommand::MOVE_CARD: {
            const auto &move = command.GetExtension(Command_MoveCard::ext);
            const QString from = QString::fromStdString(move.start_zone());
            const QString to = QString::fromStdString(move.target_zone());
            const int startId = move.start_player_id() >= 0 ? move.start_player_id() : playerId;
            const int count = move.cards_to_move().card_size();
            CardIdentity identity;
            const QString name =
                count > 0 ? cardNameIn(game, startId, from, move.cards_to_move().card(0).card_id(), hidden, &identity)
                          : QStringLiteral("a card");
            if (card && count == 1) {
                *card = identity;
            }
            const QString what = count > 1 ? QStringLiteral("%1 cards").arg(count) : name;
            if (from == ZoneNames::HAND && to == ZoneNames::TABLE) {
                return QStringLiteral("Play %1").arg(what);
            }
            if (to == ZoneNames::STACK) {
                return QStringLiteral("Cast %1").arg(what);
            }
            return QStringLiteral("Move %1 to %2").arg(what, zoneWord(to));
        }
        case GameCommand::CREATE_TOKEN: {
            const auto &create = command.GetExtension(Command_CreateToken::ext);
            const int count = qBound(1, create.count(), effectsupport::MAX_TOKENS_PER_RESOLVE);
            const QString name = QString::fromStdString(create.card_name());
            return count > 1 ? QStringLiteral("Create %1 tokens: %2").arg(count).arg(name)
                             : QStringLiteral("Create token: %1").arg(name);
        }
        case GameCommand::SET_CARD_ATTR: {
            const auto &attr = command.GetExtension(Command_SetCardAttr::ext);
            const QString name =
                cardNameIn(game, playerId, QString::fromStdString(attr.zone()), attr.card_id(), hidden, card);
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

bool promptPaused(const Server_Game *game)
{
    const PendingResolve *open = game->getPendingResolve();
    return open && open->paused;
}

bool promptMakesRecord(const Server_Game *game)
{
    const PendingResolve *open = game->getPendingResolve();
    return open && !open->enterCopy && !open->optionalUntap && !open->openingHand && open->enterTapUnlessLife <= 0 &&
           !open->enterTapUnlessReveal && !open->madness;
}

namespace
{
bool material(const gamestate::GameStateDelta &delta)
{
    return !delta.cards.isEmpty() || !delta.added.isEmpty() || !delta.zones.isEmpty() || !delta.players.isEmpty();
}

void releaseChain(Server_Game *game, State &state)
{
    if (state.lastBefore && state.lastBefore != state.cursor) {
        game->snapshotRegistry().release(state.lastBefore.get());
    }
    if (state.cursor) {
        game->snapshotRegistry().release(state.cursor.get());
    }
    state.cursor.reset();
    state.lastBefore.reset();
    state.lastId = -1;
}

/// The command made a resolve record of its own, or added its work to an earlier one: that record is what undo takes
/// back, so the chain pushes no Snapshot entry beside it.
bool madeOwnRecord(Server_Game *game, const State &state)
{
    return game->getResolvesRecorded() != state.chainResolves || state.joinedRecord;
}

/// The work so far is owed to a resolve record: one the command made or joined, or the paused resolve the command runs
/// (its caster's command, or the answer): that record's delta covers it from the command's start, so no Snapshot entry
/// takes it as well. Another player's command during the pause is not owed to it; processGameCommand moves the pause's
/// baseline past that command's own entries. Work before any other open question is not owed: the record of its answer
/// starts after that work (finishRecordCapture), as for a turn draw that asks about miracle.
bool recordOwesWork(Server_Game *game, const State &state)
{
    if (madeOwnRecord(game, state)) {
        return true;
    }
    const PendingResolve *open = game->getPendingResolve();
    if (open && open->paused) {
        return state.promptAnswerCmd || state.outerActor == open->casterId;
    }
    return false;
}

/// The entry of the open command's own work: with the payment it takes back, when keepEntry named one.
std::shared_ptr<const gamestate::GameStateDelta>
commandDelta(const State &state, const gamestate::GameStateSnapshot &before, const gamestate::GameStateSnapshot &after)
{
    auto delta = std::make_shared<gamestate::GameStateDelta>(gamestate::GameStateDelta::diff(before, after));
    if (state.keepsEntry) {
        delta->payerId = state.payerId;
        delta->payerSerial = state.payerSerial;
    }
    return delta;
}

/// Ends the chain's current segment as an entry when it moved or changed something (or @p force: the command's own
/// first segment, which is an entry even when only the phase moved). Otherwise it stays open, for the step boundary.
/// Returns whether it became an entry.
bool closeChainSegment(Server_Game *game,
                       State &state,
                       const QString &label,
                       int actorId,
                       bool force,
                       bool labelHidden = false,
                       const CardIdentity &card = CardIdentity())
{
    if (!state.cursor) {
        return false;
    }
    auto now = std::make_shared<gamestate::GameStateSnapshot>(gamestate::GameStateSnapshot::capture(game));
    std::shared_ptr<const gamestate::GameStateDelta> delta = commandDelta(state, *state.cursor, *now);
    if (delta->isEmpty() || !(force || material(*delta))) {
        return false;
    }
    std::shared_ptr<gamestate::GameStateSnapshot> old = state.cursor;
    game->pushSnapshotEntry(actorId, label, std::move(delta), false, labelHidden, card.name, card.providerId);
    // The Snapshot now owns whatever enter work happened since the cursor; don't also prepend it to a later record.
    game->clearPendingEnterWork();
    if (state.lastBefore && state.lastBefore != old) {
        game->snapshotRegistry().release(state.lastBefore.get());
    }
    state.lastBefore = old;
    state.lastId = game->nextUndoEntryId() - 1;
    state.stepEntry = true;
    game->snapshotRegistry().hold(now.get(), now->referencedCards());
    state.cursor = now;
    // What comes after this entry (a stackless trigger run by the same command) starts from the state it captured.
    state.recordBefore = std::move(now);
    return true;
}

/// The command's own work, before the server's steps start, is an entry of the command's label.
void flushCommandWork(Server_Game *game, State &state)
{
    if (recordOwesWork(game, state) || state.forgetting) {
        return;
    }
    // While a question that isn't a paused resolve is open, only work that moved something is an entry (a draw by hand
    // that asks about miracle): one that only opened the question would be an undo step that does nothing. The
    // command's finish() has the same rule (see processGameCommand).
    const bool asked = !promptPaused(game) && promptMakesRecord(game);
    const bool force = !asked && !state.commandFlushed && state.outerKind == ScopeKind::Command;
    const bool made =
        closeChainSegment(game, state, state.outerLabel, state.outerActor, force, state.outerHidden, state.outerCard);
    state.commandFlushed = state.commandFlushed || made || !asked;
}
} // namespace

Scope::Scope(Server_Game *_game,
             int _actorId,
             const QString &_label,
             ScopeKind _kind,
             bool _labelHidden,
             const CardIdentity &_card)
    : game(_game), actorId(_actorId), label(_label), kind(_kind), labelHidden(_labelHidden), card(_card)
{
    if (!game->getAutomateCardEffects() || !game->getGameStarted()) {
        return;
    }
    State &state = game->undoState();
    open = true;
    if (state.scopeDepth > 0) {
        child = true;
        // The outer scope's work so far is an entry of its own before this one's work starts.
        flushCommandWork(game, state);
        return;
    }
    ++state.scopeDepth;
    before = std::make_shared<gamestate::GameStateSnapshot>(gamestate::GameStateSnapshot::capture(game));
    // What the command destroys must survive it, so the delta can put it back.
    game->snapshotRegistry().hold(before.get(), before->referencedCards());
    resolvesBefore = game->getResolvesRecorded();
    state.cursor = before;
    state.lastBefore.reset();
    state.lastId = -1;
    state.chainResolves = resolvesBefore;
    state.commandFlushed = false;
    state.stepEntry = false;
    state.joinedRecord = false;
    state.joinedRecordId = -1;
    state.promptAnswerCmd = false;
    state.keepsEntry = false;
    state.outerActor = actorId;
    state.outerLabel = label;
    state.outerHidden = labelHidden;
    state.outerCard = card;
    state.outerKind = kind;
    state.commandBefore = before;
    state.recordBefore = before;
    state.lastRecordBefore.reset();
    state.lastRecordId = -1;
    state.lastRecordCarriesPrefix = false;
}

Scope::~Scope()
{
    finish(false);
}

void Scope::finish(bool keep, bool onlyIfMoved)
{
    if (!open) {
        return;
    }
    open = false;
    State &state = game->undoState();
    if (child) {
        if (keep && !state.forgetting && !recordOwesWork(game, state)) {
            closeChainSegment(game, state, label, actorId, false);
        }
        return;
    }
    state.scopeDepth = 0;
    if (keep && !state.forgetting && !madeOwnRecord(game, state)) {
        closeChainSegment(game, state, label, actorId,
                          !onlyIfMoved && !state.commandFlushed && kind == ScopeKind::Command, labelHidden, card);
    }
    finishRecordCapture(game);
    game->clearPendingEnterWork();
    releaseChain(game, state);
    if (state.promptBefore) {
        // The pending prompt still carries it: hold it again after releaseChain dropped the scope's own hold.
        game->snapshotRegistry().hold(state.promptBefore.get(), state.promptBefore->referencedCards());
    }
    before.reset();
    // forgetHistory already cleared what named the gone zones. A record made afterwards names what is still here
    // (the state-based actions a concession or unconcede leaves), so it stays undoable.
    state.forgetting = false;
}

void closeSegment(Server_Game *game)
{
    State &state = game->undoState();
    if (state.scopeDepth > 0) {
        flushCommandWork(game, state);
    }
}

void closeStep(Server_Game *game, const QString &label)
{
    State &state = game->undoState();
    if (state.scopeDepth == 0 || !state.cursor || state.forgetting || recordOwesWork(game, state)) {
        return;
    }
    flushCommandWork(game, state);
    auto now = std::make_shared<gamestate::GameStateSnapshot>(gamestate::GameStateSnapshot::capture(game));
    auto delta =
        std::make_shared<const gamestate::GameStateDelta>(gamestate::GameStateDelta::diff(*state.cursor, *now));
    if (delta->isEmpty()) {
        state.stepEntry = false;
        return;
    }
    std::shared_ptr<gamestate::GameStateSnapshot> old = state.cursor;
    const bool joins = state.stepEntry && state.lastBefore && state.lastId >= 0 && game->hasUndoEntries() &&
                       game->lastUndoEntry().id == state.lastId;
    if (joins) {
        game->replaceLastSnapshotDelta(commandDelta(state, *state.lastBefore, *now));
        if (old != state.lastBefore) {
            game->snapshotRegistry().release(old.get());
        }
    } else {
        game->pushSnapshotEntry(SYSTEM_ACTOR, label, std::move(delta), true);
        if (state.lastBefore && state.lastBefore != old) {
            game->snapshotRegistry().release(state.lastBefore.get());
        }
        state.lastBefore = old;
        state.lastId = game->nextUndoEntryId() - 1;
    }
    // The step entry (or the one it joins) now owns whatever enter work happened since the cursor.
    game->clearPendingEnterWork();
    game->snapshotRegistry().hold(now.get(), now->referencedCards());
    state.cursor = std::move(now);
    state.stepEntry = false;
}

bool needsApprovalFrom(const ResolveRecord &entry, int playerId)
{
    if (entry.casterPlayerId == SYSTEM_ACTOR || entry.casterPlayerId == playerId) {
        return false;
    }
    // OptionalDecider$: the decider holds the offer on their stack; they may take their resolve back too.
    return entry.stackOwnerPlayerId < 0 || entry.stackOwnerPlayerId != playerId;
}

int newGroupId(Server_Game *game)
{
    return game->undoState().nextGroupId++;
}

void noteJoinedRecord(Server_Game *game, int recordId)
{
    State &state = game->undoState();
    if (state.scopeDepth > 0) {
        state.joinedRecord = true;
        if (recordId >= 0) {
            state.joinedRecordId = recordId;
        }
    }
}

void notePromptAnswerCommand(Server_Game *game)
{
    game->undoState().promptAnswerCmd = true;
}

std::shared_ptr<const gamestate::GameStateSnapshot> currentCommandBefore(Server_Game *game)
{
    State &state = game->undoState();
    if (state.promptAnswerCmd && state.promptBefore) {
        return state.promptBefore;
    }
    if (state.scopeDepth > 0 && state.commandBefore) {
        return state.commandBefore;
    }
    return state.promptBefore;
}

std::shared_ptr<const gamestate::GameStateSnapshot> recordBeforeForCapture(Server_Game *game)
{
    State &state = game->undoState();
    if (state.promptAnswerCmd && state.promptBefore && state.lastRecordId < 0) {
        return state.promptBefore;
    }
    auto snapshot = std::make_shared<const gamestate::GameStateSnapshot>(gamestate::GameStateSnapshot::capture(game));
    game->snapshotRegistry().hold(snapshot.get(), snapshot->referencedCards());
    state.temporaryBaselines.insert(snapshot.get());
    return snapshot;
}

void discardRecordBefore(Server_Game *game, const std::shared_ptr<const gamestate::GameStateSnapshot> &before)
{
    if (!before) {
        return;
    }
    State &state = game->undoState();
    if (state.temporaryBaselines.remove(before.get())) {
        game->snapshotRegistry().release(before.get());
    }
}

void notePromptOpened(Server_Game *game, PendingResolve &pending)
{
    State &state = game->undoState();
    if (!pending.beforeCapture) {
        if (state.promptAnswerCmd && state.promptBefore) {
            pending.beforeCapture = state.promptBefore;
        } else if (state.commandBefore) {
            pending.beforeCapture = state.commandBefore;
        } else {
            pending.beforeCapture = state.promptBefore;
        }
    }
    if (!pending.beforeCapture) {
        return;
    }
    state.promptBefore = pending.beforeCapture;
    game->snapshotRegistry().hold(pending.beforeCapture.get(), pending.beforeCapture->referencedCards());
    if (pending.paused && !pending.paused->record.beforeCapture) {
        pending.paused->record.beforeCapture = pending.beforeCapture;
    }
}

void notePromptClosed(Server_Game *game, const PendingResolve &pending)
{
    State &state = game->undoState();
    if (!pending.beforeCapture) {
        return;
    }
    state.promptBefore = pending.beforeCapture;
    game->snapshotRegistry().hold(pending.beforeCapture.get(), pending.beforeCapture->referencedCards());
}

void releasePromptBefore(Server_Game *game, const PendingResolve &pending)
{
    State &state = game->undoState();
    if (!pending.beforeCapture || state.scopeDepth > 0) {
        return;
    }
    if (state.promptBefore.get() == pending.beforeCapture.get() && !game->getPendingResolve()) {
        game->snapshotRegistry().release(state.promptBefore.get());
        state.promptBefore.reset();
    }
}

/// Adds the changes since the last seal to the command's primary record, then clears the tail's start. Kept separate
/// from the last record's own delta: what a later record of the command did must not be taken back with the primary.
static void foldTailIntoPrimary(Server_Game *game, State &state, const gamestate::GameStateSnapshot &tailEnd)
{
    if (!state.tailBefore) {
        return;
    }
    auto tail =
        std::make_shared<const gamestate::GameStateDelta>(gamestate::GameStateDelta::diff(*state.tailBefore, tailEnd));
    state.tailBefore.reset();
    if (tail->isEmpty() || state.primaryRecordId < 0) {
        return;
    }
    const int index = game->findResolveRecord(state.primaryRecordId);
    if (index < 0) {
        return;
    }
    const ResolveRecord &target = game->resolveRecordAt(index);
    auto merged =
        std::make_shared<const gamestate::GameStateDelta>(target.delta ? target.delta->mergedWith(*tail) : *tail);
    game->replaceResolveDelta(state.primaryRecordId, std::move(merged));
}

void noteRecordPushed(Server_Game *game, ResolveRecord &record)
{
    State &state = game->undoState();
    std::shared_ptr<const gamestate::GameStateSnapshot> baseline;
    if (record.beforeCapture) {
        baseline = record.beforeCapture;
    } else if (state.promptAnswerCmd && state.promptBefore) {
        baseline = state.promptBefore;
    } else if (state.scopeDepth > 0) {
        baseline = state.recordBefore;
    }
    if (!baseline) {
        return;
    }
    if (state.scopeDepth > 0 && state.primaryRecordId >= 0 && state.tailBefore) {
        // A record pushed after a seal starts a new segment: the tail up to its start stays with the primary record.
        foldTailIntoPrimary(game, state, *baseline);
    }
    if (state.scopeDepth > 0 && state.lastRecordId >= 0 && state.lastRecordBefore) {
        // A later record starts where this record's work ended: its delta stops there, so what follows (the next
        // record, the server's step advance) is not taken back with it.
        auto previous = std::make_shared<const gamestate::GameStateDelta>(
            gamestate::GameStateDelta::diff(*state.lastRecordBefore, *baseline));
        if (state.lastRecordCarriesPrefix) {
            const int index = game->findResolveRecord(state.lastRecordId);
            if (index >= 0 && game->resolveRecordAt(index).delta) {
                previous = std::make_shared<const gamestate::GameStateDelta>(
                    game->resolveRecordAt(index).delta->mergedWith(*previous));
            }
        }
        game->replaceResolveDelta(state.lastRecordId, std::move(previous));
        state.lastRecordId = -1;
        state.lastRecordBefore.reset();
        state.lastRecordCarriesPrefix = false;
    }
    auto atPush = std::make_shared<gamestate::GameStateSnapshot>(gamestate::GameStateSnapshot::capture(game));
    const bool hadDelta = bool(record.delta);
    if (!record.delta) {
        record.delta =
            std::make_shared<const gamestate::GameStateDelta>(gamestate::GameStateDelta::diff(*baseline, *atPush));
    }
    // Hold the delta's cards before releasing the baseline: without an open Scope, release() deletes every parked
    // card nothing else names, and the delta still points at the card an ability token or token the resolve used up.
    if (record.delta) {
        game->snapshotRegistry().hold(record.delta.get(), record.kind == ResolveRecord::Snapshot
                                                              ? record.delta->referencedCards()
                                                              : record.delta->recordReferencedCards());
    }
    record.beforeCapture.reset();
    if (state.scopeDepth > 0) {
        if (state.primaryRecordId < 0) {
            state.primaryRecordId = record.id;
        }
        state.lastRecordId = record.id;
        state.lastRecordCarriesPrefix = hadDelta;
        state.lastRecordBefore = baseline;
        state.recordBefore = atPush;
        state.temporaryBaselines.insert(atPush.get());
        game->snapshotRegistry().hold(atPush.get(), atPush->referencedCards());
    } else {
        if (state.promptBefore.get() == baseline.get()) {
            game->snapshotRegistry().release(baseline.get());
            state.promptBefore.reset();
        }
        if (state.temporaryBaselines.remove(baseline.get())) {
            game->snapshotRegistry().release(baseline.get());
        }
    }
}

void finishRecordCapture(Server_Game *game)
{
    State &state = game->undoState();
    std::shared_ptr<gamestate::GameStateSnapshot> after;
    const auto finalState = [&]() -> const gamestate::GameStateSnapshot & {
        if (!after) {
            after = std::make_shared<gamestate::GameStateSnapshot>(gamestate::GameStateSnapshot::capture(game));
        }
        return *after;
    };
    if (state.lastRecordId >= 0 && state.lastRecordBefore) {
        auto delta = std::make_shared<const gamestate::GameStateDelta>(
            gamestate::GameStateDelta::diff(*state.lastRecordBefore, finalState()));
        if (state.lastRecordCarriesPrefix) {
            const int index = game->findResolveRecord(state.lastRecordId);
            if (index >= 0 && game->resolveRecordAt(index).delta) {
                delta = std::make_shared<const gamestate::GameStateDelta>(
                    game->resolveRecordAt(index).delta->mergedWith(*delta));
            }
        }
        game->replaceResolveDelta(state.lastRecordId, std::move(delta));
    }
    if (state.tailBefore) {
        foldTailIntoPrimary(game, state, finalState());
    }
    if (state.joinedRecord && state.joinedRecordId >= 0 && state.joinedRecordId != state.lastRecordId &&
        state.commandBefore) {
        auto later = std::make_shared<const gamestate::GameStateDelta>(
            gamestate::GameStateDelta::diff(*state.commandBefore, finalState()));
        if (!later->isEmpty() && game->findResolveRecord(state.joinedRecordId) >= 0) {
            const ResolveRecord &target = game->resolveRecordAt(game->findResolveRecord(state.joinedRecordId));
            auto merged = std::make_shared<const gamestate::GameStateDelta>(
                target.delta ? target.delta->mergedWith(*later) : *later);
            game->replaceResolveDelta(state.joinedRecordId, std::move(merged));
        }
    }
    // Another player's command while a resolve waits on its paused question is their own work, not part of the
    // resolve's undo: rebase the resolve's capture past it, keeping the earlier segments in committedDelta.
    if (const PendingResolve *open = game->getPendingResolve()) {
        if (open->paused && open->paused->record.beforeCapture && state.commandBefore && state.outerActor >= 0 &&
            state.outerActor != open->casterId && !state.promptAnswerCmd) {
            const gamestate::GameStateSnapshot &now = finalState();
            auto commandDelta = std::make_shared<const gamestate::GameStateDelta>(
                gamestate::GameStateDelta::diff(*state.commandBefore, now));
            if (!commandDelta->isEmpty()) {
                auto prefix = std::make_shared<const gamestate::GameStateDelta>(
                    gamestate::GameStateDelta::diff(*open->paused->record.beforeCapture, *state.commandBefore));
                if (!prefix->isEmpty()) {
                    open->paused->committedDelta = open->paused->committedDelta
                                                       ? std::make_shared<const gamestate::GameStateDelta>(
                                                             open->paused->committedDelta->mergedWith(*prefix))
                                                       : prefix;
                }
                // Cards moved (or killed by SBAs) during this other player's command cannot be undone by the paused
                // resolve's record, whose capture is being rebased past it; drop them so reconcile does not wedge.
                // Cards that only changed controller on the battlefield keep the same zoneChanges (CR 400.7), so
                // update their recorded places rather than dropping them.
                const QSet<const Server_Card *> moved = commandDelta->movedCards();
                const QHash<const Server_Card *, gamestate::ZoneKey> relocated = commandDelta->relocatedCards();
                if (!moved.isEmpty() || !relocated.isEmpty()) {
                    const auto rebaseDelta = [&](const gamestate::GameStateDelta &delta) {
                        gamestate::GameStateDelta out = moved.isEmpty() ? delta : delta.withoutMoved(moved);
                        return relocated.isEmpty() ? out : out.withRelocatedPlaces(relocated);
                    };
                    if (open->paused->committedDelta) {
                        open->paused->committedDelta = std::make_shared<const gamestate::GameStateDelta>(
                            rebaseDelta(*open->paused->committedDelta));
                    }
                    if (open->paused->pausedDelta && open->paused->pausedDelta->delta) {
                        auto filtered = std::make_shared<const gamestate::GameStateDelta>(
                            rebaseDelta(*open->paused->pausedDelta->delta));
                        auto hold = std::make_shared<resolvepause::PausedDeltaHold>();
                        hold->game = game;
                        hold->delta = filtered;
                        game->snapshotRegistry().hold(filtered.get(), filtered->referencedCards());
                        open->paused->pausedDelta = hold;
                    }
                    if (open->paused->record.delta) {
                        open->paused->record.delta =
                            std::make_shared<const gamestate::GameStateDelta>(rebaseDelta(*open->paused->record.delta));
                    }
                }
                auto fresh = std::make_shared<const gamestate::GameStateSnapshot>(now);
                game->snapshotRegistry().hold(fresh.get(), fresh->referencedCards());
                PendingResolve *mutableOpen = const_cast<PendingResolve *>(game->getPendingResolve());
                const auto oldBefore = mutableOpen->paused->record.beforeCapture;
                mutableOpen->paused->record.beforeCapture = fresh;
                mutableOpen->beforeCapture = fresh;
                if (state.promptBefore && state.promptBefore.get() == oldBefore.get()) {
                    game->snapshotRegistry().release(oldBefore.get());
                    state.promptBefore = fresh;
                }
            }
        }
    }
    for (const gamestate::GameStateSnapshot *snapshot : std::as_const(state.temporaryBaselines)) {
        game->snapshotRegistry().release(snapshot);
    }
    state.temporaryBaselines.clear();
    if (state.promptBefore) {
        bool stillOpen = false;
        if (const PendingResolve *open = game->getPendingResolve()) {
            stillOpen = open->beforeCapture.get() == state.promptBefore.get() ||
                        (open->paused && open->paused->record.beforeCapture.get() == state.promptBefore.get());
            // A question that does not belong to a paused resolve starts its answer from the state right now:
            // whatever this command changed (a card played, a chained enter-choice answer) is not part of the answer's
            // record. A paused resolve carries its before-capture across all its segments.
            if (stillOpen && !open->paused) {
                auto fresh =
                    std::make_shared<const gamestate::GameStateSnapshot>(gamestate::GameStateSnapshot::capture(game));
                game->snapshotRegistry().release(state.promptBefore.get());
                state.promptBefore = fresh;
                game->snapshotRegistry().hold(fresh.get(), fresh->referencedCards());
                PendingResolve *mutableOpen = const_cast<PendingResolve *>(game->getPendingResolve());
                mutableOpen->beforeCapture = fresh;
            }
        }
        if (!stillOpen) {
            game->snapshotRegistry().release(state.promptBefore.get());
            state.promptBefore.reset();
        }
    }
    state.lastRecordId = -1;
    state.lastRecordBefore.reset();
    state.lastRecordCarriesPrefix = false;
    state.primaryRecordId = -1;
    state.tailBefore.reset();
    state.recordBefore.reset();
    state.commandBefore.reset();
    state.joinedRecordId = -1;
    state.joinedRecord = false;
    state.promptAnswerCmd = false;
}

void sealRecordCapture(Server_Game *game)
{
    State &state = game->undoState();
    if (state.scopeDepth == 0 || state.lastRecordId < 0 || !state.lastRecordBefore) {
        return;
    }
    auto now = std::make_shared<const gamestate::GameStateSnapshot>(gamestate::GameStateSnapshot::capture(game));
    const int lastId = state.lastRecordId;
    auto lastDelta = std::make_shared<const gamestate::GameStateDelta>(
        gamestate::GameStateDelta::diff(*state.lastRecordBefore, *now));
    if (state.lastRecordCarriesPrefix) {
        const int index = game->findResolveRecord(lastId);
        if (index >= 0 && game->resolveRecordAt(index).delta) {
            lastDelta = std::make_shared<const gamestate::GameStateDelta>(
                game->resolveRecordAt(index).delta->mergedWith(*lastDelta));
        }
    }
    game->replaceResolveDelta(lastId, std::move(lastDelta));
    state.lastRecordId = -1;
    state.lastRecordBefore.reset();
    state.lastRecordCarriesPrefix = false;
    // What follows the sealed record (the step advance) is the command's tail: it belongs to the primary record, not
    // to the record pushed last, so undo of that record leaves the step advance alone while undo of the primary record
    // takes the whole command back. The primary keeps its own segment; only the tail is merged into its delta.
    if (!state.tailBefore) {
        state.tailBefore = now;
    }
    state.recordBefore = now;
    state.temporaryBaselines.insert(now.get());
    game->snapshotRegistry().hold(now.get(), now->referencedCards());
}

QString reconcileRecord(Server_Game *game,
                        const ResolveRecord &record,
                        const gamestate::GameStateSnapshot *beforeSteps,
                        bool *changed)
{
    if (changed) {
        *changed = false;
    }
    if (!record.delta) {
        return {};
    }
    QString reason;
    bool didChange = false;
    if (!record.delta->reconcile(game, &reason, beforeSteps, &didChange)) {
        return reason.isEmpty() ? QStringLiteral("the rest of the undone state could not be put back")
                                : QStringLiteral("the rest of the undone state could not be put back: %1").arg(reason);
    }
    if (changed) {
        *changed = didChange;
    }
    return {};
}

void keepEntry(Server_Game *game, int payerId, int serial)
{
    State &state = game->undoState();
    state.keepsEntry = state.scopeDepth > 0;
    state.payerId = payerId;
    state.payerSerial = serial;
}

bool keepsEntry(Server_Game *game)
{
    return game->undoState().keepsEntry;
}

bool scopeActive(Server_Game *game)
{
    return game->undoState().scopeDepth > 0;
}

bool commandMadeResolve(Server_Game *game)
{
    const State &state = game->undoState();
    return state.scopeDepth > 0 && game->getResolvesRecorded() != state.chainResolves;
}

void forgetHistory(Server_Game *game)
{
    game->clearResolveHistory();
    State &state = game->undoState();
    state.forgetting = state.scopeDepth > 0;
    PendingResolve *open = const_cast<PendingResolve *>(game->getPendingResolve());
    if (state.scopeDepth <= 0 && !open) {
        return;
    }
    // The captures kept for records of the forgotten history name zones that are gone. Records made after this
    // (the exile returns and state-based actions a concession or unconcede leaves) start from the table as it is now.
    // An open question waiting while the history went keeps its own start (the part of the resolve that already ran,
    // and the turn history from before it), without the zones, cards and player entry that are gone now: a player
    // leaving while it waits does not belong to its undo, and what the first part added is still an addition of it.
    std::shared_ptr<const gamestate::GameStateSnapshot> fresh;
    const auto ensureFresh = [&]() -> std::shared_ptr<const gamestate::GameStateSnapshot> {
        if (!fresh) {
            fresh = std::make_shared<const gamestate::GameStateSnapshot>(gamestate::GameStateSnapshot::capture(game));
            game->snapshotRegistry().hold(fresh.get(), fresh->referencedCards());
        }
        return fresh;
    };
    QSet<const gamestate::GameStateSnapshot *> stale = state.temporaryBaselines;
    state.temporaryBaselines.clear();
    if (open) {
        std::shared_ptr<const gamestate::GameStateSnapshot> base;
        if (open->paused && open->paused->record.beforeCapture) {
            base = open->paused->record.beforeCapture;
        } else if (open->beforeCapture) {
            base = open->beforeCapture;
        } else if (state.promptBefore) {
            base = state.promptBefore;
        }
        std::shared_ptr<const gamestate::GameStateSnapshot> question;
        if (base) {
            question = std::make_shared<const gamestate::GameStateSnapshot>(base->withoutGone(game));
            game->snapshotRegistry().hold(question.get(), question->referencedCards());
        } else {
            question = ensureFresh();
        }
        if (state.promptBefore) {
            stale.insert(state.promptBefore.get());
        }
        if (open->beforeCapture) {
            stale.insert(open->beforeCapture.get());
        }
        if (open->paused && open->paused->record.beforeCapture) {
            stale.insert(open->paused->record.beforeCapture.get());
        }
        stale.remove(question.get());
        open->beforeCapture = question;
        if (open->paused) {
            open->paused->record.beforeCapture = question;
            if (open->paused->pausedDelta && open->paused->pausedDelta->delta) {
                auto filtered = std::make_shared<const gamestate::GameStateDelta>(
                    open->paused->pausedDelta->delta->withoutGone(game));
                auto hold = std::make_shared<resolvepause::PausedDeltaHold>();
                hold->game = game;
                hold->delta = filtered;
                game->snapshotRegistry().hold(filtered.get(), filtered->referencedCards());
                open->paused->pausedDelta = hold;
            }
            if (open->paused->committedDelta) {
                open->paused->committedDelta =
                    std::make_shared<const gamestate::GameStateDelta>(open->paused->committedDelta->withoutGone(game));
            }
            if (open->paused->record.delta) {
                open->paused->record.delta =
                    std::make_shared<const gamestate::GameStateDelta>(open->paused->record.delta->withoutGone(game));
            }
        }
        state.promptBefore = question;
    } else if (state.promptBefore && stale.contains(state.promptBefore.get())) {
        stale.remove(state.promptBefore.get());
        state.temporaryBaselines.insert(state.promptBefore.get());
    }
    for (const gamestate::GameStateSnapshot *snapshot : std::as_const(stale)) {
        if (snapshot != (fresh ? fresh.get() : nullptr)) {
            game->snapshotRegistry().release(snapshot);
        }
    }
    if (state.scopeDepth <= 0) {
        return;
    }
    const auto now = ensureFresh();
    state.lastRecordId = -1;
    state.lastRecordBefore.reset();
    state.lastRecordCarriesPrefix = false;
    state.primaryRecordId = -1;
    state.tailBefore.reset();
    state.joinedRecord = false;
    state.joinedRecordId = -1;
    state.temporaryBaselines.insert(now.get());
    state.commandBefore = now;
    state.recordBefore = now;
}

// ---- keyframes ---------------------------------------------------------------------------------------------------

void captureKeyframe(Server_Game *game)
{
    if (!game->getAutomateCardEffects() || !game->getGameStarted()) {
        return;
    }
    State &state = game->undoState();
    Keyframe frame;
    frame.turn = game->turn().getTurnNumber();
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

/// The keyframes taken after the rewind point describe a future that no longer happened: a later rewind must not
/// restore one of them.
static void dropKeyframesAfter(Server_Game *game, int entryId)
{
    State &state = game->undoState();
    for (auto it = state.keyframes.begin(); it != state.keyframes.end();) {
        if (it->nextEntryId > entryId) {
            game->snapshotRegistry().release(it->snapshot.get());
            it = state.keyframes.erase(it);
        } else {
            ++it;
        }
    }
}

/// The keyframe taken right before entry @p entryId was pushed; null when there is none.
static const Keyframe *keyframeBefore(Server_Game *game, int entryId)
{
    // The newest match: the game-start frame and a turn-end frame share an id when nothing was recorded in between.
    const QList<Keyframe> &frames = game->undoState().keyframes;
    const auto it = std::find_if(frames.crbegin(), frames.crend(),
                                 [entryId](const Keyframe &frame) { return frame.nextEntryId == entryId; });
    return it != frames.crend() ? &*it : nullptr;
}

bool restoreKeyframeBefore(Server_Game *game, int entryId)
{
    const Keyframe *frame = keyframeBefore(game, entryId);
    if (!frame || !frame->snapshot->restore(game)) {
        return false;
    }
    noteRewind(game);
    dropKeyframesAfter(game, entryId);
    return true;
}

void noteRewind(Server_Game *game)
{
    game->undoState().autoAdvanceHeld = true;
}

bool autoAdvanceHeld(Server_Game *game)
{
    return game->undoState().autoAdvanceHeld;
}

void releaseAutoAdvanceHold(Server_Game *game)
{
    game->undoState().autoAdvanceHeld = false;
}

QString paidAbilityInTheWay(Server_Game *game, int firstIndex, int playerId)
{
    using gamestate::ZoneKey;
    // By player and id: a token that an earlier undo made again is another object.
    using CardKey = QPair<int, int>;
    const int count = game->resolveRecordCount();
    QSet<CardKey> made;        // by the entries that go, which know what to do about a payment (keepEntry)
    QSet<CardKey> namedLater;  // cards on a stack that an entry names, which must be there when it is undone
    QMap<int, QSet<int>> left; // what the undo leaves on the stacks it restores
    bool onlySnapshots = true;
    for (int i = count - 1; i >= firstIndex; --i) {
        const ResolveRecord &entry = game->resolveRecordAt(i);
        if (entry.kind != ResolveRecord::Snapshot || !entry.delta) {
            onlySnapshots = false;
            continue;
        }
        for (const QPointer<Server_Card> &addedCard : entry.delta->added) {
            const Server_Card *card = addedCard.data();
            if (!card) {
                continue;
            }
            made.insert({entry.delta->placesAfter.value(card, ZoneKey(-1, QString())).first, card->getId()});
        }
        for (const auto &places : {entry.delta->places, entry.delta->placesAfter}) {
            for (auto it = places.constBegin(); it != places.constEnd(); ++it) {
                if (it.value().second == ZoneNames::STACK) {
                    namedLater.insert({it.value().first, it.key()->getId()});
                }
            }
        }
        for (auto it = entry.delta->zones.constBegin(); it != entry.delta->zones.constEnd(); ++it) {
            if (it.key().second != ZoneNames::STACK) {
                continue;
            }
            QSet<int> ids;
            for (const Server_Card *card : it.value().cards) {
                ids.insert(card->getId());
                namedLater.insert({it.key().first, card->getId()});
            }
            left.insert(it.key().first, ids); // the oldest entry comes last
        }
    }
    const Keyframe *frame =
        onlySnapshots && count - firstIndex > 1 ? keyframeBefore(game, game->resolveRecordAt(firstIndex).id) : nullptr;
    if (frame) {
        left.clear();
        for (auto it = frame->snapshot->zones.constBegin(); it != frame->snapshot->zones.constEnd(); ++it) {
            if (it.key().second == ZoneNames::STACK) {
                QSet<int> &ids = left[it.key().first];
                for (const Server_Card *card : it.value().cards) {
                    ids.insert(card->getId());
                }
            }
        }
    }
    for (auto it = left.constBegin(); it != left.constEnd(); ++it) {
        auto *holder = qobject_cast<Server_Player *>(game->getPlayers().value(it.key(), nullptr));
        const Server_CardZone *stack = holder ? holder->getZones().value(ZoneNames::STACK, nullptr) : nullptr;
        if (!stack) {
            continue;
        }
        for (const Server_Card *card : stack->getCards()) {
            const CardKey key(it.key(), card->getId());
            // Only while Undo mana works, so that there is always something left to undo.
            if (!card->getDestroyOnZoneChange() || it.value().contains(card->getId()) || made.contains(key) ||
                !holder->hasPaymentFor(card->getId()) || !holder->canUndoManaSince(0)) {
                continue;
            }
            if (namedLater.contains(key)) {
                // This order always works. Undo mana takes a Crew ability off the stack, and then an entry that names
                // it can't be undone any more.
                return QStringLiteral("an ability on the stack was paid for in between; undo what came after it one at "
                                      "a time, then the mana");
            }
            return it.key() == playerId
                       ? QStringLiteral("an ability on the stack was paid for since; undo the mana first")
                       : QStringLiteral("another player's ability on the stack was paid for since; resolve it, or let "
                                        "them undo the mana first");
        }
    }
    return {};
}

QString undoEntry(Server_Game *game, const ResolveRecord &entry, const PaymentUndo &payments)
{
    if (entry.delta && entry.delta->payerId >= 0) {
        // Only while Undo mana works, so that there is always something left to undo.
        auto *payer = qobject_cast<Server_Player *>(game->getPlayers().value(entry.delta->payerId, nullptr));
        const bool stuck = payer && payments.stuckPlayers && payments.stuckPlayers->contains(payer->getPlayerId());
        if (payer && !stuck && payer->canUndoManaSince(entry.delta->payerSerial)) {
            return QStringLiteral("mana was made or spent since; undo the mana first");
        }
    }
    QString why;
    if (!entry.delta || !entry.delta->apply(game, &why)) {
        if (!why.isEmpty()) {
            return why;
        }
        return QStringLiteral(
            "a card has moved since without an entry of its own; if it was used for mana, undo the mana first");
    }
    return {};
}

KeptGame::KeptGame(Server_Game *_game)
    : game(_game),
      snapshot(std::make_unique<const gamestate::GameStateSnapshot>(gamestate::GameStateSnapshot::capture(_game))),
      history(_game->keepUndoHistory())
{
    game->snapshotRegistry().hold(snapshot.get(), snapshot->referencedCards());
}

KeptGame::~KeptGame()
{
    game->snapshotRegistry().release(snapshot.get());
}

bool KeptGame::putBack()
{
    if (snapshot->restore(game)) {
        game->putBackUndoHistory(*history);
        return true;
    }
    qWarning() << "KeptGame: the game could not be put back";
    game->markRewindResync();
    return false;
}

bool anyManaHistory(Server_Game *game)
{
    const auto players = game->getPlayers();
    return std::any_of(players.cbegin(), players.cend(), [](Server_AbstractPlayer *participant) {
        const auto *player = qobject_cast<Server_Player *>(participant);
        return player && player->hasManaHistory();
    });
}

QSet<int> playersWithStuckMana(Server_Game *game)
{
    QSet<int> stuck;
    for (Server_AbstractPlayer *participant : game->getPlayers()) {
        auto *player = qobject_cast<Server_Player *>(participant);
        if (player && player->hasManaHistory() && !player->canUndoManaSince(0)) {
            stuck.insert(player->getPlayerId());
        }
    }
    return stuck;
}

QString
undoEntryWithPayments(Server_Game *game, const ResolveRecord &entry, PaymentUndo &payments, GameEventStorage &ges)
{
    QMap<Server_Player *, QList<Server_Card *>> paid;
    if (entry.delta) {
        for (auto it = entry.delta->zones.constBegin(); it != entry.delta->zones.constEnd(); ++it) {
            auto *holder = qobject_cast<Server_Player *>(game->getPlayers().value(it.key().first, nullptr));
            const Server_CardZone *stack = holder ? holder->getZones().value(ZoneNames::STACK, nullptr) : nullptr;
            if (it.key().second != ZoneNames::STACK || !stack) {
                continue;
            }
            QSet<int> stays;
            for (const Server_Card *card : it.value().cards) {
                stays.insert(card->getId());
            }
            const auto afterIt = entry.delta->zoneCardsAfter.constFind(it.key());
            const bool haveAfter = afterIt != entry.delta->zoneCardsAfter.constEnd();
            QSet<int> addedByEntry;
            if (haveAfter) {
                for (const Server_Card *card : afterIt.value()) {
                    if (card && !stays.contains(card->getId())) {
                        addedByEntry.insert(card->getId());
                    }
                }
            }
            for (Server_Card *card : stack->getCards()) {
                const bool ownedByEntry = payments.rewind || !haveAfter || addedByEntry.contains(card->getId());
                if (!stays.contains(card->getId()) && ownedByEntry && holder->isPaidFor(card)) {
                    paid[holder].append(card);
                }
            }
        }
    }
    if (paid.isEmpty()) {
        return undoEntry(game, entry, payments);
    }
    payments.seen = true;
    // Named now: an ability is gone after the undo, and a face-down spell shows its face in the hand.
    QMap<int, QString> names;
    for (auto it = paid.constBegin(); it != paid.constEnd(); ++it) {
        const Server_Card *only = it.value().size() == 1 ? it.value().first() : nullptr;
        names.insert(it.key()->getPlayerId(), only && !only->getFaceDown() ? only->getName() : QString());
    }
    // Whether the entry can be undone shows only once the payment is back: a cost can have moved cards that it names.
    // So the game is kept as it is now, and put back when anything is refused. What the payment's undo would send is
    // dropped either way: after a refusal nothing has changed, and else the players get the whole table again.
    // Refused only while Undo mana can clear the way, else neither undo would ever work again.
    if (!payments.stuckPlayers) {
        payments.stuckPlayers = playersWithStuckMana(game);
    }
    const auto stuck = [&payments](const Server_Player *holder) {
        return payments.stuckPlayers->contains(holder->getPlayerId());
    };
    QMap<Server_Player *, QString> leftBehind; // whose payments stay, and why
    for (auto it = paid.constBegin(); it != paid.constEnd() && !payments.rewind; ++it) {
        const QString newer = it.key()->newerManaThanPaymentsFor(it.value());
        if (!newer.isEmpty()) {
            if (!stuck(it.key())) {
                return newer;
            }
            leftBehind.insert(it.key(), newer);
        }
    }
    KeptGame before(game);
    QString reason;
    while (true) {
        GameEventStorage dropped;
        Server_Player *blocked = nullptr;
        reason.clear();
        for (auto it = paid.constBegin(); it != paid.constEnd() && !blocked; ++it) {
            if (!leftBehind.contains(it.key())) {
                reason = it.key()->takeBackPaymentsFor(it.value(), payments.rewind, dropped);
                blocked = reason.isEmpty() ? nullptr : it.key();
            }
        }
        if (!blocked) {
            reason = undoEntry(game, entry, payments);
        }
        if (reason.isEmpty()) {
            break;
        }
        if (!before.putBack() || !blocked || !stuck(blocked)) {
            return reason;
        }
        leftBehind.insert(blocked, reason);
    }
    for (auto it = paid.constBegin(); it != paid.constEnd(); ++it) {
        Event_GameLogNotice event;
        event.set_card_name(names.value(it.key()->getPlayerId()).toStdString());
        if (leftBehind.contains(it.key())) {
            event.set_notice_type(Event_GameLogNotice::UNDO_MANA_FAILED);
            event.set_reason(
                QStringLiteral("the mana could not be returned; %1").arg(leftBehind.value(it.key())).toStdString());
            game->enqueueRefusal(event, it.key()->getPlayerId(), nullptr, ges, Server_Game::RefusalAbout::Resolve);
        } else {
            event.set_notice_type(Event_GameLogNotice::MANA_UNDONE);
            ges.enqueueGameEvent(event, it.key()->getPlayerId());
        }
    }
    return {};
}

} // namespace undoentries
