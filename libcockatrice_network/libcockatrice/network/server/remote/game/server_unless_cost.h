#ifndef COCKATRICE_SERVER_UNLESS_COST_H
#define COCKATRICE_SERVER_UNLESS_COST_H

#include "server_cant_actions.h"
#include "server_card.h"
#include "server_cardzone.h"
#include "server_counter.h"
#include "server_exiled_with.h"
#include "server_game.h"
#include "server_life_statics.h"
#include "server_player.h"
#include "server_rules_support.h"

#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/defined_spec.h>
#include <libcockatrice/rules/unless_spec.h>
#include <libcockatrice/rules/valid_selector.h>
#include <libcockatrice/utility/zone_names.h>

/// #2092: the object(s) a TriggeredSource cost names, read from the offer's TriggerEventRecord: the event's source(s)
/// while each is still the same object (rule 400.7). Empty when the record names none or one of them moved.
inline QList<Server_Card *> unlessTriggeredSourceObjects(const rules::CostPart &part, const TriggerEventRecord *event)
{
    if (!event) {
        return {};
    }
    const QString form = part.selector.startsWith(QLatin1String("Card.")) ? part.selector.mid(5) : part.selector;
    if (rules::DefinedSpec::parse(form).plural) {
        // t8-763: a Sacrifice picks one of them, so one that left takes only itself out; Return takes all or none.
        return rules::classifyCostPart(part).kind == rules::CostPartKind::Sacrifice ? event->remainingEventSources()
                                                                                    : event->eventSourcePtrs();
    }
    Server_Card *source = event->damageSourcePtr();
    return source ? QList<Server_Card *>{source} : QList<Server_Card *>();
}

/// #2092: why the TriggeredSource sacrifice or return in @p part can't be paid now, or empty when it can (or @p part
/// names no such source). Such a cost is payable only while the source is still the same object, on the battlefield
/// and controlled by @p payer (rule 118.3: a player can't pay a cost without the resources; rule 701.21a: only its
/// controller can sacrifice it).
inline QString
unlessTriggeredSourceReason(const rules::CostPart &part, const Server_Player *payer, const TriggerEventRecord *event)
{
    if ((rules::classifyCostPart(part).kind != rules::CostPartKind::Sacrifice &&
         rules::classifyCostPart(part).kind != rules::CostPartKind::ReturnToHand) ||
        !rules::isTriggeredSourceSelector(part.selector)) {
        return {};
    }
    if (!event) {
        return QStringLiteral("the trigger event is not known here, so its source can't be paid");
    }
    const QList<Server_Card *> sources = unlessTriggeredSourceObjects(part, event);
    if (sources.isEmpty()) {
        return QStringLiteral("the trigger's source has left the battlefield or is a different object now");
    }
    // t8-763: a plural source list is one pick among them, so any one the payer can give up pays it.
    const bool anyOne = rules::DefinedSpec::parse(
                            part.selector.startsWith(QLatin1String("Card.")) ? part.selector.mid(5) : part.selector)
                            .plural;
    if (anyOne && rules::classifyCostPart(part).kind == rules::CostPartKind::Sacrifice) {
        for (Server_Card *source : sources) {
            const Server_CardZone *zone = source->getZone();
            if (zone && zone->getName() == QLatin1String(ZoneNames::TABLE) &&
                qobject_cast<Server_Player *>(zone->getPlayer()) == payer &&
                serverrules::canSacrifice(source, /*forCost=*/true, const_cast<Server_Player *>(payer))) {
                return {};
            }
        }
        return QStringLiteral("none of the trigger's sources can be sacrificed now");
    }
    for (const Server_Card *source : sources) {
        const Server_CardZone *zone = source->getZone();
        if (!zone || zone->getName() != QLatin1String(ZoneNames::TABLE)) {
            return QStringLiteral("the trigger's source is no longer on the battlefield");
        }
        if (qobject_cast<Server_Player *>(zone->getPlayer()) != payer) {
            return QStringLiteral("the trigger's source is controlled by another player");
        }
    }
    return {};
}

/**
 * UNLESS-COSTS: whether @p payer can pay the non-mana part of @p unless now (rule 118.3: a player can't pay a cost
 * without the resources). PayLife needs a life total at least the amount (rule 119.4) and life that can change (rule
 * 119.8: CantChangeLife or CantLoseLife makes none payable); Discard and Sac need that many matching cards in hand or
 * on the battlefield (a card the server can't judge counts, and the Discard or Sacrifice link then refuses with its own
 * reason); DamageYou can always be paid. UNLESS-W24-6: SubCounter needs that many of the counter on the source,
 * AddCounter a source that can hold the kind; Return and ExileFromGrave need that many matching cards of the payer's
 * own battlefield or graveyard. A mana-only cost is always payable here: its mana is planned as before. When this is
 * false the resolver asks nothing and the payer has declined.
 */
inline bool unlessOnePartPayable(const rules::CostPart &part,
                                 const rules::CardScriptLibrary &library,
                                 const Server_Player *payer,
                                 const Server_Player *caster,
                                 const Server_Card *sourcePermanent,
                                 const TriggerEventRecord *triggerEvent = nullptr,
                                 const Server_Card *alsoExiled = nullptr,
                                 int plannedEnergy = 0,
                                 int graveCommitted = 0)
{
    const rules::ClassifiedCostPart cls = rules::classifyCostPart(part);
    if (cls.kind == rules::CostPartKind::PayLife) {
        // CR 119.4/119.8: a life payment needs life that can change; not a cast/activate cost, so Angel of Jubilation
        // style locks don't apply.
        return payer->hasLifeCounter() && serverrules::payableLife(payer, rules::LifePayment::NotACost) >= part.amount;
    }
    if (part.kind == QLatin1String("LifeTotalHalfUp")) {
        // t8-317: half your life rounded up is always payable while you have a life total.
        return payer->hasLifeCounter();
    }
    if (cls.kind == rules::CostPartKind::GainLife) {
        // t8-317: the payer picks an opponent to gain the life; without one there is no pick.
        // CR 800.4a: a player who has left the game is no opponent to pick.
        Server_Game *game = payer->getGame();
        return game && !serverrules::liveOpponents(game, payer).isEmpty();
    }
    if (part.kind == QLatin1String("DamageYou")) {
        return true;
    }
    if ((rules::classifyCostPart(part).kind == rules::CostPartKind::Sacrifice ||
         rules::classifyCostPart(part).kind == rules::CostPartKind::ReturnToHand) &&
        rules::isTriggeredSourceSelector(part.selector)) {
        // #2092: the trigger event's source, paid only while it is still there, the same object, under the payer.
        return unlessTriggeredSourceReason(part, payer, triggerEvent).isEmpty();
    }
    if (cls.kind == rules::CostPartKind::PayEnergy) {
        // G9b: a player who never had energy has none to pay.
        for (const Server_Counter *counter : payer->getCounters()) {
            if (counter->getName().compare(QLatin1String("energy"), Qt::CaseInsensitive) == 0) {
                // t8-796b: energy an earlier link of the resolve plans to give (or take) counts as held.
                return counter->getCount() + plannedEnergy >= part.amount;
            }
        }
        return plannedEnergy >= part.amount;
    }
    if (part.kind == QLatin1String("Blight")) {
        // A creature the payer controls to put the counters on; with none they can't pay (rule 118.3). A permanent
        // the server can't type counts: the Blight link then refuses with its own reason.
        const Server_CardZone *table = payer->getZones().value(ZoneNames::TABLE, nullptr);
        if (!table) {
            return false;
        }
        for (const Server_Card *card : serverrules::permanentsOf(payer)) {
            const rules::CardFacts facts = serverrules::factsOf(library, card, true);
            if (!facts.typesKnown || facts.types.contains(QStringLiteral("Creature"))) {
                return true;
            }
        }
        return false;
    }
    if (part.kind == QLatin1String("ExileAnyGrave")) {
        // P3d1: the event card the trigger is about. Whether it is still in a graveyard is the ChangeZone link's to
        // judge (it refuses with its own reason); the rules side only offers this for an event that leaves it there.
        return true;
    }
    if (part.kind == QLatin1String("CollectEvidence")) {
        // t8-712 / CR 701.59b: any number of the payer's graveyard cards whose mana values total at least N.
        // @p alsoExiled is a card another part of the same cost exiles first, so it can't count. A card whose mana
        // value can't be read counts as enough: the pick link then refuses with its own reason.
        const Server_CardZone *grave = payer->getZones().value(ZoneNames::GRAVE, nullptr);
        if (!grave) {
            return false;
        }
        int total = 0;
        for (const Server_Card *card : grave->getCards()) {
            if (card == alsoExiled) {
                continue;
            }
            const rules::CardFacts facts = serverrules::factsOf(library, card, true);
            if (!facts.cmcKnown) {
                return true;
            }
            total += facts.cmc;
        }
        return total >= part.amount;
    }
    if (part.kind == QLatin1String("ExiledMoveToGrave")) {
        // t8-764: the cards the source exiled that are still in exile (a face-down one is left to the link's refusal).
        if (part.selector == QLatin1String("Card.ExiledWithSource")) {
            if (!sourcePermanent || !payer->getGame()) {
                return true; // the source is gone from view: the ChangeZone link judges and refuses with its reason
            }
            int recorded = 0;
            const auto exiled = serverrules::exiledWithHost(payer->getGame(), library, sourcePermanent);
            if (!exiled) {
                return true; // the link refuses with its reason
            }
            for (const Server_Card *card : *exiled) {
                const Server_CardZone *zone = card->getZone();
                recorded += zone && zone->getName() == QLatin1String(ZoneNames::EXILE) ? 1 : 0;
            }
            return recorded >= part.amount;
        }
        // P3d1: N face-up cards in the other players' exile (a face-down one can't be judged; the pick refuses it).
        const Server_Game *game = payer->getGame();
        int cards = 0;
        for (const Server_Player *other : game ? serverrules::livePlayers(game) : QList<Server_Player *>()) {
            const Server_CardZone *exile =
                other == payer ? nullptr : other->getZones().value(ZoneNames::EXILE, nullptr);
            cards += exile ? int(exile->getCards().size()) : 0;
        }
        return cards >= part.amount;
    }
    if (part.kind == QLatin1String("Draw")) {
        // t5b-cost-unless: `Draw<N/Player.Activator>` draws for the activator, the player who controls the unless
        // link (the caster), not the payer; every other form draws for the payer.
        const Server_Player *drawer = part.selector == QLatin1String("Player.Activator") ? caster : payer;
        const Server_CardZone *deck = drawer->getZones().value(ZoneNames::DECK, nullptr);
        return deck && deck->getCards().size() >= part.amount; // can't draw from a short library: not paid
    }
    if (rules::classifyCostPart(part).kind == rules::CostPartKind::Sacrifice &&
        (part.selector == QLatin1String("CARDNAME") || part.selector == QLatin1String("NICKNAME"))) {
        // G9b: the source itself, still on the payer's battlefield.
        const Server_CardZone *table = payer->getZones().value(ZoneNames::TABLE, nullptr);
        return sourcePermanent && table && table->getCards().contains(const_cast<Server_Card *>(sourcePermanent));
    }
    if (rules::classifyCostPart(part).kind == rules::CostPartKind::SubCounter) {
        // UNLESS-W24-6: the source's own counters. Without the source the link refuses with its own reason.
        if (!sourcePermanent) {
            return true;
        }
        const int id = sourcePermanent->counterIdForType(part.selector);
        return id >= 0 && sourcePermanent->getCounter(id) >= part.amount;
    }
    if (rules::classifyCostPart(part).kind == rules::CostPartKind::AddCounter) {
        const QString where = part.description.section(QLatin1Char('/'), 0, 0);
        if (where.isEmpty() || where == QLatin1String("CARDNAME")) {
            // On the source. Without it the link refuses with its own reason.
            return !sourcePermanent || sourcePermanent->counterIdForType(part.selector) >= 0;
        }
        // On another permanent of that type the payer picks: one that can hold the counter. A selector naming an
        // opponent's permanent (`Creature.OppCtrl`, Sheltering Ancient) reads every player's battlefield, with "you"
        // being the caster; otherwise only the payer's own.
        const rules::ValidSelector selector = rules::ValidSelector::parse(where);
        const bool anyController = where.contains(QLatin1String("OppCtrl"));
        QList<const Server_Player *> owners;
        if (anyController && payer->getGame()) {
            for (const Server_Player *each : serverrules::livePlayers(payer->getGame())) {
                owners.append(each);
            }
        } else {
            owners.append(payer);
        }
        for (const Server_Player *owner : owners) {
            const bool youControl = anyController ? owner == caster : true;
            for (const Server_Card *card : serverrules::permanentsOf(owner)) {
                if (card->counterIdForType(part.selector) < 0) {
                    continue;
                }
                const rules::Match m = selector.matches(
                    serverrules::factsOf(library, card, youControl, sourcePermanent && card == sourcePermanent));
                if (m != rules::Match::No) {
                    return true;
                }
            }
        }
        return false;
    }
    if (part.kind == QLatin1String("ExileFromStack") || part.kind == QLatin1String("FlipCoin")) {
        return true; // t8-319: the resolving spell is on the stack; a coin can always be flipped
    }
    if (part.kind == QLatin1String("ExileFromTop")) {
        // t8-319: the payer's library has to hold that many cards to exile.
        const Server_CardZone *library = payer->getZones().value(ZoneNames::DECK, nullptr);
        return library && library->getCards().size() >= part.amount;
    }
    if (part.kind == QLatin1String("GainControl")) {
        // t8-319: a permanent of the type on any battlefield the payer does not already control.
        if (!payer->getGame()) {
            return false;
        }
        const rules::ValidSelector selector = rules::ValidSelector::parse(part.selector);
        int matching = 0;
        for (const Server_Player *each : serverrules::livePlayers(payer->getGame())) {
            for (const Server_Card *card : serverrules::permanentsOf(each)) {
                if (selector.matches(serverrules::factsOf(library, card, each == payer,
                                                          sourcePermanent && card == sourcePermanent)) !=
                    rules::Match::No) {
                    ++matching;
                }
            }
        }
        return matching >= part.amount;
    }
    if (part.kind == QLatin1String("AddMana")) {
        return true; // t8-318: adding the mana is always possible; the payment link does it
    }
    if (rules::classifyCostPart(part).kind == rules::CostPartKind::Behold) {
        // t8-318: one matching card in the payer's hand or one matching permanent they control.
        const Server_CardZone *hand = payer->getZones().value(ZoneNames::HAND, nullptr);
        const Server_CardZone *table = payer->getZones().value(ZoneNames::TABLE, nullptr);
        if (!hand || !table) {
            return false;
        }
        QString type = part.selector;
        type.replace(QLatin1Char(';'), QLatin1Char(','));
        const rules::ValidSelector selector = rules::ValidSelector::parse(type);
        int matching = 0;
        for (const Server_Card *card : hand->getCards()) {
            matching += selector.matches(serverrules::factsOf(library, card, true)) != rules::Match::No ? 1 : 0;
        }
        for (const Server_Card *card : serverrules::permanentsOf(payer)) {
            const rules::Match m =
                selector.matches(serverrules::factsOf(library, card, true, sourcePermanent && card == sourcePermanent));
            matching += m != rules::Match::No ? 1 : 0;
        }
        return matching >= part.amount;
    }
    if (rules::definedCostSource(part.kind)) {
        return true; // t8-318 / t8-321: mana priced from a card (own, chosen, remembered, spell) is planned by the
                     // caller
    }
    if (rules::classifyCostPart(part).kind == rules::CostPartKind::Reveal) {
        // N cards of the type in the payer's hand, shown through the Reveal link.
        const Server_CardZone *hand = payer->getZones().value(ZoneNames::HAND, nullptr);
        if (!hand) {
            return false;
        }
        QString type = part.selector;
        type.replace(QLatin1Char(';'), QLatin1Char(','));
        const rules::ValidSelector selector = rules::ValidSelector::parse(type);
        int matching = 0;
        for (const Server_Card *card : hand->getCards()) {
            matching += selector.matches(serverrules::factsOf(library, card, true)) != rules::Match::No ? 1 : 0;
        }
        return matching >= part.amount;
    }
    if (rules::classifyCostPart(part).kind == rules::CostPartKind::TapType) {
        // N untapped permanents of the type the payer controls, tapped through the Tap link.
        if (part.selector == QLatin1String("Card.TriggeredCard") && triggerEvent && !triggerEvent->cardPtr()) {
            return false; // the permanent the trigger is about has left, so it can't be tapped (Charismatic Conqueror)
        }
        const Server_CardZone *table = payer->getZones().value(ZoneNames::TABLE, nullptr);
        if (!table) {
            return false;
        }
        QString type = part.selector;
        type.replace(QLatin1Char(';'), QLatin1Char(','));
        const rules::ValidSelector selector = rules::ValidSelector::parse(type);
        int matching = 0;
        for (const Server_Card *card : serverrules::permanentsOf(payer)) {
            if (card->getTapped()) {
                continue;
            }
            const rules::Match m =
                selector.matches(serverrules::factsOf(library, card, true, sourcePermanent && card == sourcePermanent));
            matching += m != rules::Match::No ? 1 : 0;
        }
        return matching >= part.amount;
    }
    if (rules::classifyCostPart(part).kind == rules::CostPartKind::ExileFromHand) {
        // t5b-cost-trigger: N cards of the type in the payer's hand, exiled by the ChangeZone link.
        const Server_CardZone *hand = payer->getZones().value(ZoneNames::HAND, nullptr);
        if (!hand) {
            return false;
        }
        QString type = part.selector;
        type.replace(QLatin1Char(';'), QLatin1Char(','));
        type = type == QLatin1String("All") ? QStringLiteral("Card") : type;
        const rules::ValidSelector selector = rules::ValidSelector::parse(type);
        int matching = 0;
        for (const Server_Card *card : hand->getCards()) {
            matching += selector.matches(serverrules::factsOf(library, card, true)) != rules::Match::No ? 1 : 0;
        }
        return matching >= part.amount;
    }
    if (part.kind == QLatin1String("PutCardToLibFromGrave") || part.kind == QLatin1String("PutCardToLibFromHand") ||
        part.kind == QLatin1String("PutCardToLibFromSameGrave")) {
        // t5b-cost-trigger: N graveyard cards of the type, put into the payer's library by the ChangeZone link.
        // t5b-cost-unless: the same from the payer's hand. t8-317: PutCardToLibFromSameGrave picks one graveyard,
        // any player's, so it is payable when some graveyard holds that many matching cards.
        const bool fromHand = part.kind == QLatin1String("PutCardToLibFromHand");
        const bool sameGrave = part.kind == QLatin1String("PutCardToLibFromSameGrave");
        QString type = part.description;
        type.replace(QLatin1Char(';'), QLatin1Char(','));
        const rules::ValidSelector selector = rules::ValidSelector::parse(type);
        const auto enough = [&](const Server_CardZone *zone) {
            if (!zone) {
                return false;
            }
            int matching = 0;
            for (const Server_Card *card : zone->getCards()) {
                rules::CardFacts facts = serverrules::factsOf(library, card, true);
                if (!fromHand) {
                    facts.ownerKnown = true;
                    facts.youOwn = true;
                }
                matching += selector.matches(facts) != rules::Match::No ? 1 : 0;
            }
            return matching >= part.amount;
        };
        if (sameGrave) {
            const Server_Game *game = payer->getGame();
            for (const Server_Player *other : game ? serverrules::livePlayers(game) : QList<Server_Player *>()) {
                if (enough(other->getZones().value(ZoneNames::GRAVE, nullptr))) {
                    return true;
                }
            }
            return false;
        }
        return enough(payer->getZones().value(fromHand ? ZoneNames::HAND : ZoneNames::GRAVE, nullptr));
    }
    if (part.kind == QLatin1String("RemoveAnyCounter")) {
        const QString where = part.description.section(QLatin1Char('/'), 0, 0);
        const bool namesSource = where == QLatin1String("CARDNAME") || where == QLatin1String("NICKNAME");
        if (!where.isEmpty() && !namesSource) {
            // t8-317: a permanent the payer controls that has a counter, picked by the ChooseCard link.
            const Server_CardZone *table = payer->getZones().value(ZoneNames::TABLE, nullptr);
            if (!table) {
                return false;
            }
            const rules::ValidSelector selector = rules::ValidSelector::parse(where);
            for (const Server_Card *card : serverrules::permanentsOf(payer)) {
                if (selector.matches(serverrules::factsOf(
                        library, card, true, sourcePermanent && card == sourcePermanent)) == rules::Match::No) {
                    continue;
                }
                for (const int count : card->getCounters()) {
                    if (count > 0) {
                        return true;
                    }
                }
            }
            return false;
        }
        // t5b-cost-trigger: the source's own counter, of the named type or any.
        if (!sourcePermanent) {
            return true; // the RemoveCounter link refuses with its own reason
        }
        if (part.selector == QLatin1String("Any")) {
            for (const int count : sourcePermanent->getCounters()) {
                if (count > 0) {
                    return true;
                }
            }
            return false;
        }
        const int id = sourcePermanent->counterIdForType(part.selector);
        return id >= 0 && sourcePermanent->getCounter(id) >= part.amount;
    }
    if (rules::classifyCostPart(part).kind == rules::CostPartKind::ReturnToHand ||
        rules::classifyCostPart(part).kind == rules::CostPartKind::ExileFromGrave ||
        rules::classifyCostPart(part).kind == rules::CostPartKind::Exile) {
        // UNLESS-W24-6: the payer picks N of their OWN permanents or graveyard cards; a card the server can't judge
        // counts, and the ChangeZone link then refuses with its own reason.
        const bool grave = rules::classifyCostPart(part).kind == rules::CostPartKind::ExileFromGrave;
        const Server_CardZone *own = payer->getZones().value(grave ? ZoneNames::GRAVE : ZoneNames::TABLE, nullptr);
        if (!own) {
            return false;
        }
        QString type = part.selector;
        type.replace(QLatin1Char(';'), QLatin1Char(','));
        const rules::ValidSelector pick = rules::ValidSelector::parse(type, {.allowX = true});
        int ours = 0;
        for (const Server_Card *card : own->getCards()) {
            if (!serverrules::exists(card)) {
                continue;
            }
            rules::CardFacts facts =
                serverrules::factsOf(library, card, true, sourcePermanent && card == sourcePermanent);
            if (grave) {
                facts.ownerKnown = true;
                facts.youOwn = true;
            }
            ours += pick.matches(facts) != rules::Match::No ? 1 : 0;
        }
        // graveCommitted: graveyard cards an earlier planned payment (an earlier Repeat pass) already exiles
        return ours - (grave ? graveCommitted : 0) >= part.amount;
    }
    const bool discard = rules::classifyCostPart(part).kind == rules::CostPartKind::Discard;
    const Server_CardZone *zone = payer->getZones().value(discard ? ZoneNames::HAND : ZoneNames::TABLE, nullptr);
    if (!zone) {
        return false;
    }
    const bool anyCard =
        discard && (part.selector == QLatin1String("Hand") || part.selector == QLatin1String("Random"));
    if (anyCard) {
        return !zone->getCards().isEmpty();
    }
    QString type = part.selector;
    type.replace(QLatin1Char(';'), QLatin1Char(',')); // L1c: `Sac<1/Artifact;Creature>`: either kind
    const rules::ValidSelector selector = rules::ValidSelector::parse(type);
    int matching = 0;
    for (const Server_Card *card : zone->getCards()) {
        if (!serverrules::exists(card)) {
            continue;
        }
        const rules::Match m =
            selector.matches(serverrules::factsOf(library, card, true, sourcePermanent && card == sourcePermanent));
        matching += m != rules::Match::No ? 1 : 0;
    }
    return matching >= part.amount;
}

/// t8-838: which of the two payments of a Forage cost the payer can make now: a Food to sacrifice, and three cards in
/// the graveyard to exile.
struct ForageOptions
{
    bool food = false;
    bool exileThree = false;
    [[nodiscard]] bool any() const
    {
        return food || exileThree;
    }
};

inline ForageOptions
forageOptionsOf(const rules::CardScriptLibrary &library, const Server_Player *payer, const Server_Card *sourcePermanent)
{
    rules::CostPart sacrifice;
    sacrifice.kind = QStringLiteral("Sac");
    sacrifice.selector = QStringLiteral("Food");
    sacrifice.amount = 1;
    sacrifice.amountText = QStringLiteral("1");
    rules::CostPart exile;
    exile.kind = QStringLiteral("ExileFromGrave");
    exile.selector = QStringLiteral("Card");
    exile.amount = 3;
    exile.amountText = QStringLiteral("3");
    ForageOptions options;
    options.food = unlessOnePartPayable(sacrifice, library, payer, payer, sourcePermanent);
    options.exileThree = unlessOnePartPayable(exile, library, payer, payer, sourcePermanent);
    return options;
}

/// G9c: every non-mana part of @p unless can be paid now, so a cost of several parts is paid whole or not at all. A
/// part whose amount worked out to zero pays nothing.
inline bool unlessPartPayable(const rules::UnlessSpec &unless,
                              const rules::CardScriptLibrary &library,
                              const Server_Player *payer,
                              const Server_Player *caster,
                              const Server_Card *sourcePermanent,
                              const TriggerEventRecord *triggerEvent = nullptr,
                              int plannedEnergy = 0,
                              int graveCommitted = 0)
{
    // A dying card the cost exiles itself (`ExileAnyGrave<1/Card.TriggeredNewCard>`) is gone before a CollectEvidence
    // pick. By then the card has moved, so the event's new card (not cardPtr(), which is null after the move) is it.
    const Server_Card *alsoExiled = nullptr;
    for (const rules::CostPart &each : unless.allParts()) {
        if (each.kind == QLatin1String("ExileAnyGrave") && triggerEvent) {
            alsoExiled = triggerEvent->newCardPtr();
        }
    }
    for (rules::CostPart each : unless.allParts()) {
        if (each.kind == QLatin1String("Forage")) {
            if (!forageOptionsOf(library, payer, sourcePermanent).any()) {
                return false;
            }
            continue;
        }
        if (each.kind == QLatin1String("GainControl") && !unless.perCounter.isEmpty()) {
            each.amount *= qMax(0, unless.repeatPayments); // t8-319: one distinct permanent per age counter
        }
        if (each.amount >= 1 && !unlessOnePartPayable(each, library, payer, caster, sourcePermanent, triggerEvent,
                                                      alsoExiled, plannedEnergy, graveCommitted)) {
            return false;
        }
    }
    return true;
}

/// G9c: the largest amount of the variable @p part the payer can pay now, found by halving (payability only falls as
/// the amount grows). Zero when even one can't be paid.
inline int unlessPartCapacity(rules::CostPart part,
                              const rules::CardScriptLibrary &library,
                              const Server_Player *payer,
                              const Server_Player *caster,
                              const Server_Card *sourcePermanent,
                              const TriggerEventRecord *triggerEvent = nullptr,
                              int plannedEnergy = 0)
{
    int low = 0;
    int high = 4096;
    while (low < high) {
        const int middle = (low + high + 1) / 2;
        part.amount = middle;
        if (unlessOnePartPayable(part, library, payer, caster, sourcePermanent, triggerEvent, nullptr, plannedEnergy)) {
            low = middle;
        } else {
            high = middle - 1;
        }
    }
    return low;
}

#endif
