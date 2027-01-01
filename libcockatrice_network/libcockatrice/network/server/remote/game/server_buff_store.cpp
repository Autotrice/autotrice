#include "server_buff_store.h"

#include "../server.h"
#include "../server_database_interface.h"
#include "../server_protocolhandler.h"
#include "../server_room.h"
#include "effect_duration.h"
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
#include <libcockatrice/protocol/pb/serverinfo_eot_summary.pb.h>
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

void BuffStore::removeEotBuffs(const QList<EndOfTurnBuff> &buffs)
{
    auto &live = game.rules->eotBuffs;
    followBuffTargets(live);
    for (const EndOfTurnBuff &buff : buffs) {
        if (buff.timestamp != 0) {
            const auto it = std::find_if(live.begin(), live.end(), [&buff](const EndOfTurnBuff &each) {
                return each.timestamp == buff.timestamp && each == buff;
            });
            if (it != live.end()) {
                live.erase(it);
            }
            continue;
        }
        live.removeOne(buff);
    }
}

void BuffStore::pruneEotBuffsOf(int playerId, int cardId, Server_Card *card)
{
    // S5-1: the card is between zones: still the old object, with its old id and zone-change count. Where it ends up
    // (on another player's battlefield it is the same object, CR 400.7) is looked up by followBuffTargets.
    const quintptr cardKey = card ? card->getSerial() : 0;
    const auto moves = [&](int onPlayer, int withId, const QPointer<QObject> &object, int zoneChanges) {
        return zoneChanges >= 0 // it already moved once in this command, so its place is out of date
                   ? card && object == card && zoneChanges == card->getZoneChanges()
                   : onPlayer == playerId && withId == cardId;
    };
    for (int i = game.rules->eotBuffs.size() - 1; i >= 0; --i) {
        EndOfTurnBuff &buff = game.rules->eotBuffs[i];
        if (card && buff.mustBlockAttackerCardId != -1 &&
            moves(buff.mustBlockAttackerPlayerId, buff.mustBlockAttackerCardId, buff.mustBlockAttackerCard,
                  buff.mustBlockAttackerZoneChanges)) {
            if (buff.recordedAttackerCardId < 0) {
                buff.recordedAttackerPlayerId = playerId;
                buff.recordedAttackerCardId = cardId;
            }
            buff.mustBlockAttackerCard = card;
            buff.mustBlockAttackerZoneChanges = card->getZoneChanges();
            buff.mustBlockAttackerCardId = EndOfTurnBuff::kOffBattlefield;
        }
        if (!moves(buff.targetPlayerId, buff.targetCardId, buff.targetCard, buff.targetZoneChanges)) {
            continue;
        }
        buff.targetPlayerId = playerId;
        buff.targetCardId = cardId;
        if (card && !grantedLinesOf(buff, GrantedLineKind::Triggers).isEmpty() &&
            game.rules->departedTriggerBuffs.size() < 32) {
            game.rules->departedTriggerBuffs.append({cardKey, buff});
        }
        if (!card && !buff.duration.card) {
            game.rules->eotBuffs.removeAt(i);
            continue;
        }
        if (!buff.duration.card) {
            if (buff.recordedCardId < 0) {
                buff.recordedPlayerId = playerId;
                buff.recordedCardId = cardId;
            }
            buff.targetCard = card;
            buff.targetZoneChanges = card->getZoneChanges();
        }
        buff.targetCardId = EndOfTurnBuff::kOffBattlefield;
    }
}

void BuffStore::holdStackBuffs(int playerId, int cardId, Server_Card *card)
{
    followBuffTargets(game.rules->eotBuffs);
    for (EndOfTurnBuff &buff : game.rules->eotBuffs) {
        if (!buff.keptFromStack) {
            continue;
        }
        const bool onSpell =
            buff.keptOnZoneChanges >= 0 && buff.targetCard == card && buff.keptOnZoneChanges == card->getZoneChanges();
        const bool onPermanent =
            buff.keptOnZoneChanges < 0 && buff.targetPlayerId == playerId && buff.targetCardId == cardId;
        if (!onSpell && !onPermanent) {
            continue;
        }
        // The first place it had is how the undo step of the effect names it.
        if (buff.recordedCardId < 0) {
            buff.recordedPlayerId = playerId;
            buff.recordedCardId = cardId;
        }
        // Between zones: on no card id, so the battlefield pruning leaves it alone.
        buff.targetCard = card;
        buff.keptOnZoneChanges = card->getZoneChanges();
        buff.targetCardId = EndOfTurnBuff::kOffBattlefield;
    }
}

void BuffStore::settleStackBuffs(Server_Card *card)
{
    const Server_CardZone *zone = card->getZone();
    const bool onTable = zone->getName() == QLatin1String(ZoneNames::TABLE);
    bool moved = false;
    for (EndOfTurnBuff &buff : game.rules->eotBuffs) {
        // targetZoneChanges >= 0: pruned by this move (it left the battlefield), not held.
        if (!buff.keptFromStack || buff.targetCard != card || buff.targetCardId != EndOfTurnBuff::kOffBattlefield ||
            buff.targetZoneChanges >= 0) {
            continue;
        }
        buff.targetPlayerId = zone->getPlayer()->getPlayerId();
        buff.targetCardId = card->getId();
        buff.keptOnZoneChanges = onTable ? -1 : card->getZoneChanges();
        if (onTable) {
            buff.targetCard = nullptr;
        }
        moved = true;
    }
    if (moved) {
        serverrules::invalidateActiveEvalCache(&game);
    }
}

void BuffStore::restampStackBuffs(const Server_Card *card)
{
    for (EndOfTurnBuff &buff : game.rules->eotBuffs) {
        if (buff.keptFromStack && buff.keptOnZoneChanges >= 0 && buff.targetCard == card) {
            buff.keptOnZoneChanges = card->getZoneChanges();
        }
    }
    serverrules::invalidateActiveEvalCache(&game);
}

void BuffStore::eotDeltaOf(int playerId, int cardId, int &power, int &toughness) const
{
    power = 0;
    toughness = 0;
    for (const EndOfTurnBuff &buff : getEotBuffs()) {
        if (buff.targetPlayerId == playerId && buff.targetCardId == cardId) {
            power += buff.addPower;
            toughness += buff.addToughness;
        }
    }
}

QStringList BuffStore::eotKeywordsOf(int playerId, int cardId) const
{
    QStringList keywords;
    for (const EndOfTurnBuff &buff : getEotBuffs()) {
        if (buff.targetPlayerId == playerId && buff.targetCardId == cardId) {
            for (const QString &keyword : buff.addKeywords) {
                if (!keywords.contains(keyword)) {
                    keywords.append(keyword);
                }
            }
            if (game.activePlayer == playerId) {
                for (const QString &keyword : buff.controllerTurnKeywords) {
                    if (!keywords.contains(keyword)) {
                        keywords.append(keyword);
                    }
                }
            }
        }
    }
    return keywords;
}

int BuffStore::eotPtSwitchesOf(int playerId, int cardId) const
{
    int count = 0;
    for (const EndOfTurnBuff &buff : getEotBuffs()) {
        if (buff.targetPlayerId == playerId && buff.targetCardId == cardId &&
            buff.addKeywords.contains(QString::fromLatin1(rules::kPumpSwitchPT))) {
            ++count;
        }
    }
    return count;
}

bool BuffStore::eotSetPtOf(int playerId, int cardId, int &power, int &toughness, bool *bothSides) const
{
    bool found = false;
    bool sawPower = false;
    bool sawToughness = false;
    quint64 powerTs = 0;
    quint64 toughnessTs = 0;
    for (const EndOfTurnBuff &buff : getEotBuffs()) {
        if (buff.setsPT && buff.targetPlayerId == playerId && buff.targetCardId == cardId) {
            // A6: a live count has no stored number; recomputePtStatics reads it off the board.
            if (buff.setsPower && !buff.livePower &&
                (!sawPower || (buff.timestamp == 0 ? powerTs == 0 : buff.timestamp >= powerTs))) {
                power = buff.setPower;
                sawPower = true;
                powerTs = buff.timestamp;
            }
            if (buff.setsToughness && !buff.liveToughness &&
                (!sawToughness || (buff.timestamp == 0 ? toughnessTs == 0 : buff.timestamp >= toughnessTs))) {
                toughness = buff.setToughness;
                sawToughness = true;
                toughnessTs = buff.timestamp;
            }
            found = true;
        }
    }
    if (bothSides) {
        *bothSides = sawPower && sawToughness;
    }
    return found;
}

QStringList BuffStore::eotTypesOf(int playerId, int cardId) const
{
    QStringList types;
    for (const EndOfTurnBuff &buff : getEotBuffs()) {
        if (buff.targetPlayerId == playerId && buff.targetCardId == cardId) {
            for (const QString &type : buff.addTypes) {
                if (!types.contains(type)) {
                    types.append(type);
                }
            }
        }
    }
    return types;
}

void BuffStore::eotSummaryInfoOf(int playerId, int cardId, ServerInfo_EotSummary &out) const
{
    int power = 0;
    int toughness = 0;
    eotDeltaOf(playerId, cardId, power, toughness);
    if (power != 0 || toughness != 0) {
        out.set_power_delta(power);
        out.set_toughness_delta(toughness);
    }
    int setPower = 0;
    int setToughness = 0;
    if (eotSetPtOf(playerId, cardId, setPower, setToughness)) {
        bool setsPower = false;
        bool setsToughness = false;
        for (const EndOfTurnBuff &buff : getEotBuffs()) {
            if (buff.setsPT && buff.targetPlayerId == playerId && buff.targetCardId == cardId) {
                setsPower = setsPower || (buff.setsPower && !buff.livePower);
                setsToughness = setsToughness || (buff.setsToughness && !buff.liveToughness);
            }
        }
        if (setsPower) {
            out.set_sets_power(true);
            out.set_set_power(setPower);
        }
        if (setsToughness) {
            out.set_sets_toughness(true);
            out.set_set_toughness(setToughness);
        }
    }
    const QStringList types = eotTypesOf(playerId, cardId);
    bool removesCardTypes = false;
    bool removesSubTypes = false;
    QStringList removedTypes;
    for (const EndOfTurnBuff &buff : getEotBuffs()) {
        if (buff.targetPlayerId == playerId && buff.targetCardId == cardId) {
            removesCardTypes = removesCardTypes || buff.removeCardTypes;
            removesSubTypes =
                removesSubTypes || buff.removeSubTypes || buff.removeCreatureTypes || buff.removeLandTypes;
            for (const QString &type : buff.removeTypes) {
                if (!removedTypes.contains(type)) {
                    removedTypes.append(type);
                }
            }
        }
    }
    if (eotAllCreatureTypesOf(playerId, cardId)) {
        out.set_every_creature_type(true);
    }
    if (removesCardTypes) {
        out.set_loses_card_types(true);
    } else if (removesSubTypes) {
        out.set_loses_subtypes(true);
    }
    for (const QString &type : removedTypes) {
        out.add_removed_types(type.toStdString());
    }
    for (const QString &type : types) {
        out.add_added_types(type.toStdString());
    }
    for (const EndOfTurnBuff &buff : getEotBuffs()) {
        if (buff.changesColors && buff.targetPlayerId == playerId && buff.targetCardId == cardId) {
            ServerInfo_EotSummary::ColorChange *change = out.add_color_changes();
            for (const QString &color : buff.colors) {
                change->add_colors(color.toStdString());
            }
            change->set_overwrite(buff.overwriteColors);
        }
    }
    for (const QString &keyword : eotKeywordsOf(playerId, cardId)) {
        out.add_keywords(keyword.toStdString());
    }
    if (regenShieldsOf(playerId, cardId) > 0) {
        out.set_regeneration_shield(true);
    }
    if (const int shield = preventShieldOf(playerId, cardId); shield > 0) {
        out.set_prevent_damage(shield);
        out.set_prevent_all_threshold(EndOfTurnBuff::kPreventAll);
    }
    if (!game.combatDamageStep) {
        // A combat-only shield is not counted by preventShieldOf outside the combat damage step; show it anyway.
        qint64 combatOnly = 0;
        for (const EndOfTurnBuff &buff : getEotBuffs()) {
            if (buff.preventAmount > 0 && buff.preventCombatOnly && !buff.preventAnyVictim &&
                buff.targetPlayerId == playerId && buff.targetCardId == cardId) {
                combatOnly += buff.preventAmount;
            }
        }
        if (combatOnly > 0) {
            out.set_prevent_combat_damage(static_cast<int>(qMin<qint64>(combatOnly, EndOfTurnBuff::kPreventAll)));
            out.set_prevent_all_threshold(EndOfTurnBuff::kPreventAll);
        }
    }
}

QString BuffStore::eotSummaryText(const ServerInfo_EotSummary &summary)
{
    const auto joined = [](const auto &values) {
        QStringList out;
        for (const std::string &value : values) {
            out.append(QString::fromStdString(value));
        }
        return out;
    };
    QStringList parts;
    if (summary.has_power_delta() || summary.has_toughness_delta()) {
        const int power = summary.power_delta();
        const int toughness = summary.toughness_delta();
        parts.append(QStringLiteral("%1%2/%3%4")
                         .arg(power >= 0 ? QStringLiteral("+") : QString())
                         .arg(power)
                         .arg(toughness >= 0 ? QStringLiteral("+") : QString())
                         .arg(toughness));
    }
    if (summary.sets_power() && summary.sets_toughness()) {
        parts.append(QStringLiteral("becomes %1/%2").arg(summary.set_power()).arg(summary.set_toughness()));
    } else if (summary.sets_power()) {
        parts.append(QStringLiteral("power becomes %1").arg(summary.set_power()));
    } else if (summary.sets_toughness()) {
        parts.append(QStringLiteral("toughness becomes %1").arg(summary.set_toughness()));
    }
    if (summary.every_creature_type()) {
        parts.append(QStringLiteral("is every creature type"));
    }
    if (summary.loses_card_types()) {
        parts.append(QStringLiteral("loses its card types"));
    } else if (summary.loses_subtypes()) {
        parts.append(QStringLiteral("loses its subtypes"));
    }
    if (summary.removed_types_size() > 0) {
        parts.append(QStringLiteral("loses ") + joined(summary.removed_types()).join(QLatin1Char(' ')));
    }
    if (summary.added_types_size() > 0) {
        parts.append((summary.loses_card_types() ? QStringLiteral("becomes ") : QStringLiteral("is also ")) +
                     joined(summary.added_types()).join(QLatin1Char(' ')));
    }
    for (const auto &change : summary.color_changes()) {
        const QString names =
            change.colors_size() == 0 ? QStringLiteral("colorless") : joined(change.colors()).join(QLatin1Char(' '));
        parts.append((change.overwrite() ? QStringLiteral("becomes ") : QStringLiteral("is also ")) + names);
    }
    parts.append(joined(summary.keywords()));
    if (summary.regeneration_shield()) {
        parts.append(QStringLiteral("regeneration shield"));
    }
    if (const int shield = summary.prevent_damage(); shield > 0) {
        parts.append(shield >= summary.prevent_all_threshold()
                         ? QStringLiteral("prevents all damage")
                         : QStringLiteral("prevents the next %1 damage").arg(shield));
    }
    if (const int combatOnly = summary.prevent_combat_damage(); combatOnly > 0) {
        parts.append(combatOnly >= summary.prevent_all_threshold()
                         ? QStringLiteral("prevents all combat damage")
                         : QStringLiteral("prevents the next %1 combat damage").arg(combatOnly));
    }
    return parts.join(QStringLiteral(", "));
}

QString BuffStore::eotSummaryOf(int playerId, int cardId) const
{
    ServerInfo_EotSummary summary;
    eotSummaryInfoOf(playerId, cardId, summary);
    return eotSummaryText(summary);
}

bool BuffStore::eotApplyTypes(int playerId, int cardId, QStringList &types) const
{
    bool changed = false;
    for (const EndOfTurnBuff &buff : getEotBuffs()) {
        if (buff.targetPlayerId != playerId || buff.targetCardId != cardId) {
            continue;
        }
        if (!buff.removeCardTypes && !buff.removeSubTypes && !buff.removeCreatureTypes && !buff.removeLandTypes &&
            buff.removeTypes.isEmpty() && buff.addTypes.isEmpty()) {
            continue;
        }
        rules::applyTypeChange(types, buff.removeCardTypes, buff.removeSubTypes, buff.removeCreatureTypes,
                               buff.addTypes, buff.removeLandTypes, buff.removeTypes);
        changed = true;
    }
    return changed;
}

bool BuffStore::eotAllCreatureTypesOf(int playerId, int cardId) const
{
    // Timestamp order (CR 613.7): a later Animate that removes the creature types (or every subtype or card type)
    // undoes an earlier "is every creature type"; within one buff the removals come first.
    bool all = false;
    for (const EndOfTurnBuff &buff : getEotBuffs()) {
        if (buff.targetPlayerId != playerId || buff.targetCardId != cardId) {
            continue;
        }
        if (buff.removeCreatureTypes || buff.removeSubTypes || buff.removeCardTypes) {
            all = false;
        }
        if (buff.allCreatureTypes) {
            all = true;
        }
    }
    return all;
}

bool BuffStore::eotApplyColors(int playerId, int cardId, QStringList &colors, bool *overwrote) const
{
    bool changed = false;
    for (const EndOfTurnBuff &buff : getEotBuffs()) {
        if (!buff.changesColors || buff.targetPlayerId != playerId || buff.targetCardId != cardId) {
            continue;
        }
        if (buff.overwriteColors) {
            colors = buff.colors;
            if (overwrote) {
                *overwrote = true;
            }
        } else {
            for (const QString &color : buff.colors) {
                if (!colors.contains(color)) {
                    colors.append(color);
                }
            }
        }
        changed = true;
    }
    return changed;
}

bool BuffStore::preventShieldFrom(const EndOfTurnBuff &buff, const Server_Card *source)
{
    if (!buff.preventsOnlyFromSource()) {
        return true;
    }
    const Server_CardZone *zone = source ? source->getZone() : nullptr;
    return source && zone && source->getId() == buff.preventSourceCardId &&
           zone->getPlayer()->getPlayerId() == buff.preventSourcePlayerId &&
           source->getZoneChanges() == buff.preventSourceZoneChanges;
}

int BuffStore::preventShieldOf(int playerId, int cardId, const Server_Card *source, bool reflectOnly) const
{
    qint64 total = 0;
    for (const EndOfTurnBuff &buff : getEotBuffs()) {
        if (buff.preventAmount > 0 && (!reflectOnly || buff.preventReflect) &&
            (game.combatDamageStep || !buff.preventCombatOnly) &&
            (buff.preventAnyVictim || (buff.targetPlayerId == playerId && buff.targetCardId == cardId)) &&
            (source ? preventShieldFrom(buff, source) : !(buff.preventAnyVictim && buff.preventsOnlyFromSource()))) {
            total += buff.preventAmount;
        }
    }
    return int(qMin<qint64>(total, EndOfTurnBuff::kPreventAll));
}

int BuffStore::regenShieldsOf(int playerId, int cardId) const
{
    int count = 0;
    for (const EndOfTurnBuff &buff : getEotBuffs()) {
        if (buff.regenShield && buff.targetPlayerId == playerId && buff.targetCardId == cardId) {
            ++count;
        }
    }
    return count;
}

bool BuffStore::buffSourceHolds(const EndOfTurnBuff &buff) const
{
    for (Server_Player *player : serverrules::livePlayers(&game)) {
        Server_CardZone *table = player->getZones().value(ZoneNames::TABLE);
        for (const Server_Card *source : table ? table->getCards() : QList<Server_Card *>()) {
            if (source->getSerial() == buff.duration.sourceKey) {
                return source->getZoneChanges() == buff.duration.sourceZoneChanges &&
                       (buff.duration.sourceController < 0 ||
                        player->getPlayerId() == buff.duration.sourceController) &&
                       (!buff.duration.sourceTapped || source->getTapped());
            }
        }
    }
    return false;
}

const QList<EndOfTurnBuff> &BuffStore::getEotBuffs() const
{
    followBuffTargets(game.rules->eotBuffs); // S5-1: a card may have moved earlier in this command
    return game.rules->eotBuffs;
}

void BuffStore::replaceEotBuffs(const QList<EndOfTurnBuff> &remove, const QList<EndOfTurnBuff> &add)
{
    removeEotBuffs(remove);
    addEotBuffs(add);
}

void BuffStore::addEotBuffs(const QList<EndOfTurnBuff> &buffs)
{
    quint64 stamp = 0;
    for (EndOfTurnBuff buff : buffs) {
        if (buff.timestamp == 0) {
            if (stamp == 0) {
                stamp = game.nextTimestamp();
            }
            buff.timestamp = stamp;
        }
        if (buff.targetSerial == 0) {
            if (const auto *held = qobject_cast<const Server_Card *>(buff.targetCard.data())) {
                buff.targetSerial = held->getSerial();
            } else if (buff.targetCardId >= 0) {
                auto *holder = qobject_cast<Server_Player *>(game.getPlayers().value(buff.targetPlayerId, nullptr));
                Server_CardZone *table = holder ? holder->getZones().value(ZoneNames::TABLE) : nullptr;
                if (const Server_Card *card = table ? table->getCard(buff.targetCardId) : nullptr) {
                    buff.targetSerial = card->getSerial();
                }
            }
        }
        if (buff.mustBlockAttackerSerial == 0) {
            if (const auto *held = qobject_cast<const Server_Card *>(buff.mustBlockAttackerCard.data())) {
                buff.mustBlockAttackerSerial = held->getSerial();
            } else if (buff.mustBlockAttackerCardId >= 0) {
                auto *holder =
                    qobject_cast<Server_Player *>(game.getPlayers().value(buff.mustBlockAttackerPlayerId, nullptr));
                Server_CardZone *table = holder ? holder->getZones().value(ZoneNames::TABLE) : nullptr;
                if (const Server_Card *card = table ? table->getCard(buff.mustBlockAttackerCardId) : nullptr) {
                    buff.mustBlockAttackerSerial = card->getSerial();
                }
            }
        }
        game.rules->eotBuffs.append(buff);
    }
}

void BuffStore::rebindEndOfTurnBuffs() const
{
    if (game.rules->eotBuffs.isEmpty()) {
        return;
    }
    // One pass over the live zones per recompute, not one scan per buff.
    QHash<quintptr, const Server_Card *> onTable;
    for (Server_Player *player : serverrules::livePlayers(&game)) {
        const Server_CardZone *table = player->getZones().value(ZoneNames::TABLE);
        for (const Server_Card *card : table ? table->getCards() : QList<Server_Card *>()) {
            onTable.insert(card->getSerial(), card);
        }
    }
    const auto find = [&onTable](quintptr serial) -> const Server_Card * {
        return serial == 0 ? nullptr : onTable.value(serial, nullptr);
    };
    for (EndOfTurnBuff &buff : game.rules->eotBuffs) {
        if (buff.targetSerial != 0 && buff.targetCardId >= 0) {
            const Server_Card *card = find(buff.targetSerial);
            if (card) {
                const Server_CardZone *zone = card->getZone();
                const int newPlayer = zone->getPlayer()->getPlayerId();
                const int newCard = card->getId();
                if (buff.targetPlayerId != newPlayer || buff.targetCardId != newCard) {
                    if (buff.recordedCardId < 0) {
                        buff.recordedPlayerId = buff.targetPlayerId;
                        buff.recordedCardId = buff.targetCardId;
                    }
                    buff.targetPlayerId = newPlayer;
                    buff.targetCardId = newCard;
                }
            }
        }
        if (buff.mustBlockAttackerSerial != 0 && buff.mustBlockAttackerCardId >= 0) {
            const Server_Card *card = find(buff.mustBlockAttackerSerial);
            if (card) {
                const Server_CardZone *zone = card->getZone();
                const int newPlayer = zone->getPlayer()->getPlayerId();
                const int newCard = card->getId();
                if (buff.mustBlockAttackerPlayerId != newPlayer || buff.mustBlockAttackerCardId != newCard) {
                    if (buff.recordedAttackerCardId < 0) {
                        buff.recordedAttackerPlayerId = buff.mustBlockAttackerPlayerId;
                        buff.recordedAttackerCardId = buff.mustBlockAttackerCardId;
                    }
                    buff.mustBlockAttackerPlayerId = newPlayer;
                    buff.mustBlockAttackerCardId = newCard;
                }
            }
        }
    }
}

const QList<QPair<quintptr, EndOfTurnBuff>> &BuffStore::getDepartedTriggerBuffs() const
{
    return game.rules->departedTriggerBuffs;
}

void BuffStore::clearDepartedTriggerBuffs()
{
    game.rules->departedTriggerBuffs.clear();
}
