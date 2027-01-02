// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_VALID_SELECTOR_H
#define COCKATRICE_RULES_VALID_SELECTOR_H

#include <QHash>
#include <QList>
#include <QMap>
#include <QSet>
#include <QString>
#include <QStringList>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <vector>

namespace rules
{

/**
 * greatestPower / leastPower: the greatest and least power among the compared cards of one board read, per
 * controller. The compared set is the battlefield creatures (Forge's `greatestPower` pool); `allKnown` is false when
 * one of them might have a greater (or lesser) power the server can't read (an unknown type line or power), which
 * makes every comparison Unknown.
 */
struct PowerExtremes
{
    bool allKnown = false;
    int allMax = 0;
    int allMin = std::numeric_limits<int>::max(); ///< no creature read leaves it at the sentinel: leastPower is Unknown
    QHash<int, int> maxByController;              ///< controller id -> greatest power among their creatures
    QHash<int, int> minByController;              ///< controller id -> least power among their creatures
    QSet<int> unknownControllers;                 ///< controller id -> one of their creatures' power is unreadable
    /// leastToughness / greatestToughness: the same creature set, read for toughness. allKnown and
    /// unknownControllers are shared with the power extremes (a card's P/T is read together).
    int allMaxToughness = 0;
    int allMinToughness = std::numeric_limits<int>::max(); ///< sentinel like allMin: leastToughness is Unknown
    QHash<int, int> maxToughnessByController;
    QHash<int, int> minToughnessByController;
    /// lowestCMC / greatestCMC_Creature: the battlefield's mana values. cmcAllKnown is false when one
    /// permanent's mana value could not be read; allMinCMC is the least among every permanent and
    /// greatestCreatureCMC the greatest among creatures.
    bool cmcAllKnown = false;
    int allMinCMC = std::numeric_limits<int>::max();
    int greatestCreatureCMC = 0;
    /// yardGreatestPower: the greatest power among the cards of each graveyard group (yours and the
    /// opponents'). A card in a graveyard group compares against its own group; Known is false when a
    /// card's power in that group is unreadable.
    bool yourYardKnown = false;
    int yourYardMaxPower = 0;
    bool oppYardKnown = false;
    int oppYardMaxPower = 0;
    bool operator==(const PowerExtremes &) const = default;
};

/**
 * The most prominent colours among the battlefield permanents, from one board read (Forge's `MostProminentColor`).
 * Every colour tied for the most permanents is kept, in WUBRG order. `known` is false when an unreadable permanent's
 * colours could change the winner, so a property answers Unknown rather than guessing.
 */
struct BoardSummary
{
    bool known = false;
    QStringList mostProminentColors;
    /// MostProminentCreatureType: creatureTypesKnown is false when a battlefield creature's type line could not
    /// be read, which could change the most common subtype. The list holds every tied subtype.
    bool creatureTypesKnown = false;
    QStringList mostProminentCreatureTypes;
    bool operator==(const BoardSummary &) const = default;
};

/**
 * What a selector needs to know about one card. The server fills it from Server_Card and the
 * card's script; typesKnown is false when the card has no script (most tokens).
 */
struct CardFacts
{
    /// The server card these facts were read from (0 when unknown): a recorded snapshot is matched to a live card
    /// by it (`Creature.TriggeredAttackers`).
    quintptr identity = 0;
    bool typesKnown = false;
    QStringList types; ///< every word of the type line: "Legendary", "Creature", "Elf", ...
    bool tapped = false;
    bool youControl = false; ///< controlled by the player resolving the effect
    /// ownerId (and youOwn) are meaningful. Filled for the zones that belong to their owner (hand, graveyard,
    /// library, exile, command) and wherever a caller resolves the owner of a battlefield card.
    bool ownerKnown = false;
    bool youOwn = false; ///< owned by the player resolving the effect: the shortcut for `ownerId == you`
    int ownerId = -1;    ///< the owner's player id, -1 when not known
    /// the player ids an `OwnedBy <player spec>` property can name, filled by the caller that resolves
    /// the selector. -1 means that player is not known there, so the property answers Unknown, never No.
    struct OwnedByIds
    {
        int chosen = -1;             ///< the player an earlier ChoosePlayer picked
        int targeted = -1;           ///< the effect's targeted player
        int parentTarget = -1;       ///< the player an earlier link targeted
        int triggered = -1;          ///< the offered trigger's event player
        int triggeredTarget = -1;    ///< the player a DamageDone trigger's damage went to
        int triggeredDefender = -1;  ///< the player an attacker is attacking
        int targetedController = -1; ///< the controller of the effect's targeted card (`OwnedBy TargetedController`)
        /// `OwnedBy Spawner>TriggeredTarget` / `Spawner>TriggeredDefendingPlayer` / `Spawner>TriggeredPlayer`: the
        /// players of the trigger that spawned a reflexive trigger (-1 outside one).
        int spawnerTarget = -1;
        int spawnerDefender = -1;
        int spawnerPlayer = -1;
        bool operator==(const OwnedByIds &) const = default;
    };
    OwnedByIds ownedBy;
    /// `ControlledBy NextOpponentToYourLeft`: the seat after the caster's in turn order; -1 where not read.
    int nextOpponentLeftId = -1;
    /// `ControlledBy ChoosingPlayer`: the player who made the charm / choice being resolved; -1 where not read.
    int choosingPlayerId = -1;
    /// The player whose turn it is, for `OwnedBy Player.Active` / `ControlledBy Player.Active`. -1 where
    /// the caller did not read the game's active player.
    int activePlayerId = -1;
    /// Whether the card's controller has three or more poison counters (`ControlledBy
    /// Opponent.IsCorrupted`, `Player.IsCorrupted`). Known only where the caller read the controller's counters.
    bool controllerIsCorruptedKnown = false;
    bool controllerIsCorrupted = false;
    /// `ControlledBy Player.wasDealtCombatDamageThisTurnBy <sel> GE<n>`: the sources that dealt combat damage to the
    /// card's controller this turn: one entry per distinct source. Known only where the
    /// caller read the turn history (and it is not truncated).
    bool controllerDamagersKnown = false;
    std::vector<CardFacts> controllerDamagers;
    /// `ControlledBy Player.wasDealtCombatDamageThisTurnBySource`: whether the ability's source dealt combat damage
    /// to the card's controller this turn. Known only where the caller had the source and the turn history.
    bool controllerDamagedBySourceKnown = false;
    bool controllerDamagedBySource = false;
    /// `ControllerControls<sel>[_<cmp><n>]`: how many permanents of each type word the card's controller controls,
    /// from one board pass. A selector not in the map counts as zero once the counts are known; without them the
    /// property answers Unknown, never No.
    bool controllerPermanentCountsKnown = false;
    QHash<QString, int> controllerPermanentCounts;
    /// The players a `ControlledBy <player spec>` / `OwnedBy <player spec>` /
    /// `EnteredUnder <player spec>` property names beyond OwnedByIds. Empty / -1 means the caller did not resolve
    /// that player, which answers Unknown, never No.
    QList<int> rememberedPlayerIds; ///< the players an Effect remembered (`RememberedPlayerCtrl` / `...Own`)
    /// `Player.NotedFor<name>`: the players noted under each name, set only where the server read the game's notes
    /// (notedPlayersKnown). A name absent from the map is the empty set; without the read the answer is Unknown.
    bool notedPlayersKnown = false;
    QHash<QString, QList<int>> notedPlayers;
    /// sourceKnown says the facts were built with a source, so an Aura attached to nothing is a
    /// firm No. sourceEnchantedPlayerId is the player the source is attached to; sourceHostControllerId is the
    /// controller of the permanent it is attached to (Forge's EnchantedController reads only a permanent host).
    bool sourceKnown = false;
    int sourceEnchantedPlayerId = -1;
    int sourceHostControllerId = -1;
    /// The player who controlled the card when it entered its current zone (Forge's turnInController:
    /// for a permanent, the player whose battlefield it entered). -1 where the server did not read it.
    int enteredUnderId = -1;
    /// The controller of the trigger's card, of the thing its effect was aimed at, and of the
    /// triggering spell or ability; -1 outside a trigger that supplies them.
    int triggeredCardControllerId = -1;
    /// The owner of the trigger's card (`sharesOwnerWith TriggeredCard`); -1 where not read.
    int triggeredCardOwnerId = -1;
    int triggeredTargetControllerId = -1;
    int triggeredSourceControllerId = -1;
    bool isSource = false; ///< the card whose effect is resolving
    /// The card is counted from a zone that is not the battlefield (graveyard, hand): `Permanent` then means a card
    /// with a permanent type, not any card (an instant in a graveyard is not a permanent card).
    bool offBattlefield = false;
    /// ChangesZoneAll: the card moved because a player played it as a land (`ValidCause$ LandAbility`), not because
    /// an effect put it onto the battlefield. Read off the batch the move was part of.
    bool landPlayCause = false;
    bool onStackZone = false; ///< The object is on a stack (`inZoneStack`); a spell or an ability token alike
    /// With onStackZone, the object is an ability token (activated or triggered), not a spell: the `Spell` base.
    bool abilityOnStack = false;
    /// With abilityOnStack, the token is an activated ability (not a triggered one): the `Activated`
    /// and `Triggered` bases of a `ValidStack$` selector.
    bool activatedAbilityOnStack = false;
    bool targetPlayerKnown = false;  ///< controlledByTarget is meaningful (the effect has a player target)
    bool controlledByTarget = false; ///< controlled by the effect's targeted player (`TargetedPlayerCtrl`)
    /// `ControlledBy TargetedController` / `ChosenPlayer` / `ParentTarget`. Each Known flag is true when the
    /// effect has that player (a single target's zone owner, an earlier ChoosePlayer, an earlier targeted link);
    /// the matching controlledBy flag is then whether this card's controller is that player.
    bool targetedControllerKnown = false;
    bool controlledByTargetedController = false;
    bool chosenPlayerKnown = false;
    bool controlledByChosenPlayer = false;
    bool parentTargetKnown = false;
    bool controlledByParentTarget = false;
    /// The card the effect targets. `NotDefinedTargeted` / `targetedBy` / a `Targeted` base read isTargetedCard;
    /// unknown unless the caller that resolves the effect supplies it.
    bool targetedCardKnown = false;
    bool isTargetedCard = false;
    /// `ControlledBy TargetedOrController`: the targeted player, or else the targeted card's controller.
    bool targetedOrControllerKnown = false;
    bool controlledByTargetedOrController = false;
    /// `TargetedPlayerOwn`: owned by the effect's targeted player (a card's owner, unlike its controller).
    bool ownedByTargetKnown = false;
    bool ownedByTarget = false;
    bool triggeredTargetKnown =
        false; ///< controlledByTriggeredTarget is meaningful (a DamageDone trigger that damaged a player)
    bool controlledByTriggeredTarget =
        false; ///< controlled by the player the trigger's damage went to (`ControlledBy TriggeredTarget`)
    /// `ControlledBy TriggeredDefendingPlayer`: defendingKnown is true for an offered trigger that carries the attacked
    /// player; controlledByTriggeredDefender is then whether this card's controller is that player.
    bool triggeredDefenderKnown = false;
    bool controlledByTriggeredDefender = false;
    /// `ControlledBy TriggeredPlayer`: triggeredPlayerKnown is true for an offered trigger (almost every one carries
    /// the event's player); controlledByTriggeredPlayer is then whether this card's controller is that player.
    bool triggeredPlayerKnown = false;
    bool controlledByTriggeredPlayer = false;
    /// `ControlledBy Spawner>TriggeredTarget` / `Spawner>TriggeredDefendingPlayer` / `Spawner>TriggeredPlayer`: the
    /// same players as the Triggered* forms, read from the trigger that spawned this one. Each Known flag is true only
    /// while a reflexive trigger (`ImmediateTrigger`) resolves, because it carries its spawner's players; a trigger
    /// that spawned nothing leaves them unknown.
    bool spawnerTargetKnown = false;
    bool controlledBySpawnerTarget = false;
    bool spawnerDefenderKnown = false;
    bool controlledBySpawnerDefender = false;
    bool spawnerPlayerKnown = false;
    bool controlledBySpawnerPlayer = false;
    /// `ControlledBy Remembered`: controlled by a player an Effect remembered (`RememberObjects$ TriggeredPlayer`).
    /// rememberedPlayerKnown is true only while that effect's own static is judged (P/T, keyword
    /// computes); controlledByRememberedPlayer is then whether this card's controller is one of those players.
    bool rememberedPlayerKnown = false;
    bool controlledByRememberedPlayer = false;
    /// `ControlledBy RememberedController`: the controller of the cards an earlier link remembered. Known only when
    /// every remembered card sits on a battlefield (a card that left has no controller to read);
    /// controlledByRememberedController is then whether this card's controller is that one player.
    bool rememberedControllerKnown = false;
    bool controlledByRememberedController = false;
    /// `ControlledBy TriggeredAttackingPlayer`: the controller of the attacker an attack trigger carries.
    bool triggeredAttackerKnown = false;
    bool controlledByTriggeredAttacker = false;
    /// `modified`: the card has a counter, or an Equipment or Aura its controller controls is attached to it.
    bool modifiedKnown = false;
    bool modified = false;
    bool sourceAttachedTo = false; ///< the source is attached to this card (EquippedBy, EnchantedBy)
    bool attachedToSource = false; ///< this card is attached to the source (`AttachedHere`; board facts only)
    /// Identities (opaque, compared only) of the cards attached to this card when the facts were taken. A trigger
    /// watcher is attached to the card it judges when its identity is in this list (`Card.AttachedBy` and kin).
    QList<quintptr> attachedBy;
    bool changeling = false;   ///< K:Changeling: is every creature type
    bool typesMutable = false; ///< a static on the battlefield may change types, so type tests can't be answered
    bool powerKnown = false;   ///< power and toughness are meaningful (not `*`, and the card has a P/T)
    int power = 0;
    int toughness = 0;
    /// The printed P/T (`basePowerEQ1`), ignoring counters and pumps; false when the card has none readable.
    bool basePowerKnown = false;
    int basePower = 0;
    int baseToughness = 0;
    /// The printed loyalty (`baseLoyaltyEQX`); 0 on a card without one, unknown when it is `X`.
    bool baseLoyaltyKnown = false;
    int baseLoyalty = 0;
    bool cmcKnown = false; ///< cmc is meaningful (the card's script is known, or it is a token or face-down: 0)
    int cmc = 0;
    bool keywordsKnown = false; ///< keywords lists the card's keywords (a battlefield permanent: its current ones)
    /// The list may be missing keywords (a grant could not be read). A keyword in the list still counts,
    /// but one not in it answers Unknown, for `withX` and `withoutX` alike.
    bool keywordsIncomplete = false;
    QStringList keywords; ///< keyword names as written after `K:`, e.g. "Flying", "Protection:Card.Red"
    bool attacking = false;
    /// `DefenderCtrl`: controlled by the player the attack is aimed at. defenderKnown is false except
    /// when a combat restriction is judged for one attack, which makes the property unanswerable.
    bool defenderKnown = false;
    bool defenderCtrl = false;
    bool blockingKnown = false; ///< blocking is meaningful; the server's combat state is not visible to factsOf
    bool blocking = false;
    bool unblockedKnown = false; ///< Unblocked is meaningful (set from the server's combat state)
    bool unblocked = false;      ///< an attacking creature no blockers were declared for
    /// `blocked`: an attacking creature blockers were declared for (stays true after they
    /// leave).
    bool blockedKnown = false;
    bool blocked = false;
    /// `blockingSource`: the card blocks the ability's source; `blockedBySource`: the source blocks the card;
    /// `blockingTriggeredAttacker`: the card blocks the attacker that set the trigger off. Each Known flag is set only
    /// by a caller that has that reference and can read the combat state.
    bool blockingSourceKnown = false;
    bool blockingSource = false;
    bool blockedBySourceKnown = false;
    bool blockedBySource = false;
    bool blockingTriggeredAttackerKnown = false;
    bool blockingTriggeredAttacker = false;
    /// `blockedThisTurn`: the card is among the blockers of the current combat (the server keeps no block record
    /// past the combat, so it is unknown outside one). `blockingRemembered`: the card blocks a card the effect
    /// remembered; `blockedRemembered`: it blocked one this combat; `blockedByRemembered`: a remembered card blocked
    /// it. Each Known flag is set only by a caller that has the remembered cards and can read the combat state.
    bool blockedThisTurnKnown = false;
    /// `turnedFaceUpThisTurn`: the card was turned face up this turn, from the turn history's record.
    bool turnedFaceUpKnown = false;
    bool turnedFaceUp = false;
    bool blockedThisTurn = false;
    /// `blockedOrBeenBlockedSinceYourLastUpkeep`: the card blocked or was blocked since the end
    /// of a player's last upkeep (TurnHistory::blockedSinceUpkeep). Known where the turn history is read.
    bool blockedSinceUpkeepKnown = false;
    bool blockedOrBeenBlockedSinceUpkeep = false;
    bool blockingRememberedKnown = false;
    bool blockingRemembered = false;
    bool blockedRememberedKnown = false;
    bool blockedRemembered = false;
    bool blockedByRememberedKnown = false;
    bool blockedByRemembered = false;
    /// `inZoneHand`, `inZoneGraveyard`, `inZoneExile`: the zone the card is in (`hand`, `grave`, `rfg`, ...);
    /// empty (unknown) where the caller did not read it.
    QString zoneName;
    /// `TopLibrary` / `TopGraveyardCreature`: the card is the top card of its zone (first in a library and in a
    /// graveyard, which is how the server keeps their order). topOfZoneKnown is false in other zones.
    bool topOfZoneKnown = false;
    bool isTopOfZone = false;
    /// `TopGraveyardCreature`: the card is the topmost creature card of its graveyard (noncreature cards above it
    /// do not matter). topCreatureKnown is false where the graveyard's card types could not all be read.
    bool topCreatureKnown = false;
    bool isTopCreatureOfZone = false;
    /// `TopGraveyard<N>` (`TopGraveyard2`): how many cards sit above this one in its graveyard (0 is the top card);
    /// negative when the card is not in a graveyard or the caller did not read it.
    int graveyardDepth = -1;
    /// `EquippedByTargeted`: the effect's targeted card is an Equipment attached to this card. Unknown unless the
    /// caller that resolves the effect names its target.
    bool equippedByTargetedKnown = false;
    bool equippedByTargeted = false;
    /// `BottomLibrary` / `BottomGraveyard`: the card is the last card of its library / graveyard (the bottom of
    /// both, as the server keeps them). bottomOfZoneKnown is false in other zones.
    bool bottomOfZoneKnown = false;
    bool isBottomOfZone = false;
    /// `Above`: the card is above the selector's source in the same ordered zone (a graveyard, where the server
    /// keeps the top card first). aboveSourceKnown is false where the facts were built without a source in that zone.
    bool aboveSourceKnown = false;
    bool aboveSource = false;
    /// `DirectlyAbove`: the card is the one immediately above the source in the same graveyard (one index nearer the
    /// top). Known exactly where aboveSourceKnown is.
    bool directlyAboveSource = false;
    /// `attackingYou`: the card attacks the resolving player or a planeswalker/battle that player controls.
    bool attackingYouKnown = false;
    bool attackingYou = false;
    bool attackingYourPermanent = false; ///< the attack is on your planeswalker or battle, not on you
    bool attackingYouIsDirect = false;   ///< `attackingYou` means the player alone (an attack declaration's gate)

    /// Whether the card attacked "you" or a planeswalker/battle you control earlier in the turn, even
    /// if it has since left combat (`attackingYouOrYourPWLKI`).
    bool attackingYouLkiKnown = false;
    bool attackingYouLki = false;
    /// What a caller read of the card's place in the current combat, for the combat-reference forms
    /// (`attacking <player spec>`, `IsGoaded`, `enlisted`, `attackingAlone`, `blockingAlone`, `attackersBandedWith`,
    /// `hadToAttackThisCombat`, `TriggeredAttackers`, `attackedYouThisTurn`). Each form answers Unknown unless its
    /// Known flag is set: a caller that did not read the combat state never says "no".
    struct CombatRefs
    {
        bool attackingDefenderKnown = false;
        /// `attacking Player`: the attack's defender is a player itself, not a planeswalker or battle.
        bool attackingPlayerKnown = false;
        bool attackingPlayer = false;
        /// `attackingBattle`: the attack's defender is a battle (a permanent of the defending player's, typed Battle).
        bool attackingBattleKnown = false;
        bool attackingBattle = false;
        int attackingDefenderId = -1; ///< the player id the attacker is attacking (a planeswalker's controller)
        bool attackingAloneKnown = false;
        bool attackingAlone = false;
        bool blockingAloneKnown = false;
        bool blockingAlone = false;
        bool goadedKnown = false;
        bool goaded = false;
        bool enlistedKnown = false;
        bool enlistedThisCombat = false;
        bool bandedWithSourceKnown = false;
        bool bandedWithSource = false;
        bool hadToAttackKnown = false;
        bool hadToAttackThisCombat = false;
        bool triggeredAttackersKnown = false;
        bool isTriggeredAttacker = false;
        bool attackedYouThisTurnKnown = false;
        bool attackedYouThisTurn = false;
        /// How many creatures were declared as attackers in the combat now going on
        /// (`attackedThisCombat <op><n>`), from the turn history's per-combat count. -1 where the history is not read.
        int attackersThisCombat = -1;
        /// The card blocks an attacker controlled by the resolving player
        /// (`blockingCreatureYouCtrl`), or an attacker the source is attached to (`blockingEnchanted` /
        /// `blockingEquipped`; the facts carry one attachment relation, the call site's source).
        bool blockingYouCtrlKnown = false;
        bool blockingYouCtrl = false;
        bool blockingAttachedSourceKnown = false;
        bool blockingAttachedSource = false;
        /// `attackingSame`: it attacks the player, planeswalker or battle the source attacks. Unknown while the
        /// source has no attack to compare with.
        bool attackingSameKnown = false;
        bool attackingSame = false;
        /// `DefenderCtrlForRemembered`: controlled by the player a remembered attacker attacks (its attack's
        /// defender). Known only where a caller read both the remembered cards and the combat state.
        bool rememberedDefenderCtrlKnown = false;
        bool rememberedDefenderCtrl = false;
        bool operator==(const CombatRefs &) const = default;
    };
    CombatRefs combat;
    bool tokenKnown = false; ///< isToken is meaningful
    bool isToken = false;
    /// `copiedSpell` / `!copiedSpell`: the object is a copy of a spell (a token on the stack that is not an offered
    /// ability or trigger). Known wherever the server read the card's zone: a copy ceases to exist when it leaves the
    /// stack (CR 111.7), so a card anywhere else is not one.
    bool copiedSpellKnown = false;
    bool copiedSpell = false;
    bool isEmblem = false; ///< CR 114.5: an emblem rather than a card or permanent
    /// `kicked`: the spell was cast with its kicker paid. kickedKnown is false for a card whose cast the server
    /// did not see paid (manual play), which makes the property unanswerable.
    bool kickedKnown = false;
    bool kicked = false;
    /// How many kickers were paid, for Forge's indexed `kicked <n>` (read with kickedKnown).
    int timesKicked = 0;
    /// `extraCostRepeated`: an optional additional cost that is no kicker was paid (Squad, Offspring; CR 702.33d).
    bool extraCostRepeatedKnown = false;
    bool extraCostRepeated = false;
    /// The other how-it-was-cast flags a selector can name. Each Known flag is set only where the
    /// server recorded that part of the cast; a manual cast leaves it unknown and the property unanswerable.
    bool teamworkKnown = false; ///< `Teamwork`: the teamwork additional cost was paid (CR 702.194b)
    bool teamwork = false;
    bool bargainedKnown = false; ///< `bargained`: the bargain additional cost was paid (CR 702.166b)
    bool bargained = false;
    bool escapedKnown = false; ///< `escaped`: cast from a graveyard with an escape ability (CR 702.138b)
    bool escaped = false;
    bool surgedKnown = false; ///< `surged`: cast for its surge cost (CR 702.117a)
    bool surged = false;
    bool solvedKnown = false; ///< `IsSolved`: a Case's solved designation
    bool solved = false;
    /// `exertedThisTurn` / `notExertedThisTurn`: the permanent was exerted this turn (the server's exert mark,
    /// spent at its controller's next untap step). exertedKnown is false where the card state is not read.
    bool exertedKnown = false;
    bool exerted = false;
    /// `evoked`: the spell was cast for its evoke cost (CR 702.74). evokedKnown is false where the server's
    /// card state is not read; on the server a card it never saw evoked is not evoked.
    bool evokedKnown = false;
    bool evoked = false;
    /// `blitzed`: the permanent was cast for its blitz cost (CR 702.152); known as evokedKnown is.
    bool blitzedKnown = false;
    bool blitzed = false;
    /// `dashed`: the permanent was cast for its dash cost (CR 702.109); known as evokedKnown is.
    bool dashedKnown = false;
    bool dashed = false;
    /// `impended`: the permanent was cast for its impending cost (CR 702.176); known as evokedKnown is.
    bool impendedKnown = false;
    bool impended = false;
    /// `warped`: the permanent was cast for its warp cost (CR 702.185); known as evokedKnown is.
    bool warpedKnown = false;
    bool warped = false;
    /// `webSlinged`: the spell was cast for its web-slinging cost; known as evokedKnown is.
    bool webSlingedKnown = false;
    bool webSlinged = false;
    /// `wasCastFromHand`, `wasCastFromYourHand[ByYou]`, `!wasCastFromYourHand`, `wasCastFromExile` (zone `rfg`): the
    /// zone the spell was cast from (`hand`, `command`, ...). castFromKnown is false for a card the server did not see
    /// cast (manual play, or a permanent: the info is dropped when it leaves the stack).
    bool castFromKnown = false;
    QString castFromZone;
    /// Which alternative cost the cast paid, as the keyword that made it (`Prowl`, `Sneak`, `Mayhem`, ...); empty
    /// when the printed cost was paid. altCostKindKnown is false for a card whose cast the server did not price.
    bool altCostKindKnown = false;
    QString altCostKind;
    /// `madness`: the spell was cast for its madness cost (the card's madness record). madnessKnown is
    /// false where the server did not see the cast.
    bool madnessKnown = false;
    bool madness = false;
    /// `PromisedGift`: the spell's gift was promised. promisedGiftKnown is false for a manual cast, whose promise the
    /// server did not record.
    bool promisedGiftKnown = false;
    bool promisedGift = false;
    /// `IsUnearthed`: the permanent came back with Unearth. unearthedKnown is false for facts not read from a card.
    bool unearthedKnown = false;
    bool unearthed = false;
    /// `ThisTurnCast`: the card was cast this turn (the turn history's cast record). castThisTurnKnown is false where
    /// the history is not kept or was truncated.
    bool castThisTurnKnown = false;
    bool castThisTurn = false;
    /// `SecondSpellCastThisTurn`: which spell of its caster's this was this turn (1 for the first), from the turn
    /// history's cast record. castNumberThisTurnKnown is false where the history is not kept or was truncated.
    bool castNumberThisTurnKnown = false;
    int castNumberThisTurn = 0;
    /// `activated`: the permanent had an activated ability activated this turn. Read for planeswalkers, whose
    /// activations are their loyalty abilities (recorded per turn epoch); activatedKnown is false elsewhere.
    bool activatedKnown = false;
    bool activatedThisTurn = false;
    /// The mana spent to cast the card, per type in `WUBRGC` order (a ChangesZone `ManaSpent$ <colour>` reads it
    /// on the entering permanent); empty when the server did not record a payment, which leaves the question
    /// unanswered.
    QList<int> manaSpent;
    /// Where the mana spent to cast the card came from, as low/high counts for the facts a selector reads
    /// (`ManaFromTreasure`, `ManaFromArtifact`, `ManaFromCreature`, in that order). spentFromKnown is false when the
    /// server recorded no payment, which leaves the question unanswered.
    bool spentFromKnown = false;
    int spentFromLow[3] = {0, 0, 0};
    int spentFromHigh[3] = {0, 0, 0};
    bool commanderKnown = false; ///< isCommander is meaningful (the server knows the card's commander flag)
    bool isCommander = false;
    bool ringbearerKnown = false; ///< isRingbearer is meaningful (the server tracks the Ring-bearer designation)
    bool isRingbearer = false;    ///< `IsRingbearer`: the permanent is its controller's Ring-bearer
    /// The source's chosen type and colour (ChooseType / ChooseColor), for `ChosenType` and `ChosenColor`;
    /// sourceChosenKnown is false when the facts were built without a source, which makes the property unanswerable.
    bool sourceChosenKnown = false;
    QString sourceChosenType;
    QString sourceChosenColor;
    /// The card name the source stored (NameCard, `Server_Card::chosenName`), for `NamedCard`. Read with
    /// sourceChosenKnown; an empty name (nothing named yet) matches nothing.
    QString sourceChosenName;
    /// Double agenda: every name the source stored; `NamedCard` matches any of them. Empty: only sourceChosenName.
    QStringList sourceChosenNames;
    /// `ChosenMode<Name>`: the mode the source recorded (GenericChoice `SetChosenMode$ True`);
    /// sourceChosenModeKnown is false when the facts were built without a source.
    bool sourceChosenModeKnown = false;
    QString sourceChosenMode;
    /// Soulbond pair state. `paired`: the card has a recorded partner; `pairedWithSource`: that partner is the
    /// selector's source. Both stay false (the selectors answer Unknown) when no pair was recorded, since a pair made
    /// by hand is invisible to the server.
    bool paired = false;
    bool pairedWithSource = false;
    /// `ChosenCard`: the card is among the cards a ChooseCard link kept on the selector's source. chosenCardKnown is
    /// false when the facts were built without a source, which makes the property unanswerable.
    bool chosenCardKnown = false;
    bool isChosenCard = false;
    /// The card's colours as full names ("White", "Blue", ...), from its script's `Color:` line or mana
    /// cost. colorsKnown is false when the server can't tell (no script, or something may change colours).
    bool colorsKnown = false;
    QStringList colors;
    /// `IsRemembered`: the card is among the objects an Effect remembered. rememberedKnown is false everywhere
    /// but when an Effect's own static is judged, which makes the property unanswerable.
    bool rememberedKnown = false;
    bool isRemembered = false;
    /// `IsImprinted`: the card is among the cards imprinted on the selector's source. imprintedKnown is false
    /// when the facts were built without a source, which makes the property unanswerable.
    bool imprintedKnown = false;
    bool isImprinted = false;
    /// `ExiledWithSource`: the card is in exile because the selector's source put it there. exiledWithSourceKnown is
    /// false everywhere but when an Effect's remembered-card MayPlay grant is judged for a card now sitting in exile,
    /// which makes the property unanswerable.
    bool exiledWithSourceKnown = false;
    bool exiledWithSource = false;
    /// `HauntedBy`: the card is haunted by the selector's source (an exiled card linked to it). Known only
    /// where the server reads the haunt links for a trigger of the haunting card; elsewhere unanswerable.
    bool hauntedBySourceKnown = false;
    bool hauntedBySource = false;
    /// `ExiledByYou`: the card was put into exile by an effect the selector's source's controller controlled. Unknown
    /// unless the server filled it from its per-card exiler record.
    bool exiledByYouKnown = false;
    bool exiledByYou = false;
    /// `surveilledThisTurn`: a Surveil put the card into the graveyard this turn.
    bool surveilledKnown = false;
    bool surveilledThisTurn = false;
    /// Counters on the card by Forge name (`P1P1`, `LORE`, upper case); only counters registered by name appear.
    QMap<QString, int> counters;
    /// Value of `X` for dynamic numeric selectors (`cmcLEX`, `powerGEX`), when supplied by the resolving spell.
    std::optional<int> xValue;
    /// `cmcChosenEvenOdd`: the even/odd quality a ChooseEvenOdd link picked (true: even). Unset until a caller records
    /// it, which leaves the test unanswered.
    std::optional<bool> chosenEvenOdd;
    bool countersKnown = false; ///< every counter on the card appears in counters (none unnamed)
    /// `wasDealtDamageThisTurn`: damage is marked on the card (the server keeps no separate "was
    /// dealt damage" record; marked damage clears at cleanup and on a zone change, which is when Forge forgets it too).
    bool dealtDamageKnown = false;
    bool dealtDamage = false;
    /// `wasDealtNonCombatDamageThisTurn`: a noncombat damage event this turn named the card as its recipient.
    bool wasDealtNonCombatDamageKnown = false;
    bool wasDealtNonCombatDamage = false;
    /// `dealtDamageThisTurn` (damage the card DEALT this turn, not received): read from the turn history's per-object
    /// damage record. dealtDamageByKnown is false where the history is not kept or was truncated.
    bool dealtDamageByKnown = false;
    bool dealtDamageByThisTurn = false;
    /// `dealtDamageToYouThisTurn`: the card dealt damage to the resolving player this turn, from the turn history's
    /// damage events. Known is false where the history is truncated or no resolving player is named.
    bool dealtDamageToYouKnown = false;
    bool dealtDamageToYou = false;
    /// `dealtDamageToOppThisTurn`: the same record narrowed to damage dealt to a player other than the resolving one.
    bool dealtDamageToOppKnown = false;
    bool dealtDamageToOpp = false;
    /// The combat part of the same record (`dealtCombatDamageThisTurn`, `dealtCombatDamagetoAny`).
    /// dealtCombatDamageByKnown is false where the history is not kept or was truncated.
    bool dealtCombatDamageByKnown = false;
    bool dealtCombatDamageByThisTurn = false;
    /// `dealtDamagetoAny` / `dealtCombatDamagetoAny` ("has dealt damage"): the same card dealt some in an earlier turn.
    /// The flag says that an earlier turn's record was cut short, so "never" can't be told.
    bool dealtDamageEarlier = false;
    bool dealtCombatDamageEarlier = false;
    bool dealtDamageEarlierUnknown = false;
    /// The same record narrowed to combat damage dealt to a creature (`dealtCombatDamageThisTurn Creature`);
    /// dealtCombatDamageToCreatureKnown is false while a recipient's type could not be read.
    bool dealtCombatDamageToCreatureKnown = false;
    bool dealtCombatDamageToCreatureThisTurn = false;
    /// The same record narrowed to combat damage dealt to any player (`dealtCombatDamageThisTurn Player`) and to the
    /// resolving player (`dealtCombatDamageThisTurn You`); Known is false where the history is truncated or no
    /// resolving player is named.
    bool dealtCombatDamageToPlayerKnown = false;
    bool dealtCombatDamageToPlayerThisTurn = false;
    bool dealtCombatDamageToYouKnown = false;
    bool dealtCombatDamageToYouThisTurn = false;
    /// The cards that damaged this card this turn (`DamagedBy <selector>`), as facts of those cards so
    /// the nested selector is judged like any other card (a bare `DamagedBy` is `DamagedBy Self`). damagedByKnown is
    /// false where the turn history is not read (automation off, or truncated), which makes the property
    /// unanswerable rather than "no".
    bool damagedByKnown = false;
    QList<std::shared_ptr<const CardFacts>> damagedBySources;
    /// BLOCK-PARTNERS: the other side of the card's blocks, as facts of those cards. blockingNow holds the attackers
    /// it blocks now (`blockingValid <sel>`), blockedThisTurnPartners the attackers it blocked this turn
    /// (`blockedValidThisTurn <sel>`) and blockedByThisTurnPartners its blockers this turn
    /// (`blockedByValidThisTurn <sel>`). A null entry is a partner that has left the battlefield, so it can't be
    /// judged. blockPartnersKnown is false where the blocks are not read or not settled.
    bool blockPartnersKnown = false;
    QList<std::shared_ptr<const CardFacts>> blockingNow;
    QList<std::shared_ptr<const CardFacts>> blockedThisTurnPartners;
    QList<std::shared_ptr<const CardFacts>> blockedByThisTurnPartners;
    /// A card object as (server serial, zone changes): which object each partner above is, including one that has
    /// since left, and which objects the resolving effect targets. `blockedByValidThisTurn ParentTarget|Targeted`
    /// compares them. The target lists are unset where the resolve's targets are not known.
    using ObjectRef = QPair<quint64, int>;
    /// Builds block-partner facts on demand so combat evaluations that never read `blockingValid` /
    /// `blockedValidThisTurn` / `blockedByValidThisTurn` avoid constructing facts for every partner.
    struct BlockPartnerSource
    {
        virtual ~BlockPartnerSource() = default;
        [[nodiscard]] virtual QList<std::shared_ptr<const CardFacts>> load(const QList<ObjectRef> &refs) const = 0;
    };
    QList<ObjectRef> blockingNowObjects;
    QList<ObjectRef> blockedThisTurnObjects;
    QList<ObjectRef> blockedByThisTurnObjects;
    std::shared_ptr<const BlockPartnerSource> blockPartnerSource;
    std::optional<QList<ObjectRef>> parentTargetObjects;
    std::optional<QList<ObjectRef>> targetedObjects;
    /// `attackedBattleThisTurn`: it was declared as an attacker of a battle this turn.
    bool attackedBattleKnown = false;
    bool attackedBattleThisTurn = false;
    /// `equipped`: an Equipment is attached to the card. equippedKnown is false when an attached card's types are
    /// unknown.
    bool equippedKnown = false;
    bool equipped = false;
    /// `enchanted`: an Aura is attached to the card. enchantedKnown is false when an attached card's types are unknown.
    bool enchantedKnown = false;
    bool enchanted = false;
    /// `Attached`: the card is attached to another permanent (an Equipment, Aura or Fortification that is on
    /// something).
    bool attachedKnown = false;
    bool attached = false;
    /// `AttachedTo <card type>`: the CURRENT types of the permanent this card is attached to (animated, type-changed or
    /// face-down hosts included). attachedToTypesKnown is false when the facts were not read from a card (anything
    /// built without factsOf) or the host's types can't be read, which makes the property unanswerable. A card attached
    /// to nothing, or to a player, is not covered: it answers No through `attached`.
    bool attachedToTypesKnown = false;
    QStringList attachedToTypes;
    bool attachedToChangeling = false; ///< the host is every creature type
    /// `AttachedTo <selector>`: the facts of the permanent this card is attached to, for the selector after the
    /// keyword (`AttachedTo Creature.YouCtrl`). Filled by the server from the live board; null when the caller did
    /// not read the host, which makes the nested selector Unknown rather than matching everything.
    std::shared_ptr<const CardFacts> attachedToFacts;
    /// `EnchantedBy <selector>` / `EquippedBy <selector>` / `FortifiedBy <selector>` / `AttachedBy <selector>`: the
    /// facts of the cards attached to this card. Empty when the caller did not read them (the plain, parameterless
    /// forms still read sourceAttachedTo and the equipped/enchanted flags).
    QList<std::shared_ptr<const CardFacts>> attachedCardFacts;
    /// attachedCardFacts is the complete list of this card's attachments (an empty list then means "none"), so an
    /// attachment selector can answer No instead of Unknown.
    bool attachedCardsKnown = false;
    /// `Spell.IsTargeting <selector>`: the targets of a stack object, read from the arrows drawn from it.
    /// stackTargetsKnown is false away from the stack or where the caller did not read the arrows, which makes the
    /// property unanswerable rather than "targets nothing".
    bool stackTargetsKnown = false;
    QList<std::shared_ptr<const CardFacts>> targetCardFacts; ///< the card targets, as facts
    QList<int> targetPlayerIds;                              ///< the player targets, by player id
    int stackCasterId = -1; ///< who cast the stack object, for the `You` / `Opponent` target forms
    /// The resolving source's facts, for the source-relative attachment properties (`CanEnchantSource`,
    /// `CanBeEnchantedBy`, `CanEnchantEquippedBy`). Null where the caller did not read the source.
    std::shared_ptr<const CardFacts> sourceFacts;
    /// `AttachedTo You` / `AttachedTo Player...`: whether this card is attached to a player (a Curse) is known. The
    /// server reads it from the card's enchanted-player record; attachedToPlayerId is the host player, or -1 when
    /// the card is attached to nothing / a permanent (then `AttachedTo Player` is a firm No).
    bool attachedToPlayerKnown = false;
    int attachedToPlayerId = -1;
    /// The resolving player was resolvable when the host player was read: `AttachedTo You` / `Opponent` answer
    /// Unknown otherwise, like `YouCtrl` / `OppCtrl`.
    bool attachedToPlayerIsYouKnown = true;
    bool attachedToPlayerIsYou = false;             ///< the host player is the resolving player
    bool attachedToPlayerEnchantedBySource = false; ///< the source enchants that player (`Player.EnchantedBy`)
    /// False only on nested facts whose controller relation to the resolving player could not be read: `YouCtrl`
    /// and `OppCtrl` then answer Unknown instead of a wrong No.
    bool youControlKnown = true;
    /// `IsMonstrous`: the creature has become monstrous. monstrousKnown is false for facts not read from a card.
    bool monstrousKnown = false;
    bool monstrous = false;
    /// `ThisTurnEntered` / `ThisTurnEnteredFrom_<Zone>`: the card entered the zone it is in during
    /// the current turn, and the zone it came from (`table`, `grave`, `hand`, `deck`, `rfg`, `stack`, `command`; empty
    /// when it did not move this turn). enteredKnown is false where the server's per-card record is not read.
    bool enteredKnown = false;
    /// `firstTurnControlled`: its controller has controlled it continuously since their most recent turn began (not
    /// summoning sick). controlledSinceTurnKnown is false where the server does not read that flag.
    bool controlledSinceTurnKnown = false;
    bool controlledSinceTurnStart = false;
    /// `cameUnderControlSinceLastUpkeep` (Echo): it came under its controller's control after that player's previous
    /// upkeep began. cameUnderControlKnown is false where the server has no stamp (never answer "no echo due").
    bool cameUnderControlKnown = false;
    bool cameUnderControlSinceUpkeep = false;
    /// `CastSaSource` / `CastSaSource$CardManaCost`: the card is the source of the resolving spell or ability
    /// (the plain form), or its mana cost is the source's (the `$CardManaCost` form). Each Known flag is set only where
    /// the caller could compare the card with the source; else the property is unanswerable.
    bool castSaSourceKnown = false;
    bool castSaSource = false;
    bool castSaSourceManaCostKnown = false;
    bool castSaSourceManaCost = false;
    /// `attackedThisTurn`: the card was declared as an attacker this turn (read from
    /// TurnHistory::attackedPlayersBySource). attackedKnown is false where the history is not read.
    bool attackedKnown = false;
    bool attackedThisTurn = false;
    /// `attackedLastTurn`: the card attacked during its controller's own last turn (read from
    /// TurnHistory::attackersLastTurnByController). attackedLastTurnKnown is false where the history is not read.
    bool attackedLastTurnKnown = false;
    bool attackedLastTurn = false;
    /// `countersReceivedThisTurn_<cmp><n>_<kind>_You`: the counters put on this card this turn,
    /// from TurnHistory::countersAdded: who put them, the Forge counter name and the amount. Known only where the
    /// server read the history and it was not truncated; the selector sums them by putter and kind.
    struct CountersReceived
    {
        int putterId = -1;
        QString kind;
        int amount = 0;
        bool operator==(const CountersReceived &) const = default;
    };
    bool countersReceivedThisTurnKnown = false;
    QList<CountersReceived> countersReceivedThisTurn;
    /// `faceDown`: the card is face down (Server_Card::getFaceDown). faceDownKnown is false where
    /// the server doesn't read it.
    bool faceDownKnown = false;
    bool faceDown = false;
    /// `DrawnThisTurn`: the card was drawn this turn and has not changed zone since. drawnKnown is false where the
    /// server doesn't read the turn history (automation off).
    bool drawnKnown = false;
    bool drawnThisTurn = false;
    /// `DiscardedThisTurn`: the card was discarded this turn, from the turn history's discard record.
    bool discardedThisTurnKnown = false;
    bool discardedThisTurn = false;
    bool enteredThisTurn = false;
    QString enteredFromZone;
    /// `suspended`: the card is a suspended card: face up in exile with a time counter on it (how the server keeps
    /// suspend; a card that left exile is no longer suspended). Known from the card's zone and counters.
    bool suspendedKnown = false;
    bool suspended = false;
    /// `AdventureCard`: the card has an Adventure half (`AlternateMode: Adventure` in its script). adventureCardKnown
    /// is false when no script could be read (a token, a face-down card).
    bool adventureCardKnown = false;
    bool adventureCard = false;
    /// `Card.Adventure`: the showing face is an Adventure half (an Adventure spell, never a permanent). Known when a
    /// face could be read; a face-down card or one with no script is unknown.
    bool adventureSpellKnown = false;
    bool adventureSpell = false;
    /// `DoubleFaced`: the card is a double-faced card (its script has two faces with their own names: transform,
    /// modal or flip cards). doubleFacedKnown is false when no script could be read (a token, a face-down card).
    bool doubleFacedKnown = false;
    bool doubleFaced = false;
    /// `Transformed`: the permanent shows a face other than its front one (`Server_Card::getActiveFace`). Known only
    /// for a card whose script was read; a card that left the battlefield has no active face, so it is not transformed.
    bool transformedKnown = false;
    bool transformed = false;
    /// `NoAbilities`: the card's face has no abilities at all: no spell, activated, triggered, static or replacement
    /// ability and no keyword. noAbilitiesKnown is false when no script could be read or a keyword grant could not
    /// (keywordsIncomplete), which may have added one.
    bool noAbilitiesKnown = false;
    bool noAbilities = false;
    /// The card's mana abilities as far as the caller read them, and what they can produce
    /// (letters in WUBRGC order; `C` is colourless). A fact is one-sided: hasManaAbility and a listed type are
    /// certain, while `!hasManaAbility` and an unlisted type need manaFactsKnown / producedManaKnown (a granted,
    /// gained or lost ability could change them).
    bool hasManaAbility = false;
    bool manaFactsKnown = false;
    QStringList producedMana;
    bool producedManaKnown = false;
    /// `canProduceSameManaTypeWith`: the source card's produced mana, read the same way.
    QStringList sourceProducedMana;
    bool sourceProducedManaKnown = false;
    /// `hasAbility Activated[.hasTapCost]`: an activated ability, and one whose cost taps
    /// the permanent. What is found is certain; a No needs activatedAbilitiesKnown (no grant or loss could add one).
    bool hasActivatedAbility = false;
    /// `Activated.otherAbility`: an activated ability besides the one whose gate asks.
    bool hasOtherActivatedAbility = false;
    bool hasTapAbility = false;
    bool hasNonTapActivatedAbility = false;
    /// `hasAbility Activated.Exhaust`: an exhaust ability (`Exhaust$ True`) among the activated ones.
    bool hasExhaustAbility = false;
    bool activatedAbilitiesKnown = false;
    /// `IsRenowned`: the creature is renowned (CR 702.111, a designation the server keeps on the card).
    bool renownedKnown = false;
    bool renowned = false;
    /// `milledThisTurn`: the card moved from a library to a graveyard this turn and is still in that graveyard. Read
    /// from the turn history; known is false where the history is not kept or was truncated.
    bool milledThisTurnKnown = false;
    bool milledThisTurn = false;
    /// `ThisTurnEnteredYourHand`: the card entered the resolving player's hand this turn. Known only while it is in
    /// that hand: the turn history records moves by card and owner, not by the hand they went to.
    bool enteredYourHandKnown = false;
    bool enteredYourHand = false;
    /// `CrewedThisTurn`: the Vehicle was crewed this turn (a turn-epoch record on the card, cleared when it leaves the
    /// battlefield). crewedThisTurnKnown is false where the card's game is not read.
    bool crewedThisTurnKnown = false;
    bool crewedThisTurn = false;
    /// `SaddledThisTurn`: the Mount/Vehicle was saddled this turn (the same kind of turn-epoch record as crew).
    bool saddledThisTurnKnown = false;
    bool saddledThisTurn = false;
    /// `harnessed`: the Mount/Vehicle is harnessed (a designation the server keeps on the permanent).
    bool harnessedKnown = false;
    bool harnessed = false;
    /// `tributeDeclined`: the opponent was asked to pay tribute and declined (a record the server keeps on the
    /// permanent; false while the Tribute was left to the player).
    bool tributeDeclinedKnown = false;
    bool tributeDeclined = false;
    /// `HasDevoured`: the permanent devoured a creature as it entered (the server keeps the devoured list; unset for a
    /// refused or manual devour, which stays unknown).
    bool hasDevouredKnown = false;
    bool hasDevoured = false;
    /// `FullyUnlocked`: a Room whose doors are all unlocked (CR 709.5), from the permanent's unlocked doors.
    bool fullyUnlockedKnown = false;
    bool fullyUnlocked = false;
    /// `UnlockedDoors`: how many doors of a Room permanent are unlocked (CR 709.5), from the same record.
    bool unlockedDoorsKnown = false;
    int unlockedDoors = 0;
    /// `IsSuspected`: the permanent is suspected (CR 701.58, a designation the server keeps on the card).
    bool suspectedKnown = false;
    bool isSuspected = false;
    /// `foretold`: the card was foretold (CR 702.143): exiled face down with the foretold record, cast later from
    /// exile. foretoldKnown is false for a face-down card of another player, whose exile state the resolving player
    /// can't see.
    bool foretoldKnown = false;
    bool foretold = false;
    /// `prepared` / `IsPrepared`: the permanent is prepared (a designation the server keeps on the card).
    bool preparedKnown = false;
    bool prepared = false;
    /// `ActivePlayerCtrl`: controlled by the player whose turn it is. activePlayerKnown is false where the game is not
    /// read; the fact is only answered for battlefield permanents, whose controller the zone knows.
    bool activePlayerKnown = false;
    bool controlledByActivePlayer = false;
    /// The card's name (`Count$Valid ...$DifferentCardNames`) and printed mana cost as written
    /// (`2 W U/B`, empty for a token or land; `Count$Devotion`). Each Known flag is false where the server can't say
    /// (a face-down card's name, a card without a script), which makes the count unanswerable.
    bool nameKnown = false;
    QString name;
    /// The card has no name at all (a face-down card, CR 708.2): it is `named` nothing and shares no name (CR 201.2).
    /// Set where nameKnown is false for that reason, so `namedX` answers No there rather than Unknown.
    bool nameless = false;
    bool manaCostKnown = false;
    QString manaCost;
    /// `Mode$ Devotion | ValidPlayer$ You` statics this permanent carries: each adds one to its controller's devotion
    /// to every colour (Altar of the Pantheon), read by Count$Devotion.
    int devotionBonus = 0;
    /// True when the card is a split/Room card away from the stack and battlefield, so it definitively has both
    /// halves' names (CR 709.4b / 709.5c).
    bool nameBothHalves = false;
    /// Reference card/zone name set for `sharesNameWith <ref>` / `doesNotShareNameWith <ref>`. `known` is true when
    /// every object in the reference set has a known name (or is nameless, CR 201.2, contributing nothing); false when
    /// the reference was not supplied or an entry's name could not be read.
    /// The reference objects' mana values, for `SharesCMCWith <ref>`: the card shares when its own mana value equals
    /// one of them. A partially known set can still answer Yes; `known` (every object's mana value was read) is what
    /// a No needs.
    struct ManaValueRef
    {
        bool known = false;
        QList<int> values;
        bool operator==(const ManaValueRef &) const = default;
    };
    struct NameRef
    {
        bool known = false;
        QStringList names;
        ManaValueRef manaValues;
        bool operator==(const NameRef &) const = default;
    };
    /// Reference card's types for `sharesCreatureTypeWith <ref>`.
    struct CreatureTypeRef
    {
        bool known = false;
        bool typesMutable = false;
        bool changeling = false;
        QStringList types;
        bool operator==(const CreatureTypeRef &) const = default;
    };
    /// Reference card's colours for `SharesColorWith <ref>` (full names, WUBRG order). `known` is true when every
    /// object of the reference set has known colours; an empty list is a colourless reference.
    struct ColorRef
    {
        bool known = false;
        QStringList colors;
        bool operator==(const ColorRef &) const = default;
    };
    NameRef sourceNameRef;             ///< bare / `Self`
    NameRef attachedHostNameRef;       ///< `Enchanted` / `Equipped`
    NameRef yourGraveyardNames;        ///< `YourGraveyard`
    NameRef graveyardNames;            ///< `Graveyard`
    NameRef battlefieldNames;          ///< `Battlefield`
    NameRef nonTokenNames;             ///< `NonToken` (nontoken permanents on the battlefield)
    NameRef otherYourBattlefieldNames; ///< `OtherYourBattlefield` (other permanents you control)
    NameRef roomYouCtrlNames;          ///< `Room.YouCtrl` (unlocked door names of Rooms you control)
    NameRef chosenCardNames;           ///< `ChosenCard` (names of the cards a ChooseCard link kept on the source)
    NameRef imprintedNames;            ///< `Imprinted` (names of the cards imprinted on the source)
    /// `ThisTurnCast`: the names of the spells cast this turn, for a Play pool that casts a card sharing one's name
    /// (Twinning Glass). The play handler supplies it; unknown where it did not.
    NameRef thisTurnCastNames;
    CreatureTypeRef sourceTypeRef;       ///< bare / `Self`
    CreatureTypeRef attachedHostTypeRef; ///< `Enchanted` / `Equipped`
    /// `ChosenCard` / `Imprinted` for `sharesCreatureTypeWith`: the union over every such card (any shared subtype
    /// counts), so known is true only when every card's types are known.
    CreatureTypeRef chosenCardTypeRef;
    CreatureTypeRef imprintedTypeRef;
    /// `Targeted` / `TriggeredCard` for the shares-<Attr> tests: the card the effect targets, and the card that set the
    /// trigger off. Not known unless the caller that resolves the effect supplies it.
    NameRef targetedNames;
    NameRef triggeredCardNames;
    CreatureTypeRef targetedTypeRef;
    CreatureTypeRef triggeredCardTypeRef;
    /// `sharesCreatureTypeWith Commander` (CR 205.3m, 903.3): the creature types of the creature cards that are the
    /// judging player's commanders, any shared subtype counting. Unknown unless a SpellCast event supplies it.
    CreatureTypeRef commanderTypeRef;
    /// One reference set for the shares-<Attr> properties (`sharesCardTypeWith Remembered`, ...): the names
    /// and types of the cards the reference holds. Both stay unknown when the resolve did not supply it, so the
    /// property answers Unknown rather than matching everything.
    struct CardSetRef
    {
        NameRef names;
        CreatureTypeRef types;
        /// `SharesColorWith Valid <selector>`: the colours of the cards the nested selector matched.
        ColorRef colors;
        bool operator==(const CardSetRef &) const = default;
    };
    CardSetRef rememberedRef;                    ///< `Remembered` (cards an earlier link of this resolve remembered)
    CardSetRef sacrificedRef;                    ///< `Sacrificed` (cards the ability's own cost sacrificed)
    CreatureTypeRef attachedBySacrificedTypeRef; ///< `AttachedBy Sacrificed` (the host a sacrificed Aura was on)
    CardSetRef exiledRef;                        ///< `Exiled` (cards an earlier link of this resolve exiled)
    CardSetRef discardedRef;                     ///< `Discarded` (cards the ability's own cost discarded)
    CardSetRef triggeredCardsRef;                ///< `TriggeredCards` (every object of the offered trigger)
    CardSetRef triggeredAttackerRef;             ///< `TriggeredAttacker` / `TriggeredAttackerLKICopy`
    /// `shares<Attr>With Valid <selector>` (also `ValidExile <selector>`): the cards matching
    /// the nested selector, keyed by the reference as written ("Valid Creature.YouCtrl"). The server fills a key
    /// from the live board; a missing key leaves the reference unanswerable (Unknown), never "every card".
    QHash<QString, CardSetRef> selectorRefs;
    /// `SharesColorWith` references: bare / `Self`, `Enchanted` / `Equipped`, `ChosenCard`, `Imprinted`, `Targeted`
    /// and `TriggeredCard` / `TriggeredCardLKICopy`.
    ColorRef sourceColorRef;
    ColorRef attachedHostColorRef;
    ColorRef chosenCardColorRef;
    ColorRef imprintedColorRef;
    ColorRef targetedColorRef;
    ColorRef triggeredCardColorRef;
    ColorRef lastCastColorRef; ///< `LastCastThisTurn` (the colours of the spell cast most recently this turn)
    /// `TopOfLibrary`: the colours of the top card of the source controller's library, read by the server from the
    /// live library (Crown of Convergence). Unknown where no top card was read.
    ColorRef topOfLibraryColorRef;
    /// `TriggeredProduced`: the mana letters the triggering event's tap produced (TapsForMana), as the offer
    /// recorded them. Unknown outside such an event, so the test is unanswerable there rather than "no colour".
    QString triggeredProducedMana;
    bool triggeredProducedManaKnown = false;
    /// `TriggeredCards`: the card is one of the batch cards of the ChangesZoneAll trigger being resolved. `known` is
    /// true only while such a trigger resolves; outside one the property is unanswerable, never "every card".
    bool triggeredCardsKnown = false;
    bool isTriggeredCardsMember = false;
    /// `TriggeredCard` / `TriggeredAttacker` / `TriggeredNewCard` / `TriggeredTarget` as selector properties: the
    /// card is that object of the offered trigger being resolved. known is true only while that trigger's event
    /// supplied the object (a damage trigger that hit a player supplies no target card: it is known and matches no
    /// card); outside a trigger's resolve it is false, so the property is unanswerable rather than "every card".
    struct TriggerObjectRef
    {
        bool known = false;
        bool isObject = false;
        bool operator==(const TriggerObjectRef &) const = default;
    };
    TriggerObjectRef triggeredCardObject;     ///< `TriggeredCard`: the event's card
    TriggerObjectRef triggeredAttackerObject; ///< `TriggeredAttacker`: the attack or block trigger's attacker
    TriggerObjectRef triggeredNewCardObject;  ///< `TriggeredNewCard`: the event's card in the zone it moved to
    TriggerObjectRef triggeredTargetObject;   ///< `TriggeredTarget`: the permanent the event was aimed at
    /// greatestPower / leastPower: the board's creature powers, filled by the server from one shared board read.
    /// Empty (allKnown false) where no board was read, so the comparison is Unknown rather than "everything".
    PowerExtremes powerExtremes;
    /// MostProminentColor: the board's most common colours, from the same board read. Unknown (known false) where no
    /// board was read.
    BoardSummary boardSummary;
    /// MostProminentCreatureTypeInLibrary: the creature subtypes tied for the most creature cards in the library being
    /// searched, filled by the effect that searches it. Unknown (known false) anywhere else.
    bool libraryCreatureTypesKnown = false;
    QStringList libraryProminentCreatureTypes;
    /// The player controlling this card, and the controller of the selector's source; -1 when not read. The
    /// `greatestPowerControlledBy*` forms look their compared set up by these ids.
    int controllerId = -1;
    int sourceControllerId = -1;
    /// The player who holds the card: its controller on the battlefield, its owner in any other zone (Forge reads a
    /// card's controller as its owner there). -1 when not read; `sharesControllerWith Imprinted` counts compare it.
    int holderId = -1;
    /// Compared by the undo snapshots: defaulted, so no field can be forgotten. The shared facts compare by
    /// address, which can only call equal facts different.
    bool operator==(const CardFacts &) const = default;
};

/// A face's colours as full names in WUBRG order, from its `Colors:` line (`red`, `white,blue`) when it
/// has one, else from the coloured symbols of its mana cost (hybrid and Phyrexian symbols included). False when the
/// mana cost can't be read.
bool faceColors(const QString &colorsLine, const QString &manaCost, QStringList &out);

/// CR 702.114: true when one of the keyword lines is `Devoid`, a characteristic-defining ability that
/// makes the card colourless in every zone. Callers drop the colours faceColors derived.
bool keywordsHaveDevoid(const QStringList &keywords);

enum class Match
{
    No,
    Yes,
    Unknown, ///< the answer depends on types the server does not know
};

/// How many times, on this thread, a selector met a board comparison (greatestPower, leastToughness,
/// MostProminentColor, lowestCMC, ...) the facts carry no board read for, and answered Unknown. A caller that keeps
/// answers compares it before and after a read: a read that met one judged from facts with the board left out.
quint64 boardReadMissCount();

/// Three-valued AND.
inline Match both(Match a, Match b)
{
    if (a == Match::No || b == Match::No) {
        return Match::No;
    }
    return (a == Match::Unknown || b == Match::Unknown) ? Match::Unknown : Match::Yes;
}

namespace detail
{
/// Three-valued NOT.
inline Match negateMatch(Match m)
{
    return m == Match::Yes ? Match::No : m == Match::No ? Match::Yes : Match::Unknown;
}
} // namespace detail

/// Whether @p term appears as a positive property of @p valid (`Card.IsRemembered`, but not `Card.!IsRemembered`).
bool namesTerm(const QString &valid, const QString &term);

class ValidSelector;

namespace detail
{

struct CompiledPropExtra;

/// A single selector property compiled once by ValidSelector::parse() so matching dispatches on a compact enum
/// instead of re-parsing raw strings and regexes down a long else-if ladder.
struct CompiledProp
{
    enum class Kind : uint16_t
    {
        Unknown = 0,

        // Mana abilities
        HasManaAbility,
        CanProduceManaColor,
        HasAbility,
        CanProduceSameManaType,

        // Nested / player-spec / reference matchers
        IsTargeting,
        DamagedBy,
        AttachedToSelector,
        AttachedCards,
        ControlledByDamagers,
        ControlledByDamagedBySource,
        ControlledByPlayerSpec,
        OwnedByPlayerSpec,
        EnteredUnderPlayerSpec,
        AttackingPlayer,
        BlockPartners,
        Shares,

        // Board extremes / summaries
        PowerExtreme,
        ToughnessExtreme,
        LowestCMC,
        GreatestCreatureCMC,
        YardGreatestPower,
        GreatestRememberedCMC,
        MostProminentCreatureType,
        MostProminentColor,
        MostProminentCreatureTypeInLibrary,
        AllColors,

        // Exact boolean / state / combat / cast properties
        YouCtrl,
        OppCtrl,
        ActivePlayerCtrl,
        TriggeredDefenderCtrlOnly,
        Modified,
        YouOwn,
        OppOwn,
        OwnerDoesntControl,
        TargetedCard,
        IsSource,
        Other,
        Above,
        DirectlyAbove,
        InZoneStack,
        SourceAttachedTo,
        AttachedHere,
        Attached,
        FortifiedBy,
        CanEnchantSource,
        CanBeEnchantedBy,
        CanEnchantEquippedBy,
        EquippedByEnchanted,
        Tapped,
        DefenderCtrl,
        Attacking,
        BlockedThisCombat,
        Unblocked,
        Blocked,
        BlockingSource,
        BlockedBySource,
        BlockedThisTurn,
        TurnedFaceUpThisTurn,
        BlockedSinceUpkeep,
        BlockingRemembered,
        BlockedRemembered,
        BlockedByRemembered,
        DefenderCtrlForRemembered,
        BlockingTriggeredAttacker,
        AttackingYou,
        AttackingYouOrYourPW,
        AttackingYouOrYourPWLKI,
        BlockingYouCtrl,
        BlockingAttachedSource,
        IsGoaded,
        Enlisted,
        AttackersBandedWith,
        HadToAttackThisCombat,
        TriggeredAttackers,
        AttackedYouThisTurn,
        AttackingSame,
        AttackedBattleThisTurn,
        AttackingBattle,
        Blocking,
        AttackingAlone,
        BlockingAlone,
        IsCommander,
        ChosenType,
        IsNotChosenType,
        ChosenColor,
        NamedCard,
        ChosenCard,
        ChosenCtrl,
        DrawnThisTurn,
        Suspended,
        AdventureCard,
        ThisTurnEnteredYourHand,
        FirstTurnControlled,
        CameUnderControlSinceLastUpkeep,
        CastSaSource,
        CastSaSourceManaCost,
        AttackedThisTurn,
        AttackedLastTurn,
        FaceDown,
        IsRingbearer,
        DealtDamageMarked,
        DealtDamageToAny,
        WasDealtNonCombatDamage,
        DealtDamageByThisTurn,
        DealtDamageToYouThisTurn,
        DealtDamageToOppThisTurn,
        DealtCombatDamageByThisTurn,
        DealtCombatDamageToCreature,
        DealtCombatDamageToPlayer,
        DealtCombatDamageToYou,
        DealtCombatDamageToAny,
        Equipped,
        Enchanted,
        HasCounters,
        Paired,
        PairedWith,
        IsMonstrous,
        Teamwork,
        Bargained,
        Escaped,
        Surged,
        IsSolved,
        ExertedThisTurn,
        SecondSpellCastThisTurn,
        CrewedThisTurn,
        SaddledThisTurn,
        Harnessed,
        TributeDeclined,
        HasDevoured,
        FullyUnlocked,
        IsSuspected,
        Foretold,
        Prepared,
        TopLibrary,
        TopGraveyard,
        TopGraveyardCreature,
        BottomLibrary,
        BottomGraveyard,
        EquippedByTargeted,
        InZone,
        InZoneBattlefield,
        InRealZoneBattlefield,
        IsRemembered,
        TriggeredCards,
        TriggerObject,
        IsImprinted,
        ExiledWithSource,
        HauntedBy,
        ExiledByYou,
        SurveilledThisTurn,
        DoubleFaced,
        Transformed,
        NoAbilities,
        IsRenowned,
        MilledThisTurn,
        DiscardedThisTurn,
        Token,
        CopiedSpell,
        Kicked,
        KickedCount,
        Madness,
        PromisedGift,
        IsUnearthed,
        ThisTurnCast,
        Activated,
        Blitzed,
        Impended,
        Dashed,
        Warped,
        WebSlinged,
        ExtraCostRepeated,
        Evoked,
        WasCastFromZone,
        WasCast,
        WasCastByYou,
        HasXCost,
        ManaCostExactGeneric,
        Historic,
        Outlaw,
        Permanent,
        Party,
        HasABasicLandType,
        HasANonBasicLandType,
        CostsHybridMana,
        CostsPhyrexianMana,
        ManaCostPartialBlue,
        Adventure,

        // Parameterized matchers
        ControllerControls,
        EnteredThisTurn,
        CountersReceived,
        PowerVsToughness,
        ChosenMode,
        AttachedToType,
        AttackedThisCombatCount,
        ManaFrom,
        AltCostKind,
        TopGraveyardDepth,
        ZoneEdgeType,
        ManaSpent,
        Color,
        Numeric,
        Keyword,
        Counter,
        TypeWord,
        Named,
    };

    enum class CmpOp : uint8_t
    {
        EQ = 0,
        NE,
        GE,
        LE,
        LT,
        GT,
        Even,
        Odd,
        Modulo,
        ChosenEvenOdd,
    };

    enum class StatKind : uint8_t
    {
        None = 0,
        Cmc,
        Power,
        Toughness,
        BasePower,
        BaseToughness,
        BaseLoyalty,
        TotalPT,
        NumColors,
        NumTypes,
    };

    Kind kind = Kind::Unknown;
    CmpOp cmpOp = CmpOp::EQ;
    StatKind stat = StatKind::None;
    StatKind rhsStat = StatKind::None;
    uint8_t subKind = 0;
    uint8_t negated : 1 = 0;
    uint8_t hadLeadingBang : 1 = 0;
    uint8_t isX : 1 = 0;
    uint8_t isValidShareRef : 1 = 0;
    uint8_t isLibrary : 1 = 0;
    uint8_t isTop : 1 = 0;
    uint8_t isPlayerForm : 1 = 0;
    uint8_t greatest : 1 = 0;
    int value = 0;
    int value2 = 0;
    QString text;
    std::shared_ptr<const CompiledPropExtra> extra;
};

} // namespace detail

/// The words ValidSelector::parse() reads beyond the plain ones; each is off unless the caller can answer it.
struct ValidSelectorParseOptions
{
    bool allowX = false;
    bool allowY = false;
    bool allowCombatRefs = false;
    bool allowNamedVar = false;
    bool allowStackAbilityBase = false;
    bool allowAttackingRefs = false;
    /// `blocked[By]ValidThisTurn ParentTarget|Targeted`: only for a caller whose facts carry the resolve's targets.
    bool allowTargetRefs = false;
};

/**
 * Forge's `Valid...` card expressions, the subset the server understands: comma-separated
 * alternatives of `Base[.prop+prop...]`, e.g. `Creature`, `Artifact,Enchantment`,
 * `Permanent.nonLand+OppCtrl`. Numeric tests (powerGE3, toughnessLE2, cmcGE4), withFlying style keyword tests,
 * attacking, blocking, nonToken and IsCommander / IsNotCommander are understood, as is the board-relative
 * greatestPower (with the `ControlledBy` qualifiers). Anything else (colors, X) makes the selector unsupported, and
 * the ability stays manual.
 */
class ValidSelector
{
public:
    /// @p allowY also accepts `powerLTY`-style tests; other X readers compute SVar X only.
    /// @p allowCombatRefs accepts `blockingSource`, `blockedBySource`, `blockedBySourceLKI`,
    /// `blockingTriggeredAttacker`, `blockedThisTurn` and the `*Remembered` combat forms: only a caller whose facts
    /// come from a board that fills them (serverrules::fillCombatRelations) and that refuses an Unknown answer may pass
    /// it; everywhere else they stay unsupported, so the ability is reported manual.
    /// @p allowNamedVar also accepts a stat test against any SVar name (`cmcLEFoo`); xVar then names that SVar. Only a
    /// caller that evaluates xVar (not a hardcoded `X`) may pass it.
    /// @p allowStackAbilityBase accepts the `Ability`, `Activated` and `Triggered` bases (an ability token on a
    /// stack): only a caller that scans stack objects may pass it.
    /// @p allowAttackingRefs accepts only the attacking forms (`attackingYouOrYourPW`, `attacking <player spec>`)
    /// when @p allowCombatRefs is false: they read the attacker's recorded defender and the player it is judged
    /// for, which needs no combat entry of the source itself (a cost that sacrificed the source). The
    /// source-relative forms (`blockingSource`, `blockedBySource`, ...) still need @p allowCombatRefs.
    using ParseOptions = ValidSelectorParseOptions;
    static ValidSelector parse(const QString &text, const ParseOptions &options = {});

    /// parse() with X, Y and named SVar tests enabled, for a caller that evaluates xVar as an SVar of @p svars (X or
    /// any named SVar the count parser reads). A stat test against an SVar that is missing or unreadable lands in
    /// unsupported, so the caller gets a selector it may keep (to bind xVar later) only when the value is readable.
    /// @p allowCombatRefs and @p allowAttackingRefs as in parse().
    static ValidSelector parseWithSVars(const QString &text,
                                        const QMap<QString, QString> *svars,
                                        bool allowCombatRefs = false,
                                        bool allowAttackingRefs = false,
                                        bool allowTargetRefs = false);

    /// Unsupported parts of @p text for a caller that evaluates xVar as an SVar of @p svars (X or any named SVar the
    /// count parser reads). A stat test against an SVar that is missing or unreadable is reported as unsupported.
    /// @p allowCombatRefs and @p allowAttackingRefs as in parse().
    static QStringList unsupportedWithSVars(const QString &text,
                                            const QMap<QString, QString> *svars,
                                            bool allowCombatRefs = false,
                                            bool allowAttackingRefs = false,
                                            bool allowTargetRefs = false);

    /// A selector that names players rather than cards: a bare `You`, `Player` or `Opponent` (Forge's Affected$ of a
    /// static that changes what a player may do). Anything with properties, or any other word, is None.
    enum class PlayerWord
    {
        None,
        You,
        Player,
        Opponent,
    };
    static PlayerWord parsePlayerWord(const QString &text);

    /// A player word with the properties Forge writes after a dot or a plus: the base word (with `Player.Opponent` /
    /// `Player.Other` read as opponents) and `withMoreLandsThanYou`. A word with a property this does not know is
    /// unsupported, so a caller never silently ignores it.
    struct PlayerTerm
    {
        enum class Base
        {
            None,
            You,
            Player,
            Opponent,
        };
        Base base = Base::None;
        /// `withMoreLandsThanYou`: the player controls more lands than the source's controller.
        bool moreLandsThanYou = false;
        /// `withMostPermanentInPlay`: the player controls more permanents than each other player (a tie names
        /// nobody, like Forge's "more permanents than each other player").
        bool mostPermanents = false;

        [[nodiscard]] bool isSupported() const
        {
            return base != Base::None;
        }
        /// Whether the base word allows a player who is (@p isController) the source's controller.
        [[nodiscard]] bool allows(bool isController) const;
        /// The more-lands property against @p hasMoreLands (unset: the board can't be read). Yes without the property;
        /// Unknown never satisfies a restriction (a "can't" needs to be certain).
        [[nodiscard]] Match moreLands(std::optional<bool> hasMoreLands) const;
        /// The most-permanents property against @p hasMost (unset: the board can't be read). Yes without the
        /// property; Unknown never satisfies a restriction.
        [[nodiscard]] Match mostPermanentsMatch(std::optional<bool> hasMost) const;
    };
    static PlayerTerm parsePlayerTerm(const QString &text);

    [[nodiscard]] bool isSupported() const
    {
        return unsupported.isEmpty();
    }
    /// CONSERVATIVE REQUIREMENTS: the words every alternative requires (a positive base or property, never a
    /// negated or `non` one), so a card the selector matches has all of them. Empty when an alternative requires
    /// nothing this can name, or when the alternatives require different words. A caller asking "can this only
    /// match X?" compares these lists; a missing word answers no, never a wrong yes.
    [[nodiscard]] QStringList requiredWords() const;
    /// Every alternative asks for the source itself (`Card.Self`, `Card.ChosenModeTemur+Self`), so any other card is a
    /// firm No whatever its facts are. False for a selector without alternatives.
    [[nodiscard]] bool namesOnlySource() const;
    /// Every alternative asks for another `ChosenMode<Name>` than @p mode, the mode chosen for the source (empty:
    /// none), so with that source every card is a firm No whatever its facts are. False when any alternative has no
    /// such test.
    [[nodiscard]] bool ruledOutByChosenMode(const QString &mode) const;
    /// True when the selector uses an `X` numeric comparison (`cmcLEX`, `powerGEX`, ...).
    [[nodiscard]] bool usesX() const
    {
        return hasX;
    }
    /// Whether the `X` test reads the number an Effect stamped with `SetChosenNumber$` (`cmcEQChosen`, or `powerLEX`
    /// with `X:Count$ChosenNumber`): the caller binds it with bindX(). @p svars is the face holding the line.
    [[nodiscard]] bool readsChosenNumber(const QMap<QString, QString> &svars) const;
    /// The SVar a dynamic numeric test names ("X", "Y" or, with allowNamedVar, any SVar; empty without
    /// one).
    QString xVar;
    /// Parts the server can't evaluate, e.g. `cmcLE3`.
    QStringList unsupported;
    /// The selector text as parsed (names the selector when matches() answers Unknown).
    QString source;
    /// The selector reads the defending player (`DefenderCtrl`), so it can only be answered per attack.
    [[nodiscard]] bool usesDefender() const
    {
        return source.contains(QLatin1String("DefenderCtrl"));
    }
    /// The selector reads this turn's damage history (`DamagedBy`), so the caller has to fill
    /// CardFacts::damagedBySources (serverrules::fillDamagedByFacts) before matching.
    [[nodiscard]] bool readsDamagedBy() const
    {
        return source.contains(QLatin1String("DamagedBy"));
    }
    /// The selector reads the haunt link (`HauntedBy`), so the caller has to fill
    /// CardFacts::hauntedBySource (the trigger offer reads the game's haunt links) before matching.
    [[nodiscard]] bool readsHauntedBy() const
    {
        return source.contains(QLatin1String("HauntedBy"));
    }
    /// The nested `Valid <selector>` references the shares-with tests name (e.g.
    /// "Valid Creature.YouCtrl"), so a caller can fill CardFacts::selectorRefs for each of them.
    [[nodiscard]] QStringList shareValidRefs() const;

    [[nodiscard]] Match matches(const CardFacts &card) const;

    /// The keyword names the selector tests with `withX` / `withoutX` (each once).
    [[nodiscard]] QStringList keywordsRead() const;

    /// A property that holds for a player as it does for any card of the other kind (`!Dinosaur`, `nonCreature`,
    /// `!EnchantedBy`): the one `Any.<props>` of a `ValidTgts$` may keep the players for.
    [[nodiscard]] static bool isPlayerNeutralProp(const QString &prop);

    /// A copy whose own terms lose their precompiled nested selectors, so matching parses their text each time. Only
    /// this top level is stripped: a selector nested inside a property keeps its own precompiled form. Lets a test
    /// compare the precompiled path with the text-parsing one.
    [[nodiscard]] ValidSelector withoutPrecompiledNested() const;
    /// The texts of the nested selectors precompiled on this selector's terms, for a test to check that each is the
    /// exact text matching will look up.
    [[nodiscard]] QStringList precompiledNestedTexts() const;

    /// The value of `X` for `cmcLEX` style tests, worked out by the resolver from the ability's SVar. Used
    /// when the card's own facts carry no xValue; without either, an X test answers Unknown.
    void bindX(int value)
    {
        boundX = value;
    }

private:
    struct Term
    {
        QString base;
        QList<detail::CompiledProp> compiledProps;
        /// The base names a stack ability (`Ability`, `Activated`, `Triggered`), accepted only for a
        /// ValidStack-style caller.
        bool stackAbility = false;
    };
    QList<Term> alternatives;
    QStringList required; ///< precomputed by parse() for requiredWords()
    bool hasX = false;
    std::optional<int> boundX;

    static Match matchTerm(const Term &term, const CardFacts &card, const std::optional<int> &boundX);
};

/// The selector a keyword's quality word names (`Hexproof:Black`, `Hexproof:Instant`): a bare colour word (or its
/// `non`/`Colorless`/`MonoColor` kin) is the card's colour property (`Card.Black`), anything else is read as written.
ValidSelector keywordQualitySelector(const QString &quality);

/// The permanent card types (CR 110.4, 205.2a): the card types a permanent can have. Kindred is a card type but not
/// one of these; an instant or sorcery card is not a permanent.
const QStringList &permanentTypeWords();

/// CR 205.3d: true when @p word is one of the official creature subtypes (Elf, Human, ...), so a board read can
/// count the most prominent creature type.
bool isCreatureTypeWord(const QString &word);

} // namespace rules

#endif
