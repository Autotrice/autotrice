#ifndef SERVER_TRIGGER_EVENT_H
#define SERVER_TRIGGER_EVENT_H

#include "copy_origin_ptr.h"
#include "server_arrowtarget.h"

#include <QList>
#include <QPair>
#include <QPointer>
#include <QString>
#include <QStringList>
#include <QtGlobal>
#include <libcockatrice/rules/valid_selector.h>
#include <optional>

class Server_Card;

/// One record of the event that set an offered trigger off, carried by the offer token on the stack.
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
    /// This is a `ReturnAbility$` trigger, so its chain reads the returned card as the triggered card.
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
    /// The source spell ability of the event (Defined$ TriggeredSourceSA): the spell cast or copied, the
    /// targeting spell or ability, or the activated ability, while it is on a stack. A Server_Card.
    QPointer<Server_ArrowTarget> sourceSa;
    // One field per Triggered* player name, so each reads only what its trigger mode supplies.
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
    /// The permanent a DamageDone trigger's damage went to, and its zone count then (Defined$
    /// TriggeredTarget as a card); null/-1 when it damaged a player. Z: n/a (on the offer token); R: no; U: yes (whole
    /// record).
    QPointer<Server_ArrowTarget> damagedCard;
    int damagedCardZoneChanges = -1;
    /// The event card's last-known facts (power, toughness, mana value, colours, types) as they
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
    /// exceptions too), read before the move (CopyOrigin::blocked when the server can't copy it); null for another
    /// event. Z: n/a (on the offer token); R: no; U: yes (whole record).
    CopyOriginPtr cardCopyOrigin;
    /// The card's CardRulesState::zoneChanges when the event happened (-1: not checked, as for
    /// a Ward offer's spell). cardPtr() is null once the card has changed zone since: it is a different object then. Z:
    /// n/a (on the offer token); R: no; U: yes (with the whole record).
    int cardZoneChanges = -1;

    /// The event card as the object it became in the zone it moved to (Defined$ TriggeredNewCard*): for
    /// Entered the permanent (same as card); for Dies / ZoneChanged the card one zone change after the event. Null once
    /// it moved again or was a token that ceased to exist. Z: n/a (on the offer token); R: no; U: yes (whole record).
    QPointer<Server_ArrowTarget> newCard;
    int newCardZoneChanges = -1;
    /// The attacking creature of an attack or block trigger (Defined$ TriggeredAttacker*), and its zone
    /// count at offer time. Z: n/a (on the offer token); R: no; U: yes (whole record).
    QPointer<Server_ArrowTarget> attacker;
    int attackerZoneChanges = -1;
    /// The one blocking creature an AttackerBlockedByCreature trigger is about, its zone count at
    /// offer time and its controller then (kept after it leaves or changes control); null/-1 for every other mode.
    /// Z: n/a (on the offer token); R: no; U: yes (whole record).
    QPointer<Server_ArrowTarget> blocker;
    int blockerZoneChanges = -1;
    int blockerController = -1;
    /// The object that dealt a DamageDone trigger's damage, and its zone count then (Defined$
    /// TriggeredSource*). Z: n/a (on the offer token); R: no; U: yes (whole record).
    QPointer<Server_ArrowTarget> damageSource;
    int damageSourceZoneChanges = -1;
    /// Who controlled the source when it dealt the damage (DamageDone) or controlled the targeting spell or
    /// ability (BecomesTarget): last known, kept after the source leaves or changes hands (CR 608.2h); -1 unknown.
    /// Defined$ TriggeredSourceController. Z: n/a (on the offer token); R: no; U: yes (whole record).
    int damageSourceController = -1;
    /// The controller of the spell or ability that caused the event (the discard a Discarded trigger is about),
    /// recorded when it happened; -1 unknown. Defined$ TriggeredCauseController. Z: n/a (on the offer token);
    /// R: no; U: yes (whole record).
    int causeController = -1;

    /// A ChangesZoneAll trigger's own matching cards (Defined$ TriggeredCards), as they were when the
    /// event fired. Parallel to batchZoneChanges. Z: n/a (on the offer token); R: no; U: yes (whole record).
    QList<QPointer<Server_ArrowTarget>> batch;
    QList<int> batchZoneChanges;
    /// Every object of the event, in order, for the plural Defined$ forms. Each list keeps the objects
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
    /// The source spell ability of the event, or null (it left, or the event has none).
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
    /// The eventSources that are still the same object, each judged alone (one of them is picked).
    [[nodiscard]] QList<Server_Card *> remainingEventSources() const;
    [[nodiscard]] QList<Server_Card *> eventTargetPtrs() const;
    /// The objects of @p objects that are still the same object (each one's zone count unchanged), or empty.
    [[nodiscard]] static QList<Server_Card *> sameObjects(const QList<QPointer<Server_ArrowTarget>> &objects,
                                                          const QList<int> &zoneChanges);
};

/// One member of a grouped trigger offer: what the offer token shows for it while it is the current member (its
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

/// What an ability token on a stack stands for. Server-only and not in ServerInfo_Card. Allocated for offer tokens
/// only (Server_Card::offerMut()); every other card reads an empty one.
struct CardOfferState
{
    // Automated card effects, server-only (not in ServerInfo_Card): a token on a stack that stands for one of
    // its source card's triggers. offeredTrigger indexes the source face's triggers, or is -1 for any other card.
    int offeredTrigger = -1;
    QString offeredTriggerSvar; ///< ImmediateTrigger: Execute$ SVar name on the face (when offeredTrigger ==
                                ///< kImmediateTriggerOffer)
    QPointer<Server_ArrowTarget> offeredTriggerSource; // a Server_Card; QPointer needs the complete base type
    // what the trigger event was about (player, spell mana value, owner, amount, card, spell), in one
    // record. Filled where the offer is created (server_trigger_offers.cpp); read through getOfferedEvent() or the
    // per-field accessors below.
    TriggerEventRecord offeredEvent;
    /// The event record of the trigger that spawned this link (a reflexive trigger's parent or a delayed
    /// trigger's creator), for `Defined$ Spawner>...`. Kept beside @ref offeredEvent: the link's own event stays what
    /// the bare `Triggered*` names read. Empty for every offer that was not spawned by one.
    TriggerEventRecord spawnerEvent;
    bool spawnerEventSet = false;
    /// The members of a grouped trigger offer after the current one (offeredEvent and offeredTriggerSource), in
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
    /// The card that granted this ability token (a Continuous `AddAbility$`), read by `Defined$ OriginalHost`
    /// and an `OriginalHost` cost part. Null for a printed ability. Z: none (an ability token only exists on a
    /// stack); R: no; U: yes (kept with the token, like offeredTriggerSource).
    QPointer<Server_ArrowTarget> originalHost;
};

#endif
