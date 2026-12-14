// Enters-as-a-copy (ETB-COPY): see server_enter_copy.h.

#include "server_enter_copy.h"

#include "../server.h"
#include "../server_room.h"
#include "effect_handler.h"
#include "effect_support.h"
#include "resolve_pause.h"
#include "server_card.h"
#include "server_card_effects.h"
#include "server_cardzone.h"
#include "server_etb_counters.h"
#include "server_game.h"
#include "server_gap_recorder.h"
#include "server_life_statics.h"
#include "server_mutators.h"
#include "server_player.h"
#include "server_prompt.h"
#include "server_rules_support.h"
#include "server_saga.h"

#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_closed.pb.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/choose_spec.h>
#include <libcockatrice/rules/copy_spec.h>
#include <libcockatrice/rules/etb_counter.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/valid_selector.h>
#include <libcockatrice/utility/zone_names.h>

namespace
{

QString keyOf(const Server_Card *card)
{
    return QStringLiteral("c%1").arg(card->getId());
}

void refuse(Server_Game *game,
            Server_Player *controller,
            const Server_Card *card,
            const QString &reason,
            GameEventStorage &ges,
            const QString &what = QStringLiteral("enters as a copy"))
{
    gaplog::recordGap(game, QStringLiteral("pick:enter-choice-manual"), card->getName(), {}, {}, QStringLiteral("%1: %2").arg(what, reason),
                      QStringLiteral("enter-copy")); // GAP-LOG-2
    Event_GameLogNotice notice;
    notice.set_notice_type(Event_GameLogNotice::RESOLVE_REFUSED);
    notice.set_card_id(card->getId());
    notice.set_card_name(card->getName().toStdString());
    notice.set_zone_name(ZoneNames::TABLE);
    notice.set_reason(QStringLiteral("%1 by hand: %2").arg(what, reason).toStdString());
    ges.enqueueGameEvent(notice, controller->getPlayerId());
}

/// The permanents @p entering could become a copy of, and whether some permanent the choice allows is one the server
/// can't copy.
QList<Server_Card *> candidatesFor(Server_Game *game,
                                   const rules::CardScriptLibrary &library,
                                   const rules::EtbCopySpec &spec,
                                   Server_Player *controller,
                                   Server_Card *entering,
                                   bool &blocked)
{
    QList<Server_Card *> candidates;
    blocked = false;
    const QSet<const Server_Card *> batch = enteringWith(game, entering); // CR 614.12: not on the battlefield yet
    for (Server_Player *player : serverrules::livePlayers(game)) {
        const bool grave = spec.clone.choiceZone == QLatin1String("Graveyard");
        const Server_CardZone *table = player->getZones().value(grave ? ZoneNames::GRAVE : ZoneNames::TABLE);
        for (Server_Card *card : table ? table->getCards() : QList<Server_Card *>()) {
            if (batch.contains(card)) {
                continue;
            }
            rules::CardFacts facts = serverrules::factsOf(library, card, player == controller, card == entering);
            if (grave) {
                facts.ownerKnown = true;
                facts.youOwn = player == controller;
                facts.offBattlefield = true;
            }
            if (spec.clone.choicesSelector.matches(facts) != rules::Match::Yes) {
                continue;
            }
            // A card in a graveyard is always its plain printed self; it only needs a script to be copied.
            const rules::CardFace *graveFace = grave ? serverrules::faceOf(library, card) : nullptr;
            const bool copyable = grave ? (!card->getFaceDown() && card->getCopyOf().isEmpty() && graveFace &&
                                           graveFace->copyFaceFrom.isEmpty() && card->getTokenScript().isEmpty())
                                        : effecthandlers::copyBlockReason(library, card).isEmpty();
            if (copyable) {
                candidates.append(card);
            } else {
                blocked = true;
            }
        }
    }
    return candidates;
}

/// An as-it-enters question about @p card for @p controller, still without its options.
PendingResolve questionFor(const Server_Player *controller, const Server_Card *card)
{
    PendingResolve pending;
    pending.casterId = controller->getPlayerId();
    pending.responderId = controller->getPlayerId();
    pending.cardId = card->getId();
    pending.cardName = card->getName();
    pending.enterCopy = true;
    return pending;
}

/// "As it enters, choose a type / color" (PROMPT-S4b): the question for @p card. A list of one is applied at once.
std::optional<PendingResolve> enterChoiceQuestion(Server_Game *game,
                                                  const rules::CardScriptLibrary &library,
                                                  const rules::EtbChooseSpec &spec,
                                                  Server_Player *controller,
                                                  Server_Card *card,
                                                  GameEventStorage &ges)
{
    const QString what = QStringLiteral("enters with a choice");
    if (!spec.isReadable()) {
        refuse(game, controller, card, spec.unsupported.join(QStringLiteral(", ")), ges, what);
        return std::nullopt;
    }
    const QStringList creatureTypes = library.creatureTypes();
    const rules::ChooseSpec choose = rules::ChooseSpec::parse(spec.link, &creatureTypes);
    if (!choose.reasons.isEmpty()) {
        refuse(game, controller, card, choose.reasons.join(QStringLiteral(", ")), ges, what);
        return std::nullopt;
    }
    const bool isColor = choose.kind == rules::ChooseSpec::Color;
    if (choose.options.size() == 1) { // nothing to ask
        ResolveRecord record;
        record.noSpell = true;
        record.spellName = QStringLiteral("Enters with a choice");
        record.casterPlayerId = controller->getPlayerId();
        effecthandlers::applyChoice(card, controller, isColor, choose.options.first(), ges, record.steps);
        game->pushResolveRecord(record);
        card->setEtbReplacementApplied(true);
        return std::nullopt;
    }
    PendingResolve pending = questionFor(controller, card);
    pending.enterChoice = true;
    pending.spec.kind = PromptSpec::PickMode;
    pending.spec.min = 1;
    pending.spec.max = 1;
    pending.spec.text = isColor ? QStringLiteral("Choose a color for %1").arg(card->getName())
                                : QStringLiteral("Choose a type for %1").arg(card->getName());
    for (const QString &option : choose.options) {
        PromptOption o;
        o.key = option;
        o.label = option;
        pending.spec.options.append(o);
    }
    return pending;
}

/// Applies the answer to an enters-with-a-choice prompt; the card keeps no choice when the player declined.
Response::ResponseCode answerEnterChoice(Server_Game *game,
                                         const rules::CardScriptLibrary *library,
                                         Server_Player *controller,
                                         Server_Card *card,
                                         const rules::CardFace *face,
                                         const QStringList &keys,
                                         GameEventStorage &ges)
{
    const rules::EtbChooseSpec spec = rules::EtbChooseSpec::parse(*face);
    const QStringList creatureTypes = library->creatureTypes();
    const rules::ChooseSpec choose = rules::ChooseSpec::parse(spec.link, &creatureTypes);
    if (!spec.isReadable() || !choose.reasons.isEmpty() ||
        (!keys.isEmpty() && !choose.options.contains(keys.first()))) {
        game->closePrompt(Event_PromptClosed::STALE, QStringLiteral("the choice is no longer on offer"), ges);
        return Response::RespContextError;
    }
    game->closePrompt(Event_PromptClosed::ANSWERED, QString(), ges);
    if (!keys.isEmpty()) {
        ResolveRecord record;
        record.noSpell = true;
        record.spellName = QStringLiteral("Enters with a choice");
        record.casterPlayerId = controller->getPlayerId();
        effecthandlers::applyChoice(card, controller, choose.kind == rules::ChooseSpec::Color, keys.first(), ges,
                                    record.steps);
        game->pushResolveRecord(record);
    }
    card->setEtbReplacementApplied(true);
    game->openDeferredEnterPrompt(ges);
    return Response::RespOk;
}

/// The face's first readable `K:Devour` keyword; @p unreadable gets the reason for one the server can't read, and
/// @p several is set when the face has more than one.
rules::EtbDevour devourOf(const rules::CardFace &face, QString &unreadable, bool &several)
{
    rules::EtbDevour found;
    several = false;
    for (const QString &keyword : face.keywords) {
        const rules::EtbDevour devour = rules::EtbDevour::parse(keyword);
        if (!devour.unsupported.isEmpty()) {
            unreadable = devour.unsupported.join(QStringLiteral(", "));
        } else if (devour.isValid()) {
            several = several || found.isValid();
            if (!found.isValid()) {
                found = devour;
            }
        }
    }
    return found;
}

/// The permanents @p entering's controller may sacrifice to its Devour keyword: not one entering with it (CR 614.13a).
QList<Server_Card *> devourCandidates(const Server_Game *game,
                                      const rules::CardScriptLibrary &library,
                                      const rules::EtbDevour &devour,
                                      Server_Player *controller,
                                      Server_Card *entering)
{
    QList<Server_Card *> candidates;
    const rules::ValidSelector selector = rules::ValidSelector::parse(devour.selector);
    const QSet<const Server_Card *> batch = enteringWith(game, entering);
    const Server_CardZone *table = controller->getZones().value(ZoneNames::TABLE);
    for (Server_Card *card : table ? table->getCards() : QList<Server_Card *>()) {
        // PHASING: phased-out permanents can't be devoured.
        if (batch.contains(card) || card->isOfferedTrigger() || !serverrules::exists(card)) {
            continue;
        }
        const rules::CardFacts facts = serverrules::factsOf(library, card, true, false);
        const rules::Match m = selector.matches(facts);
        if (m == rules::Match::Yes || (m == rules::Match::Unknown && facts.typesKnown)) {
            candidates.append(card);
        }
    }
    return candidates;
}

/// DEVOUR: the question which permanents to sacrifice as @p card enters; none when there is nothing to sacrifice.
std::optional<PendingResolve> enterDevourQuestion(Server_Game *game,
                                                  const rules::CardScriptLibrary &library,
                                                  const rules::EtbDevour &devour,
                                                  Server_Player *controller,
                                                  Server_Card *card)
{
    const QList<Server_Card *> candidates = devourCandidates(game, library, devour, controller, card);
    if (candidates.isEmpty()) {
        card->setEtbReplacementApplied(true); // nothing to sacrifice: it enters without counters
        return std::nullopt;
    }
    PendingResolve pending = questionFor(controller, card);
    pending.enterDevour = true;
    pending.spec.kind = PromptSpec::PickCards;
    pending.spec.min = 0;
    pending.spec.max = candidates.size();
    pending.spec.text = QStringLiteral("Sacrifice any number of permanents to devour %1 for %2 (%3 +1/+1 counter(s) each)")
                            .arg(devour.perCreature)
                            .arg(card->getName())
                            .arg(devour.perCreature);
    for (const Server_Card *candidate : candidates) {
        PromptOption o;
        o.key = keyOf(candidate);
        o.label = candidate->getName();
        o.playerId = controller->getPlayerId();
        o.zoneName = ZoneNames::TABLE;
        o.cardId = candidate->getId();
        pending.spec.options.append(o);
    }
    return pending;
}

/// Applies the answer to a devour prompt: sacrifices the chosen permanents and puts N counters per one that went.
Response::ResponseCode answerEnterDevour(Server_Game *game,
                                         const rules::CardScriptLibrary *library,
                                         Server_Player *controller,
                                         Server_Card *card,
                                         const rules::CardFace *face,
                                         const QStringList &keys,
                                         GameEventStorage &ges)
{
    QString unreadable;
    bool several = false;
    const rules::EtbDevour devour = devourOf(*face, unreadable, several);
    QList<Server_Card *> chosen;
    bool stale = !devour.isValid();
    if (!stale) {
        const QList<Server_Card *> candidates = devourCandidates(game, *library, devour, controller, card);
        for (const QString &key : keys) {
            Server_Card *match = nullptr;
            for (Server_Card *candidate : candidates) {
                if (keyOf(candidate) == key) {
                    match = candidate;
                }
            }
            stale = stale || !match;
            if (match) {
                chosen.append(match);
            }
        }
    }
    if (stale) {
        game->closePrompt(Event_PromptClosed::STALE, QStringLiteral("a chosen permanent can no longer be sacrificed"), ges);
        return Response::RespContextError;
    }
    game->closePrompt(Event_PromptClosed::ANSWERED, QString(), ges);
    card->setEtbReplacementApplied(true);
    bool recorded = false;
    if (!chosen.isEmpty()) {
        ResolveRecord record;
        record.noSpell = true;
        record.spellName = QStringLiteral("Devour");
        record.casterPlayerId = controller->getPlayerId();
        QList<QPair<Server_Player *, Server_Card *>> leaving;
        for (Server_Card *c : chosen) {
            game->noteSacrificed(c, controller->getPlayerId()); // before the move, while it is what it was
            leaving.append({controller, c});
        }
        const auto moves = creaturedamage::moveZeroToughness(game, *library, leaving, record, ges, controller->getPlayerId());
        int devoured = 0;
        for (const auto &move : moves) {
            if (move.moved) {
                ++devoured;
            } else {
                refuse(game, controller, card, QStringLiteral("%1 stays: %2").arg(move.name, move.reason), ges,
                       QStringLiteral("sacrificing"));
            }
        }
        Server_CardZone *table = controller->getZones().value(ZoneNames::TABLE);
        const QString type = QStringLiteral("+1/+1");
        const int amount =
            effectsupport::replacedCounterCount(*library, serverrules::livePlayers(game), card, controller, type,
                                                devoured * devour.perCreature, controller, enteringWith(game, card));
        if (amount > 0 && table) {
            ResolveUndoStep step;
            step.kind = ResolveUndoStep::CardCounter;
            step.playerId = controller->getPlayerId();
            const int before = card->getCounter(card->counterIdForType(type));
            if (mutators::setCardCounterByType(ges, controller->getPlayerId(), table, card, type, before + amount, &step)) {
                record.steps.append(step);
            }
        }
        if (!record.steps.isEmpty()) {
            game->pushResolveRecord(record);
            recorded = true;
        }
    }
    // What the sacrifices trigger. The card itself goes on entering from the queue, with its held Entered event.
    QList<QPair<int, int>> offers;
    game->offerTriggers(ges, &offers);
    if (recorded) {
        game->addOffersToLastResolve(offers);
    }
    game->openDeferredEnterPrompt(ges);
    return Response::RespOk;
}

/// What @p card asks as it enters, by its script; none when it asks nothing, when there is nothing to choose, or when
/// the server can't ask (a notice then says so).
std::optional<PendingResolve> enterQuestion(Server_Game *game,
                                            const rules::CardScriptLibrary &library,
                                            Server_Player *controller,
                                            Server_Card *card,
                                            GameEventStorage &ges)
{
    const rules::CardFace *face = serverrules::faceOf(library, card);
    if (!face) {
        return std::nullopt;
    }
    QString devourUnreadable;
    bool devourSeveral = false;
    const rules::EtbDevour devour = devourOf(*face, devourUnreadable, devourSeveral);
    if (devour.isValid() || !devourUnreadable.isEmpty()) {
        if (rules::checkSupport(*face).etbVetoed) {
            return std::nullopt;
        }
        if (!devour.isValid() || devourSeveral) {
            refuse(game, controller, card,
                   devourSeveral ? QStringLiteral("more than one Devour keyword") : devourUnreadable, ges,
                   QStringLiteral("devours"));
            return std::nullopt;
        }
        return enterDevourQuestion(game, library, devour, controller, card);
    }
    const rules::EtbCopySpec spec = rules::EtbCopySpec::parse(*face);
    if (!spec.present) {
        // The other enters replacement the server reads: a creature type or color chosen as it enters.
        const rules::EtbChooseSpec choose = rules::EtbChooseSpec::parse(*face);
        if (choose.present && !rules::checkSupport(*face).etbVetoed) {
            return enterChoiceQuestion(game, library, choose, controller, card, ges);
        }
        return std::nullopt;
    }
    if (rules::checkSupport(*face).etbVetoed) {
        return std::nullopt;
    }
    if (!spec.isReadable()) {
        refuse(game, controller, card, spec.unsupported.join(QStringLiteral(", ")), ges);
        return std::nullopt;
    }
    bool blocked = false;
    const QList<Server_Card *> candidates = candidatesFor(game, library, spec, controller, card, blocked);
    const bool grave = spec.clone.choiceZone == QLatin1String("Graveyard");
    if (candidates.isEmpty()) {
        if (blocked) {
            refuse(game, controller, card,
                   grave ? QStringLiteral("the server can't copy what is in a graveyard")
                         : QStringLiteral("the server can't copy what is on the battlefield"),
                   ges);
        } else {
            card->setEtbReplacementApplied(true); // nothing to copy: it stays what it is
        }
        return std::nullopt;
    }
    PendingResolve pending = questionFor(controller, card);
    pending.spec.kind = PromptSpec::PickCards;
    pending.spec.min = spec.optional ? 0 : 1;
    pending.spec.max = 1;
    pending.spec.text =
        grave ? QStringLiteral("Choose a card in a graveyard for %1 to enter as a copy of").arg(card->getName())
              : QStringLiteral("Choose a permanent for %1 to enter as a copy of").arg(card->getName());
    for (const Server_Card *candidate : candidates) {
        PromptOption o;
        o.key = keyOf(candidate);
        o.label = candidate->getName();
        o.playerId = candidate->getZone()->getPlayer()->getPlayerId();
        o.zoneName = candidate->getZone()->getName();
        o.cardId = candidate->getId();
        pending.spec.options.append(o);
    }
    return pending;
}

} // namespace

void offerEnterCopies(Server_Game *game, GameEventStorage &ges)
{
    const rules::CardScriptLibrary *library =
        game->getAutomateCardEffects() ? game->getRoom()->getServer()->getCardScriptLibrary() : nullptr;
    if (!library) {
        return;
    }
    for (const QPointer<QObject> &enteredCard : game->enteredCards()) {
        auto *card = qobject_cast<Server_Card *>(enteredCard.data());
        Server_CardZone *table = card ? card->getZone() : nullptr;
        auto *controller = table ? qobject_cast<Server_Player *>(table->getPlayer()) : nullptr;
        if (!controller || controller->getConceded() || table->getName() != QLatin1String(ZoneNames::TABLE) ||
            card->getFaceDown() || card->isOfferedTrigger() || card->getEtbReplacementApplied()) {
            continue;
        }
        if (enterQuestion(game, *library, controller, card, ges)) {
            game->getEnterPrompts().hold(game, card); // asked, for the board as it is then, when its turn comes
        }
    }
}

void enterTapped(Server_Player *controller, Server_Card *card, GameEventStorage &ges)
{
    if (card->getTapped()) {
        return;
    }
    mutators::setCardTapped(controller, ges, card, true, false);
    Event_GameLogNotice notice;
    notice.set_notice_type(Event_GameLogNotice::ENTERED_TAPPED);
    notice.set_card_id(card->getId());
    notice.set_card_name(card->getName().toStdString());
    notice.set_zone_name(ZoneNames::TABLE);
    ges.enqueueGameEvent(notice, controller->getPlayerId());
}

Server_Card *EnterPromptQueue::presentCard(const Server_Game *game, const Entry &entry)
{
    auto *card = qobject_cast<Server_Card *>(entry.event.subject.data());
    Server_CardZone *zone = card ? card->getZone() : nullptr;
    auto *controller = zone ? qobject_cast<Server_Player *>(zone->getPlayer()) : nullptr;
    const bool here = controller && !controller->getConceded() &&
                      game->getPlayers().value(controller->getPlayerId(), nullptr) == controller &&
                      zone->getName() == QLatin1String(ZoneNames::TABLE) && zone->getCards().contains(card) &&
                      card->getZoneChanges() == entry.event.subjectZoneChanges;
    return here ? card : nullptr;
}

int EnterPromptQueue::indexOfPrompt(int promptId) const
{
    for (int i = 0; i < entries.size(); ++i) {
        if (entries[i].promptId != 0 && entries[i].promptId == promptId) {
            return i;
        }
    }
    return -1;
}

Server_Card *EnterPromptQueue::cardOf(const Server_Game *game, const PendingResolve &pending) const
{
    const int index = indexOfPrompt(pending.promptId);
    Server_Card *card = index >= 0 ? presentCard(game, entries[index]) : nullptr;
    // Under another player's control by now: the question was its old controller's.
    return card && card->getZone()->getPlayer()->getPlayerId() == pending.casterId ? card : nullptr;
}

void EnterPromptQueue::hold(Server_Game *game, Server_Card *card, const std::optional<PendingResolve> &tapQuestion)
{
    const QSet<const Server_Card *> together = enteringWith(game, card);
    const std::optional<TriggerEvent> event = game->takeEnteredEvent(card);
    if (!event) {
        return;
    }
    Entry entry;
    entry.event = *event;
    entry.event.enterHeld = true;
    entry.tapQuestion = tapQuestion;
    entry.originRecord = game->getCommandResolveDepth();
    entry.batch = finishingBatch;
    for (const Entry &other : entries) {
        const auto *waiting = qobject_cast<const Server_Card *>(other.event.subject.data());
        if (entry.batch == 0 && waiting && together.contains(waiting)) {
            entry.batch = other.batch;
        }
    }
    if (entry.batch == 0) {
        entry.batch = ++lastBatch;
    }
    entries.append(entry);
}

void EnterPromptQueue::closed(Server_Game *game, const PendingResolve &pending, bool answered, GameEventStorage &ges)
{
    const int index = indexOfPrompt(pending.promptId);
    if (index < 0) {
        return;
    }
    entries[index].promptId = 0;
    entries[index].settled = true;
    entries[index].recordsAtAnswer = game->getResolveDepth();
    Server_Card *card = answered ? nullptr : presentCard(game, entries[index]);
    auto *controller = card ? qobject_cast<Server_Player *>(card->getZone()->getPlayer()) : nullptr;
    if (!controller) {
        return;
    }
    if (!pending.enterCopy) {
        enterTapped(controller, card, ges); // the life is not paid, nothing is revealed
    } else if (pending.spec.min == 0) {
        card->setEtbReplacementApplied(true); // "you may": declined
    } else {
        refuse(game, controller, card, QStringLiteral("the question was not answered"), ges,
               pending.enterChoice ? QStringLiteral("enters with a choice") : QStringLiteral("enters as a copy"));
    }
}

void EnterPromptQueue::dropUndone(const Server_Game *game)
{
    entries.removeIf([game](const Entry &entry) { return !presentCard(game, entry); });
}

int EnterPromptQueue::nextToAsk(const Server_Game *game) const
{
    // An active player who has just left still has a seat to count from (CR 800.4m).
    const QList<int> seats =
        game->getSeatOrder().contains(game->getActivePlayer()) ? game->getSeatOrder() : game->getSeatHistory();
    const int active = int(seats.indexOf(game->getActivePlayer()));
    const auto rankOf = [&](const Entry &entry) {
        const Server_Card *card = presentCard(game, entry);
        const int seat = card ? int(seats.indexOf(card->getZone()->getPlayer()->getPlayerId())) : -1;
        if (seat < 0 || active < 0) {
            return 0;
        }
        const int count = int(seats.size());
        return ((game->isTurnOrderReversed() ? active - seat : seat - active) + count) % count;
    };
    int best = -1;
    for (int i = 0; i < entries.size(); ++i) {
        if (best < 0 || entries[i].batch < entries[best].batch ||
            (entries[i].batch == entries[best].batch && rankOf(entries[i]) < rankOf(entries[best]))) {
            best = i;
        }
    }
    return best;
}

void EnterPromptQueue::ask(Server_Game *game, Entry &entry, GameEventStorage &ges)
{
    entry.settled = true;
    entry.recordsAtAnswer = game->getResolveDepth();
    const rules::CardScriptLibrary *library =
        game->getAutomateCardEffects() ? game->getRoom()->getServer()->getCardScriptLibrary() : nullptr;
    Server_Card *card = presentCard(game, entry);
    auto *controller = card ? qobject_cast<Server_Player *>(card->getZone()->getPlayer()) : nullptr;
    if (!library || !controller) {
        return;
    }
    std::optional<PendingResolve> question = entry.tapQuestion;
    if (!question) {
        if (!card->getFaceDown()) {
            question = enterQuestion(game, *library, controller, card, ges);
        }
        if (!question) {
            return; // the board has changed: nothing to choose any more
        }
    } else if (card->getTapped() || controller->getPlayerId() != question->casterId) {
        return; // tapped already, or another player's by now
    } else if (question->enterTapUnlessReveal) {
        // Cards that have left the hand since can't be revealed; with none left it enters tapped.
        Server_CardZone *hand = controller->getZones().value(ZoneNames::HAND);
        QList<PromptOption> &options = question->spec.options;
        for (int i = int(options.size()) - 1; i >= 0; --i) {
            if (options[i].key.startsWith(QLatin1String("reveal:")) &&
                (!hand || !hand->getCard(options[i].key.mid(7).toInt()))) {
                options.removeAt(i);
            }
        }
        if (options.size() < 2) {
            enterTapped(controller, card, ges);
            return;
        }
    } else if (serverrules::payableLife(controller) < question->enterTapUnlessLife) {
        enterTapped(controller, card, ges); // an earlier answer took the life (rule 119.4)
        return;
    }
    question->promptId = game->newPromptId();
    question->deadline = game->promptDeadline();
    entry.settled = false;
    entry.promptId = question->promptId;
    game->openPrompt(*question, ges);
}

void EnterPromptQueue::finishEntry(Server_Game *game, const Entry &entry, GameEventStorage &ges)
{
    // The running command's own events are put aside: they are offered when that command is done.
    const QList<TriggerEvent> commandEvents = game->takeTriggerEvents();
    game->setTriggerEvents({entry.event});
    const bool recorded = game->getResolveDepth() > entry.recordsAtAnswer; // the answer made a record of its own
    QList<QPair<int, int>> offers;
    QList<ResolveUndoStep> steps;
    finishingBatch = entry.batch;
    if (Server_Card *card = presentCard(game, entry)) {
        std::optional<SagaLoreWatch> ownWatch;
        if (!game->getSagaLoreWatchOpen()) {
            ownWatch.emplace(game);
        }
        const QMap<int, int> countersBefore = card->getCounters();
        game->applyEnterReplacements(ges); // may find the next question of the same card, which then waits again
        game->refreshEnteredFacts(ges);
        offerSagaEntry(game, game->enteredCards(), ges, &offers);
        const QMap<int, int> countersAfter = card->getCounters();
        for (auto it = countersAfter.cbegin(); it != countersAfter.cend(); ++it) {
            const int added = it.value() - countersBefore.value(it.key(), 0);
            if (added != 0) {
                ResolveUndoStep step;
                step.kind = ResolveUndoStep::CardCounter;
                step.playerId = card->getZone()->getPlayer()->getPlayerId();
                step.cardId = card->getId();
                step.counterId = it.key();
                step.counterType = card->getCounterType(it.key());
                step.delta = added;
                steps.append(step);
            }
        }
        ::offerTriggers(game, game->takeTriggerEvents(), ges, &offers);
        if (ownWatch) {
            ownWatch->offerChapters(ges, &offers);
        }
    } else {
        ::offerTriggers(game, game->takeTriggerEvents(), ges, &offers); // it has left, but it did enter
    }
    finishingBatch = 0;
    game->setTriggerEvents(commandEvents);
    // One undo takes back the answer and what came of it; an answer without a record of its own goes with the resolve
    // that put the card there.
    if (recorded) {
        game->addToResolve(game->getResolveDepth(), offers, steps);
    } else {
        game->addToResolve(entry.originRecord, offers, {});
    }
}

void EnterPromptQueue::advance(Server_Game *game, GameEventStorage &ges)
{
    if (advancing) {
        return; // the loop below goes on
    }
    advancing = true;
    while (true) {
        const PendingResolve *open = game->getPendingResolve();
        if (open && (open->enterCopy || open->enterTapUnlessLife > 0 || open->enterTapUnlessReveal) &&
            !cardOf(game, *open)) {
            game->closePrompt(Event_PromptClosed::CANCELLED, {}, ges); // its card has left or was taken back
            open = nullptr;
        }
        if (open && resolvepause::isPaused(game)) {
            break; // no trigger is put on the stack in the middle of a resolve
        }
        int done = -1;
        for (int i = 0; i < entries.size() && done < 0; ++i) {
            Entry &entry = entries[i];
            if (entry.promptId != 0 && (!open || open->promptId != entry.promptId)) {
                entry.promptId = 0; // another question took its place: it waits again
            }
            if (!entry.settled && !presentCard(game, entry)) {
                entry.settled = true;
                entry.recordsAtAnswer = game->getResolveDepth();
            }
            done = entry.settled ? i : -1;
        }
        if (done >= 0) {
            finishEntry(game, entries.takeAt(done), ges);
            continue;
        }
        if (open || entries.isEmpty()) {
            break;
        }
        ask(game, entries[nextToAsk(game)], ges);
    }
    advancing = false;
}

Response::ResponseCode answerEnterCopy(Server_Game *game,
                                       const PendingResolve &pending,
                                       const QStringList &keys,
                                       GameEventStorage &ges)
{
    const rules::CardScriptLibrary *library = game->getRoom()->getServer()->getCardScriptLibrary();
    auto *controller = qobject_cast<Server_Player *>(game->getPlayers().value(pending.casterId, nullptr));
    Server_Card *card = game->getEnterPrompts().cardOf(game, pending);
    const rules::CardFace *face = card && library ? serverrules::faceOf(*library, card) : nullptr;
    if (!card || !controller || !face || card->getFaceDown()) {
        game->closePrompt(Event_PromptClosed::STALE, QStringLiteral("the card is no longer on the battlefield"), ges);
        return Response::RespContextError;
    }
    if (pending.enterChoice) {
        return answerEnterChoice(game, library, controller, card, face, keys, ges);
    }
    if (pending.enterDevour) {
        return answerEnterDevour(game, library, controller, card, face, keys, ges);
    }
    const rules::EtbCopySpec spec = rules::EtbCopySpec::parse(*face);
    if (!spec.present || !spec.isReadable()) {
        game->closePrompt(Event_PromptClosed::STALE, QStringLiteral("the card no longer enters as a copy"), ges);
        return Response::RespContextError;
    }
    Server_Card *chosen = nullptr;
    if (!keys.isEmpty()) {
        bool blocked = false;
        for (Server_Card *candidate : candidatesFor(game, *library, spec, controller, card, blocked)) {
            if (keyOf(candidate) == keys.first()) {
                chosen = candidate;
            }
        }
        if (!chosen) {
            game->closePrompt(Event_PromptClosed::STALE, QStringLiteral("the chosen permanent can no longer be copied"), ges);
            return Response::RespContextError;
        }
    }
    game->closePrompt(Event_PromptClosed::ANSWERED, QString(), ges);
    if (chosen) {
        ResolveRecord record;
        record.noSpell = true;
        record.spellName = QStringLiteral("Enters as a copy");
        record.casterPlayerId = controller->getPlayerId();
        effecthandlers::applyCloneCopy(card, controller, chosen->getName(), ges, record.steps, &spec.clone);
        if (spec.clone.intoPlayTapped && !card->getTapped()) {
            // `IntoPlayTapped$ True`: it enters tapped as the copy. The TapUntap handler undoes the step; entering
            // tapped is not a "becomes tapped" event.
            ResolveUndoStep tapStep;
            tapStep.kind = ResolveUndoStep::Handler;
            tapStep.handler = QStringLiteral("TapUntap");
            tapStep.playerId = controller->getPlayerId();
            if (mutators::setCardTapped(controller, ges, card, true, false, &tapStep)) {
                record.steps.append(tapStep);
            }
        }
        game->pushResolveRecord(record);
    }
    card->setEtbReplacementApplied(true);
    game->openDeferredEnterPrompt(ges); // it goes on entering as what it is now
    return Response::RespOk;
}
