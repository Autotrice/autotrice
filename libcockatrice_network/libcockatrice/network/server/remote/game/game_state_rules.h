#ifndef GAME_STATE_RULES_H
#define GAME_STATE_RULES_H

/// Capture, comparison and restore of the game-wide rules state (Server_Game::RulesState) for undo.
///
/// Internal to the snapshot code: include game_state_snapshot.h for the API. The fields of RulesState are listed in
/// seven groups below, so a delta keeps only the groups that changed. What nearly every command changes (marks, by
/// sagaLoreWatchOpen alone) is apart from the effects and the moments: undoing one that left those alone, such as an
/// arrow, must not put back what they were then. Left OUT on purpose:
///   resolveHistory, nextResolveRecordId, publishedResolveIds, resolvesRecorded,
///   publishedStackResolvers (what clients were last told, not what is so),
///   nextMomentId, lastCombatSerial, commandSerial, nextTimestamp, nextChoiceSequence (what a rewind leaves alone, such
///   as a kept mana record or a control effect an undo made again, has its number, so a number must not come twice),
///   leftStackBatches (read by the undo that puts a card back on the stack, so a rewind must not drop it),
///   gapRecorderPtr, gapFlushDeadline (diagnostics), sentEffectLines (what clients last got, resynced after undo),
///   resolveDepth, commandResolveDepth, resolveEntered, evaluatingLayer2, automatedControlChangeDepth, counterActor,
///   leavingPlayer (live only inside a command), turnHooks (callbacks registered once in the constructor).
/// Equality (rsame) is exact for every captured field except in three types nobody can compare field by field: a held
/// trigger event and a spell's facts leave out their captured CardFacts (see their rsame), and the enter-prompt queue
/// counts as equal only while it has no entries. Shared pointers (the turn histories, the combat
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
#include <algorithm>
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
    static serverrules::PlayPermissionBook reconcileBook(const serverrules::PlayPermissionBook &before,
                                                         const serverrules::PlayPermissionBook &after,
                                                         const serverrules::PlayPermissionBook &base,
                                                         const serverrules::PlayPermissionBook &now);
    static bool sameCombat(const CombatState &a, const CombatState &b);
    static bool sameEnterQueue(const EnterPromptQueue &a, const EnterPromptQueue &b);
    /// Puts @p state back into @p book, keeping the live delivery-dedupe map @p sent (what clients were last told).
    static void restoreBook(serverrules::PlayPermissionBook &book,
                            const serverrules::PlayPermissionBook &state,
                            const QHash<int, QByteArray> &sent);
    static QHash<int, QByteArray> sentOf(const serverrules::PlayPermissionBook &book);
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
bool rsame(const TriggerEvent &a, const TriggerEvent &b);
bool rsame(const SpellTargetRecord &a, const SpellTargetRecord &b);
bool rsame(const ZoneBatchCard &a, const ZoneBatchCard &b);
bool rsame(const TriggerEvent::DeclaredAttacker &a, const TriggerEvent::DeclaredAttacker &b);
bool rsame(const TriggerEvent::BlockerRecord &a, const TriggerEvent::BlockerRecord &b);
bool rsame(const rules::SpellFacts &a, const rules::SpellFacts &b);
bool rsame(const EffectStatic &a, const EffectStatic &b);
bool rsame(const EndOfTurnBuff &a, const EndOfTurnBuff &b);
bool rsame(const ControlEffect &a, const ControlEffect &b);
bool rsame(const EndStepDuty &a, const EndStepDuty &b);
bool rsame(const serverrules::CastKeyword &a, const serverrules::CastKeyword &b);
bool rsame(const serverrules::SpendAllowance &a, const serverrules::SpendAllowance &b);
bool rsame(const CombatAttack &a, const CombatAttack &b);
bool rsame(const CombatIssue &a, const CombatIssue &b);
bool rsame(const SbaState &a, const SbaState &b);
bool rsame(const RulesAccess::RulesState::TurnChange &a, const RulesAccess::RulesState::TurnChange &b);
bool rsame(const RulesAccess::RulesState::ExtraPhaseEntry &a, const RulesAccess::RulesState::ExtraPhaseEntry &b);
bool rsame(const RulesAccess::RulesState::PhaseSkipEntry &a, const RulesAccess::RulesState::PhaseSkipEntry &b);
bool rsame(const RulesAccess::RulesState::PendingExtraTurn &a, const RulesAccess::RulesState::PendingExtraTurn &b);
bool rsame(const RestartKeep &a, const RestartKeep &b);
bool rsame(const RestartRequest &a, const RestartRequest &b);
bool rsame(const rules::ManaLot &a, const rules::ManaLot &b);
bool rsame(const rules::ProvenanceLot &a, const rules::ProvenanceLot &b);
bool rsame(const ManaRecord &a, const ManaRecord &b);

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

// Each comparison below binds every field of its type, so a field added or removed fails to compile here until it is
// compared or its omission is explained. Types whose every field compares by value have a defaulted operator== instead
// (PromptOption, PromptSpec, PendingResolve, PlayPermission, PlayGate, SpentProvenance).
//
// SpellFacts, TriggerEvent and its nested records leave out the captured rules::CardFacts blobs (about 250 facts each:
// SpellFacts::card, TriggerEvent::facts and the other *Facts members, the facts inside the nested records). A CardFacts
// is written once, when the event or spell is recorded, and never changed afterwards; the records sit in queues and are
// replaced or removed whole, so a change shows in the fields compared here (a removed or replaced record differs by its
// kind, subject, zone-change counts and so on). A card's facts are identified by the compared (card, zoneChanges) pair
// that goes with every blob.

inline bool rsame(const rules::SpellFacts &a, const rules::SpellFacts &b)
{
    const auto fields = [](const rules::SpellFacts &x) {
        const auto &[card, colorsKnown, colors, xKnown, hasXInCost, singleKnown, takesOneTarget, paidKnown, manaSpent,
                     timesKicked, manaTypesKnown, coloredManaSpent, sourceKnown, throughSource, spentFrom, hostKnown,
                     hostId, hostZoneChanges] = x;
        return std::tie(card.name, card.cmc, card.controllerId, colorsKnown, colors, xKnown, hasXInCost, singleKnown,
                        takesOneTarget, paidKnown, manaSpent, timesKicked, manaTypesKnown, coloredManaSpent,
                        sourceKnown, throughSource, spentFrom, hostKnown, hostId, hostZoneChanges);
    };
    return rsame(fields(a), fields(b));
}

inline bool rsame(const SpellTargetRecord &a, const SpellTargetRecord &b)
{
    const auto fields = [](const SpellTargetRecord &x) {
        const auto &[facts, card, controllerId, isPlayer, playerId] = x;
        return std::tie(facts.name, card, controllerId, isPlayer, playerId);
    };
    return rsame(fields(a), fields(b));
}

inline bool rsame(const ZoneBatchCard &a, const ZoneBatchCard &b)
{
    const auto fields = [](const ZoneBatchCard &x) {
        [[maybe_unused]] const auto &[card, cardKey, name, activeFace, providerId, faceDown, nameless, leftBattlefield,
                                      abilitiesLost, abilitiesLossUnknown, facts, zoneChanges, controllerId, ownerId] =
            x;
        return std::tie(card, cardKey, name, activeFace, providerId, faceDown, nameless, leftBattlefield, abilitiesLost,
                        abilitiesLossUnknown, zoneChanges, controllerId, ownerId);
    };
    return rsame(fields(a), fields(b));
}

inline bool rsame(const TriggerEvent::DeclaredAttacker &a, const TriggerEvent::DeclaredAttacker &b)
{
    const auto fields = [](const TriggerEvent::DeclaredAttacker &x) {
        [[maybe_unused]] const auto &[card, controllerId, defenderPlayerId, defenderCardId, facts,
                                      defenderIsPlaneswalker, defenderIsBattle] = x;
        return std::tie(card, controllerId, defenderPlayerId, defenderCardId, defenderIsPlaneswalker, defenderIsBattle);
    };
    return rsame(fields(a), fields(b));
}

inline bool rsame(const TriggerEvent::BlockerRecord &a, const TriggerEvent::BlockerRecord &b)
{
    const auto fields = [](const TriggerEvent::BlockerRecord &x) {
        [[maybe_unused]] const auto &[card, facts, controllerId] = x;
        return std::tie(card, controllerId);
    };
    return rsame(fields(a), fields(b));
}

inline bool rsame(const TriggerEvent &a, const TriggerEvent &b)
{
    const auto fields = [](const TriggerEvent &x) {
        [[maybe_unused]] const auto &[departedGrants, kind, subject, subjectZoneChanges, newCardZoneChanges, name,
                                      activeFace, providerId, faceDown, abilitiesLost, abilitiesLossUnknown, token,
                                      destroyed, causerId, enterReplaced, enterHeld, factsFrozen, controllerId, ownerId,
                                      priorThisTurn, rollSides, voteVoters, voteChoices, rollHighest, rollNumber,
                                      eventAmount, scryBottom, firstCardInDrawStep, abilityToken, tappedCostPaid, facts,
                                      copyOrigin, spell, spellTargetEvent, spellPaidEvent, abilityPaidEvent, target,
                                      spellOnlyTarget, priorTargets, eventCmc, castHistory, counterType,
                                      activationKinds, phase, batch, originZone, destinationZone, spellResolved,
                                      sourceControllerId, playerSubject, sourceCard, turnPlayerId, defenderPlayerId,
                                      defenderCardId, defenderIsPlaneswalker, defenderIsBattle, attackAlone, declared,
                                      blockerCard, blockerControllerId, blockers, produced, tappedAsAttacker,
                                      tappedForTeamwork, blockerFacts, attachedTo, attachedToZoneChanges,
                                      attachedToControllerId, attachedToFacts, damageToPlayer, damagedPlayerId,
                                      damagedCard, damagedFacts, combatDamage, excessDamage, damageSourceZoneChanges,
                                      damagedZoneChanges, damagedMarkedAtEvent, counterPutter, subjectKey, damagedBy,
                                      damageBatch, tokenBatch, firstTokenBatch, expendBefore, firstCombat, upkeepPaid,
                                      originalControllerId, crewCard, crewControllerId, crewFacts, crewCount,
                                      firstTimeCrewed, firstTimeSaddled, exploredCard, exploredFacts, exploredKnown] =
            x;
        return std::tie(
            departedGrants, kind, subject, subjectZoneChanges, newCardZoneChanges, name, activeFace, providerId,
            faceDown, abilitiesLost, abilitiesLossUnknown, token, destroyed, causerId, enterReplaced, enterHeld,
            factsFrozen, controllerId, ownerId, priorThisTurn, rollSides, voteVoters, voteChoices, rollHighest,
            rollNumber, eventAmount, scryBottom, firstCardInDrawStep, abilityToken, tappedCostPaid, copyOrigin, spell,
            spellTargetEvent, spellPaidEvent, abilityPaidEvent, target, spellOnlyTarget, priorTargets, eventCmc,
            castHistory, counterType, activationKinds, phase, batch, originZone, destinationZone, spellResolved,
            sourceControllerId, playerSubject, sourceCard, turnPlayerId, defenderPlayerId, defenderCardId,
            defenderIsPlaneswalker, defenderIsBattle, attackAlone, declared, blockerCard, blockerControllerId, blockers,
            produced, tappedAsAttacker, tappedForTeamwork, attachedTo, attachedToZoneChanges, attachedToControllerId,
            damageToPlayer, damagedPlayerId, damagedCard, combatDamage, excessDamage, damageSourceZoneChanges,
            damagedZoneChanges, damagedMarkedAtEvent, counterPutter, subjectKey, damagedBy, damageBatch, tokenBatch,
            firstTokenBatch, expendBefore, firstCombat, upkeepPaid, originalControllerId, crewCard, crewControllerId,
            crewCount, firstTimeCrewed, firstTimeSaddled, exploredCard, exploredKnown);
    };
    return rsame(fields(a), fields(b));
}

inline bool rsame(const EffectStatic &a, const EffectStatic &b)
{
    const auto fields = [](const EffectStatic &x) {
        const auto &[controllerId, sourcePlayerId, sourceCardId, statics, replacements, id, triggers, abilities,
                     emblemCardId, emblemName, emblemText, duration, remembered, leftCopyOrigin, rememberedNames,
                     exileOnMoved, forgetOnMoved, forgetOnPhasedIn, phaseInTapped, exileOnMovedSource,
                     exileOnMovedSourceZones, watchedSourceZoneChanges, boon, boonRemaining, exileOnImprintedMoved,
                     forgetOnCast, castBound, boundSpell, forgetUntapped, forgetCounter, remembers, imprints, imprinted,
                     rememberedNumber, chosenNumber, chosenName, chosenColor, chosenPlayerId, remembersPlayer,
                     rememberedPlayers, delayed, extraTurnDelayed, delayedExecute, detachedSource, sourceName,
                     sourceProviderId, sourceActiveFace, sourceCopyOf, sourceTokenScript, faceScript, faceName,
                     spawnerEvent, spellCopy, armed, fired, oneOffTriggers, spentTriggers, sourceCard, sourceObject,
                     sourceRecorded, sourceSerial, hostZoneChanges, exileLink, returnSvar, returnValid, returnText,
                     returnName, returnProviderId, returnFace, returnPlayerId, exiledWith, fromCost, exiledByCard,
                     hauntLink, melded, sourceZoneChanges, lkiZoneChanges, lkiPower, lkiToughness, lkiCounters,
                     timestamp] = x;
        return std::tie(
            controllerId, sourcePlayerId, sourceCardId, statics, replacements, id, triggers, abilities, emblemCardId,
            emblemName, emblemText, duration, remembered, leftCopyOrigin, rememberedNames, exileOnMoved, forgetOnMoved,
            forgetOnPhasedIn, phaseInTapped, exileOnMovedSource, exileOnMovedSourceZones, watchedSourceZoneChanges,
            boon, boonRemaining, exileOnImprintedMoved, forgetOnCast, castBound, boundSpell, forgetUntapped,
            forgetCounter, remembers, imprints, imprinted, rememberedNumber, chosenNumber, chosenName, chosenColor,
            chosenPlayerId, remembersPlayer, rememberedPlayers, delayed, extraTurnDelayed, delayedExecute,
            detachedSource, sourceName, sourceProviderId, sourceActiveFace, sourceCopyOf, sourceTokenScript, faceScript,
            faceName, spawnerEvent, spellCopy, armed, fired, oneOffTriggers, spentTriggers, sourceCard, sourceObject,
            sourceRecorded, sourceSerial, hostZoneChanges, exileLink, returnSvar, returnValid, returnText, returnName,
            returnProviderId, returnFace, returnPlayerId, exiledWith, fromCost, exiledByCard, hauntLink, melded,
            sourceZoneChanges, lkiZoneChanges, lkiPower, lkiToughness, lkiCounters, timestamp);
    };
    return rsame(fields(a), fields(b));
}

/// Every field, the timestamp included. EndOfTurnBuff::operator== is looser on purpose (undo removes a buff by value,
/// see there), so it is not used here.
inline bool rsame(const EndOfTurnBuff &a, const EndOfTurnBuff &b)
{
    const auto fields = [](const EndOfTurnBuff &x) {
        const auto &[targetPlayerId, targetCardId, targetCard, targetZoneChanges, targetSerial, whileFaceDown,
                     keptOnZoneChanges, keptFromStack, recordedPlayerId, recordedCardId, addPower, addToughness,
                     addKeywords, controllerTurnKeywords, removeKeywords, cantHaveKeywords, removeAllAbilities,
                     removedAbilityIndex, revertCost, enchantKeywords, removeEnchantKeywords, goadedBy, detainedBy,
                     mustAttackPlayerId, mustBlockAttackerPlayerId, mustBlockAttackerCardId, mustBlockAttackerCard,
                     mustBlockAttackerZoneChanges, mustBlockAttackerSerial, recordedAttackerPlayerId,
                     recordedAttackerCardId, canBlockAny, canBlockExtra, combatFog, sourceName, preventAmount,
                     preventSourcePlayerId, preventSourceCardId, preventSourceZoneChanges, preventOnce,
                     preventCombatOnly, preventAnyVictim, preventSpent, preventGainLifePlayerId, preventReflect,
                     preventFollowUpPlayerId, preventFollowUpGainLife, preventFollowUpCounterType, exileIfDies,
                     exileIfLeaves, untapHeldCounter, cantLoseShield, regenShield, regenFollowUpSvar, regenFollowUpFace,
                     regenFollowUpCasterId, regenFollowUpSource, setsPT, setsPower, setsToughness, setPower,
                     setToughness, livePower, liveToughness, liveCda, liveAddPowerExpr, liveAddToughnessExpr,
                     livePowerExpr, liveToughnessExpr, addTypes, removeCardTypes, removeSubTypes, removeCreatureTypes,
                     removeTypes, removeLandTypes, allCreatureTypes, chosenType, changesColors, overwriteColors, colors,
                     newName, duration, addTriggers, addAbilities, addStatics, addDamageLines, grantProviderId,
                     timestamp] = x;
        return std::tie(
            targetPlayerId, targetCardId, targetCard, targetZoneChanges, targetSerial, whileFaceDown, keptOnZoneChanges,
            keptFromStack, recordedPlayerId, recordedCardId, addPower, addToughness, addKeywords,
            controllerTurnKeywords, removeKeywords, cantHaveKeywords, removeAllAbilities, removedAbilityIndex,
            revertCost, enchantKeywords, removeEnchantKeywords, goadedBy, detainedBy, mustAttackPlayerId,
            mustBlockAttackerPlayerId, mustBlockAttackerCardId, mustBlockAttackerCard, mustBlockAttackerZoneChanges,
            mustBlockAttackerSerial, recordedAttackerPlayerId, recordedAttackerCardId, canBlockAny, canBlockExtra,
            combatFog, sourceName, preventAmount, preventSourcePlayerId, preventSourceCardId, preventSourceZoneChanges,
            preventOnce, preventCombatOnly, preventAnyVictim, preventSpent, preventGainLifePlayerId, preventReflect,
            preventFollowUpPlayerId, preventFollowUpGainLife, preventFollowUpCounterType, exileIfDies, exileIfLeaves,
            untapHeldCounter, cantLoseShield, regenShield, regenFollowUpSvar, regenFollowUpFace, regenFollowUpCasterId,
            regenFollowUpSource, setsPT, setsPower, setsToughness, setPower, setToughness, livePower, liveToughness,
            liveCda, liveAddPowerExpr, liveAddToughnessExpr, livePowerExpr, liveToughnessExpr, addTypes,
            removeCardTypes, removeSubTypes, removeCreatureTypes, removeTypes, removeLandTypes, allCreatureTypes,
            chosenType, changesColors, overwriteColors, colors, newName, duration, addTriggers, addAbilities,
            addStatics, addDamageLines, grantProviderId, timestamp);
    };
    return rsame(fields(a), fields(b));
}

inline bool rsame(const ControlEffect &a, const ControlEffect &b)
{
    const auto fields = [](const ControlEffect &x) {
        const auto &[effectId, subject, subjectZoneChanges, subjectSerial, timestamp, controllerId, kind, duration,
                     staticSourceKey, staticSourceZc, whileSource, sourceName, untapOnApply, baselineControllerId,
                     leftControlAsIs] = x;
        return std::tie(effectId, subject, subjectZoneChanges, subjectSerial, timestamp, controllerId, kind, duration,
                        staticSourceKey, staticSourceZc, whileSource, sourceName, untapOnApply, baselineControllerId,
                        leftControlAsIs);
    };
    return rsame(fields(a), fields(b));
}

inline bool rsame(const EndStepDuty &a, const EndStepDuty &b)
{
    const auto fields = [](const EndStepDuty &x) {
        const auto &[playerId, cardId, action, madeInEndStep, condition, conditionSourcePlayerId, conditionSourceCardId,
                     conditionSourceZoneChanges, source, creatorId, zoneChanges, object, cardSerial] = x;
        return std::tie(playerId, cardId, action, madeInEndStep, condition, conditionSourcePlayerId,
                        conditionSourceCardId, conditionSourceZoneChanges, source, creatorId, zoneChanges, object,
                        cardSerial);
    };
    return rsame(fields(a), fields(b));
}

inline bool rsame(const serverrules::CastKeyword &a, const serverrules::CastKeyword &b)
{
    const auto fields = [](const serverrules::CastKeyword &x) {
        const auto &[id, playerId, zone, card, zoneChanges, epoch, keyword] = x;
        return std::tie(id, playerId, zone, card, zoneChanges, epoch, keyword);
    };
    return rsame(fields(a), fields(b));
}

inline bool rsame(const serverrules::SpendAllowance &a, const serverrules::SpendAllowance &b)
{
    const auto fields = [](const serverrules::SpendAllowance &x) {
        const auto &[playerId, zone, card, zoneChanges, anyType, convert, flash, altManaCost, castMode] = x;
        return std::tie(playerId, zone, card, zoneChanges, anyType, convert, flash, altManaCost, castMode);
    };
    return rsame(fields(a), fields(b));
}

inline bool rsame(const CombatAttack &a, const CombatAttack &b)
{
    const auto fields = [](const CombatAttack &x) {
        const auto &[attackerPlayerId, attackerCardId, defenderPlayerId, defenderCardId, blockers, blocked,
                     enteredAttacking, bandId, declineBanding, declaredBlockers] = x;
        return std::tie(attackerPlayerId, attackerCardId, defenderPlayerId, defenderCardId, blockers, blocked,
                        enteredAttacking, bandId, declineBanding, declaredBlockers);
    };
    return rsame(fields(a), fields(b));
}

inline bool rsame(const CombatIssue &a, const CombatIssue &b)
{
    const auto fields = [](const CombatIssue &x) {
        const auto &[playerId, cardId, reason] = x;
        return std::tie(playerId, cardId, reason);
    };
    return rsame(fields(a), fields(b));
}

inline bool rsame(const SbaState &a, const SbaState &b)
{
    const auto fields = [](const SbaState &x) {
        const auto &[notified, declined, declinedCancels, ptUncertain, damageSeen, recordSeen, loyaltySeen] = x;
        return std::tie(notified, declined, declinedCancels, ptUncertain, damageSeen, recordSeen, loyaltySeen);
    };
    return rsame(fields(a), fields(b));
}

inline bool rsame(const RulesAccess::RulesState::TurnChange &a, const RulesAccess::RulesState::TurnChange &b)
{
    const auto fields = [](const RulesAccess::RulesState::TurnChange &x) {
        const auto &[outgoingPlayer, outgoingTurn, skippedSeats] = x;
        return std::tie(outgoingPlayer, outgoingTurn, skippedSeats);
    };
    return rsame(fields(a), fields(b));
}

inline bool rsame(const RulesAccess::RulesState::ExtraPhaseEntry &a, const RulesAccess::RulesState::ExtraPhaseEntry &b)
{
    const auto fields = [](const RulesAccess::RulesState::ExtraPhaseEntry &x) {
        const auto &[id, afterPhase, startPhase, exitPhase, followedByPhase, remaining, active, capturedResumePhase,
                     onStart] = x;
        return std::tie(id, afterPhase, startPhase, exitPhase, followedByPhase, remaining, active, capturedResumePhase,
                        onStart);
    };
    return rsame(fields(a), fields(b));
}

inline bool rsame(const RulesAccess::RulesState::PhaseSkipEntry &a, const RulesAccess::RulesState::PhaseSkipEntry &b)
{
    const auto fields = [](const RulesAccess::RulesState::PhaseSkipEntry &x) {
        const auto &[id, playerId, phaseMask, span, live, used] = x;
        return std::tie(id, playerId, phaseMask, span, live, used);
    };
    return rsame(fields(a), fields(b));
}

inline bool rsame(const RulesAccess::RulesState::PendingExtraTurn &a,
                  const RulesAccess::RulesState::PendingExtraTurn &b)
{
    const auto fields = [](const RulesAccess::RulesState::PendingExtraTurn &x) {
        const auto &[playerId, skipUntap, delayedTrigger] = x;
        return std::tie(playerId, skipUntap, delayedTrigger);
    };
    return rsame(fields(a), fields(b));
}

inline bool rsame(const RestartKeep &a, const RestartKeep &b)
{
    const auto fields = [](const RestartKeep &x) {
        const auto &[ownerId, card] = x;
        return std::tie(ownerId, card);
    };
    return rsame(fields(a), fields(b));
}

inline bool rsame(const RestartRequest &a, const RestartRequest &b)
{
    const auto fields = [](const RestartRequest &x) {
        const auto &[activatorId, keep] = x;
        return std::tie(activatorId, keep);
    };
    return rsame(fields(a), fields(b));
}

/// A lot of restricted mana or of mana provenance: its count and its kind (every other field, see sameKind).
inline bool rsame(const rules::ManaLot &a, const rules::ManaLot &b)
{
    return a.count == b.count && a.sameKind(b);
}

inline bool rsame(const rules::ProvenanceLot &a, const rules::ProvenanceLot &b)
{
    return a.count == b.count && a.sameKind(b);
}

/// Every field but the undo steps of a left-the-battlefield cost (altLeft, leftStep), which have no comparison and are
/// written once, with the record, and riderAsked. A record is edited in place after it is pushed (clearTappedNote), so
/// ManaState compares the history by its records, not by its length.
/// riderAsked is left out on purpose: it says whether the waiting rider's question is open (set when it asks, cleared
/// when it finishes, kept by a cancel), so it follows the rider token, not undo. Comparing it put the flag back to
/// true when the rider's finished resolve was undone, and the mana could then not be undone (t8_148).
inline bool rsame(const ManaRecord &a, const ManaRecord &b)
{
    const auto fields = [](const ManaRecord &x) {
        [[maybe_unused]] const auto &[kind, cardId, cardZoneChanges, cardName, payers, lotsAdded, lotsSpent, provAdded,
                                      provSpent, keywordBuffs, exhaustKey, exhaustZoneChanges, exertSet,
                                      exertZoneChanges, returnMarkSet, returnMarkZoneChanges, limitIndex, limitEpoch,
                                      limitZoneChanges, tappedIds, tappedNames, ownTapId, ownTapName, untappedPicks,
                                      lifePaid, selfDamage, altExiled, collectEvidence, altLeft, altLifeGains,
                                      unattachedForCost, exiledWithIds, optionalCostRecorded, giftRecorded,
                                      castRecorded, recorded, castBefore, faceRecorded, faceBefore, exileRecorded,
                                      castOptionRecorded, castOptionBefore, castExilesBefore, castLeaveReasonBefore,
                                      turnedUpRecorded, faceDownByBefore, unlockedRecorded, unlockedDoor, doorsBefore,
                                      doorFaceBefore, ignoredControllerId, turnUpCounters, manaSpentRecorded,
                                      altCostRecorded, cleaveLine, foretoldRecorded, plotRecorded, plotFromLibrary,
                                      companionRecorded, kickRecorded, tappedNoted, tappedNoteResolveId, paidRecorded,
                                      saddlersBefore, crewRecorded, ninjaRecorded, ninjaCardId, ninjaDefenderPlayer,
                                      ninjaDefenderCard, ninjaEnteredAttacking, xRecorded, loyaltyRecorded,
                                      loyaltySourceId, loyaltySourceName, loyaltyDelta, loyaltyBefore, loyaltyPrevEpoch,
                                      counterAllRecorded, counterAllSourceId, counterAllType, counterAllRemoved,
                                      rollRecorded, selfCostSourceId, selfUntapped, selfCounterType, selfCounterRemoved,
                                      selfCounterBefore, xCounter, xRemoved, xBefore, riderSvar, riderRecord,
                                      bonusRiders, riderFace, riderAsks, riderTokenId, riderAsked, notTapped,
                                      untappedSource, sacrificed, leftTo, sacrificedCardId, sacrificedCardIds, xPaid,
                                      paidSacrificed, paidDiscarded, paidExiled, paidReturned, paidTapped, leftStep,
                                      turnHistoryBefore, turnHistoryEpoch, offeredTokens, unearthTurnEpoch,
                                      unearthZoneChanges, unearthHaste, serial] = x;
        return std::tie(
            kind, cardId, cardZoneChanges, cardName, payers, lotsAdded, lotsSpent, provAdded, provSpent, keywordBuffs,
            exhaustKey, exhaustZoneChanges, exertSet, exertZoneChanges, returnMarkSet, returnMarkZoneChanges,
            limitIndex, limitEpoch, limitZoneChanges, tappedIds, tappedNames, ownTapId, ownTapName, untappedPicks,
            lifePaid, selfDamage, altExiled, collectEvidence, altLifeGains, unattachedForCost, exiledWithIds,
            optionalCostRecorded, giftRecorded, castRecorded, recorded, castBefore, faceRecorded, faceBefore,
            exileRecorded, castOptionRecorded, castOptionBefore, castExilesBefore, castLeaveReasonBefore,
            turnedUpRecorded, faceDownByBefore, unlockedRecorded, unlockedDoor, doorsBefore, doorFaceBefore,
            ignoredControllerId, turnUpCounters, manaSpentRecorded, altCostRecorded, cleaveLine, foretoldRecorded,
            plotRecorded, plotFromLibrary, companionRecorded, kickRecorded, tappedNoted, tappedNoteResolveId,
            paidRecorded, saddlersBefore, crewRecorded, ninjaRecorded, ninjaCardId, ninjaDefenderPlayer,
            ninjaDefenderCard, ninjaEnteredAttacking, xRecorded, loyaltyRecorded, loyaltySourceId, loyaltySourceName,
            loyaltyDelta, loyaltyBefore, loyaltyPrevEpoch, counterAllRecorded, counterAllSourceId, counterAllType,
            counterAllRemoved, rollRecorded, selfCostSourceId, selfUntapped, selfCounterType, selfCounterRemoved,
            selfCounterBefore, xCounter, xRemoved, xBefore, riderSvar, riderRecord, bonusRiders, riderFace, riderAsks,
            riderTokenId, notTapped, untappedSource, sacrificed, leftTo, sacrificedCardId, sacrificedCardIds, xPaid,
            paidSacrificed, paidDiscarded, paidExiled, paidReturned, paidTapped, turnHistoryBefore, turnHistoryEpoch,
            offeredTokens, unearthTurnEpoch, unearthZoneChanges, unearthHaste, serial);
    };
    return rsame(fields(a), fields(b));
}

// ---- the seven groups -----------------------------------------------------------------------------------------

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
        return std::tie(r.pendingResolve, r.nextPromptId, r.spliceOffers, r.combatState, r.combatSerial,
                        r.combatAdvance, r.enterPrompts, r.pendingRestart);
    }
    static auto turn(auto &r)
    {
        return std::tie(r.turnChange, r.pendingSkippedSeats, r.endStepHandled, r.handSizeHold, r.handSizeHoldLimit,
                        r.cleanupTriggerHold, r.offeredPhasesThisTurn, r.upkeepMarks, r.phaseStops,
                        r.stopsNotifiedThisTurn, r.heldHopPhase, r.heldHopEpoch, r.autoDrawTurn, r.beginChainHeld,
                        r.turnStartPending, r.untapHolds, r.optionalUntapAsk, r.openingHandOffered, r.keptPlayers,
                        r.keptHandCardIds, r.openingHandAsk, r.extraTurnQueue, r.turnsToSkip, r.lastRegularTurnPlayer,
                        r.startingExtraTurn, r.currentTurnIsExtra, r.startingExtraTurnSkipUntap,
                        r.startingExtraTurnDelayed, r.extraPhaseQueue, r.nextExtraPhaseId, r.extraPhasesDirty,
                        r.mainTwoEndedThisTurn, r.startingExtraPhase, r.phaseSkips, r.nextPhaseSkipId,
                        r.pendingTurnControls, r.nextTurnControlSerial, r.turnControlledId, r.turnControllerId,
                        r.turnControlCombatOnly);
    }
    static auto effects(auto &r)
    {
        return std::tie(r.effectStatics, r.nextEffectId, r.abilityEmblems, r.eotBuffs, r.departedTriggerBuffs,
                        r.controlEffects, r.nextControlEffectId, r.endStepDuties, r.departedUnearths, r.ignoredEffects,
                        r.textBoxSwaps);
    }
    static auto moments(auto &r)
    {
        return std::tie(r.passedMoments, r.effectsNextMoment, r.controlNextMoment);
    }
    static auto marks(auto &r)
    {
        return std::tie(r.playBook, r.stateTriggerLatches, r.stateTriggerResolvesSeen, r.tokenBatch, r.castOffers,
                        r.effectOffers, r.sagaReadAhead, r.sagaLoreWatchOpen, r.sbaState, r.citysBlessingHolders,
                        r.notedPlayers, r.monarchId, r.initiativeId, r.pendingDesignations);
    }
    static auto history(auto &r)
    {
        return std::tie(r.turnHistory, r.lastTurnHistory, r.historyAtCommandStart, r.turnHistoryEpoch,
                        r.spellsCastThisTurn, r.spellsCastThisGame);
    }
};

#define GAMESTATE_RULE_GROUPS(X) X(stack) X(prompts) X(turn) X(effects) X(moments) X(marks) X(history)

#define GAMESTATE_GROUP_TYPE(g)                                                                                        \
    using g##Group = ValueTuple<decltype(RuleFields::g(std::declval<RulesAccess::RulesState &>()))>::type;
GAMESTATE_RULE_GROUPS(GAMESTATE_GROUP_TYPE)
#undef GAMESTATE_GROUP_TYPE

static_assert(std::tuple_size_v<stackGroup> == 7 && std::tuple_size_v<promptsGroup> == 8 &&
                  std::tuple_size_v<turnGroup> == 40 && std::tuple_size_v<effectsGroup> == 11 &&
                  std::tuple_size_v<momentsGroup> == 3 && std::tuple_size_v<marksGroup> == 14 &&
                  std::tuple_size_v<historyGroup> == 6,
              "RulesState or one of its RuleFields groups gained or lost a field: update the group and this count");

struct RulesCapture
{
    std::optional<stackGroup> stack;
    std::optional<promptsGroup> prompts;
    std::optional<turnGroup> turn;
    std::optional<effectsGroup> effects;
    std::optional<momentsGroup> moments;
    std::optional<marksGroup> marks;
    std::optional<historyGroup> history;

    /// Only in a delta over which the turn or the phase moved: what goes back too when a turn or phase change made
    /// since has no entry of its own (a creature died in it, and that record is the entry).
    struct TurnBack
    {
        effectsGroup effects;
        momentsGroup moments;
        int lastMoment = -1; ///< id of the last one at the end of the delta: a later one means such a change was made
    };
    std::optional<TurnBack> turnBack;
    /// Set only in a delta: the stack order after the entry, so restore keeps newer stack objects and puts back only
    /// the entry's own. Unset in a captured snapshot (whole restore).
    std::optional<QList<StackRef>> stackOrderAfter;
};

} // namespace gamestate

#include "game_state_fields_guard.h"
#include "server_stack_service.h"

#endif
