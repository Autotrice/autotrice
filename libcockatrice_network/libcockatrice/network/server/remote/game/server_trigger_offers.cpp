#include "server_trigger_offers.h"

#include "../server.h"
#include "../server_room.h"
#include "effect_handler.h"
#include "effect_support_card_snapshot.h"
#include "effect_support_offer_lifecycle.h"
#include "server_card.h"
#include "server_card_effects.h"
#include "server_cardzone.h"
#include "server_combat.h"
#include "server_counter.h"
#include "server_effect_statics.h"
#include "server_eval_cache.h"
#include "server_exiled_with.h"
#include "server_game.h"
#include "server_gap_recorder.h"
#include "server_granted_abilities.h"
#include "server_lost_abilities.h"
#include "server_play_permissions.h"
#include "server_player.h"
#include "server_prompt.h"
#include "server_rules_support.h"
#include "undo_entries.h"

#include <QHash>
#include <QMap>
#include <QSet>
#include <algorithm>
#include <libcockatrice/protocol/pb/command_set_designation.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/count_expr.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/effects/effect_static.h>
#include <libcockatrice/rules/keyword_grant.h>
#include <libcockatrice/rules/link_specs/trigger_offers_link_spec.h>
#include <libcockatrice/rules/optional_attack_cost.h>
#include <libcockatrice/rules/panharmonicon_static.h>
#include <libcockatrice/rules/parsed_specs.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/trigger_mode.h>
#include <libcockatrice/utility/string_limits.h>
#include <libcockatrice/utility/zone_names.h>
#include <optional>

namespace
{

/// One card's triggers, checked once per offerTriggers() call however many events and copies there are.
struct Prepared
{
    const rules::CardFace *face = nullptr;
    QList<rules::TriggerSpec> specs; ///< parallel to face->triggers; empty when the face is vetoed or has no script
};

/// A card that may have a trigger set off: a face-up permanent on a battlefield, or one that left it during this
/// command (its last-known self, which is what "when a creature dies" sees: Blood Artist in a wipe).
struct Watcher
{
    QPointer<Server_Card> card; ///< null for a leaver
    int leaverEvent = -1;       ///< index into the events for a leaver
    QString name;
    QString providerId;
    QString activeFace; ///< the face of a transforming or modal card that was up
    Server_Player *controller = nullptr;
    int leaverCard = -1; ///< ChangesZoneAll leaver: index into the event's batch
    // FX-S3: a watcher that stands for a resolved Effect with triggers (no card of its own; the name is its source's).
    int effectId = -1;
    bool extraTurnDelayed = false;
    bool delayedEffect = false; ///< a delayed trigger: its X reads the registering card (live, else its LKI)
    QString delayedExecute;
    QStringList effectSvars; ///< the trigger SVars of the source face, parallel to effectPrep.specs
    /// The name and colour the Effect keeps: its lines read them as `NamedCard` / `ChosenColor`, since it has no card.
    QString effectChosenName;
    QString effectChosenColor;
    Prepared effectPrep;
    // ANIM-TRIG: a watcher for a trigger an Animate granted to this permanent (effectPrep holds the granter's trigger
    // lines). Judged like a printed trigger of the permanent: "Self" is the permanent.
    bool granted = false;
    /// The players the card that granted the trigger remembered (`Player.OriginalHostRemembered`), when it is known.
    QList<int> grantHostPlayers;
    bool grantHostPlayersKnown = false;
    QStringList grantSvars; ///< the trigger SVars of the granting face, parallel to effectPrep.specs
    QString grantName;      ///< the granting card, whose face holds the SVars
    QString grantProviderId;
    /// The zone the card sits in. A printed trigger names the zones it watches from (`TriggerZones$`); battlefield by
    /// default.
    QString zone = ZoneNames::TABLE;
    /// A Conspiracy in the command zone: its triggers naming no zone watch from there (Summoner's Bond).
    bool conspiracyInCommand = false;
    bool printedLost = false;
    bool lossUnknown = false;
    /// The SVars a copy's `Without:` edit (DoesntHaveThisAbility$) removed: trigger lines that run them never match.
    /// Lines keep their index, so an offer still finds its line in the copied card's script.
    QStringList withoutSvars;
    int paidX = -1; ///< a spell's own trigger offered on its paid event: the X its offer carries
};

struct Candidate
{
    int event;
    int watcher;
    int trigger;
    int rank;        ///< seat distance from the active player
    int ward = -1;   ///< a Ward trigger (TARGET-KW): the ordinal of the Ward keyword; trigger is unused
    int amount = -1; ///< DamageDealtOnce total or AttackersDeclared matched attackers; -1 keeps the event's own
    /// Defined$ TriggeredCards: indices into the batch event's event.batch this trigger's own ValidCards$ matched
    /// (watcher-relative, computed once alongside the match). Empty for every trigger but a ChangesZoneAll one.
    QList<int> matchedBatch;
    /// AttackersDeclared: the distinct players this watcher's controller attacked (PlayerCountPropertyYou$
    /// OpponentsAttackedThisCombat); -1 outside that event.
    int opponentsAttacked = -1;
    /// AttackersDeclared: the declaration's attackers as this watcher sees them (TriggerObjectsAttackers$Valid);
    /// unset outside that event.
    std::optional<QList<rules::CardFacts>> attackers;
    /// AttackersDeclared: only the declaration's attackers this trigger's ValidAttackers$ matched (as well as
    /// AttackedTarget$), for TriggerObjectsAttackers$CardPower and $GreatestCardPower; unset outside that event.
    std::optional<QList<rules::CardFacts>> matchedAttackers;
    /// LKI-TRIGGERED plural forms: the objects of the further events folded into this offer (the base record keeps
    /// the first event's). Filled where an offer merges several events (DamageDoneOnce, DamageAll, AttackerBlocked)
    /// and for an AttackersDeclared offer, whose record names no single attacker.
    TriggerEventRecord extraObjects;
    /// The player whose stack holds the offer when it is not the watcher's own controller (null: the watcher's
    /// controller holds it). Set by `TriggerController$` and by `OptionalDecider$` when another player decides.
    Server_Player *offerHolder = nullptr;
    /// The controller of the triggered ability when it is not the watcher's controller (null: the watcher's
    /// controller). `TriggerController$` changes it; `OptionalDecider$` does not (CR 603.3a).
    Server_Player *abilityController = nullptr;
};

/// The name CARDNAME and NICKNAME stand for in an offer's text: the face that is up (a transformed or modal card's
/// back face), not the card's front name. The token itself keeps the card's name, which clients look it up by.
QString textNameOf(const Watcher &watcher, const rules::CardFace *face)
{
    if (!watcher.activeFace.isEmpty() && !watcher.granted && watcher.effectId < 0 && face && !face->name.isEmpty()) {
        return face->name;
    }
    return watcher.name;
}

QString annotationFor(const rules::ScriptAbility &trigger, const QString &name, rules::TriggerSpec::Event kind)
{
    QString text = rules::TriggerOffersLinkSpec(trigger).triggerDescription().trimmed();
    text.replace(QLatin1String("CARDNAME"), name);
    text.replace(QLatin1String("NICKNAME"), name);
    if (text.isEmpty()) {
        const rules::TriggerEventRule *rule = rules::TriggerModeRegistry::instance().ruleFor(kind);
        text = rule ? rule->defaultText : QStringLiteral("When a permanent enters.");
    }
    text = QStringLiteral("Trigger: %1 Resolve to run it, or move it away to decline.").arg(text);
    return text.left(MAX_TEXT_LENGTH);
}

/// TRIG-CTX: the record an ordinary trigger offer carries about @p event (see TriggerEventRecord). @p matchedBatch
/// is this trigger's own ValidCards$ matches within event.batch (ChangesZoneAll only; see Candidate::matchedBatch).
TriggerEventRecord eventRecordFor(const TriggerEvent &event,
                                  const QList<int> &matchedBatch = {},
                                  int opponentsAttacked = -1,
                                  const std::optional<QList<rules::CardFacts>> &attackers = std::nullopt,
                                  const std::optional<QList<rules::CardFacts>> &matchedAttackers = std::nullopt)
{
    TriggerEventRecord record;
    record.player = event.controllerId;
    record.cmc = event.eventCmc;
    record.owner = event.ownerId;
    record.amount = event.eventAmount;
    if (event.kind == rules::TriggerSpec::Event::CounterAddedOnce) {
        record.addedCounterType = event.counterType;
    }
    record.scryBottom = event.scryBottom;
    record.rollHighest = event.rollHighest;
    record.opponentsAttacked = opponentsAttacked;
    record.attackers = attackers;
    record.matchedAttackers = matchedAttackers;
    // LKI-TRIGGERED: the plural Defined$ forms read every object of the event. The singular fields below keep the one
    // each names; these lists keep them all (a merged DamageDoneOnce/DamageAll offer adds the rest later).
    auto addToList = [](QList<QPointer<Server_ArrowTarget>> &objects, QList<int> &zoneChanges, QObject *object) {
        auto *card = qobject_cast<Server_Card *>(object);
        objects.append(card);
        zoneChanges.append(card ? card->getZoneChanges() : -1);
    };
    auto addAttacker = [&](QObject *object) {
        addToList(record.eventAttackers, record.eventAttackerZoneChanges, object);
    };
    auto addBlocker = [&](QObject *object) { addToList(record.eventBlockers, record.eventBlockerZoneChanges, object); };
    auto addSource = [&](QObject *object) { addToList(record.eventSources, record.eventSourceZoneChanges, object); };
    auto addTarget = [&](QObject *object) { addToList(record.eventTargets, record.eventTargetZoneChanges, object); };
    // PLAYER-SUBJECTS S2: each Triggered* player name reads its own field, filled only where the mode supplies it
    // (the rules-side TriggerScope says where; see rules::triggerScopeFor).
    const rules::TriggerScope scope = rules::triggerScopeFor(event.kind);
    if (scope.hasTriggeredActivator) {
        record.activator = event.controllerId;
    }
    if (scope.hasTriggeredCardController) {
        record.cardController = event.controllerId;
    }
    if (scope.hasTriggeredDefendingPlayer) {
        record.defendingPlayer = event.defenderPlayerId;
        record.defendingCardId = event.defenderCardId;
        record.defendingIsPlaneswalker = event.defenderIsPlaneswalker;
    }
    if (scope.hasTriggeredTarget && event.kind == rules::TriggerSpec::Event::DamageDone && event.damageToPlayer) {
        record.damagedPlayer = event.damagedPlayerId;
    }
    if (scope.hasTriggeredTargetCard && event.kind == rules::TriggerSpec::Event::DamageDone && !event.damageToPlayer) {
        auto *damaged = qobject_cast<Server_Card *>(event.damagedCard.data());
        record.damagedCard = damaged;
        record.damagedCardZoneChanges = damaged ? damaged->getZoneChanges() : -1;
    }
    if (event.kind == rules::TriggerSpec::Event::Attached) {
        // Attached: TriggeredTarget names the host (TriggeredTargetController its controller), TriggeredCard the
        // attachment.
        auto *host = qobject_cast<Server_Card *>(event.attachedTo.data());
        record.damagedPlayer = event.attachedToControllerId;
        record.damagedCard = host;
        record.damagedCardZoneChanges = host ? host->getZoneChanges() : -1;
    }
    if (scope.hasTriggeredAttackerController) {
        // Blocks: the subject is the blocker, so the attacker's controller is the other party.
        record.attackerController =
            event.kind == rules::TriggerSpec::Event::Blocks ? event.blockerControllerId : event.controllerId;
    }
    if (event.kind == rules::TriggerSpec::Event::DamageDone && event.combatDamage && event.turnPlayerId >= 0) {
        // Combat damage: the attacking player is the turn player, even when a blocker was the damage source.
        // The DamageDone scope never sets hasTriggeredAttackerController, so this must not be nested under it.
        record.attackerController = event.turnPlayerId;
    }
    if (scope.hasTriggeredCardFacts || scope.hasTriggeredAbilityCard) {
        // EVENT-CARD-AMOUNTS: the card as it was when the event happened.
        const rules::CardFacts &seen =
            event.kind == rules::TriggerSpec::Event::SpellCast ? event.spell.card : event.facts;
        if (seen.typesKnown || seen.powerKnown || seen.cmcKnown) {
            record.cardLki = seen;
            record.cardLkiController = event.controllerId;
            record.cardCopyOrigin = event.copyOrigin;
        }
    }
    if (scope.hasTriggeredCard) {
        record.card = qobject_cast<Server_Card *>(event.subject.data()); // Defined$ TriggeredCard
        record.cardZoneChanges = event.subjectZoneChanges;
    }
    if (event.kind == rules::TriggerSpec::Event::DamageDone) {
        record.damageSource = qobject_cast<Server_Card *>(event.subject.data()); // Defined$ TriggeredSource
        record.damageSourceZoneChanges = event.damageSourceZoneChanges;
        addSource(event.subject.data()); // Defined$ TriggeredSources
        if (event.damageToPlayer) {
            record.eventTargetPlayers.append(event.damagedPlayerId); // Defined$ TriggeredTargets (a player)
        } else {
            addTarget(event.damagedCard.data()); // Defined$ TriggeredTargets (a card)
        }
    }
    if (scope.hasTriggeredSourceController) {
        record.damageSourceController =
            event.kind == rules::TriggerSpec::Event::BecomesTarget ? event.sourceControllerId : event.controllerId;
    }
    if (scope.hasTriggeredCauseController) {
        // The controller of the spell or ability that caused the event (noteDiscard records it for ValidCause$).
        record.causeController = event.sourceControllerId;
    }
    if (event.kind == rules::TriggerSpec::Event::BecomesTarget && scope.hasTriggeredTargetCard &&
        !event.playerSubject) {
        // The targeted permanent: Defined$ TriggeredTarget names it (the record's damagedCard doubles as "the thing
        // the event was aimed at").
        auto *targeted = qobject_cast<Server_Card *>(event.subject.data());
        record.damagedCard = targeted;
        record.damagedCardZoneChanges = targeted ? targeted->getZoneChanges() : -1;
    }
    // LKI-TRIGGERED: the card in its new zone. A leaving card's event is noted before the move, so the new object is
    // one zone change later; a token that ceased to exist leaves the pointer null.
    if (scope.hasTriggeredCard) {
        record.newCard = record.card;
        record.newCardZoneChanges = record.cardZoneChanges;
    } else if (scope.hasTriggeredNewCard && event.newCardZoneChanges >= 0) {
        // A discarded or sacrificed card: the count the event noted for the object in the graveyard.
        record.newCard = qobject_cast<Server_Card *>(event.subject.data());
        record.newCardZoneChanges = event.newCardZoneChanges;
    } else if (scope.hasTriggeredNewCard && event.subjectZoneChanges >= 0) {
        record.newCard = qobject_cast<Server_Card *>(event.subject.data());
        record.newCardZoneChanges = event.subjectZoneChanges + 1;
    }
    // LKI-TRIGGERED: the attacker (for Blocks the subject is the blocker and blockerCard the attacker). Attackers do
    // not move between the declaration and the offer, so the live count is the event's.
    if (scope.hasTriggeredAttacker) {
        auto *attacker = qobject_cast<Server_Card *>(
            (event.kind == rules::TriggerSpec::Event::Blocks ? event.blockerCard : event.subject).data());
        record.attacker = attacker;
        record.attackerZoneChanges = attacker ? attacker->getZoneChanges() : -1;
    }
    // TRIGGERED-BLOCKER: this event's own blocker (one event per attacker and blocker), unmoved since the declaration
    // like the attacker above. A Blocks event's subject is the blocker; AttackerBlockedByCreature carries it apart.
    if (scope.hasTriggeredBlocker) {
        auto *blocker = qobject_cast<Server_Card *>(
            (event.kind == rules::TriggerSpec::Event::Blocks ? event.subject : event.blockerCard).data());
        record.blocker = blocker;
        record.blockerZoneChanges = blocker ? blocker->getZoneChanges() : -1;
        // For Blocks the event's blockerControllerId is the attacker's controller; the subject's is controllerId.
        record.blockerController =
            event.kind == rules::TriggerSpec::Event::Blocks ? event.controllerId : event.blockerControllerId;
    }
    if (event.kind == rules::TriggerSpec::Event::AttackerBlocked ||
        event.kind == rules::TriggerSpec::Event::AttackerBlockedByCreature ||
        event.kind == rules::TriggerSpec::Event::Blocks) {
        // Defined$ TriggeredBlockers: every blocker of the attacker (a merged offer adds the rest). A Blocks event's
        // subject is the blocker; the blocked-attacker events carry it apart.
        addBlocker((event.kind == rules::TriggerSpec::Event::Blocks ? event.subject : event.blockerCard).data());
    }
    if (event.kind == rules::TriggerSpec::Event::Attacks ||
        event.kind == rules::TriggerSpec::Event::AttackerUnblocked ||
        event.kind == rules::TriggerSpec::Event::AttackerBlocked ||
        event.kind == rules::TriggerSpec::Event::AttackerBlockedByCreature) {
        // Defined$ TriggeredAttackers: the one attacker of this offer (a blocked-attacker event's subject is the
        // attacker; a merged BlockersDeclared offer adds the rest).
        addAttacker(event.subject.data());
    }
    if (event.kind == rules::TriggerSpec::Event::SpellCast || event.kind == rules::TriggerSpec::Event::SpellCopy) {
        record.spell = qobject_cast<Server_Card *>(event.subject.data()); // Defined$ TriggeredSpellAbility
    } else if (event.kind == rules::TriggerSpec::Event::AbilityActivated ||
               event.kind == rules::TriggerSpec::Event::AbilityTriggered) {
        record.spell = qobject_cast<Server_Card *>(event.abilityToken.data());
    }
    if (scope.hasTriggeredSourceSA) {
        // STACK-OBJECTS: the source spell ability of the event (Defined$ TriggeredSourceSA). A BecomesTarget event
        // names the targeting spell or ability, an activated-ability event the ability token, the rest the subject.
        record.sourceSa =
            qobject_cast<Server_Card *>(event.kind == rules::TriggerSpec::Event::BecomesTarget ? event.sourceCard.data()
                                        : event.kind == rules::TriggerSpec::Event::AbilityActivated ||
                                                event.kind == rules::TriggerSpec::Event::AbilityTriggered
                                            ? event.abilityToken.data()
                                            : event.subject.data());
    }
    if (scope.hasTriggeredCards) {
        for (int idx : matchedBatch) {
            auto *card = qobject_cast<Server_Card *>(event.batch.value(idx).card.data());
            record.batch.append(card);
            record.batchZoneChanges.append(card ? card->getZoneChanges() : -1);
        }
    }
    // `SharesColorWith TriggeredProduced`: the mana the tap added, read from the event the trigger is about.
    if (event.kind == rules::TriggerSpec::Event::TapsForMana) {
        record.produced = event.produced;
        record.producedKnown = true;
    }
    return record;
}

/// Appends the objects of a merged event's record that @p objects does not name yet, keeping @p zoneChanges
/// parallel: a merged offer names every object once, and the base record already holds the first event's.
void appendUniqueObjects(QList<QPointer<Server_ArrowTarget>> &objects,
                         QList<int> &zoneChanges,
                         const QList<QPointer<Server_ArrowTarget>> &extra,
                         const QList<int> &extraZoneChanges)
{
    for (int i = 0; i < extra.size(); ++i) {
        if (objects.contains(extra[i])) {
            continue;
        }
        objects.append(extra[i]);
        zoneChanges.append(i < extraZoneChanges.size() ? extraZoneChanges[i] : -1);
    }
}

/// The player counterpart: each damaged player once.
void appendUniquePlayers(QList<int> &players, const QList<int> &extra)
{
    for (int player : extra) {
        if (!players.contains(player)) {
            players.append(player);
        }
    }
}

/// The owner a `TriggeredCardOwner` reads. The event names it when it knows it (a discard, a token); otherwise the
/// card's own "Owner:" annotation (or the zone it sits in) names it, and a draw names the player who drew.
void fillRecordOwner(Server_Game *game, const TriggerEvent &event, TriggerEventRecord &record)
{
    if (record.owner >= 0) {
        return;
    }
    if (event.kind == rules::TriggerSpec::Event::Drawn) {
        record.owner = event.controllerId; // a card drawn comes from the drawer's own library
        return;
    }
    const auto *card = qobject_cast<const Server_Card *>(event.subject.data());
    if (!card) {
        return;
    }
    auto *holder = qobject_cast<Server_Player *>(game->getPlayers().value(event.controllerId, nullptr));
    if (const Server_Player *owner = effectsupport::cardOwner(game, card, holder)) {
        record.owner = owner->getPlayerId();
    }
}

DepartedEventCard departedCardOf(const TriggerEvent &event)
{
    return {{event.subjectKey, event.subjectZoneChanges}, event.facts, event.controllerId};
}

/// TRIG-CTX: the record an offer carries: the event's own record plus the objects of the events folded into it.
TriggerEventRecord recordFor(Server_Game *game, const Candidate &candidate, const TriggerEvent &event)
{
    TriggerEventRecord record = eventRecordFor(event, candidate.matchedBatch, candidate.opponentsAttacked,
                                               candidate.attackers, candidate.matchedAttackers);
    fillRecordOwner(game, event, record);
    if (event.kind == rules::TriggerSpec::Event::Dies) {
        record.departedCard = departedCardOf(event);
    }
    const TriggerEventRecord &extra = candidate.extraObjects;
    appendUniqueObjects(record.eventAttackers, record.eventAttackerZoneChanges, extra.eventAttackers,
                        extra.eventAttackerZoneChanges);
    appendUniqueObjects(record.eventBlockers, record.eventBlockerZoneChanges, extra.eventBlockers,
                        extra.eventBlockerZoneChanges);
    appendUniqueObjects(record.eventSources, record.eventSourceZoneChanges, extra.eventSources,
                        extra.eventSourceZoneChanges);
    appendUniqueObjects(record.eventTargets, record.eventTargetZoneChanges, extra.eventTargets,
                        extra.eventTargetZoneChanges);
    appendUniquePlayers(record.eventTargetPlayers, extra.eventTargetPlayers);
    record.votedSame = extra.votedSame;
    record.votedDiff = extra.votedDiff;
    return record;
}

/// The card a leaver watcher stands for: the event's subject (or batch card for ChangesZoneAll), even after a
/// token was retired (the pointer stays while the undo snapshot parks it).
Server_Card *leaverCardOf(const Watcher &watcher, const QList<TriggerEvent> &events)
{
    if (watcher.leaverEvent < 0 || watcher.leaverEvent >= events.size()) {
        return nullptr;
    }
    const TriggerEvent &ev = events.at(watcher.leaverEvent);
    if (watcher.leaverCard >= 0) {
        return qobject_cast<Server_Card *>(ev.batch.value(watcher.leaverCard).card.data());
    }
    return qobject_cast<Server_Card *>(ev.subject.data());
}

/// The zone-change count the leaver had before the event moved it: the object that triggered was that one, and its
/// remembered / exiled-with records carry that count.
int leaverZoneChangesOf(const Watcher &watcher, const QList<TriggerEvent> &events)
{
    if (watcher.leaverEvent < 0 || watcher.leaverEvent >= events.size()) {
        return -1;
    }
    const TriggerEvent &ev = events.at(watcher.leaverEvent);
    if (watcher.leaverCard >= 0) {
        return ev.batch.value(watcher.leaverCard).zoneChanges;
    }
    if (ev.subjectZoneChanges >= 0) {
        return ev.subjectZoneChanges;
    }
    if (ev.newCardZoneChanges >= 1) {
        return ev.newCardZoneChanges - 1;
    }
    return -1;
}

/// Whether the leaver watcher's card was on the battlefield when it triggered (never a Cycled card from hand, a
/// SpellCast self-trigger on the stack, or a ZoneChanged / ChangesZoneAll move from another zone).
bool leaverWasOnBattlefield(const Watcher &watcher, const QList<TriggerEvent> &events)
{
    if (watcher.leaverEvent < 0 || watcher.leaverEvent >= events.size()) {
        return false;
    }
    const TriggerEvent &ev = events.at(watcher.leaverEvent);
    if (ev.kind == rules::TriggerSpec::Event::Cycled || ev.kind == rules::TriggerSpec::Event::SpellCast) {
        return false;
    }
    if (ev.kind == rules::TriggerSpec::Event::ZoneChanged || ev.kind == rules::TriggerSpec::Event::ChangesZoneAll) {
        return ev.originZone == QLatin1String(ZoneNames::TABLE);
    }
    return true;
}

/// Marks @p record when the offering permanent is itself the card that left the battlefield: alone (its Dies or
/// ZoneChanged event) or as one of a ChangesZoneAll batch, whose facts then become its last-known ones.
void noteDepartedSource(TriggerEventRecord &record,
                        const Watcher &watcher,
                        const Candidate &candidate,
                        const TriggerEvent &event)
{
    if (watcher.card || watcher.leaverEvent != candidate.event) {
        return;
    }
    if (watcher.leaverCard >= 0) {
        record.cardIsSource = true; // only a card that left a battlefield is made a batch leaver
        record.cardLki = event.batch.value(watcher.leaverCard).facts;
        record.cardLkiController = event.batch.value(watcher.leaverCard).controllerId;
        return;
    }
    record.cardIsSource =
        event.kind == rules::TriggerSpec::Event::Dies || event.originZone == QLatin1String(ZoneNames::TABLE);
}

/// The record a Ward offer carries: the targeting spell and its controller (who pays or has it countered).
TriggerEventRecord wardEventRecordFor(const TriggerEvent &event)
{
    TriggerEventRecord record;
    record.player = event.sourceControllerId;
    record.card = qobject_cast<Server_Card *>(event.sourceCard.data());
    return record;
}

/// CS7: whether @p watcher's own play permission is the one @p subject was played through. @p sources are every
/// permanent whose permission covered the play: the watcher among several is Unknown (sourceKnown unset).
void setThroughSource(rules::SpellFacts &spell,
                      const Server_Card *subject,
                      const QList<const Server_Card *> &sources,
                      const Server_Card *watcher)
{
    const bool listed = watcher && sources.contains(watcher);
    spell.sourceKnown = subject != nullptr && !(listed && sources.size() > 1);
    spell.throughSource = listed;
}

/// ChangesZone `NotThisAbility$ True`: the event's card was moved (or made) by the resolve of the watcher's own
/// trigger, so the watcher must not trigger on it again. The resolve record pushed for the command still running
/// is the trigger that just resolved; a manual move or a phase change has no resolve command and never suppresses.
bool putByOwnTrigger(const Server_Game *game, const TriggerEvent &event, const Server_Card *watcher)
{
    if (!watcher || game->getCommandResolveDepth() <= 0 || !game->hasResolveHistory()) {
        return false;
    }
    const auto *subject = qobject_cast<const Server_Card *>(event.subject.data());
    if (!subject) {
        return false; // a token that is gone: unknown, so it is still offered
    }
    return serverrules::resolveCausedEvent(game->lastResolveRecord(), watcher->getId(), subject->getId());
}

/// Mode$ Championed: whether @p record is the resolve of a trigger of the permanent @p sourceCardId and it took the
/// card @p cardId off a battlefield (the exile a Champion keyword's ChampionExile link makes).
bool resolveTookFromBattlefield(const ResolveRecord &record, int sourceCardId, int cardId)
{
    if (record.spellSnapshot.offeredTriggerSourceId == sourceCardId) {
        for (const ResolveUndoStep &step : record.steps) {
            for (const ResolveSnapshotCard &left : step.leftBattlefield) {
                if (left.cardId == cardId || left.movedCardId == cardId) {
                    return true;
                }
            }
        }
    }
    return std::any_of(record.members.cbegin(), record.members.cend(), [&](const ResolveRecord &member) {
        return resolveTookFromBattlefield(member, sourceCardId, cardId);
    });
}
} // namespace

namespace serverrules
{

bool resolveCausedEvent(const ResolveRecord &record, int sourceCardId, int cardId)
{
    bool caused = sourceCardId >= 0 && record.spellSnapshot.offeredTriggerSourceId == sourceCardId;
    if (!caused) {
        for (const ResolveRecord &member : record.members) {
            caused = resolveCausedEvent(member, sourceCardId, cardId);
            if (caused) {
                break;
            }
        }
    }
    if (!caused) {
        return false;
    }
    for (const ResolveUndoStep &step : record.steps) {
        if (step.createdTokenIds.contains(cardId) || (step.kind == ResolveUndoStep::Handler && step.cardId == cardId)) {
            return true;
        }
    }
    for (const ResolveRecord &member : record.members) {
        if (resolveCausedEvent(member, sourceCardId, cardId)) {
            return true;
        }
    }
    return false;
}

} // namespace serverrules

/// STATIC-ENDS: the Effect @p effectId exiles itself as its `Static$` trigger matches, in the same command. Nothing is
/// offered. The undo step rides with the resolve this command made (not a combat record), else a record of its own.
static void endEffectStatic(Server_Game *game, int effectId, const QString &sourceName)
{
    const QList<EffectStatic> &entries = game->getEffectStatics();
    int index = -1;
    for (int i = 0; i < entries.size(); ++i) {
        if (entries[i].id == effectId) {
            index = i;
            break;
        }
    }
    if (index < 0) {
        return;
    }
    const EffectStatic entry = entries[index];
    game->removeEffectStaticById(effectId);
    serverrules::invalidateActiveEvalCache(game);
    ResolveUndoStep step =
        effecthandlers::handlerStep(QStringLiteral("EffectStatic"), entry.controllerId, entry.sourceCardId);
    step.data.insert(QStringLiteral("ended"), true);
    step.data.insert(QStringLiteral("endedIndex"), index);
    step.data.insert(QStringLiteral("endedMoment"), game->effectsNextMoment());
    step.data.insert(QStringLiteral("endedEntry"), QVariant::fromValue(entry));
    if (game->getCommandResolveDepth() > 0 && game->hasResolveHistory() &&
        game->lastResolveRecord().kind == ResolveRecord::Spell) {
        game->addToResolve(game->getResolveDepth(), {}, {step});
        return;
    }
    ResolveRecord record;
    record.noSpell = true;
    record.spellName = sourceName;
    record.casterPlayerId = entry.controllerId;
    record.steps.append(step);
    game->pushResolveRecord(record);
}

namespace
{
/// MANA-SPENT-TRIGGER (CR 106.6, 603.2, 605.1a): a spell paid with mana its source tagged with `TriggersWhenSpent$`
/// raises that source's SpellCast line once per mana spent, controlled by the caster, when the line's `ValidCard$` and
/// `ValidActivatingPlayer$` accept the spell. The offer is a granted-trigger token named for the source (the face
/// holding the SVars). A source is offered only when it is certain its tagged mana was spent (low > 0): mana tapped
/// for this payment, or floating mana that was all spent. A mixed pool that can't tell which mana went gets a notice
/// naming the source so the player can resolve the trigger by hand; a payment made by hand offers nothing.
void offerSpentManaTriggers(Server_Game *game,
                            const rules::CardScriptLibrary &library,
                            const QList<TriggerEvent> &events,
                            GameEventStorage &ges,
                            QList<QPair<int, int>> *createdOut)
{
    const rules::TriggerEventRule *rule =
        rules::TriggerModeRegistry::instance().ruleFor(rules::TriggerSpec::Event::SpellCast);
    for (const TriggerEvent &event : events) {
        if (event.kind != rules::TriggerSpec::Event::SpellCast || !event.spellPaidEvent || !rule ||
            !event.spell.spentFrom.known) {
            continue;
        }
        auto *caster = qobject_cast<Server_Player *>(game->getPlayers().value(event.controllerId));
        Server_CardZone *stack = caster ? caster->getZones().value(ZoneNames::STACK) : nullptr;
        Server_CardZone *table = caster ? caster->getZones().value(ZoneNames::TABLE) : nullptr;
        if (!stack || !table || caster->getConceded()) {
            continue;
        }
        for (const rules::SpentProvenance::Source &source : event.spell.spentFrom.sources) {
            if (source.spentSvar.isEmpty() || (source.low <= 0 && source.high <= 0)) {
                continue;
            }
            Server_Card *host = table->getCard(source.id);
            if (!host || host->getZoneChanges() != source.zoneChanges || host->getFaceDown()) {
                continue;
            }
            const rules::CardFace *face = serverrules::faceOf(library, host);
            if (!face || !face->svars.contains(source.spentSvar)) {
                continue;
            }
            const rules::ScriptAbility line = rules::effectTriggerLine(face->svars.value(source.spentSvar));
            const rules::TriggerSpec spec = rules::TriggerSpec::parse(line);
            if (!spec.unsupported.isEmpty() || !rules::checkTriggerLine(*face, line).isEmpty() ||
                !spec.matches(event.abilityPaidEvent ? rules::TriggerSpec::Event::AbilityActivated
                                                     : rules::TriggerSpec::Event::SpellCast)) {
                continue;
            }
            rules::TriggerContext context;
            context.spell = event.spell;
            context.spell.card.isSource = false;
            context.spell.card.youControl = true;
            context.casterIsController = true;
            context.turnPlayerKnown = event.turnPlayerId >= 0;
            context.casterIsTurnPlayer = event.turnPlayerId >= 0 && event.controllerId == event.turnPlayerId;
            context.controllerIsTurnPlayer = context.casterIsTurnPlayer;
            // An activated ability: the line is `ValidSA$ Spell,Activated` for You (mana_ability.cpp), already
            // checked against AbilityActivated above, and the caster is the activator.
            if (!event.abilityPaidEvent && !rule->matches(spec, context)) {
                continue;
            }
            if (source.low <= 0) {
                // A mixed pool could have spent this tagged mana (high > 0) or not (low == 0): the server can't tell,
                // so it cannot offer the trigger; record the gap and tell the caster to resolve it by hand if it was
                // theirs.
                const QString reason =
                    QStringLiteral("%1 may have had its \"when you spend this mana\" trigger missed: the pool had "
                                   "other mana of the same colour; resolve the trigger by hand")
                        .arg(host->getName());
                gaplog::noteResolveGap(game, QStringLiteral("trigger:spent-mana-unknown"), host->getName(),
                                       source.spentSvar, {},
                                       QStringLiteral("the mana pool was mixed; the spent-mana trigger may have been "
                                                      "missed"),
                                       QStringLiteral("trigger"), spec.mode);
                ges.enqueueGameEvent(gaplog::resolveRefusedNotice(-1, effecthandlers::nameOf(host), {}, reason),
                                     caster->getPlayerId());
                continue;
            }
            for (int n = 0; n < source.low; ++n) {
                Server_Card *offer = effectsupport::createAbilityOffer(
                    caster, stack, {host->getName(), host->getProviderId()},
                    annotationFor(line, host->getName(), rules::TriggerSpec::Event::SpellCast),
                    AbilityTokenMark{host, -1, rules::kGrantedTriggerOffer}, ges);
                if (!host->getActiveFace().isEmpty()) {
                    offer->setActiveFace(host->getActiveFace());
                }
                offer->setOfferedTriggerSvar(source.spentSvar);
                offer->setOfferedEvent(eventRecordFor(event));
                if (createdOut) {
                    createdOut->append({caster->getPlayerId(), offer->getId()});
                }
                Event_GameLogNotice notice;
                notice.set_notice_type(Event_GameLogNotice::TRIGGER_OFFERED);
                notice.set_card_id(offer->getId());
                notice.set_card_name(effecthandlers::nameOf(host).toStdString());
                ges.enqueueGameEvent(notice, caster->getPlayerId());
            }
        }
    }
}
} // namespace

bool readCreatedTokenFacts(const rules::CardScriptLibrary &library, TriggerEvent &event)
{
    if (event.kind != rules::TriggerSpec::Event::ChangesZoneAll || !event.originZone.isEmpty()) {
        return false;
    }
    if (event.factsFrozen) {
        return true;
    }
    for (ZoneBatchCard &entry : event.batch) {
        const auto *token = qobject_cast<const Server_Card *>(entry.card.data());
        if (token && token->getZone() && token->getZone()->getName() == ZoneNames::TABLE &&
            token->getZoneChanges() == entry.zoneChanges) {
            entry.facts = serverrules::factsOf(library, token, true);
        }
    }
    return true;
}

void offerTriggers(Server_Game *game,
                   const QList<TriggerEvent> &allEvents,
                   GameEventStorage &ges,
                   QList<QPair<int, int>> *createdOut)
{
    if (allEvents.isEmpty() || !game->getAutomateCardEffects()) {
        return;
    }
    Server_Room *room = game->getRoom();
    const rules::CardScriptLibrary *library = room ? room->getServer()->getCardScriptLibrary() : nullptr;
    if (!library) {
        return;
    }

    std::optional<serverrules::BoardEvalScope> evalScope;
    evalScope.emplace(game, *library);
    offerSpentManaTriggers(game, *library, allEvents, ges, createdOut);
    // The ability-cost-paid event exists only for the spent-mana triggers above; no other trigger judges it.
    QList<TriggerEvent> judgedEvents;
    for (const TriggerEvent &event : allEvents) {
        if (event.abilityPaidEvent) {
            continue;
        }
        judgedEvents.append(event);
        readCreatedTokenFacts(*library, judgedEvents.last());
    }
    const QList<TriggerEvent> &rawEvents = judgedEvents;
    if (rawEvents.isEmpty()) {
        return;
    }

    // KW-HAUNT: pruneEffectStatics keeps a haunt link past the death of its haunted creature so the offers below can
    // still see it (a state-based death prunes before it offers). Once they have judged this batch, drop the links
    // whose haunted creature is gone.
    struct HauntLinkSweep
    {
        Server_Game *game;
        ~HauntLinkSweep()
        {
            QList<int> dead;
            for (const EffectStatic &entry : game->getEffectStatics()) {
                if (entry.hauntLink && !serverrules::effectSourceCard(game, entry)) {
                    dead.append(entry.id);
                }
            }
            for (int id : dead) {
                game->removeEffectStaticById(id);
            }
        }
    } hauntLinkSweep{game};

    // Mode$ Championed (CR 702.72): a card a champion exiled to pay its cost. The exile is the ZoneChanged its own
    // resolve made (the Champion keyword's ChampionExile link), so the event is derived from it: the champion is the
    // subject and the exiled card rides in the explored slot. Nothing is derived when the champion was sacrificed.
    QList<TriggerEvent> championedEvents;
    if (game->getCommandResolveDepth() > 0 && game->hasResolveHistory()) {
        for (const TriggerEvent &e : rawEvents) {
            const auto *exiled = qobject_cast<const Server_Card *>(e.subject.data());
            if (e.kind != rules::TriggerSpec::Event::ZoneChanged || !exiled || e.originZone != ZoneNames::TABLE ||
                e.destinationZone != ZoneNames::EXILE) {
                continue;
            }
            for (Server_AbstractPlayer *abstractPlayer : game->getPlayers().values()) {
                const auto *player = qobject_cast<const Server_Player *>(abstractPlayer);
                if (!player) {
                    continue;
                }
                for (Server_Card *champion : serverrules::permanentsOf(player)) {
                    const rules::CardFace *face = serverrules::printedFaceOf(*library, champion);
                    if (champion == exiled || !face || !face->svars.contains(rules::keywordSVar(u"ChampionExile")) ||
                        !resolveTookFromBattlefield(game->lastResolveRecord(), champion->getId(), exiled->getId())) {
                        continue;
                    }
                    TriggerEvent championed;
                    championed.kind = rules::TriggerSpec::Event::Championed;
                    championed.subject = champion;
                    championed.subjectZoneChanges = champion->getZoneChanges();
                    serverrules::applyPublicIdentity(championed, champion);
                    championed.controllerId = player->getPlayerId();
                    championed.turnPlayerId = game->getActivePlayer();
                    championed.facts = serverrules::factsOf(*library, champion, true);
                    championed.exploredCard = const_cast<Server_Card *>(exiled);
                    championed.exploredFacts = e.facts;
                    championed.exploredKnown = true;
                    championedEvents.append(championed);
                }
            }
        }
    }
    QList<TriggerEvent> withChampioned;
    if (!championedEvents.isEmpty()) {
        withChampioned = rawEvents + championedEvents;
    }
    const QList<TriggerEvent> &baseEvents = championedEvents.isEmpty() ? rawEvents : withChampioned;
    QList<TriggerEvent> expandedEvents;
    const QList<TriggerEvent> *eventsPtr = &baseEvents;
    const bool hasCreatedToken = std::any_of(baseEvents.cbegin(), baseEvents.cend(), [](const TriggerEvent &e) {
        return e.kind == rules::TriggerSpec::Event::Entered && e.token && !e.faceDown;
    });
    if (hasCreatedToken) {
        expandedEvents.reserve(baseEvents.size() * 3);
        for (const TriggerEvent &e : baseEvents) {
            expandedEvents.append(e);
            if (e.kind == rules::TriggerSpec::Event::Entered && e.token && !e.faceDown) {
                TriggerEvent created = e;
                created.kind = rules::TriggerSpec::Event::TokenCreated;
                if (created.ownerId < 0) {
                    created.ownerId = created.controllerId;
                }
                if (const auto *card = qobject_cast<const Server_Card *>(created.subject.data());
                    !created.factsFrozen && card && card->getZone() && card->getZone()->getName() == ZoneNames::TABLE &&
                    card->getZoneChanges() == created.subjectZoneChanges) {
                    created.facts = serverrules::factsOf(*library, card, true);
                }
                expandedEvents.append(created);
                TriggerEvent createdOnce = created;
                createdOnce.kind = rules::TriggerSpec::Event::TokenCreatedOnce;
                expandedEvents.append(createdOnce);
            }
        }
        eventsPtr = &expandedEvents;
    }
    const QList<TriggerEvent> &events = *eventsPtr;

    gaplog::GapScope gapScope(game, QString(), QStringLiteral("trigger-offers")); // GAP-LOG
    // The state check runs after every command, so it records no gaps of its own.
    const bool stateCheck = events.first().kind == rules::TriggerSpec::Event::State;
    // PhaseCount$: how many times each phase (and the mains together) has begun this turn. The tally lives on the game
    // so it dies with it, and restarts when the turn number moves on.
    QList<QPair<int, int>> phaseCounts(events.size(), {-1, -1}); // {this phase, either main}
    for (int e = 0; e < events.size(); ++e) {
        if (events[e].kind != rules::TriggerSpec::Event::Phase || events[e].phase < 0 || events[e].phase > 15) {
            continue;
        }
        static const char *turnKey = "phaseTallyTurn";
        static const char *countsKey = "phaseTallyCounts";
        const int turn = game->getTurnNumber();
        QVariantList tally = game->property(countsKey).toList();
        if (game->property(turnKey).toInt() != turn || tally.size() != 16) {
            tally.clear();
            for (int i = 0; i < 16; ++i) {
                tally.append(0);
            }
            game->setProperty(turnKey, turn);
        }
        const int phase = events[e].phase;
        tally[phase] = tally[phase].toInt() + 1;
        game->setProperty(countsKey, tally);
        const bool isMain = phase == 3 || phase == 9;
        phaseCounts[e] = {tally[phase].toInt(), isMain ? tally[3].toInt() + tally[9].toInt() : -1};
    }
    // DAMAGED-BY: damage to a permanent is remembered before state-based actions see it die.
    for (const TriggerEvent &event : events) {
        if (event.kind == rules::TriggerSpec::Event::DamageDone && !event.excessDamage && !event.combatDamage &&
            event.eventAmount > 0) {
            game->noteNonCombatDamage({event.controllerId, event.eventAmount, event.facts});
        }
        if (event.kind == rules::TriggerSpec::Event::DamageDone && !event.excessDamage && event.eventAmount > 0) {
            game->noteDamageTally(event);
        }
        if (event.kind == rules::TriggerSpec::Event::CounterAddedOnce && event.eventAmount > 0) {
            const auto *card = qobject_cast<const Server_Card *>(event.subject.data());
            if (card) {
                const QString &type = event.counterType;
                const QString forge = type == QLatin1String("+1/+1")   ? QStringLiteral("P1P1")
                                      : type == QLatin1String("-1/-1") ? QStringLiteral("M1M1")
                                                                       : type.toUpper();
                game->noteCountersAdded({event.counterPutter, event.controllerId, forge, event.eventAmount,
                                         qMakePair(objectSerial(card), event.subjectZoneChanges),
                                         serverrules::factsOf(*library, card, true)});
            }
        }
        const auto *source = qobject_cast<const Server_Card *>(event.subject.data());
        const auto *victim = qobject_cast<const Server_Card *>(event.damagedCard.data());
        if (event.kind == rules::TriggerSpec::Event::DamageDone && !event.excessDamage && source && victim &&
            event.eventAmount > 0) {
            game->noteDamagedBy({victim->getSerial(), victim->getZoneChanges()},
                                {source->getSerial(), source->getZoneChanges()});
        }
    }
    const QList<int> seats = game->seatsFrom(game->getActivePlayer(), game->turnOrderStep());
    auto rankOf = [&seats](int playerId) -> int {
        const qsizetype at = seats.indexOf(playerId);
        return at < 0 ? 0 : int(at);
    };

    QHash<QString, Prepared> prepared;
    auto prepare = [&](const QString &name, const QString &activeFace,
                       const QStringList &withoutSvars = {}) -> const Prepared & {
        const QString key =
            name + QLatin1Char('\x1f') + activeFace + QLatin1Char('\x1e') + withoutSvars.join(QLatin1Char(','));
        auto it = prepared.find(key);
        if (it != prepared.end()) {
            return it.value();
        }
        Prepared entry;
        auto lookup = library->find(name);
        if (lookup && !activeFace.isEmpty()) {
            for (int f = 0; f < lookup.script->faces.size(); ++f) {
                if (lookup.script->faces[f].name == activeFace) {
                    lookup.face = f;
                    break;
                }
            }
            // KW-FUSE: a fused spell's trigger names the whole card, a face of its fused script.
            if (lookup.script->isSplit() && activeFace == lookup.script->cockatriceName()) {
                if (const auto fused = serverrules::fusedScriptOf(lookup.script)) {
                    lookup.script = fused;
                    lookup.face = 0;
                }
            }
        }
        // No script, or a split card, where the server doesn't know which half it was.
        if (lookup && lookup.face >= 0) {
            const rules::CardFace &face = lookup.script->faces[lookup.face];
            const rules::FaceSupport support = rules::checkSupport(face);
            if (support.vetoed && !stateCheck) {
                gaplog::noteResolveGaps(game, support.vetoReasons, name, QStringLiteral("veto"), {},
                                        QStringLiteral("trigger"));
            }
            if (!support.abilitiesVetoed) {
                entry.face = &face;
                for (int i = 0; i < face.triggers.size(); ++i) {
                    const QString source = QStringLiteral("T:%1").arg(i);
                    bool supported = false;
                    QStringList reasons;
                    for (const rules::AbilitySupport &a : support.abilities) {
                        supported = supported || (a.source == source && a.supported);
                        if (a.source == source && !a.supported) {
                            reasons += a.reasons;
                        }
                    }
                    rules::TriggerSpec spec = rules::cachedTriggerSpec(face, face.triggers[i]);
                    // M1-2: a `Static$ True` line whose chain asks nothing is offered, then run at the end of the
                    // command (runStaticOffers). The refusal stays on every other static line.
                    if (spec.staticRuns) {
                        if (supported && rules::staticTriggerRuns(face, face.triggers[i])) {
                            spec.staticCleanup = false;
                        } else {
                            spec.staticRuns = false;
                        }
                    }
                    // M1-3: Untap has no priority, so a line there that the runner cannot run is never an
                    // ordinary offer either.
                    if (spec.event == rules::TriggerSpec::Event::Phase && spec.phase == 0 && !spec.staticRuns) {
                        spec.unsupported.append(QStringLiteral("chain"));
                    }
                    // GAP-LOG: a trigger the server offers only as a manual reminder, or not at all.
                    if (!stateCheck && (!supported || !spec.unsupported.isEmpty())) {
                        reasons += spec.unsupported;
                        if (reasons.isEmpty()) {
                            reasons << QStringLiteral("trigger:unsupported");
                        }
                        for (const QString &reason : reasons) {
                            gaplog::noteResolveGap(game, reason, name, source, {}, {}, QStringLiteral("trigger"),
                                                   spec.mode);
                        }
                    }
                    if (!supported ||
                        withoutSvars.contains(rules::TriggerOffersLinkSpec(face.triggers[i]).execute().trimmed())) {
                        spec.unsupported.append(QStringLiteral("chain")); // never matches
                    }
                    entry.specs.append(spec);
                }
            }
        }
        return prepared.insert(key, entry).value();
    };

    // AU1: a permanent that became a copy is watched as the card it copies, the face serverrules::faceOf reads, and
    // its offers carry that name (the resolver finds the trigger line by the offer's name). Triggers the copy effect
    // added are not on that card; grantedTriggersOf gives them. A script token is still looked up by its own
    // name: the resolver finds an offer's line by name, so a token offer would not resolve (still manual).
    auto watcherOf = [](Server_Card *card, Server_Player *player) -> Watcher {
        if (card->getCopyOf().isEmpty() || !card->getTokenScript().isEmpty()) {
            return {card, -1, card->getName(), card->getProviderId(), card->getActiveFace(), player};
        }
        Watcher copy{card, -1, card->getCopyOf(), QString(), QString(), player};
        for (const QString &item : card->getCopyMods().grantedAbility.split(QLatin1Char('\n'), Qt::SkipEmptyParts)) {
            if (item.startsWith(QLatin1String("Without:"))) {
                copy.withoutSvars.append(item.mid(8).trimmed());
            }
        }
        return copy;
    };
    // Every candidate watcher: face-up, scripted permanents of players still in the game, then the cards that left
    // in this command. Offers are ordered by seat afterwards, so only the order within one player matters.
    QList<Watcher> watchers;
    for (Server_AbstractPlayer *abstractPlayer : game->getPlayers()) {
        auto *player = qobject_cast<Server_Player *>(abstractPlayer);
        Server_CardZone *table = player ? player->getZones().value(ZoneNames::TABLE) : nullptr;
        if (!table || player->getConceded()) {
            continue;
        }
        for (Server_Card *card : table->getCards()) {
            if (!card->getFaceDown() && !card->isOfferedTrigger() && serverrules::exists(card)) {
                Watcher w = watcherOf(card, player);
                // EXCHANGE-TEXT-BOX: a permanent reading another card's text box is watched as that card, the way a
                // copy is: its offers carry the partner's name and resolve against the partner's trigger lines.
                if (const rules::CardFace *swapped = serverrules::swappedTextBoxFaceOf(game, card)) {
                    w.name = swapped->name;
                    w.providerId.clear();
                    w.activeFace.clear();
                }
                const AbilityLoss loss = abilityLossOf(game, *library, card);
                w.printedLost = (loss.kind == AbilityLossKind::Lost);
                w.lossUnknown = (loss.kind == AbilityLossKind::Unknown);
                watchers.append(w);
                // U-MECH-MUTATE: every card merged into a permanent keeps its own trigger lines. One watcher per
                // component, named after it, so its offers carry that component's name and its own line index and
                // resolve against its own script. Ability loss is the host's, for all of them.
                if (card->isMerged() && card->getCopyOf().isEmpty()) {
                    for (const Server_Card *component : card->getMergedCards()) {
                        Watcher merged{card, -1, component->getName(), component->getProviderId(), QString(), player};
                        merged.printedLost = w.printedLost;
                        merged.lossUnknown = w.lossUnknown;
                        watchers.append(merged);
                    }
                }
            }
        }
    }
    // Triggers an Animate granted to a permanent for as long as its buff lasts (ANIM-TRIG). One watcher per buff.
    for (const EndOfTurnBuff &buff : game->getEotBuffs()) {
        if (buff.sourceName.isEmpty()) {
            continue;
        }
        auto *player = qobject_cast<Server_Player *>(game->getPlayers().value(buff.targetPlayerId, nullptr));
        Server_CardZone *table =
            player && !player->getConceded() ? player->getZones().value(ZoneNames::TABLE) : nullptr;
        Server_Card *card = table ? table->getCard(buff.targetCardId) : nullptr;
        if (!card || card->isOfferedTrigger()) {
            continue;
        }
        const QList<LiveGrantedLine> grantedLines = liveGrantedLines(game, buff, card, GrantedLineKind::Triggers);
        if (grantedLines.isEmpty() || !grantedLines.first().certain) {
            continue; // lost, or only maybe kept: never offer a trigger on a guess
        }
        const LiveGrantedLine &granted = grantedLines.first();
        const Prepared &granter = prepare(buff.sourceName, QString());
        if (!granter.face) {
            continue;
        }
        // A face-down permanent has what it was granted too; its offer must not say which card it is.
        Watcher watcher{card, -1, card->getName(), card->getProviderId(), card->getActiveFace(), player};
        if (card->getFaceDown()) {
            watcher = {card, -1, QStringLiteral("Face-down card"), QString(), QString(), player};
        }
        watcher.granted = true;
        watcher.grantSvars = granted.lines;
        watcher.grantName = buff.sourceName;
        watcher.grantProviderId = buff.grantProviderId;
        watcher.effectPrep.face = granter.face;
        for (const QString &name : granted.lines) {
            const rules::ScriptAbility line = rules::effectTriggerLine(granter.face->svars.value(name));
            rules::TriggerSpec spec = rules::TriggerSpec::parse(line);
            // Only a trigger naming no zone or the battlefield watches from it.
            const QStringList zones = rules::triggerZoneNames(line);
            if (!zones.isEmpty() && !zones.contains(QStringLiteral("Battlefield"))) {
                spec.unsupported.append(QStringLiteral("zone")); // never matches here
            }
            if (!rules::checkTriggerLine(*granter.face, line).isEmpty()) {
                spec.unsupported.append(QStringLiteral("chain")); // never matches
            }
            watcher.effectPrep.specs.append(spec);
        }
        watchers.append(watcher);
    }
    // CONT-ADDTRIGGER: triggers a continuous static grants to a permanent while it is on and the permanent is in its
    // affected set. Derived from the live board each call (nothing stored, so nothing to undo). One watcher per grant
    // line, judged like an Animate-granted trigger.
    {
        const int printedWatchers = watchers.size();
        for (int w = 0; w < printedWatchers; ++w) {
            Server_Card *card = watchers[w].card.data();
            if (!card || watchers[w].granted || watchers[w].effectId >= 0) {
                continue;
            }
            const GrantedTriggerSet grants = grantedTriggersOf(game, *library, card);
            for (const GrantedTriggerSet::Line &line : grants.lines) {
                Watcher watcher{
                    card, -1, card->getName(), card->getProviderId(), card->getActiveFace(), watchers[w].controller};
                watcher.granted = true;
                watcher.grantHostPlayers = line.hostPlayers;
                watcher.grantHostPlayersKnown = line.hostPlayersKnown;
                watcher.grantSvars = line.svars;
                // A gained trigger is printed on the card the ability comes from: the offer is named after that card,
                // whose SVars hold the Execute$ chain. An AddTrigger$ grant is named after its grantor.
                watcher.grantName = line.gained ? line.face->name : line.grantor->getName();
                watcher.grantProviderId =
                    line.gained && line.printedOn ? line.printedOn->getProviderId() : line.grantor->getProviderId();
                watcher.effectPrep.face = line.face;
                for (const QString &name : line.svars) {
                    const rules::ScriptAbility trigger = grantedTriggerLineOf(*line.face, name);
                    rules::TriggerSpec spec = rules::TriggerSpec::parse(trigger);
                    if (!rules::checkTriggerLine(*line.face, trigger).isEmpty()) {
                        spec.unsupported.append(QStringLiteral("chain")); // never matches
                    }
                    watcher.effectPrep.specs.append(spec);
                }
                watchers.append(watcher);
            }
        }
    }
    // The Effects with triggers still running (FX-S3): each is a watcher whose triggers come from SVars.
    for (const serverrules::EffectTriggerSource &source : serverrules::effectTriggerSources(game, *library)) {
        if (source.controller->getConceded()) {
            continue;
        }
        Watcher watcher{nullptr,
                        -1,
                        source.card ? source.card->getName() : source.sourceName,
                        source.card ? source.card->getProviderId() : source.sourceProviderId,
                        source.sourceActiveFace,
                        source.controller};
        watcher.effectId = source.effectId;
        watcher.extraTurnDelayed = source.extraTurnDelayed;
        watcher.delayedEffect = source.delayed;
        watcher.delayedExecute = source.delayedExecute;
        watcher.effectSvars = source.triggers;
        watcher.effectChosenName = source.chosenName;
        watcher.effectChosenColor = source.chosenColor;
        watcher.effectPrep.face = source.face;
        for (const QString &name : source.triggers) {
            if (source.spentTriggers.contains(name)) {
                // A one-off trigger already offered: a placeholder keeps the ordinal of the later ones.
                watcher.effectPrep.specs.append(rules::TriggerSpec());
                continue;
            }
            // STATIC-ENDS: a `Static$` trigger that exiles its Effect is matched like a watcher; the match ends it.
            const QString svarValue = source.face->svars.value(name);
            const bool endsEffect =
                !source.extraTurnDelayed && rules::effectTriggerEndsEffect(source.face->svars, name);
            const rules::ScriptAbility line = endsEffect ? rules::effectEndsTriggerLine(svarValue)
                                              : source.extraTurnDelayed
                                                  ? rules::extraTurnDelayedTriggerLine(svarValue, source.delayedExecute)
                                                  : rules::effectTriggerLine(svarValue, true);
            rules::TriggerSpec spec = rules::TriggerSpec::parse(line);
            const bool remembers = !source.extraTurnDelayed && rules::effectTriggerRemembers(svarValue);
            if (!endsEffect) {
                // P3b: an Effect's `Static$ True` line whose chain asks nothing is offered, then run at the end of the
                // command (runStaticOffers), as a printed one is.
                if (!rules::checkEffectTriggerLine(*source.face, line, remembers, source.delayed).isEmpty()) {
                    spec.unsupported.append(QStringLiteral("chain")); // never matches
                } else if (rules::effectStaticTriggerRuns(*source.face, line, remembers)) {
                    spec.staticCleanup = false;
                }
            }
            watcher.effectPrep.specs.append(spec);
        }
        watchers.append(watcher);
    }
    // TriggerZones$ (or EffectZone$): a card outside the battlefield is a watcher too, but only for the triggers that
    // name its zone (the candidate loop checks). Battlefield is the default, so only the other zones are scanned here:
    // a graveyard, command zone or exile card (a permanent's last-known self, a commander, a suspend card), and a card
    // in hand, in its library or on the stack (a static trigger that works while the card is there, e.g. "whenever you
    // cast another instant or sorcery" on a card in hand). Cards whose face names none of them are skipped before
    // they are prepared. A face-down exiled card (foretold, hideaway) has no abilities (KW-SUSPEND).
    for (Server_AbstractPlayer *abstractPlayer : game->getPlayers()) {
        auto *player = qobject_cast<Server_Player *>(abstractPlayer);
        if (!player || player->getConceded()) {
            continue;
        }
        for (const auto &[zoneName, forgeZone] :
             {std::pair{ZoneNames::GRAVE, QStringLiteral("Graveyard")},
              std::pair{ZoneNames::COMMAND, QStringLiteral("Command")},
              std::pair{ZoneNames::EXILE, QStringLiteral("Exile")}, std::pair{ZoneNames::HAND, QStringLiteral("Hand")},
              std::pair{ZoneNames::DECK, QStringLiteral("Library")},
              std::pair{ZoneNames::STACK, QStringLiteral("Stack")}}) {
            Server_CardZone *zone = player->getZones().value(zoneName);
            if (!zone) {
                continue;
            }
            for (Server_Card *card : zone->getCards()) {
                if (card->isOfferedTrigger() || !serverrules::exists(card) || card->getFaceDown()) {
                    continue;
                }
                const auto lookup = library->find(card->getName());
                bool names = false;
                bool conspiracy = false;
                for (int f = 0; lookup && f < lookup.script->faces.size(); ++f) {
                    for (const rules::ScriptAbility &trigger : lookup.script->faces[f].triggers) {
                        names = names || rules::triggerZoneNames(trigger).contains(forgeZone);
                        // Forge: a Conspiracy's trigger naming no zone watches from the command zone (Summoner's Bond).
                        const bool bare = zoneName == ZoneNames::COMMAND &&
                                          rules::triggerZoneNames(trigger).isEmpty() &&
                                          lookup.script->faces[f].types.contains(QStringLiteral("Conspiracy"));
                        conspiracy =
                            conspiracy || (zoneName == ZoneNames::COMMAND &&
                                           lookup.script->faces[f].types.contains(QStringLiteral("Conspiracy")));
                        names = names || bare;
                    }
                }
                if (names) {
                    Watcher watcher{card, -1, card->getName(), card->getProviderId(), card->getActiveFace(), player};
                    watcher.zone = QLatin1String(zoneName);
                    watcher.conspiracyInCommand = conspiracy;
                    if (zoneName == ZoneNames::GRAVE) {
                        // Yixlid Jailer: a card in a graveyard with no abilities triggers nothing from there.
                        const AbilityLoss loss = abilityLossOf(game, *library, card);
                        watcher.printedLost = (loss.kind == AbilityLossKind::Lost);
                        watcher.lossUnknown = (loss.kind == AbilityLossKind::Unknown);
                    }
                    watchers.append(watcher);
                }
                // KEPT-IN-EXILE (t8-507): a trigger an Animate granted to the card while it is kept in a zone
                // (exile) watches from there too, like a printed one, and is named after the granting card.
                for (const EndOfTurnBuff &buff : game->getEotBuffs()) {
                    if (buff.keptOnZoneChanges < 0 || buff.targetCardId != card->getId() ||
                        buff.targetPlayerId != player->getPlayerId()) {
                        continue;
                    }
                    const QList<LiveGrantedLine> grantedLines =
                        liveGrantedLines(game, buff, card, GrantedLineKind::Triggers);
                    if (grantedLines.isEmpty() || !grantedLines.first().certain) {
                        continue;
                    }
                    const LiveGrantedLine &granted = grantedLines.first();
                    const Prepared &granter = prepare(buff.sourceName, QString());
                    if (!granter.face) {
                        continue;
                    }
                    Watcher watcher{card, -1, card->getName(), card->getProviderId(), card->getActiveFace(), player};
                    watcher.zone = QLatin1String(zoneName);
                    watcher.granted = true;
                    watcher.grantSvars = granted.lines;
                    watcher.grantName = buff.sourceName;
                    watcher.grantProviderId = buff.grantProviderId;
                    watcher.effectPrep.face = granter.face;
                    for (const QString &name : granted.lines) {
                        const rules::ScriptAbility line = rules::effectTriggerLine(granter.face->svars.value(name));
                        rules::TriggerSpec spec = rules::TriggerSpec::parse(line);
                        // Only the trigger that names this zone watches from it.
                        if (!rules::triggerZoneNames(line).contains(forgeZone)) {
                            spec.unsupported.append(QStringLiteral("zone")); // never matches here
                        }
                        if (!rules::checkTriggerLine(*granter.face, line).isEmpty()) {
                            spec.unsupported.append(QStringLiteral("chain")); // never matches
                        }
                        watcher.effectPrep.specs.append(spec);
                    }
                    watchers.append(watcher);
                }
            }
        }
    }
    const int tableWatchers = watchers.size();
    // Panharmonicon statics on face-up permanents: a trigger of a permanent they cover, caused by a matching card
    // entering, is offered one more time per static.
    struct Doubler
    {
        Server_Card *card;
        Server_Player *controller;
        rules::PanharmoniconStatic spec;
        bool lossUnknown = false;
        /// PANHARMONICON-EFFECT: the doubler is an Effect's static; @ref spec reads `IsRemembered` from this list.
        bool fromEffect = false;
        QList<const Server_Card *> remembered = {};
        QList<const Server_Card *> rememberedLeft = {}; ///< remembered cards that just left: leaver watchers look back
    };
    QList<Doubler> doublers;
    // DisableTriggers statics (the inverse): a trigger they cover is not offered at all. Same source rules as a
    // doubler.
    QList<Doubler> disablers;
    // R6a: Panharmonicon statics granted by another permanent (`AddStaticAbility$`, e.g. Windcrag Siege's chosen mode).
    const StaticGrants panharmoniconGrants(game, *library, false, false, false, true);
    for (int w = 0; w < tableWatchers; ++w) {
        const Watcher &watcher = watchers[w];
        if (watcher.granted || watcher.zone != QLatin1String(ZoneNames::TABLE) || watcher.printedLost) {
            continue; // a granted trigger's host is already a watcher of its own; statics only work on the battlefield
        }
        const Prepared &prep = prepare(watcher.name, watcher.activeFace, watcher.withoutSvars);
        if (!watcher.card) {
            continue;
        }
        // R6a: @p svarFace holds the line's SVars: the watcher's own face, or the grantor's for a granted line.
        auto readStatic = [&](const rules::CardFace &svarFace, const rules::ScriptAbility &ability) {
            const rules::PanharmoniconStatic st = rules::PanharmoniconStatic::parse(ability);
            if (!st.isSupported()) {
                return;
            }
            // A StaticCondition gate (`Condition$`, `IsPresent$`, `CheckSVar$`) on the line: the static applies
            // only while it provably holds. An Unknown gate (a count the board cannot read, an untracked named
            // condition such as EnduringStory below its provable board) leaves it manual: a wrong extra trigger is
            // worse than none (principle 4).
            if (st.condition.conditional) {
                rules::TriggerSpec gate;
                gate.gate = st.condition;
                if (serverrules::phaseGateHolds(game, *library, gate, svarFace, watcher.controller,
                                                watcher.card.data()) != rules::Match::Yes) {
                    return;
                }
            }
            (st.disable ? disablers : doublers)
                .append({watcher.card.data(), watcher.controller, st, watcher.lossUnknown});
        };
        for (const rules::ScriptAbility &ability : prep.face ? prep.face->statics : QList<rules::ScriptAbility>()) {
            readStatic(*prep.face, ability);
        }
        if (!panharmoniconGrants.empty()) {
            for (const GrantedStatic &granted : panharmoniconGrants.of(watcher.card.data())) {
                if (!granted.uncertain && granted.face) {
                    readStatic(*granted.face, granted.ability);
                }
            }
        }
    }
    // PANHARMONICON-EFFECT: an Effect's Panharmonicon static ("for as long as it remains tapped, triggered abilities of
    // the chosen creature trigger an additional time"). Its host card is the Effect's source.
    for (const serverrules::EffectStaticSource &effect : serverrules::effectStaticSources(game, *library)) {
        if (!effect.card || !effect.controller || !effect.remembers) {
            continue;
        }
        const rules::PanharmoniconStatic st = rules::PanharmoniconStatic::parse(effect.ability);
        if (!st.isSupported() || st.disable || !st.watcherRemembered || st.condition.conditional) {
            continue;
        }
        Doubler doubler{const_cast<Server_Card *>(effect.card),
                        effect.controller,
                        st,
                        false,
                        true,
                        effect.remembered,
                        effect.rememberedLeft};
        doublers.append(doubler);
    }
    // S4-2: a card that left while its question was open did enter, and it is judged as it was when it did. The same
    // card back on the battlefield is another object.
    const auto leftWhileHeld = [](const TriggerEvent &event) {
        const auto *card = qobject_cast<const Server_Card *>(event.subject.data());
        const Server_CardZone *zone = card ? card->getZone() : nullptr;
        return event.kind == rules::TriggerSpec::Event::Entered && event.enterHeld &&
               (!zone || zone->getName() != QLatin1String(ZoneNames::TABLE) ||
                card->getZoneChanges() != event.subjectZoneChanges);
    };
    // EXCHANGE-TEXT-BOX: the permanents that left a battlefield in this command, by serial and count (a token may
    // be deleted by now): a swap's source or partner among them left in the same event as the card that read it.
    QList<std::pair<quintptr, int>> leaversTogether;
    for (const TriggerEvent &event : events) {
        for (const ZoneBatchCard &entry : event.batch) {
            if (entry.leftBattlefield && entry.cardKey) {
                leaversTogether.append({entry.cardKey, entry.zoneChanges});
            }
        }
        if (event.kind == rules::TriggerSpec::Event::ZoneChanged && event.originZone == ZoneNames::TABLE &&
            event.subject) {
            leaversTogether.append({objectSerial(event.subject.data()), event.subjectZoneChanges});
        }
    }
    for (int e = 0; e < events.size(); ++e) {
        const TriggerEvent &event = events[e];
        const rules::TriggerEventRule *rule = rules::TriggerModeRegistry::instance().ruleFor(event.kind);
        if (leftWhileHeld(event)) {
            auto *player = qobject_cast<Server_Player *>(game->getPlayers().value(event.controllerId));
            if (player && !player->getConceded() && !event.faceDown) {
                watchers.append({nullptr, e, event.name, event.providerId, event.activeFace, player});
            }
            continue;
        }
        if (rule && rule->subjectIsBatch && rule->watchesLeavers) {
            // Every face-up card of the batch that left a battlefield sees the others leave with it.
            for (int b = 0; b < event.batch.size(); ++b) {
                const ZoneBatchCard &entry = event.batch[b];
                auto *player = qobject_cast<Server_Player *>(game->getPlayers().value(entry.controllerId));
                if (entry.leftBattlefield && player && !player->getConceded()) {
                    Watcher leaver{nullptr, e, entry.name, entry.providerId, entry.activeFace, player, b};
                    leaver.printedLost = entry.abilitiesLost;
                    leaver.lossUnknown = entry.abilitiesLossUnknown;
                    // EXCHANGE-TEXT-BOX: a leaver that read another card's text box is watched as that card.
                    if (const rules::CardFace *swapped = serverrules::departedSwappedTextBoxFaceOf(
                            game, entry.cardKey, entry.zoneChanges, leaversTogether)) {
                        leaver.name = swapped->name;
                        leaver.providerId.clear();
                        leaver.activeFace.clear();
                    }
                    if (!leaver.printedLost) {
                        watchers.append(leaver);
                    }
                }
            }
            continue;
        }
        // Exploited has no leaver watchers of its own: a sacrificed exploiter watches through its Sacrificed event.
        if (!rule || !rule->watchesLeavers || event.faceDown || event.kind == rules::TriggerSpec::Event::Exploited) {
            continue;
        }
        if (event.kind == rules::TriggerSpec::Event::ZoneChanged && event.originZone != ZoneNames::TABLE) {
            continue; // only a card that left a battlefield can watch as a leaver
        }
        if (event.kind == rules::TriggerSpec::Event::PayCumulativeUpkeep) {
            // Noted before a declined upkeep sacrifices the source: a paid one is still on the battlefield and the
            // ordinary table watcher sees the event, so only a sacrificed one needs the leaver entry.
            const auto *subject = qobject_cast<const Server_Card *>(event.subject.data());
            const Server_CardZone *where = subject ? subject->getZone() : nullptr;
            if (where && where->getName() == ZoneNames::TABLE) {
                continue;
            }
        }
        if (event.kind == rules::TriggerSpec::Event::Unattached) {
            // An attachment still on a battlefield is an ordinary board watcher; only one that left is a leaver.
            const auto *attachment = qobject_cast<const Server_Card *>(event.subject.data());
            const Server_CardZone *where = attachment ? attachment->getZone() : nullptr;
            if (where && where->getName() == QLatin1String(ZoneNames::TABLE)) {
                continue;
            }
        }
        auto *player = qobject_cast<Server_Player *>(game->getPlayers().value(event.controllerId));
        if (player && !player->getConceded()) {
            Watcher leaver{nullptr, e, event.name, event.providerId, event.activeFace, player};
            leaver.printedLost = event.abilitiesLost;
            leaver.lossUnknown = event.abilitiesLossUnknown;
            // AU1-LKI: a copy that left is judged as the copy it was, as the battlefield copy is.
            if (const auto *left = qobject_cast<const Server_Card *>(event.subject.data())) {
                const QString copied = left->departedCopyOf(event.subjectZoneChanges);
                if (!copied.isEmpty()) {
                    leaver.name = copied;
                    leaver.providerId.clear();
                    leaver.activeFace.clear();
                }
                if (const rules::CardFace *swapped = serverrules::departedSwappedTextBoxFaceOf(
                        game, left->getSerial(), event.subjectZoneChanges, leaversTogether)) {
                    leaver.name = swapped->name;
                    leaver.providerId.clear();
                    leaver.activeFace.clear();
                }
            }
            if (!leaver.printedLost) {
                watchers.append(leaver);
            }
            // A trigger an Animate granted to the card that left ("when this dies"): the buff ended as the card moved,
            // so the game kept it for this command (Server_Game::departedTriggerBuffs). Only Self-judged leaver events.
            if (event.kind != rules::TriggerSpec::Event::Dies && event.kind != rules::TriggerSpec::Event::ZoneChanged) {
                continue;
            }
            // CONT-ADDTRIGGER: a trigger a static gave the card on the battlefield ("when this dies"), read before the
            // move (Assemble the Rank and Vile). Judged like the board's granted watcher.
            for (const DepartedGrant &grant : event.departedGrants) {
                const auto *grantor = qobject_cast<const Server_Card *>(grant.grantor.data());
                if (!grantor || !grant.face) {
                    continue;
                }
                Watcher watcher{nullptr, e, event.name, event.providerId, event.activeFace, player};
                watcher.granted = true;
                watcher.grantHostPlayers = grant.hostPlayers;
                watcher.grantHostPlayersKnown = grant.hostPlayersKnown;
                watcher.grantSvars = grant.svars;
                watcher.grantName = grantor->getName();
                watcher.grantProviderId = grantor->getProviderId();
                watcher.effectPrep.face = grant.face;
                for (const QString &name : grant.svars) {
                    const rules::ScriptAbility trigger = grantedTriggerLineOf(*grant.face, name);
                    rules::TriggerSpec spec = rules::TriggerSpec::parse(trigger);
                    if (!rules::checkTriggerLine(*grant.face, trigger).isEmpty()) {
                        spec.unsupported.append(QStringLiteral("chain")); // never matches
                    }
                    watcher.effectPrep.specs.append(spec);
                }
                watchers.append(watcher);
            }
            for (const auto &departed : game->getDepartedTriggerBuffs()) {
                const EndOfTurnBuff &buff = departed.second;
                if (departed.first != event.subjectKey || buff.targetPlayerId != event.controllerId) {
                    continue;
                }
                const Prepared &granter = prepare(buff.sourceName, QString());
                if (!granter.face) {
                    continue;
                }
                const QStringList triggerSvars = grantedLinesOf(buff, GrantedLineKind::Triggers);
                Watcher watcher{nullptr, e, event.name, event.providerId, event.activeFace, player};
                watcher.granted = true;
                watcher.grantSvars = triggerSvars;
                watcher.grantName = buff.sourceName;
                watcher.grantProviderId = buff.grantProviderId;
                watcher.effectPrep.face = granter.face;
                for (const QString &name : triggerSvars) {
                    const rules::ScriptAbility line = rules::effectTriggerLine(granter.face->svars.value(name));
                    rules::TriggerSpec spec = rules::TriggerSpec::parse(line);
                    if (!rules::checkTriggerLine(*granter.face, line).isEmpty()) {
                        spec.unsupported.append(QStringLiteral("chain")); // never matches
                    }
                    watcher.effectPrep.specs.append(spec);
                }
                watchers.append(watcher);
            }
        }
    }

    // State triggers (CR 603.8): one latch per watcher object and trigger line.
    auto stateKey = [&](int w, int i) {
        const Watcher &watcher = watchers[w];
        const Server_Card *card = watcher.card.data();
        return QStringLiteral("%1/%2/%3/%4/%5")
            .arg(objectSerial(card))
            .arg(card ? card->getZoneChanges() : 0)
            .arg(watcher.effectId)
            .arg(i)
            .arg(watcher.granted ? watcher.grantName + QLatin1Char('/') + watcher.grantSvars.value(i) : QString());
    };
    auto statePending = [&](const Watcher &watcher, int i) {
        const int index = watcher.effectId >= 0 ? rules::effectTriggerOfferIndex(watcher.effectId, i)
                          : watcher.granted     ? rules::kGrantedTriggerOffer
                                                : i;
        const Server_Card *source = watcher.effectId >= 0 ? nullptr : watcher.card.data();
        for (Server_AbstractPlayer *player : game->getPlayers()) {
            const Server_CardZone *stack = player->getZones().value(ZoneNames::STACK);
            for (int c = 0; stack && c < stack->getCards().size(); ++c) {
                const Server_Card *card = stack->getCards()[c];
                if (card->getOfferedTrigger() == index && card->getOfferedTriggerSource() == source &&
                    (!watcher.granted || card->getOfferedTriggerSvar() == watcher.grantSvars.value(i))) {
                    return true;
                }
            }
        }
        return false;
    };
    // True when the state trigger should be offered now.
    auto stateTriggers = [&](int w, int i, rules::Match gate) {
        QHash<QString, int> &latches = game->getStateTriggerLatches();
        const QString key = stateKey(w, i);
        if (gate != rules::Match::Yes) {
            latches.remove(key); // an unknown state is not offered: it would be asked again after every command
            return false;
        }
        if (statePending(watchers[w], i)) {
            latches.insert(key, game->getResolvesRecorded());
            return false;
        }
        const auto latch = latches.find(key);
        if (latch == latches.end()) {
            return true;
        }
        // Gone from the stack: after a resolve it triggers again; moved away by hand, it was declined.
        if (latch.value() >= 0 && game->getResolvesRecorded() > latch.value()) {
            return true;
        }
        latch.value() = -1;
        return false;
    };

    QList<Candidate> candidates;
    QHash<QString, QList<int>>
        dealtOnceCandidate; // DamageDealtOnce: candidates (and doubled copies) of a watcher, trigger, batch and source
    QHash<QString, QList<int>>
        onceCandidate; // DamageDoneOnce: candidates (and doubled copies) of a watcher, trigger, batch and target
    QHash<QString, QList<int>>
        allCandidate;          // DamageAll: candidates (and doubled copies) of a watcher, trigger and damage batch
    QSet<QString> offeredOnce; // DamageDoneOnce: one offer per watcher, trigger, damage batch and damaged thing
    QHash<QString, QList<int>>
        onceSeen; // the candidates of each offeredOnce key, so a later event of the same trigger can join their record
    QSet<QPair<quintptr, int>> reportedUnknownLoss;
    auto unknownLossKey = [&](int w, const Watcher &watcher) -> QPair<quintptr, int> {
        if (watcher.card) {
            return {objectSerial(watcher.card.data()), -1};
        }
        if (watcher.leaverEvent >= 0) {
            const TriggerEvent &ev = events[watcher.leaverEvent];
            const quintptr key = watcher.leaverCard >= 0 ? ev.batch.value(watcher.leaverCard).cardKey : ev.subjectKey;
            if (key != 0) {
                return {key, -1};
            }
        }
        return {0, w};
    };
    auto reportUnknownLoss = [&](QPair<quintptr, int> key, const QString &cardName, const QString &source,
                                 const QString &mode, int playerId) {
        if (stateCheck || reportedUnknownLoss.contains(key)) {
            return;
        }
        reportedUnknownLoss.insert(key);
        gaplog::noteResolveGap(game, QStringLiteral("trigger:lose-abilities-unknown"), cardName, source, {}, {},
                               QStringLiteral("trigger"), mode);
        ges.enqueueGameEvent(
            gaplog::resolveRefusedNotice(
                -1, cardName, {},
                QStringLiteral("%1 may have lost its abilities; resolve its trigger by hand").arg(cardName)),
            playerId);
    };
    auto watcherFactsOf = [&](const Watcher &watcher) {
        if (watcher.card) {
            return serverrules::factsOf(*library, watcher.card.data(), true);
        }
        if (watcher.leaverCard >= 0) {
            return events[watcher.leaverEvent].batch.value(watcher.leaverCard).facts;
        }
        return events[watcher.leaverEvent].facts;
    };
    // The remembered card a watcher is: a live permanent, or (a leaver) the card that just left, by identity.
    auto watcherIsRemembered = [&](const Doubler &st, const Watcher &watcher) {
        if (!st.fromEffect) {
            return false;
        }
        if (watcher.card) {
            return st.remembered.contains(watcher.card.data());
        }
        if (watcher.leaverEvent < 0) {
            return false;
        }
        const TriggerEvent &ev = events[watcher.leaverEvent];
        const quintptr key = watcher.leaverCard >= 0 ? ev.batch.value(watcher.leaverCard).cardKey : ev.subjectKey;
        return key != 0 && std::any_of(st.rememberedLeft.cbegin(), st.rememberedLeft.cend(),
                                       [key](const Server_Card *left) { return left->getSerial() == key; });
    };
    auto watcherMatchesStatic = [&](const Doubler &st, const Watcher &watcher, const rules::CardFacts &watcherFacts) {
        rules::CardFacts watched = watcherFacts;
        watched.youControl = watcher.controller == st.controller;
        watched.isSource = watcher.card && watcher.card.data() == st.card;
        watched.sourceChosenKnown = true; // `ChosenType` is the static's own choice
        watched.sourceChosenType = st.card->getChosenType();
        watched.sourceChosenColor = st.card->getChosenColor();
        if (st.spec.watcherRemembered && !watcherIsRemembered(st, watcher)) {
            return false; // `IsRemembered` is only the cards the hosting Effect remembers
        }
        return st.spec.validCard.matches(watched) == rules::Match::Yes;
    };
    // Judges one of the static's extra card filters (ValidCause$, ValidSource$, ValidTarget$, ValidTurned$) against a
    // card of the event, with the static's controller and chosen state.
    auto selectorMatchesStatic = [](const Doubler &st, const rules::ValidSelector &selector, rules::CardFacts facts,
                                    int controller, const QObject *card, bool attacking = false) {
        if (selector.source.isEmpty()) {
            return true; // no filter: every cause matches (Forge's matchesValidParam with no param)
        }
        facts.youControl = controller == st.controller->getPlayerId();
        facts.isSource = st.card && card == st.card;
        facts.sourceChosenKnown = true;
        facts.sourceChosenType = st.card->getChosenType();
        facts.sourceChosenColor = st.card->getChosenColor();
        if (attacking) {
            facts.attacking = true;
        }
        return selector.matches(facts) == rules::Match::Yes;
    };
    auto causeMatchesStatic = [&](const Doubler &st, rules::CardFacts cause, int causeController,
                                  const QObject *causeCard, bool attacking = false) {
        return selectorMatchesStatic(st, st.spec.validCause, cause, causeController, causeCard, attacking);
    };
    auto playerMatchesStatic = [](rules::ValidSelector::PlayerWord word, bool isController) {
        switch (word) {
            case rules::ValidSelector::PlayerWord::You:
                return isController;
            case rules::ValidSelector::PlayerWord::Opponent:
                return !isController;
            case rules::ValidSelector::PlayerWord::Player:
            case rules::ValidSelector::PlayerWord::None:
                return true;
        }
        return true;
    };
    // A player named by ValidTarget$ (`Player`, `You`, `Opponent`): not a card selector.
    auto targetPlayerMatches = [&](const Doubler &st, const rules::ValidSelector &selector, int playerId) {
        if (selector.source.isEmpty()) {
            return true;
        }
        const auto word = rules::ValidSelector::parsePlayerWord(selector.source);
        if (word == rules::ValidSelector::PlayerWord::None) {
            return false;
        }
        return playerMatchesStatic(word, playerId == st.controller->getPlayerId());
    };
    auto zoneMatchesStatic = [](const QStringList &filter, const QString &zone) {
        return filter.isEmpty() || filter.contains(zone);
    };
    // X binding (t8-191): a SpellCast ValidCard$ stat test against the watcher's SVar (`Card.cmcEQX` with
    // `SVar:X:Count$CardCounters.DOOM`) reads that SVar now, with the watcher's own card as the source. No card
    // (an Effect-hosted trigger) or no single X leaves the value unknown, so the test answers Unknown and the
    // trigger is never offered on a guess.
    auto bindSpellX = [&](rules::SpellFacts &spell, const rules::TriggerSpec &spec, const rules::CardFace &face,
                          const Server_Card *source, const Server_Player *controller,
                          const EffectStatic *lki = nullptr) {
        spell.card.xValue.reset();
        // SHARES-VALID-REF: a `SharesColorWith Valid <selector>` test reads the cards that selector matches on the
        // board now, as the watcher's controller sees them (Invoke Prejudice). Refilled per watcher.
        spell.card.selectorRefs.clear();
        // `sharesNameWith Remembered.ExiledWithSource` reads as the `Exiled` slot: the cards the watcher exiled and
        // still holds in exile (Circle of Confinement). That is its recorded exile set plus the cards it remembers
        // that are in exile now. Without a watcher card, or with neither memory kept, the slot stays Unknown.
        spell.card.exiledRef = rules::CardFacts::CardSetRef();
        if (source && game) {
            const auto exiledWith = serverrules::exiledWithHost(game, *library, source, &face);
            QSet<const Server_Card *> held = exiledWith.value_or(QSet<const Server_Card *>());
            const bool remembersKnown = source->isRememberedKnown();
            if (remembersKnown) {
                for (const Server_Card *remembered : source->getRememberedCards()) {
                    if (remembered && remembered->getZone() &&
                        remembered->getZone()->getName() == QLatin1String(ZoneNames::EXILE)) {
                        held.insert(remembered);
                    }
                }
            }
            rules::CardFacts::NameRef &names = spell.card.exiledRef.names;
            names.known = exiledWith && (remembersKnown || !held.isEmpty());
            names.manaValues.known = true;
            for (const Server_Card *exiled : held) {
                const rules::CardFacts cf =
                    serverrules::factsOf(*library, const_cast<Server_Card *>(exiled), false, false, false);
                rules::CardFacts::NameRef one;
                serverrules::fillNameRefFromFacts(cf, one);
                names.known = names.known && one.known;
                for (const QString &name : one.names) {
                    if (!names.names.contains(name)) {
                        names.names.append(name);
                    }
                }
                if (one.manaValues.known && names.manaValues.known) {
                    for (const int value : one.manaValues.values) {
                        if (!names.manaValues.values.contains(value)) {
                            names.manaValues.values.append(value);
                        }
                    }
                } else {
                    names.manaValues.known = false;
                }
            }
        }
        if (controller) {
            for (const rules::ValidSelector &each : spec.spellFilter.selectors()) {
                serverrules::fillSelectorRefFacts(spell.card, each, game, *library, controller->getPlayerId(), source);
            }
        }
        QString xVar;
        bool conflict = false;
        const auto take = [&](bool uses, const QString &var) {
            if (!uses || conflict) {
                return;
            }
            if (xVar.isEmpty()) {
                xVar = var;
            } else if (xVar != var) {
                conflict = true;
                xVar.clear();
            }
        };
        take(spec.spellFilter.usesX(), spec.spellFilter.xVar());
        take(spec.hasSpellAbilityFilter && spec.spellAbilityFilter.usesX(), spec.spellAbilityFilter.xVar());
        if ((!source && !(lki && lki->lkiZoneChanges >= 0)) || xVar.isEmpty() || conflict) {
            return;
        }
        const QList<Server_Player *> countPlayers = serverrules::livePlayers(game);
        rules::BoardView board = serverrules::buildBoard(countPlayers, *library, controller, source,
                                                         serverrules::anyTypeChangingStatic(countPlayers, *library));
        if (lki) {
            // CR 608.2h: the source left the battlefield (or is gone): its last values there stand in.
            board.sourceCounters = lki->lkiCounters;
            board.sourcePower = lki->lkiPower;
            board.sourceToughness = lki->lkiToughness;
        } else {
            const rules::CardFacts own = serverrules::factsOf(*library, source, true, true);
            if (own.countersKnown) {
                board.sourceCounters = own.counters;
            }
            if (own.powerKnown) {
                board.sourcePower = own.power;
                board.sourceToughness = own.toughness;
            }
        }
        // `Count$CardManaCost` in a SpellCast/ValidSA filter names the triggering spell's mana value (Ancient
        // Cellarspawn, Tokka & Rahzar), while CardPower/CardCounters above stay the watcher's.
        if (spell.card.cmcKnown) {
            board.sourceCard = spell.card;
        }
        // t8-742: the number the watcher kept as it entered; none chosen leaves the value unknown.
        if (source) {
            board.chosenNumber = source->getChosenNumber();
        }
        if (xVar == QLatin1String("ChosenNumber") && !face.svars.contains(xVar)) {
            spell.card.xValue = board.chosenNumber;
            return;
        }
        spell.card.xValue = rules::CountExpr::parseAmount(xVar, face.svars).evaluate(board);
    };
    for (int e = 0; e < events.size(); ++e) {
        const TriggerEvent &event = events[e];
        // What the event kind needs is in its rules::TriggerEventRule (R/triggers/<mode>.cpp), not here.
        const rules::TriggerEventRule *rule = rules::TriggerModeRegistry::instance().ruleFor(event.kind);
        if (!rule) {
            continue;
        }
        rules::TriggerContext context;
        // AttackersDeclared: the event entry behind each of context.declared (same order).
        QList<const TriggerEvent::DeclaredAttacker *> declaredEntries;
        context.phase = event.phase;
        context.phaseCount = phaseCounts[e].first;
        context.mainPhaseCount = phaseCounts[e].second;
        context.firstCombat = event.firstCombat;
        // Attacks / AttackersDeclared: the phase events carry the flag, an attack event does not; the turn's combat
        // count says whether this declaration is the first combat's.
        if (!context.firstCombat &&
            (event.kind == rules::TriggerSpec::Event::Attacks ||
             event.kind == rules::TriggerSpec::Event::AttackersDeclared ||
             event.kind == rules::TriggerSpec::Event::AttackersDeclaredOneTarget) &&
            game->getTurnHistory()) {
            context.firstCombat = game->getTurnHistory()->combatsBegun <= 1;
        }
        context.dayTimeKnown = event.kind == rules::TriggerSpec::Event::DayTimeChanges;
        context.dayTime = context.dayTimeKnown ? event.eventAmount : 0;
        context.scryBottomKnown = event.kind == rules::TriggerSpec::Event::Scry && event.scryBottom >= 0;
        context.scryBottom = event.scryBottom;
        context.randomChoice = event.kind == rules::TriggerSpec::Event::FacesDilemma && event.eventAmount > 0;
        context.produced = event.produced;
        context.counterType = event.counterType;
        context.activationKinds = event.activationKinds;
        context.counterTotal = event.kind == rules::TriggerSpec::Event::CounterAdded ||
                                       event.kind == rules::TriggerSpec::Event::CounterRemoved
                                   ? event.eventAmount
                                   : 0;
        auto *subject = qobject_cast<Server_Card *>(event.subject.data());
        int subjectController = event.controllerId;
        rules::CardFacts subjectFacts = event.facts;
        if (rule->subjectIsSpell) {
            // A spell on the stack is not a permanent: its facts were captured when it was cast.
            context.spell = event.spell;
        }
        const bool departedEntry = leftWhileHeld(event);
        if (departedEntry) {
            subject = nullptr; // judged by the facts captured as it entered
        } else if (rule->subjectIsLive && !event.playerSubject) {
            // Still on its mover's battlefield, and not itself an offer.
            Server_CardZone *table = subject ? subject->getZone() : nullptr;
            Server_Player *owner = table ? qobject_cast<Server_Player *>(table->getPlayer()) : nullptr;
            // A counter taken off a face-up exiled card (suspend's time counters) is judged where the card sits.
            const bool exileCounter = table && table->getName() == QLatin1String(ZoneNames::EXILE) && subject &&
                                      !subject->getFaceDown() &&
                                      (event.kind == rules::TriggerSpec::Event::CounterRemoved ||
                                       event.kind == rules::TriggerSpec::Event::CounterRemovedOnce);
            if (!owner || (table->getName() != QLatin1String(ZoneNames::TABLE) && !exileCounter) ||
                subject->isOfferedTrigger()) {
                continue;
            }
            subjectController = owner->getPlayerId();
            if (!event.factsFrozen) {
                subjectFacts = serverrules::factsOf(*library, subject, true);
            }
            if (rule->subjectIsAttacker) {
                subjectFacts.attacking = true; // declared and confirmed: combat state is not visible to factsOf
            }
            if (rule->subjectIsBlocker) {
                subjectFacts.blockingKnown = true;
                subjectFacts.blocking = true;
            }
        }
        if (rule->subjectIsDamage) {
            // The source's facts were captured when it dealt the damage.
            context.damageToPlayer = event.damageToPlayer;
            context.damageCombat = event.combatDamage;
            context.damageExcess = event.excessDamage;
            context.damageAmount = event.eventAmount;
        }
        // M1-4: the permanents whose permission the spell was cast through (noted before it moved).
        QList<const Server_Card *> castSources;
        if ((rule->subjectIsSpell || event.kind == rules::TriggerSpec::Event::LandPlayed) && subject) {
            castSources = game->getPlayBook().castSourcesOf(subject);
        }
        const int count = rule->watchesLeavers || departedEntry ? watchers.size() : tableWatchers;
        for (int w = 0; w < count; ++w) {
            const Watcher &watcher = watchers[w];
            // A cycled card sees its own cycling only, never the other events of the command. So does a card that left
            // before its held entry was offered: its own entry only.
            if (watcher.leaverEvent >= 0 && watcher.leaverEvent != e &&
                (departedEntry || events[watcher.leaverEvent].kind == rules::TriggerSpec::Event::Cycled ||
                 events[watcher.leaverEvent].kind == rules::TriggerSpec::Event::Entered)) {
                continue;
            }
            // Each leaver family (ChangesZoneAll, ZoneChanged, Dies) watches only events of its own kind, so a card
            // leaving the battlefield to a graveyard is never counted twice across Dies, ZoneChanged and batches.
            if (watcher.leaverEvent >= 0) {
                const auto leaverKind = events[watcher.leaverEvent].kind;
                if ((leaverKind == rules::TriggerSpec::Event::ChangesZoneAll) != rule->subjectIsBatch) {
                    continue;
                }
                if ((leaverKind == rules::TriggerSpec::Event::ZoneChanged) !=
                    (event.kind == rules::TriggerSpec::Event::ZoneChanged)) {
                    continue;
                }
                // A sacrificed permanent's own watcher judges the sacrifices only, and its dies triggers stay with its
                // dies event.
                if ((leaverKind == rules::TriggerSpec::Event::Sacrificed) !=
                    (event.kind == rules::TriggerSpec::Event::Sacrificed ||
                     event.kind == rules::TriggerSpec::Event::Exploited)) {
                    continue;
                }
            }
            const Prepared &prep = watcher.effectId >= 0 || watcher.granted
                                       ? watcher.effectPrep
                                       : prepare(watcher.name, watcher.activeFace, watcher.withoutSvars);
            if (!prep.face) {
                continue;
            }
            // `Card.AttachedBy`, `.EquippedBy`, `.EnchantedBy`: the card judged has this watcher attached to it. The
            // attachers were recorded with the facts, so a card that already left still answers.
            const auto attachedToWatcher = [&watcher](const rules::CardFacts &judged) {
                return watcher.card && judged.attachedBy.contains(objectSerial(watcher.card.data()));
            };
            if (event.kind == rules::TriggerSpec::Event::CounterAddedOnce ||
                event.kind == rules::TriggerSpec::Event::CounterAdded ||
                event.kind == rules::TriggerSpec::Event::CounterRemovedOnce ||
                event.kind == rules::TriggerSpec::Event::CounterRemoved) {
                // ValidSource$ / ValidPlayer$: who put the counters on or took them off. The counter actor when
                // the turn history named one, else the player the counter change was made by.
                const int actor = event.counterPutter >= 0 ? event.counterPutter : event.sourceControllerId;
                context.sourceKnown = actor >= 0;
                context.sourceIsController = actor == watcher.controller->getPlayerId();
                // ValidPlayer$: for a player counter the player it went on, otherwise the permanent's controller.
                if (event.playerSubject) {
                    context.subjectIsController = event.controllerId == watcher.controller->getPlayerId();
                    context.subjectIsTurnPlayer = event.turnPlayerId >= 0 && event.controllerId == event.turnPlayerId;
                } else {
                    context.subjectIsController = subjectController == watcher.controller->getPlayerId();
                    context.subjectIsTurnPlayer = event.turnPlayerId >= 0 && subjectController == event.turnPlayerId;
                }
            }
            if (event.kind == rules::TriggerSpec::Event::Taps || event.kind == rules::TriggerSpec::Event::Untaps ||
                event.kind == rules::TriggerSpec::Event::TapsForMana) {
                // ValidPlayer$ / Activator$: who tapped (or untapped) it. A TapsForMana event names the tapper as
                // its controller; a Taps / Untaps event carries it as the source controller.
                const int tapper = event.kind == rules::TriggerSpec::Event::TapsForMana ? event.controllerId
                                                                                        : event.sourceControllerId;
                const int turnPlayer = event.turnPlayerId >= 0 ? event.turnPlayerId : game->getActivePlayer();
                context.sourceKnown = tapper >= 0;
                context.sourceIsController = tapper == watcher.controller->getPlayerId();
                // `Player.Active` / `Player.!Active`: the tapper has, or does not have, the turn.
                context.sourceTurnKnown = tapper >= 0 && turnPlayer >= 0;
                context.sourceIsTurnPlayer = tapper == turnPlayer;
                // Attacker$: this tap was the declaration of an attacker (marked by the combat code).
                context.tappedAsAttacker = event.tappedAsAttacker;
                context.tappedForTeamwork = event.tappedForTeamwork;
            }
            if (rule->subjectIsSpell) {
                context.casterIsController = event.controllerId == watcher.controller->getPlayerId();
                if (event.kind == rules::TriggerSpec::Event::Countered) {
                    // ValidCause$: the spell or ability that countered it, and whose controller that was.
                    context.sourceKnown = event.sourceControllerId >= 0;
                    context.sourceIsController = event.sourceControllerId == watcher.controller->getPlayerId();
                }
                context.turnPlayerKnown = event.turnPlayerId >= 0;
                context.casterIsTurnPlayer = event.turnPlayerId >= 0 && event.controllerId == event.turnPlayerId;
                context.casterIsEnchantedPlayer = watcher.card && event.controllerId >= 0 &&
                                                  watcher.card->getEnchantedPlayerId() == event.controllerId;
                context.casterIsChosen =
                    watcher.card && event.controllerId >= 0 && watcher.card->getChosenPlayerId() == event.controllerId;
                context.casterIsRemembered = false;
                if (watcher.effectId >= 0) {
                    for (const EffectStatic &entry : game->getEffectStatics()) {
                        if (entry.id != watcher.effectId) {
                            continue;
                        }
                        context.casterIsRemembered = entry.rememberedPlayers.contains(event.controllerId);
                        break;
                    }
                } else if (watcher.card && event.controllerId >= 0) {
                    const QList<int> remembered = watcher.card->getRememberedPlayers();
                    context.casterIsRemembered = remembered.contains(event.controllerId);
                }
                context.spell.card.youControl = context.casterIsController;
                // IsSingleTarget$: the event says whether the spell or ability has one target and can have no other.
                context.spellOnlyTarget = event.spellOnlyTarget;
                // `Card.ChosenType` / `.ChosenColor`: the chosen state is the trigger source's, read from the
                // permanent that watches the cast (Reflections of Littjara). No source card: unanswerable.
                // An Effect answers with the name or colour it keeps.
                context.spell.card.sourceChosenKnown =
                    watcher.card || !watcher.effectChosenName.isEmpty() || !watcher.effectChosenColor.isEmpty();
                context.spell.card.sourceChosenType = watcher.card ? watcher.card->getChosenType() : QString();
                context.spell.card.sourceChosenColor =
                    watcher.card ? watcher.card->getChosenColor() : watcher.effectChosenColor;
                context.spell.card.sourceChosenName =
                    watcher.card ? watcher.card->getChosenName() : watcher.effectChosenName;
                context.spell.card.sourceChosenNames = watcher.card ? watcher.card->getChosenNames() : QStringList();
                // t8-765: `cmcChosenEvenOdd` reads the parity the watcher stored as it entered; none leaves it unknown.
                // The context is reused across watchers, so reset it for each one.
                context.spell.card.chosenEvenOdd.reset();
                if (watcher.card && !watcher.card->getChosenParity().isEmpty()) {
                    context.spell.card.chosenEvenOdd = watcher.card->getChosenParity() == QLatin1String("Even");
                }
                // M1-4: `MayPlaySource` asks whether this watcher's own permission let the spell be cast.
                // CS7: two permissions covering the cast leave the answer Unknown for each of them (CR 601.2: the
                // player picks); `castSources` lists them, so a watcher not in it is a plain No.
                setThroughSource(context.spell, subject, castSources, watcher.card.data());
                // Q1b: `CastSaSource`: the cast card is the watcher itself (an Otter spell that is Alania), or costs
                // what the watcher costs (`$CardManaCost`). Only a watcher card can be compared; else it is Unknown.
                context.spell.card.castSaSourceKnown = subject != nullptr && watcher.card != nullptr;
                context.spell.card.castSaSource =
                    context.spell.card.castSaSourceKnown && subject == watcher.card.data();
                context.spell.card.castSaSourceManaCostKnown =
                    context.spell.card.manaCostKnown && prep.face != nullptr && !prep.face->manaCost.isEmpty();
                context.spell.card.castSaSourceManaCost =
                    context.spell.card.castSaSourceManaCostKnown && context.spell.card.manaCost == prep.face->manaCost;
                // CS8: `ManaFromCard.StrictlySelf` asks about the watcher's own permanent.
                context.spell.hostKnown = watcher.card && watcher.effectId < 0;
                context.spell.hostId = watcher.card ? watcher.card->getId() : -1;
                context.spell.hostZoneChanges = watcher.card ? watcher.card->getZoneChanges() : 0;
                // F3-10: "whenever you cast one of those cards": only an effect's own watcher knows the set.
                context.spell.card.rememberedKnown = context.spell.card.imprintedKnown = false;
                context.spell.card.isRemembered = context.spell.card.isImprinted = false;
                if (watcher.effectId >= 0) {
                    serverrules::markTriggerRemembered(context.spell.card, game, watcher.effectId, subject,
                                                       event.originZone);
                }
                context.controllerIsTurnPlayer = watcher.controller->getPlayerId() == event.turnPlayerId;
                context.castHistory = event.castHistory;
                context.spellPaidEvent = event.spellPaidEvent;
                if (event.spellTargetEvent) {
                    const int watcherId = watcher.controller->getPlayerId();
                    auto toFacts = [&](const SpellTargetRecord &record) {
                        rules::SpellTargetFacts out;
                        out.isPlayer = record.isPlayer;
                        out.playerIsYou = record.isPlayer && record.playerId == watcherId;
                        out.card = record.facts;
                        out.card.youControl = record.controllerId == watcherId;
                        out.card.isSource = watcher.card && record.card && watcher.card.data() == record.card.data();
                        return out;
                    };
                    context.spellTargetEvent = true;
                    context.spellTarget = toFacts(event.target);
                    context.priorTargets.clear();
                    for (const SpellTargetRecord &prior : event.priorTargets) {
                        context.priorTargets.append(toFacts(prior));
                    }
                    // `Spell.IsTargeting <sel>` on a ValidSA/ValidCard filter reads the spell's arrows.
                    context.spell.card.stackTargetsKnown = true;
                    context.spell.card.stackCasterId = event.controllerId;
                    context.spell.card.targetCardFacts.clear();
                    context.spell.card.targetPlayerIds.clear();
                    const auto addStackTarget = [&](const SpellTargetRecord &record) {
                        if (record.isPlayer) {
                            context.spell.card.targetPlayerIds.append(record.playerId);
                            return;
                        }
                        auto facts = std::make_shared<rules::CardFacts>(record.facts);
                        facts->youControl = record.controllerId == watcherId;
                        facts->isSource = watcher.card && record.card && watcher.card.data() == record.card.data();
                        context.spell.card.targetCardFacts.append(facts);
                    };
                    addStackTarget(event.target);
                    for (const SpellTargetRecord &prior : event.priorTargets) {
                        addStackTarget(prior);
                    }
                }
                for (rules::SpellFacts &past : context.castHistory) {
                    past.card.youControl = context.casterIsController;
                    // `ActivatorThisTurnCast$` counts with the same filter, so the earlier casts are judged by the
                    // same choice (Medomai's Prophecy: the first spell with the chosen name).
                    past.card.sourceChosenKnown = context.spell.card.sourceChosenKnown;
                    past.card.sourceChosenType = context.spell.card.sourceChosenType;
                    past.card.sourceChosenColor = context.spell.card.sourceChosenColor;
                    past.card.sourceChosenName = context.spell.card.sourceChosenName;
                    past.card.sourceChosenNames = context.spell.card.sourceChosenNames;
                }
            } else if (rule->subjectIsBatch) {
                // Cards moved together: each is judged as this watcher's controller sees it.
                const int watcherId = watcher.controller->getPlayerId();
                context.originZone = event.originZone;
                context.destinationZone = event.destinationZone;
                context.controllerIsTurnPlayer = watcherId == event.turnPlayerId;
                if (event.kind == rules::TriggerSpec::Event::DiscardedAll) {
                    // ValidCause$: the spell or ability that made the discard, and whose controller that was.
                    context.sourceKnown = event.sourceControllerId >= 0;
                    context.sourceIsController = event.sourceControllerId == watcherId;
                }
                context.batch.clear();
                for (int b = 0; b < event.batch.size(); ++b) {
                    const ZoneBatchCard &entry = event.batch[b];
                    rules::CardFacts facts = entry.facts;
                    facts.youControl = entry.controllerId == watcherId;
                    facts.ownerKnown = entry.ownerId >= 0;
                    facts.youOwn = entry.ownerId == watcherId;
                    facts.sourceAttachedTo = attachedToWatcher(facts);
                    facts.isSource = watcher.card ? (entry.card && entry.card.data() == watcher.card.data())
                                                  : (watcher.leaverEvent == e && watcher.leaverCard == b);
                    context.batch.append(facts);
                }
            } else if (rule->subjectIsPlayer) {
                // A player drew or gained life: no card is named, only whose it happened to.
                context.subjectIsController = event.controllerId == watcher.controller->getPlayerId();
                context.subjectIsEnchantedPlayer = watcher.card && event.controllerId >= 0 &&
                                                   watcher.card->getEnchantedPlayerId() == event.controllerId;
                // `Player.isMonarch`: the player it happened to holds the monarch designation.
                context.subjectIsMonarch =
                    event.controllerId >= 0 &&
                    game->getDesignationHolder(Command_SetDesignation::MONARCH) == event.controllerId;
                // BecomeMonarch `BeginTurn$ You`: the watcher's controller held the monarchy as the turn began.
                context.watcherWasMonarchAtTurnStart =
                    game->getTurnHistory() &&
                    game->getTurnHistory()->monarchAtTurnStart == watcher.controller->getPlayerId();
                // `Player.IsRemembered` / `Player.controlsCard.IsRemembered`: the player an effect remembered, read
                // only for an effect's own watcher (F3-10), the same set a Phase trigger judges.
                context.subjectIsRemembered = false;
                context.subjectControlsRemembered = false;
                if (watcher.effectId >= 0 && event.controllerId >= 0) {
                    for (const EffectStatic &entry : game->getEffectStatics()) {
                        if (entry.id != watcher.effectId) {
                            continue;
                        }
                        context.subjectIsRemembered =
                            entry.remembersPlayer && entry.rememberedPlayers.contains(event.controllerId);
                        for (const RememberedObject &held : entry.remembered) {
                            const Server_Card *card = serverrules::sameObject(game, held);
                            const Server_CardZone *zone = card ? card->getZone() : nullptr;
                            if (zone && zone->getName() == QLatin1String(ZoneNames::TABLE) && zone->getPlayer() &&
                                zone->getPlayer()->getPlayerId() == event.controllerId) {
                                context.subjectControlsRemembered = true;
                                break;
                            }
                        }
                        break;
                    }
                }
                // `controls<Type>...` qualifier: the event player's permanents as facts, listed only when a spec of
                // this watcher asks for them (the scan is a board walk).
                context.subjectControlled.clear();
                bool wantsControlled = false;
                for (const rules::TriggerSpec &candidate : prep.specs) {
                    if (!candidate.playerControls.source.isEmpty()) {
                        wantsControlled = true;
                        break;
                    }
                }
                if (wantsControlled && event.controllerId >= 0) {
                    if (Server_Player *subjectPlayer =
                            qobject_cast<Server_Player *>(game->getPlayers().value(event.controllerId))) {
                        if (Server_CardZone *table = subjectPlayer->getZones().value(ZoneNames::TABLE)) {
                            for (Server_Card *card : table->getCards()) {
                                if (serverrules::exists(card)) {
                                    context.subjectControlled.append(serverrules::factsOf(*library, card, true));
                                }
                            }
                        }
                    }
                }
                // `Player.Active` / `+Active` / `+!Active`: the player it happened to is (not) the turn player.
                context.subjectIsTurnPlayer = event.turnPlayerId >= 0 && event.controllerId == event.turnPlayerId;
                // LandPlayed carries which land play of the turn this is (NotFirstLand$).
                context.drawNumber = (event.kind == rules::TriggerSpec::Event::Drawn ||
                                      event.kind == rules::TriggerSpec::Event::LandPlayed)
                                         ? event.eventAmount
                                         : -1;
                context.firstCardInDrawStep =
                    event.kind == rules::TriggerSpec::Event::Drawn ? event.firstCardInDrawStep : -1;
                context.priorLifeGained =
                    event.kind == rules::TriggerSpec::Event::LifeGained ? event.priorThisTurn : -1;
                const bool rollEvent = event.kind == rules::TriggerSpec::Event::RolledDie ||
                                       event.kind == rules::TriggerSpec::Event::FlippedCoin;
                context.rolledResult = rollEvent ? event.eventAmount : -1;
                context.rolledSides = event.kind == rules::TriggerSpec::Event::RolledDie ? event.rollSides : 0;
                // Number$: the ordinal of this die among the player's rolls this turn (the server counts them).
                context.rollNumber = event.kind == rules::TriggerSpec::Event::RolledDie ? event.rollNumber : -1;
                // LifeAmount$: how much life the LifeLost event took.
                context.lifeLostAmount = event.kind == rules::TriggerSpec::Event::LifeLost ? event.eventAmount : 0;
                if (event.kind == rules::TriggerSpec::Event::LifeLost) {
                    // ValidCause$: the spell or ability that made them lose life, and whose controller that was.
                    context.sourceKnown = event.sourceControllerId >= 0;
                    context.sourceIsController = event.sourceControllerId == watcher.controller->getPlayerId();
                }
                context.clashWon = event.kind == rules::TriggerSpec::Event::Clashed && event.eventAmount == 1;
                context.expendBefore = event.expendBefore;
                context.expendAfter = event.kind == rules::TriggerSpec::Event::ManaExpend ? event.eventAmount : 0;
                context.controllerIsTurnPlayer = watcher.controller->getPlayerId() == event.turnPlayerId;
            } else if (rule->subjectless) {
                // No card moved: there is no subject to judge, only whose turn it is.
                context.controllerIsTurnPlayer = watcher.controller->getPlayerId() == event.turnPlayerId;
                // FirstUpkeepThisGame$: the first upkeep the game ever offered is turn 1's first upkeep (an
                // extra turn never comes before turn 1, and an extra upkeep is the second of its turn).
                context.firstUpkeepThisGame = event.kind == rules::TriggerSpec::Event::Phase && event.phase == 1 &&
                                              context.phaseCount == 1 && game->getTurnNumber() == 1;
                context.turnPlayerIsMonarch =
                    event.turnPlayerId >= 0 &&
                    game->getDesignationHolder(Command_SetDesignation::MONARCH) == event.turnPlayerId;
                const Server_Card *source = watcher.card.data();
                const Server_Card *host = source ? source->getParentCard() : nullptr;
                context.turnPlayerIsEnchanted =
                    source && event.turnPlayerId >= 0 && source->getEnchantedPlayerId() == event.turnPlayerId;
                context.turnPlayerIsChosen =
                    source && event.turnPlayerId >= 0 && source->getChosenPlayerId() == event.turnPlayerId;
                context.turnPlayerControlsEnchanted = host && host->getZone() && host->getZone()->getPlayer() &&
                                                      host->getZone()->getPlayer()->getPlayerId() == event.turnPlayerId;
                // F3-10: "at the beginning of that player's untap step": the player an effect remembered. A card's
                // own bookkeeping remembers players too (Hold the Perimeter), and `Player.CardOwner` reads whose
                // card this is (a delayed trigger's carried card, or the source itself).
                context.turnPlayerIsRemembered = false;
                context.turnPlayerControlsRemembered = false;
                context.turnPlayerControlsRememberedCreature = false;
                context.turnPlayerIsCardOwner = false;
                if (event.turnPlayerId >= 0) {
                    if (const Server_Card *sourceCard = watcher.card.data()) {
                        context.turnPlayerIsRemembered =
                            sourceCard->getRememberedPlayers().contains(event.turnPlayerId);
                        const Server_CardZone *sourceZone = sourceCard->getZone();
                        context.turnPlayerIsCardOwner = sourceZone && sourceZone->getPlayer() &&
                                                        sourceZone->getPlayer()->getPlayerId() == event.turnPlayerId;
                    }
                    if (watcher.effectId >= 0) {
                        for (const EffectStatic &entry : game->getEffectStatics()) {
                            if (entry.id != watcher.effectId) {
                                continue;
                            }
                            context.turnPlayerIsRemembered =
                                context.turnPlayerIsRemembered ||
                                (entry.remembersPlayer && entry.rememberedPlayers.contains(event.turnPlayerId));
                            // `Player.controlsCard.IsRemembered`: the turn player controls a card the effect
                            // remembered (only the battlefield counts as controlling it).
                            for (const RememberedObject &held : entry.remembered) {
                                // An effect's targeted card is not always a recorded object: the zone-change check of
                                // rememberedObjectPresent covers both (control changes are not zone changes).
                                const Server_Card *card = serverrules::rememberedObjectPresent(game, held)
                                                              ? serverrules::rememberedCard(game, held)
                                                              : nullptr;
                                const Server_CardZone *zone = card ? card->getZone() : nullptr;
                                if (!zone || !zone->getPlayer() ||
                                    zone->getPlayer()->getPlayerId() != event.turnPlayerId) {
                                    continue;
                                }
                                context.turnPlayerIsCardOwner = true;
                                if (zone->getName() == QLatin1String(ZoneNames::TABLE)) {
                                    context.turnPlayerControlsRemembered = true;
                                    context.turnPlayerControlsRememberedCreature =
                                        context.turnPlayerControlsRememberedCreature ||
                                        serverrules::factsOf(*library, const_cast<Server_Card *>(card), true)
                                            .types.contains(QStringLiteral("Creature"));
                                }
                            }
                            break;
                        }
                    }
                }
            } else {
                // An effect is not a permanent: nothing is its "Self". A delayed trigger is the exception: its `Self`
                // is the card that registered it ("when this Aura leaves the battlefield").
                bool delayedHostMoved = false;
                if (watcher.effectId >= 0 && subject) {
                    for (const EffectStatic &entry : game->getEffectStatics()) {
                        if (entry.id == watcher.effectId) {
                            // #4643: compared by the stored serial; sourceCard may be a deleted token by now and is
                            // never dereferenced here (address equality only for an entry with no serial).
                            delayedHostMoved = entry.delayed && subject &&
                                               (entry.sourceSerial != 0 ? entry.sourceSerial == subject->getSerial()
                                                                        : serverrules::isEffectSource(entry, subject));
                            break;
                        }
                    }
                }
                const bool isSource = watcher.effectId >= 0 ? delayedHostMoved
                                      : watcher.card        ? (subject && watcher.card.data() == subject)
                                                            : watcher.leaverEvent == e;
                context.destinationZone = event.destinationZone;
                context.destroyed = event.destroyed;
                context.causerKnown = event.causerId >= 0;
                context.causerIsYou = event.causerId == watcher.controller->getPlayerId();
                // TapsForMana `Produced$ Chosen`: the colour the trigger's own source chose.
                context.sourceChosenKnown = watcher.card != nullptr;
                context.sourceChosenColor = watcher.card ? watcher.card->getChosenColor() : QString();
                context.facts = subjectFacts;
                // `Creature.NamedCard`: the name the trigger's own source chose (Adriana's Valor, Hidden agenda).
                // An Effect answers with the name it keeps (The Clone Saga).
                context.facts.sourceChosenKnown = watcher.card || !watcher.effectChosenName.isEmpty();
                context.facts.sourceChosenName =
                    watcher.card ? watcher.card->getChosenName() : watcher.effectChosenName;
                context.facts.sourceChosenNames = watcher.card ? watcher.card->getChosenNames() : QStringList();
                context.facts.youControl = subjectController == watcher.controller->getPlayerId();
                context.upkeepPaid = event.kind == rules::TriggerSpec::Event::PayCumulativeUpkeep && event.upkeepPaid;
                serverrules::rebaseNestedYou(context.facts, watcher.controller->getPlayerId());
                context.facts.isSource = isSource;
                const bool readsHauntedBy =
                    std::any_of(prep.specs.cbegin(), prep.specs.cend(), [](const rules::TriggerSpec &judged) {
                        return judged.validCard.readsHauntedBy() || judged.damageDone.source.card.readsHauntedBy();
                    });
                if (readsHauntedBy) {
                    // KW-HAUNT: the card is haunted by this watcher when a haunt link remembers the watcher and
                    // names the card as its host.
                    context.facts.hauntedBySourceKnown = watcher.card != nullptr;
                    context.facts.hauntedBySource = false;
                    for (const EffectStatic &entry : game->getEffectStatics()) {
                        if (!entry.hauntLink || !watcher.card || !serverrules::isEffectSource(entry, subject)) {
                            continue;
                        }
                        for (const RememberedObject &held : entry.remembered) {
                            if ((held.serial != 0 ? held.serial == watcher.card->getSerial()
                                                  : held.card == watcher.card.data()) &&
                                serverrules::rememberedObjectPresent(game, held)) {
                                context.facts.hauntedBySource = true;
                            }
                        }
                    }
                }
                // ChangesController: ValidOriginalController$ judges the controller the card had before the change.
                context.originalControllerKnown =
                    event.kind == rules::TriggerSpec::Event::ChangesController && event.originalControllerId >= 0;
                context.originalControllerIsYou =
                    context.originalControllerKnown && event.originalControllerId == watcher.controller->getPlayerId();
                if (watcher.effectId >=
                    0) { // DELAYED-TRIGGER: "when that creature dies": the cards the trigger carries
                    serverrules::markTriggerRemembered(
                        context.facts, game, watcher.effectId, subject,
                        event.kind == rules::TriggerSpec::Event::Dies ? QString(ZoneNames::TABLE) : event.originZone,
                        event.destinationZone,
                        (event.kind == rules::TriggerSpec::Event::Dies ||
                         event.kind == rules::TriggerSpec::Event::ZoneChanged)
                            ? event.subjectZoneChanges
                            : -1);
                }
                context.facts.sourceAttachedTo = attachedToWatcher(subjectFacts);
                if (event.kind == rules::TriggerSpec::Event::Attached ||
                    event.kind == rules::TriggerSpec::Event::Unattached) {
                    // ValidTarget$ (Attached) / ValidObject$ (Unattached) judge the host as this watcher sees it:
                    // Self is the host when the watcher is the permanent something attached to (or left).
                    context.attachedTarget = event.attachedToFacts;
                    context.attachedTarget.youControl =
                        event.attachedToControllerId == watcher.controller->getPlayerId();
                    context.attachedTarget.isSource = watcher.card && watcher.card.data() == event.attachedTo.data();
                    context.controllerIsTurnPlayer = watcher.controller->getPlayerId() == event.turnPlayerId;
                }
                if (event.ownerId >= 0) {
                    context.facts.ownerKnown = true;
                    context.facts.youOwn = event.ownerId == watcher.controller->getPlayerId();
                } else if (rule->subjectOwnedByController) {
                    context.facts.ownerKnown = true; // it was in its controller's hand
                    context.facts.youOwn = context.facts.youControl;
                }
                if (event.kind == rules::TriggerSpec::Event::TokenCreated ||
                    event.kind == rules::TriggerSpec::Event::TokenCreatedOnce) {
                    context.subjectIsController = subjectController == watcher.controller->getPlayerId();
                    context.firstTokenBatch = event.firstTokenBatch;
                }
                if (event.kind == rules::TriggerSpec::Event::AbilityActivated) {
                    context.originZone = event.originZone; // the zone the ability was activated from
                    // ValidSAonCard$ YouCtrl/OppCtrl: the activator controlled the card the ability is on. Read from
                    // where the card sits now; one that has left since (sacrificed as a cost) answers no.
                    const Server_Player *sourceController =
                        subject && subject->getZone() ? qobject_cast<Server_Player *>(subject->getZone()->getPlayer())
                                                      : nullptr;
                    context.activatorIsSourceController =
                        sourceController && sourceController->getPlayerId() == subjectController;
                    // `ValidSA$ ...ManaFromTreasure`: the paid ability token carries the mana provenance.
                    const auto *ability = qobject_cast<const Server_Card *>(event.abilityToken.data());
                    const Server_Card *paid = ability ? ability : subject;
                    if (paid && paid->getSpentFrom().known) {
                        context.activationPaidKnown = true;
                        context.activationSpentFrom = paid->getSpentFrom();
                    }
                    const Server_Card *host = ability ? ability->getOfferedTriggerSource() : subject;
                    if (host) {
                        context.activationHostKnown = true;
                        context.activationHostId = host->getId();
                        context.activationHostZoneChanges = host->getZoneChanges();
                    }
                    if (event.spellTargetEvent) {
                        // TargetsValid$ / IsSingleTarget$: a target was just chosen for the ability, judged like a
                        // spell's target (a permanent or a player, as this watcher sees it).
                        const int watcherId = watcher.controller->getPlayerId();
                        auto toFacts = [&](const SpellTargetRecord &record) {
                            rules::SpellTargetFacts out;
                            out.isPlayer = record.isPlayer;
                            out.playerIsYou = record.isPlayer && record.playerId == watcherId;
                            out.card = record.facts;
                            out.card.youControl = record.controllerId == watcherId;
                            out.card.isSource =
                                watcher.card && record.card && watcher.card.data() == record.card.data();
                            return out;
                        };
                        context.spellTargetEvent = true;
                        context.spellTarget = toFacts(event.target);
                        context.spellOnlyTarget = event.spellOnlyTarget;
                        context.priorTargets.clear();
                        for (const SpellTargetRecord &prior : event.priorTargets) {
                            context.priorTargets.append(toFacts(prior));
                        }
                    }
                }
                if (event.kind == rules::TriggerSpec::Event::LandPlayed) {
                    context.originZone = event.originZone; // the zone the land was played from
                    // CS7: `ValidSA$ SpellAbility.MayPlaySource`: the permission the land was played through.
                    setThroughSource(context.spell, subject, castSources, watcher.card.data());
                }
                if (event.kind == rules::TriggerSpec::Event::ZoneChanged) {
                    context.originZone = event.originZone;
                    context.destinationZone = event.destinationZone;
                    context.spellResolved = event.spellResolved;
                    context.controllerIsTurnPlayer = watcher.controller->getPlayerId() == event.turnPlayerId;
                }
                if (rule->subjectIsDamage) {
                    const int watcherId = watcher.controller->getPlayerId();
                    context.damageTargetYours = event.damagedPlayerId == watcherId;
                    context.damageTargetIsSourceOwner =
                        event.damageToPlayer && event.ownerId >= 0 && event.damagedPlayerId == event.ownerId;
                    context.damageTargetAttackedYouLastTurn =
                        event.damagedPlayerId >= 0 && game->getTurnHistory() &&
                        game->getTurnHistory()->attackedYouLastTurn(event.damagedPlayerId, watcherId);
                    Server_Player *damagedPlayer =
                        event.damageToPlayer
                            ? qobject_cast<Server_Player *>(game->getPlayers().value(event.damagedPlayerId, nullptr))
                            : nullptr;
                    // `Player.EnchantedBy`: the watcher (an Aura) enchants the damaged player.
                    context.damageTargetEnchantedBy =
                        watcher.card && damagedPlayer && watcher.card->getEnchantedPlayerId() == event.damagedPlayerId;
                    // `Player.IsRemembered`: an Effect's own trigger knows its remembered players; a card trigger
                    // reads the players the card itself remembered.
                    context.damageTargetIsRemembered = false;
                    if (damagedPlayer && watcher.effectId >= 0) {
                        for (const EffectStatic &entry : game->getEffectStatics()) {
                            if (entry.id == watcher.effectId) {
                                context.damageTargetIsRemembered =
                                    entry.remembersPlayer && entry.rememberedPlayers.contains(event.damagedPlayerId);
                                break;
                            }
                        }
                    } else if (damagedPlayer && watcher.card && watcher.card->isRememberedKnown()) {
                        context.damageTargetIsRemembered =
                            watcher.card->getRememberedPlayers().contains(event.damagedPlayerId);
                    }
                    // `Player.OriginalHostRemembered`: the players the card that granted this trigger remembered
                    // (a printed trigger's host is the watcher card itself).
                    context.damageTargetIsOriginalHostRemembered = false;
                    if (damagedPlayer) {
                        if (watcher.granted) {
                            context.damageTargetIsOriginalHostRemembered =
                                watcher.grantHostPlayersKnown &&
                                watcher.grantHostPlayers.contains(event.damagedPlayerId);
                        } else if (watcher.card && watcher.card->isRememberedKnown()) {
                            context.damageTargetIsOriginalHostRemembered =
                                watcher.card->getRememberedPlayers().contains(event.damagedPlayerId);
                        }
                    }
                    // `Player.withMoreLandsThanYou`: only a readable board says yes; an unreadable one never offers.
                    context.damageTargetMoreLandsThanYou = false;
                    if (damagedPlayer) {
                        const std::optional<bool> more =
                            serverrules::controlsMoreLandsThanYou(*library, damagedPlayer, watcher.controller);
                        context.damageTargetMoreLandsThanYou = more && *more;
                    }
                    // `Player.counters_<compare>_<type>`: the player's game counters by name.
                    context.damageTargetCountersKnown = damagedPlayer != nullptr;
                    context.damageTargetCounters.clear();
                    if (damagedPlayer) {
                        for (auto it = damagedPlayer->getCounters().cbegin(); it != damagedPlayer->getCounters().cend();
                             ++it) {
                            const Server_Counter *counter = it.value();
                            if (counter && damagedPlayer->isGameCounter(it.key())) {
                                context.damageTargetCounters.insert(counter->getName(), counter->getCount());
                            }
                        }
                    }
                    context.damageTarget = event.damagedFacts;
                    context.damageTarget.youControl = context.damageTargetYours;
                    context.damageTarget.sourceAttachedTo = attachedToWatcher(event.damagedFacts);
                    context.damageTarget.isSource = watcher.card && watcher.card.data() == event.damagedCard.data();
                    // F3-10: "whenever that creature is dealt damage": an effect's own watcher knows the set.
                    context.damageTarget.rememberedKnown = context.damageTarget.imprintedKnown = false;
                    context.damageTarget.isRemembered = context.damageTarget.isImprinted = false;
                    if (watcher.effectId >= 0) {
                        serverrules::markTriggerRemembered(context.damageTarget, game, watcher.effectId,
                                                           qobject_cast<const Server_Card *>(event.damagedCard.data()),
                                                           QString());
                    }
                    context.controllerIsTurnPlayer = watcherId == game->getActivePlayer();
                }
                if (event.kind != rules::TriggerSpec::Event::CounterAddedOnce &&
                    event.kind != rules::TriggerSpec::Event::CounterAdded) {
                    context.sourceKnown = event.sourceControllerId >= 0;
                    context.sourceIsController = event.sourceControllerId == watcher.controller->getPlayerId();
                    if (event.kind == rules::TriggerSpec::Event::BecomesTarget) {
                        // ValidSource$ Spell: the stack object that targets is a spell, not an ability.
                        // isOfferedTrigger() is true for trigger offers and activated-ability tokens alike.
                        const auto *source = qobject_cast<const Server_Card *>(event.sourceCard.data());
                        context.sourceIsSpell = source && !source->isOfferedTrigger();
                        if (context.sourceIsSpell) {
                            context.sourceCard = serverrules::factsOf(*library, source, true);
                            context.sourceCardKnown = true;
                        } else if (source) {
                            // An ability on the stack: the host card's facts (types, name, control) and the kind.
                            context.sourceIsActivated = source->isOfferedAbility();
                            const auto *host = qobject_cast<const Server_Card *>(source->getOfferedTriggerSource());
                            if (host) {
                                context.sourceCard = serverrules::factsOf(*library, host, true);
                                context.sourceCardKnown = true;
                                context.sourceIsWatcher = watcher.card && watcher.card.data() == host;
                            }
                        }
                        context.targetIsPlayer = event.playerSubject;
                        context.targetPlayerIsYou =
                            event.playerSubject && event.controllerId == watcher.controller->getPlayerId();
                    }
                }
                if (rule->subjectIsAttacker) {
                    const int watcherId = watcher.controller->getPlayerId();
                    // Attacked$ / AttackedTarget$: the facts of an attacked player or permanent the server knows now.
                    auto fillAttacked = [&](rules::TriggerContext &into, int defenderId, int defenderCardId,
                                            bool isPlaneswalker, bool isBattle) {
                        into.attackedKnown = !isBattle;
                        into.attackedIsPlaneswalker = isPlaneswalker;
                        into.attackedIsBattle = isBattle;
                        into.attackedYours = defenderId == watcherId;
                        auto *defender = qobject_cast<Server_Player *>(game->getPlayers().value(defenderId, nullptr));
                        into.attackedIsMonarch = defenderId >= 0 && game->getDesignationHolder(
                                                                        Command_SetDesignation::MONARCH) == defenderId;
                        into.attackedHasMoreLifeThanYou =
                            defender && defender->getLifeTotal() > watcher.controller->getLifeTotal();
                        into.attackedHasMostLife = false;
                        if (defender) {
                            bool most = true;
                            for (Server_AbstractPlayer *abstract : game->getPlayers()) {
                                auto *other = qobject_cast<Server_Player *>(abstract);
                                if (!other || other == defender || other->getConceded()) {
                                    continue;
                                }
                                most = most && other->getLifeTotal() <= defender->getLifeTotal();
                            }
                            into.attackedHasMostLife = most;
                        }
                        into.attackedEnchantedByYou =
                            watcher.card && defenderId >= 0 && watcher.card->getEnchantedPlayerId() == defenderId;
                        into.attackedIsEffectSource =
                            watcher.card && defenderCardId >= 0 && watcher.card->getId() == defenderCardId;
                        const Server_Counter *poison =
                            defender ? defender->getCounters().value(defender->getPoisonCounterId(), nullptr) : nullptr;
                        into.attackedIsPoisoned = poison && poison->getCount() > 0;
                        into.attackedHasInitiative =
                            defenderId >= 0 &&
                            game->getDesignationHolder(Command_SetDesignation::INITIATIVE) == defenderId;
                        // `Opponent.lifeGTX`: the attacked player's life against the number or SVar (read as the
                        // watcher's controller sees the board, now, when the attack is declared).
                        into.attackedLifeHolds.clear();
                        if (defender && prep.face && !isPlaneswalker && !isBattle) {
                            QStringList lifeProps;
                            for (const rules::TriggerSpec &lifeSpec : prep.specs) {
                                for (const QString &prop : lifeSpec.attacks.attacked.lifeProps()) {
                                    if (!lifeProps.contains(prop)) {
                                        lifeProps.append(prop);
                                    }
                                }
                            }
                            if (!lifeProps.isEmpty()) {
                                const QList<Server_Player *> lifePlayers = serverrules::livePlayers(game);
                                const std::shared_ptr<const rules::BoardView> lifeBoardShared =
                                    serverrules::buildBoardShared(
                                        lifePlayers, *library, watcher.controller, watcher.card.data(),
                                        serverrules::anyTypeChangingStatic(lifePlayers, *library));
                                const rules::BoardView &lifeBoard = *lifeBoardShared;
                                for (const QString &prop : lifeProps) {
                                    const std::optional<rules::LifeComparison> life =
                                        rules::LifeComparison::parse(prop);
                                    if (!life) {
                                        continue;
                                    }
                                    const std::optional<int> against =
                                        rules::CountExpr::parseAmount(life->operand, prep.face->svars)
                                            .evaluate(lifeBoard);
                                    if (against && life->holds(defender->getLifeTotal(), *against)) {
                                        into.attackedLifeHolds.append(prop);
                                    }
                                }
                            }
                        }
                    };
                    fillAttacked(context, event.defenderPlayerId, event.defenderCardId, event.defenderIsPlaneswalker,
                                 event.defenderIsBattle);
                    context.attackAlone = event.attackAlone;
                    context.attackerIsController = event.controllerId == watcherId;
                    context.attackerPlayerId = event.controllerId;
                    context.attackerControllerIsEnchantedPlayer =
                        watcher.card && watcher.card->getEnchantedPlayerId() == event.controllerId;
                    // ValidAttackersAmount$: the declaration's attackers (OneTarget: those at this target) as this
                    // watcher sees them.
                    context.declared.clear();
                    context.declaredAttacked.clear();
                    context.attackedPlayerIds.clear();
                    context.attackedPlayersKnown = true;
                    context.attackerControllerId = event.controllerId;
                    declaredEntries.clear();
                    for (const auto &other : event.declared) {
                        if (other.controllerId != event.controllerId ||
                            (event.kind == rules::TriggerSpec::Event::AttackersDeclaredOneTarget &&
                             (other.defenderPlayerId != event.defenderPlayerId ||
                              other.defenderCardId != event.defenderCardId))) {
                            continue;
                        }
                        rules::CardFacts seen = other.facts;
                        seen.youControl = other.controllerId == watcher.controller->getPlayerId();
                        serverrules::rebaseNestedYou(seen, watcher.controller->getPlayerId());
                        seen.isSource = watcher.card && watcher.card.data() == other.card.data();
                        seen.attacking = true;
                        context.declared.append(seen);
                        rules::TriggerContext target;
                        fillAttacked(target, other.defenderPlayerId, other.defenderCardId, other.defenderIsPlaneswalker,
                                     other.defenderIsBattle);
                        context.declaredAttacked.append(rules::attackedFactsOf(target));
                        // PlayerCountDefinedTriggeredAttackedTargetAndYou: the attacked players, once each (a
                        // declaration can put several attackers on one player).
                        // An attacked planeswalker or battle is not its controller being attacked.
                        if (other.defenderPlayerId >= 0 && other.defenderCardId < 0 &&
                            !context.attackedPlayerIds.contains(other.defenderPlayerId)) {
                            context.attackedPlayerIds.append(other.defenderPlayerId);
                        }
                        declaredEntries.append(&other);
                    }
                    if (event.kind == rules::TriggerSpec::Event::Attacks) {
                        // FirstAttack$: the turn history counts every declaration of this attacker, this one included.
                        const auto *attackerCard = qobject_cast<const Server_Card *>(event.subject.data());
                        const QPair<quintptr, int> attackerKey{objectSerial(attackerCard),
                                                               attackerCard ? attackerCard->getZoneChanges() : 0};
                        context.firstAttack =
                            attackerCard && game->getTurnHistory()->attacksDeclaredBySource.value(attackerKey, 0) == 1;
                        // AttackDifferentPlayers$: another declared attacker of this declaration attacks another
                        // player.
                        context.attackDifferentPlayers = false;
                        const CombatAttack *mine =
                            game->getCombat().findAttack(event.controllerId, attackerCard ? attackerCard->getId() : -1);
                        if (mine) {
                            for (const CombatAttack &other : game->getCombat().getAttacks()) {
                                if (&other == mine || other.enteredAttacking) {
                                    continue;
                                }
                                if (other.defenderPlayerId != mine->defenderPlayerId) {
                                    context.attackDifferentPlayers = true;
                                    break;
                                }
                            }
                        }
                        // DefendingPlayerPoisoned$: the attacked player (or the attacked permanent's controller) is.
                        context.defendingPlayerPoisoned = context.attackedIsPoisoned;
                    }
                }
                if (rule->subjectHasBlocker) {
                    context.blocker = event.blockerFacts;
                    context.blocker.youControl = event.blockerControllerId == watcher.controller->getPlayerId();
                    serverrules::rebaseNestedYou(context.blocker, watcher.controller->getPlayerId());
                    context.blocker.sourceAttachedTo = attachedToWatcher(event.blockerFacts);
                    context.blocker.isSource = watcher.card && watcher.card.data() == event.blockerCard.data();
                    if (event.kind == rules::TriggerSpec::Event::Exploited && watcher.leaverEvent >= 0) {
                        // The exploiter sacrificed itself.
                        context.blocker.isSource =
                            events[watcher.leaverEvent].subjectKey == objectSerial(event.blockerCard.data());
                    }
                    // ValidBlockerAmount$: every blocker of the attacker, as this watcher sees it.
                    context.blockers.clear();
                    for (const TriggerEvent::BlockerRecord &blocker : event.blockers) {
                        rules::CardFacts seen = blocker.facts;
                        seen.youControl = blocker.controllerId == watcher.controller->getPlayerId();
                        serverrules::rebaseNestedYou(seen, watcher.controller->getPlayerId());
                        seen.sourceAttachedTo = attachedToWatcher(blocker.facts);
                        seen.isSource = watcher.card && watcher.card.data() == blocker.card.data();
                        context.blockers.append(seen);
                    }
                }
            }
            // Crewed / BecomesCrewed: the Vehicle is the subject; Crewed also names the creature that crewed it,
            // judged by ValidCrew$.
            if (event.kind == rules::TriggerSpec::Event::Crewed) {
                context.crew = event.crewFacts;
                context.crew.youControl = event.crewControllerId == watcher.controller->getPlayerId();
                serverrules::rebaseNestedYou(context.crew, watcher.controller->getPlayerId());
                context.crew.isSource = watcher.card && watcher.card.data() == event.crewCard.data();
                context.crewCount = event.crewCount;
            } else if (event.kind == rules::TriggerSpec::Event::BecomesCrewed) {
                context.crewCount = event.crewCount;
                context.firstTimeCrewed = event.firstTimeCrewed;
            } else if (event.kind == rules::TriggerSpec::Event::Saddled ||
                       event.kind == rules::TriggerSpec::Event::Stationed) {
                // Saddled / Stationed: the Mount or Spacecraft is the subject; the creature that did it is judged
                // by ValidCrew$ as this watcher sees it (Card.Self: the watcher did it).
                context.crew = event.crewFacts;
                context.crew.youControl = event.crewControllerId == watcher.controller->getPlayerId();
                serverrules::rebaseNestedYou(context.crew, watcher.controller->getPlayerId());
                context.crew.isSource = watcher.card && watcher.card.data() == event.crewCard.data();
                context.controllerIsTurnPlayer = watcher.controller->getPlayerId() == event.turnPlayerId;
            } else if (event.kind == rules::TriggerSpec::Event::BecomesSaddled) {
                context.firstTimeSaddled = event.firstTimeSaddled;
            } else if (event.kind == rules::TriggerSpec::Event::Explores ||
                       event.kind == rules::TriggerSpec::Event::Championed) {
                // ValidExplored$ judges the revealed card as this watcher's controller sees it.
                const int watcherId = watcher.controller->getPlayerId();
                context.explored = event.exploredFacts;
                context.exploredKnown = event.exploredKnown;
                context.explored.youControl = subjectController == watcherId;
                serverrules::rebaseNestedYou(context.explored, watcherId);
                context.explored.ownerKnown = true;
                context.explored.youOwn = subjectController == watcherId;
            }
            const std::optional<int> movedXValue = context.facts.xValue;
            for (int i = 0; i < prep.specs.size(); ++i) {
                if (!watcher.granted && watcher.effectId < 0 && watcher.printedLost) {
                    continue; // printed triggers removed in layer 6
                }
                const rules::TriggerSpec &spec = prep.specs[i];
                // Name the card whose trigger line is being judged, so a rules gap (e.g. valid:unknown) says which
                // card's script it could not read.
                const QString scopeCard = watcher.name.isEmpty() && prep.face ? prep.face->name : watcher.name;
                gaplog::GapScope specScope(game, scopeCard, QStringLiteral("T:%1").arg(i));
                // HOST-STAT-X: `ValidCard$ Creature.powerGTX` with `X:Count$CardPower` compares the moved card with
                // the watcher's own power (or toughness). An unreadable host leaves X unbound, so the test is Unknown.
                context.facts.xValue = movedXValue;
                if (spec.validCard.usesX() && prep.face && watcher.card) {
                    const QString hostStat = prep.face->svars.value(spec.validCard.xVar).trimmed();
                    const rules::CardFacts host = serverrules::factsOf(*library, watcher.card.data(), true, true);
                    const bool hostChosen =
                        hostStat == QLatin1String("Count$ChosenNumber") ||
                        (spec.validCard.xVar == QLatin1String("ChosenNumber") && hostStat.isEmpty());
                    if (hostChosen) {
                        // `powerEQChosen`: the number the watcher kept as it entered (none chosen: Unknown).
                        const std::optional<int> kept = watcher.card ? watcher.card->getChosenNumber() : std::nullopt;
                        context.facts.xValue = kept;
                    } else if (host.powerKnown && hostStat == QLatin1String("Count$CardPower")) {
                        context.facts.xValue = host.power;
                    } else if (host.powerKnown && hostStat == QLatin1String("Count$CardToughness")) {
                        context.facts.xValue = host.toughness;
                    } else {
                        context.facts.xValue.reset();
                    }
                    for (rules::CardFacts &declared : context.declared) {
                        declared.xValue = context.facts.xValue; // ValidAttackersAmount counts judge the same X
                    }
                }
                // A printed trigger fires only from the zones it names (TriggerZones$, the battlefield by default; a
                // card that left it was a battlefield watcher); an effect's or a granted trigger has no zone of its
                // own.
                if (!watcher.granted && watcher.effectId < 0 && !spec.watchesFrom(watcher.zone) &&
                    !(watcher.conspiracyInCommand && spec.watchZones.isEmpty())) {
                    continue;
                }
                // X binding (t8-191): the spell filter's SVar test reads the watcher's value before matching.
                if (rule->subjectIsSpell) {
                    // A delayed trigger's X (`Count$CardPower` of the card that made it) reads that card's live value
                    // while it is the same object on the battlefield, else its last-known values (CR 608.2h, 400.7).
                    const Server_Card *xSource = watcher.card.data();
                    const EffectStatic *xLki = nullptr;
                    if (!xSource && watcher.delayedEffect) {
                        for (const EffectStatic &entry : game->getEffectStatics()) {
                            if (entry.id != watcher.effectId) {
                                continue;
                            }
                            xSource = serverrules::liveDelayedSource(game, entry);
                            xLki = xSource ? nullptr : &entry;
                            break;
                        }
                    }
                    bindSpellX(context.spell, spec, *prep.face, xSource, watcher.controller, xLki);
                }
                // ChangesZone `Phase$`: the card moved while the game is in one of those phases. A phase cannot end
                // with this trigger waiting on the stack (CR 500.2), so the intervening-if of "if it's your main
                // phase" (CR 603.4) holds again when it resolves and needs no second check. A Phase event announces
                // the phase itself, including the phases a jump passes through (offerPhaseTriggers), so it is judged
                // by that phase: the game has already moved on to the end of the jump.
                const int judgedPhase =
                    event.kind == rules::TriggerSpec::Event::Phase ? event.phase : game->getActivePhase();
                if (spec.matches(event.kind) && !spec.eventPhases.isEmpty() &&
                    !spec.eventPhases.contains(judgedPhase)) {
                    continue;
                }
                if (spec.validCard.readsDamagedBy()) {
                    // DAMAGED-BY: this turn's damage history of the card being judged. The watcher is `Self` (or
                    // the card that left, for a self-watcher), and an Effect's remembered cards answer
                    // `RememberedLKI`.
                    const Server_Card *damageSource = watcher.card ? watcher.card.data() : nullptr;
                    int damageSourceZoneChanges = -1;
                    if (!damageSource && watcher.leaverEvent >= 0) {
                        const TriggerEvent &left = events[watcher.leaverEvent];
                        damageSource = serverrules::findCardBySerial(game, left.subjectKey);
                        damageSourceZoneChanges = left.subjectZoneChanges;
                    }
                    QList<const Server_Card *> rememberedCards;
                    const QList<const Server_Card *> *rememberedList = nullptr;
                    if (watcher.effectId >= 0) {
                        for (const EffectStatic &entry : game->getEffectStatics()) {
                            if (entry.id != watcher.effectId) {
                                continue;
                            }
                            for (const RememberedObject &held : entry.remembered) {
                                if (Server_Card *heldCard = serverrules::rememberedCard(game, held)) {
                                    rememberedCards.append(heldCard);
                                }
                            }
                            break;
                        }
                        rememberedList = &rememberedCards;
                    }
                    serverrules::fillDamagedByFacts(context.facts, *library, game, subject, event.subjectZoneChanges,
                                                    damageSource, damageSourceZoneChanges, rememberedList);
                }
                if (spec.matches(event.kind) && rule->matches(spec, context) &&
                    watcher.controller->getZones().value(ZoneNames::STACK)) {
                    if (!watcher.granted && watcher.effectId < 0 && watcher.lossUnknown) {
                        reportUnknownLoss(unknownLossKey(w, watcher), watcher.name, QStringLiteral("T:%1").arg(i),
                                          spec.mode, watcher.controller->getPlayerId());
                        continue;
                    }
                    // A static line that remembers the cards the cost tapped runs on the note made once they are
                    // chosen, and no other line is told of that second note.
                    if (event.kind == rules::TriggerSpec::Event::AbilityActivated && prep.face) {
                        const bool readsTapped = spec.staticRuns && i < prep.face->triggers.size() &&
                                                 rules::triggerReadsTappedCards(*prep.face, prep.face->triggers[i]);
                        // A line that reads them waits for the note made once the cost is paid; an ability that taps
                        // nothing never makes one, and there is nothing to remember then.
                        if ((readsTapped && !event.tappedCostPaid) || (!readsTapped && event.tappedCostPaid)) {
                            continue;
                        }
                    }
                    // ChangesZone NotThisAbility$: the card changed zone because of this trigger's own resolve.
                    if (spec.notThisAbility && putByOwnTrigger(game, event, watcher.card.data())) {
                        continue;
                    }
                    // The intervening-if gate (CheckSVar$, IsPresent$, Condition$) of any mode: when it is false
                    // the trigger is never offered. Unknown still offers it.
                    if ((spec.werewolf == rules::TriggerSpec::WerewolfCondition::NoSpellsLastTurn &&
                         !game->noSpellsCastLastTurn()) ||
                        (spec.werewolf == rules::TriggerSpec::WerewolfCondition::TwoSpellsLastTurn &&
                         !game->aPlayerCastTwoSpellsLastTurn())) {
                        continue; // a werewolf transforms only on its own condition
                    }
                    if (spec.revolt) {
                        // Revolt: a permanent its controller had left the battlefield this turn (CR 603.4).
                        const auto left =
                            game->getTurnHistory()->anyMove(QString(), QStringLiteral("table"),
                                                            rules::ValidSelector::parse(QStringLiteral("Card.YouCtrl")),
                                                            watcher.controller->getPlayerId());
                        if (left && !*left) {
                            continue;
                        }
                    }
                    // The card the event was about (the creature that entered), for `Condition$ Evolve`.
                    const Server_Card *entering = event.kind == rules::TriggerSpec::Event::Entered
                                                      ? qobject_cast<Server_Card *>(event.subject.data())
                                                      : nullptr;
                    std::optional<DepartedEventCard> departed;
                    if (event.kind == rules::TriggerSpec::Event::Dies) {
                        departed = departedCardOf(event);
                    }
                    // The players an Effect remembers, for a gate that counts their counters.
                    const QList<int> *effectPlayers = nullptr;
                    for (const EffectStatic &entry : game->getEffectStatics()) {
                        if (entry.id == watcher.effectId) {
                            effectPlayers = &entry.rememberedPlayers;
                        }
                    }
                    const rules::Match gate =
                        spec.gate.conditional
                            ? serverrules::phaseGateHolds(game, *library, spec, *prep.face, watcher.controller,
                                                          watcher.card.data(), entering, &context,
                                                          departed ? &*departed : nullptr, effectPlayers)
                            : rules::Match::Yes;
                    if (event.kind == rules::TriggerSpec::Event::State ? !stateTriggers(w, i, gate)
                                                                       : gate == rules::Match::No) {
                        continue;
                    }
                    // DisableTriggers: a zone change a static covers causes no trigger of a permanent it covers. Judged
                    // before any doubling or once-per-event bookkeeping, so a disabled trigger leaves no trace and
                    // never gains an extra copy. A ChangesZoneAll batch loses only the cards the static covers.
                    const bool isBatch = event.kind == rules::TriggerSpec::Event::ChangesZoneAll;
                    const bool isMove = isBatch || event.kind == rules::TriggerSpec::Event::Entered ||
                                        event.kind == rules::TriggerSpec::Event::Dies ||
                                        event.kind == rules::TriggerSpec::Event::ZoneChanged;
                    const QString table = ZoneNames::TABLE;
                    const QString origin = event.kind == rules::TriggerSpec::Event::Dies ? table : event.originZone;
                    const QString destination =
                        event.kind == rules::TriggerSpec::Event::Entered ? table : event.destinationZone;
                    QSet<int> disabledBatch;
                    // Dash's return is written as an enters trigger (card_script.cpp), but by the rules it isn't one
                    // (CR 702.109a), so a Torpor Orb doesn't stop it and a Panharmonicon doesn't double it.
                    const bool dashReturn = prep.face && i < prep.face->triggers.size() &&
                                            rules::TriggerOffersLinkSpec(prep.face->triggers.at(i)).execute() ==
                                                rules::keywordSVar(u"DashSchedule");
                    if (!disablers.isEmpty() && !dashReturn && watcher.effectId < 0 &&
                        (watcher.card || watcher.leaverEvent >= 0)) {
                        const rules::CardFacts watcherFacts = watcherFactsOf(watcher);
                        for (const Doubler &disabler : disablers) {
                            const bool covers =
                                (destination == table && origin != table &&
                                 disabler.spec.destinationZones.contains(table)) ||
                                (origin == table && destination == QLatin1String(ZoneNames::GRAVE) &&
                                 disabler.spec.originZones.contains(table) &&
                                 disabler.spec.destinationZones.contains(QLatin1String(ZoneNames::GRAVE)));
                            if (!isMove || !covers || !watcherFacts.typesKnown ||
                                // A ValidTrigger$ disabler names trigger kinds (Ward), handled where Ward is offered.
                                !disabler.spec.validTrigger.isEmpty() ||
                                (!disabler.spec.validZones.isEmpty() &&
                                 !disabler.spec.validZones.contains(watcher.zone)) ||
                                (disabler.spec.watcherOnBattlefield && (!watcher.card || watcher.zone != table)) ||
                                !watcherMatchesStatic(disabler, watcher, watcherFacts)) {
                                continue;
                            }
                            if (isBatch) {
                                for (int b = 0; b < event.batch.size(); ++b) {
                                    const ZoneBatchCard &entry = event.batch[b];
                                    if (causeMatchesStatic(disabler, entry.facts, entry.controllerId,
                                                           entry.card.data())) {
                                        if (disabler.lossUnknown) {
                                            reportUnknownLoss({disabler.card->getSerial(), -1},
                                                              disabler.card->getName(),
                                                              QStringLiteral("S:DisableTriggers"), {},
                                                              disabler.controller->getPlayerId());
                                        } else {
                                            disabledBatch.insert(b);
                                        }
                                    }
                                }
                            } else if (causeMatchesStatic(disabler, subjectFacts, subjectController, subject)) {
                                if (disabler.lossUnknown) {
                                    reportUnknownLoss({disabler.card->getSerial(), -1}, disabler.card->getName(),
                                                      QStringLiteral("S:DisableTriggers"), {},
                                                      disabler.controller->getPlayerId());
                                } else {
                                    disabledBatch.insert(-1); // the single cause
                                }
                            }
                        }
                        if (disabledBatch.contains(-1)) {
                            continue;
                        }
                        if (!disabledBatch.isEmpty()) {
                            // Every card of the batch this trigger matches is disabled: nothing is left to trigger it.
                            bool anyLeft = false;
                            for (int b = 0; b < context.batch.size() && !anyLeft; ++b) {
                                anyLeft = !disabledBatch.contains(b) &&
                                          spec.validCard.matches(context.batch[b]) == rules::Match::Yes;
                            }
                            if (!anyLeft) {
                                continue;
                            }
                        }
                    }
                    int dealtAmount = -1; // the offer's own event amount, when it is not the event's
                    QString dealtKey;
                    if (event.kind == rules::TriggerSpec::Event::DamageDone && spec.damageDone.once) {
                        // DamageDoneOnce: one offer per watcher, trigger, batch and damaged thing, however many
                        // sources hit it at once; DamageAmount is the total it was dealt in the batch.
                        const QString key = QStringLiteral("%1/%2/%3/%4/%5")
                                                .arg(w)
                                                .arg(i)
                                                .arg(event.damageBatch)
                                                .arg(event.damageToPlayer ? event.damagedPlayerId : -1)
                                                .arg(objectSerial(event.damagedCard.data()));
                        const auto seen = onceCandidate.constFind(key);
                        if (seen != onceCandidate.constEnd()) {
                            for (int idx : *seen) {
                                candidates[idx].amount += event.eventAmount;
                                // Defined$ TriggeredSources: the batch's further sources are all named, once each.
                                auto *source = qobject_cast<Server_Card *>(event.subject.data());
                                if (!candidates[idx].extraObjects.eventSources.contains(source)) {
                                    candidates[idx].extraObjects.eventSources.append(source);
                                    candidates[idx].extraObjects.eventSourceZoneChanges.append(
                                        event.damageSourceZoneChanges);
                                }
                            }
                            continue;
                        }
                        dealtKey = key; // recorded into onceCandidate once the candidate is appended below
                        dealtAmount = event.eventAmount;
                    } else if (event.kind == rules::TriggerSpec::Event::DamageDone && spec.damageDone.dealtOnce) {
                        // DamageDealtOnce: one offer per watcher, trigger, damage batch and source, however many
                        // things it hit; DamageAmount is what it dealt in all (only the damage the trigger matches).
                        const QString key = QStringLiteral("dealt/%1/%2/%3/%4")
                                                .arg(w)
                                                .arg(i)
                                                .arg(event.damageBatch)
                                                .arg(objectSerial(event.subject.data()));
                        const auto seen = dealtOnceCandidate.constFind(key);
                        if (seen != dealtOnceCandidate.constEnd()) {
                            for (int idx : *seen) {
                                candidates[idx].amount += event.eventAmount;
                                // Defined$ TriggeredTargets: every thing the source damaged, card or player, once
                                // each (the one source is already named).
                                if (event.damageToPlayer) {
                                    if (!candidates[idx].extraObjects.eventTargetPlayers.contains(
                                            event.damagedPlayerId)) {
                                        candidates[idx].extraObjects.eventTargetPlayers.append(event.damagedPlayerId);
                                    }
                                } else {
                                    auto *target = qobject_cast<Server_Card *>(event.damagedCard.data());
                                    if (!candidates[idx].extraObjects.eventTargets.contains(target)) {
                                        candidates[idx].extraObjects.eventTargets.append(target);
                                        candidates[idx].extraObjects.eventTargetZoneChanges.append(
                                            event.damagedZoneChanges);
                                    }
                                }
                            }
                            continue;
                        }
                        dealtKey = key; // recorded only once the candidate is appended below
                        dealtAmount = event.eventAmount;
                    } else if (event.kind == rules::TriggerSpec::Event::DamageDone && spec.damageDone.all) {
                        // DamageAll: one offer per watcher, trigger and simultaneous damage batch; the amount is every
                        // matching hit's damage and the event record names the first matching thing hit.
                        const QString key = QStringLiteral("all/%1/%2/%3").arg(w).arg(i).arg(event.damageBatch);
                        const auto seen = allCandidate.constFind(key);
                        if (seen != allCandidate.constEnd()) {
                            for (int idx : *seen) {
                                candidates[idx].amount += event.eventAmount;
                                // Defined$ TriggeredTargets: every thing the batch damaged, card or player, once
                                // each; Defined$ TriggeredSources names every source too.
                                auto *source = qobject_cast<Server_Card *>(event.subject.data());
                                if (!candidates[idx].extraObjects.eventSources.contains(source)) {
                                    candidates[idx].extraObjects.eventSources.append(source);
                                    candidates[idx].extraObjects.eventSourceZoneChanges.append(
                                        event.damageSourceZoneChanges);
                                }
                                if (event.damageToPlayer) {
                                    if (!candidates[idx].extraObjects.eventTargetPlayers.contains(
                                            event.damagedPlayerId)) {
                                        candidates[idx].extraObjects.eventTargetPlayers.append(event.damagedPlayerId);
                                    }
                                } else {
                                    auto *target = qobject_cast<Server_Card *>(event.damagedCard.data());
                                    if (!candidates[idx].extraObjects.eventTargets.contains(target)) {
                                        candidates[idx].extraObjects.eventTargets.append(target);
                                        candidates[idx].extraObjects.eventTargetZoneChanges.append(
                                            event.damagedZoneChanges);
                                    }
                                }
                            }
                            continue;
                        }
                        dealtKey = key;
                        dealtAmount = event.eventAmount;
                    }
                    // TriggerObjectsAttackers$Amount: the declaration's attackers this trigger's ValidAttackers$
                    // matches.
                    int opponentsAttacked = -1;
                    if (event.kind == rules::TriggerSpec::Event::AttackersDeclared ||
                        event.kind == rules::TriggerSpec::Event::AttackersDeclaredOneTarget) {
                        dealtAmount = 0;
                        for (int d = 0; d < context.declared.size(); ++d) {
                            dealtAmount += rules::declaredAttackerCounts(spec.attacks, context, d) &&
                                                   spec.validCard.matches(context.declared[d]) == rules::Match::Yes
                                               ? 1
                                               : 0;
                        }
                        // PlayerCountPropertyYou$OpponentsAttackedThisCombat: the distinct players (or planeswalker
                        // controllers) this watcher's controller attacked in this declaration.
                        QSet<int> defenders;
                        for (const auto &declared : event.declared) {
                            if (declared.controllerId == event.controllerId && declared.defenderCardId < 0) {
                                defenders.insert(declared.defenderPlayerId);
                            }
                        }
                        opponentsAttacked = defenders.size();
                    } else if (event.kind == rules::TriggerSpec::Event::Attacks) {
                        // TriggeredPlayersDefenders$Amount (Melee), also read as
                        // PlayerCountPropertyYou$OpponentsAttackedThisCombat: the distinct players attacked this
                        // combat. An attacked planeswalker or battle counts for its controller, once (the turn
                        // history records the defender the same way).
                        QSet<int> defenders;
                        for (const auto &declared : event.declared) {
                            if (declared.controllerId == event.controllerId && declared.defenderCardId < 0) {
                                defenders.insert(declared.defenderPlayerId);
                            }
                        }
                        opponentsAttacked = defenders.size();
                    }
                    // Once/All variants share their base mode's event but ask for one offer per command instead of one
                    // per event (spec.batchScope). The event rule's own once (PerSubject for an attacker blocked by
                    // several creatures) still applies to the base mode.
                    using Once = rules::TriggerEventRule::Once;
                    Once onceMode = rule->once;
                    if (spec.batchScope != rules::TriggerSpec::BatchScope::None && onceMode != Once::PerTokenBatch &&
                        onceMode != Once::PerDefender) {
                        onceMode = Once::PerWatcher;
                    }
                    QString onceKey;
                    if (onceMode != Once::Never || spec.batchScope == rules::TriggerSpec::BatchScope::Player) {
                        onceKey =
                            QStringLiteral("once/%1/%2/%3/%4")
                                .arg(int(event.kind))
                                .arg(w)
                                .arg(i)
                                .arg(onceMode == Once::PerSubject ? objectSerial(event.subject.data()) : quintptr(0));
                        if (onceMode == Once::PerDefender) {
                            // One offer per attacking player and attacked player or planeswalker.
                            onceKey.append(QStringLiteral("/%1/%2/%3")
                                               .arg(event.controllerId)
                                               .arg(event.defenderPlayerId)
                                               .arg(event.defenderCardId));
                        } else if (onceMode == Once::PerTokenBatch) {
                            onceKey.append(QStringLiteral("/%1/%2").arg(event.tokenBatch).arg(event.controllerId));
                        }
                        if (spec.batchScope == rules::TriggerSpec::BatchScope::Player) {
                            // One offer per player the batched events happened to (the player who milled, ...): the
                            // controller of the first card this trigger matches, else the event's own player.
                            int scopePlayer = event.controllerId;
                            if (rule->subjectIsBatch) {
                                for (int b = 0; b < context.batch.size() && b < event.batch.size(); ++b) {
                                    if (spec.validCard.matches(context.batch[b]) == rules::Match::Yes) {
                                        scopePlayer = event.batch[b].controllerId;
                                        break;
                                    }
                                }
                                if (scopePlayer < 0 && !event.batch.isEmpty()) {
                                    scopePlayer = event.batch.first().controllerId;
                                }
                            }
                            onceKey.append(QStringLiteral("/player%1").arg(scopePlayer));
                        }
                        if (offeredOnce.contains(onceKey)) {
                            // A further event of the same trigger (another creature blocking the attacker) joins the
                            // offer's record: the plural Defined$ forms name every one.
                            for (int idx : onceSeen.value(onceKey)) {
                                Candidate &offer = candidates[idx];
                                if (event.kind == rules::TriggerSpec::Event::AttackerBlocked ||
                                    event.kind == rules::TriggerSpec::Event::AttackerBlockedByCreature) {
                                    auto *blocker = qobject_cast<Server_Card *>(event.blockerCard.data());
                                    offer.extraObjects.eventBlockers.append(blocker);
                                    offer.extraObjects.eventBlockerZoneChanges.append(
                                        blocker ? blocker->getZoneChanges() : -1);
                                }
                                // "that many": CounterAddedAll / LifeLostAll / MilledAll read TriggerCount$Amount,
                                // the sum of the merged events' amounts (a batch counts its matching cards).
                                if (event.eventAmount > 0) {
                                    if (offer.amount < 0) {
                                        offer.amount = qMax(0, events[offer.event].eventAmount);
                                    }
                                    offer.amount += event.eventAmount;
                                } else if (rule->subjectIsBatch) {
                                    int matched = 0;
                                    for (const rules::CardFacts &facts : context.batch) {
                                        matched += spec.validCard.matches(facts) == rules::Match::Yes ? 1 : 0;
                                    }
                                    offer.amount += matched;
                                }
                            }
                            continue;
                        }
                        offeredOnce.insert(onceKey);
                    }
                    auto recordOnceIndex = [&](int idx) {
                        if (dealtKey.isEmpty()) {
                            return;
                        }
                        if (event.kind == rules::TriggerSpec::Event::DamageDone && spec.damageDone.once) {
                            onceCandidate[dealtKey].append(idx);
                        } else if (event.kind == rules::TriggerSpec::Event::DamageDone && spec.damageDone.all) {
                            allCandidate[dealtKey].append(idx);
                        } else {
                            dealtOnceCandidate[dealtKey].append(idx);
                        }
                    };
                    QList<int> matchedBatch;
                    if (rule->subjectIsBatch) {
                        // Defined$ TriggeredCards: the batch cards this trigger's own ValidCards$ selector matched.
                        for (int b = 0; b < context.batch.size(); ++b) {
                            if (!disabledBatch.contains(b) &&
                                spec.validCard.matches(context.batch[b]) == rules::Match::Yes) {
                                matchedBatch.append(b);
                            }
                        }
                        dealtAmount = static_cast<int>(matchedBatch.size()); // TriggerCount$Amount
                    }
                    // TriggerController$ names whose the trigger is: the moved card's controller (ChangesZone), the
                    // event's player (a phase's turn player) or the controller a permanent had before it changed
                    // hands. The offer goes on that player's stack and takes their place in APNAP order.
                    // OptionalDecider$ names who answers the may: the offer itself is the may (resolve it, or move
                    // it away), so it is held by that player when the event knows them. The trigger stays controlled
                    // by its source's controller (CR 603.3a): that player is kept for targeting and APNAP order.
                    Server_Player *abilityController = watcher.controller;
                    int abilityControllerId = -1;
                    switch (spec.triggerController) {
                        case rules::TriggerSpec::TriggerPlayer::TriggeredCardController:
                        case rules::TriggerSpec::TriggerPlayer::TriggeredPlayer:
                            abilityControllerId = event.controllerId;
                            break;
                        case rules::TriggerSpec::TriggerPlayer::TriggeredOriginalController:
                            abilityControllerId = event.originalControllerId;
                            break;
                        default:
                            break;
                    }
                    if (auto *holder =
                            qobject_cast<Server_Player *>(game->getPlayers().value(abilityControllerId, nullptr))) {
                        abilityController = holder;
                    }
                    Server_Player *offerHolder = abilityController;
                    int deciderId = -1;
                    switch (spec.optionalDecider) {
                        case rules::TriggerSpec::TriggerPlayer::TriggeredPlayer:
                        case rules::TriggerSpec::TriggerPlayer::TriggeredActivator:
                        case rules::TriggerSpec::TriggerPlayer::TriggeredCardController:
                            deciderId = event.controllerId;
                            break;
                        case rules::TriggerSpec::TriggerPlayer::TriggeredSourceController:
                            // DamageDone's subject is the damage source itself (its controller is controllerId);
                            // a BecomesTarget event keeps the targeting spell's controller apart.
                            deciderId = event.kind == rules::TriggerSpec::Event::DamageDone ? event.controllerId
                                                                                            : event.sourceControllerId;
                            break;
                        default:
                            break;
                    }
                    if (auto *holder = qobject_cast<Server_Player *>(game->getPlayers().value(deciderId, nullptr))) {
                        offerHolder = holder;
                    }
                    candidates.append({e, w, i, rankOf(abilityController->getPlayerId()), -1, dealtAmount, matchedBatch,
                                       opponentsAttacked});
                    candidates.last().offerHolder = offerHolder == watcher.controller ? nullptr : offerHolder;
                    candidates.last().abilityController =
                        abilityController == watcher.controller ? nullptr : abilityController;
                    if (event.kind == rules::TriggerSpec::Event::Vote) {
                        // Defined$ TriggeredOpponentVotedSame / Diff: the watcher's opponents who voted for a choice
                        // its controller also voted for, and those who voted for none it did. Nothing without a vote
                        // of the controller's own.
                        const int me = watcher.controller->getPlayerId();
                        QSet<QString> mine;
                        for (int v = 0; v < event.voteVoters.size(); ++v) {
                            if (event.voteVoters.at(v) == me) {
                                mine.insert(event.voteChoices.at(v));
                            }
                        }
                        if (!mine.isEmpty()) {
                            for (int v = 0; v < event.voteVoters.size(); ++v) {
                                const int voter = event.voteVoters.at(v);
                                if (voter == me) {
                                    continue;
                                }
                                QList<int> &into = mine.contains(event.voteChoices.at(v))
                                                       ? candidates.last().extraObjects.votedSame
                                                       : candidates.last().extraObjects.votedDiff;
                                if (!into.contains(voter)) {
                                    into.append(voter);
                                }
                            }
                        }
                    }
                    const int originalCandidate = int(candidates.size()) - 1;
                    if (event.kind == rules::TriggerSpec::Event::AttackersDeclared ||
                        event.kind == rules::TriggerSpec::Event::AttackersDeclaredOneTarget) {
                        // TriggerObjectsAttackers$Valid reads the attackers themselves, filtered at resolve; with
                        // AttackedTarget$, only those attacking what it accepts (#1995).
                        QList<rules::CardFacts> attackers;
                        QList<rules::CardFacts> matchedAttackers;
                        for (int d = 0; d < context.declared.size(); ++d) {
                            if (!rules::declaredAttackerCounts(spec.attacks, context, d)) {
                                continue;
                            }
                            attackers.append(context.declared[d]);
                            // Defined$ TriggeredAttackers names each attacker this trigger matched (its
                            // ValidAttackers$ and AttackedTarget$), as the same cards the count above counted.
                            if (spec.validCard.matches(context.declared[d]) != rules::Match::Yes) {
                                continue;
                            }
                            matchedAttackers.append(context.declared[d]);
                            const TriggerEvent::DeclaredAttacker *entry = declaredEntries.value(d);
                            auto *card = entry ? qobject_cast<Server_Card *>(entry->card.data()) : nullptr;
                            candidates.last().extraObjects.eventAttackers.append(card);
                            candidates.last().extraObjects.eventAttackerZoneChanges.append(card ? card->getZoneChanges()
                                                                                                : -1);
                        }
                        candidates.last().attackers = attackers;
                        candidates.last().matchedAttackers = matchedAttackers;
                        // Defined$ TriggeredAttackedTarget & You reads the players this declaration attacked as
                        // the players the event was aimed at (PlayerCountDefinedTriggeredAttackedTargetAndYou$
                        // reads the same list while matching).
                        for (const int attackedId : context.attackedPlayerIds) {
                            if (!candidates.last().extraObjects.eventTargetPlayers.contains(attackedId)) {
                                candidates.last().extraObjects.eventTargetPlayers.append(attackedId);
                            }
                        }
                    }
                    if (!onceKey.isEmpty()) {
                        onceSeen[onceKey].append(int(candidates.size()) - 1);
                    }
                    recordOnceIndex(int(candidates.size()) - 1);
                    // Panharmonicon: each static whose ValidMode covers this trigger's mode and whose ValidCard (the
                    // watcher) and ValidCause (what caused it) match adds one more offer. Supported statics cover
                    // permanent abilities (battlefield watchers and permanents that just left it, never
                    // graveyard/exile/cycled).
                    const bool permanentWatcher =
                        watcher.effectId < 0 &&
                        (watcher.card ? watcher.zone == table
                                      : (watcher.leaverEvent >= 0 &&
                                         events[watcher.leaverEvent].kind != rules::TriggerSpec::Event::Cycled));
                    if (!doublers.isEmpty() && !dashReturn && watcher.effectId < 0 &&
                        (permanentWatcher || !watcher.zone.isEmpty())) {
                        const rules::CardFacts watcherFacts = watcherFactsOf(watcher);
                        if (watcherFacts.typesKnown) {
                            const bool isDeclared = event.kind == rules::TriggerSpec::Event::AttackersDeclared ||
                                                    event.kind == rules::TriggerSpec::Event::AttackersDeclaredOneTarget;
                            // Facts of the event's subject when the event carries only its pointer (BecomesTarget,
                            // TurnFaceUp). Read on demand: a board read is not free.
                            auto subjectOnDemand = [&]() {
                                return subject ? serverrules::factsOf(*library, subject, true) : rules::CardFacts{};
                            };
                            for (const Doubler &doubler : doublers) {
                                using Cause = rules::PanharmoniconStatic::Cause;
                                const rules::PanharmoniconStatic &st = doubler.spec;
                                if (!st.modes.isEmpty() && !st.modes.contains(spec.mode)) {
                                    continue; // ValidMode$ does not cover this trigger
                                }
                                // ValidZone$: the watcher must sit in a zone the static covers. Without one only a
                                // battlefield watcher (or one that just left it) is doubled.
                                if (st.validZones.isEmpty() ? !permanentWatcher
                                                            : !st.validZones.contains(watcher.zone)) {
                                    continue;
                                }
                                if (st.cause == Cause::Moved &&
                                    !(zoneMatchesStatic(st.originZones, origin) &&
                                      zoneMatchesStatic(st.destinationZones, destination))) {
                                    continue; // Origin$/Destination$ do not cover this move
                                }
                                bool causeOk = true;
                                switch (st.cause) {
                                    case Cause::None:
                                    case Cause::Room: // a dungeon's room ability: designation_handler doubles it
                                        break;
                                    case Cause::Moved:
                                    case Cause::Subject:
                                    case Cause::Target:
                                        if (rule->subjectIsBatch) {
                                            causeOk = st.validCause.source.isEmpty();
                                            for (int b : matchedBatch) {
                                                const ZoneBatchCard &entry = event.batch[b];
                                                if (causeMatchesStatic(doubler, entry.facts, entry.controllerId,
                                                                       entry.card.data())) {
                                                    causeOk = true;
                                                    break;
                                                }
                                            }
                                        } else {
                                            causeOk =
                                                causeMatchesStatic(doubler, subjectFacts, subjectController, subject);
                                        }
                                        // BecomesTarget: ValidTarget$ judges what became the target.
                                        if (causeOk && st.cause == Cause::Target && !st.validTarget.source.isEmpty()) {
                                            causeOk =
                                                event.playerSubject
                                                    ? targetPlayerMatches(doubler, st.validTarget, event.controllerId)
                                                    : selectorMatchesStatic(doubler, st.validTarget, subjectOnDemand(),
                                                                            subjectController, subject);
                                        }
                                        break;
                                    case Cause::Attacker:
                                        if (isDeclared && !event.declared.isEmpty()) {
                                            causeOk = st.validCause.source.isEmpty();
                                            // The attackers this trigger saw (its AttackedTarget$ included, #1995).
                                            for (int d = 0; d < context.declared.size() && !causeOk; ++d) {
                                                const TriggerEvent::DeclaredAttacker *other = declaredEntries.value(d);
                                                if (!other ||
                                                    !rules::declaredAttackerCounts(spec.attacks, context, d) ||
                                                    spec.validCard.matches(context.declared[d]) != rules::Match::Yes) {
                                                    continue;
                                                }
                                                causeOk = causeMatchesStatic(doubler, other->facts, other->controllerId,
                                                                             other->card.data(), true);
                                            }
                                        } else {
                                            causeOk = causeMatchesStatic(doubler, subjectFacts, subjectController,
                                                                         subject, true);
                                        }
                                        break;
                                    case Cause::Spell:
                                        causeOk = causeMatchesStatic(doubler, event.spell.card, event.controllerId,
                                                                     subject) &&
                                                  playerMatchesStatic(st.validActivator,
                                                                      event.controllerId ==
                                                                          doubler.controller->getPlayerId());
                                        break;
                                    case Cause::Player:
                                        causeOk = playerMatchesStatic(
                                            st.validPlayer, event.controllerId == doubler.controller->getPlayerId());
                                        break;
                                    case Cause::Damage: {
                                        // The damage's source is the event subject; ValidSource$ judges it and
                                        // ValidTarget$ the damaged thing (or player).
                                        causeOk = causeMatchesStatic(doubler, subjectFacts, subjectController, subject);
                                        if (causeOk && st.combatDamageOnly && !event.combatDamage) {
                                            causeOk = false;
                                        }
                                        if (causeOk && !st.validSource.source.isEmpty()) {
                                            causeOk = selectorMatchesStatic(doubler, st.validSource, subjectFacts,
                                                                            subjectController, subject);
                                        }
                                        if (causeOk && !st.validTarget.source.isEmpty()) {
                                            causeOk = event.damageToPlayer
                                                          ? targetPlayerMatches(doubler, st.validTarget,
                                                                                event.damagedPlayerId)
                                                          : selectorMatchesStatic(
                                                                doubler, st.validTarget, event.damagedFacts,
                                                                event.damagedPlayerId, event.damagedCard.data());
                                        }
                                        break;
                                    }
                                }
                                // ValidTurned$: the card a TurnFaceUp event turned face up.
                                if (causeOk && !st.validTurned.source.isEmpty()) {
                                    causeOk = selectorMatchesStatic(doubler, st.validTurned, subjectOnDemand(),
                                                                    subjectController, subject);
                                }
                                if (causeOk && watcherMatchesStatic(doubler, watcher, watcherFacts)) {
                                    if (doubler.lossUnknown) {
                                        reportUnknownLoss({doubler.card->getSerial(), -1}, doubler.card->getName(),
                                                          QStringLiteral("S:Panharmonicon"), {},
                                                          doubler.controller->getPlayerId());
                                    } else {
                                        candidates.append({e, w, i, candidates[originalCandidate].rank, -1, dealtAmount,
                                                           matchedBatch, opponentsAttacked});
                                        // The copy names the same objects (TriggeredAttackers, the attackers list)
                                        // and belongs to the same players.
                                        candidates.last().attackers = candidates[originalCandidate].attackers;
                                        candidates.last().matchedAttackers =
                                            candidates[originalCandidate].matchedAttackers;
                                        candidates.last().extraObjects = candidates[originalCandidate].extraObjects;
                                        candidates.last().offerHolder = candidates[originalCandidate].offerHolder;
                                        candidates.last().abilityController =
                                            candidates[originalCandidate].abilityController;
                                        if (!onceKey.isEmpty()) {
                                            onceSeen[onceKey].append(int(candidates.size()) - 1);
                                        }
                                        recordOnceIndex(int(candidates.size()) - 1);
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }
    }
    // SPELLCAST-SELF: the cast spell is a watcher for its own `ValidCard$ Card.Self` SpellCast triggers ("when you cast
    // this spell": Cascade, Storm-style cards). It is on the stack, not a battlefield watcher, so it is judged here, as
    // a cardless watcher named for the spell, like a leaver.
    for (int e = 0; e < events.size(); ++e) {
        const TriggerEvent &event = events[e];
        auto *caster = qobject_cast<Server_Player *>(game->getPlayers().value(event.controllerId));
        const rules::TriggerEventRule *rule = rules::TriggerModeRegistry::instance().ruleFor(event.kind);
        if (event.kind != rules::TriggerSpec::Event::SpellCast || event.spellTargetEvent || !rule || !caster ||
            caster->getConceded() || !caster->getZones().value(ZoneNames::STACK) || event.faceDown) {
            continue;
        }
        // STACK-CASCADE: an `AffectedZone$ Stack | AddKeyword$ Cascade` static gives the spell the cast trigger. One
        // granted watcher per grantor, offered in the grantor's name (its face holds the trigger and `DB$ Cascade`).
        if (auto *spellCard = qobject_cast<Server_Card *>(event.subject.data());
            spellCard && !event.spellPaidEvent && !event.faceDown && spellCard->getZone() &&
            spellCard->getZone()->getName() == QLatin1String(ZoneNames::STACK)) {
            const GrantedKeywords stackGrants = grantedStackKeywordsOf(game, *library, spellCard);
            for (int g = 0; g < stackGrants.cascadeGrantors.size(); ++g) {
                const Server_Card *grantor = stackGrants.cascadeGrantors[g];
                // The granting line's own face holds the trigger SVar; the grantor's active face does not when an
                // Effect (Bigger on the Inside) grants it to another permanent's spell.
                const rules::CardFace *grantFace = stackGrants.cascadeFaces.value(g, nullptr);
                if (!grantFace) {
                    grantFace = prepare(grantor->getName(), grantor->getActiveFace()).face;
                }
                if (!grantFace || !grantFace->svars.contains(QString::fromLatin1(rules::kStackCascadeTrigger))) {
                    continue;
                }
                struct
                {
                    const rules::CardFace *face;
                } granter{grantFace};
                Watcher watcher{nullptr, -1, event.name, event.providerId, event.activeFace, caster};
                watcher.granted = true;
                watcher.grantSvars = {QString::fromLatin1(rules::kStackCascadeTrigger)};
                // The offer token is named for the card whose script holds the grant (resolve looks its SVars up by
                // name).
                watcher.grantName = grantFace->name.isEmpty() ? grantor->getName() : grantFace->name;
                watcher.grantProviderId = grantor->getProviderId();
                watcher.effectPrep.face = granter.face;
                const rules::ScriptAbility trigger =
                    rules::effectTriggerLine(granter.face->svars.value(watcher.grantSvars.first()));
                rules::TriggerSpec spec = rules::TriggerSpec::parse(trigger);
                if (!rules::checkTriggerLine(*granter.face, trigger).isEmpty()) {
                    spec.unsupported.append(QStringLiteral("chain")); // never matches
                }
                watcher.effectPrep.specs.append(spec);
                watchers.append(watcher);
                candidates.append({e, int(watchers.size()) - 1, 0, rankOf(caster->getPlayerId())});
            }
            // STACK-STORM: the same for an `AffectedZone$ Stack | AddKeyword$ Storm` static (Ral, Crackling Wit's
            // emblem, Storm, Force of Nature, Crackling Spellslinger): offer the spell's Storm trigger in the
            // grantor's name. One offer per grant line; the count is taken when the spell was cast.
            for (int g = 0; g < stackGrants.stormGrantors.size(); ++g) {
                const Server_Card *grantor = stackGrants.stormGrantors[g];
                const rules::CardFace *grantFace = stackGrants.stormFaces.value(g, nullptr);
                if (!grantFace) {
                    grantFace = prepare(grantor->getName(), grantor->getActiveFace()).face;
                }
                if (!grantFace || !grantFace->svars.contains(QString::fromLatin1(rules::kStackStormTrigger))) {
                    continue;
                }
                struct
                {
                    const rules::CardFace *face;
                } granter{grantFace};
                Watcher watcher{nullptr, -1, event.name, event.providerId, event.activeFace, caster};
                watcher.granted = true;
                watcher.grantSvars = {QString::fromLatin1(rules::kStackStormTrigger)};
                watcher.grantName = grantFace->name.isEmpty() ? grantor->getName() : grantFace->name;
                watcher.grantProviderId = grantor->getProviderId();
                watcher.effectPrep.face = granter.face;
                const rules::ScriptAbility trigger =
                    rules::effectTriggerLine(granter.face->svars.value(watcher.grantSvars.first()));
                rules::TriggerSpec spec = rules::TriggerSpec::parse(trigger);
                if (!rules::checkTriggerLine(*granter.face, trigger).isEmpty()) {
                    spec.unsupported.append(QStringLiteral("chain")); // never matches
                }
                watcher.effectPrep.specs.append(spec);
                watchers.append(watcher);
                candidates.append({e, int(watchers.size()) - 1, 0, rankOf(caster->getPlayerId())});
            }
        }
        const Prepared &prep = prepare(event.name, event.activeFace);
        if (!prep.face) {
            continue;
        }
        rules::TriggerContext context;
        context.phase = event.phase;
        context.spell = event.spell;
        context.spell.card.isSource = true;
        context.spell.card.youControl = true;
        context.casterIsController = true;
        context.turnPlayerKnown = event.turnPlayerId >= 0;
        context.casterIsTurnPlayer = event.turnPlayerId >= 0 && caster->getPlayerId() == event.turnPlayerId;
        context.controllerIsTurnPlayer = caster->getPlayerId() == event.turnPlayerId;
        context.castHistory = event.castHistory;
        for (rules::SpellFacts &past : context.castHistory) {
            past.card.youControl = true;
        }
        context.spellPaidEvent = event.spellPaidEvent;
        const Server_Card *selfSpell = qobject_cast<Server_Card *>(event.subject.data());
        for (int i = 0; i < prep.specs.size(); ++i) {
            const rules::TriggerSpec &spec = prep.specs[i];
            // The paid event offers only the `if you do` triggers that wait for the X paid.
            if (spec.paidXGate != event.spellPaidEvent) {
                continue;
            }
            // X binding (t8-191): a self-cast filter's SVar test reads the spell's own face.
            bindSpellX(context.spell, spec, *prep.face, selfSpell, caster);
            if (!spec.selfOnly || !spec.matches(event.kind) || spec.hasTargetsValid || !rule->matches(spec, context)) {
                continue;
            }
            if (spec.paidXGate) {
                // Never offered on a guess: an X the server didn't record leaves the trigger to the player.
                if (!selfSpell || serverrules::phaseGateHolds(game, *library, spec, *prep.face, caster, selfSpell) !=
                                      rules::Match::Yes) {
                    continue;
                }
            } else if (spec.gate.conditional && serverrules::phaseGateHolds(game, *library, spec, *prep.face, caster,
                                                                            nullptr) == rules::Match::No) {
                continue;
            }
            Watcher spellWatcher{nullptr, e, event.name, event.providerId, event.activeFace, caster};
            spellWatcher.paidX = spec.paidXGate ? selfSpell->getXPaid() : -1;
            // The self watcher is the spell itself, so it sits on the stack: a line that names Stack watches from
            // there (a line with no TriggerZones keeps the battlefield default, which this watcher still answers).
            if (spec.watchZones.contains(QLatin1String(ZoneNames::STACK))) {
                spellWatcher.zone = ZoneNames::STACK;
            }
            watchers.append(spellWatcher);
            candidates.append({e, int(watchers.size()) - 1, i, rankOf(caster->getPlayerId())});
            // Panharmonicon covering the stack (ValidZone$ Stack): a triggered ability of the spell itself triggers
            // once more. The watcher is the spell, judged on the facts it was cast with.
            if (!doublers.isEmpty() && event.spell.card.typesKnown) {
                const Watcher spellWatcher = watchers.last();
                auto *spellCard = qobject_cast<Server_Card *>(event.subject.data());
                for (const Doubler &doubler : doublers) {
                    using Cause = rules::PanharmoniconStatic::Cause;
                    const rules::PanharmoniconStatic &st = doubler.spec;
                    if ((st.cause != Cause::Spell && st.cause != Cause::None) ||
                        !st.validZones.contains(ZoneNames::STACK) ||
                        (!st.modes.isEmpty() && !st.modes.contains(spec.mode)) ||
                        !selectorMatchesStatic(doubler, st.validCause, event.spell.card, event.controllerId,
                                               spellCard) ||
                        !playerMatchesStatic(st.validActivator,
                                             event.controllerId == doubler.controller->getPlayerId()) ||
                        !watcherMatchesStatic(doubler, spellWatcher, event.spell.card)) {
                        continue;
                    }
                    if (doubler.lossUnknown) {
                        reportUnknownLoss({doubler.card->getSerial(), -1}, doubler.card->getName(),
                                          QStringLiteral("S:Panharmonicon"), {}, doubler.controller->getPlayerId());
                    } else {
                        candidates.append({e, int(watchers.size()) - 1, i, rankOf(caster->getPlayerId())});
                    }
                }
            }
        }
    }
    // Ward (TARGET-KW): a permanent with a Ward keyword, printed or granted, that an opponent's spell now targets. It
    // is a keyword, not a T: line, so it is read from the permanent's effective keywords.
    QHash<int, QString> wardCosts; // watcher index -> the cost its offer carries
    for (int e = 0; e < events.size(); ++e) {
        const TriggerEvent &event = events[e];
        auto *subject = qobject_cast<Server_Card *>(event.subject.data());
        auto *spell = qobject_cast<Server_Card *>(event.sourceCard.data());
        if (event.kind != rules::TriggerSpec::Event::BecomesTarget || !subject || !spell ||
            event.sourceControllerId < 0 || event.sourceControllerId == event.controllerId ||
            subject->isOfferedTrigger()) {
            continue;
        }
        Server_CardZone *table = subject->getZone();
        auto *owner = table ? qobject_cast<Server_Player *>(table->getPlayer()) : nullptr;
        if (!owner || table->getName() != QLatin1String(ZoneNames::TABLE) || owner->getConceded() ||
            !owner->getZones().value(ZoneNames::STACK)) {
            continue;
        }
        int ordinal = 0;
        const rules::CardFacts wardSubjectFacts = serverrules::factsOf(*library, subject, true);
        // DisableTriggers | ValidTrigger$ Triggered.Ward: this permanent's Ward abilities don't trigger at all.
        bool wardSilenced = false;
        if (wardSubjectFacts.typesKnown) {
            const Watcher wardWatcher{
                subject, -1, subject->getName(), subject->getProviderId(), subject->getActiveFace(), owner};
            for (const Doubler &disabler : disablers) {
                if (!disabler.spec.validTrigger.contains(QStringLiteral("Triggered.Ward")) ||
                    (!disabler.spec.validZones.isEmpty() && !disabler.spec.validZones.contains(ZoneNames::TABLE))) {
                    continue;
                }
                if (watcherMatchesStatic(disabler, wardWatcher, wardSubjectFacts)) {
                    wardSilenced = true;
                    break;
                }
            }
        }
        for (const QString &keyword : combatKeywordsOf(*library, subject)) {
            QString cost;
            if (wardSilenced || !rules::wardCostOf(keyword, cost) ||
                ordinal >= rules::kWardOfferLimit - rules::kWardOfferBase) {
                continue;
            }
            // A face-down Disguise permanent (combatKeywordsOf gives it only Ward {2}) is offered anonymously.
            const bool hidden = subject->getFaceDown();
            watchers.append({subject, -1, hidden ? QStringLiteral("a face-down card") : subject->getName(),
                             hidden ? QString() : subject->getProviderId(),
                             hidden ? QString() : subject->getActiveFace(), owner});
            const int wardOrdinal = ordinal++;
            const int watcherIdx = int(watchers.size()) - 1;
            wardCosts.insert(watcherIdx, cost);
            candidates.append({e, watcherIdx, -1, rankOf(owner->getPlayerId()), wardOrdinal});
            if (!doublers.isEmpty()) {
                if (wardSubjectFacts.typesKnown) {
                    for (const Doubler &doubler : doublers) {
                        if (doubler.spec.modes.isEmpty() &&
                            (doubler.spec.validZones.isEmpty() || doubler.spec.validZones.contains(ZoneNames::TABLE)) &&
                            watcherMatchesStatic(doubler, watchers[watcherIdx], wardSubjectFacts)) {
                            if (doubler.lossUnknown) {
                                reportUnknownLoss({doubler.card->getSerial(), -1}, doubler.card->getName(),
                                                  QStringLiteral("S:Panharmonicon"), {},
                                                  doubler.controller->getPlayerId());
                            } else {
                                candidates.append({e, watcherIdx, -1, rankOf(owner->getPlayerId()), wardOrdinal});
                            }
                        }
                    }
                }
            }
        }
    }
    // A payment waits for the undo of a static line that remembered its tapped cards: tell it when none did.
    for (int e = 0; e < events.size(); ++e) {
        const TriggerEvent &event = events[e];
        if (!event.tappedCostPaid ||
            std::any_of(candidates.cbegin(), candidates.cend(), [e](const Candidate &c) { return c.event == e; })) {
            continue;
        }
        auto *payer = qobject_cast<Server_Player *>(game->getPlayers().value(event.controllerId, nullptr));
        const auto *ability = qobject_cast<const Server_Card *>(event.abilityToken.data());
        if (payer && ability) {
            payer->clearTappedNote(ability->getId());
        }
    }
    // Every offer, enters triggers included, goes through this APNAP ordering and the flood caps below. Intended.
    evalScope.reset();
    std::stable_sort(candidates.begin(), candidates.end(),
                     [](const Candidate &a, const Candidate &b) { return a.rank < b.rank; });

    const int capPerCommand = room->getServer()->getTriggerOfferCapPerCommand();
    const int capPerPlayer = room->getServer()->getTriggerOfferCapPerPlayer();
    int created = 0, omitted = 0;
    Server_Player *firstCapped = nullptr;
    QHash<QString, int> limitedOffers; // ActivationLimit$ of a watcher with no card left to count on: this command only
    const int turnEpoch = game->getTurnEpoch();
    // G1a: candidates that share a controller, watcher script (name, printing, face up, trigger line) and event kind
    // become one offer token that stands for all of them. The token's current member is its own event record; the
    // others wait in its queue and take its place one resolve at a time. One script's group may span another's
    // candidates within the same player's block (a reordering that player may make anyway); rank changes close all
    // groups, so APNAP order across players is kept.
    struct OpenGroup
    {
        Server_Card *offer = nullptr;
        Server_Player *controller = nullptr;
        QString name, providerId, activeFace;
        int trigger = -1;
        rules::TriggerSpec::Event kind = rules::TriggerSpec::Event::Entered;
        /// A trigger with an ActivationLimit$ or ResolvedLimit$ counts per watcher permanent, so its group is that
        /// permanent's alone (pinned).
        Server_Card *pinned = nullptr;
        /// A granted trigger (AddTrigger$): the granting card and SVar the token stands for.
        bool granted = false;
        QString grantName, grantProviderId, grantSvar;
    };
    // G1a: a player orders their own simultaneous triggers (CR 603.3b), so triggers of one script may group even
    // when another script's triggers sit between them in the sorted list. Never across a player boundary: the
    // open groups are cleared when the seat rank changes.
    QList<OpenGroup> openGroups;
    int openRank = -1;
    const int memberLimit = room->getServer()->getTriggerOfferMemberLimit();
    struct OfferNotice
    {
        Server_Card *offer;
        Server_Player *controller;
        QString name;
    };
    QList<OfferNotice> offerNotices; // sent after the loop, when each group knows its size
    // Mode$ AbilityTriggered: each own trigger put on a stack for an Entered or Attacks event, offered to the
    // watchers once this loop is done (the token it names is on the stack by then).
    QList<TriggerEvent> ownAbilityEvents;
    // #3103: a trigger its controller decides on creature by creature gets a token for each, so each can be told apart
    // and declined alone. A crowd entering together still groups: past this many for one watcher's trigger, or when
    // tokens for all of them could reach a flood cap (which would drop triggers a group keeps).
    constexpr int kMostNamedOffers = 10;
    QHash<QPair<int, int>, int> perWatcherTrigger;
    for (const Candidate &c : candidates) {
        ++perWatcherTrigger[{c.watcher, c.trigger}];
    }
    QHash<const Server_Player *, bool> roomForAll; // by whose stack it is, as it was before this command's offers
    for (const Candidate &c : candidates) {
        if (c.rank != openRank) {
            openGroups.clear();
            openRank = c.rank;
        }
        TriggerEvent dealtCopy;
        if (c.amount >= 0) {
            dealtCopy = events[c.event];
            dealtCopy.eventAmount = c.amount;
        }
        const TriggerEvent &event = c.amount >= 0 ? dealtCopy : events[c.event];
        const Watcher &watcher = watchers[c.watcher];
        // The offer sits on the holder's stack (TriggerController$ or the OptionalDecider$ player); the ability's
        // controller stays separate for targeting and its place in turn order.
        Server_Player *abilityController = c.abilityController ? c.abilityController : watcher.controller;
        Server_Player *controller = c.offerHolder ? c.offerHolder : watcher.controller;
        const bool fromEffect = watcher.effectId >= 0 && c.ward < 0;
        const bool granted = watcher.granted && c.ward < 0;
        // The trigger's limits and the face its line is on (a ward offer has none of these).
        const rules::CardFace *face = nullptr;
        int limit = 0, limitKey = 0, resolvedLimit = 0;
        int limitEpoch = turnEpoch; // GameActivationLimit counts under Server_Card::kGameEpoch instead
        QString grantSvar;
        bool staticRun = false; // M1-2: a `Static$ True` line the runner resolves at the end of the command
        // A gate counted for the card that left is rechecked for that card, so its offer never shares a token.
        bool departedGate = false;
        if (c.ward < 0) {
            const Prepared &prep = fromEffect || granted
                                       ? watcher.effectPrep
                                       : prepare(watcher.name, watcher.activeFace, watcher.withoutSvars);
            face = prep.face;
            const rules::TriggerSpec &spec = prep.specs.value(c.trigger);
            departedGate = spec.gate.eventCardSource && event.kind == rules::TriggerSpec::Event::Dies;
            // DamageDoneOnce's DamageAmount judges the batch's total, which only the completed offer knows: the
            // per-event match left it alone (damage_done.cpp).
            if (event.kind == rules::TriggerSpec::Event::DamageDone && spec.damageDone.amountJudgedOnTotal() &&
                !spec.damageDone.amountMatches(event.eventAmount)) {
                continue;
            }
            grantSvar = granted ? watcher.grantSvars.value(c.trigger) : QString();
            staticRun = !granted && spec.staticRuns && !spec.staticCleanup;
            // M1-4: a spell cast through several permissions gets an ordinary offer from each; the player keeps the
            // right one, so none of them runs by itself.
            if (staticRun && event.kind == rules::TriggerSpec::Event::SpellCast &&
                (spec.spellFilter.usesSource() || spec.spellAbilityFilter.usesSource())) {
                const auto *spellCard = qobject_cast<const Server_Card *>(event.subject.data());
                staticRun = !spellCard || game->getPlayBook().castSourcesOf(spellCard).size() <= 1;
            }
            // TriggerController$ TriggeredCardController: a static run belongs to the controller of the card that
            // moved, not to the watcher's controller (the parser only accepts it for `Static$ True` lines).
            if (staticRun && spec.triggerControllerIsCard) {
                if (auto *movedController =
                        qobject_cast<Server_Player *>(game->getPlayers().value(event.controllerId, nullptr))) {
                    controller = movedController;
                }
            }
            limit = spec.activationLimit;
            limitKey = granted ? grantedActivationKey(watcher.grantName, grantSvar)
                               : rules::TriggerSpec::activationKey(c.trigger);
            resolvedLimit = fromEffect || granted ? 0 : spec.resolvedLimit;
            if (spec.gameActivationLimit > 0) {
                // GameActivationLimit$ N: the same offer count, kept for the whole game (the epoch no turn change
                // clears). It is the tighter limit when a line has both.
                limit = spec.gameActivationLimit;
                limitEpoch = CardRulesState::kGameEpoch;
            }
        }
        Server_CardZone *stack = controller->getZones().value(ZoneNames::STACK);
        const QString limitedKey = QStringLiteral("%1/%2/%3")
                                       .arg(controller->getPlayerId())
                                       .arg(fromEffect ? QStringLiteral("fx%1").arg(watcher.effectId) : watcher.name)
                                       .arg(limitKey);
        // ResolvedLimit$ N: the offer is skipped once N of this trigger have resolved this turn (declines don't count;
        // the resolver counts, and checks again for offers made together).
        const bool resolvedFull =
            resolvedLimit > 0 && watcher.card &&
            watcher.card->getActivationCount(
                rules::TriggerSpec::resolvedKey(face ? rules::TriggerSpec::resolvedCountIndex(face->triggers, c.trigger)
                                                     : c.trigger),
                turnEpoch) >= resolvedLimit;
        bool ownToken = false;
        if (c.ward < 0 && !fromEffect && !granted && face && c.trigger < face->triggers.size() &&
            perWatcherTrigger.value({c.watcher, c.trigger}) <= kMostNamedOffers &&
            effectsupport::triggerNamesEntered(face->triggers[c.trigger], *face)) {
            if (!roomForAll.contains(controller)) {
                int waiting = 0;
                for (const Server_Card *card : stack->getCards()) {
                    waiting += card->isOfferedTrigger() && !card->isOfferedAbility() ? 1 : 0;
                }
                roomForAll.insert(controller,
                                  candidates.size() <= capPerCommand && waiting + candidates.size() <= capPerPlayer);
            }
            ownToken = roomForAll.value(controller);
        }
        OpenGroup *grp = nullptr;
        if (c.ward < 0 && !fromEffect && !ownToken && !departedGate) {
            for (OpenGroup &open : openGroups) {
                if (open.offer && open.controller == controller && open.name == watcher.name &&
                    open.providerId == watcher.providerId && open.activeFace == watcher.activeFace &&
                    open.trigger == c.trigger && open.kind == event.kind && open.granted == granted &&
                    open.grantName == watcher.grantName && open.grantProviderId == watcher.grantProviderId &&
                    open.grantSvar == grantSvar &&
                    open.pinned == ((limit > 0 || resolvedLimit > 0) ? watcher.card.data() : nullptr)) {
                    grp = &open;
                    break;
                }
            }
        }
        if (grp) {
            if ((limit > 0 && watcher.card->getActivationCount(limitKey, limitEpoch) >= limit) || resolvedFull) {
                continue; // this member would have been skipped on its own
            }
            // Joins the open group: no new token, so no cap counts it; only the member limit does.
            if (grp->offer->getOfferCount() >= memberLimit) {
                ++omitted;
                firstCapped = firstCapped ? firstCapped : controller;
                continue;
            }
            Server_Card *memberSource = watcher.card.data();
            int memberChanges = -2;
            bool memberOnBattlefield = false;
            if (!fromEffect && !memberSource && watcher.leaverEvent >= 0 && watcher.leaverEvent < events.size() &&
                events[watcher.leaverEvent].kind != rules::TriggerSpec::Event::SpellCast) {
                memberSource = leaverCardOf(watcher, events);
                memberChanges = leaverZoneChangesOf(watcher, events);
                if (memberSource && memberChanges < 0) {
                    memberChanges = memberSource->getZoneChanges();
                }
                memberOnBattlefield = leaverWasOnBattlefield(watcher, events);
            }
            OfferedMember member{recordFor(game, c, event), memberSource, -1};
            member.event.abilityController = abilityController->getPlayerId();
            noteDepartedSource(member.event, watcher, c, event);
            member.chosenPlayerId = watcher.card ? watcher.card->getChosenPlayerId() : -1;
            member.chosenNumber = watcher.card ? watcher.card->getChosenNumber() : std::nullopt;
            if (memberSource) {
                member.sourceZoneChanges = memberChanges == -2 ? memberSource->getZoneChanges() : memberChanges;
                member.sourceSerial = memberSource->getSerial();
                member.sourceOnBattlefield =
                    memberOnBattlefield ||
                    (memberSource->getZone() && memberSource->getZone()->getName() == QLatin1String(ZoneNames::TABLE));
            }
            if ((event.kind == rules::TriggerSpec::Event::Entered ||
                 event.kind == rules::TriggerSpec::Event::SpellCast) &&
                watcher.card && watcher.card.data() == event.subject.data() && watcher.card->getXPaid() >= 0) {
                member.xPaid = watcher.card->getXPaid();
            }
            if (limit > 0) {
                watcher.card->addActivation(limitKey, limitEpoch);
            }
            grp->offer->appendOfferedMember(member);
            continue;
        }
        int pending = 0;
        for (const Server_Card *card : stack->getCards()) {
            pending += card->isOfferedTrigger() && !card->isOfferedAbility() ? 1 : 0;
        }
        if (created >= capPerCommand || pending >= capPerPlayer) {
            ++omitted;
            firstCapped = firstCapped ? firstCapped : controller;
            continue;
        }
        if (c.ward >= 0) {
            // An undone Ward resolve puts the spell and its Ward offer back on the stack. Targeting again must not
            // add a second offer for the same spell, permanent and Ward; a doubled Ward still gets each of its offers.
            const Server_Card *wardSpell = qobject_cast<Server_Card *>(event.sourceCard.data());
            const Server_Card *wardSubject = watcher.card.data();
            int wanted = 0;
            for (const Candidate &other : candidates) {
                if (other.ward == c.ward && watchers[other.watcher].card.data() == wardSubject &&
                    qobject_cast<Server_Card *>(events[other.event].sourceCard.data()) == wardSpell) {
                    ++wanted;
                }
            }
            int alreadyOffered = 0;
            for (const Server_Card *card : stack->getCards()) {
                if (card->isOfferedTrigger() && card->getOfferedTrigger() == rules::kWardOfferBase + c.ward &&
                    card->getOfferedTriggerSource() == wardSubject && card->getOfferedEventCard() == wardSpell) {
                    ++alreadyOffered;
                }
            }
            // Offers made earlier in this loop are on the stack too, so a doubled Ward stops at `wanted`.
            if (alreadyOffered >= wanted) {
                continue;
            }
            const QString text =
                QStringLiteral(
                    "Trigger: Ward. Resolve it, and the controller of the spell that targeted %1 pays or it is "
                    "countered. Move it away to decline.")
                    .arg(watcher.name)
                    .left(MAX_TEXT_LENGTH);
            Server_Card *offer = effectsupport::createAbilityOffer(
                controller, stack, {watcher.name, watcher.providerId}, text,
                AbilityTokenMark{watcher.card.data(), -1, rules::kWardOfferBase + c.ward}, ges);
            offer->setOfferedEvent(wardEventRecordFor(event));
            // Kept on the offer: the permanent may have left, or lost Ward, by the time this resolves.
            offer->setOfferedTriggerSvar(wardCosts.value(c.watcher));
            ++created;
            if (createdOut) {
                createdOut->append({controller->getPlayerId(), offer->getId()});
            }
            Event_GameLogNotice notice;
            notice.set_notice_type(Event_GameLogNotice::TRIGGER_OFFERED);
            notice.set_card_id(offer->getId());
            notice.set_card_name(watcher.name.toStdString());
            ges.enqueueGameEvent(notice, controller->getPlayerId());
            continue; // a Ward offer never groups
        }
        // ActivationLimit$ N: a trigger is offered N times a turn at most. The count lives on the watcher
        // (Server_Card::addActivation, per turn, server-only like an ability's), so it is kept across a reconnect; the
        // offer token gives its use back when it is withdrawn by an undo (effectsupport::withdrawOffers).
        if (limit > 0 && (watcher.card ? watcher.card->getActivationCount(limitKey, limitEpoch)
                          : fromEffect ? game->effectOfferCount(limitedKey, limitEpoch)
                                       : limitedOffers.value(limitedKey)) >= limit) {
            continue;
        }
        if (resolvedFull) {
            continue;
        }
        if (fromEffect && face && rules::effectTriggerEndsEffect(face->svars, watcher.effectSvars.value(c.trigger))) {
            endEffectStatic(game, watcher.effectId, watcher.name);
            continue;
        }
        const rules::ScriptAbility line =
            fromEffect ? (watcher.extraTurnDelayed
                              ? rules::extraTurnDelayedTriggerLine(
                                    face->svars.value(watcher.effectSvars.value(c.trigger)), watcher.delayedExecute)
                              : rules::effectTriggerLine(face->svars.value(watcher.effectSvars.value(c.trigger)), true))
            : granted  ? grantedTriggerLineOf(*face, grantSvar)
                       : face->triggers[c.trigger];
        Server_Card *offerSource = fromEffect ? nullptr : watcher.card.data();
        int offerSourceChanges = -2;
        bool offerSourceOnBattlefield = false;
        if (!fromEffect && !offerSource && watcher.leaverEvent >= 0 && watcher.leaverEvent < events.size() &&
            events[watcher.leaverEvent].kind != rules::TriggerSpec::Event::SpellCast) {
            // A leaver watcher has no live permanent: its source is the card the event moved, recorded with the count
            // it had while it was still the permanent that triggered.
            offerSource = leaverCardOf(watcher, events);
            offerSourceChanges = leaverZoneChangesOf(watcher, events);
            if (offerSource && offerSourceChanges < 0) {
                offerSourceChanges = offerSource->getZoneChanges();
            }
            offerSourceOnBattlefield = leaverWasOnBattlefield(watcher, events);
        }
        Server_Card *offer = effectsupport::createAbilityOffer(
            controller, stack,
            granted ? CardRef{watcher.grantName, watcher.grantProviderId} : CardRef{watcher.name, watcher.providerId},
            annotationFor(line, textNameOf(watcher, face), event.kind),
            AbilityTokenMark{offerSource, -1,
                             fromEffect ? rules::effectTriggerOfferIndex(watcher.effectId, c.trigger)
                             : granted  ? rules::kGrantedTriggerOffer
                                        : c.trigger,
                             nullptr, offerSourceChanges},
            ges);
        if (offer && offerSourceOnBattlefield) {
            offer->setOfferedSourceOnBattlefield(true);
        }
        // The token keeps the card's name (clients look it up by that), so carry the face that was up with it: the
        // resolver reads the trigger line by the token's name and would otherwise take the front face's line at the
        // same index (a transformed permanent's back-face trigger running the front face's effect, #1762). A granted
        // trigger's line is the grantor's face, not the host's: carry it when the grantor's name alone does not name
        // it (a double-faced grantor showing its back face), leaving a plain card's offer as it was.
        if (watcher.granted) {
            if (face && face->name != watcher.grantName) {
                offer->setActiveFace(face->name);
            }
        } else if (!watcher.activeFace.isEmpty()) {
            offer->setActiveFace(watcher.activeFace);
        }
        // A card that left is no longer a permanent to act on; the resolver finds its face by the token's name.
        // An effect's offer names the effect (the resolver finds its trigger line through the game's effect list) and
        // has no source permanent.
        if (granted) {
            offer->setOfferedTriggerSvar(grantSvar);
        }
        if ((event.kind == rules::TriggerSpec::Event::Entered || event.kind == rules::TriggerSpec::Event::SpellCast) &&
            !fromEffect && watcher.card && watcher.card.data() == event.subject.data() &&
            watcher.card->getXPaid() >= 0) {
            offer->setXPaid(watcher.card->getXPaid());
        } else if (watcher.paidX >= 0) {
            offer->setXPaid(watcher.paidX);
        }
        TriggerEventRecord record = recordFor(game, c, event);
        record.abilityController = abilityController->getPlayerId();
        noteDepartedSource(record, watcher, c, event);
        offer->setOfferedEvent(record);
        if (fromEffect) {
            // SPAWNER-REF: a delayed trigger carries the record of the trigger that made it, so its chain's
            // `Spawner>` subjects read the original event instead of this offer's own.
            for (const EffectStatic &entry : game->getEffectStatics()) {
                if (entry.id == watcher.effectId && entry.spawnerEvent) {
                    offer->setSpawnerEvent(*entry.spawnerEvent);
                    break;
                }
            }
        }
        if (limit > 0) {
            if (watcher.card) {
                watcher.card->addActivation(limitKey, limitEpoch);
                offer->setActivationCounted(true, limitEpoch);
            } else if (fromEffect) {
                game->addEffectOffer(limitedKey, limitEpoch);
                offer->setActivationCounted(true, limitEpoch);
                offer->setActivationCountedEffectKey(limitedKey);
            } else {
                ++limitedOffers[limitedKey];
            }
        }
        ++created;
        if (event.kind == rules::TriggerSpec::Event::State) {
            game->getStateTriggerLatches().insert(stateKey(c.watcher, c.trigger), game->getResolvesRecorded());
        }
        if (fromEffect) {
            // A delayed trigger fires once; a `OneOff$ True` trigger is spent on its own (the others keep running).
            game->markEffectStaticFired(watcher.effectId, watcher.effectSvars.value(c.trigger));
        }
        if (createdOut) {
            createdOut->append({controller->getPlayerId(), offer->getId()});
        }
        offerNotices.append({offer, controller, watcher.name});
        // Only a trigger of the entering or attacking permanent itself is "its own": another permanent's trigger on
        // the same event is not.
        if (!fromEffect && watcher.card && watcher.card.data() == event.subject.data() &&
            (event.kind == rules::TriggerSpec::Event::Entered || event.kind == rules::TriggerSpec::Event::Attacks)) {
            TriggerEvent own;
            own.kind = rules::TriggerSpec::Event::AbilityTriggered;
            own.subject = watcher.card.data();
            own.subjectZoneChanges = watcher.card->getZoneChanges();
            serverrules::applyPublicIdentity(own, watcher.card.data());
            own.token = watcher.card->getDestroyOnZoneChange();
            own.controllerId = controller->getPlayerId();
            own.turnPlayerId = game->getActivePlayer();
            own.abilityToken = offer;
            own.facts = serverrules::factsOf(*library, watcher.card.data(), true);
            own.activationKinds = {event.kind == rules::TriggerSpec::Event::Entered ? QStringLiteral("ChangesZone")
                                                                                    : QStringLiteral("Attacks")};
            ownAbilityEvents.append(own);
        }
        if (staticRun) {
            game->queueStaticOffer(controller->getPlayerId(), offer->getId());
            continue; // never opens or joins a group: it resolves alone
        }
        // A trigger with a plain event can take later candidates into its token; one with a per-watcher limit only
        // from the same watcher permanent.
        const bool limited = limit > 0 || resolvedLimit > 0;
        if (!fromEffect && !ownToken && !departedGate && event.kind != rules::TriggerSpec::Event::State &&
            (!limited || watcher.card)) {
            openGroups.append({offer, controller, watcher.name, watcher.providerId, watcher.activeFace, c.trigger,
                               event.kind, limited ? watcher.card.data() : nullptr, granted,
                               granted ? watcher.grantName : QString(), granted ? watcher.grantProviderId : QString(),
                               grantSvar});
        }
    }
    for (const OfferNotice &entry : offerNotices) {
        if (entry.offer->getOfferCount() > 1) {
            effectsupport::refreshOfferGroupText(entry.controller, entry.offer, ges);
        }
        Event_GameLogNotice notice;
        notice.set_notice_type(Event_GameLogNotice::TRIGGER_OFFERED);
        notice.set_card_id(entry.offer->getId());
        notice.set_card_name(entry.name.toStdString());
        if (entry.offer->getOfferCount() > 1) {
            notice.set_value(entry.offer->getOfferCount());
        }
        ges.enqueueGameEvent(notice, entry.controller->getPlayerId());
    }
    if (omitted > 0) {
        Event_GameLogNotice notice;
        notice.set_notice_type(Event_GameLogNotice::TRIGGER_FLOOD_CAPPED);
        notice.set_value(omitted);
        notice.set_reason(
            QStringLiteral("%1 additional triggers omitted; resolve manually").arg(omitted).toStdString());
        ges.enqueueGameEvent(notice, firstCapped->getPlayerId());
    }
    if (!ownAbilityEvents.isEmpty()) {
        offerTriggers(game, ownAbilityEvents, ges, createdOut); // never raises more of them: no cycle
    }
}

void offerAttackCosts(Server_Game *game,
                      const QList<TriggerEvent> &attackEvents,
                      GameEventStorage &ges,
                      QList<QPair<int, int>> *createdOut)
{
    if (attackEvents.isEmpty() || !game->getAutomateCardEffects()) {
        return;
    }
    Server_Room *room = game->getRoom();
    const rules::CardScriptLibrary *library = room ? room->getServer()->getCardScriptLibrary() : nullptr;
    if (!library) {
        return;
    }
    for (const TriggerEvent &event : attackEvents) {
        if (event.kind != rules::TriggerSpec::Event::Attacks) {
            continue;
        }
        auto *card = qobject_cast<Server_Card *>(event.subject.data());
        Server_CardZone *table = card ? card->getZone() : nullptr;
        auto *controller = table ? qobject_cast<Server_Player *>(table->getPlayer()) : nullptr;
        Server_CardZone *stack = controller ? controller->getZones().value(ZoneNames::STACK) : nullptr;
        const rules::CardFace *face = card && !card->getFaceDown() ? serverrules::faceOf(*library, card) : nullptr;
        if (!stack || !face || controller->getConceded() || table->getName() != QLatin1String(ZoneNames::TABLE)) {
            continue;
        }
        for (const rules::ScriptAbility &line : face->statics) {
            const rules::OptionalAttackCost cost = rules::OptionalAttackCost::parse(line);
            if (!cost.isSupported() || (!cost.triggerSvar.isEmpty() && !face->svars.contains(cost.triggerSvar))) {
                continue;
            }
            // KW-ENLIST: with no creature on the battlefield to tap there is nothing to offer.
            if (cost.enlist && effecthandlers::enlistCandidates(*library, controller, card).isEmpty()) {
                continue;
            }
            // OPT-ATTACK-COST: the gate ("if CARDNAME hasn't been exerted this turn") must provably hold before the
            // cost is offered: a wrong offer is worse than none.
            if (cost.condition.conditional && serverrules::gateConditionHolds(game, *library, cost.condition, *face,
                                                                              controller, card) != rules::Match::Yes) {
                continue;
            }
            QString text = rules::TriggerOffersLinkSpec(line).description().trimmed();
            text.replace(QLatin1String("CARDNAME"), card->getName());
            // KW-ENLIST: the same offer carries the Enlist cost, whose effect taps another creature.
            const QString what =
                cost.enlist
                    ? QStringLiteral(
                          "Enlist: %1 Resolve to tap a creature and add its power, or move it away to decline.")
                    : QStringLiteral("Exert: %1 Resolve to exert it and run the effect, or move it away to decline.");
            text = what.arg(text).left(MAX_TEXT_LENGTH);
            Server_Card *offer =
                effectsupport::createAbilityOffer(controller, stack, {card->getName(), card->getProviderId()}, text,
                                                  AbilityTokenMark{card, -1, rules::kAttackCostOffer}, ges);
            offer->setOfferedTriggerSvar(cost.triggerSvar);
            offer->setOfferedEvent(eventRecordFor(event));
            if (createdOut) {
                createdOut->append({controller->getPlayerId(), offer->getId()});
            }
            Event_GameLogNotice notice;
            notice.set_notice_type(Event_GameLogNotice::TRIGGER_OFFERED);
            notice.set_card_id(offer->getId());
            notice.set_card_name(effecthandlers::nameOf(card).toStdString());
            ges.enqueueGameEvent(notice, controller->getPlayerId());
        }
    }
}

bool offeredByAutomation(const TriggerEvent &event)
{
    using Event = rules::TriggerSpec::Event;
    static const QList<Event> kinds = {
        Event::ChangesZoneAll, Event::ZoneChanged,
        // DESTROYALL-DIES: a permanent an effect (a mass destroy or sacrifice, a destroy, a paid sacrifice) put
        // into a graveyard dies exactly as a hand-made move does; the move hook notes the same event for both.
        Event::Dies, Event::Cycled, Event::Discarded, Event::DiscardedAll, Event::Sacrificed, Event::Exploited,
        Event::TapsForMana, Event::LifeLost,
        Event::LifeGained, // life an effect gained (GainLife, lifelink): the life change hook notes it once per gain
        Event::DamagePrevented, // damage to a player an effect or combat prevention stopped
        Event::Drawn,           // a Draw effect's cards
        Event::Taps, Event::Untaps, Event::BecomeMonstrous,
        Event::TurnFaceUp, // a SetState effect turned a face-down permanent up (the flip hook notes the same event)
        // A Room's door an effect unlocked or locked (UnlockDoor), and the second door's FullyUnlock: the active face
        // moves to the door the effect left showing, so the offer is that half's trigger.
        Event::DoorUnlocked, Event::FullyUnlock,
        // counters an effect or an ability put on or took off (costs too)
        Event::CounterAddedOnce, Event::CounterAdded, Event::CounterRemovedOnce, Event::CounterRemoved,
        Event::Transformed, Event::Scry, Event::Surveil, Event::RingTempts, Event::RingTemptsPlayer,
        Event::DungeonCompleted, // a venture reached a dungeon's bottom room (the venture handler notes it)
        Event::ExhaustActivated, Event::AbilityActivated,
        // CLASHED-TRIGGER: Clash resolves across one or more prompt-answer commands, not a manual move.
        Event::Clashed, Event::RolledDie, Event::RolledDieOnce, Event::FlippedCoin,
        // KW-CUMULATIVE-UPKEEP: the expanded upkeep's unless answer, noted while the upkeep trigger resolves.
        Event::PayCumulativeUpkeep,
        // ManaExpend: mana spent to pay a spell's cost via PAY_COST / PROMPT_RESPONSE.
        Event::ManaExpend,
        // TokenCreated / TokenCreatedOnce: automated or manual token creation (also expanded from Entered tokens).
        Event::TokenCreated, Event::TokenCreatedOnce,
        // Attached: a card an effect (Attach, Equip, a token entering attached, an ETB attached) attached to a host.
        Event::Attached,
        // P5d trigger modes: crewed (cost paid and resolve), exerted, explores, proliferate, spell copy, monarch,
        // adapt and renowned, each noted by the handler that performs the action.
        Event::Crewed, Event::BecomesCrewed, Event::Exerted, Event::Explores, Event::Proliferate, Event::SpellCopy,
        Event::BecomeMonarch, Event::Adapt, Event::BecomeRenowned,
        // T5b keyword actions: a creature saddles or crews, a Mount becomes saddled, a creature stations a
        // Spacecraft and permanents are devoured, each noted by the handler that performs the action.
        Event::Saddled, Event::BecomesSaddled, Event::Stationed, Event::Devoured,
        // BecomesPlotted: the plot special action or an AlterAttribute marked a card plotted.
        Event::BecomesPlotted,
        // GiveGift: the gift a spell promised at cast time is given during its resolve.
        Event::GiveGift,
        // P5e trigger modes: a permanent changed controller during a resolve, a prompt answer chose a mode (a
        // dilemma), an enter made it day or night, and an effect shuffled a library (`DB$ Shuffle`, a search, a
        // fetchland), which cmdShuffle notes like a hand-made SHUFFLE.
        Event::ChangesController, Event::FacesDilemma, Event::DayTimeChanges, Event::Vote, Event::Shuffled,
        // T5b handler events: phasing, a detach, a fight, an investigate, a connive and a discover are all
        // performed by their handler during a resolve.
        Event::PhaseIn, Event::PhaseOut, Event::PhaseOutAll, Event::Unattached, Event::Fight, Event::FightOnce,
        Event::Investigated, Event::Connives, Event::Discover,
        // Championed: derived from a champion's own exile resolve (the ZoneChanged it made).
        Event::Championed,
        // A manifest dread and a library search are performed by their handler during a resolve.
        Event::ManifestDread, Event::SearchedLibrary,
        // A counterspell resolved by an effect (Step::Counter in the resolver).
        Event::Countered,
        // ETB: a token an effect created, or a card an effect moved there, entered the battlefield.
        Event::Entered};
    // CS3: the cost-paid event of a free cast an effect made (`Spell.ManaSpent EQ0`). The cast event itself stays
    // manual here: only the paid event is raised by the resolve.
    if (event.kind == Event::SpellCast && event.spellPaidEvent) {
        return true;
    }
    return kinds.contains(event.kind);
}

void Server_Game::runStaticOffers(GameEventStorage &ges, bool joinCause)
{
    constexpr int kMaxPasses = 8;
    QList<QPair<int, int>> queue;
    queue.swap(staticOfferQueue);
    if (queue.isEmpty()) {
        return;
    }
    const rules::CardScriptLibrary *library = getRoom()->getServer()->getCardScriptLibrary();
    // An open question leaves the offers as ordinary ones, as does a game that is not automated.
    if (!library || !getAutomateCardEffects() || !getGameStarted() || getPendingResolve()) {
        return;
    }
    joinCause = joinCause && hasResolveHistory() && lastResolveRecord().kind == ResolveRecord::Spell;
    ResolveRecord first;
    ResolveRecord all; // what every resolve here recorded, for one undo unit
    QList<QPair<int, int>> madeOffers;
    QMap<int, QList<QPair<int, int>>> madeOffersByPass; // the offers each pass's zone batches made
    bool any = false;
    int firstPlayerId = -1;
    QString firstName;
    QList<QPair<int, ResolveRecord>> made; // each resolve on its own, with the pass it ran in
    for (int pass = 0; pass < kMaxPasses && !queue.isEmpty(); ++pass) {
        bool progressed = false;
        for (const QPair<int, int> &entry : queue) {
            auto *player = qobject_cast<Server_Player *>(getPlayers().value(entry.first, nullptr));
            Server_CardZone *stack = player ? player->getZones().value(ZoneNames::STACK) : nullptr;
            Server_Card *card = stack ? stack->getCard(entry.second) : nullptr;
            if (!card || !card->isOfferedTrigger()) {
                continue; // gone, or taken by something else
            }
            if (getPendingResolve()) {
                break;
            }
            const QString cardName = card->getName();
            ResolveRecord record;
            PromptCursor cursor; // no answers and no pausing: a question leaves the offer as it is
            QString warning;
            const int gapsBefore = gapRecorder().total();
            Server_Player *abilityController = serverrules::offerAbilityController(this, card, player);
            const QString reason = CardEffectResolver(this, abilityController, *library)
                                       .resolve(card, stack, ges, &record, &warning, &cursor);
            if (!reason.isEmpty() || cursor.needed.valid || cursor.paused) {
                if (gapRecorder().total() == gapsBefore) {
                    gaplog::noteResolveGap(this, QStringLiteral("refused:static"), cardName, {}, {},
                                           reason.isEmpty() ? QStringLiteral("the chain needs an answer") : reason,
                                           QStringLiteral("resolve"));
                }
                continue; // refused or asking: nothing changed, the offer stays an ordinary one
            }
            if (!any) {
                first = record;
                firstPlayerId = player->getPlayerId();
                firstName = cardName;
                any = true;
            } else {
                all.steps.append(record.steps);
            }
            all.offeredTokens.append(record.offeredTokens);
            all.resolvedLimitUses.append(record.resolvedLimitUses);
            all.citysBlessingGrantedTo.append(record.citysBlessingGrantedTo);
            {
                ResolveRecord own = record;
                own.kind = ResolveRecord::Spell;
                own.noSpell = true;
                own.spellCardId = -1;
                own.spellWasToken = false;
                own.spellName = cardName;
                own.casterPlayerId = abilityController->getPlayerId();
                made.append({pass, own});
            }
            progressed = true;
            Event_GameLogNotice notice;
            notice.set_card_name(cardName.toStdString());
            notice.set_notice_type(Event_GameLogNotice::CARD_RESOLVED);
            if (!warning.isEmpty()) {
                notice.set_notice_type(Event_GameLogNotice::CARD_PARTIALLY_RESOLVED);
                notice.set_reason(warning.toStdString());
            }
            enqueueRefusal(notice, player->getPlayerId(), nullptr, ges, RefusalAbout::Resolve);
            recomputeStatics(ges);
        }
        if (!progressed) {
            break;
        }
        applyEnterReplacements(ges);
        QList<QPair<int, int>> created;
        offerZoneBatches(ges, &created);
        madeOffers.append(created);
        madeOffersByPass[pass].append(created);
        queue.clear();
        queue.swap(staticOfferQueue); // static offers this pass made run in the next one
    }
    // Offers past the last pass stay ordinary.
    staticOfferQueue.clear();
    if (!any) {
        return;
    }
    all.offeredTokens.append(madeOffers);
    openDeferredEnterPrompt(ges);
    if (joinCause) {
        all.steps = first.steps + all.steps;
        joinToLastResolve(all);
        return;
    }
    // After combat damage, a manual move or a phase change there is no spell record to join: each trigger is a record
    // of its own, with no spell to put back (noSpell), so each can be undone alone. Triggers one pass resolved
    // together share a group id, for a client that shows them as one line with a count.
    undoentries::closeSegment(this); // what the command did before the triggers keeps its own entry
    // Each pass's offers ride on the last trigger of that pass: undo takes the newest first, so the tokens a pass's
    // batch offered are withdrawn when its group is taken back, not only with the final trigger.
    for (int i = 0; i < made.size(); ++i) {
        const bool lastOfPass = i + 1 == made.size() || made.at(i + 1).first != made.at(i).first;
        if (lastOfPass) {
            made[i].second.offeredTokens.append(madeOffersByPass.value(made.at(i).first));
        }
    }
    for (int i = 0; i < made.size(); ++i) {
        int groupStart = i;
        int groupEnd = i;
        while (groupEnd + 1 < made.size() && made.at(groupEnd + 1).first == made.at(i).first) {
            ++groupEnd;
        }
        const int size = groupEnd - groupStart + 1;
        const int groupId = size > 1 ? undoentries::newGroupId(this) : 0;
        for (int j = groupStart; j <= groupEnd; ++j) {
            ResolveRecord record = made.at(j).second;
            record.groupId = groupId;
            record.groupSize = size;
            pushResolveRecord(record);
        }
        i = groupEnd;
    }
}
