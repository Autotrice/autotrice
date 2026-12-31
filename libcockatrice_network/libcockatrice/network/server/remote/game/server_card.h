/***************************************************************************
 *   Copyright (C) 2008 by Max-Wilhelm Bruker   *
 *   brukie@laptop   *
 *                                                                         *
 *   This program is free software; you can redistribute it and/or modify  *
 *   it under the terms of the GNU General Public License as published by  *
 *   the Free Software Foundation; either version 2 of the License, or     *
 *   (at your option) any later version.                                   *
 *                                                                         *
 *   This program is distributed in the hope that it will be useful,       *
 *   but WITHOUT ANY WARRANTY; without even the implied warranty of        *
 *   MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the         *
 *   GNU General Public License for more details.                          *
 *                                                                         *
 *   You should have received a copy of the GNU General Public License     *
 *   along with this program; if not, write to the                         *
 *   Free Software Foundation, Inc.,                                       *
 *   59 Temple Place - Suite 330, Boston, MA  02111-1307, USA.             *
 ***************************************************************************/
#ifndef SERVER_CARD_H
#define SERVER_CARD_H

#include "copy_origin_ptr.h"
#include "effect_duration.h"
#include "remembered_object.h"
#include "server_arrowtarget.h"

#include <QList>
#include <QMap>
#include <QPointer>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QtGlobal>
#include <libcockatrice/rules/animate_spec.h>
#include <libcockatrice/rules/restricted_mana.h>
#include <libcockatrice/rules/valid_selector.h>
#include <libcockatrice/utility/card_ref.h>
#include <optional>
#include <qtmetamacros.h>

class Server_Card;
class Server_CardZone;
class Event_SetCardCounter;
class Event_SetCardAttr;
class ServerInfo_Card;
struct Server_CardState;
namespace gamestate
{
struct Access;
}
enum CardAttribute : int;

/// TRIG-CTX: one record of the event that set an offered trigger off, carried by the offer token on the stack.
/// Each field is -1 / null when the event doesn't supply it. Rules-side, TriggerScope (script_support.h) says which of
/// these a trigger mode fills, so the support check and the resolver agree.
/// `CheckOnTriggeredCard$` on a leaves-the-battlefield trigger: the card that left, as it last was there.
struct DepartedEventCard
{
    QPair<quintptr, int> key{0, -1}; ///< its identity then (card, zone changes); only compared, never followed
    rules::CardFacts facts;          ///< last-known facts
    int controllerId = -1;
    bool operator==(const DepartedEventCard &) const = default;
};

/// FIZZLE-SINGLE-TARGET: one target a stack object had that left (or phased out, or whose controller left) while it
/// waited, as it last was. A multi-link spell judges each link's shortfall against the vanished targets that link could
/// have taken, so what a link accepts is read from these facts, not from a count.
struct VanishedTarget
{
    bool player = false;   ///< a player who left the game, not a card
    bool known = false;    ///< the facts below were read; unread targets excuse no link's shortfall
    QString zone;          ///< the zone the card was in, empty for a player
    int controllerId = -1; ///< the player whose zone it was in (-1: a player, or unread)
    rules::CardFacts facts;
    qint64 arrowId = -1;     ///< the arrow that went with it: arrow ids are the order the targets were chosen in
    bool linksKnown = false; ///< legalLinks was judged as the arrow was drawn; otherwise the facts say what it fits
    quint64 legalLinks = 0;  ///< bit i: the i-th targeted link accepted it when drawn (Server_Arrow's drawnLegalLinks)
    bool operator==(const VanishedTarget &) const = default;
};

struct TriggerEventRecord
{
    std::optional<DepartedEventCard> departedCard; ///< set for a Dies event
    /// The player the event was about (TriggerEvent::controllerId: who drew, gained life, cast...; for a Ward offer
    /// the controller of the targeting spell). Defined$ TriggeredPlayer / TriggeredCardController, UnlessPayer$.
    int player = -1;
    /// The controller of the triggered ability when it differs from the player whose stack holds the offer token
    /// (OptionalDecider$ with another player deciding): CR 603.3a the ability is controlled by its source's controller.
    /// -1: the offer token's stack owner is also the controller. Used for targeting and turn order. Z: the token;
    /// R: no; U: yes (part of offeredEvent in the card snapshot).
    int abilityController = -1;
    /// The mana value of the triggering spell (TriggerRemembered$CardManaCost).
    int cmc = -1;
    /// The owner of the card the event was about (Defined$ TriggeredCardOwner).
    int owner = -1;
    /// Numeric magnitude of the event (life gained or lost: TriggerCount$LifeAmount).
    int amount = -1;
    /// CounterAddedOnce events: the kind of counter put on, as the server names it (`TriggeredCounterMap$`); empty for
    /// any other event.
    QString addedCounterType;
    /// Scry events: cards put on the bottom of the library (TriggerCount$ScryBottom); -1 when not applicable.
    int scryBottom = -1;
    /// Die triggers: the highest result of the roll (TriggerCountMax$Result). Z: n/a (on the offer token); R: no; U:
    /// yes (whole record).
    int rollHighest = -1;
    /// ImmediateTrigger RememberSVarAmount$: the number the SVar held, read by the reflex chain as a remembered
    /// number (`Count$TriggerRememberAmount`); -1 when the link carries none. Kept apart from amount, which only
    /// TriggerAmount$ fills (TriggerCount$Amount).
    int rememberedAmount = -1;
    /// t8-777: this is a `ReturnAbility$` trigger, so its chain reads the returned card as the triggered card.
    bool returnedFromExile = false;
    /// AttackersDeclared: the distinct players (or planeswalker controllers) the trigger's controller attacked in this
    /// declaration (PlayerCountPropertyYou$OpponentsAttackedThisCombat); -1 outside that event.
    int opponentsAttacked = -1;
    /// AttackersDeclared: the declaration's attackers as the watcher's counts see them
    /// (`TriggerObjectsAttackers$Valid <selector>`), with the watcher's control relation filled; unset outside that
    /// event. Z: n/a (on the offer token); R: no; U: yes (whole record).
    std::optional<QList<rules::CardFacts>> attackers;
    /// AttackersDeclared: only the declaration's attackers this trigger's ValidAttackers$ matched (as well as
    /// AttackedTarget$), for `TriggerObjectsAttackers$CardPower` and `$GreatestCardPower`; unset outside that event.
    /// Z: n/a (on the offer token); R: no; U: yes (whole record).
    std::optional<QList<rules::CardFacts>> matchedAttackers;
    /// The permanent that entered (Defined$ TriggeredCard), or the spell a Ward offer is about. A Server_Card.
    QPointer<Server_ArrowTarget> card;
    /// The spell a SpellCast trigger is about (Defined$ TriggeredSpellAbility), while it is on a stack. A Server_Card.
    QPointer<Server_ArrowTarget> spell;
    /// STACK-OBJECTS: the source spell ability of the event (Defined$ TriggeredSourceSA): the spell cast or copied, the
    /// targeting spell or ability, or the activated ability, while it is on a stack. A Server_Card.
    QPointer<Server_ArrowTarget> sourceSa;
    // PLAYER-SUBJECTS S2: one field per Triggered* player name, so each reads only what its trigger mode supplies.
    /// Who cast the spell (SpellCast) or tapped the permanent for mana (TapsForMana): Defined$ TriggeredActivator.
    int activator = -1;
    /// The controller of the triggering card (Defined$ TriggeredCardController).
    int cardController = -1;
    /// The player an attacker is attacking, or the controller of the planeswalker it attacks (Defined$
    /// TriggeredDefendingPlayer).
    int defendingPlayer = -1;
    /// The planeswalker or battle (a card of defendingPlayer's battlefield) an attacker attacks, -1 when it attacks the
    /// player. defendingIsPlaneswalker says which (Defined$ TriggeredDefender.Opponent & Valid
    /// Planeswalker.TriggeredDefender). Z: n/a; R: no; U: yes (whole record).
    int defendingCardId = -1;
    bool defendingIsPlaneswalker = false;
    /// The controller of the attacking creature (Defined$ TriggeredAttackerController).
    int attackerController = -1;
    /// The player a DamageDone trigger's damage went to; -1 when it damaged a permanent (Defined$ TriggeredTarget).
    int damagedPlayer = -1;
    /// TRIGGERED-TARGET-2: the permanent a DamageDone trigger's damage went to, and its zone count then (Defined$
    /// TriggeredTarget as a card); null/-1 when it damaged a player. Z: n/a (on the offer token); R: no; U: yes (whole
    /// record).
    QPointer<Server_ArrowTarget> damagedCard;
    int damagedCardZoneChanges = -1;
    /// EVENT-CARD-AMOUNTS: the event card's last-known facts (power, toughness, mana value, colours, types) as they
    /// were when the event happened, for `TriggeredCard$CardPower` and kin; unset when the mode supplies none or the
    /// card was hidden. Survives the card leaving its zone. Z: n/a (lives on the offer token, which is destroyed on
    /// resolve or decline); R: no (server-only, like every field here); U: yes (the whole record is in the card
    /// snapshot).
    std::optional<rules::CardFacts> cardLki;
    /// The event card is the offering permanent itself, which left the battlefield (its own dies or leaves trigger):
    /// cardLki then also answers the source's `Count$CardPower` and kin. Z: n/a; R: no; U: yes (whole record).
    bool cardIsSource = false;
    /// The controller of cardLki's card when the event happened (-1 unknown), so youControl is right for the resolver.
    int cardLkiController = -1;
    /// CR 608.2h: what @ref card could be copied as when it left the battlefield (a token's script and a copy's
    /// exceptions too), read before the move (CopyOrigin::blocked when the server can't copy it); null for another event. Z: n/a (on the
    /// offer token); R: no; U: yes (whole record).
    CopyOriginPtr cardCopyOrigin;
    /// TRIGGERED-CARD-DEFINED: the card's CardRulesState::zoneChanges when the event happened (-1: not checked, as for
    /// a Ward offer's spell). cardPtr() is null once the card has changed zone since: it is a different object then. Z:
    /// n/a (on the offer token); R: no; U: yes (with the whole record).
    int cardZoneChanges = -1;

    /// LKI-TRIGGERED: the event card as the object it became in the zone it moved to (Defined$ TriggeredNewCard*): for
    /// Entered the permanent (same as card); for Dies / ZoneChanged the card one zone change after the event. Null once
    /// it moved again or was a token that ceased to exist. Z: n/a (on the offer token); R: no; U: yes (whole record).
    QPointer<Server_ArrowTarget> newCard;
    int newCardZoneChanges = -1;
    /// LKI-TRIGGERED: the attacking creature of an attack or block trigger (Defined$ TriggeredAttacker*), and its zone
    /// count at offer time. Z: n/a (on the offer token); R: no; U: yes (whole record).
    QPointer<Server_ArrowTarget> attacker;
    int attackerZoneChanges = -1;
    /// TRIGGERED-BLOCKER: the one blocking creature an AttackerBlockedByCreature trigger is about, its zone count at
    /// offer time and its controller then (kept after it leaves or changes control); null/-1 for every other mode.
    /// Z: n/a (on the offer token); R: no; U: yes (whole record).
    QPointer<Server_ArrowTarget> blocker;
    int blockerZoneChanges = -1;
    int blockerController = -1;
    /// TRIGGERED-SOURCE: the object that dealt a DamageDone trigger's damage, and its zone count then (Defined$
    /// TriggeredSource*). Z: n/a (on the offer token); R: no; U: yes (whole record).
    QPointer<Server_ArrowTarget> damageSource;
    int damageSourceZoneChanges = -1;
    /// DR2b: who controlled the source when it dealt the damage (DamageDone) or controlled the targeting spell or
    /// ability (BecomesTarget): last known, kept after the source leaves or changes hands (CR 608.2h); -1 unknown.
    /// Defined$ TriggeredSourceController. Z: n/a (on the offer token); R: no; U: yes (whole record).
    int damageSourceController = -1;
    /// The controller of the spell or ability that caused the event (the discard a Discarded trigger is about),
    /// recorded when it happened; -1 unknown. Defined$ TriggeredCauseController. Z: n/a (on the offer token);
    /// R: no; U: yes (whole record).
    int causeController = -1;

    /// COPY-BATCH: a ChangesZoneAll trigger's own matching cards (Defined$ TriggeredCards), as they were when the
    /// event fired. Parallel to batchZoneChanges. Z: n/a (on the offer token); R: no; U: yes (whole record).
    QList<QPointer<Server_ArrowTarget>> batch;
    QList<int> batchZoneChanges;
    /// LKI-TRIGGERED: every object of the event, in order, for the plural Defined$ forms. Each list keeps the objects
    /// with their zone count then, so a moved one is a new object (rule 400.7) like the singular fields.
    /// TriggeredAttackers: the attackers of an attack declaration. Z: n/a (on the offer token); R: no; U: yes.
    QList<QPointer<Server_ArrowTarget>> eventAttackers;
    QList<int> eventAttackerZoneChanges;
    /// TriggeredBlockers: the blockers of a blocked attacker.
    QList<QPointer<Server_ArrowTarget>> eventBlockers;
    QList<int> eventBlockerZoneChanges;
    /// TriggeredSources: the damage sources of a damage batch.
    QList<QPointer<Server_ArrowTarget>> eventSources;
    QList<int> eventSourceZoneChanges;
    /// TriggeredTargets: the cards a damage batch damaged (a card effect reads these)...
    QList<QPointer<Server_ArrowTarget>> eventTargets;
    QList<int> eventTargetZoneChanges;
    /// ... and the players it damaged, in order (a player effect reads these).
    QList<int> eventTargetPlayers;
    /// Vote trigger: the opponents of the watcher's controller who voted for a choice the controller voted for / for
    /// none the controller voted for (Defined$ TriggeredOpponentVotedSame / Diff, TriggeredPlayersOpponentVotedDiff).
    /// Z: n/a (on the offer token); R: no; U: yes (whole record).
    QList<int> votedSame;
    QList<int> votedDiff;
    /// TapsForMana events: the mana letters the tap added, for `SharesColorWith TriggeredProduced`. producedKnown is
    /// true only for such an event (an empty produced string is a tap that added no coloured mana). Z: n/a (on the
    /// offer token); R: no; U: yes (whole record).
    QString produced;
    bool producedKnown = false;

    [[nodiscard]] Server_Card *cardPtr() const;
    [[nodiscard]] Server_Card *spellPtr() const;
    /// STACK-OBJECTS: the source spell ability of the event, or null (it left, or the event has none).
    [[nodiscard]] Server_Card *sourceSaPtr() const;
    [[nodiscard]] Server_Card *newCardPtr() const;
    [[nodiscard]] Server_Card *attackerPtr() const;
    [[nodiscard]] Server_Card *blockerPtr() const;
    [[nodiscard]] Server_Card *damageSourcePtr() const;
    [[nodiscard]] Server_Card *damagedCardPtr() const;
    /// batch, each still the same permanent it was when the event fired (unmoved since); fewer entries than batch
    /// means one of them left or changed zone and the whole Defined$ TriggeredCards effect stays manual.
    [[nodiscard]] QList<Server_Card *> batchPtrs() const;
    /// eventAttackers / eventBlockers / eventSources / eventTargets, each still the same object it was when the event
    /// fired (unmoved since). Empty when one of them moved.
    [[nodiscard]] QList<Server_Card *> eventAttackerPtrs() const;
    [[nodiscard]] QList<Server_Card *> eventBlockerPtrs() const;
    [[nodiscard]] QList<Server_Card *> eventSourcePtrs() const;
    /// t8-763: the eventSources that are still the same object, each judged alone (one of them is picked).
    [[nodiscard]] QList<Server_Card *> remainingEventSources() const;
    [[nodiscard]] QList<Server_Card *> eventTargetPtrs() const;
    /// The objects of @p objects that are still the same object (each one's zone count unchanged), or empty.
    [[nodiscard]] static QList<Server_Card *> sameObjects(const QList<QPointer<Server_ArrowTarget>> &objects,
                                                          const QList<int> &zoneChanges);
};

/// COMBAT-SAC-SOURCE: the block relations of a permanent at the moment an ability that may sacrifice it as a cost
/// was activated. A pair names a card by (player id, card id) and keeps the card's zoneChanges, so a card that left
/// the battlefield and came back is not mistaken for the one that blocked.
struct CombatBlockSnapshot
{
    struct CardRef
    {
        int playerId = -1;
        int cardId = -1;
        int zoneChanges = -1;
    };
    CardRef source;
    QList<CardRef> blockersOfSource; ///< the cards blocking the source (`blockingSource`)
    QList<CardRef> blockedBySource;  ///< the attackers the source blocks (`blockedBySource`)
};

/// Per-card rules state: everything the rules engine tracks on a Server_Card beyond its board attributes (tapped,
/// counters, P/T, annotation...). Server-only except what fillInfo() sends. Grouped so that clearing on a zone
/// change, serialising for a client and capturing for undo each have one place (docs/forge-rules.md, "Card state
/// lifecycle"). The lifecycle of every field is listed in its comment: Z = cleared on zone change, R = reaches a
/// reconnecting client (fillInfo), U = restored by undo (restore).
struct CardRulesState
{
    /// Name of the face showing when it is not the front face (a split half, an MDFC back, a transformed side).
    /// Empty is the front face or a single-faced card; cardRef.name never changes. Z: on leaving the stack and the
    /// battlefield; R: active_face (face-up cards); U: no, kept live (restoreCardState re-sends it as an attribute
    /// event).
    QString activeFace;
    /// Not continuously controlled since its controller's turn began (rule 302.6). Z: any reset; R: summoning_sick
    /// on the battlefield; U: no, kept live (restoreCardState re-sends it as an attribute event).
    bool summoningSick = false;
    /// ECHO: Server_Game::nextTimestamp() when the permanent last entered the battlefield or changed controller (0:
    /// never stamped, e.g. a manual placement). Compared with the controller's upkeep marks for
    /// `cameUnderControlSinceLastUpkeep`. Z: any reset; R: no; U: yes (whole-struct snapshot).
    quint64 controlStamp = 0;
    /// HASTE-SICKNESS: the effective Haste last reported to clients (AttrHasHaste / has_haste), so a change is sent
    /// once. Z: any reset; R: has_haste (recomputed from the board); U: no, kept live (recomputed after the undo).
    bool hasteReported = false;
    /// EXILED-BY: the AttrExiledBy value clients were last told for a card in exile ("": none), so a change is sent
    /// once. Z: any zone change; R: exiled_by_*; U: no, kept live (resynced after the undo).
    QString exiledByReported;
    /// What clients were last told is applied to the permanent (eot_buffs / granted_keywords,
    /// Event_CardEffectsChanged), so a change is sent once. Z: any reset; R: both (recomputed from the board); U: a
    /// resolve undo keeps them live and the recompute after it sends the difference; a snapshot undo or rewind may put
    /// them back, and the full state that follows notes the values it carries.
    QString eotBuffsReported;
    QStringList grantedKeywordsReported;
    /// ATTACK-REQ (#4306): the attack-requirement markers shown on the card (goaded_by / must_attack) and what
    /// clients were last told (Event_CardEffectsChanged). Derived from the board by syncCardEffects; not compared by
    /// the snapshot undo equality (they say nothing the board doesn't). Z: any reset; R: no; U: kept live.
    QStringList attackGoadedBy;
    bool attackMustAttack = false;
    QStringList attackGoadedByReported;
    bool attackMustAttackReported = false;
    /// Damage marked this turn. Z: any reset; R: damage; U: no, kept live (restoreCardState re-sends it as an attribute
    /// event).
    int damage = 0;
    /// Name of the card this permanent is a copy of (COPY-S1b), empty when it is not a copy. Z: any reset;
    /// R: copy_of; U: yes.
    QString copyOf;
    /// AU1-LKI: what copyOf was when the last reset ran, and the zoneChanges it ran at (the count before the move), so
    /// a card that left the battlefield is still known as the copy it was (CR 603.10a). Z: set by every reset; R: no;
    /// U: yes (restore() copies the struct).
    QString departedCopyOf;
    int departedZoneChanges = -1;
    /// ATTACHED-BY-LKI: the permanent this card was attached to when it last left the battlefield, with the
    /// zone-change count of that leaving (the count before the move) and of the host then, so a card or host that
    /// moved since is a new object (rule 400.7). Read by `Defined$ AttachedBy <card>`. Z: set at each leaving from a
    /// battlefield, never cleared by the reset; R: no; U: yes (restore() copies the struct).
    QPointer<Server_ArrowTarget> departedAttachedTo;
    int departedAttachedToZoneChanges = -1;
    int departedAttachedToHostZoneChanges = -1;
    /// The type exceptions of one copy effect (CR 707.9b).
    struct CopyTypeChange
    {
        QStringList addTypes;
        bool removeCardTypes = false;   ///< "except it's no longer an X": the copied card types are dropped (CR 707.9b)
        bool removeSubTypes = false;    ///< the copied subtypes are dropped
        bool setsCreatureTypes = false; ///< `creatureTypes` replace the copied creature subtypes
        QStringList creatureTypes;
        bool nonLegendary = false; ///< the copied Legendary supertype is not copied (the legend rule skips it)
        bool operator==(const CopyTypeChange &) const = default;
        [[nodiscard]] bool changesTypes() const
        {
            return !addTypes.isEmpty() || removeCardTypes || removeSubTypes || setsCreatureTypes || nonLegendary;
        }
        /// The type words it adds, one by one (without the set creature types).
        [[nodiscard]] QStringList addedWords() const;
        /// The flat type list (supertypes, card types, subtypes) after this one change: the copied types go
        /// (RemoveCardTypes/RemoveSubTypes/SetCreatureTypes), then AddTypes and the new creature types are added.
        void changeTypes(QStringList &types) const;
    };
    /// ETB-CLONE-MODS: the exceptions a copy effect applied (CR 707.9), part of the copiable values: types and keywords
    /// added, set power/toughness, and "isn't legendary". Empty when there are none. Z: any reset (with copyOf);
    /// R: through the granted keywords, the "Copy of:" annotation and the copied P/T the server computes; U: yes
    /// (restore() copies the struct; the Copy undo step puts the before value back).
    /// The type exceptions are the inherited fields. A copy of a copy applies its own on top of the copied ones (CR
    /// 707.2), so those of the copies before it stay in @ref earlierTypes; read types only through applyToTypes().
    struct CopyMods : CopyTypeChange
    {
        /// The type exceptions of the copies this is a copy of, oldest first, when they can't be joined with the
        /// inherited ones without losing the order.
        QList<CopyTypeChange> earlierTypes;
        QStringList addKeywords;
        bool setsColor = false; ///< "except it's red": `colors` replaces the copied colours (empty = colourless)
        QStringList colors;
        bool noManaCost = false; ///< "has no mana cost" (Embalm token): mana value 0 (CR 707.9b, 202.3)
        QStringList addColors;   ///< "in addition to its other colors": added to the copied colours
        bool setsPower = false;
        bool setsToughness = false;
        QString
            newName; ///< "except its name is X" (CR 707.9b): the copy keeps this name; empty = the copied card's own
        int power = 0;
        int toughness = 0;
        /// "except it has this ability" (Clone GainThisAbility$, activated form): the host's ability line as written,
        /// added to the copy's face (printedFaceOf). Empty = none.
        QString grantedAbility;
        /// The copied base face is a token script (`copyTokenScript` key) rather than a card script (CR 707.2: a
        /// token's copiable values come from its token script). `copyFace` is the face name shown within that token
        /// script (empty = front face). Neither is a copy exception, so isEmpty() ignores them.
        QString copyTokenScript;
        QString copyFace;
        bool operator==(const CopyMods &) const = default;
        [[nodiscard]] bool isEmpty() const
        {
            return grantedAbility.isEmpty() && !changesTypes() && earlierTypes.isEmpty() && addKeywords.isEmpty() &&
                   !setsPower && !setsToughness && !setsColor && !noManaCost && addColors.isEmpty() &&
                   newName.isEmpty();
        }
        /// The copied flat type list as the copy has it: every copy's type exceptions, in order.
        void applyToTypes(QStringList &types) const;
        /// The exceptions of a copy of a permanent (or spell) that has these: @p next, the new copy's own, applied on
        /// top of them (CR 707.2, 707.9). The one place where the exceptions of two copies are joined.
        [[nodiscard]] CopyMods withExceptions(const CopyMods &next) const;
        /// What is left of all the type exceptions together, for the note players see.
        [[nodiscard]] CopyTypeChange shownTypeChange() const;
    };
    CopyMods copyMods;
    /// A temporary copy (`Duration$ UntilEndOfTurn`, `UntilYourNextTurn`, `UntilUnattached`, `UntilHostLeavesPlay`
    /// or `UntilFacedown`): it lasts for @ref tempCopyDuration and goes back to what the card was before (copyOf,
    /// copyMods and annotation recorded here). Z: any reset; R: no; U: yes (restore() copies the struct).
    bool tempCopy = false;
    /// How long the temporary copy lasts; Server_Game::sweepDurations ends it when expiredAt() says so or (for a
    /// WhileSource duration) its source no longer holds. Z: any reset; R: no; U: yes.
    serverrules::Duration tempCopyDuration;
    QString tempBeforeCopyOf;
    QString tempBeforeNote;
    CopyMods tempBeforeMods;
    /// ETB-COPY: the server dealt with this card's "enters as a copy" replacement. Z: any reset; R: no; U: yes.
    bool etbReplacementApplied = false;
    /// The card's `etbCounter` keywords were applied for this entry. Z: any reset; R: no; U: yes.
    bool etbCountersApplied = false;
    /// The permanents that entered together with this one (itself too), each with its zone-change count then. Set only
    /// when one of them waits for an answer before it has entered (Server_Game::takeEnteredEvent), as the others'
    /// entries are not part of that later command. Z: any reset; R: no; U: yes.
    QList<QPair<QPointer<Server_ArrowTarget>, int>> enteredWith;
    /// A Monstrosity effect resolved on this permanent. Z: any reset; R: no; U: yes.
    bool monstrous = false;
    /// RING-TEMPTS: this permanent is its controller's Ring-bearer (CR 701.54). Z: any reset; R: no (the Ring emblem's
    /// annotation names the bearer); U: yes (whole-struct snapshot; the RingTempts undo step restores it by hand).
    bool ringBearer = false;
    QList<QPair<QString, QString>> gainedTriggers; ///< AddTriggersFrom (tokens only)
    /// The type and colour chosen for this permanent by ChooseType / ChooseColor (statics read them as `ChosenType` /
    /// `ChosenColor`). Z: any reset except onto the stack; R: chosen (summary); U: yes.
    QString chosenType;
    QString chosenColor;
    /// `RememberCostMana$ True` (Jeweled Amulet): the mana CostPayer spent on the last activation, one count per type
    /// in `WUBRGC` order (as manaSpent; empty: none noted), read by `Produced$ Special LastNotedType`. Overwritten by
    /// each note. Z: as chosenColor; R: no; U: yes (whole-struct snapshot).
    QList<int> notedMana;
    /// The player a ChoosePlayer link (an ETB `Cursed Rack` choice) picked for this permanent; statics read it as
    /// `Player.Chosen`. -1 = none. Z: any reset (resetPermanent); R: no; U: yes (whole struct).
    int chosenPlayerId = -1;
    /// E6: the card name a NameCard effect chose for this permanent. Z: any reset except onto the stack; R: chosen
    /// (summary); U: yes.
    QString chosenName;
    /// Hidden agenda: the chosen name is kept from the card's summary sent to the players. Z: with chosenName.
    bool chosenNameSecret = false;
    /// EXCLUDE-CHOSEN: every name this permanent has chosen, oldest first, so a later `ExcludeChosen$` NameCard drops
    /// them from its options. The last one is also in @ref chosenName. Z: any reset except onto the stack; R: no;
    /// U: yes (the Choose undo step restores the list).
    QStringList chosenNames;
    /// t8-742: the number chosen for this permanent as it entered (`cmcEQChosen`, `Count$ChosenNumber`). A secret
    /// one is left out of the summary. Z: any reset except onto the stack; R: chosen (summary, unless secret);
    /// U: yes (the Choose undo step restores it).
    std::optional<int> chosenNumber;
    bool chosenNumberSecret = false;
    /// t8-765: "Odd" or "Even" as chosen for this permanent as it entered (`cmcChosenEvenOdd`). Z: any reset except
    /// onto the stack; R: chosen (summary); U: yes (the Choose undo step restores it).
    QString chosenParity;
    /// Where @ref chosenParity stands in the order choices were made (Server_Game::nextChoiceSequence(); 0 = none), so
    /// "the most recent choice" is told by the order of the choices, not of the permanents. Z: with chosenParity;
    /// R: no; U: yes (the Choose undo step restores it with the parity).
    quint64 chosenParitySequence = 0;
    /// t8-765: a random number drawn while planning an entry that may be re-planned after another prompt. Kept so the
    /// re-plan reuses the draw; cleared when the choice is committed. Z: any zone change and any reset; R: no; U: not
    /// needed (not state).
    std::optional<int> pendingEnterDraw;
    /// E3: the mode a GenericChoice with `SetChosenMode$ True` recorded, as it entered or by a resolving ability
    /// (statics and triggers read `ChosenMode<Name>`).
    /// Z: any reset except onto the stack; R: no; U: yes (the ChosenModeRecord step restores it).
    QString chosenMode;
    /// E3: Soulbond pair state: the creature this one is paired with (identity record, so a partner that left is
    /// no longer paired). Z: any reset; R: no; U: yes (whole-struct snapshot; the pairing step undoes it).
    RememberedObject pairedWith;
    /// CHARM-CHOICE-TAIL: the modes this permanent's `Charm` abilities with `ChoiceRestriction$` chose ("choose one
    /// that hasn't been chosen"), oldest first. `ability` is the Charm's `Choices$` text, `epoch` the game's turn
    /// epoch, `combat` the combat of that turn it was chosen in (0 outside combat) and `playerId` who chose. Z: any
    /// reset (a new object remembers nothing); R: no (server-only, the prompt only offers the modes still allowed); U:
    /// yes (whole-struct snapshot; the CharmMemory step's own undo pops its entry).
    struct CharmPick
    {
        QString ability;
        int epoch = -1;
        int combat = 0;
        int playerId = -1;
        QStringList modes;
        bool operator==(const CharmPick &other) const
        {
            return ability == other.ability && epoch == other.epoch && combat == other.combat &&
                   playerId == other.playerId && modes == other.modes;
        }
    };
    QList<CharmPick> charmPicks;
    /// CHOSEN-STATE: the cards a ChooseCard of this permanent chose and the cards imprinted on it. Objects, not ids.
    /// Z: any reset; R: no; U: yes.
    /// F3-1: identity records (RememberedObject), taken when the card was chosen / imprinted. An imprinted card that
    /// changed zone since is a new object and no longer imprinted; a chosen one is still read after its own move.
    QList<RememberedObject> chosenCards;
    QList<RememberedObject> imprintedCards;
    /// F3-3: cards and players this permanent remembers between resolves. Z: any reset (resetPermanent); R: no;
    /// U: yes (whole struct). Phasing keeps them. rememberedKnown is false when nothing automated wrote the memory
    /// or a write was missed: "nothing remembered" and "unknown" are different answers, and the second must refuse.
    QList<RememberedObject> rememberedCards;
    QList<int> rememberedPlayers;
    bool rememberedKnown = false;
    /// F3-4: a chain that remembers was refused (a player resolved it by hand) since this permanent entered, so what it
    /// remembers can never be known again. Z: any reset; R: no; U: yes (whole struct).
    bool rememberedMissed = false;
    /// F3-6: what this permanent remembered and imprinted when it left the battlefield, one record per leaving (the
    /// zoneChanges the leaving event ran at), newest last, so a leaves-the-battlefield trigger reads the memory of
    /// its own leaving even after the card returned and left again. Only a leaving with something to read, or a known
    /// empty memory, is kept. Z: appended by the reset, never cleared by it; R: no; U: yes (whole struct).
    struct DepartedMemory
    {
        int zoneChanges = -1;
        QList<RememberedObject> cards;
        QList<RememberedObject> imprinted;
        QList<int> players;
        bool known = false;
    };
    QList<DepartedMemory> departedMemory;
    /// CR 608.2h: the last known power, toughness and counters a permanent had when it last left the battlefield,
    /// one record per leaving (the zoneChanges the leaving event ran at), newest last. Z: appended by the reset,
    /// never cleared by it; R: no; U: yes (whole struct).
    struct DepartedStats
    {
        int zoneChanges = -1;
        bool powerKnown = false;
        int power = 0;
        int toughness = 0;
        bool countersKnown = false;
        QMap<QString, int> counters;
    };
    QList<DepartedStats> departedStats;
    /// NOTED-CARD: the names (and printings) an Animate's RememberObjects$ noted on this permanent, flattened
    /// {name, providerId, ...}. Names, not objects: the noted card is the name, wherever the card went.
    /// Z: any reset; R: no; U: yes.
    QStringList notedCards;
    /// Automated payment, server-only: the zone a card was put on a stack from and the commander tax it owed then.
    /// Z: on any move to a zone other than the stack; R: no; U: yes.
    QString castFromZone;
    int castTaxOwed = 0;
    /// CS4: whether the spell was cast during its caster's own main phase (`Count$IfCastInOwnMainPhase`): 1 yes, 0 no,
    /// -1 not recorded (never cast through the server). Set beside castFromZone at the cast site. Z: same as
    /// castFromZone (cleared on any move off the stack, reset on a new cast); R: no (server-only); U: yes
    /// (whole-struct snapshot).
    int castInOwnMainPhase = -1;
    /// CAST-OPTION, server-only: the cast option chosen for this spell (the key `castOptionsFor` listed: "normal",
    /// "alt:0", "granted-alt:0", "kw:Flashback:0", "perm:...", "cleave"). Set when a cast route puts the spell on the
    /// stack and replaced by the option CostPayer actually prices. `castOptionExilesOnLeave` and
    /// `castOptionLeaveReason` are the stack-leave decision of that option (Flashback, Harmonize, Jump-start,
    /// Aftermath, Beam me up), so stackLeaveDestination reads the chosen option, never the card's keywords. Z: cleared
    /// on any move to/from the stack; R: no; U: yes (whole-struct snapshot; undoing the payment restores the previous
    /// option).
    QString castOption;
    bool castOptionExilesOnLeave = false;
    QString castOptionLeaveReason;
    /// KW-MADNESS (CR 702.35), server-only: 1 while the card sits in exile after a discard waiting for its owner to
    /// choose whether to cast it for its madness cost; 2 while it is on the stack cast that way (priced at the madness
    /// cost). Z: Pending on any zone change, Cast on any move off the stack; R: no (server-only, the open prompt is the
    /// client-visible part); U: yes (whole-struct snapshot; the discard undo also closes the prompt).
    int madness = 0;
    /// KW-FORETELL, server-only: the game's turn epoch in which this card was foretold (CR 702.143: put face down in
    /// exile from its owner's hand), -1 when it was not. Read when the card is cast from exile, which prices it with
    /// its foretell cost on a later turn. Z: cleared on any zone change except exile -> stack (the spell stays foretold
    /// while it is cast); R: no (server-only; the face-down card is all a client sees); U: yes (whole-struct snapshot).
    int foretoldEpoch = -1;
    /// KW-FORETELL, server-only: the foretell cost a hand grant gave the card when it was foretold (Dream Devourer:
    /// its mana cost reduced by {2}), empty when the printed face carries the keyword. Stored because the granting
    /// permanent may be gone when the card is cast. Z: cleared with foretoldEpoch; R: no; U: yes (whole-struct
    /// snapshot).
    QString foretoldGrantedCost;
    /// KW-PLOT, server-only: the game's turn epoch in which this card was plotted (CR 702.170: exiled face up from its
    /// owner's hand by the plot special action, or given Plotted), -1 when it was not. Read when the card is cast from
    /// exile: on a later turn it is cast without paying its mana cost. Z: cleared on any zone change except exile ->
    /// stack (the spell stays plotted while it is cast); R: no; U: yes (whole-struct snapshot).
    int plottedEpoch = -1;
    /// KW-CLOAK (CR 701.58), server-only: this card was put onto the battlefield face down by `DB$ Cloak`, so it is a
    /// 2/2 creature and its controller may turn it face up for its mana cost if it is a creature card. Its ward {2}
    /// is read where a face-down permanent's keywords are (#1986). A manual face-down flip clears it. Read only while
    /// the card is face down; a turn-face-up leaves it set so undoing that flip brings the state back. Z: any reset (a
    /// new object is not cloaked); R: no (the face-down card is all a client sees); U: yes (whole-struct snapshot).
    bool cloaked = false;
    /// KW-SUSPEND, server-only: the id of the player who cast this card with suspend (CR 702.62e: the creature has
    /// haste while that player controls it), -1 otherwise. Set by the suspend Play once the card is on the stack. Z:
    /// cleared on any zone change except stack -> battlefield; R: no (server-only; grantedKeywordsOf recomputes haste
    /// for the client from the board); U: yes (whole-struct snapshot; the Play undo moves the card back, which clears
    /// it).
    int suspendCastBy = -1;
    /// EXILED-BY-YOU, server-only: the controller of the effect that put this card into exile (`Card.ExiledByYou`),
    /// -1 when none is known. Z: cleared on any zone change, then set by the move when it lands in exile; R: no; U:
    /// yes (whole-struct snapshot; the move's undo puts the card back, which clears it).
    int exiledByPlayerId = -1;
    /// SURVEILLED-THIS-TURN, server-only: the turn-history epoch in which a Surveil put this card into the graveyard
    /// (`Card.surveilledThisTurn`), -1 when none. Z: cleared on any zone change, then set by the Surveil; R: no; U:
    /// yes.
    int surveilledEpoch = -1;
    /// PLAY-REPLACE-GRAVEYARD, server-only: a Play with `ReplaceGraveyard$ Exile` cast this card, so it is exiled
    /// instead of going to the graveyard when it leaves the stack. Set once the card is on the stack. Z: cleared on any
    /// zone change (the resolve reads it before moving); R: no (server-only); U: yes (whole-struct snapshot; the Play
    /// undo moves the card back, which clears it).
    bool exileInsteadOfGrave = false;
    /// Server-only: the spell was paid with its Escape cost, so a Harmonize or Jump-start given to the card doesn't
    /// exile it. Z: cleared on any zone change; R: no (server-only); U: yes (whole-struct snapshot).
    bool escapeCast = false;
    /// KW-CIPHER, server-only: the spell resolved off the stack (not countered or fizzled), set just before the move
    /// off the stack so the ZoneChanged event records it. Z: cleared on any zone change; R: no (server-only); U: yes
    /// (whole-struct snapshot; undoing the resolve restores the pre-resolve false).
    bool spellResolved = false;
    /// KW-ETBCOUNTER, server-only: the zone the permanent was cast from, kept while it is on the battlefield after
    /// resolving from the stack (empty: it was not cast, e.g. put onto the battlefield). Z: set on stack -> battlefield
    /// from castFromZone, cleared on any other zone change; R: no (server-only); U: yes (whole-struct snapshot).
    QString enteredCastFrom;
    /// KW-CHORUS, server-only: the counts announced while casting, kept while the permanent is on the battlefield after
    /// resolving (the "additional +1/+1 counters" paid for with Chorus of the Conclave's extra cost sit past the face's
    /// own announced costs). Z: set on stack -> battlefield, cleared on any other zone change; R: no; U: yes.
    QList<int> enteredAnnouncedCounts;
    /// MODES-AT-CAST: the modes (Charm `Choices$` SVar names) the caster chose when casting this spell (CR 601.2b) and
    /// whether a choice was made (an empty list can be a real "no mode" choice). Fixed while the spell is on the stack;
    /// the resolver reads them instead of asking. Z: on a move onto a stack from elsewhere and on any move to a zone
    /// other than the stack; R: no (the chosen-mode text is in the annotation, which is sent, and an unanswered
    /// prompt is re-sent with the pending prompt); U: yes (the whole rules state is snapshotted).
    QStringList castModes;
    bool castModesChosen = false;
    /// 17b: the `K:AlternateAdditionalCost` option the caster chose at cast (index into
    /// rules::ExtraCostChoice::options), asked with the modes; -1 when not chosen. Z, R, U as castModes.
    int extraCostChoice = -1;
    /// ANNOUNCED-NUMBER / ANNOUNCED-COST (CR 601.2b): the number (-1: not asked) and the additional-cost counts the
    /// caster announced while casting. Z, R, U as castModes.
    int announcedNumber = -1;
    QList<int> announcedCounts;
    /// SPLICE (CR 702.46), server-only: the ids of the cards spliced onto this spell at cast, and whether the offer
    /// was answered (an empty list is a real "no splice"). The cards stay in hand. Z: as castModes; R: no (the
    /// annotation names them); U: yes (whole-struct snapshot; the cards never move, so undoing the cast restores it).
    QList<int> splicedCardIds;
    /// Their names, parallel to splicedCardIds: the spell keeps the text of a card that has left the hand since
    /// (CR 702.47). Z, R, U as splicedCardIds.
    QStringList splicedCardNames;
    bool spliceChosen = false;
    /// ALT-S2, server-only: the permanent came back with Unearth. Z: on any move off the battlefield; R: no; U: yes.
    bool unearthed = false;
    /// X-PAID, server-only: the X CostPayer charged (-1: none). Z: on a move onto a stack from elsewhere and on a move
    /// to any zone other than the stack and the battlefield; R: no; U: yes.
    int xPaid = -1;
    /// COST-COUNTERS-REMOVED, server-only: the counters a `SubCounter<All/TYPE>` activation cost took off the source
    /// (-1: none or paid by hand). Z, R, U as xPaid.
    int costCountersRemoved = -1;
    /// COST-ROLL-X, server-only: the die a `RollDice<1/SIDES/NAME>` activation cost rolled, stored as the ability's
    /// SVar `costRollName` (-1: none or paid by hand, so the amount that reads it stays manual). Z, R, U as xPaid.
    int costRollResult = -1;
    QString costRollName;
    /// K-TAIL, server-only: the mana CostPayer spent to cast it, one count per type in `WUBRGC` order (empty: unknown,
    /// a manual cast or no cast). Read by Converge, CastTotalManaSpent and Adamant. Z, R as xPaid; U: yes (whole-struct
    /// snapshot, and undoing the PayCost clears it).
    QList<int> manaSpent;
    /// Server-only: the creatures CostPayer tapped to convoke it, read by `Convoked$Amount` (-1: unknown, a manual cast
    /// or no cast). Z, R, U as manaSpent.
    int convoked = -1;
    /// The creatures tapped to convoke it, as the objects they are (`Defined$ Convoked`). Empty with `convoked`.
    QList<RememberedObject> convokedObjects;
    /// Server-only: the mana spent is the printed cost exactly (no conversion, cost modifier, tax, convoke or
    /// alternative cost), so Count$xColorPaid may split X by colour. Undoing the PayCost clears it. Z: as manaSpent
    /// (clearCastPayment).
    bool spendMatchesPrintedCost = false;
    /// CS8, server-only: where the mana CostPayer spent came from (Treasure, creature, ...) as a range per fact. Z, R,
    /// U: as manaSpent.
    rules::SpentProvenance spentFrom;
    /// CS3, server-only: whether CostPayer charged the spell's alternative cost (`Count$AltCost.A.B`): -1 unknown (a
    /// manual cast), 0 the printed cost was paid, 1 an alternative cost was. Z, R as xPaid; U: yes (whole-struct
    /// snapshot, and undoing the PayCost clears it).
    int altCostPaid = -1;
    /// CLEAVE, server-only: CostPayer charged this spell's cleave cost (the second `SP$` line), not another
    /// alternative cost such as a granted Harmonize. Z, R, U as altCostPaid.
    bool cleaveCast = false;
    /// The alternative-cost kind CostPayer charged (`Prowl`, `Sneak`, `Spectacle`, `Mayhem`, ...), empty for the
    /// printed cost or when no payment was recorded. Z, R, U as altCostPaid.
    QString altCostKind;
    /// ALT-S3, server-only: times CostPayer charged the kicker (-1: unknown) and whether it charged Buyback. Z, R, U
    /// as xPaid.
    int timesKicked = -1;
    /// REPLICATE, server-only: times CostPayer charged the replicate cost (-1: unknown). Kept apart from timesKicked so
    /// a replicated spell is never "kicked". Z, R, U as timesKicked.
    int timesReplicated = -1;
    /// PSEUDO-KICKER, server-only: times CostPayer charged the repeated additional cost (-1: unknown). Kept apart from
    /// timesKicked so such a spell is never "kicked". Z, R, U as timesKicked; copied by a copied spell (707.10).
    int timesCostRepeated = -1;
    /// STATIC-OPTIONAL-COST, server-only: the caster's answer, asked as the spell resolves, to whether its optional
    /// additional cost was paid (-1: not asked, 0: no, 1: yes). Z, R as timesKicked; U: whole-struct snapshot.
    int optionalCostPaid = -1;
    /// KW-BARGAIN / CASUALTY / CONSPIRE, server-only: whether the optional sacrifice (Conspire: the tap) was paid (-1:
    /// not known, 0: no, 1: yes). Yes only once CostPayer made it, or the caster said so as the spell resolved; an
    /// answer "pay" that isn't paid yet is only in extraCostChoice. Z, R as timesKicked; U: whole-struct snapshot, and
    /// the payment's undo.
    int bargained = -1;
    /// KW-TEAMWORK, server-only: whether the teamwork additional cost (tap creatures) was paid (-1: not known, 0: no,
    /// 1: yes), recorded as bargained is. Z, R, U as bargained.
    int teamwork = -1;
    /// GIFT, server-only: who the caster promised the gift to when CostPayer asked (-2: unknown, a manual cast; -1: no
    /// gift; otherwise the opponent's player id). Z, R, U as timesKicked; copied by a copied spell (707.10).
    int giftPromisedTo = -2;
    /// DICE-AND-COINS, server-only, on the resolving spell or ability: the results the planner already rolled for it,
    /// by roll number, so planning again after a prompt answer keeps them instead of re-rolling. Z: any zone change; R:
    /// no (server-only, the roll is announced when the effect runs); U: nothing to undo (undo never rolls, and the
    /// spell has left the stack).
    QMap<int, int> rolledResults;
    /// DICE-AND-COINS (`RollDice | StoreResults$ True`, Centaur of Attention): the dice results stored on this
    /// permanent, in roll order; `Count$MaxSameStoredRolls` reads them. Z: any zone change (a card that leaves, or
    /// flickers, keeps nothing); R: no (read by the static P/T it feeds); U: the dice handler's undo step restores the
    /// list the roll replaced.
    QList<int> storedDice;
    /// RANDOM-PICKS, server-only, on the resolving spell or ability: the options each `NumRandomChoices$` offer showed,
    /// by offer number, so planning again after a prompt answer offers the same subset (the answer still fits). Z: any
    /// zone change; R: no (server-only, the offer is shown when the effect runs); U: nothing to undo.
    QList<QStringList> randomChoiceOffers;
    /// FIZZLE-SINGLE-TARGET: targets of this stack object that were legal when their arrows were drawn and then left
    /// their zone (the arrow is deleted with them). Server-side only; reset on any zone change.
    int vanishedTargets = 0;
    /// What each vanished target was, one per count in vanishedTargets (a target the server could not read has
    /// `known` false). Z: any zone change; R: no; U: yes (the resolve record keeps it beside the count).
    QList<VanishedTarget> vanishedFacts;
    bool buybackPaid = false;
    /// KW-EVOKE, server-only: CostPayer charged the card's evoke cost (CR 702.74), so its enters trigger sacrifices it.
    /// Z, R, U as buybackPaid (set by the payment, cleared by its undo); read while the card is on the stack or
    /// battlefield.
    bool evoked = false;
    /// KW-SURGE, server-only: CostPayer charged the card's surge cost (CR 702.117), so `Condition$ Surge` links run.
    /// Z, R, U as evoked.
    bool surged = false;
    /// KW-BLITZ, server-only: CostPayer charged the card's blitz cost (CR 702.152), so its haste, dies-draw and
    /// end-step sacrifice riders run. Z, R, U as evoked.
    bool blitzed = false;
    /// KW-MAYFLASHSAC, server-only: the cast used `K:MayFlashSac` for its flash (it needed flash and nothing else gave
    /// it), so the permanent it becomes is sacrificed at the next end step. Z, R, U as evoked.
    bool mayFlashSacrificed = false;
    /// KW-PROTOTYPE, server-only: CostPayer charged the card's prototype cost (CR 702.160), so on the stack and the
    /// battlefield its mana cost, colour and P/T are the prototype's (CR 718.3b). Z, R, U as evoked.
    bool prototyped = false;
    /// KW-DASH, server-only: CostPayer charged the card's dash cost (CR 702.109), so its haste and return to hand
    /// apply. Z, R, U as evoked.
    bool dashed = false;
    /// KW-IMPENDING, server-only: CostPayer charged the card's impending cost (CR 702.176), so it enters with time
    /// counters and is not a creature while it has one. Z, R, U as evoked; kept on the battlefield.
    bool impended = false;
    /// KW-BESTOW, server-only: CostPayer charged the card's bestow cost (CR 702.103), so it is an Aura spell with
    /// enchant creature and, once attached, an Aura permanent. Cleared when it is unattached (it is a creature again)
    /// and when it leaves the stack or battlefield. Z, R, U as evoked.
    bool bestowed = false;
    /// KW-WARP, server-only: CostPayer charged the card's warp cost (CR 702.185), so it is exiled at the next end step.
    /// Z, R, U as evoked.
    bool warped = false;
    /// KW-WEBSLINGING, server-only: CostPayer charged the card's web-slinging cost. Z, R, U as evoked.
    bool webSlinged = false;
    /// KW-OVERLOAD, server-only: CostPayer charged the card's overload cost (CR 702.96), so it resolves its "each"
    /// text. Z, R, U as evoked.
    bool overloaded = false;
    /// KW-MUTATE, server-only: CostPayer charged the card's mutate cost (CR 702.140), so it merges with its target
    /// as it resolves. Z, R, U as evoked.
    bool mutateCast = false;
    /// COST-PAID-LKI, server-only, on an ability token: the permanents its cost sacrificed and the cards it discarded,
    /// as they were when the cost was paid (`Sacrificed$CardPower`, `Discarded$CardManaCost`). Empty/unset: the server
    /// did not pay that part. Z: same as xPaid (a new stack entry, or a move to any zone but the stack and the
    /// battlefield); R: no (server-only, nothing the client shows); U: yes (undoing the PayCost clears them).
    std::optional<QList<rules::CardFacts>> paidSacrificed;
    std::optional<QList<rules::CardFacts>> paidDiscarded;
    /// COMBAT-SAC-SOURCE, server-only, on an ability token: the source's block relations copied before a cost
    /// sacrificed it, so a target check after it left the battlefield reads them like a live combat entry. Z:
    /// cleared when the token leaves the stack; R: no (server-only); U: yes (whole-struct snapshot).
    std::optional<CombatBlockSnapshot> combatBlockSnapshot;
    /// The cards an ExileFromGrave cost exiled from a graveyard (`Exiled$CardManaCost`), as they were when paid. Z, R,
    /// U: as paidSacrificed.
    std::optional<QList<rules::CardFacts>> paidExiled;
    /// The cards a `Reveal<N/...>` cost revealed from hand (`Revealed$CardPower`), as they were when paid. Z, R, U: as
    /// paidSacrificed.
    std::optional<QList<rules::CardFacts>> paidRevealed;
    /// The creatures this permanent devoured as it entered (`Count$Devoured`), as they were. Z: cleared when it leaves
    /// the battlefield; R: no (server-only); U: yes (whole-struct snapshot).
    std::optional<QList<rules::CardFacts>> devoured;
    /// The cards a `Return<N/...>` cost returned to hand, as they were on the battlefield
    /// (`ConditionDefined$ Returned`). Z, R, U: as paidSacrificed.
    std::optional<QList<rules::CardFacts>> paidReturned;
    /// The creatures a `tapXType` cost tapped (`Tapped$CardPower`), as they were when tapped. Z, R, U: as
    /// paidSacrificed.
    std::optional<QList<rules::CardFacts>> paidTapped;
    /// The same creatures as objects: the tap leaves them on the battlefield, so `Tapped$CardPower` reads their power
    /// as the ability resolves (CR 608.2h), and the facts above only when one has left. Z, R, U: as paidSacrificed.
    QList<RememberedObject> paidTappedObjects;
    /// DR2j: the same cards as objects, so a reflexive trigger's `RememberObjects$ Sacrificed|Discarded` can carry
    /// them. Recorded after the cost moved them. Z, R, U: as paidSacrificed.
    QList<RememberedObject> paidSacrificedObjects;
    QList<RememberedObject> paidDiscardedObjects;
    /// The cards an ExileFromGrave / Exile cost exiled, as objects, so `Defined$ Exiled` names them (Forge's
    /// spelling of the cost-exiled card). Z, R, U: as paidSacrificed.
    QList<RememberedObject> paidExiledObjects;
    /// PW-LOYALTY, server-only: the game's turn epoch when a loyalty cost was last paid (-1: never). Z: when the
    /// permanent enters the battlefield (resetOnEnterBattlefield, automated games only); R: no; U: yes.
    int loyaltyPaidEpoch = -1;
    /// W23-1 NumLoyaltyAct: loyalty abilities activated from this permanent in turn loyaltyPaidEpoch (a card may
    /// activate more than one with a `Twice$` / `Additional$` static). Z, R, U: as loyaltyPaidEpoch.
    int loyaltyPaidCount = 0;
    /// ACTIVATION-LIMIT, server-only: activations of each activated ability (by `A:` index) in the turn whose epoch is
    /// activationEpoch. Z: when the permanent enters the battlefield (automated games only); R: no; U: yes.
    int activationEpoch = -1;
    QMap<int, int> activationCounts;
    /// The epoch a count that no turn change clears is kept under (a trigger's `GameActivationLimit$`).
    static constexpr int kGameEpoch = -2;
    /// ACTIVATION-LIMIT, server-only: the game-long counts (GameActivationLimit$), keyed like activationCounts but
    /// kept for the whole game. Z: when the permanent enters the battlefield; R: no; U: yes.
    QMap<int, int> gameActivationCounts;
    /// On an ability token: its activation was counted against its source and not taken back yet; `resolving` is set
    /// while the resolver runs, so the token leaving the stack then is not a decline. Z: activationCounted on leaving
    /// the stack (not while resolving); R: no; U: yes.
    /// `resolving` is transient and never touched by a zone change; U: no, kept live (it belongs to the resolver
    /// running now, not to the card's history).
    int activationCountedEpoch = -1;
    bool activationCounted = false;
    QString activationCountedEffectKey;
    bool resolving = false;
    /// PHASING: the permanent is phased out (treated as though it does not exist) and whether it phased out indirectly,
    /// with the permanent it is attached to. Z: any move off the battlefield; R: phased_out; U: no, kept live (an undo
    /// never changes whether a permanent exists; the Phases handler's own undo clears what it set).
    bool phasedOut = false;
    bool phasedOutIndirectly = false;
    /// PHASING: "phases out until ..." (`WontPhaseInNormal$`): the untap step leaves it phased out. Z: phasing in, any
    /// move off the battlefield; R: no, the clients only see phased_out; U: no, kept live with phasedOut.
    bool phasedOutHeld = false;
    /// PUMP-HIDDEN-KW, server-only: the card's `doesntUntap` mark was put there by "doesn't untap during its
    /// controller's next untap step", so the controller's next untap-all clears it instead of keeping it. A manual
    /// doesn't-untap toggle leaves this false. Z: any reset (resetState also clears doesntUntap itself); R: through the
    /// doesnt_untap attribute (the mark is on the card, this only says it is one-shot); U: yes (restore() with the
    /// snapshot; the Pump step's own undo puts the attribute back).
    bool doesntUntapOnce = false;
    /// OPT-ATTACK-COST: the permanent was exerted (an OptionalAttackCost offer was resolved) and has not yet skipped
    /// its controller's next untap step; that step clears it. Z: any reset and any move off the battlefield; R:
    /// exerted; U: yes.
    bool exerted = false;
    /// Undiscovered Paradise: a mana ability marked the permanent to return to its owner's hand at its controller's
    /// next untap step. Z: any reset and any move off the battlefield; R: no; U: yes.
    bool returnAtUntap = false;
    /// KW-RENOWN (CR 702.111): the creature has become renowned (its Renown combat damage was dealt). Lasts while
    /// the permanent stays; a change of control keeps it. Z: any reset and any move off the battlefield; R: no
    /// (server-only until a client field exists); U: yes (whole-struct snapshot; the renown undo step clears it).
    bool renowned = false;
    /// KW-RIOT (CR 702.136): the permanent entered with haste by its choice (Riot's `Animate | Keywords$ Haste |
    /// Duration$ Permanent` branch). A property of this object, so a change of control keeps it. Z: any reset and any
    /// move off the battlefield; R: no (server-only; grantedKeywordsOf recomputes haste from it); U: yes (whole-struct
    /// snapshot; the enter-haste undo step clears it).
    bool enterHaste = false;
    /// KW-TRIBUTE (CR 702.104): the opponent paid tribute as this permanent entered (put the counters on it), which
    /// "if tribute wasn't paid" reads. Z: any reset and any move off the battlefield; R: no (server-only); U: yes
    /// (whole-struct snapshot; the tribute undo step clears it).
    bool tributePaid = false;
    /// KW-TRIBUTE: the opponent was asked and declined to pay (the "no counters" answer). "If tribute wasn't paid"
    /// reads this, not the absence of tributePaid, so a Tribute left to the player (several opponents, a cancelled
    /// prompt) never fires it on its own. Z: same as tributePaid; R: no; U: yes (the tribute undo step clears it).
    bool tributeDeclined = false;
    /// TRIGGER-VALID-SADDLE (CR 702.171): the game's turn epoch in which this Mount was saddled, -1 when it never was.
    /// It is saddled while that epoch is the current one, so it ends with the turn without a cleanup step. Z: any move
    /// off the battlefield (a new object is not saddled); R: no (server-only, factsOf exposes it to `IsSaddled`
    /// triggers); U: yes (whole-struct snapshot; the Saddle step's own undo puts it back).
    int saddledEpoch = -1;
    /// KW-SADDLE: the turn epoch in which this creature was tapped to saddle a Mount (-1 never), and the ids of the
    /// Mounts it saddled then. "A creature that saddled it this turn" reads these. Z: any move off the battlefield;
    /// R: no; U: yes (whole-struct snapshot; the Saddle cost's own undo puts the record back).
    int saddlerEpoch = -1;
    QList<int> saddledMountIds;
    /// KW-CREW (CR 702.122): the game's turn epoch in which this Vehicle was crewed, -1 when it never was. It was
    /// crewed this turn while that epoch is the current one, so the record ends with the turn without a cleanup step.
    /// Z: any move off the battlefield (a new object was not crewed); R: no (server-only, factsOf exposes it to
    /// `CrewedThisTurn`); U: yes (whole-struct snapshot; the Crew resolve's own undo puts it back).
    int crewedEpoch = -1;
    /// KW-CREW: how many creatures crewed this Vehicle for the crew ability now resolving (the cost was paid, the
    /// resolve has not run yet). Read and cleared when the resolve notes BecomesCrewed. Z: any move off the
    /// battlefield; R: no; U: yes (whole-struct snapshot).
    int pendingCrewCount = 0;
    /// ALTER-ATTRIBUTE: the permanent is suspected (CR 701.60: it has menace and can't block). It lasts until it is no
    /// longer suspected or leaves the battlefield. Z: any reset and any move off the battlefield; R: suspected;
    /// U: yes (restore() with the snapshot; the AlterAttribute step's own undo clears what it set).
    bool suspected = false;
    /// PREPARED-1 (CR 723.3a): the permanent has the prepared designation. It lasts until it is unprepared or leaves
    /// the battlefield; a change of control keeps it. Z: any reset and any move off the battlefield; R: no (server-only
    /// until ServerInfo_Card has a field for it); U: yes (restore() with the snapshot; the AlterAttribute step's undo).
    bool prepared = false;
    /// t5b-attribute-flags: a Case's solved designation. It lasts while the permanent stays on the battlefield; a
    /// change of control keeps it. Z: any reset and any move off the battlefield; R: no (server-only until
    /// ServerInfo_Card has a field for it); U: yes (restore() with the snapshot; the AlterAttribute step's undo).
    bool solved = false;
    /// t5b-attribute-flags: the plotted designation of a card in exile. It ends when the card leaves exile (a plot
    /// cast included). Z: any move; R: no (server-only); U: yes (restore() with the snapshot; the AlterAttribute
    /// step's undo).
    bool plotted = false;
    /// t5b-attribute-flags: the harnessed designation of a permanent. It lasts while the permanent stays on the
    /// battlefield. Z: any reset and any move off the battlefield; R: no (server-only); U: yes (restore() with the
    /// snapshot; the AlterAttribute step's undo).
    bool harnessed = false;
    /// TRIGGER-MODES-4: the face names of a Room's unlocked doors (a Room has two; the others are locked). A cast Room
    /// enters with the half it was cast as unlocked; switching it to a locked half on the battlefield unlocks that one.
    /// Z: any move off the battlefield; R: unlocked_doors; U: yes (restore() with the snapshot; a resolve's undo moves
    /// the card off the battlefield, which clears it).
    QStringList unlockedDoors;
    /// TRIGGERED-CARD-DEFINED: how many times this object changed zone (rule 400.7: each move makes a new object). An
    /// event record remembers the count to tell whether the card it names is still the same object. Z: counts the
    /// move, never cleared; R: no (server-only); U: yes (restore() brings the count back with the zone).
    int zoneChanges = 0;
    /// TIMESTAMPS (CR 613.7): monotonically increasing game timestamp when this permanent entered the battlefield,
    /// became attached, turned face up/down, or transformed (0: off the battlefield or unstamped).
    /// Z: cleared on leaving the battlefield; R: no (server-only); U: yes (restore() copies the struct).
    quint64 timestamp = 0;
    /// MUST-TARGET (CR 601.2c): game timestamp when this object last arrived on the stack (0: unknown), so a static
    /// that came after it was cast doesn't bind the targets it already chose. Z: no; R: no (server-only); U: yes.
    quint64 stackStamp = 0;
    /// LAYER-2-CONTROL (CR 110.2): the player id that controlled this permanent when it entered the battlefield,
    /// -1 off the battlefield. Preserved across battlefield control changes; cleared on leaving TABLE.
    /// Z: cleared on leaving TABLE; R: no (server-only); U: yes (restore() copies the struct).
    int defaultControllerId = -1;
    /// EXHAUST: the exhaust abilities this object has activated ("A:<index>" or a granted ability's key). Z: cleared by
    /// any change of zone (a new object); R: no (server-only); U: yes (restore()).
    QSet<QString> exhausted;
    /// EXHAUST, on an ability token: what it exhausted, and the source's zoneChanges then, to give the use back if the
    /// ability is taken back. Z: cleared when the token leaves the stack other than by resolving; U: yes.
    QString exhaustKey;
    int exhaustSourceZoneChanges = 0;
    /// LKI (CR 113.7a): on an ability or trigger token, the source's zoneChanges when the token was put on the stack,
    /// so a history lookup keyed by the source object still finds it after the source has left; -1 when unknown (a
    /// grouped offer moved on to another member). Z: cleared with the token; R: no (server-only); U: yes (restore()).
    int offeredSourceZoneChanges = -1;
    /// LKI (CR 113.7a): on an ability or trigger token, whether its source was a permanent on the battlefield when the
    /// token was put on the stack. A non-battlefield source that later changes zone reads where it is, not as left.
    bool offeredSourceOnBattlefield = false;
    /// Never-reused serial of the source card recorded on this ability/trigger token (0: unknown). Survives a retired
    /// token being deleted (deleteLater) or undone so `ExiledWith` still identifies the exact source object (CR 400.7).
    quintptr offeredSourceSerial = 0;
    /// LKI (CR 608.2h / 400.7): on an ability or trigger token, the number its source had chosen when the token was put
    /// on the stack (t8-742); unset when the source had none. Z: cleared with the token; R: no (server-only); U: yes.
    std::optional<int> offeredChosenNumber;
    /// LKI (CR 113.7a / 608.2h): on an ability or trigger token, the source permanent's facts as they were when it
    /// last left the battlefield (or when an activated ability was put on the stack, before its cost was paid). Kept so
    /// a source that has left still deals damage with the keywords it had there. Z: cleared with the token; R: no
    /// (server-only); U: yes (restore() copies the struct).
    std::optional<rules::CardFacts> offeredSourceFacts;
    /// DIG-WITHMAYLOOK: the players who may look at this card while it is face down in exile (Forge's
    /// addMayLookFaceDownExile, for WithMayLook$). Their zone view shows the real card; everyone else keeps a card
    /// back. Z: any zone change; R: no (server-only); U: yes (the move back to the library clears it).
    QSet<int> mayLookFaceDownPlayers;

    /// What Server_Card::resetState() does to the rules fields: a new object as far as the rules are concerned.
    /// @p keepAnnotations keeps the chosen type and colour (a move onto the stack keeps them).
    void resetPermanent(bool keepAnnotations);
    /// The zone-dependent clearing for a move from @p fromZone to @p toZone (names from ZoneNames).
    void resetOnZoneChange(const QString &fromZone, const QString &toZone);
    /// What paying for a cast recorded (X, mana spent, convoke, alternative and additional costs, the objects paid
    /// with, spendMatchesPrintedCost): cleared for a new cast and when the card leaves the stack and battlefield.
    void clearCastPayment();
    /// The modes, announced numbers and splices chosen for a cast: cleared for a new cast and off the stack.
    void clearCastChoices();
    /// A permanent entering the battlefield under the rules engine: no loyalty ability used, no activations counted.
    void resetOnEnterBattlefield();
    /// Zeroes the activation counts for every turn.
    void clearActivations();
    /// Fills the rules part of a client's view of a card. @p faceDown hides the face; @p onBattlefield gates summoning
    /// sickness.
    void fillInfo(ServerInfo_Card *info, bool faceDown, bool onBattlefield) const;
    /// What undo captures: a copy of the whole state.
    [[nodiscard]] CardRulesState snapshot() const
    {
        return *this;
    }
    /// Puts back the whole snapshot except what the U notes mark "kept live": activeFace, summoningSick and damage
    /// (restoreCardState compares them with its snapshot and re-sends them as attribute events) and `resolving`.
    void restore(const CardRulesState &snap);
    /// The chosen type and colour joined for display ("Elf, Red"); empty when nothing is chosen.
    [[nodiscard]] QString chosenSummary() const;
};

/// G1a: one member of a grouped trigger offer: what the offer token shows for it while it is the current member (its
/// event record, the watcher permanent that set it off, and that permanent's paid X).
struct OfferedMember
{
    TriggerEventRecord event;
    QPointer<Server_ArrowTarget> source; ///< a Server_Card; null for a watcher that left (its face is found by name)
    int xPaid = -1;
    /// The id the offer token had when it made this member, once another token took it in (a merge); -1 for a member
    /// that has always been on the token that holds it. Lets an undo of what made the offer find the member again.
    int originId = -1;
    /// Last known information (CR 113.7a): the player the source had chosen when the member was put on the stack.
    int chosenPlayerId = -1;
    /// Last known information: the number the source had chosen when the member was put on the stack (`powerEQChosen`).
    std::optional<int> chosenNumber;
    /// LKI (CR 113.7a): the source's zone-change count when the member was offered, and whether it was then a
    /// battlefield permanent (a leaver's source was on the battlefield when it triggered).
    int sourceZoneChanges = -1;
    bool sourceOnBattlefield = false;
    quintptr sourceSerial = 0;
};

class Server_Card : public Server_ArrowTarget
{
    Q_OBJECT
    friend struct gamestate::Access; // game_state_snapshot.cpp: whole-card capture and restore
private:
    Server_CardZone *zone;
    int lastTablePlayerId = -1; ///< transient: tracks TABLE -> TABLE player transitions for ManualOverride detection
    /// OWNED-BY: the player who owns this card, set once when it is created and never changed (a control change
    /// moves it between battlefields, the owner stays). -1 means unknown, never "not yours".
    int ownerPlayerId = -1;
    /// Fell off a permanent that left the battlefield (#1179); see getHostLeftBattlefield.
    bool hostLeftBattlefield = false;
    int id;
    /// Never-reused identity of this object: survives an undo that makes a token again, so old records still
    /// name the same game object even if its address or id is reused.
    quintptr serial;
    /// #4501: the id this object had while controlled by a player, by that player's id, kept across a battlefield or
    /// stack control change so a return to that player can give the old id back. Cleared on any zone change.
    QMap<int, int> previousCardIds;
    int coord_x, coord_y;
    int freeX = -1, freeY = -1;
    CardRef cardRef;
    QString foil; ///< DECK-FOIL: see getFoil()
    QMap<int, int> counters;
    QMap<int, QString> counterTypes; ///< names of the counters set by name, by id (unnamed ones are absent)
    /// STICKERSHEET: the stickers put on this card, as rules::StickerSpec::label() writes them. Cleared with the
    /// counters when the card changes zone (resetState).
    QStringList stickers;
    void nameCanonicalCounter(int id);
    bool tapped;
    bool attacking;
    bool facedown;
    QString color;
    QString ptString;
    // Automated P/T (docs/forge-rules.md, "Automated P/T"): the client's base for cards with no script P/T, and
    // whether a manual P/T edit stops the server from recomputing ptString. Both are cleared by resetState().
    QString basePT;
    bool ptOverride;
    /// #1212: what the player's P/T edits added on top of the automated P/T; statics still apply under it.
    int manualPowerDelta = 0;
    int manualToughnessDelta = 0;
    QString annotation;
    bool destroyOnZoneChange;
    QString tokenScript;     ///< Token script file name this card was made from (server-only); empty otherwise.
    QString tokenTypes;      ///< Type line of the token script face, sent with tokenScript (server-only).
    QStringList manualTypes; ///< Explicit/agreed types for a manual token without a unique tokenScript (server-only);
                             ///< empty otherwise.
    bool doesntUntap;
    // Commander format: set when the card is designated a commander. Survives zone changes
    // (unlike counters/PT/annotation, which resetState() clears) because the object persists.
    bool commander;

    Server_Card *parentCard;
    QList<Server_Card *> attachedCards;
    /// CURSE-ATTACH: the id of the player this permanent enchants (a Curse's `K:Enchant:Player`/`Enchant:Opponent`),
    /// -1 when it enchants no player. Mutually exclusive with parentCard (a permanent enchants a card or a player,
    /// never both). Z: any zone change (cleared the same way parentCard is: a move to a different zone name);
    /// R: attach_player_id, with attach_card_id left at its default (-1) to tell a player-attach from a card one;
    /// U: no, the Attach handler's own undo step puts it back (as for parentCard, which Command_AttachCard restores).
    int enchantedPlayerId = -1;
    /// GRAVE-HOST: the card in a graveyard this Aura enchants (Animate Dead, Dance of the Dead) and that graveyard's
    /// owner, -1 when none. Mutually exclusive with parentCard and enchantedPlayerId. Z: cleared on a move to a
    /// different zone name; R: not sent (no client attach shape for a graveyard host); U: the Attach handler's undo.
    int enchantedGraveCardId = -1;
    int enchantedGraveOwnerId = -1;
    /// GRAVE-HOST: the graveyard card's zone-change count when recorded, so a card that left that graveyard and
    /// came back (CR 400.7) is not taken for the same object (-1: not recorded).
    int enchantedGraveZoneChanges = -1;
    /// GRAVE-HOST: the host card's serial (getSerial()) when recorded (0: unknown). The card keeps its serial when it
    /// changes zones under another player's control and only its id changes, so an undo can follow it (#4643: a
    /// serial, never an address, so a deleted host's address reused by a new card is not taken for it).
    quintptr enchantedGraveHostObject = 0;
    Server_Card *stashedCard;
    // Merged permanents (mutate, CR 702.140 / 730): the cards merged into this one, oldest first, owned by it and in
    // no zone (like stashedCard). mergedTop says which component is on top: 0 = this card, n = mergedCards[n - 1].
    // Object state, not CardRulesState: a snapshot must not copy the owning pointers.
    QList<Server_Card *> mergedCards;
    int mergedTop = 0;

public:
    /// KW-MUTATE leaving (CR 730.3): when a merged permanent leaves the battlefield every component goes to the same
    /// zone as its own card; this remembers them so the undo of that leave merges them back. Object state (not
    /// CardRulesState): it must survive resetOnZoneChange. Valid only while the host's zoneChanges is hostChanges + 1.
    struct DepartedMerge
    {
        int hostChanges = -1;
        int ownerId = -1; ///< the player whose zone took the components
        QString zone;
        int oldTop = 0;
        QList<int> oldIds; ///< each component's id while merged, oldest first
        QList<int> newIds; ///< the id it has in the zone

        bool operator==(const DepartedMerge &o) const
        {
            return hostChanges == o.hostChanges && ownerId == o.ownerId && zone == o.zone && oldTop == o.oldTop &&
                   oldIds == o.oldIds && newIds == o.newIds;
        }
    };
    DepartedMerge departedMerge;

private:
    // Automated card effects, server-only (not in ServerInfo_Card): a token on a stack that stands for one of
    // its source card's triggers. offeredTrigger indexes the source face's triggers, or is -1 for any other card.
    int offeredTrigger = -1;
    QString offeredTriggerSvar; ///< ImmediateTrigger: Execute$ SVar name on the face (when offeredTrigger ==
                                ///< kImmediateTriggerOffer)
    QPointer<Server_ArrowTarget> offeredTriggerSource; // a Server_Card; QPointer needs the complete base type
    // TRIG-CTX: what the trigger event was about (player, spell mana value, owner, amount, card, spell), in one
    // record. Filled where the offer is created (server_trigger_offers.cpp); read through getOfferedEvent() or the
    // per-field accessors below.
    TriggerEventRecord offeredEvent;
    /// SPAWNER-REF: the event record of the trigger that spawned this link (a reflexive trigger's parent or a delayed
    /// trigger's creator), for `Defined$ Spawner>...`. Kept beside @ref offeredEvent: the link's own event stays what
    /// the bare `Triggered*` names read. Empty for every offer that was not spawned by one.
    TriggerEventRecord spawnerEvent;
    bool spawnerEventSet = false;
    /// G1a: the members of a grouped trigger offer after the current one (offeredEvent and offeredTriggerSource), in
    /// the order they resolve. Empty for every other token. Z: the token (gone with it, so declining declines the
    /// group); R: no (the count is offer_count in the card info); U: yes (the resolve record names the member it took).
    QList<OfferedMember> offeredQueue;
    /// The origin of the current member (see OfferedMember::originId); -1 while it is this token's own.
    int offeredOriginId = -1;
    /// CR 113.7a / 608.2h: the player the source permanent had chosen when this ability was put on the stack, read
    /// as `ChosenPlayer` at resolution even if the source has left, been blinked or ceased to exist. -1: none.
    int offeredChosenPlayerId = -1;
    // An ability token (Command_ActivateAbility): the index of the `A:` line on the source face, or -1. It
    // shares offeredTriggerSource with a trigger offer, and a token is one or the other.
    int offeredAbility = -1;
    int riderActivationIndex = -1;
    /// What the activation was (`Event::activationKinds`), kept so a second note of it (once the tapped cards are
    /// chosen) tells watchers the same.
    QStringList offeredActivationKinds;
    bool offeredCantCopy = false; ///< see getOfferedCantCopy
    /// R6a: the card that granted this ability token (a Continuous `AddAbility$`), read by `Defined$ OriginalHost`
    /// and an `OriginalHost` cost part. Null for a printed ability. Z: none (an ability token only exists on a
    /// stack); R: no; U: yes (kept with the token, like offeredTriggerSource).
    QPointer<Server_ArrowTarget> originalHost;
    /// The per-card rules state (see CardRulesState): everything the rules engine tracks on a card beyond its
    /// board attributes.
    CardRulesState rules;

public:
    /// Every field of this card (board attributes, links, offer data and the whole CardRulesState) as a value.
    [[nodiscard]] Server_CardState captureAll() const;
    /// Puts back ALL of @p state in place, including what CardRulesState::restore() keeps live (activeFace,
    /// summoningSick, damage, resolving, phasing). Writes the fields directly: no events, no triggers, no zone
    /// bookkeeping.
    void restoreAll(const Server_CardState &state);
    Server_Card(const CardRef &cardRef, int _id, int _coord_x, int _coord_y, Server_CardZone *_zone = nullptr);
    ~Server_Card() override;

    Server_CardZone *getZone() const
    {
        return zone;
    }
    void setZone(Server_CardZone *_zone);
    int getDefaultControllerId() const
    {
        return rules.defaultControllerId;
    }
    void setDefaultControllerId(int playerId)
    {
        rules.defaultControllerId = playerId;
    }
    int getOwnerPlayerId() const
    {
        return ownerPlayerId;
    }
    void setOwnerPlayerId(int playerId)
    {
        ownerPlayerId = playerId;
    }

    int getId() const
    {
        return id;
    }
    /// Never-reused identity of this card (or ability token), used by turn history, undo entries and put-back effects.
    quintptr getSerial() const
    {
        return serial;
    }
    /// Undo making a token again: the new object takes over the identity of the one it replaces.
    void adoptSerial(quintptr oldSerial)
    {
        if (oldSerial != 0) {
            serial = oldSerial;
        }
    }
    CardRef getCardRef() const
    {
        return cardRef;
    }
    QString getProviderId() const
    {
        return cardRef.providerId;
    }
    /// IN-GAME-PRINTING: the printing (art) this card shows for the rest of the game; the deck is unchanged.
    void setProviderId(const QString &providerId)
    {
        cardRef.providerId = providerId;
    }
    /// DECK-FOIL: the foil finish from the card's deck entry; empty for non-foil (tokens never are).
    QString getFoil() const
    {
        return foil;
    }
    void setFoil(const QString &_foil)
    {
        foil = _foil;
    }
    int getX() const
    {
        return coord_x;
    }
    int getY() const
    {
        return coord_y;
    }
    QString getName() const
    {
        return cardRef.name;
    }
    const QMap<int, int> &getCounters() const
    {
        return counters;
    }
    int getCounter(int counter_id) const
    {
        return counters.value(counter_id, 0);
    }
    const QStringList &getStickers() const
    {
        return stickers;
    }
    void removeLastSticker()
    {
        if (!stickers.isEmpty()) {
            stickers.removeLast();
        }
    }
    void removeSticker(const QString &label)
    {
        stickers.removeOne(label);
    }
    void addSticker(const QString &label)
    {
        stickers.append(label);
    }
    bool getTapped() const
    {
        return tapped;
    }
    bool getAttacking() const
    {
        return attacking;
    }
    bool getFaceDown() const
    {
        return facedown;
    }
    /// DIG-WITHMAYLOOK: @p playerId may look at this card while it is face down in exile.
    void addMayLookFaceDown(int playerId)
    {
        if (playerId >= 0) {
            rules.mayLookFaceDownPlayers.insert(playerId);
        }
    }
    bool mayLookFaceDown(int playerId) const
    {
        return playerId >= 0 && rules.mayLookFaceDownPlayers.contains(playerId);
    }
    QString getColor() const
    {
        return color;
    }
    QString getPT() const
    {
        return ptString;
    }
    QString getBasePT() const
    {
        return basePT;
    }
    bool getPtOverride() const
    {
        return ptOverride;
    }
    int getManualPowerDelta() const
    {
        return manualPowerDelta;
    }
    int getManualToughnessDelta() const
    {
        return manualToughnessDelta;
    }
    bool hasManualPtDelta() const
    {
        return manualPowerDelta != 0 || manualToughnessDelta != 0;
    }
    QString getAnnotation() const
    {
        return annotation;
    }
    int getDamage() const
    {
        return rules.damage;
    }
    bool getSummoningSick() const
    {
        return rules.summoningSick;
    }
    /// PHASING: true while the permanent is phased out. Rules code asks serverrules::exists(card) instead.
    int getZoneChanges() const
    {
        return rules.zoneChanges;
    }
    /// Restores the zone-change count when an undo moves a card back to the zone it left, matching the snapshot path.
    void setZoneChanges(int n)
    {
        rules.zoneChanges = n;
    }
    /// The source's zoneChanges when this ability/trigger token was put on the stack; -1 when unknown.
    int getOfferedSourceZoneChanges() const
    {
        return rules.offeredSourceZoneChanges;
    }
    /// The number the source had chosen when this token was put on the stack (LKI); unset when it had none.
    std::optional<int> getOfferedChosenNumber() const
    {
        return rules.offeredChosenNumber;
    }
    void setOfferedChosenNumber(std::optional<int> n)
    {
        rules.offeredChosenNumber = n;
    }
    void setOfferedSourceZoneChanges(int n)
    {
        rules.offeredSourceZoneChanges = n;
    }
    bool isOfferedSourceOnBattlefield() const
    {
        return rules.offeredSourceOnBattlefield;
    }
    void setOfferedSourceOnBattlefield(bool value)
    {
        rules.offeredSourceOnBattlefield = value;
    }
    quintptr getOfferedSourceSerial() const
    {
        return rules.offeredSourceSerial;
    }
    void setOfferedSourceSerial(quintptr value)
    {
        rules.offeredSourceSerial = value;
    }
    const std::optional<rules::CardFacts> &getOfferedSourceFacts() const
    {
        return rules.offeredSourceFacts;
    }
    void setOfferedSourceFacts(const rules::CardFacts &facts)
    {
        rules.offeredSourceFacts = facts;
    }
    quint64 getStackStamp() const
    {
        return rules.stackStamp;
    }
    quint64 getTimestamp() const
    {
        return rules.timestamp;
    }
    void setTimestamp(quint64 _timestamp)
    {
        rules.timestamp = _timestamp;
    }
    bool getPhasedOut() const
    {
        return rules.phasedOut;
    }
    bool getExerted() const
    {
        return rules.exerted;
    }
    bool isSuspected() const
    {
        return rules.suspected;
    }
    const QStringList &getUnlockedDoors() const
    {
        return rules.unlockedDoors;
    }
    void setUnlockedDoors(const QStringList &doors)
    {
        rules.unlockedDoors = doors;
    }
    bool isPrepared() const
    {
        return rules.prepared;
    }
    void setPrepared(bool value)
    {
        rules.prepared = value;
    }
    /// t5b-attribute-flags: the Case is solved, the exiled card is plotted, the permanent is harnessed.
    bool isSolved() const
    {
        return rules.solved;
    }
    void setSolved(bool value)
    {
        rules.solved = value;
    }
    bool isPlotted() const
    {
        return rules.plotted;
    }
    void setPlotted(bool value)
    {
        rules.plotted = value;
    }
    bool isHarnessed() const
    {
        return rules.harnessed;
    }
    void setHarnessed(bool value)
    {
        rules.harnessed = value;
    }
    void setSuspected(bool value)
    {
        rules.suspected = value;
    }
    void setExerted(bool value)
    {
        rules.exerted = value;
    }
    bool getReturnAtUntap() const
    {
        return rules.returnAtUntap;
    }
    void setReturnAtUntap(bool value)
    {
        rules.returnAtUntap = value;
    }
    bool isRenowned() const
    {
        return rules.renowned;
    }
    void setRenowned(bool value)
    {
        rules.renowned = value;
    }
    bool hasEnterHaste() const
    {
        return rules.enterHaste;
    }
    void setEnterHaste(bool value)
    {
        rules.enterHaste = value;
    }
    bool isTributePaid() const
    {
        return rules.tributePaid;
    }
    void setTributePaid(bool value)
    {
        rules.tributePaid = value;
    }
    bool isTributeDeclined() const
    {
        return rules.tributeDeclined;
    }
    void setTributeDeclined(bool value)
    {
        rules.tributeDeclined = value;
    }
    /// TRIGGER-VALID-SADDLE: saddled in the turn with epoch @p epoch (Server_Game::getTurnEpoch).
    bool isSaddled(int epoch) const
    {
        return rules.saddledEpoch >= 0 && rules.saddledEpoch == epoch;
    }
    /// KW-SADDLE: this creature was tapped to saddle the Mount with id @p mountId in the turn with epoch @p epoch.
    bool hasSaddledMount(int epoch, int mountId) const
    {
        return rules.saddlerEpoch >= 0 && rules.saddlerEpoch == epoch && rules.saddledMountIds.contains(mountId);
    }
    int getSaddlerEpoch() const
    {
        return rules.saddlerEpoch;
    }
    const QList<int> &getSaddledMountIds() const
    {
        return rules.saddledMountIds;
    }
    void setSaddlerRecord(int epoch, const QList<int> &mountIds)
    {
        rules.saddlerEpoch = epoch;
        rules.saddledMountIds = mountIds;
    }
    int getSaddledEpoch() const
    {
        return rules.saddledEpoch;
    }
    void setSaddledEpoch(int epoch)
    {
        rules.saddledEpoch = epoch;
    }
    /// KW-CREW: crewed in the turn with epoch @p epoch (Server_Game::getTurnEpoch).
    bool isCrewed(int epoch) const
    {
        return rules.crewedEpoch >= 0 && rules.crewedEpoch == epoch;
    }
    int getCrewedEpoch() const
    {
        return rules.crewedEpoch;
    }
    void setCrewedEpoch(int epoch)
    {
        rules.crewedEpoch = epoch;
    }
    int getPendingCrewCount() const
    {
        return rules.pendingCrewCount;
    }
    void setPendingCrewCount(int count)
    {
        rules.pendingCrewCount = count;
    }
    /// PHASING: phased out because the permanent it is attached to did; it phases in with that permanent only.
    bool getPhasedOutIndirectly() const
    {
        return rules.phasedOut && rules.phasedOutIndirectly;
    }
    bool getDoesntUntap() const
    {
        return doesntUntap;
    }
    bool getDoesntUntapOnce() const
    {
        return rules.doesntUntapOnce;
    }
    void setDoesntUntapOnce(bool once)
    {
        rules.doesntUntapOnce = once;
    }
    bool getDestroyOnZoneChange() const
    {
        return destroyOnZoneChange;
    }
    void setCastInfo(const QString &fromZone, int taxOwed)
    {
        rules.castFromZone = fromZone;
        rules.castTaxOwed = taxOwed;
    }
    /// CAST-OPTION: the option this spell was cast with and whether it leaves the stack into exile.
    const QString &getCastOption() const
    {
        return rules.castOption;
    }
    bool getCastOptionExilesOnLeave() const
    {
        return rules.castOptionExilesOnLeave;
    }
    const QString &getCastOptionLeaveReason() const
    {
        return rules.castOptionLeaveReason;
    }
    void setCastOption(const QString &key, bool exilesOnLeave = false, const QString &leaveReason = QString())
    {
        rules.castOption = key;
        rules.castOptionExilesOnLeave = exilesOnLeave;
        rules.castOptionLeaveReason = leaveReason;
    }
    enum MadnessState
    {
        MadnessNone = 0,
        MadnessPending = 1,
        MadnessCast = 2,
    };
    int getMadness() const
    {
        return rules.madness;
    }
    void setMadness(int state)
    {
        rules.madness = state;
    }
    const QString &getEnteredCastFrom() const
    {
        return rules.enteredCastFrom;
    }
    const QList<int> &getEnteredAnnouncedCounts() const
    {
        return rules.enteredAnnouncedCounts;
    }
    /// MODES-AT-CAST: the modes chosen at cast (valid when getCastModesChosen()).
    bool getCastModesChosen() const
    {
        return rules.castModesChosen;
    }
    const QStringList &getCastModes() const
    {
        return rules.castModes;
    }
    void setCastModes(const QStringList &modes)
    {
        rules.castModes = modes;
        rules.castModesChosen = true;
    }
    /// 17b: the additional cost chosen at cast (-1: not chosen).
    int getExtraCostChoice() const
    {
        return rules.extraCostChoice;
    }
    void setExtraCostChoice(int index)
    {
        rules.extraCostChoice = index;
    }
    /// ANNOUNCED-NUMBER / ANNOUNCED-COST: see CardRulesState::announcedNumber.
    int getAnnouncedNumber() const
    {
        return rules.announcedNumber;
    }
    void setAnnouncedNumber(int value)
    {
        rules.announcedNumber = value;
    }
    const QList<int> &getAnnouncedCounts() const
    {
        return rules.announcedCounts;
    }
    void setAnnouncedCounts(const QList<int> &counts)
    {
        rules.announcedCounts = counts;
    }
    /// SPLICE: the cards spliced onto this spell at cast (empty: none), and whether the offer was answered.
    const QList<int> &getSplicedCardIds() const
    {
        return rules.splicedCardIds;
    }
    bool getSpliceChosen() const
    {
        return rules.spliceChosen;
    }
    [[nodiscard]] const QStringList &getSplicedCardNames() const
    {
        return rules.splicedCardNames;
    }
    void setSplicedCardIds(const QList<int> &ids, const QStringList &names = {})
    {
        rules.splicedCardIds = ids;
        rules.splicedCardNames = names;
        rules.spliceChosen = true;
    }
    int getForetoldEpoch() const
    {
        return rules.foretoldEpoch;
    }
    /// KW-FORETELL: the foretell cost a hand grant gave the card when it was foretold, empty for a printed one.
    const QString &getForetoldGrantedCost() const
    {
        return rules.foretoldGrantedCost;
    }
    void setForetoldGrantedCost(const QString &cost)
    {
        rules.foretoldGrantedCost = cost;
    }
    /// KW-CLOAK: this face-down permanent was cloaked (CR 701.58); it has ward {2} while face down and may be turned
    /// face up for its mana cost if it is a creature card.
    bool isCloaked() const
    {
        return rules.cloaked;
    }
    void setCloaked(bool value)
    {
        rules.cloaked = value;
    }
    int getSuspendCastBy() const
    {
        return rules.suspendCastBy;
    }
    bool getEscapeCast() const
    {
        return rules.escapeCast;
    }
    void setEscapeCast(bool value)
    {
        rules.escapeCast = value;
    }
    bool getExileInsteadOfGrave() const
    {
        return rules.exileInsteadOfGrave;
    }
    void setExileInsteadOfGrave(bool value)
    {
        rules.exileInsteadOfGrave = value;
    }
    void setSuspendCastBy(int playerId)
    {
        rules.suspendCastBy = playerId;
    }
    int getExiledByPlayerId() const
    {
        return rules.exiledByPlayerId;
    }
    void setExiledByPlayerId(int playerId)
    {
        rules.exiledByPlayerId = playerId;
    }
    int getSurveilledEpoch() const
    {
        return rules.surveilledEpoch;
    }
    void setSurveilledEpoch(int epoch)
    {
        rules.surveilledEpoch = epoch;
    }
    void setForetoldEpoch(int epoch)
    {
        rules.foretoldEpoch = epoch;
    }
    /// KW-PLOT: the turn epoch the card was plotted in, -1 when it is not.
    int getPlottedEpoch() const
    {
        return rules.plottedEpoch;
    }
    void setPlottedEpoch(int epoch)
    {
        rules.plottedEpoch = epoch;
    }
    int getXPaid() const
    {
        return rules.xPaid;
    }
    void setXPaid(int value)
    {
        rules.xPaid = value;
    }
    int getCostCountersRemoved() const
    {
        return rules.costCountersRemoved;
    }
    void setCostCountersRemoved(int value)
    {
        rules.costCountersRemoved = value;
    }
    int getCostRollResult() const
    {
        return rules.costRollResult;
    }
    const QString &getCostRollName() const
    {
        return rules.costRollName;
    }
    void setCostRollResult(const QString &name, int value)
    {
        rules.costRollName = value < 0 ? QString() : name;
        rules.costRollResult = value;
    }
    const QList<int> &getManaSpent() const
    {
        return rules.manaSpent;
    }
    void setManaSpent(const QList<int> &spent)
    {
        rules.manaSpent = spent;
    }
    int getConvoked() const
    {
        return rules.convoked;
    }
    void setConvoked(int value, QList<RememberedObject> objects = {})
    {
        rules.convoked = value;
        rules.convokedObjects = std::move(objects);
    }
    const QList<RememberedObject> &getConvokedObjects() const
    {
        return rules.convokedObjects;
    }
    bool getSpendMatchesPrintedCost() const
    {
        return rules.spendMatchesPrintedCost;
    }
    void setSpendMatchesPrintedCost(bool value)
    {
        rules.spendMatchesPrintedCost = value;
    }
    const rules::SpentProvenance &getSpentFrom() const
    {
        return rules.spentFrom;
    }
    void setSpentFrom(const rules::SpentProvenance &from)
    {
        rules.spentFrom = from;
    }
    int getAltCostPaid() const
    {
        return rules.altCostPaid;
    }
    void setAltCostPaid(int value)
    {
        rules.altCostPaid = value;
    }
    bool isCleaveCast() const
    {
        return rules.cleaveCast;
    }
    void setCleaveCast(bool value)
    {
        rules.cleaveCast = value;
    }
    const QString &getAltCostKind() const
    {
        return rules.altCostKind;
    }
    void setAltCostKind(const QString &value)
    {
        rules.altCostKind = value;
    }
    int getLoyaltyPaidEpoch() const
    {
        return rules.loyaltyPaidEpoch;
    }
    /// Loyalty abilities activated from this permanent in turn @p epoch (0 in any other turn).
    int getLoyaltyActCount(int epoch) const
    {
        return rules.loyaltyPaidEpoch == epoch ? rules.loyaltyPaidCount : 0;
    }
    /// Counts a loyalty activation in turn @p epoch.
    void recordLoyaltyAct(int epoch)
    {
        rules.loyaltyPaidCount = rules.loyaltyPaidEpoch == epoch ? rules.loyaltyPaidCount + 1 : 1;
        rules.loyaltyPaidEpoch = epoch;
    }
    /// Takes back the latest loyalty activation; @p prevEpoch is what getLoyaltyPaidEpoch() held before the first
    /// activation of the turn.
    void undoLoyaltyAct(int prevEpoch)
    {
        if (rules.loyaltyPaidCount > 1) {
            --rules.loyaltyPaidCount;
        } else {
            rules.loyaltyPaidEpoch = prevEpoch;
            rules.loyaltyPaidCount = 0;
        }
    }
    /// Activations of ability @p abilityIndex during turn @p epoch (0 in any other turn), or ever when @p epoch is
    /// kGameEpoch (GameActivationLimit$).
    int getActivationCount(int abilityIndex, int epoch) const
    {
        if (epoch == CardRulesState::kGameEpoch) {
            return rules.gameActivationCounts.value(abilityIndex, 0);
        }
        return rules.activationEpoch == epoch ? rules.activationCounts.value(abilityIndex, 0) : 0;
    }
    void addActivation(int abilityIndex, int epoch, int delta = 1)
    {
        if (epoch == CardRulesState::kGameEpoch) {
            const int now = qMax(0, rules.gameActivationCounts.value(abilityIndex, 0) + delta);
            if (now == 0) {
                rules.gameActivationCounts.remove(abilityIndex);
            } else {
                rules.gameActivationCounts.insert(abilityIndex, now);
            }
            return;
        }
        if (rules.activationEpoch != epoch) {
            rules.activationEpoch = epoch;
            rules.activationCounts.clear();
        }
        const int now = qMax(0, rules.activationCounts.value(abilityIndex, 0) + delta);
        if (now == 0) {
            rules.activationCounts.remove(abilityIndex);
        } else {
            rules.activationCounts.insert(abilityIndex, now);
        }
    }
    bool isExhausted(const QString &key) const
    {
        return rules.exhausted.contains(key);
    }
    const QSet<QString> &getExhaustedKeys() const
    {
        return rules.exhausted;
    }
    /// EXHAUST-MANA: a mana ability has no ability token; its ManaRecord keeps what an undo needs.
    void exhaust(const QString &key)
    {
        rules.exhausted.insert(key);
    }
    void unexhaust(const QString &key, int zoneChangesThen)
    {
        if (zoneChangesThen == rules.zoneChanges) {
            rules.exhausted.remove(key);
        }
    }
    /// EXHAUST: records that this object activated @p key as ability token @p token.
    void exhaust(const QString &key, Server_Card *token)
    {
        rules.exhausted.insert(key);
        token->rules.exhaustKey = key;
        token->rules.exhaustSourceZoneChanges = rules.zoneChanges;
    }
    /// EXHAUST: ability token @p token was taken back; this object (unless it is a new one since) may activate again.
    void unexhaust(const Server_Card *token)
    {
        if (!token->rules.exhaustKey.isEmpty() && token->rules.exhaustSourceZoneChanges == rules.zoneChanges) {
            rules.exhausted.remove(token->rules.exhaustKey);
        }
    }
    bool isActivationCounted() const
    {
        return rules.activationCounted;
    }
    int getActivationCountedEpoch() const
    {
        return rules.activationCountedEpoch;
    }
    void setActivationCounted(bool value, int epoch = -1)
    {
        rules.activationCounted = value;
        rules.activationCountedEpoch = epoch;
    }
    const QString &getActivationCountedEffectKey() const
    {
        return rules.activationCountedEffectKey;
    }
    void setActivationCountedEffectKey(const QString &key)
    {
        rules.activationCountedEffectKey = key;
    }
    bool isResolving() const
    {
        return rules.resolving;
    }
    void setResolving(bool value)
    {
        rules.resolving = value;
    }
    bool isSpellResolved() const
    {
        return rules.spellResolved;
    }
    void setSpellResolved(bool value)
    {
        rules.spellResolved = value;
    }
    void clearActivations()
    {
        rules.clearActivations();
    }
    int getTimesKicked() const
    {
        return rules.timesKicked;
    }
    int getTimesReplicated() const
    {
        return rules.timesReplicated;
    }
    void setTimesReplicated(int times)
    {
        rules.timesReplicated = times;
    }
    int getTimesCostRepeated() const
    {
        return rules.timesCostRepeated;
    }
    void setTimesCostRepeated(int times)
    {
        rules.timesCostRepeated = times;
    }
    bool isBuybackPaid() const
    {
        return rules.buybackPaid;
    }
    bool isEvoked() const
    {
        return rules.evoked;
    }
    void setEvoked(bool value)
    {
        rules.evoked = value;
    }
    bool isSurged() const
    {
        return rules.surged;
    }
    void setSurged(bool value)
    {
        rules.surged = value;
    }
    bool isBlitzed() const
    {
        return rules.blitzed;
    }
    bool isPrototyped() const
    {
        return rules.prototyped;
    }
    void setPrototyped(bool value)
    {
        rules.prototyped = value;
    }
    bool isDashed() const
    {
        return rules.dashed;
    }
    bool isBestowed() const
    {
        return rules.bestowed;
    }
    void setBestowed(bool value)
    {
        rules.bestowed = value;
    }
    void setDashed(bool value)
    {
        rules.dashed = value;
    }
    bool isImpended() const
    {
        return rules.impended;
    }
    void setImpended(bool value)
    {
        rules.impended = value;
    }
    bool isWarped() const
    {
        return rules.warped;
    }
    void setWarped(bool value)
    {
        rules.warped = value;
    }
    bool isWebSlinged() const
    {
        return rules.webSlinged;
    }
    void setWebSlinged(bool value)
    {
        rules.webSlinged = value;
    }
    void setBlitzed(bool value)
    {
        rules.blitzed = value;
    }
    bool isMayFlashSacrificed() const
    {
        return rules.mayFlashSacrificed;
    }
    void setMayFlashSacrificed(bool value)
    {
        rules.mayFlashSacrificed = value;
    }
    bool isMutateCast() const
    {
        return rules.mutateCast;
    }
    void setMutateCast(bool value)
    {
        rules.mutateCast = value;
    }
    bool isOverloaded() const
    {
        return rules.overloaded;
    }
    void setOverloaded(bool value)
    {
        rules.overloaded = value;
    }
    const std::optional<QList<rules::CardFacts>> &getPaidSacrificed() const
    {
        return rules.paidSacrificed;
    }
    const std::optional<CombatBlockSnapshot> &getCombatBlockSnapshot() const
    {
        return rules.combatBlockSnapshot;
    }
    void setCombatBlockSnapshot(std::optional<CombatBlockSnapshot> snapshot)
    {
        rules.combatBlockSnapshot = std::move(snapshot);
    }
    const std::optional<QList<rules::CardFacts>> &getPaidDiscarded() const
    {
        return rules.paidDiscarded;
    }
    const std::optional<QList<rules::CardFacts>> &getPaidExiled() const
    {
        return rules.paidExiled;
    }
    const std::optional<QList<rules::CardFacts>> &getDevoured() const
    {
        return rules.devoured;
    }
    void setDevoured(std::optional<QList<rules::CardFacts>> facts)
    {
        rules.devoured = std::move(facts);
    }
    const std::optional<QList<rules::CardFacts>> &getPaidReturned() const
    {
        return rules.paidReturned;
    }
    const std::optional<QList<rules::CardFacts>> &getPaidRevealed() const
    {
        return rules.paidRevealed;
    }
    void setPaidRevealed(std::optional<QList<rules::CardFacts>> revealed)
    {
        rules.paidRevealed = std::move(revealed);
    }
    const std::optional<QList<rules::CardFacts>> &getPaidTapped() const
    {
        return rules.paidTapped;
    }
    const QList<RememberedObject> &getPaidTappedObjects() const
    {
        return rules.paidTappedObjects;
    }
    void setPaidTapped(std::optional<QList<rules::CardFacts>> tapped, QList<RememberedObject> objects = {})
    {
        rules.paidTapped = std::move(tapped);
        rules.paidTappedObjects = std::move(objects);
    }
    void setPaidReturned(std::optional<QList<rules::CardFacts>> returned)
    {
        rules.paidReturned = std::move(returned);
    }
    void setPaidCards(std::optional<QList<rules::CardFacts>> sacrificed,
                      std::optional<QList<rules::CardFacts>> discarded,
                      QList<RememberedObject> sacrificedObjects = {},
                      QList<RememberedObject> discardedObjects = {},
                      std::optional<QList<rules::CardFacts>> exiled = std::nullopt,
                      QList<RememberedObject> exiledObjects = {})
    {
        rules.paidSacrificed = std::move(sacrificed);
        rules.paidDiscarded = std::move(discarded);
        rules.paidExiled = std::move(exiled);
        rules.paidSacrificedObjects = std::move(sacrificedObjects);
        rules.paidDiscardedObjects = std::move(discardedObjects);
        rules.paidExiledObjects = std::move(exiledObjects);
    }
    const QList<RememberedObject> &getPaidSacrificedObjects() const
    {
        return rules.paidSacrificedObjects;
    }
    const QList<RememberedObject> &getPaidDiscardedObjects() const
    {
        return rules.paidDiscardedObjects;
    }
    /// AddTriggersFrom: triggered abilities a token was made with, as {card name, "#T<n>"}.
    const QList<QPair<QString, QString>> &getGainedTriggers() const
    {
        return rules.gainedTriggers;
    }
    void setGainedTriggers(const QList<QPair<QString, QString>> &triggers)
    {
        rules.gainedTriggers = triggers;
    }
    const QList<RememberedObject> &getPaidExiledObjects() const
    {
        return rules.paidExiledObjects;
    }
    std::optional<int> getRolledResult(int rollNumber) const
    {
        return rules.rolledResults.contains(rollNumber) ? std::optional<int>(rules.rolledResults.value(rollNumber))
                                                        : std::nullopt;
    }
    void setRolledResult(int rollNumber, int value)
    {
        rules.rolledResults.insert(rollNumber, value);
    }
    const QList<int> &getStoredDice() const
    {
        return rules.storedDice;
    }
    void setStoredDice(const QList<int> &dice)
    {
        rules.storedDice = dice;
    }
    /// The options offer @p offerNumber already showed, or an empty list when it is planned for the first time.
    QStringList getRandomChoiceOffer(int offerNumber) const
    {
        return offerNumber >= 0 && offerNumber < rules.randomChoiceOffers.size()
                   ? rules.randomChoiceOffers.at(offerNumber)
                   : QStringList();
    }
    void setRandomChoiceOffer(int offerNumber, const QStringList &keys)
    {
        while (rules.randomChoiceOffers.size() <= offerNumber) {
            rules.randomChoiceOffers.append(QStringList());
        }
        rules.randomChoiceOffers[offerNumber] = keys;
    }
    int getVanishedTargets() const
    {
        return rules.vanishedTargets;
    }
    void setVanishedTargets(int count)
    {
        rules.vanishedTargets = count;
    }
    const QList<VanishedTarget> &getVanishedFacts() const
    {
        return rules.vanishedFacts;
    }
    void setVanishedFacts(const QList<VanishedTarget> &facts)
    {
        rules.vanishedFacts = facts;
    }
    int getGiftPromisedTo() const
    {
        return rules.giftPromisedTo;
    }
    void setGiftPromisedTo(int playerId)
    {
        rules.giftPromisedTo = playerId;
    }
    int getOptionalCostPaid() const
    {
        return rules.optionalCostPaid;
    }
    void setOptionalCostPaid(int paid)
    {
        rules.optionalCostPaid = paid;
    }
    int getBargained() const
    {
        return rules.bargained;
    }
    void setBargained(int bargained)
    {
        rules.bargained = bargained;
    }
    int getTeamwork() const
    {
        return rules.teamwork;
    }
    void setTeamwork(int teamwork)
    {
        rules.teamwork = teamwork;
    }
    /// The optional additional cost can't be paid any more: its question is open again, and so are the modes, whose
    /// number may depend on it.
    void reopenExtraCostChoice()
    {
        rules.extraCostChoice = -1;
        rules.bargained = -1;
        rules.teamwork = -1;
        rules.castModes.clear();
        rules.castModesChosen = false;
    }
    void setKickerPaid(int kicks, bool buyback)
    {
        rules.timesKicked = kicks;
        rules.buybackPaid = buyback;
    }
    bool isUnearthed() const
    {
        return rules.unearthed;
    }
    void setUnearthed(bool value)
    {
        rules.unearthed = value;
    }
    const QString &getCastFromZone() const
    {
        return rules.castFromZone;
    }
    /// CS4: -1 when the cast phase was not recorded, else 0 / 1.
    int getCastInOwnMainPhase() const
    {
        return rules.castInOwnMainPhase;
    }
    void setCastInOwnMainPhase(bool value)
    {
        rules.castInOwnMainPhase = value ? 1 : 0;
    }
    int getCastTaxOwed() const
    {
        return rules.castTaxOwed;
    }
    bool isCommander() const
    {
        return commander;
    }
    void setCommander(bool _commander)
    {
        commander = _commander;
    }
    /// DanFLewis/cockatrice-commander#1179: this card was attached to a permanent that left the battlefield, and has
    /// been attached to nothing since. An Aura in that state is put into its owner's graveyard by the state-based
    /// actions (CR 704.5m); one a player put on the battlefield by hand and has not attached yet is only reported.
    /// Cleared by attaching it and by any zone change.
    bool getHostLeftBattlefield() const
    {
        return hostLeftBattlefield;
    }
    void setHostLeftBattlefield(bool value)
    {
        hostLeftBattlefield = value;
    }
    Server_Card *getParentCard() const
    {
        return parentCard;
    }
    const QList<Server_Card *> &getAttachedCards() const
    {
        return attachedCards;
    }
    /// CURSE-ATTACH: the player this permanent enchants, or -1.
    int getEnchantedPlayerId() const
    {
        return enchantedPlayerId;
    }
    /// CURSE-ATTACH: sets the player this permanent enchants (-1: none). Does not touch parentCard; callers that
    /// attach to a player instead of a card are expected not to have one set.
    void setEnchantedPlayerId(int playerId)
    {
        enchantedPlayerId = playerId;
    }
    /// GRAVE-HOST: the id of the graveyard card this Aura enchants, or -1.
    int getEnchantedGraveCardId() const
    {
        return enchantedGraveCardId;
    }
    /// GRAVE-HOST: the player whose graveyard holds the enchanted card, or -1.
    int getEnchantedGraveOwnerId() const
    {
        return enchantedGraveOwnerId;
    }
    /// GRAVE-HOST: the recorded host's zone-change count, or -1 when not recorded.
    int getEnchantedGraveZoneChanges() const
    {
        return enchantedGraveZoneChanges;
    }
    /// GRAVE-HOST: the recorded host's serial (getSerial()), or 0 when not recorded.
    quintptr getEnchantedGraveHostObject() const
    {
        return enchantedGraveHostObject;
    }
    /// GRAVE-HOST: sets (or with -1, -1 clears) the graveyard card this Aura enchants, with its zone-change count
    /// and serial.
    void setEnchantedGraveHost(int cardId, int ownerId, int zoneChanges = -1, quintptr hostObject = 0)
    {
        enchantedGraveCardId = cardId;
        enchantedGraveOwnerId = ownerId;
        enchantedGraveZoneChanges = cardId >= 0 ? zoneChanges : -1;
        enchantedGraveHostObject = cardId >= 0 ? hostObject : 0;
    }

    void setId(int _id)
    {
        id = _id;
    }
    /// #4501: the id this object had while @p playerId controlled it, or -1 when it has not been there.
    [[nodiscard]] int previousCardIdOf(int playerId) const
    {
        return previousCardIds.value(playerId, -1);
    }
    /// #4501: remembers the id this object had while @p playerId controlled it, before a control change to another.
    void rememberPreviousCardId(int playerId, int cardId)
    {
        if (playerId >= 0 && cardId >= 0) {
            previousCardIds.insert(playerId, cardId);
        }
    }
    void setCoords(int x, int y)
    {
        coord_x = x;
        coord_y = y;
    }
    /// FREEFORM: battlefield position in thousandths of the battlefield's size, or -1/-1 for the grid position.
    void setFreePosition(int x, int y)
    {
        freeX = x;
        freeY = y;
    }
    [[nodiscard]] bool hasFreePosition() const
    {
        return freeX >= 0 && freeY >= 0;
    }
    [[nodiscard]] int getFreeX() const
    {
        return freeX;
    }
    [[nodiscard]] int getFreeY() const
    {
        return freeY;
    }
    void setCardRef(const CardRef &_cardRef)
    {
        cardRef = _cardRef;
    }
    /**
     * @brief Sets a card counter to an exact value with clamping.
     * @param _id The counter ID.
     * @param value The desired value (clamped to [0, MAX_COUNTER_VALUE]; 0 removes the counter).
     * @param event Optional event to populate with counter state.
     * @return true if the value changed, false otherwise.
     */
    [[nodiscard]] bool setCounter(int _id, int value, Event_SetCardCounter *event = nullptr);
    /// Counter ids at or above this are allocated per card for custom named counters.
    static constexpr int FIRST_DYNAMIC_COUNTER_ID = 200;
    /// Lowercases and trims @p type and maps Forge names (P1P1, M1M1, LOYALTY...) to the canonical ones.
    static QString normalizeCounterType(const QString &type);
    /// The canonical id of a well-known counter type, or -1.
    static int canonicalCounterId(const QString &normalizedType);
    /// The name of a canonical id (100..125), or an empty string.
    static QString canonicalCounterType(int id);
    /// The name counter @p id was registered under, or an empty string for unnamed counters (ids 0..99 and unknown
    /// ids).
    QString getCounterType(int id) const;
    /// The id counters named @p type use on this card: canonical, one already in use, or a free dynamic id.
    /// Returns -1 for an empty or unusable name.
    int counterIdForType(const QString &type) const;
    /// Counter types by id, for every counter on the card that has a name.
    QMap<int, QString> getCounterTypes() const;
    /// Like setCounter, but for the counter named @p type. Fills id and type on @p event.
    [[nodiscard]] bool setCounterByType(const QString &type, int value, Event_SetCardCounter *event = nullptr);
    /// Sets counter @p id, remembering @p type as its name (used when copying or restoring counters).
    [[nodiscard]] bool
    setCounterWithType(int id, const QString &type, int value, Event_SetCardCounter *event = nullptr);
    /**
     * @brief Increments a card counter with overflow-safe arithmetic.
     * @param counterId The counter ID to modify.
     * @param delta The amount to add (may be negative for decrement).
     * @param event Optional event to populate with counter state.
     * @return true if the value changed, false otherwise.
     * @note If counter does not exist, starts from 0. Counter is removed if result is 0.
     * @note Clamps result to [0, MAX_COUNTER_VALUE].
     */
    [[nodiscard]] bool incrementCounter(int counterId, int delta, Event_SetCardCounter *event = nullptr);
    void setTapped(bool _tapped)
    {
        tapped = _tapped;
    }
    void setAttacking(bool _attacking)
    {
        attacking = _attacking;
    }
    void setFaceDown(bool _facedown);
    void setColor(const QString &_color)
    {
        color = _color;
    }
    void setPT(const QString &_pt)
    {
        ptString = _pt;
    }
    void setBasePT(const QString &_basePT)
    {
        basePT = _basePT;
    }
    void setPtOverride(bool _ptOverride)
    {
        ptOverride = _ptOverride;
    }
    void setManualPtDelta(int power, int toughness)
    {
        manualPowerDelta = power;
        manualToughnessDelta = toughness;
    }
    void setAnnotation(const QString &_annotation)
    {
        annotation = _annotation;
    }
    const QString &getChosenType() const
    {
        return rules.chosenType;
    }
    const QList<int> &getNotedMana() const
    {
        return rules.notedMana;
    }
    void setNotedMana(const QList<int> &noted)
    {
        rules.notedMana = noted;
    }
    const QString &getChosenColor() const
    {
        return rules.chosenColor;
    }
    /// CHARM-CHOICE-TAIL: see CardRulesState::charmPicks.
    QList<CardRulesState::CharmPick> &charmPicks()
    {
        return rules.charmPicks;
    }
    const QList<CardRulesState::CharmPick> &getCharmPicks() const
    {
        return rules.charmPicks;
    }
    const QString &getChosenMode() const
    {
        return rules.chosenMode;
    }
    void setChosenMode(const QString &value)
    {
        rules.chosenMode = value;
    }
    /// E3: the partner this card is paired with, or nullptr (never paired, or the partner is a new object now).
    Server_Card *getPairedWith() const
    {
        return sameObject(rules.pairedWith);
    }
    void setPairedWith(Server_Card *partner)
    {
        rules.pairedWith = partner ? recordObject(partner) : RememberedObject{};
    }
    int getChosenPlayerId() const
    {
        return rules.chosenPlayerId;
    }
    void setChosenPlayerId(int id)
    {
        rules.chosenPlayerId = id;
    }
    void setChosenType(const QString &value)
    {
        rules.chosenType = value;
    }
    void setChosenColor(const QString &value)
    {
        rules.chosenColor = value;
    }
    QString getChosenParity() const
    {
        return rules.chosenParity;
    }
    void setChosenParity(const QString &parity)
    {
        rules.chosenParity = parity;
    }
    quint64 getChosenParitySequence() const
    {
        return rules.chosenParitySequence;
    }
    void setChosenParitySequence(quint64 sequence)
    {
        rules.chosenParitySequence = sequence;
    }
    std::optional<int> getPendingEnterDraw() const
    {
        return rules.pendingEnterDraw;
    }
    void setPendingEnterDraw(std::optional<int> value)
    {
        rules.pendingEnterDraw = value;
    }
    std::optional<int> getChosenNumber() const
    {
        return rules.chosenNumber;
    }
    bool getChosenNumberSecret() const
    {
        return rules.chosenNumberSecret;
    }
    void setChosenNumber(std::optional<int> value, bool secret)
    {
        rules.chosenNumber = value;
        rules.chosenNumberSecret = secret;
    }
    const QString &getChosenName() const
    {
        return rules.chosenName;
    }
    void setChosenName(const QString &value)
    {
        rules.chosenName = value;
    }
    void setChosenNameSecret(bool secret)
    {
        rules.chosenNameSecret = secret;
    }
    bool getChosenNameSecret() const
    {
        return rules.chosenNameSecret;
    }
    /// EXCLUDE-CHOSEN: the names this permanent has chosen, oldest first.
    const QStringList &getChosenNames() const
    {
        return rules.chosenNames;
    }
    void setChosenNames(const QStringList &names)
    {
        rules.chosenNames = names;
    }
    /// Adds @p name to the chosen names once; chosenName keeps only the last.
    void addChosenName(const QString &name)
    {
        if (!name.isEmpty() && !rules.chosenNames.contains(name)) {
            rules.chosenNames.append(name);
        }
    }
    /// CHOSEN-STATE: the chosen / imprinted cards that still exist, in the order they were added.
    QList<Server_Card *> getChosenCards() const;
    QList<Server_Card *> getImprintedCards() const;
    void setChosenCards(const QList<Server_Card *> &cards);
    void setImprintedCards(const QList<Server_Card *> &cards);
    /// F3-1: takes a fresh record of each of @p cards already imprinted, after a later link of the same resolve moved
    /// it.
    void rerecordImprintedCards(const QList<Server_Card *> &cards);
    /// F3-3: the cards this permanent remembers that are still the objects remembered (a moved card is a new object).
    QList<Server_Card *> getRememberedCards() const;
    /// Every remembered object that still exists, including those that have since moved (a new object by CR 400.7).
    /// A reader that asks about the old object's history (it was cast this turn) needs them; the rest use
    /// getRememberedCards.
    QList<Server_Card *> getRememberedCardsEvenMoved() const;
    /// How many objects were remembered, counting those that have since moved or been deleted.
    int getRememberedRecordCount() const
    {
        return static_cast<int>(rules.rememberedCards.size());
    }
    QList<int> getRememberedPlayers() const
    {
        return rules.rememberedPlayers;
    }
    /// F3-3: false when the memory is unknown (never written by an automated effect, or a write was missed).
    bool isRememberedKnown() const
    {
        return rules.rememberedKnown;
    }
    void setRemembered(const QList<Server_Card *> &cards, const QList<int> &players, bool known);
    /// F3-6: what this card remembered and imprinted when it left the battlefield at zone-change count
    /// @p zoneChangesThen (the count its leaving event recorded); nullopt when that leaving kept nothing.
    struct DepartedView
    {
        QList<Server_Card *> cards; ///< the remembered cards that are still the objects remembered
        QList<Server_Card *> imprinted;
        QList<int> players;
        bool known = false; ///< false: the memory was unknown when it left (an automated write was missed)
    };
    std::optional<DepartedView> departedMemoryAt(int zoneChangesThen) const;
    /// CR 608.2h: the last known power, toughness and counters this permanent had when it left the battlefield at
    /// @p zoneChangesThen (the count its leaving event recorded), or null when nothing was recorded for that leaving.
    [[nodiscard]] const CardRulesState::DepartedStats *departedStatsAt(int zoneChangesThen) const;
    /// F3-4: true once a chain that remembers was refused since this permanent entered.
    bool isRememberedMissed() const
    {
        return rules.rememberedMissed;
    }
    /// F3-4: a chain that remembers was refused: the memory is unknown from now on. Changes no visible state.
    void markRememberedMissed()
    {
        rules.rememberedMissed = true;
        rules.rememberedKnown = false;
    }
    /// NOTED-CARD: {name, providerId, ...}.
    QStringList getNotedCards() const
    {
        return rules.notedCards;
    }
    void setNotedCards(const QStringList &noted)
    {
        rules.notedCards = noted;
    }
    /// "Elf, Red": what ServerInfo_Card.chosen and the annotation's "Chosen:" line say; empty when nothing is chosen.
    QString chosenSummary() const
    {
        return rules.chosenSummary();
    }
    const QString &getCopyOf() const
    {
        return rules.copyOf;
    }
    void setCopyOf(const QString &value)
    {
        rules.copyOf = value;
    }
    /// The copy this card was when it left the battlefield at zone-change count @p zoneChangesThen (the count its
    /// leaving event recorded); empty when it was no copy or has moved again since.
    QString departedCopyOf(int zoneChangesThen) const
    {
        return zoneChangesThen >= 0 && rules.departedZoneChanges == zoneChangesThen ? rules.departedCopyOf : QString();
    }
    /// The zone-change count of the card's last leaving of a battlefield (-1 before it left one).
    int departedZoneChangesOf() const
    {
        return rules.departedZoneChanges;
    }
    /// ATTACHED-BY-LKI: the permanent this card was attached to when it left the battlefield at zone-change count
    /// @p zoneChangesThen (the count its leaving event recorded); null when it was attached to nothing or either
    /// object has moved since (rule 400.7).
    Server_Card *departedAttachedToAt(int zoneChangesThen) const
    {
        auto *host = static_cast<Server_Card *>(rules.departedAttachedTo.data());
        if (!host || zoneChangesThen < 0 || rules.departedAttachedToZoneChanges != zoneChangesThen ||
            host->getZoneChanges() != rules.departedAttachedToHostZoneChanges) {
            return nullptr;
        }
        return host;
    }
    /// Records @p host as the permanent this card is attached to as it leaves the battlefield: the zone-change
    /// count is the one before the move, like departedMemoryAt.
    void setDepartedAttachedTo(Server_Card *host);
    const CardRulesState::CopyMods &getCopyMods() const
    {
        return rules.copyMods;
    }
    void setCopyMods(const CardRulesState::CopyMods &mods)
    {
        rules.copyMods = mods;
    }
    bool isTempCopy() const
    {
        return rules.tempCopy;
    }
    /// Marks the copy as temporary for @p duration, remembering what the card was before it.
    void setTempCopy(const QString &beforeCopyOf,
                     const CardRulesState::CopyMods &beforeMods,
                     const QString &beforeNote,
                     const serverrules::Duration &duration)
    {
        rules.tempCopy = true;
        rules.tempCopyDuration = duration;
        rules.tempBeforeCopyOf = beforeCopyOf;
        rules.tempBeforeMods = beforeMods;
        rules.tempBeforeNote = beforeNote;
    }
    void clearTempCopy()
    {
        rules.tempCopy = false;
        rules.tempCopyDuration = {};
        rules.tempBeforeCopyOf.clear();
        rules.tempBeforeMods = {};
        rules.tempBeforeNote.clear();
    }
    bool isTempCopyTiedToSource() const
    {
        return rules.tempCopy && rules.tempCopyDuration.tiedToSource();
    }
    const serverrules::Duration &getTempCopyDuration() const
    {
        return rules.tempCopyDuration;
    }
    const QString &getTempBeforeCopyOf() const
    {
        return rules.tempBeforeCopyOf;
    }
    const QString &getTempBeforeNote() const
    {
        return rules.tempBeforeNote;
    }
    const CardRulesState::CopyMods &getTempBeforeMods() const
    {
        return rules.tempBeforeMods;
    }
    bool getEtbReplacementApplied() const
    {
        return rules.etbReplacementApplied;
    }
    bool isMonstrous() const
    {
        return rules.monstrous;
    }
    void setMonstrous(bool value)
    {
        rules.monstrous = value;
    }
    bool isRingBearer() const
    {
        return rules.ringBearer;
    }
    void setRingBearer(bool value)
    {
        rules.ringBearer = value;
    }
    const QList<QPair<QPointer<Server_ArrowTarget>, int>> &getEnteredWith() const
    {
        return rules.enteredWith;
    }
    void setEnteredWith(const QList<QPair<QPointer<Server_ArrowTarget>, int>> &batch)
    {
        rules.enteredWith = batch;
    }
    bool getEtbCountersApplied() const
    {
        return rules.etbCountersApplied;
    }
    void setEtbCountersApplied(bool value)
    {
        rules.etbCountersApplied = value;
    }
    void setEtbReplacementApplied(bool value)
    {
        rules.etbReplacementApplied = value;
    }
    const QString &getTokenScript() const
    {
        return tokenScript;
    }
    void setTokenScript(const QString &_tokenScript)
    {
        tokenScript = _tokenScript;
    }
    const QString &getTokenTypes() const
    {
        return tokenTypes;
    }
    void setTokenTypes(const QString &_tokenTypes)
    {
        tokenTypes = _tokenTypes;
    }
    const QStringList &getManualTypes() const
    {
        return manualTypes;
    }
    void setManualTypes(const QStringList &_manualTypes)
    {
        manualTypes = _manualTypes;
    }
    void setDestroyOnZoneChange(bool _destroy)
    {
        destroyOnZoneChange = _destroy;
    }
    /// Sets the marked damage, clamped to [0, MAX_COUNTER_VALUE].
    void setDamage(int _damage);
    /// True for any stack token that stands for an ability rather than a spell: a trigger offer or an
    /// activated ability (isOfferedAbility).
    bool isOfferedTrigger() const
    {
        return offeredTrigger >= 0 || offeredAbility >= 0;
    }
    bool isOfferedAbility() const
    {
        return offeredAbility >= 0;
    }
    /// The `A:` index of the mana ability whose rider this synthetic trigger token runs (-1: none), so a rider's
    /// `ConditionActivationLimit$` reads that ability's activations although the token is not an offered ability.
    int getRiderActivationIndex() const
    {
        return riderActivationIndex;
    }
    void setRiderActivationIndex(int index)
    {
        riderActivationIndex = index;
    }
    int getOfferedAbility() const
    {
        return offeredAbility;
    }
    const QStringList &getOfferedActivationKinds() const
    {
        return offeredActivationKinds;
    }
    void setOfferedActivationKinds(const QStringList &kinds)
    {
        offeredActivationKinds = kinds;
    }
    /// @p keepZoneChanges: an undo re-attaching the source after restoreRules(): the snapshotted zone-change count
    /// (LKI, CR 400.7) stays, instead of the source's count now.
    void setOfferedAbility(int index, Server_Card *source, bool keepZoneChanges = false);
    int getOfferedTrigger() const
    {
        return offeredTrigger;
    }
    const QString &getOfferedTriggerSvar() const
    {
        return offeredTriggerSvar;
    }
    void setOfferedTriggerSvar(const QString &svar)
    {
        offeredTriggerSvar = svar;
    }
    int getOfferedChosenPlayerId() const
    {
        return offeredChosenPlayerId;
    }
    void setOfferedChosenPlayerId(int id)
    {
        offeredChosenPlayerId = id;
    }
    /// CR 113.7a: `CantCopy$ True` on the line this ability token stands for, latched when the token is made (see
    /// serverrules::latchOfferedCantCopy) so it holds after the source leaves, is deleted or loses its copy state.
    bool getOfferedCantCopy() const
    {
        return offeredCantCopy;
    }
    void setOfferedCantCopy(bool value)
    {
        offeredCantCopy = value;
    }
    Server_Card *getOfferedTriggerSource() const
    {
        return static_cast<Server_Card *>(offeredTriggerSource.data());
    }
    /// Whether anyone may be told which card this ability came from. False once the source has become a new object that
    /// is face down or in a hidden zone: its id would say which card that is.
    [[nodiscard]] bool isOfferedSourcePublic() const;
    /// R6a: the grantor of this ability token, or nullptr (a printed ability, or one activated from an Effect).
    Server_Card *getOriginalHost() const
    {
        return static_cast<Server_Card *>(originalHost.data());
    }
    void setOriginalHost(Server_Card *host)
    {
        originalHost = host;
    }
    const TriggerEventRecord &getOfferedEvent() const
    {
        return offeredEvent;
    }
    void setOfferedEvent(const TriggerEventRecord &event)
    {
        offeredEvent = event;
    }
    /// SPAWNER-REF: the spawning trigger's record, if this offer was made by one (a reflex or delayed trigger).
    const TriggerEventRecord &getSpawnerEvent() const
    {
        return spawnerEvent;
    }
    bool hasSpawnerEvent() const
    {
        return spawnerEventSet;
    }
    void setSpawnerEvent(const TriggerEventRecord &event)
    {
        spawnerEvent = event;
        spawnerEventSet = true;
    }
    /// G1a: how many members a trigger offer stands for (1 for an ungrouped offer).
    int getOfferCount() const
    {
        return 1 + int(offeredQueue.size());
    }
    const QList<OfferedMember> &getOfferedQueue() const
    {
        return offeredQueue;
    }
    void appendOfferedMember(const OfferedMember &member)
    {
        offeredQueue.append(member);
    }
    /// The member the token stands for now (offeredEvent and its source).
    OfferedMember currentOfferedMember() const
    {
        return {offeredEvent,
                offeredTriggerSource,
                rules.xPaid,
                offeredOriginId,
                offeredChosenPlayerId,
                rules.offeredChosenNumber,
                rules.offeredSourceZoneChanges,
                rules.offeredSourceOnBattlefield,
                rules.offeredSourceSerial};
    }
    /// Resolved the current member: the next one becomes current. False (nothing changes) when there is none.
    bool advanceOfferedMember()
    {
        if (offeredQueue.isEmpty()) {
            return false;
        }
        const OfferedMember next = offeredQueue.takeFirst();
        offeredEvent = next.event;
        offeredTriggerSource = next.source;
        rules.offeredSourceZoneChanges = next.sourceZoneChanges;
        rules.offeredSourceOnBattlefield = next.sourceOnBattlefield;
        rules.offeredSourceSerial = next.sourceSerial;
        rules.offeredChosenNumber = next.chosenNumber;
        rules.xPaid = next.xPaid;
        offeredOriginId = next.originId;
        offeredChosenPlayerId = next.chosenPlayerId;
        return true;
    }
    /// Undo of advanceOfferedMember: the current member goes back to the front of the queue and @p member is current.
    void restoreOfferedMember(const OfferedMember &member)
    {
        offeredQueue.prepend(currentOfferedMember());
        offeredEvent = member.event;
        offeredTriggerSource = member.source;
        rules.offeredSourceZoneChanges = member.sourceZoneChanges;
        rules.offeredSourceOnBattlefield = member.sourceOnBattlefield;
        rules.offeredSourceSerial = member.sourceSerial;
        rules.offeredChosenNumber = member.chosenNumber;
        rules.xPaid = member.xPaid;
        offeredOriginId = member.originId;
        offeredChosenPlayerId = member.chosenPlayerId;
    }
    /// Merge: takes every member of @p other (its current one first, then its queue) after this token's own; each one
    /// remembers the id of the token it came from. @p other is left as it was (the caller removes it).
    void absorbOfferedMembers(const Server_Card &other)
    {
        OfferedMember current = other.currentOfferedMember();
        if (current.originId < 0) {
            current.originId = other.id;
        }
        offeredQueue.append(current);
        for (OfferedMember member : other.offeredQueue) {
            if (member.originId < 0) {
                member.originId = other.id;
            }
            offeredQueue.append(member);
        }
    }
    /// True when some member came from another token (a merge).
    bool hasMergedOfferMembers() const
    {
        if (offeredOriginId >= 0) {
            return true;
        }
        for (const OfferedMember &member : offeredQueue) {
            if (member.originId >= 0) {
                return true;
            }
        }
        return false;
    }
    /// Undo of a merge or of what made the offers: removes every member that came from the token @p originId (a
    /// member with no origin came from this token's own id). Appends them to @p removed. Returns false when that
    /// leaves the token with no member (the caller removes it); otherwise another member is current.
    bool dropOfferedMembersOf(int originId, QList<OfferedMember> &removed)
    {
        const auto originOf = [this](int origin) { return origin < 0 ? id : origin; };
        QList<OfferedMember> kept;
        for (const OfferedMember &member : offeredQueue) {
            (originOf(member.originId) == originId ? removed : kept).append(member);
        }
        offeredQueue = kept;
        if (originOf(offeredOriginId) == originId) {
            removed.prepend(currentOfferedMember());
            return advanceOfferedMember();
        }
        return true;
    }
    // Per-field views of offeredEvent, kept so existing readers need no change.
    int getOfferedEventPlayer() const
    {
        return offeredEvent.player;
    }
    void setOfferedEventPlayer(int playerId)
    {
        offeredEvent.player = playerId;
    }
    int getOfferedEventCmc() const
    {
        return offeredEvent.cmc;
    }
    void setOfferedEventCmc(int cmc)
    {
        offeredEvent.cmc = cmc;
    }
    int getOfferedEventOwner() const
    {
        return offeredEvent.owner;
    }
    void setOfferedEventOwner(int playerId)
    {
        offeredEvent.owner = playerId;
    }
    int getOfferedEventAmount() const
    {
        return offeredEvent.amount;
    }
    void setOfferedEventAmount(int amount)
    {
        offeredEvent.amount = amount;
    }
    int getOfferedEventScryBottom() const
    {
        return offeredEvent.scryBottom;
    }
    void setOfferedEventScryBottom(int bottom)
    {
        offeredEvent.scryBottom = bottom;
    }
    /// ImmediateTrigger RememberSVarAmount$: the carried remembered number (-1 when none).
    int getOfferedEventRememberedAmount() const
    {
        return offeredEvent.rememberedAmount;
    }
    void setOfferedEventRememberedAmount(int amount)
    {
        offeredEvent.rememberedAmount = amount;
    }
    int getOfferedEventOpponentsAttacked() const
    {
        return offeredEvent.opponentsAttacked;
    }
    Server_Card *getOfferedEventCard() const
    {
        return offeredEvent.cardPtr();
    }
    void setOfferedEventCard(Server_Card *card)
    {
        offeredEvent.card = card;
    }
    Server_Card *getOfferedEventSpell() const
    {
        return offeredEvent.spellPtr();
    }
    void setOfferedEventSpell(Server_Card *card)
    {
        offeredEvent.spell = card;
    }
    /// STACK-OBJECTS: the source spell ability of the event (Defined$ TriggeredSourceSA).
    Server_Card *getOfferedEventSourceSa() const
    {
        return offeredEvent.sourceSaPtr();
    }
    void setOfferedEventSourceSa(Server_Card *card)
    {
        offeredEvent.sourceSa = card;
    }
    /// @p keepZoneChanges: an undo re-attaching the source after restoreRules(): the snapshotted zone-change count
    /// (LKI, CR 400.7) stays, instead of the source's count now.
    void setOfferedTrigger(int index, Server_Card *source, bool keepZoneChanges = false);
    const QString &getActiveFace() const
    {
        return rules.activeFace;
    }
    void setActiveFace(const QString &_activeFace);
    bool getHasteReported() const
    {
        return rules.hasteReported;
    }
    void setHasteReported(bool haste)
    {
        rules.hasteReported = haste;
    }
    const QString &getExiledByReported() const
    {
        return rules.exiledByReported;
    }
    void setExiledByReported(const QString &value)
    {
        rules.exiledByReported = value;
    }
    /// ATTACK-REQ (#4306): the markers syncCardEffects computed for this card.
    void setAttackRequirementMarker(const QStringList &goadedBy, bool mustAttack)
    {
        rules.attackGoadedBy = goadedBy;
        rules.attackMustAttack = mustAttack;
    }
    const QStringList &getAttackGoadedBy() const
    {
        return rules.attackGoadedBy;
    }
    bool getAttackMustAttack() const
    {
        return rules.attackMustAttack;
    }
    /// Notes what clients are told is applied to the permanent; false when they were told the same before.
    bool noteEffectsReported(const QString &eotBuffs,
                             const QStringList &grantedKeywords,
                             const QStringList &goadedBy,
                             bool mustAttack)
    {
        if (rules.eotBuffsReported == eotBuffs && rules.grantedKeywordsReported == grantedKeywords &&
            rules.attackGoadedByReported == goadedBy && rules.attackMustAttackReported == mustAttack) {
            return false;
        }
        rules.eotBuffsReported = eotBuffs;
        rules.grantedKeywordsReported = grantedKeywords;
        rules.attackGoadedByReported = goadedBy;
        rules.attackMustAttackReported = mustAttack;
        return true;
    }
    quint64 getControlStamp() const
    {
        return rules.controlStamp;
    }
    void setControlStamp(quint64 stamp)
    {
        rules.controlStamp = stamp;
    }
    void setSummoningSick(bool sick)
    {
        rules.summoningSick = sick;
    }
    /// Phased out and not by the untap step's phasing in: only an effect that says so phases it in.
    bool getPhasedOutHeld() const
    {
        return rules.phasedOut && rules.phasedOutHeld;
    }
    void setPhasedOutHeld(bool held)
    {
        rules.phasedOutHeld = held;
    }
    void setPhasedOut(bool out, bool indirectly = false)
    {
        rules.phasedOut = out;
        rules.phasedOutIndirectly = out && indirectly;
        rules.phasedOutHeld = out && rules.phasedOutHeld;
    }
    void setDoesntUntap(bool _doesntUntap)
    {
        doesntUntap = _doesntUntap;
    }
    void setParentCard(Server_Card *_parentCard);
    void addAttachedCard(Server_Card *card)
    {
        attachedCards.append(card);
    }
    void removeAttachedCard(Server_Card *card)
    {
        attachedCards.removeOne(card);
    }
    /**
     * @brief Stashes @p card inside this card, taking ownership of it: it is deleted with this
     * card unless the caller takes it back with takeStashedCard().
     * @return The card the caller must retire through SnapshotRegistry, or nullptr when @p card was
     * stashed. A token is never stashed: if @p card would be destroyed on zone change (or already
     * holds a stash), its own stashed card (if any) is kept in its place and @p card is handed back
     * instead of being deleted here, so a held snapshot that names it keeps it alive (#2149).
     */
    [[nodiscard]] Server_Card *setStashedCard(Server_Card *card)
    {
        // setStashedCard should only be called on creation of a new card, so
        // there should never be an already existing stashed card.
        Q_ASSERT(!stashedCard);

        // Stashed cards can't themselves have stashed cards, and tokens can't
        // be stashed.
        if (card->stashedCard || card->getDestroyOnZoneChange()) {
            stashedCard = card->takeStashedCard();
            return card;
        }
        stashedCard = card;
        return nullptr;
    }
    Server_Card *takeStashedCard()
    {
        Server_Card *oldStashedCard = stashedCard;
        stashedCard = nullptr;
        return oldStashedCard;
    }

    /// Whether cards are merged into this permanent (mutate, CR 702.140).
    [[nodiscard]] bool isMerged() const
    {
        return !mergedCards.isEmpty();
    }
    /// The card this one replaced and keeps for an undo (null when none); it has no zone.
    [[nodiscard]] Server_Card *getStashedCard() const
    {
        return stashedCard;
    }
    /// The merged cards, oldest first (not counting this card).
    [[nodiscard]] const QList<Server_Card *> &getMergedCards() const
    {
        return mergedCards;
    }
    /// Which component is on top: 0 = this card, n = mergedCards[n - 1].
    [[nodiscard]] int getMergedTop() const
    {
        return mergedTop;
    }
    void setMergedTop(int top);
    /// The component at @p index in merge order: 0 is this card, n is mergedCards[n - 1].
    [[nodiscard]] Server_Card *mergedComponent(int index) const;
    /// The card on top of the merged permanent (this one when mergedTop is 0).
    [[nodiscard]] Server_Card *mergedTopCard() const;
    /// Takes ownership of @p card as the next component. The caller has already taken it out of its zone.
    void appendMergedCard(Server_Card *card)
    {
        mergedCards.append(card);
    }
    /// Undo: takes the last component back (the caller puts it back where it came from).
    Server_Card *takeLastMergedCard();
    /// Leaving: takes every component out, oldest first.
    QList<Server_Card *> takeMergedCards();

    /// The one place a card's per-card state is cleared when it moves from @p fromZone to @p toZone (names from
    /// ZoneNames). @p resetsCard is true when the move wipes the board attributes too (resetState(); any target zone
    /// without coordinates). The rules fields follow CardRulesState::resetOnZoneChange; the face survives a move
    /// between the stack and the battlefield.
    void resetOnZoneChange(const QString &fromZone, const QString &toZone, bool resetsCard);
    /// A permanent entering the battlefield under the rules engine (see CardRulesState::resetOnEnterBattlefield).
    void resetOnEnterBattlefield()
    {
        rules.resetOnEnterBattlefield();
    }
    /// What undo captures of the rules state, and putting back what it restores silently.
    [[nodiscard]] CardRulesState snapshotRules() const
    {
        return rules.snapshot();
    }
    void restoreRules(const CardRulesState &snap)
    {
        rules.restore(snap);
    }
    void resetState(bool keepAnnotations = false);
    QString setAttribute(CardAttribute attribute, const QString &avalue, bool allCards);
    QString setAttribute(CardAttribute attribute, const QString &avalue, Event_SetCardAttr *event = nullptr);

    /// @p revealFaceDown shows the card's face to a player allowed to look at it (DIG-WITHMAYLOOK), as if it were
    /// face up, without changing the card itself. @p knowsAbilitySource gives an ability's source id even when
    /// isOfferedSourcePublic() is false.
    void getInfo(ServerInfo_Card *info, bool revealFaceDown = false, bool knowsAbilitySource = false);
};

/// The serial of @p object when it is a Server_Card, else 0 (null, a deleted QPointer or someone else).
inline quintptr objectSerial(const QObject *object)
{
    const auto *card = qobject_cast<const Server_Card *>(object);
    return card ? card->getSerial() : 0;
}

inline Server_Card *TriggerEventRecord::cardPtr() const
{
    auto *seen = static_cast<Server_Card *>(card.data());
    return seen && cardZoneChanges >= 0 && seen->getZoneChanges() != cardZoneChanges ? nullptr : seen;
}

inline Server_Card *TriggerEventRecord::newCardPtr() const
{
    auto *seen = static_cast<Server_Card *>(newCard.data());
    return seen && newCardZoneChanges >= 0 && seen->getZoneChanges() == newCardZoneChanges ? seen : nullptr;
}

inline Server_Card *TriggerEventRecord::attackerPtr() const
{
    auto *seen = static_cast<Server_Card *>(attacker.data());
    return seen && attackerZoneChanges >= 0 && seen->getZoneChanges() == attackerZoneChanges ? seen : nullptr;
}

inline Server_Card *TriggerEventRecord::blockerPtr() const
{
    auto *seen = static_cast<Server_Card *>(blocker.data());
    return seen && blockerZoneChanges >= 0 && seen->getZoneChanges() == blockerZoneChanges ? seen : nullptr;
}

inline Server_Card *TriggerEventRecord::damageSourcePtr() const
{
    auto *seen = static_cast<Server_Card *>(damageSource.data());
    return seen && damageSourceZoneChanges >= 0 && seen->getZoneChanges() == damageSourceZoneChanges ? seen : nullptr;
}

inline Server_Card *TriggerEventRecord::damagedCardPtr() const
{
    auto *seen = static_cast<Server_Card *>(damagedCard.data());
    return seen && damagedCardZoneChanges >= 0 && seen->getZoneChanges() == damagedCardZoneChanges ? seen : nullptr;
}

inline Server_Card *TriggerEventRecord::spellPtr() const
{
    return static_cast<Server_Card *>(spell.data());
}

inline Server_Card *TriggerEventRecord::sourceSaPtr() const
{
    return static_cast<Server_Card *>(sourceSa.data());
}

inline QList<Server_Card *> TriggerEventRecord::batchPtrs() const
{
    QList<Server_Card *> result;
    for (int i = 0; i < batch.size(); ++i) {
        auto *seen = static_cast<Server_Card *>(batch[i].data());
        const int zoneChanges = i < batchZoneChanges.size() ? batchZoneChanges[i] : -1;
        if (!seen || zoneChanges < 0 || seen->getZoneChanges() != zoneChanges) {
            return {};
        }
        result.append(seen);
    }
    return result;
}

inline QList<Server_Card *> TriggerEventRecord::sameObjects(const QList<QPointer<Server_ArrowTarget>> &objects,
                                                            const QList<int> &zoneChanges)
{
    QList<Server_Card *> result;
    for (int i = 0; i < objects.size(); ++i) {
        auto *seen = static_cast<Server_Card *>(objects[i].data());
        const int changes = i < zoneChanges.size() ? zoneChanges[i] : -1;
        if (!seen || changes < 0 || seen->getZoneChanges() != changes) {
            return {};
        }
        result.append(seen);
    }
    return result;
}

inline QList<Server_Card *> TriggerEventRecord::eventAttackerPtrs() const
{
    return sameObjects(eventAttackers, eventAttackerZoneChanges);
}

inline QList<Server_Card *> TriggerEventRecord::eventBlockerPtrs() const
{
    return sameObjects(eventBlockers, eventBlockerZoneChanges);
}

inline QList<Server_Card *> TriggerEventRecord::eventSourcePtrs() const
{
    return sameObjects(eventSources, eventSourceZoneChanges);
}

inline QList<Server_Card *> TriggerEventRecord::remainingEventSources() const
{
    QList<Server_Card *> result;
    for (int i = 0; i < eventSources.size(); ++i) {
        result += sameObjects({eventSources[i]}, {eventSourceZoneChanges.value(i, -1)});
    }
    return result;
}

inline QList<Server_Card *> TriggerEventRecord::eventTargetPtrs() const
{
    return sameObjects(eventTargets, eventTargetZoneChanges);
}

namespace rules
{
class CardScriptLibrary;
}
class Server_Game;

namespace serverrules
{
/// W23-1: how many loyalty abilities @p source (a planeswalker) may activate in the current turn: one, two with a
/// `Mode$ NumLoyaltyAct | Twice$ True` static covering it, plus every `Additional$ N` (CR 606.3). Defined in
/// server_cast_restrictions.cpp; 1 with automation off.
int loyaltyActivationLimit(Server_Game *game, const rules::CardScriptLibrary &library, const Server_Card *source);
} // namespace serverrules

#endif
