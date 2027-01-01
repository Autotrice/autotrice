#include "server_stack_service.h"

#include "../server.h"
#include "../server_database_interface.h"
#include "../server_protocolhandler.h"
#include "../server_room.h"
#include "effect_duration.h"
#include "game/copy_origin.h"
#include "game/effect_handler.h"
#include "game/effect_support.h"
#include "game/effects/gain_control_duration.h"
#include "game/effects/library_ledger.h"
#include "game/effects/life_replace.h"
#include "game/effects/replacement_body.h"
#include "game/game_config.h"
#include "game/server_abstract_participant.h"
#include "game/server_arrowtarget.h"
#include "game/server_deck_validation_strategy.h"
#include "game/server_effect_statics.h"
#include "game/server_enter_event.h"
#include "game/server_eval_cache.h"
#include "game/server_exile_by.h"
#include "game/server_exile_links.h"
#include "game/server_game_lifecycle_strategy.h"
#include "game/server_granted_abilities.h"
#include "game/server_keyword_statics.h"
#include "game/server_lost_abilities.h"
#include "game/server_match_result_strategy.h"
#include "game/server_pt_statics.h"
#include "game/server_restart.h"
#include "game/server_rules_capabilities.h"
#include "game/server_rules_support.h"
#include "game/server_trigger_offers.h"
#include "game_state_snapshot.h"
#include "left_effects.h"
#include "libcockatrice/protocol/pb/card_attributes.pb.h"
#include "libcockatrice/protocol/pb/command_move_card.pb.h"
#include "libcockatrice/protocol/pb/command_mulligan.pb.h"
#include "libcockatrice/protocol/pb/command_test_player.pb.h"
#include "libcockatrice/protocol/pb/event_resolve_history_changed.pb.h"
#include "libcockatrice/protocol/pb/game_event.pb.h"
#include "libcockatrice/protocol/pb/game_event_container.pb.h"
#include "libcockatrice/protocol/pb/response.pb.h"
#include "libcockatrice/protocol/pb/response_add_test_player.pb.h"
#include "libcockatrice/protocol/pb/server_message.pb.h"
#include "libcockatrice/protocol/pb/serverinfo_game.pb.h"
#include "libcockatrice/protocol/pb/serverinfo_gametype.pb.h"
#include "libcockatrice/protocol/pb/serverinfo_playerproperties.pb.h"
#include "libcockatrice/protocol/pb/serverinfo_replay.pb.h"
#include "libcockatrice/protocol/pb/serverinfo_replay_match.pb.h"
#include "libcockatrice/protocol/pb/serverinfo_user.pb.h"
#include "libcockatrice/protocol/pb/session_event.pb.h"
#include "resolve_pause.h"
#include "rewind_vote.h"
#include "server_abilities.h"
#include "server_abstract_player.h"
#include "server_abstractuserinterface.h"
#include "server_arrow.h"
#include "server_cant_actions.h"
#include "server_card.h"
#include "server_card_effects.h"
#include "server_cardzone.h"
#include "server_combat.h"
#include "server_control_statics.h"
#include "server_draft_deck_validation.h"
#include "server_draft_event.h"
#include "server_enter_copy.h"
#include "server_etb_counters.h"
#include "server_game.h"
#include "server_game_rules_state.h"
#include "server_gap_recorder.h"
#include "server_life_statics.h"
#include "server_mana.h"
#include "server_mutators.h"
#include "server_phasing.h"
#include "server_play_permissions.h"
#include "server_player.h"
#include "server_prerelease_deck_validation.h"
#include "server_prerelease_event.h"
#include "server_prompt.h"
#include "server_response_containers.h"
#include "server_saga.h"
#include "server_sba.h"
#include "server_spectator.h"
#include "server_turn_hooks.h"
#include "undo_entries.h"

#include <QDebug>
#include <QElapsedTimer>
#include <QMetaObject>
#include <QMutexLocker>
#include <QRandomGenerator>
#include <QReadWriteLock>
#include <QRegularExpression>
#include <QRegularExpressionMatch>
#include <QScopeGuard>
#include <QSharedPointer>
#include <QStringList>
#include <QTimer>
#include <algorithm>
#include <google/protobuf/descriptor.h>
#include <google/protobuf/message.h>
#include <iterator>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_set_designation.pb.h>
#include <libcockatrice/protocol/pb/context_deck_select.pb.h>
#include <libcockatrice/protocol/pb/context_ping_changed.pb.h>
#include <libcockatrice/protocol/pb/event_attach_card.pb.h>
#include <libcockatrice/protocol/pb/event_delete_arrow.pb.h>
#include <libcockatrice/protocol/pb/event_destroy_card.pb.h>
#include <libcockatrice/protocol/pb/event_effects_changed.pb.h>
#include <libcockatrice/protocol/pb/event_game_closed.pb.h>
#include <libcockatrice/protocol/pb/event_game_host_changed.pb.h>
#include <libcockatrice/protocol/pb/event_game_joined.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_game_say.pb.h>
#include <libcockatrice/protocol/pb/event_game_state_changed.pb.h>
#include <libcockatrice/protocol/pb/event_join.pb.h>
#include <libcockatrice/protocol/pb/event_kicked.pb.h>
#include <libcockatrice/protocol/pb/event_leave.pb.h>
#include <libcockatrice/protocol/pb/event_player_order_changed.pb.h>
#include <libcockatrice/protocol/pb/event_player_properties_changed.pb.h>
#include <libcockatrice/protocol/pb/event_prerelease.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_closed.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/event_replay_added.pb.h>
#include <libcockatrice/protocol/pb/event_reveal_cards.pb.h>
#include <libcockatrice/protocol/pb/event_roll_die.pb.h>
#include <libcockatrice/protocol/pb/event_set_active_phase.pb.h>
#include <libcockatrice/protocol/pb/event_set_active_player.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/event_stack_changed.pb.h>
#include <libcockatrice/protocol/pb/game_replay.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/ability_grant.h>
#include <libcockatrice/rules/alt_cast_spec.h>
#include <libcockatrice/rules/animate_spec.h>
#include <libcockatrice/rules/attach_spec.h>
#include <libcockatrice/rules/begin_phase_skip.h>
#include <libcockatrice/rules/cant_target.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effects/effect_static.h>
#include <libcockatrice/rules/hand_size_static.h>
#include <libcockatrice/rules/keyword_grant.h>
#include <libcockatrice/rules/parsed_specs.h>
#include <libcockatrice/rules/replacement_spec.h>
#include <libcockatrice/rules/rules_primitives.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/set_state_spec.h>
#include <libcockatrice/rules/untap_other_static.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>
#include <optional>
#include <qlogging.h>
#include <qnamespace.h>
#include <string>

QList<int> StackService::stackResolvers() const
{
    QList<int> out;
    const rules::CardScriptLibrary *library = game.automateCardEffects && game.gameStarted && game.room
                                                  ? game.room->getServer()->getCardScriptLibrary()
                                                  : nullptr;
    for (const StackRef &ref : game.rules->stackOrder) {
        const auto *owner = qobject_cast<const Server_Player *>(game.getPlayers().value(ref.playerId, nullptr));
        Server_CardZone *stack = owner ? owner->getZones().value(ZoneNames::STACK, nullptr) : nullptr;
        Server_Card *card = stack ? stack->getCard(ref.cardId) : nullptr;
        out.append(library && card
                       ? serverrules::opponentWhoMayResolve(const_cast<Server_Game *>(&game), *library, owner, card)
                       : -1);
    }
    return out;
}

void StackService::stackCardAdded(int playerId, int cardId)
{
    StackRef ref{playerId, cardId, game.rules->commandSerial};
    game.rules->stackOrder.removeAll(ref);
    if (game.rules->hasLastRemovedStack && game.rules->lastRemovedStack == ref) {
        // Same card re-entering a stack in this command (an owner reordering): keep its slot.
        ref.batch = game.rules->lastRemovedStack.batch;
        game.rules->stackOrder.insert(qBound(0, game.rules->lastRemovedStackIndex, int(game.rules->stackOrder.size())),
                                      ref);
    } else {
        game.rules->stackOrder.append(ref);
    }
    game.rules->hasLastRemovedStack = false;
    game.rules->stackDirty = true;
}

void StackService::stackCardRemoved(int playerId, int cardId)
{
    const StackRef ref{playerId, cardId};
    const int index = int(game.rules->stackOrder.indexOf(ref));
    if (index < 0) {
        return;
    }
    game.rules->hasLastRemovedStack = true;
    game.rules->lastRemovedStack = game.rules->stackOrder.takeAt(index);
    game.rules->lastRemovedStackIndex = index;
    game.rules->stackDirty = true;
    game.rules->leftStackBatches.insert({playerId, cardId}, game.rules->lastRemovedStack.batch);
}

void StackService::stackPurgePlayer(int playerId)
{
    const qsizetype before = game.rules->stackOrder.size();
    game.rules->stackOrder.removeIf([playerId](const StackRef &ref) { return ref.playerId == playerId; });
    game.rules->hasLastRemovedStack = false;
    if (game.rules->stackOrder.size() != before) {
        game.rules->stackDirty = true;
    }
}

void StackService::setStackSlot(int playerId, int cardId, int index)
{
    const StackRef ref{playerId, cardId};
    if (index < 0 || !game.rules->stackOrder.contains(ref)) {
        return;
    }
    StackRef entry = game.rules->stackOrder.takeAt(game.rules->stackOrder.indexOf(ref));
    // An undo puts an object back: it is still simultaneous with what it was put on the stack with (CR 603.3b).
    entry.batch = game.rules->leftStackBatches.value({playerId, cardId}, entry.batch);
    game.rules->stackOrder.insert(qBound(0, index, int(game.rules->stackOrder.size())), entry);
    game.rules->stackDirty = true;
}

void StackService::renameStackCard(int playerId, int oldCardId, int newCardId)
{
    if (oldCardId == newCardId) {
        return;
    }
    const StackRef oldRef{playerId, oldCardId};
    const int index = int(game.rules->stackOrder.indexOf(oldRef));
    if (index < 0) {
        return;
    }
    const StackRef newRef{playerId, newCardId, game.rules->stackOrder[index].batch};
    game.rules->stackOrder[index] = newRef;
    if (game.rules->hasLastRemovedStack && game.rules->lastRemovedStack == oldRef) {
        game.rules->lastRemovedStack = newRef;
    }
    game.rules->stackDirty = true;
}

int StackService::globalStackIndexOf(int playerId, int cardId) const
{
    return int(game.rules->stackOrder.indexOf(StackRef{playerId, cardId}));
}

const QList<StackRef> &StackService::getStackOrder() const
{
    return game.rules->stackOrder;
}
