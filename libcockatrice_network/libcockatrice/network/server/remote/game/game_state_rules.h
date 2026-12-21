#ifndef GAME_STATE_RULES_H
#define GAME_STATE_RULES_H

/// Capture, comparison and restore of the game-wide rules state (Server_Game::RulesState) for undo (S2).
///
/// Internal to the snapshot code: include game_state_snapshot.h for the API. The fields of RulesState are listed in
/// five groups below, so a delta keeps only the groups that changed. Left OUT on purpose:
///   resolveHistory, nextResolveRecordId, publishedResolveIds, resolvesRecorded (S3 decides how they interact),
///   gapRecorderPtr, gapFlushDeadline (diagnostics), sentEffectLines (what clients last got, resynced after undo),
///   resolveDepth, commandResolveDepth, resolveEntered, evaluatingLayer2, automatedControlChangeDepth, counterActor,
///   leavingPlayer (live only inside a command), turnHooks (callbacks registered once in the constructor).
/// Equality (rsame) is exact for every captured field except in four types nobody can compare field by field: a
/// pending prompt, a held trigger event and a spell's facts compare by their identifying fields (see their rsame), and
/// the enter-prompt queue counts as equal only while it has no entries. Shared pointers (the turn histories, the combat
/// advance, an effect's counted expressions) compare by address: the histories are copy-on-write, so a changed one is a
/// new object.

#include "game_state_same.h"
#include "game_state_snapshot.h"
#include "server_game_rules_state.h"

#include <QHash>
#include <QList>
#include <QMap>
#include <QPair>
#include <QSet>
#include <cstddef>
#include <functional>
#include <memory>
#include <optional>
#include <tuple>
#include <type_traits>
#include <utility>

namespace gamestate
{

/// Friend of Server_Game, the rules-state classes and PlayPermissionBook, CombatState, EnterPromptQueue.
struct RulesAccess
{
    using RulesState = Server_Game::RulesState;
    static const RulesState &rulesOf(const Server_Game &game)
    {
        return *game.rules;
    }
    static RulesState &rulesOf(Server_Game &game)
    {
        return *game.rules;
    }
    static GameScalars captureGame(const Server_Game &game);
    static void restoreGame(Server_Game &game, const GameScalars &state);
    static bool sameBook(const serverrules::PlayPermissionBook &a, const serverrules::PlayPermissionBook &b);
    static bool sameCombat(const CombatState &a, const CombatState &b);
    static bool sameEnterQueue(const EnterPromptQueue &a, const EnterPromptQueue &b);
};

// ---- rsame: exact equality, overloads declared first so the templates find them -----------------------------------

template <class T> bool rsame(const T &a, const T &b);
template <class T> bool rsame(const QList<T> &a, const QList<T> &b);
template <class T> bool rsame(const QSet<T> &a, const QSet<T> &b);
template <class K, class V> bool rsame(const QMap<K, V> &a, const QMap<K, V> &b);
template <class K, class V> bool rsame(const QHash<K, V> &a, const QHash<K, V> &b);
template <class T> bool rsame(const std::optional<T> &a, const std::optional<T> &b);
template <class A, class B> bool rsame(const std::pair<A, B> &a, const std::pair<A, B> &b);
template <class T> bool rsame(const std::shared_ptr<T> &a, const std::shared_ptr<T> &b);
template <class... T> bool rsame(const std::tuple<T...> &a, const std::tuple<T...> &b);
bool rsame(const std::function<void()> &a, const std::function<void()> &b);
bool rsame(const RememberedObject &a, const RememberedObject &b);
bool rsame(const CombatState &a, const CombatState &b);
bool rsame(const EnterPromptQueue &a, const EnterPromptQueue &b);
bool rsame(const serverrules::PlayPermissionBook &a, const serverrules::PlayPermissionBook &b);
bool rsame(const serverrules::PlayGate &a, const serverrules::PlayGate &b);
bool rsame(const PendingResolve &a, const PendingResolve &b);
bool rsame(const TriggerEvent &a, const TriggerEvent &b);
bool rsame(const rules::SpellFacts &a, const rules::SpellFacts &b);
bool rsame(const EffectStatic &a, const EffectStatic &b);
bool rsame(const EndOfTurnBuff &a, const EndOfTurnBuff &b);
bool rsame(const ControlEffect &a, const ControlEffect &b);
bool rsame(const EndStepDuty &a, const EndStepDuty &b);
bool rsame(const serverrules::PlayPermission &a, const serverrules::PlayPermission &b);
bool rsame(const serverrules::CastKeyword &a, const serverrules::CastKeyword &b);
bool rsame(const serverrules::SpendAllowance &a, const serverrules::SpendAllowance &b);
bool rsame(const CombatAttack &a, const CombatAttack &b);
bool rsame(const CombatIssue &a, const CombatIssue &b);
bool rsame(const SbaState &a, const SbaState &b);
bool rsame(const RulesAccess::RulesState::TurnChange &a, const RulesAccess::RulesState::TurnChange &b);
bool rsame(const RulesAccess::RulesState::ExtraPhaseEntry &a, const RulesAccess::RulesState::ExtraPhaseEntry &b);
bool rsame(const RulesAccess::RulesState::PhaseSkipEntry &a, const RulesAccess::RulesState::PhaseSkipEntry &b);
bool rsame(const RulesAccess::RulesState::PendingExtraTurn &a, const RulesAccess::RulesState::PendingExtraTurn &b);

/// Types with an operator== compare with it; a type without one must get an overload above (a compile error otherwise,
/// so no field is ever silently treated as "different" or "equal").
template <class T> bool rsame(const T &a, const T &b)
{
    if constexpr (requires {
                      { a == b } -> std::convertible_to<bool>;
                  }) {
        return a == b;
    } else {
        static_assert(sizeof(T) == 0, "rsame: add an overload for this type");
        return false;
    }
}

template <class T> bool rsame(const QList<T> &a, const QList<T> &b)
{
    if (a.size() != b.size()) {
        return false;
    }
    for (qsizetype i = 0; i < a.size(); ++i) {
        if (!rsame(a.at(i), b.at(i))) {
            return false;
        }
    }
    return true;
}

template <class T> bool rsame(const QSet<T> &a, const QSet<T> &b)
{
    return a == b;
}

template <class K, class V> bool rsame(const QMap<K, V> &a, const QMap<K, V> &b)
{
    if (a.size() != b.size()) {
        return false;
    }
    for (auto it = a.constBegin(); it != a.constEnd(); ++it) {
        const auto other = b.constFind(it.key());
        if (other == b.constEnd() || !rsame(it.value(), other.value())) {
            return false;
        }
    }
    return true;
}

template <class K, class V> bool rsame(const QHash<K, V> &a, const QHash<K, V> &b)
{
    if (a.size() != b.size()) {
        return false;
    }
    for (auto it = a.constBegin(); it != a.constEnd(); ++it) {
        const auto other = b.constFind(it.key());
        if (other == b.constEnd() || !rsame(it.value(), other.value())) {
            return false;
        }
    }
    return true;
}

template <class T> bool rsame(const std::optional<T> &a, const std::optional<T> &b)
{
    return a.has_value() == b.has_value() && (!a.has_value() || rsame(*a, *b));
}

template <class A, class B> bool rsame(const std::pair<A, B> &a, const std::pair<A, B> &b)
{
    return rsame(a.first, b.first) && rsame(a.second, b.second);
}

template <class T> bool rsame(const std::shared_ptr<T> &a, const std::shared_ptr<T> &b)
{
    return a.get() == b.get();
}

template <class... T> bool rsame(const std::tuple<T...> &a, const std::tuple<T...> &b)
{
    return [&]<std::size_t... I>(std::index_sequence<I...>) {
        return (rsame(std::get<I>(a), std::get<I>(b)) && ...);
    }(std::index_sequence_for<T...>{});
}

/// A callback can't be compared: two are equal when both are set or both empty.
inline bool rsame(const std::function<void()> &a, const std::function<void()> &b)
{
    return bool(a) == bool(b);
}

inline bool rsame(const RememberedObject &a, const RememberedObject &b)
{
    return same(a, b);
}

inline bool rsame(const CombatState &a, const CombatState &b)
{
    return RulesAccess::sameCombat(a, b);
}

inline bool rsame(const EnterPromptQueue &a, const EnterPromptQueue &b)
{
    return RulesAccess::sameEnterQueue(a, b);
}

inline bool rsame(const serverrules::PlayPermissionBook &a, const serverrules::PlayPermissionBook &b)
{
    return RulesAccess::sameBook(a, b);
}

/// A gate is immutable once built: the condition by address, the svars by value.
inline bool rsame(const serverrules::PlayGate &a, const serverrules::PlayGate &b)
{
    return a.condition.get() == b.condition.get() && a.svars == b.svars;
}

/// No field-by-field comparison exists for these three (a TriggerEvent and a SpellFacts carry some 250 captured
/// card facts each, a PendingResolve a whole prompt). They compare by their identifying fields: what happened, to
/// which object, when, and the sizes of their lists. They are append-only records of one command or one prompt, so a
/// change that leaves every one of these fields alone is not a change of state.
inline bool rsame(const rules::SpellFacts &a, const rules::SpellFacts &b)
{
    return a.card.name == b.card.name && a.card.cmc == b.card.cmc && a.card.controllerId == b.card.controllerId &&
           a.colorsKnown == b.colorsKnown && a.colors == b.colors && a.xKnown == b.xKnown &&
           a.hasXInCost == b.hasXInCost && a.singleKnown == b.singleKnown && a.takesOneTarget == b.takesOneTarget &&
           a.paidKnown == b.paidKnown && a.manaSpent == b.manaSpent && a.timesKicked == b.timesKicked &&
           a.manaTypesKnown == b.manaTypesKnown && a.coloredManaSpent == b.coloredManaSpent &&
           a.sourceKnown == b.sourceKnown && a.throughSource == b.throughSource && a.hostKnown == b.hostKnown &&
           a.hostId == b.hostId && a.hostZoneChanges == b.hostZoneChanges;
}

inline bool rsame(const TriggerEvent &a, const TriggerEvent &b)
{
    return a.kind == b.kind && a.subject == b.subject && a.subjectZoneChanges == b.subjectZoneChanges &&
           a.newCardZoneChanges == b.newCardZoneChanges && a.name == b.name && a.activeFace == b.activeFace &&
           a.faceDown == b.faceDown && a.token == b.token && a.enterReplaced == b.enterReplaced &&
           a.enterHeld == b.enterHeld && a.controllerId == b.controllerId && a.ownerId == b.ownerId &&
           a.priorThisTurn == b.priorThisTurn && a.eventAmount == b.eventAmount && a.eventCmc == b.eventCmc &&
           a.abilityToken == b.abilityToken && a.spellTargetEvent == b.spellTargetEvent &&
           a.spellPaidEvent == b.spellPaidEvent && rsame(a.spell, b.spell) &&
           a.priorTargets.size() == b.priorTargets.size() && a.castHistory.size() == b.castHistory.size() &&
           a.phase == b.phase && a.batch.size() == b.batch.size() && a.originZone == b.originZone &&
           a.destinationZone == b.destinationZone && a.sourceCard == b.sourceCard && a.turnPlayerId == b.turnPlayerId &&
           a.declared.size() == b.declared.size() && a.blockers.size() == b.blockers.size() &&
           a.blockerCard == b.blockerCard && a.attachedTo == b.attachedTo;
}

inline bool rsame(const PendingResolve &a, const PendingResolve &b)
{
    return a.promptId == b.promptId && a.casterId == b.casterId && a.cardId == b.cardId && a.cardName == b.cardName &&
           a.faceName == b.faceName && a.responderId == b.responderId && a.answers == b.answers &&
           a.deadline == b.deadline && a.revealsDraw == b.revealsDraw && a.paused.get() == b.paused.get() &&
           a.enterCopy == b.enterCopy && a.enterChoice == b.enterChoice && a.enterDevour == b.enterDevour &&
           a.enterBackup == b.enterBackup && a.enterAttachHost == b.enterAttachHost &&
           a.enterTapUnlessLife == b.enterTapUnlessLife && a.enterTapUnlessReveal == b.enterTapUnlessReveal &&
           a.madness == b.madness && a.miracle == b.miracle && a.miracleKeyword == b.miracleKeyword &&
           a.crewNeeded == b.crewNeeded && a.crewVehicleId == b.crewVehicleId && a.spec.kind == b.spec.kind &&
           a.spec.text == b.spec.text && a.spec.step == b.spec.step && a.spec.options.size() == b.spec.options.size();
}

/// EffectStatic: every field (40).
inline bool rsame(const EffectStatic &a, const EffectStatic &b)
{
    return rsame(a.controllerId, b.controllerId) && rsame(a.sourcePlayerId, b.sourcePlayerId) &&
           rsame(a.sourceCardId, b.sourceCardId) && rsame(a.statics, b.statics) &&
           rsame(a.replacements, b.replacements) && rsame(a.id, b.id) && rsame(a.triggers, b.triggers) &&
           rsame(a.duration, b.duration) && rsame(a.remembered, b.remembered) &&
           rsame(a.exileOnMoved, b.exileOnMoved) && rsame(a.forgetOnMoved, b.forgetOnMoved) &&
           rsame(a.exileOnMovedSource, b.exileOnMovedSource) &&
           rsame(a.exileOnMovedSourceZone, b.exileOnMovedSourceZone) &&
           rsame(a.watchedSourceZoneChanges, b.watchedSourceZoneChanges) && rsame(a.boon, b.boon) &&
           rsame(a.exileOnImprintedMoved, b.exileOnImprintedMoved) && rsame(a.forgetOnCast, b.forgetOnCast) &&
           rsame(a.castBound, b.castBound) && rsame(a.boundSpell, b.boundSpell) &&
           rsame(a.forgetCounter, b.forgetCounter) && rsame(a.remembers, b.remembers) &&
           rsame(a.imprints, b.imprints) && rsame(a.imprinted, b.imprinted) &&
           rsame(a.rememberedNumber, b.rememberedNumber) && rsame(a.chosenNumber, b.chosenNumber) &&
           rsame(a.chosenPlayerId, b.chosenPlayerId) && rsame(a.remembersPlayer, b.remembersPlayer) &&
           rsame(a.rememberedPlayers, b.rememberedPlayers) && rsame(a.delayed, b.delayed) && rsame(a.armed, b.armed) &&
           rsame(a.fired, b.fired) && rsame(a.oneOff, b.oneOff) && rsame(a.sourceCard, b.sourceCard) &&
           rsame(a.sourceObject, b.sourceObject) && rsame(a.sourceRecorded, b.sourceRecorded) &&
           rsame(a.hostZoneChanges, b.hostZoneChanges) && rsame(a.exileLink, b.exileLink) &&
           rsame(a.exiledWith, b.exiledWith) && rsame(a.sourceZoneChanges, b.sourceZoneChanges) &&
           rsame(a.timestamp, b.timestamp);
}

/// EndOfTurnBuff: every field (63).
inline bool rsame(const EndOfTurnBuff &a, const EndOfTurnBuff &b)
{
    return rsame(a.targetPlayerId, b.targetPlayerId) && rsame(a.targetCardId, b.targetCardId) &&
           rsame(a.targetCard, b.targetCard) && rsame(a.targetZoneChanges, b.targetZoneChanges) &&
           rsame(a.recordedPlayerId, b.recordedPlayerId) && rsame(a.recordedCardId, b.recordedCardId) &&
           rsame(a.addPower, b.addPower) && rsame(a.addToughness, b.addToughness) &&
           rsame(a.addKeywords, b.addKeywords) && rsame(a.removeKeywords, b.removeKeywords) &&
           rsame(a.removeAllAbilities, b.removeAllAbilities) && rsame(a.removedAbilityIndex, b.removedAbilityIndex) &&
           rsame(a.revertCost, b.revertCost) && rsame(a.enchantKeywords, b.enchantKeywords) &&
           rsame(a.goadedBy, b.goadedBy) && rsame(a.detainedBy, b.detainedBy) &&
           rsame(a.mustBlockAttackerPlayerId, b.mustBlockAttackerPlayerId) &&
           rsame(a.mustBlockAttackerCardId, b.mustBlockAttackerCardId) &&
           rsame(a.mustBlockAttackerCard, b.mustBlockAttackerCard) &&
           rsame(a.mustBlockAttackerZoneChanges, b.mustBlockAttackerZoneChanges) &&
           rsame(a.recordedAttackerPlayerId, b.recordedAttackerPlayerId) &&
           rsame(a.recordedAttackerCardId, b.recordedAttackerCardId) && rsame(a.combatFog, b.combatFog) &&
           rsame(a.sourceName, b.sourceName) && rsame(a.preventAmount, b.preventAmount) &&
           rsame(a.preventSourcePlayerId, b.preventSourcePlayerId) &&
           rsame(a.preventSourceCardId, b.preventSourceCardId) &&
           rsame(a.preventSourceZoneChanges, b.preventSourceZoneChanges) && rsame(a.preventOnce, b.preventOnce) &&
           rsame(a.preventGainLifePlayerId, b.preventGainLifePlayerId) &&
           rsame(a.preventFollowUpPlayerId, b.preventFollowUpPlayerId) &&
           rsame(a.preventFollowUpGainLife, b.preventFollowUpGainLife) &&
           rsame(a.preventFollowUpCounterType, b.preventFollowUpCounterType) && rsame(a.exileIfDies, b.exileIfDies) &&
           rsame(a.exileIfLeaves, b.exileIfLeaves) && rsame(a.regenShield, b.regenShield) &&
           rsame(a.setsPT, b.setsPT) && rsame(a.setsPower, b.setsPower) && rsame(a.setsToughness, b.setsToughness) &&
           rsame(a.setPower, b.setPower) && rsame(a.setToughness, b.setToughness) && rsame(a.livePower, b.livePower) &&
           rsame(a.liveToughness, b.liveToughness) && rsame(a.liveCda, b.liveCda) &&
           rsame(a.livePowerExpr, b.livePowerExpr) && rsame(a.liveToughnessExpr, b.liveToughnessExpr) &&
           rsame(a.addTypes, b.addTypes) && rsame(a.removeCardTypes, b.removeCardTypes) &&
           rsame(a.removeSubTypes, b.removeSubTypes) && rsame(a.removeCreatureTypes, b.removeCreatureTypes) &&
           rsame(a.removeTypes, b.removeTypes) && rsame(a.removeLandTypes, b.removeLandTypes) &&
           rsame(a.allCreatureTypes, b.allCreatureTypes) && rsame(a.chosenType, b.chosenType) &&
           rsame(a.changesColors, b.changesColors) && rsame(a.overwriteColors, b.overwriteColors) &&
           rsame(a.colors, b.colors) && rsame(a.duration, b.duration) && rsame(a.addTriggers, b.addTriggers) &&
           rsame(a.addAbilities, b.addAbilities) && rsame(a.addStatics, b.addStatics) &&
           rsame(a.grantProviderId, b.grantProviderId) && rsame(a.timestamp, b.timestamp);
}

/// ControlEffect: every field (13).
inline bool rsame(const ControlEffect &a, const ControlEffect &b)
{
    return rsame(a.effectId, b.effectId) && rsame(a.subject, b.subject) &&
           rsame(a.subjectZoneChanges, b.subjectZoneChanges) && rsame(a.timestamp, b.timestamp) &&
           rsame(a.controllerId, b.controllerId) && rsame(a.kind, b.kind) && rsame(a.duration, b.duration) &&
           rsame(a.staticSourceKey, b.staticSourceKey) && rsame(a.staticSourceZc, b.staticSourceZc) &&
           rsame(a.whileSource, b.whileSource) && rsame(a.sourceName, b.sourceName) &&
           rsame(a.untapOnApply, b.untapOnApply) && rsame(a.baselineControllerId, b.baselineControllerId);
}

/// EndStepDuty: every field (9).
inline bool rsame(const EndStepDuty &a, const EndStepDuty &b)
{
    return rsame(a.playerId, b.playerId) && rsame(a.cardId, b.cardId) && rsame(a.card, b.card) &&
           rsame(a.action, b.action) && rsame(a.madeInEndStep, b.madeInEndStep) && rsame(a.source, b.source) &&
           rsame(a.creatorId, b.creatorId) && rsame(a.zoneChanges, b.zoneChanges) && rsame(a.object, b.object);
}

/// PlayPermission: every field (23).
inline bool rsame(const serverrules::PlayPermission &a, const serverrules::PlayPermission &b)
{
    return rsame(a.playerId, b.playerId) && rsame(a.cardPlayerId, b.cardPlayerId) && rsame(a.zone, b.zone) &&
           rsame(a.cardId, b.cardId) && rsame(a.sourcePlayerId, b.sourcePlayerId) &&
           rsame(a.sourceCardId, b.sourceCardId) && rsame(a.sourceZone, b.sourceZone) &&
           rsame(a.duration, b.duration) && rsame(a.epoch, b.epoch) && rsame(a.started, b.started) &&
           rsame(a.limitGroup, b.limitGroup) && rsame(a.card, b.card) && rsame(a.withoutManaCost, b.withoutManaCost) &&
           rsame(a.ignoreColor, b.ignoreColor) && rsame(a.ignoreType, b.ignoreType) &&
           rsame(a.altManaCost, b.altManaCost) && rsame(a.lapseEpoch, b.lapseEpoch) &&
           rsame(a.exileAfter, b.exileAfter) && rsame(a.withFlash, b.withFlash) &&
           rsame(a.cardZoneChanges, b.cardZoneChanges) && rsame(a.source, b.source) &&
           rsame(a.sourceZoneChanges, b.sourceZoneChanges) && rsame(a.gate, b.gate);
}

/// CastKeyword: every field (7).
inline bool rsame(const serverrules::CastKeyword &a, const serverrules::CastKeyword &b)
{
    return rsame(a.id, b.id) && rsame(a.playerId, b.playerId) && rsame(a.zone, b.zone) && rsame(a.card, b.card) &&
           rsame(a.zoneChanges, b.zoneChanges) && rsame(a.epoch, b.epoch) && rsame(a.keyword, b.keyword);
}

/// SpendAllowance: every field (8).
inline bool rsame(const serverrules::SpendAllowance &a, const serverrules::SpendAllowance &b)
{
    return rsame(a.playerId, b.playerId) && rsame(a.zone, b.zone) && rsame(a.card, b.card) &&
           rsame(a.zoneChanges, b.zoneChanges) && rsame(a.anyType, b.anyType) && rsame(a.convert, b.convert) &&
           rsame(a.flash, b.flash) && rsame(a.altManaCost, b.altManaCost);
}

/// CombatAttack: every field (7).
inline bool rsame(const CombatAttack &a, const CombatAttack &b)
{
    return rsame(a.attackerPlayerId, b.attackerPlayerId) && rsame(a.attackerCardId, b.attackerCardId) &&
           rsame(a.defenderPlayerId, b.defenderPlayerId) && rsame(a.defenderCardId, b.defenderCardId) &&
           rsame(a.blockers, b.blockers) && rsame(a.blocked, b.blocked) &&
           rsame(a.enteredAttacking, b.enteredAttacking);
}

/// CombatIssue: every field (3).
inline bool rsame(const CombatIssue &a, const CombatIssue &b)
{
    return rsame(a.playerId, b.playerId) && rsame(a.cardId, b.cardId) && rsame(a.reason, b.reason);
}

/// SbaState: every field (7).
inline bool rsame(const SbaState &a, const SbaState &b)
{
    return rsame(a.notified, b.notified) && rsame(a.declined, b.declined) &&
           rsame(a.declinedCancels, b.declinedCancels) && rsame(a.ptUncertain, b.ptUncertain) &&
           rsame(a.damageSeen, b.damageSeen) && rsame(a.recordSeen, b.recordSeen) &&
           rsame(a.loyaltySeen, b.loyaltySeen);
}

/// TurnChange: every field (3).
inline bool rsame(const RulesAccess::RulesState::TurnChange &a, const RulesAccess::RulesState::TurnChange &b)
{
    return rsame(a.outgoingPlayer, b.outgoingPlayer) && rsame(a.outgoingTurn, b.outgoingTurn) &&
           rsame(a.skippedSeats, b.skippedSeats);
}

/// ExtraPhaseEntry: every field (9).
inline bool rsame(const RulesAccess::RulesState::ExtraPhaseEntry &a, const RulesAccess::RulesState::ExtraPhaseEntry &b)
{
    return rsame(a.id, b.id) && rsame(a.afterPhase, b.afterPhase) && rsame(a.startPhase, b.startPhase) &&
           rsame(a.exitPhase, b.exitPhase) && rsame(a.followedByPhase, b.followedByPhase) &&
           rsame(a.remaining, b.remaining) && rsame(a.active, b.active) &&
           rsame(a.capturedResumePhase, b.capturedResumePhase) && rsame(a.onStart, b.onStart);
}

/// PhaseSkipEntry: every field (6).
inline bool rsame(const RulesAccess::RulesState::PhaseSkipEntry &a, const RulesAccess::RulesState::PhaseSkipEntry &b)
{
    return rsame(a.id, b.id) && rsame(a.playerId, b.playerId) && rsame(a.phaseMask, b.phaseMask) &&
           rsame(a.span, b.span) && rsame(a.live, b.live) && rsame(a.used, b.used);
}

/// PendingExtraTurn: every field (2).
inline bool rsame(const RulesAccess::RulesState::PendingExtraTurn &a,
                  const RulesAccess::RulesState::PendingExtraTurn &b)
{
    return rsame(a.playerId, b.playerId) && rsame(a.skipUntap, b.skipUntap);
}

// ---- the five groups ------------------------------------------------------------------------------------------

template <class T> struct ValueTuple;
template <class... T> struct ValueTuple<std::tuple<T &...>>
{
    using type = std::tuple<std::remove_cvref_t<T>...>;
};

/// The RulesState fields of each group, as a tuple of references: the same list captures, restores and compares.
struct RuleFields
{
    using RS = RulesAccess::RulesState;
    static auto stack(auto &r)
    {
        return std::tie(r.stackOrder, r.stackDirty, r.hasLastRemovedStack, r.lastRemovedStack, r.lastRemovedStackIndex,
                        r.pendingCastChoices, r.manualTappedOnMove);
    }
    static auto prompts(auto &r)
    {
        return std::tie(r.pendingResolve, r.nextPromptId, r.combatState, r.combatAdvance, r.enterPrompts);
    }
    static auto turn(auto &r)
    {
        return std::tie(r.turnChange, r.pendingSkippedSeats, r.endStepHandled, r.offeredPhasesThisTurn, r.phaseStops,
                        r.stopsNotifiedThisTurn, r.heldHopPhase, r.heldHopEpoch, r.autoDrawTurn, r.beginChainHeld,
                        r.turnStartPending, r.untapHolds, r.extraTurnQueue, r.turnsToSkip, r.lastRegularTurnPlayer,
                        r.startingExtraTurn, r.startingExtraTurnSkipUntap, r.extraPhaseQueue, r.nextExtraPhaseId,
                        r.extraPhasesDirty, r.startingExtraPhase, r.phaseSkips, r.nextPhaseSkipId);
    }
    static auto effects(auto &r)
    {
        return std::tie(r.effectStatics, r.nextEffectId, r.nextTimestamp, r.eotBuffs, r.departedTriggerBuffs,
                        r.controlEffects, r.nextControlEffectId, r.playBook, r.endStepDuties, r.departedUnearths,
                        r.stateTriggerLatches, r.stateTriggerResolvesSeen, r.tokenBatch, r.castOffers, r.effectOffers,
                        r.sagaReadAhead, r.sagaLoreWatchOpen, r.sbaState, r.citysBlessingHolders, r.monarchId,
                        r.initiativeId, r.pendingDesignations);
    }
    static auto history(auto &r)
    {
        return std::tie(r.turnHistory, r.lastTurnHistory, r.historyAtCommandStart, r.turnHistoryEpoch,
                        r.spellsCastThisTurn);
    }
};

#define GAMESTATE_RULE_GROUPS(X) X(stack) X(prompts) X(turn) X(effects) X(history)

#define GAMESTATE_GROUP_TYPE(g)                                                                                        \
    using g##Group = ValueTuple<decltype(RuleFields::g(std::declval<RulesAccess::RulesState &>()))>::type;
GAMESTATE_RULE_GROUPS(GAMESTATE_GROUP_TYPE)
#undef GAMESTATE_GROUP_TYPE

struct RulesCapture
{
    std::optional<stackGroup> stack;
    std::optional<promptsGroup> prompts;
    std::optional<turnGroup> turn;
    std::optional<effectsGroup> effects;
    std::optional<historyGroup> history;
};

} // namespace gamestate

#endif
