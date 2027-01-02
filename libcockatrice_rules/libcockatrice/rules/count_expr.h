// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_COUNT_EXPR_H
#define COCKATRICE_RULES_COUNT_EXPR_H

#include "mana_provenance.h"
#include "turn_history.h"
#include "valid_selector.h"

#include <QList>
#include <QMap>
#include <QString>
#include <QStringList>
#include <functional>
#include <memory>
#include <optional>

namespace rules
{

class BoardOverlay;

/// The public numbers of one player, for counts that compare players (`PlayerCountOpponents$HighestCardsInHand`).
struct PlayerStats
{
    bool you = false;        ///< the source's controller
    std::optional<int> life; ///< unset when the player has no life total
    int hand = 0;
    int graveyard = 0;
    int library = 0;
    QMap<QString, int> counters; ///< player counters by lower-case kind (poison, energy, experience, ticket)
    int id = -1; ///< the server's player id, so a `PlayerCount<set>$` set names the same player (last, so the existing
                 ///< positional initializations keep their meaning)
    bool monarch = false;    ///< this player is the monarch (`PlayerCountPlayers$HasPropertyisMonarch`)
    bool initiative = false; ///< this player has the initiative (`PlayerCountPlayers$HasPropertyhasInitiative`)
};

/**
 * What a count can see, seen from one source (docs/forge-rules.md, step 6). "You" is the source's
 * controller. The server fills it per source, because CardFacts::isSource differs for each.
 */
struct BoardView
{
    QList<CardFacts> battlefield; ///< every permanent; face-down ones carry no types
    /// greatestPower / leastPower: the creature powers of `battlefield`, shared by every card in the lists (so a
    /// selector compared against the board answers from any of them).
    PowerExtremes powerExtremes;
    /// MostProminentColor: the most common colours of `battlefield`, shared by every card in the lists like
    /// powerExtremes.
    BoardSummary boardSummary;
    /// Shared handle holding both powerExtremes and boardSummary for CardFacts::boardRead.
    detail::ColdPtr<BoardReadFacts> boardRead;
    QList<CardFacts> yourGraveyard;
    QList<CardFacts> oppGraveyards; ///< every opponent's graveyard together
    /// Every card in every player's command zone (`Count$ValidCommand`), a public zone; only meaningful when
    /// commandKnown, which the server sets once it lists them.
    QList<CardFacts> commandZone;
    bool commandKnown = false;
    /// The viewer's commanders that no other list holds (the ones in their hand or library), for a count limited
    /// to commanders they own: a static board does not list those zones card by card, but their owner knows where
    /// their commanders are. Only meaningful when ownedCommandersKnown, which the server sets when it listed them
    /// all; a board that lists the hand and library itself leaves this empty.
    QList<CardFacts> ownedCommanders;
    bool ownedCommandersKnown = false;
    /// Cards on the stack, every player's stack objects together (`Count$ValidStack <selector>`); the resolving
    /// spell itself is one of them.
    QList<CardFacts> stackCards;
    /// Cards in exile (`Count$ValidExile`); only meaningful when exileKnown, which the server sets once it lists them.
    QList<CardFacts> yourExile;
    QList<CardFacts> oppExiles; ///< every opponent's exile together
    bool exileKnown = false;
    /// The power of the effect's one targeted card, for `Targeted$CardPower`; unset when there is no card target
    /// or its power isn't known.
    std::optional<int> targetPower;
    /// The power of the card an earlier targeted link of the chain chose (`ParentTargeted$CardPower`); unset when none.
    std::optional<int> parentTargetPower;
    /// The effect's source card's power and toughness (`Count$CardPower`, `Count$CardToughness`); unset when
    /// there is no source or its value isn't known.
    std::optional<int> sourcePower;
    std::optional<int> sourceToughness;
    /// The caster's life total (`Count$YourLifeTotal`); unset when the server doesn't know it.
    std::optional<int> yourLife;
    /// The life total each player started the game with (`Count$YourStartingLife`); unset when the server did not fill
    /// it.
    std::optional<int> startingLife;
    /// Whether the caster took the first turn (`Count$StartingPlayer.A.B`); unset until the first turn has begun.
    std::optional<bool> startingPlayer;
    /// The turns the caster has taken, the current one included (`Count$YourTurns`); unset when the server didn't fill
    /// it.
    std::optional<int> yourTurns;
    /// Whether it is night (CR 730, `Count$Night.A.B`); unset when day/night isn't tracked here.
    std::optional<bool> isNight;
    /// Whether the caster's enduring story is latched (Storied, `Condition$ EnduringStory`): set once they controlled
    /// three or more artifacts, legendaries and/or Sagas. Unset when the server doesn't track it (a restored game).
    std::optional<bool> enduringStoryLatched;
    /// Whether the current turn is an extra turn (`Condition$ ExtraTurn`); unset where no game runs.
    std::optional<bool> isExtraTurn;
    /// Whether it is the caster's own main phase (`Count$InOwnMainPhase.A.B`); unset without a running game.
    std::optional<bool> inOwnMainPhase;
    /// `Count$Random.A.B`: rolls a number in [A,B] with the game's RNG when the amount is read. Unset where no game
    /// runs, so the amount stays manual.
    std::function<int(int, int)> randomBetween;
    /// The X paid for the spell or ability being resolved (`Count$xPaid`); unset when the server didn't charge it
    /// (a manual cast), so the amount stays manual.
    std::optional<int> xPaid;
    /// The creatures tapped to convoke the spell (`Convoked$Amount`); unset when the server didn't charge it.
    std::optional<int> convoked;
    /// `SVar$CostCountersRemoved`: the counters an ability's `SubCounter<All/TYPE>` cost took off its source, recorded
    /// when the server paid that cost; unset after a hand payment, so the amount stays manual.
    std::optional<int> costCountersRemoved;
    /// `Count$ChosenNumber`: the number an earlier ChooseNumber link of this resolve picked; unset when none ran, so
    /// the amount stays manual.
    std::optional<int> chosenNumber;
    /// How many times the spell being resolved was kicked (`Count$Kicked.A.B`, `Count$TimesKicked`); unset when the
    /// server did not record it (a manual cast), so the amount stays manual.
    std::optional<int> timesKicked;
    /// How many times the spell being resolved had its repeated additional cost paid
    /// (`Count$TimesCostRepeated`). Not a kick count; unset when the server did not record it (a manual cast).
    std::optional<int> timesCostRepeated;
    /// `Count$AnnouncedNumber.<i>`: the counts the caster announced while casting, in question order; an index past the
    /// end (not asked, or a manual cast) is unknown, so the amount stays manual.
    QList<int> announcedCounts;
    /// The cards merged into the source permanent (`Count$TimesMutated`, CR 702.140); unset when the
    /// source isn't a known permanent, so the amount stays manual.
    std::optional<int> timesMutated;
    /// Whether the spell being resolved had its optional additional cost paid
    /// (`Count$OptionalGenericCostPaid.A.B`); unset when nobody has said, so the amount stays manual.
    std::optional<bool> optionalCostPaid;
    /// Whether the bargain additional cost was paid for the spell being resolved
    /// (`Count$Bargained.A.B`, `Condition$ Bargain`); unset when the server has no answer, so it stays manual.
    std::optional<bool> bargained;
    /// Whether the spell being resolved was cast from exile after being foretold
    /// (`Condition$ Foretold`, CR 702.143); unset when the server has no record, so it stays manual.
    std::optional<bool> foretold;
    /// Whether the spell being resolved was cast for an alternative cost (`Count$AltCost.A.B`: A if so, else B);
    /// unset when the server did not charge the cost (a manual cast), so the amount stays manual.
    std::optional<bool> altCostPaid;
    /// Whether the spell being resolved was cast for its madness cost (`Count$Madness.A.B`: A if so, else B); unset
    /// when the server did not record the cast (a permanent that has left the stack, a manual cast).
    std::optional<bool> madnessCast;
    /// `Count$Devotion.Chosen`: the one colour letter (`WUBRG`) the source permanent chose; empty when not chosen yet,
    /// so the amount stays unknown.
    QString chosenColor;
    /// The mana spent to cast the spell or permanent being resolved, one count per type in `WUBRGC` order
    /// (`Count$Converge`, `Count$CastTotalManaSpent`, the etbCounter `Adamant$` condition); unset when the server did
    /// not charge the cost (a manual cast), so the amount stays manual. All zero for a permanent that was not cast.
    std::optional<QList<int>> manaSpent;
    /// `Count$xColorPaid <C>`: how much of X was paid with each type of mana (`WUBRGC` order). Set only when the
    /// server could settle the split from the mana spent and the printed cost; unset keeps the amount manual.
    std::optional<QList<int>> xColorPaid;
    /// The mana spent on the spell or permanent being resolved, by where it came from
    /// (`Count$CastTotalManaSpent Snow`); unset when the server has no record, so the amount stays manual.
    std::optional<SpentProvenance> spentFrom;
    /// The total mana spent to cast the spell that set a SpellCast trigger off (`TriggeredCard$CastTotalManaSpent`);
    /// unset when the server cannot read it (a manual cast, or the spell has left the stack), so the amount stays
    /// manual.
    std::optional<int> triggeredSpellManaSpent;
    /// The number of colours of mana spent on the spell that set a SpellCast trigger off
    /// (`TriggeredCard$Converge`, as Converge counts them); unset when the server cannot read the cast.
    std::optional<int> triggeredSpellManaColors;
    /// How many times the replicate cost was paid on the spell that set a SpellCast trigger off
    /// (`TriggeredCard$TimesReplicated`); unset when the server has no record (a manual cast).
    std::optional<int> triggeredSpellReplicated;
    /// CASUALTY: whether the additional cost was paid on the spell that set a SpellCast trigger off (1 or 0); unset for
    /// a manual cast.
    std::optional<int> triggeredSpellBargained;
    /// Times the kicker was paid on the spell that set a SpellCast trigger off (`TriggeredCard$TimesKicked`); unset
    /// when the server has no record (a manual cast).
    std::optional<int> triggeredSpellKicked;
    /// Whether the spell or permanent being resolved was cast from its owner's hand
    /// (`Count$wasCastFromYourHandByYou.A.B`: A if so, else B); unset when the server doesn't know (a stack object it
    /// has no cast record for).
    std::optional<bool> castFromHand;
    /// Whether it was cast from a graveyard (`Count$wasCastFromGraveyard.A.B`); unset like castFromHand.
    std::optional<bool> castFromGraveyard;
    /// Cast from exile (`Count$wasCastFromExile.A.B`), from the controller's library
    /// (`Count$wasCastFromYourLibrary.A.B`), and cast during its controller's own main phase
    /// (`Count$IfCastInOwnMainPhase.A.B`); unset like castFromHand.
    std::optional<bool> castFromExile;
    std::optional<bool> castFromLibrary;
    std::optional<bool> castInOwnMainPhase;
    /// How often the controller has cast their commanders from the command zone this game
    /// (`Count$TotalCommanderCastFromCommandZone`), read from the commander tax counters; unset when one is missing.
    std::optional<int> commanderCasts;
    /// `TriggeredCard$CommanderCastFromCommandZone`: the casts of the one commander a SpellCast trigger is about.
    std::optional<int> triggeredCommanderCasts;
    /// `Count$YouCastThisGame`: the spells the viewer has cast this game, this one excluded; unset when unknown.
    std::optional<int> spellsCastThisGame;
    /// Whether the gift was promised for the spell being resolved (`Count$PromisedGift.A.B`: A if promised, else B).
    std::optional<bool> giftPromised;
    /// Mana value of the triggering spell/card carried by an ImmediateTrigger (`TriggerRemembered$CardManaCost`).
    std::optional<int> triggerRememberedCmc;
    /// The cards a reflexive trigger carried, as facts (`TriggerRemembered$CardPower`, `$CardToughness`, `$Amount`);
    /// unset outside such a trigger, so those amounts stay manual.
    std::optional<QList<CardFacts>> triggerRememberedCards;
    /// Whether it is the controller's turn (`Condition$ PlayerTurn`); unset when the server did not say.
    std::optional<bool> yourTurn;
    /// The phase the game is in now, as an index into the game's phase list (0 Untap .. 10 End/Cleanup, the order
    /// of libcockatrice_game's `Phases::phases`); read by `Phases$` on a static. Unset when the server did not say.
    std::optional<int> currentPhase;
    /// The life gained or lost in the LifeGained / LifeLost event (`TriggerCount$LifeAmount`); unset outside those
    /// triggers.
    std::optional<int> triggerLifeAmount;
    /// The damage a DamageDone trigger's event dealt (`TriggerCount$DamageAmount`); unset outside those triggers.
    std::optional<int> triggerDamageAmount;
    /// `TriggerCount$Amount`: the counters a CounterAddedOnce event put on, the N of a BecomeMonstrous one, or the
    /// cards a ChangesZoneAll trigger matched; unset outside those triggers.
    std::optional<int> triggerAmount;
    /// `TriggerCount$ScryBottom`: the cards a Scry trigger put on the bottom of the library; unset outside those.
    std::optional<int> triggerScryBottom;
    /// `TriggerCountMax$Result`: the highest result (die plus modifier, CR 706.2) among the dice of the roll a die
    /// trigger is about; unset outside those triggers.
    std::optional<int> triggerRollHighest;
    /// `Count$ResolvedThisTurn`: which resolution of this ability of this permanent it is this turn (1 = the first);
    /// unset for a spell, a non-printed offer (granted, effect, Saga, Ward, etc.) and a trigger with no source
    /// permanent.
    std::optional<int> resolvedThisTurn;
    /// The spells cast this turn, by every player, before the spell a SpellCast trigger is about, counted
    /// when that spell was cast (`TriggerCount$CurrentStormCount`); unset outside those triggers.
    std::optional<int> triggerStormCount;
    /// The attackers an AttackersDeclared trigger matched (`TriggerObjectsAttackers$Amount`); unset outside those
    /// triggers.
    std::optional<int> triggerAttackerCount;
    /// The attackers an AttackersDeclared trigger's declaration named, as the watcher's counts see them
    /// (`TriggerObjectsAttackers$Valid <selector>`); unset outside those triggers.
    std::optional<QList<CardFacts>> triggeredAttackers;
    /// Only the attackers an AttackersDeclared trigger's ValidAttackers$ (and AttackedTarget$) matched
    /// (`TriggerObjectsAttackers$CardPower`, `$GreatestCardPower`); unset outside those triggers.
    std::optional<QList<CardFacts>> triggeredMatchedAttackers;
    /// The distinct players an AttackersDeclared trigger's controller attacked
    /// (`PlayerCountPropertyYou$OpponentsAttackedThisCombat`); unset outside those triggers.
    std::optional<int> triggerOpponentsAttackedCount;
    /// The opponents who voted for no choice the trigger's controller voted for, in the vote a Vote trigger is about
    /// (`TriggeredPlayersOpponentVotedDiff$Amount`); unset outside those triggers.
    std::optional<int> triggerVotedDiffCount;
    /// The players a damage batch's trigger recorded as damaged (`TriggeredPlayersTargets$Amount`); unset elsewhere.
    std::optional<int> triggerTargetPlayersCount;
    /// The permanent that set an Entered trigger off, while it is on a battlefield (`TriggeredCard$CardPower`,
    /// `CardToughness`, `CardManaCost`); unset when the trigger has none or it has since left.
    std::optional<CardFacts> triggeredCard;
    /// The identity of that card (only compared), for the damage record counts that read it after it left
    /// (`TriggeredCard$TotalDamageThisTurn`); unset when the event carried no card.
    std::optional<quintptr> triggeredCardIdentity;
    /// The attacking creature of an attack or block trigger, read live while it is still on a
    /// battlefield (`TriggeredAttacker$CardPower`, `CardToughness`, `CardManaCost`; TriggerEventRecord::attackerPtr());
    /// unset when the trigger has none or it has since left.
    std::optional<CardFacts> triggeredAttacker;
    /// The permanent the source (an Aura or Equipment) is attached to (`Enchanted$CardPower`, `CardToughness`,
    /// `CardManaCost`, the same for `Equipped$`; EffectPlanContext::sourcePermanent's getParentCard()); unset when
    /// the source isn't attached to anything.
    std::optional<CardFacts> attachedHostCard;
    /// The card a granted ability was printed on (`OriginalHost$CardPower`, `$CardCounters.ALL`), read from
    /// the resolving ability token's grantor; unset when the ability was printed or the grantor is gone.
    std::optional<CardFacts> originalHostCard;
    /// The cards an earlier link of this resolve remembered (`Remembered$Amount`, `Remembered$CardPower`,
    /// `Count$RememberedSize`); unset when no earlier link produced a remembering, so the amount stays manual.
    std::optional<QList<CardFacts>> remembered;
    /// Explicit remembered count (e.g. `MoveCounter | RememberPut$ True` remembering how many counters moved);
    /// overrides `remembered->size()` for `Remembered$Amount` when set.
    std::optional<int> rememberedAmount;
    /// `Count$AFLifeLost`: the life an earlier LoseLife link of this resolve actually took; unset when none ran.
    std::optional<int> lifeLost;
    /// The remembered players that belong to @ref remembered: Forge keeps cards and players in one remembered
    /// set, and `Count$RememberedSize` counts both (Mind Bomb subtracts the iteration player it knows is in the
    /// set). `Remembered$Amount` stays cards-only. Set with @ref remembered; unset when the list is.
    std::optional<int> rememberedPlayerCount;
    /// The cards imprinted on the source permanent (`Count$ImprintedSize`, `Imprinted$CardManaCost`), as facts; unset
    /// when the server didn't say, so the amount stays manual. An empty list means nothing is imprinted.
    std::optional<QList<CardFacts>> imprinted;
    /// The cards exiled with the source (`ExiledWith$Amount`, `ExiledWith$CardManaCost`), as facts; unset when the
    /// server has no record of them, so the amount stays manual.
    std::optional<QList<CardFacts>> exiledWith;
    /// The caster's current mana pool, one count per type in `WUBRGC` order (`Count$ManaPool:All`,
    /// `Count$ManaPool:green`); unset when the server does not read it.
    std::optional<QList<int>> manaPool;
    /// Whether the spell being resolved was cast using teamwork (`Count$Teamwork.A.B`); unset when the server did not
    /// see the cast, so the amount stays manual.
    std::optional<bool> teamwork;
    /// The cards the ability's own cost sacrificed, discarded or exiled from a graveyard
    /// (`Sacrificed$CardPower`, `Discarded$CardManaCost`, `Exiled$CardManaCost`), as they were when the cost was
    /// paid; unset when the server did not pay that cost.
    std::optional<QList<CardFacts>> paidSacrificed;
    std::optional<QList<CardFacts>> paidDiscarded;
    std::optional<QList<CardFacts>> paidExiled;
    /// The creatures a `tapXType` cost tapped (`Tapped$CardPower`), as they were when tapped; unset when the server
    /// did not pay that cost.
    std::optional<QList<CardFacts>> paidTapped;
    /// The creatures the source permanent devoured as it entered (`Count$Devoured <valid>`), as they were; unset when
    /// the server did not say, so the amount stays manual. An empty list means it devoured nothing.
    std::optional<QList<CardFacts>> devoured;
    /// The number of different names among the unlocked doors of the Rooms you control
    /// (`Count$DistinctUnlockedDoors`); unset when the server did not read them.
    std::optional<int> distinctUnlockedDoors;
    /// The effect's targeted card as facts (`Targeted$CardToughness`, `Targeted$CardManaCost`); unset when there is
    /// no card target.
    std::optional<CardFacts> targetedCard;
    /// The damage the effect's targeted card was dealt this turn (`Targeted$TotalDamageReceivedThisTurn`); unset when
    /// the game keeps no turn history, so the amount stays manual.
    std::optional<int> targetedDamageReceivedThisTurn;
    /// The cards a ChooseCard link of this resolve chose, or the ones the source permanent keeps from an earlier
    /// resolve (`ChosenCard$CardPower`), as the server's Defined$ ChosenCard reader names them; unset when that
    /// reader refused, so the amount stays manual. An empty list means nothing was chosen.
    std::optional<QList<CardFacts>> chosenCards;
    /// The cards an earlier link of this resolve revealed (`Revealed$CardPower`, `RevealedCards$CardPower`, after a
    /// RememberRevealed$ search or reveal); unset when nothing was revealed, so the amount stays manual.
    std::optional<QList<CardFacts>> revealedCards;
    /// The counters of the controller of the effect's targeted card (`TargetedController$Counters.Poison`), by
    /// lower-case kind; empty without a card target.
    QMap<QString, int> targetedControllerCounters;
    /// The cards in the targeted card's controller's graveyard (`TargetedController$LandsInGraveyard`); unset when
    /// the server did not read that player's graveyard.
    std::optional<QList<CardFacts>> targetedControllerGraveyardCards;
    /// That player's speed (`TargetedController$Speed`); unset when the game does not track it.
    std::optional<int> targetedControllerSpeed;
    /// The highest speed among the players other than the targeted card's controller
    /// (`PlayerCountDefinedNonTargetedController$HighestSpeed`); unset when the game does not track speed.
    std::optional<int> nonTargetedControllerHighestSpeed;
    /// The card the previous link of the chain targeted (`ParentTargeted$CardManaCost`), as it was when planned; unset
    /// when no earlier link had a card target.
    std::optional<CardFacts> parentTargetedCard;
    /// A link without a target of its own reads the chain's one earlier card target: `chainTargetsKnown` says the
    /// server split it, `spellTargetedCard` is that target when it was a spell on the stack (`SpellTargeted$...`),
    /// and `targetedCard` is it when it was a permanent (`Targeted$...`); the other list is empty.
    bool chainTargetsKnown = false;
    std::optional<CardFacts> spellTargetedCard;
    /// `TargetedByTarget$`: the cards the chain's targeted spell itself targets; unset when not read.
    std::optional<QList<CardFacts>> targetedByTargetCards;
    /// Counters on the source card by Forge name (`Count$CardCounters.P1P1`); unset when the source isn't known.
    std::optional<QMap<QString, int>> sourceCounters;
    /// The dice results stored on the source card (`StoreResults$ True`; `Count$MaxSameStoredRolls`); unset when the
    /// source isn't known, empty when it holds none.
    std::optional<QList<int>> sourceStoredRolls;
    /// The source card as facts (`Count$CardNumColors`, `Count$ChromaSource.<Color>`); unset when the source isn't
    /// known. For a per-affected-card amount (`AddPower$ AffectedX`) the "source" is the affected card.
    std::optional<CardFacts> sourceCard;
    /// The number of players in the game and of the caster's opponents (`PlayerCountPlayers$Amount`,
    /// `PlayerCountOpponents$Amount`); unset when the server didn't fill them.
    std::optional<int> playerCount;
    std::optional<int> opponentCount;
    /// Every player's public numbers (`Count$YourCountersEnergy`, `PlayerCountOpponents$LowestLifeTotal`, ...); empty
    /// when the server didn't fill them.
    QList<PlayerStats> playerStats;
    /// The player sets a `PlayerCount<set>$` operand names, as the server knows them: unset when it cannot say (the
    /// amount stays manual), empty when the set really is empty.
    std::optional<QList<int>> rememberedPlayerIds; ///< `Remembered`: the players an earlier link remembered
    /// for each remembered card that is in a hand, the player id of that hand
    /// (`ValidHand Card.IsRemembered+RememberedPlayerCtrl`); unset when no earlier link's memory is known.
    std::optional<QList<int>> rememberedHandOwnerIds;
    /// `PlayerCountRememberedController`: the controllers of the cards an earlier link remembered; unset when unread.
    std::optional<QList<int>> rememberedControllerIds;
    /// `PlayerCountDefinedRememberedOwner`: the owners of the cards an earlier link remembered; unset when unread.
    std::optional<QList<int>> rememberedOwnerIds;
    /// The player an earlier `ChoosePlayer` link picked (`ChosenCtrl` hand counts); unset when none did, so the
    /// amount stays manual.
    std::optional<int> chosenPlayerId;
    bool chosenPlayerLeft = false; ///< that player is no longer in the game, so they have no cards to count
    /// When true and `chosenPlayerId` is set, graveyard scans stamp `chosenPlayerKnown`/`controlledByChosenPlayer`
    /// from each card's `ownerId` (a card in a graveyard belongs to its owner) without detaching graveyard lists.
    bool chosenPlayerMarksGraveyards = false;
    /// When set, battlefield scans stamp `defenderKnown`/`defenderCtrl` from `battlefieldControllers` without
    /// detaching `battlefield`.
    std::optional<int> defenderPlayerId;
    std::optional<QList<int>> registeredPlayerIds;   ///< `Registered{Players,Opponents}`, `DefinedRegistered`
    std::optional<QList<int>> lostPlayerIds;         ///< `HasLost`: the players who lost the game
    std::optional<QList<int>> nonTriggeredTargetIds; ///< `DefinedNonTriggeredTarget`: every player but the trigger's
                                                     ///< target
    /// `DefinedTriggeredAttackedTargetAndYou`: every player the attack declaration attacked; the set evaluator adds
    /// you. Unset when the board cannot say who they were (the amount stays manual).
    std::optional<QList<int>> attackedPlayerIds;
    std::optional<int> triggeredAttackedTargetId; ///< `DefinedTriggeredAttackedTarget`: the attacked player
    /// `ControlledBy TriggeredAttackingPlayer` in a gate count: the controller of the attackers the declaration made.
    std::optional<int> triggeredAttackerControllerId;
    std::optional<int> triggeredCardOwnerId;        ///< `DefinedTriggeredCardOwner`: the triggering card's owner
    std::optional<int> triggeredSourceControllerId; ///< `DefinedTriggeredSourceController`: the damage source's
                                                    ///< controller
    /// The player a per-player condition is about (in `PlayerCountOpponents$ConditionLTZ LifeTotal`, Z reads it as
    /// `DefinedPlayer.PlayerUID_RelativePlayerUID`); -1 outside such a condition.
    int relativePlayerId = -1;
    /// Whether you are the monarch (`Count$Monarch.A.B`); unset when the game does not track it.
    std::optional<bool> youAreMonarch;
    /// Whether you have the initiative (`Count$Initiative.A.B`); unset when the game does not track it.
    std::optional<bool> youHaveInitiative;
    /// Whether you have the city's blessing (`Condition$ Blessing`, `Count$Blessing.A.B`); unset when not tracked.
    std::optional<bool> youHaveCitysBlessing;
    /// Your speed, 0..4 (`Count$YourSpeed`, `Condition$ MaxSpeed`); unset when the game does not track it.
    std::optional<int> yourSpeed;
    /// How many times the Ring has tempted you (`PlayerCountPropertyYou$RingTemptedYou`: its level, 0..4); unset when
    /// the game does not track it.
    std::optional<int> yourRingLevel;
    /// Names of dungeons this player has completed (CR 704.5t, `DungeonsCompleted$Amount` / `$DifferentCardNames` /
    /// `$Valid Card.named...`); unset when the server does not track it.
    std::optional<QStringList> completedDungeons;
    /// The most cards any one player discarded in an earlier `RememberDiscarded$ True` Discard of this resolve
    /// (`PlayerCountPlayers$HighestValid... Card.IsRemembered+YouOwn`); unset when none ran, so the amount stays
    /// manual.
    std::optional<int> highestDiscarded;
    /// The most cards any one player has in their graveyard (`PlayerCountPlayers$HighestValidGraveyard Card.YouOwn`);
    /// unset when the server didn't fill it.
    std::optional<int> highestGraveyard;
    /// The hand size of the effect's targeted player (`TargetedPlayer$CardsInHand`); unset without a player target.
    std::optional<int> targetPlayerHand;
    /// The library and graveyard sizes of the effect's targeted player (`TargetedPlayer$CardsInLibrary`,
    /// `TargetedPlayer$CardsInGraveyard`); unset without a player target.
    std::optional<int> targetPlayerLibrary;
    std::optional<int> targetPlayerGraveyard;
    /// The hand, library and graveyard sizes of the controller of the effect's targeted card
    /// (`TargetedController$CardsInHand`, `$CardsInLibrary`, `$CardsInGraveyard`); unset without a card target.
    std::optional<int> targetedControllerHand;
    std::optional<int> targetedControllerLibrary;
    std::optional<int> targetedControllerGraveyard;
    /// The targeted player's life total (`TargetedPlayer$LifeTotal`), id (`TargetedPlayer$LifeLostThisTurn`,
    /// `$Valid <selector>`) and graveyard cards (`$ValidGraveyard`); unset without a player target.
    std::optional<int> targetPlayerLife;
    std::optional<int> targetPlayerId;
    std::optional<QList<CardFacts>> targetPlayerGraveyardCards;
    /// The targeted player's cards discarded this turn (`TargetedPlayer$CardsDiscardedThisTurn`); unset without a
    /// player target or turn history.
    std::optional<int> targetPlayerDiscarded;
    /// The targeted player's counters by lower-case kind (`TargetedPlayer$Counters.Poison`); empty without a target.
    QMap<QString, int> targetPlayerCounters;
    /// The targeted player's commander casts this game (`TargetedPlayer$TotalCommanderCastFromCommandZone`); unset
    /// when a commander's tax counter is missing.
    std::optional<int> targetPlayerCommanderCasts;
    /// The hand size of the player the trigger's attacker was attacking (`TriggeredDefendingPlayer$CardsInHand`);
    /// unset outside an attack trigger.
    std::optional<int> defendingPlayerHand;
    /// The card objects of the trigger that set the source off, for `Count$Triggered<Object>$<prop>`; unset when the
    /// event had none of that kind, so the amount stays manual.
    std::optional<CardFacts> triggeredBlocker;             ///< TriggeredBlocker$...
    std::optional<CardFacts> triggeredSource;              ///< TriggeredSource$...
    std::optional<QList<CardFacts>> triggeredObjectsCards; ///< TriggerObjectsCards$...
    /// The triggering spell ability's targets (`TriggerObjectsSpellAbilityTargets$Valid <selector>`), read from its
    /// arrows on the stack; unset when the server could not read them, so the amount stays manual.
    std::optional<QList<CardFacts>> triggeredSpellAbilityTargets;
    /// One player the trigger names and their public numbers, for `Triggered<Object>$<prop>`; unset when the
    /// trigger has no such player.
    struct TriggeredPlayerView
    {
        int id = -1;
        std::optional<int> life;
        int hand = 0;
        int library = 0;
        int graveyard = 0;
        QMap<QString, int> counters;
    };
    std::optional<TriggeredPlayerView> triggeredDefender;     ///< TriggeredDefendingPlayer$...
    std::optional<TriggeredPlayerView> triggeredTargetPlayer; ///< TriggeredTarget$... when the damage went to a player
    std::optional<TriggeredPlayerView> triggeredActivator;    ///< TriggeredActivator$...
    std::optional<TriggeredPlayerView> triggeredCardController; ///< TriggeredCardController$...
    /// The hand size and life total of the player whose phase began (`TriggeredPlayer$CardsInHand`, `$LifeTotal`);
    /// unset outside a Phase trigger's gate.
    std::optional<int> triggeredPlayerHand;
    /// That player's id, for the counts of their permanents and spells (`ControlledBy TriggeredPlayer`,
    /// `TriggeredPlayer$DomainPlayer`, `PlayerCountDefinedNonTriggeredPlayer$HighestValid`); unset when the server
    /// doesn't say.
    std::optional<int> triggeredPlayerId;
    std::optional<int> triggeredPlayerLife;
    /// The hand size and life total of the player a DamageDone trigger's damage went to (`TriggeredTarget$CardsInHand`,
    /// `$LifeTotal`); unset when the damage went to a permanent or the trigger has no such target.
    std::optional<int> triggeredTargetHand;
    std::optional<int> triggeredTargetLife;
    /// What happened this turn (`Count$LifeYouGainedThisTurn`, `Count$Morbid`, `Count$ThisTurnEntered_...`, ...), seen
    /// from viewerId with opponentIds as the opposing players; unset when the server does not track it, so those
    /// amounts stay manual.
    std::shared_ptr<const TurnHistory> turnHistory;
    /// The source permanent's identity and zone-change count while it is on a battlefield, for the history counts
    /// about it (`Count$TotalDamageDoneByThisTurn`, `Count$CountersAddedThisTurn ... Card.Self`); unset otherwise.
    std::optional<QPair<quintptr, int>> sourceKey;
    /// The source card's identity (a permanent or a spell), for `CastSaSource` in `Count$ThisTurnCast_...`; unset when
    /// the source isn't a card.
    std::optional<quintptr> sourceIdentity;
    int viewerId = -1;
    QList<int> opponentIds;
    /// The highest life total among players still in the game, and how many share it (`PlayerCountPlayers$
    /// HighestLifeTotal` / `$TiedForHighestLife`); unset when the server did not fill them.
    std::optional<int> highestLife;
    std::optional<int> tiedForHighestLife;
    /// Every opponent's player id whether or not the game keeps history, and the controller of each `battlefield` card
    /// (same index), for `PlayerCountOpponents$HighestValid <sel>`; empty when the server did not fill them.
    QList<int> allOpponentIds;
    QList<int> battlefieldControllers;
    int yourHandSize = 0;
    /// The caster's own hand cards (never an opponent's), for `Count$ValidHand <selector>`; unset when the server did
    /// not list them, so such an amount stays manual.
    std::optional<QList<CardFacts>> yourHand;
    /// The controller's own sideboard cards ("outside the game", CR 400.11), for `Count$ValidSideboard <selector>`;
    /// never another player's. Unset when the server did not list them.
    std::optional<QList<CardFacts>> yourSideboard;
    /// The targeted player's hand cards, for `Count$ValidHand <sel>.TargetedPlayer...`; listed only when an earlier
    /// link of the same resolve revealed that hand, so an unrevealed hand leaves it unset and the amount manual.
    std::optional<QList<CardFacts>> targetHand;
    /// The caster's own library cards, for `Count$ValidLibrary <selector>`; unset unless the server listed them (it
    /// does so only for an expression that needs them), so such an amount stays manual. Only the count ever leaves.
    std::optional<QList<CardFacts>> yourLibrary;
    QList<int> oppHandSizes; ///< one entry per opponent; hand contents are hidden, only sizes are known
};

/// A player's life compared with a number: `life<op><operand>` (`lifeGTX`, `lifeEQ13`, `lifeLTCount$YourLifeTotal`),
/// op one of EQ NE GE GT LE LT. The one reader of that Forge player property: `PlayerCount...$HasPropertylife...`,
/// `AttackedTarget$ Opponent.life...` (AttackTargets::isLifeProp narrows it further) and the server's answer for the
/// attacked player all read it here.
struct LifeComparison
{
    QString op;      ///< EQ NE GE GT LE LT
    QString operand; ///< an integer, an SVar name or an inline count; never empty and never holding a space
    /// Unset when @p prop is not that form.
    static std::optional<LifeComparison> parse(const QString &prop);
    /// Whether @p life compares true against @p against.
    [[nodiscard]] bool holds(int life, int against) const;
};

/**
 * A Forge count expression, the subset the server evaluates: `Count$Valid Creature.YouCtrl`,
 * `Count$ValidGraveyard Card.YouOwn`, `Count$ValidBattlefield,Graveyard <sel>`, `Count$ValidGraveyard,Exile <sel>`,
 * `Count$ValidHand` (sizes only: `Card.YouOwn`, `Card.YouCtrl`, `Card.OppOwn`, `Card.TargetedPlayerOwn`,
 * `Card.DefenderCtrl`, `Card.OwnedBy Player.IsRemembered`, `Card.RememberedPlayerCtrl`, `Card.ChosenCtrl`,
 * `Card.OwnedBy EnchantedController`, `Card.OwnedBy TriggeredAttackingPlayer`, or a selector of the caster's own
 * cards),
 * `Count$TotalValue <Keyword>` (the summed values of one keyword on the source card), `Count$CardPower`,
 * `Count$CardToughness`, `Count$YourLifeTotal`, `Count$xPaid`, `Count$Converge`, `Count$CastTotalManaSpent`,
 * `Count$Compare <SVar> GE1.5.3` (if the SVar compares true to the first number, the first result, else the second; EQ
 * NE GE GT LE LT; the right side may be another SVar), `Count$NumInAllHands`, `Count$Domain`, `Targeted$CardPower`,
 * `Number$3` and `SVar$Name`, `Count$YourCounters<Kind>`, `Count$Monarch.A.B`, `Count$Blessing.A.B`,
 * `Count$StartingPlayer.A.B`, `Count$YourTurns`, `Count$Night.A.B`, `Count$InOwnMainPhase.A.B`,
 * `Count$OppGreatestLifeTotal`, `Count$Random.A.B` (rolled with the game's RNG, A..B), `Count$Madness.A.B` (A when the
 * spell was cast for its madness cost, else B), `Count$ValidLibrary Card.YouOwn`,
 * `PlayerCount{Players,Opponents}${Highest,Lowest}{LifeTotal,CardsInHand,CardsInGraveyard,CardsInLibrary,Counters.<Kind>}`,
 * `PlayerCount{Players,Opponents,RegisteredOpponents}$HasPropertyLostLifeThisTurn`,
 * `PlayerCount{Players,Opponents,RegisteredOpponents}$HasPropertywasDealt{,Combat,NonCombat}DamageThisTurn`,
 * `{PlayerCountPropertyYou,TargetedPlayer}$DamageThisTurn`, `Count$MaxOppDamageThisTurn`,
 * `Count$TotalDamage{DoneBy,Received}ThisTurn`, `Count$CountersAddedThisTurn <kind> {You,Player} <sel>`,
 * `TargetedPlayer${LifeTotal,LifeLostThisTurn,CardsDrawn,CreaturesInPlay,DomainPlayer,Valid <sel>,ValidGraveyard
 * <sel>}`, `PlayerCountPropertyYou${Valid <sel>,CardsInLibrary,DomainPlayer,HasPropertyActive,
 * OpponentsAttackedThisCombat,BeenDealtCombatDamageSinceLastTurn}`,
 * `TargetedController${CardsInHand,CardsInLibrary,CardsInGraveyard,Counters.<kind>, Speed,LandsInGraveyard}`, the card
 * lists a Defined form names (`Remembered$<prop>`, `Targeted$<prop>`, `Sacrificed$<prop>`, `Discarded$<prop>`,
 * `ChosenCard$<prop>`, `Revealed$<prop>`, `Imprinted$<prop>`, ... with
 * `<prop>` one of the card properties such as CardPower or DifferentCardNames), each followed by any
 * of the suffixes `/Plus.N`, `/Minus.N`, `/Times.N`, `/NMinus.N`, `/LimitMax.N`,
 * `/LimitMin.N`, `/Twice`,
 * `/Thrice`, `/HalfUp`, `/HalfDown` (N an integer or the name of another SVar).
 *
 * Anything else makes the expression unsupported and the card that uses it stays manual.
 */
class CountExpr
{
public:
    /// @p svars resolves `SVar$Name` and named suffix operands (the face's SVars).
    static CountExpr parse(const QString &text, const QMap<QString, QString> &svars);
    /// Parses an amount parameter such as `NumDmg$ X`: an expression (`Count$...`, `Targeted$CardPower`,
    /// `Number$3`), or the name of an SVar holding one. A leading `-` negates it (`NumAtt$ -X`) and a leading `+`
    /// is ignored (`+X`). Plain integers are the caller's business.
    static CountExpr parseAmount(const QString &text, const QMap<QString, QString> &svars);
    /// `Count$AltCost.A.B`'s chosen result, A when @p altCostPaid else B. Unset when @p text is not that count.
    /// For callers that hold the alternative-cost fact outside a BoardView (the resolving spell's cost record).
    static std::optional<QString> altCostResult(const QString &text, bool altCostPaid);
    /// `PlayerCountOpponents$HasPropertyIsCorrupted` (CR 601.2c: the count of targets is fixed as the spell is cast):
    /// the player set it counts, "Opponents" or "Players" ("" for the bare form); unset for any other expression.
    /// The server answers it from the cast-time snapshot of corrupted players, never from the board at resolve.
    [[nodiscard]] std::optional<QString> corruptedPlayerSet() const;
    /// The expression reads the targeted card (`Targeted$CardPower`), so it needs the effect to have a target.
    [[nodiscard]] bool usesTarget() const;
    /// True when the amount reads a target other than the controller of the targeted card
    /// (`TargetedController$CardsIn...`, which `ChangeNum$` takes: the earlier link's target is read when it resolves).
    [[nodiscard]] bool usesTargetBeyondController() const;
    /// The expression reads a value chosen or paid while casting (`xPaid`, or a `Number$0` placeholder that an
    /// `Announce$` fills in), anywhere in the tree: referenced SVars, operands, Compare results, a negation.
    [[nodiscard]] bool usesCastTimeValue() const;
    /// The expression reads the card an earlier targeted link chose (`ParentTargeted$CardPower`,
    /// `ParentTargeted$CardManaCost`); its own arrow does not count. Also reported by usesTarget().
    [[nodiscard]] bool usesParentTarget() const;
    /// Whether it reads `Count$AFLifeLost`, the life an earlier LoseLife link of the chain took.
    [[nodiscard]] bool usesLifeLost() const;
    /// The expression reads `TriggerRemembered$CardManaCost` (a reflexive trigger's remembered triggering spell) or the
    /// carried cards' `$CardPower` / `$CardToughness` / `$Amount`.
    [[nodiscard]] bool usesTriggerRememberedCmc() const;
    /// The expression reads the life gained or lost in a trigger event (`TriggerCount$LifeAmount`).
    [[nodiscard]] bool usesTriggerLifeAmount() const;
    /// The expression reads the damage dealt in a DamageDone trigger event (`TriggerCount$DamageAmount`).
    [[nodiscard]] bool usesTriggerDamageAmount() const;
    /// The expression reads the count a trigger event carried (`TriggerCount$Amount`).
    [[nodiscard]] bool usesTriggerAmount() const;
    /// Only the plain `TriggerCount$Amount` (not Result or ScryNum, which usesTriggerAmount() also reports).
    [[nodiscard]] bool usesPlainTriggerAmount() const;
    /// `TriggerCount$Result`: the number a RolledDie trigger's die came up.
    [[nodiscard]] bool usesTriggerRollResult() const;
    /// `TriggerCountMax$Result`: only a RolledDieOnce trigger carries the highest result of a roll.
    [[nodiscard]] bool usesTriggerRollHighest() const;
    /// `TriggerCount$ScryNum`: the cards a Scry trigger's scry looked at.
    [[nodiscard]] bool usesTriggerScryNum() const;
    /// `TriggerCount$ScryBottom`: the cards a Scry trigger put on the bottom of the library.
    [[nodiscard]] bool usesTriggerScryBottom() const;
    /// The expression reads the spells cast before a SpellCast trigger's spell (`TriggerCount$CurrentStormCount`).
    [[nodiscard]] bool usesTriggerStormCount() const;
    /// The expression reads an AttackersDeclared trigger's matched attackers (`TriggerObjectsAttackers$Amount`) or
    /// the declaration's attackers filtered by a selector (`TriggerObjectsAttackers$Valid <selector>`).
    [[nodiscard]] bool usesTriggerAttackerCount() const;
    /// The expression reads the distinct players an AttackersDeclared trigger's controller attacked
    /// (`PlayerCountPropertyYou$OpponentsAttackedThisCombat`).
    [[nodiscard]] bool usesTriggerOpponentsAttackedCount() const;
    /// The expression reads the opponents who voted differently from a Vote trigger's controller.
    [[nodiscard]] bool usesTriggerVotedDiffCount() const;
    /// The expression reads how many players a damage batch's trigger damaged (`TriggeredPlayersTargets$Amount`).
    [[nodiscard]] bool usesTriggerTargetPlayersCount() const;
    /// The expression reads the permanent that set the trigger off (`TriggeredCard$CardPower`).
    /// `Count$Devotion.Chosen`: the value depends on BoardView::chosenColor.
    [[nodiscard]] bool usesChosenColor() const;
    [[nodiscard]] bool usesTriggeredCard() const;
    /// The expression reads the attacking creature of an attack or block trigger (`TriggeredAttacker$CardPower`).
    [[nodiscard]] bool usesTriggeredAttacker() const;
    /// The expression reads the spell that set a SpellCast trigger off (`TriggeredSpellAbility$CardManaCostLKI`).
    [[nodiscard]] bool usesTriggeredSpell() const;
    /// Everything it reads of the triggering card or spell is `TriggeredSpellAbility$CardManaCost[LKI]`, which names
    /// the card an ability came from as well as a spell (the Saga of a final chapter trigger).
    [[nodiscard]] bool readsOnlyTriggeredAbilityCost() const;
    /// The expression reads the attacked player of an attack trigger (`TriggeredDefendingPlayer$CardsInHand`).
    [[nodiscard]] bool usesTriggeredDefendingPlayer() const;
    /// The expression reads the player whose phase began (`TriggeredPlayer$CardsInHand`, `TriggeredPlayer$LifeTotal`,
    /// `TriggeredPlayer$DomainPlayer`, a `ThisTurnCast_` count of their spells, the other players' permanents).
    [[nodiscard]] bool usesTriggeredPlayer() const;
    /// Only the `TriggeredPlayer$` forms (the player the event is about), not `TriggeredTarget$`.
    [[nodiscard]] bool usesTriggeredPlayerNamed() const;
    /// The expression reads the player a DamageDone trigger hit (`TriggeredTarget$LifeTotal`); also reported by
    /// usesTriggeredPlayer().
    [[nodiscard]] bool usesTriggeredTargetPlayer() const;
    /// The expression reads the triggering spell ability's targets (`TriggerObjectsSpellAbilityTargets$...`).
    [[nodiscard]] bool usesTriggeredSpellAbilityTargets() const;
    /// The trigger values a `PlayerCount<set>$` set reads (`DefinedTriggeredAttackedTarget` needs the attacked player,
    /// ...), as the TriggerScope names them, for the support check.
    [[nodiscard]] QStringList usesTriggeredPlayerCounts() const;
    /// The Triggered* objects the expression reads, as their canonical names (`TriggeredBlocker`,
    /// `TriggeredDefendingPlayer`, ...), for the support check to test against TriggerScope.
    [[nodiscard]] QStringList usesTriggeredObjects() const;
    /// The expression reads permanents sacrificed this turn (`PlayerCount*$SacrificedThisTurn`).
    [[nodiscard]] bool usesSacrificedThisTurn() const;
    /// The expression looks inside the caster's library (`Count$ValidLibrary <selector>`, `Count$TopOfLibraryCMC`), so
    /// the board needs it listed.
    [[nodiscard]] bool usesLibraryCards() const;
    /// True when every library read of the expression is a `ValidAll` selector limited to commanders the viewer owns:
    /// such a count is answered from the commanders a board lists from every zone, not from library cards.
    [[nodiscard]] bool libraryReadsOnlyCommanders() const;
    /// The expression counts the remembered cards found in some zone (`Count$ValidGraveyard Land.IsRemembered`), so its
    /// answer changes when a remembered card moves. `Remembered$Amount` reads the list itself and is not one of these.
    [[nodiscard]] bool countsRememberedInZone() const;
    /// The expression reads memory an earlier link of the same resolve produces (`Remembered$...`,
    /// `ChosenCard$...`, `Revealed$...`, `Imprinted$...`). Its amount is known only once that link has run, so a cost
    /// reading it is planned late.
    [[nodiscard]] bool usesEarlierMemory() const;
    /// The expression looks inside the targeted player's hand, which only an earlier link that revealed it makes
    /// readable (`Count$ValidHand Mountain.TargetedPlayerCtrl`).
    [[nodiscard]] bool usesRevealedHand() const;
    /// The expression looks at the cards of the caster's hand, not only at how many there are
    /// (`Count$ValidHand Land.YouOwn`).
    [[nodiscard]] bool usesOwnHandCards() const;
    /// The expression reads the cards exiled with the source (`ExiledWith$...`), so the server has to gather them.
    [[nodiscard]] bool usesExiledWith() const;

    [[nodiscard]] bool isSupported() const
    {
        return unsupported.isEmpty() && root != nullptr;
    }
    /// Why it can't be evaluated: `count:<head>`, `count-math:<op>`, `svar-missing:<name>`, `valid:<part>`.
    QStringList unsupported;

    /// The value, or nullopt when it can't be known (a counted card of unknown type, hidden cards).
    [[nodiscard]] std::optional<int> evaluate(const BoardView &board) const;
    /// Same as above over a read-only @ref BoardOverlay (fast-paths directly to the base view when no overrides exist).
    [[nodiscard]] std::optional<int> evaluate(const BoardOverlay &board) const;

    struct Node;

private:
    std::shared_ptr<const Node> root;
};

} // namespace rules

#endif
