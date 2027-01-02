#ifndef GAME_STATE_FIELDS_GUARD_H
#define GAME_STATE_FIELDS_GUARD_H

/// Compile-time guard for the hand-written capture/comparison field lists (game_state_snapshot.h / game_state_same.h /
/// game_state_rules.h). A structured binding must name exactly the aggregate's data members: adding or removing a field
/// makes the concept false and the static_assert below names the comparison list that has to be updated.
///
/// This header is meant to be included by game_state_rules.h, after every guarded type is complete.

namespace gamestate
{

template <class T>
concept HasAllCardRulesStateFields = requires(const T &s) {
    [](const T &x) {
        const auto &[activeFace, summoningSick, controlStamp, hasteReported, exiledByReported, eotBuffsReported,
                     grantedKeywordsReported, attackGoadedBy, attackGoadedByIds, attackMustAttack,
                     attackGoadedByReported, attackMustAttackReported, manaReported, manaReportedValid, damage, copyOf,
                     departedCopyOf, departedZoneChanges, departedAttachedTo, departedAttachedToZoneChanges,
                     departedAttachedToHostZoneChanges, copyMods, tempCopy, tempCopyDuration, tempBeforeCopyOf,
                     tempBeforeNote, tempBeforeMods, etbReplacementApplied, etbCountersApplied, enteredWith, monstrous,
                     ringBearer, gainedTriggers, chosenType, chosenColor, notedMana, chosenPlayerId, chosenName,
                     chosenNameSecret, chosenNames, chosenNumber, chosenNumberSecret, chosenParity,
                     chosenParitySequence, pendingEnterDraw, chosenMode, pairedWith, charmPicks, chosenCards,
                     imprintedCards, rememberedCards, rememberedPlayers, rememberedKnown, rememberedMissed,
                     departedMemory, departedStats, notedCards, castFromZone, castTaxOwed, castInOwnMainPhase,
                     castOption, castOptionExilesOnLeave, castOptionLeaveReason, madness, foretoldEpoch,
                     foretoldGrantedCost, plottedEpoch, faceDownBy, suspendCastBy, exiledByPlayerId, surveilledEpoch,
                     exileInsteadOfGrave, spellResolved, enteredCastFrom, enteredAnnouncedCounts, castModes,
                     castModesChosen, extraCostChoice, announcedNumber, announcedCounts, splicedCardIds,
                     splicedCardNames, spliceChosen, unearthed, xPaid, costCountersRemoved, costRollResult,
                     costRollName, manaSpent, convoked, convokedObjects, spendMatchesPrintedCost, spentFrom,
                     altCostPaid, altCostKind, cleaveCast, timesKicked, timesReplicated, timesCostRepeated,
                     optionalCostPaid, bargained, teamwork, giftPromisedTo, rolledResults, storedDice,
                     randomChoiceOffers, vanishedTargets, vanishedFacts, buybackPaid, castAs_, mayFlashSacrificed,
                     paidSacrificed, paidDiscarded, combatBlockSnapshot, paidExiled, paidRevealed, devoured,
                     paidReturned, paidTapped, paidTappedObjects, paidSacrificedObjects, paidDiscardedObjects,
                     paidExiledObjects, loyaltyPaidEpoch, loyaltyPaidCount, activationEpoch, activationCounts,
                     gameActivationCounts, activationCountedEpoch, activationCounted, activationCountedEffectKey,
                     resolving, phasedOut, phasedOutIndirectly, phasedOutHeld, doesntUntapOnce, exerted, returnAtUntap,
                     renowned, enterHaste, tributePaid, tributeDeclined, saddledEpoch, saddlerEpoch, saddledMountIds,
                     crewedEpoch, pendingCrewCount, suspected, prepared, solved, plotted, harnessed, unlockedDoors,
                     zoneChanges, timestamp, stackStamp, defaultControllerId, exhausted, exhaustKey,
                     exhaustSourceZoneChanges, offeredSourceZoneChanges, offeredSourceOnBattlefield,
                     offeredSourceSerial, offeredChosenNumber, offeredSourceFacts, mayLookFaceDownPlayers] = x;
    }(s);
};

static_assert(HasAllCardRulesStateFields<CardRulesState>,
              "CardRulesState gained or lost a field: update same(CardRulesState) in game_state_same.h and the field "
              "list in game_state_fields_guard.h");

template <class T>
concept HasAllTriggerEventRecordFields = requires(const T &s) {
    [](const T &x) {
        const auto &[departedCard, player, abilityController, cmc, owner, amount, addedCounterType, scryBottom,
                     rollHighest, rememberedAmount, returnedFromExile, opponentsAttacked, attackers, matchedAttackers,
                     card, spell, sourceSa, activator, cardController, defendingPlayer, defendingCardId,
                     defendingIsPlaneswalker, attackerController, damagedPlayer, damagedCard, damagedCardZoneChanges,
                     cardLki, cardIsSource, cardLkiController, cardCopyOrigin, cardZoneChanges, newCard,
                     newCardZoneChanges, attacker, attackerZoneChanges, blocker, blockerZoneChanges, blockerController,
                     damageSource, damageSourceZoneChanges, damageSourceController, causeController, batch,
                     batchZoneChanges, eventAttackers, eventAttackerZoneChanges, eventBlockers, eventBlockerZoneChanges,
                     eventSources, eventSourceZoneChanges, eventTargets, eventTargetZoneChanges, eventTargetPlayers,
                     votedSame, votedDiff, produced, producedKnown] = x;
    }(s);
};

static_assert(HasAllTriggerEventRecordFields<TriggerEventRecord>,
              "TriggerEventRecord gained or lost a field: update same(TriggerEventRecord) in game_state_same.h and the "
              "field list in game_state_fields_guard.h");

template <class T>
concept HasAllEffectStaticFields = requires(const T &s) {
    [](const T &x) {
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
    }(s);
};

static_assert(HasAllEffectStaticFields<EffectStatic>,
              "EffectStatic gained or lost a field: update rsame(EffectStatic) in game_state_rules.h and the field "
              "list in game_state_fields_guard.h");

template <class T>
concept HasAllAbilityTokenMarkFields = requires(const T &s) {
    [](const T &x) {
        const auto &[source, abilityIndex, triggerIndex, originalHost, sourceZoneChanges, sourceSerial] = x;
    }(s);
};

static_assert(HasAllAbilityTokenMarkFields<AbilityTokenMark>,
              "AbilityTokenMark gained or lost a field: update same(AbilityTokenMark) in game_state_snapshot.cpp and "
              "the field list in game_state_fields_guard.h");

template <class T>
concept HasAllBoardReadFactsFields =
    requires(const T &s) { [](const T &x) { const auto &[powerExtremes, boardSummary] = x; }(s); };

static_assert(HasAllBoardReadFactsFields<rules::BoardReadFacts>,
              "BoardReadFacts gained or lost a field: update the field list in game_state_fields_guard.h");

template <class T>
concept HasAllCardFactsBoardContextFields = requires(const T &s) {
    [](const T &x) {
        const auto &[controllerPermanentCounts, yourGraveyardNames, graveyardNames, battlefieldNames, nonTokenNames,
                     otherYourBattlefieldNames, roomYouCtrlNames, topOfLibraryColorRef, sourceNameRef, sourceTypeRef,
                     sourceColorRef] = x;
    }(s);
};

static_assert(HasAllCardFactsBoardContextFields<rules::CardFactsBoardContext>,
              "CardFactsBoardContext gained or lost a field: update rules::CardFactsBoardContext::operator== in "
              "valid_selector.h and the field list in game_state_fields_guard.h");

template <class T>
concept HasAllCardFactsFields = requires(const T &s) {
    [](const T &x) {
        const auto &[activePlayerId, baseLoyalty, basePower, baseToughness, chosenEvenOdd, cmc, colors, combat,
                     controllerId, counters, enteredUnderId, graveyardDepth, holderId, identity, keywords, manaCost,
                     name, ownerId, power, producedMana, sourceControllerId, toughness, triggeredAttackerObject,
                     triggeredCardObject, triggeredNewCardObject, triggeredTargetObject, types, unlockedDoors, xValue,
                     zoneName, boardRead, boardContext, cold, typesKnown, tapped, youControl, ownerKnown, youOwn,
                     controllerIsCorruptedKnown, controllerIsCorrupted, controllerDamagersKnown,
                     controllerDamagedBySourceKnown, controllerDamagedBySource, controllerPermanentCountsKnown,
                     notedPlayersKnown, sourceKnown, isSource, offBattlefield, landPlayCause, onStackZone,
                     abilityOnStack, activatedAbilityOnStack, targetPlayerKnown, controlledByTarget,
                     targetedControllerKnown, controlledByTargetedController, chosenPlayerKnown,
                     controlledByChosenPlayer, parentTargetKnown, controlledByParentTarget, targetedCardKnown,
                     isTargetedCard, targetedOrControllerKnown, controlledByTargetedOrController, ownedByTargetKnown,
                     ownedByTarget, triggeredTargetKnown, controlledByTriggeredTarget, triggeredDefenderKnown,
                     controlledByTriggeredDefender, triggeredPlayerKnown, controlledByTriggeredPlayer,
                     spawnerTargetKnown, controlledBySpawnerTarget, spawnerDefenderKnown, controlledBySpawnerDefender,
                     spawnerPlayerKnown, controlledBySpawnerPlayer, rememberedPlayerKnown, controlledByRememberedPlayer,
                     rememberedControllerKnown, controlledByRememberedController, triggeredAttackerKnown,
                     controlledByTriggeredAttacker, modifiedKnown, modified, sourceAttachedTo, attachedToSource,
                     changeling, typesMutable, powerKnown, basePowerKnown, baseLoyaltyKnown, cmcKnown, keywordsKnown,
                     keywordsIncomplete, attacking, defenderKnown, defenderCtrl, blockingKnown, blocking,
                     unblockedKnown, unblocked, blockedKnown, blocked, blockingSourceKnown, blockingSource,
                     blockedBySourceKnown, blockedBySource, blockingTriggeredAttackerKnown, blockingTriggeredAttacker,
                     blockedThisTurnKnown, turnedFaceUpKnown, turnedFaceUp, blockedThisTurn, blockedSinceUpkeepKnown,
                     blockedOrBeenBlockedSinceUpkeep, blockingRememberedKnown, blockingRemembered,
                     blockedRememberedKnown, blockedRemembered, blockedByRememberedKnown, blockedByRemembered,
                     topOfZoneKnown, isTopOfZone, topCreatureKnown, isTopCreatureOfZone, equippedByTargetedKnown,
                     equippedByTargeted, bottomOfZoneKnown, isBottomOfZone, aboveSourceKnown, aboveSource,
                     directlyAboveSource, attackingYouKnown, attackingYou, attackingYourPermanent, attackingYouIsDirect,
                     attackingYouLkiKnown, attackingYouLki, tokenKnown, isToken, copiedSpellKnown, copiedSpell,
                     isEmblem, kickedKnown, kicked, extraCostRepeatedKnown, extraCostRepeated, teamworkKnown, teamwork,
                     bargainedKnown, bargained, escapedKnown, escaped, surgedKnown, surged, solvedKnown, solved,
                     exertedKnown, exerted, evokedKnown, evoked, blitzedKnown, blitzed, dashedKnown, dashed,
                     impendedKnown, impended, warpedKnown, warped, webSlingedKnown, webSlinged, castFromKnown,
                     altCostKindKnown, madnessKnown, madness, promisedGiftKnown, promisedGift, unearthedKnown,
                     unearthed, castThisTurnKnown, castThisTurn, castNumberThisTurnKnown, activatedKnown,
                     activatedThisTurn, spentFromKnown, commanderKnown, isCommander, ringbearerKnown, isRingbearer,
                     sourceChosenKnown, sourceChosenModeKnown, paired, pairedWithSource, chosenCardKnown, isChosenCard,
                     colorsKnown, rememberedKnown, isRemembered, imprintedKnown, isImprinted, exiledWithSourceKnown,
                     exiledWithSource, hauntedBySourceKnown, hauntedBySource, exiledByYouKnown, exiledByYou,
                     surveilledKnown, surveilledThisTurn, countersKnown, dealtDamageKnown, dealtDamage,
                     wasDealtNonCombatDamageKnown, wasDealtNonCombatDamage, dealtDamageByKnown, dealtDamageByThisTurn,
                     dealtDamageToYouKnown, dealtDamageToYou, dealtDamageToOppKnown, dealtDamageToOpp,
                     dealtCombatDamageByKnown, dealtCombatDamageByThisTurn, dealtDamageEarlier,
                     dealtCombatDamageEarlier, dealtDamageEarlierUnknown, dealtCombatDamageToCreatureKnown,
                     dealtCombatDamageToCreatureThisTurn, dealtCombatDamageToPlayerKnown,
                     dealtCombatDamageToPlayerThisTurn, dealtCombatDamageToYouKnown, dealtCombatDamageToYouThisTurn,
                     damagedByKnown, blockPartnersKnown, attackedBattleKnown, attackedBattleThisTurn, equippedKnown,
                     equipped, enchantedKnown, enchanted, attachedKnown, attached, attachedToTypesKnown,
                     attachedToChangeling, attachedCardsKnown, stackTargetsKnown, attachedToPlayerKnown,
                     attachedToPlayerIsYouKnown, attachedToPlayerIsYou, attachedToPlayerEnchantedBySource,
                     youControlKnown, monstrousKnown, monstrous, enteredKnown, controlledSinceTurnKnown,
                     controlledSinceTurnStart, cameUnderControlKnown, cameUnderControlSinceUpkeep, castSaSourceKnown,
                     castSaSource, castSaSourceManaCostKnown, castSaSourceManaCost, attackedKnown, attackedThisTurn,
                     attackedLastTurnKnown, attackedLastTurn, countersReceivedThisTurnKnown, faceDownKnown, faceDown,
                     drawnKnown, drawnThisTurn, discardedThisTurnKnown, discardedThisTurn, enteredThisTurn,
                     suspendedKnown, suspended, adventureCardKnown, adventureCard, adventureSpellKnown, adventureSpell,
                     doubleFacedKnown, doubleFaced, transformedKnown, transformed, noAbilitiesKnown, noAbilities,
                     hasManaAbility, manaFactsKnown, producedManaKnown, sourceProducedManaKnown, hasActivatedAbility,
                     hasOtherActivatedAbility, hasTapAbility, hasNonTapActivatedAbility, hasExhaustAbility,
                     activatedAbilitiesKnown, renownedKnown, renowned, milledThisTurnKnown, milledThisTurn,
                     enteredYourHandKnown, enteredYourHand, crewedThisTurnKnown, crewedThisTurn, saddledThisTurnKnown,
                     saddledThisTurn, harnessedKnown, harnessed, tributeDeclinedKnown, tributeDeclined,
                     hasDevouredKnown, hasDevoured, fullyUnlockedKnown, fullyUnlocked, unlockedDoorsKnown,
                     suspectedKnown, isSuspected, foretoldKnown, foretold, preparedKnown, prepared, activePlayerKnown,
                     controlledByActivePlayer, nameKnown, nameless, manaCostKnown, nameBothHalves,
                     triggeredProducedManaKnown, triggeredCardsKnown, isTriggeredCardsMember, libraryCreatureTypesKnown,
                     chosenCardsEmptyKnown, imprintedCardsEmptyKnown, lastCastColorKnown, lastCastColorMask] = x;
    }(s);
};

static_assert(HasAllCardFactsFields<rules::CardFacts>,
              "CardFacts gained or lost a field: update rules::CardFacts::operator== in valid_selector.h and the field "
              "list in game_state_fields_guard.h");

template <class T>
concept HasAllCardFactsColdFields = requires(const T &s) {
    [](const T &x) {
        const auto &[ownedBy, nextOpponentLeftId, choosingPlayerId, controllerDamagers, rememberedPlayerIds,
                     notedPlayers, sourceEnchantedPlayerId, sourceHostControllerId, triggeredCardControllerId,
                     triggeredCardOwnerId, triggeredTargetControllerId, triggeredSourceControllerId, attachedBy,
                     timesKicked, castFromZone, altCostKind, castNumberThisTurn, manaSpent, spentFromLow, spentFromHigh,
                     sourceChosenType, sourceChosenColor, sourceChosenName, sourceChosenNames, sourceChosenMode,
                     damagedBySources, blockingNow, blockedThisTurnPartners, blockedByThisTurnPartners,
                     blockingNowObjects, blockedThisTurnObjects, blockedByThisTurnObjects, blockPartnerSource,
                     parentTargetObjects, targetedObjects, attachedToTypes, attachedToFacts, attachedCardFacts,
                     targetCardFacts, targetPlayerIds, stackCasterId, sourceFacts, attachedToPlayerId,
                     countersReceivedThisTurn, enteredFromZone, sourceProducedMana, devotionBonus, attachedHostNameRef,
                     chosenCardNames, imprintedNames, thisTurnCastNames, attachedHostTypeRef, chosenCardTypeRef,
                     imprintedTypeRef, targetedNames, triggeredCardNames, targetedTypeRef, triggeredCardTypeRef,
                     commanderTypeRef, rememberedRef, sacrificedRef, attachedBySacrificedTypeRef, exiledRef,
                     discardedRef, triggeredCardsRef, triggeredAttackerRef, selectorRefs, attachedHostColorRef,
                     chosenCardColorRef, imprintedColorRef, targetedColorRef, triggeredCardColorRef,
                     triggeredProducedMana, libraryProminentCreatureTypes] = x;
    }(s);
};

static_assert(HasAllCardFactsColdFields<rules::CardFactsCold>,
              "CardFactsCold gained or lost a field: update rules::CardFactsCold::operator== in valid_selector.h and "
              "the field list in game_state_fields_guard.h");

template <class T>
concept HasAllRulesStateFields = requires(const T &s) {
    [](const T &x) {
        const auto &[gapRecorderPtr, gapFlushDeadline, resolveHistory, nextResolveRecordId, publishedResolveIds,
                     resolvesRecorded, pendingResolve, pendingRestart, nextPromptId, spliceOffers, sentSpliceOffers,
                     spliceOfferSent, spliceOfferHidden, nextSpliceOfferId, combatState, combatSerial, lastCombatSerial,
                     stackOrder, stackDirty, commandSerial, publishedStackResolvers, hasLastRemovedStack,
                     lastRemovedStack, lastRemovedStackIndex, leftStackBatches, pendingCastChoices, enterPrompts,
                     manualTappedOnMove, resolveDepth, commandResolveDepth, resolveEntered, spellsCastThisTurn,
                     spellsCastThisGame, castOffers, turnHistory, lastTurnHistory, effectOffers, historyAtCommandStart,
                     turnHistoryEpoch, counterActor, playBook, sagaReadAhead, sagaLoreWatchOpen, eotBuffs,
                     departedTriggerBuffs, nextEffectId, nextTimestamp, nextChoiceSequence, effectStatics,
                     abilityEmblems, textBoxSwaps, keptSpellCopies, sentEffectLines, controlEffects,
                     nextControlEffectId, evaluatingLayer2, automatedControlChangeDepth, leavingPlayer, turnChange,
                     pendingSkippedSeats, sbaState, turnHooks, monarchId, initiativeId, pendingDesignations,
                     citysBlessingHolders, notedPlayers, ignoredEffects, endStepHandled, handSizeHold,
                     handSizeHoldLimit, cleanupTriggerHold, endStepDuties, departedUnearths, passedMoments,
                     nextMomentId, effectsNextMoment, controlNextMoment, offeredPhasesThisTurn, upkeepMarks, tokenBatch,
                     stateTriggerLatches, stateTriggerResolvesSeen, phaseStops, stopsNotifiedThisTurn, heldHopPhase,
                     heldHopEpoch, autoDrawTurn, beginChainHeld, turnStartPending, combatAdvance, untapHolds,
                     openingHandOffered, keptPlayers, keptHandCardIds, openingHandAsk, optionalUntapAsk, extraTurnQueue,
                     pendingTurnControls, nextTurnControlSerial, turnControlledId, turnControllerId,
                     turnControlCombatOnly, turnsToSkip, lastRegularTurnPlayer, startingExtraTurn, currentTurnIsExtra,
                     startingExtraTurnSkipUntap, startingExtraTurnDelayed, extraPhaseQueue, nextExtraPhaseId,
                     extraPhasesDirty, mainTwoEndedThisTurn, startingExtraPhase, phaseSkips, nextPhaseSkipId] = x;
    }(s);
};

static_assert(HasAllRulesStateFields<RulesAccess::RulesState>,
              "RulesState gained or lost a field: update RuleFields in game_state_rules.h (add it to a group or the "
              "excluded list) and the field list in game_state_fields_guard.h");

template <class T>
concept HasAllRememberedObjectFields = requires(const T &s) {
    [](const T &x) { const auto &[card, cardId, zone, zoneChanges, object, recorded, serial] = x; }(s);
};

static_assert(HasAllRememberedObjectFields<RememberedObject>,
              "RememberedObject gained or lost a field: update same(RememberedObject) in game_state_same.h and the "
              "field list in game_state_fields_guard.h");

template <class T>
concept HasAllCardRefFields = requires(const T &s) { [](const T &x) { const auto &[name, providerId] = x; }(s); };

static_assert(HasAllCardRefFields<CardRef>,
              "CardRef gained or lost a field: update same(CardRef) in game_state_same.h and the field list in "
              "game_state_fields_guard.h");

template <class T>
concept HasAllOfferedMemberFields = requires(const T &s) {
    [](const T &x) {
        const auto &[event, source, xPaid, originId, chosenPlayerId, chosenNumber, sourceZoneChanges,
                     sourceOnBattlefield, sourceSerial] = x;
    }(s);
};

static_assert(HasAllOfferedMemberFields<OfferedMember>,
              "OfferedMember gained or lost a field: update same(OfferedMember) in game_state_same.h and the field "
              "list in game_state_fields_guard.h");

template <class T>
concept HasAllCardOfferStateFields = requires(const T &s) {
    [](const T &x) {
        const auto &[offeredTrigger, offeredTriggerSvar, offeredTriggerSource, offeredEvent, spawnerEvent,
                     spawnerEventSet, offeredQueue, offeredOriginId, offeredChosenPlayerId, offeredAbility,
                     riderActivationIndex, offeredActivationKinds, offeredCantCopy, originalHost] = x;
    }(s);
};

static_assert(HasAllCardOfferStateFields<CardOfferState>,
              "CardOfferState gained or lost a field: update same(CardOfferState) in game_state_same.h, "
              "reconcileCardOfferState in game_state_snapshot.cpp, and the field list in game_state_fields_guard.h");

// CopyMods inherits from CopyTypeChange, so C++20 structured bindings cannot bind both base and derived fields in one
// pattern. CopyTypeChange is guarded directly below and same(CopyMods) delegates to CopyMods::operator== (defaulted).
template <class T>
concept HasAllCopyTypeChangeFields = requires(const T &s) {
    [](const T &x) {
        const auto &[addTypes, removeCardTypes, removeSubTypes, setsCreatureTypes, creatureTypes, nonLegendary] = x;
    }(s);
};

static_assert(HasAllCopyTypeChangeFields<CardRulesState::CopyTypeChange>,
              "CopyTypeChange gained or lost a field: update CopyTypeChange::operator== / CopyMods and the field list "
              "in game_state_fields_guard.h");

template <class T>
concept HasDefaultedCopyModsEquality = requires(const T &a, const T &b) {
    { a == b } -> std::convertible_to<bool>;
} && std::is_same_v<decltype(&T::operator==), bool (T::*)(const T &) const>;

static_assert(HasDefaultedCopyModsEquality<CardRulesState::CopyMods>,
              "CopyMods must keep a member operator== (defaulted) so same(CopyMods) in game_state_same.h stays exact");

template <class T>
concept HasAllDepartedMemoryFields =
    requires(const T &s) { [](const T &x) { const auto &[zoneChanges, cards, imprinted, players, known] = x; }(s); };

static_assert(HasAllDepartedMemoryFields<CardRulesState::DepartedMemory>,
              "DepartedMemory gained or lost a field: update same(DepartedMemory) in game_state_same.h and the field "
              "list in game_state_fields_guard.h");

template <class T>
concept HasAllDepartedStatsFields = requires(const T &s) {
    [](const T &x) { const auto &[zoneChanges, powerKnown, power, toughness, countersKnown, counters] = x; }(s);
};

static_assert(HasAllDepartedStatsFields<CardRulesState::DepartedStats>,
              "DepartedStats gained or lost a field: update same(DepartedStats) in game_state_same.h and the field "
              "list in game_state_fields_guard.h");

} // namespace gamestate

#endif
