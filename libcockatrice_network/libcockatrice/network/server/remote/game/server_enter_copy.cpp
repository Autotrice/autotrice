// Enters-as-a-copy (ETB-COPY): see server_enter_copy.h.

#include "server_enter_copy.h"
#include "server_gap_recorder.h"

#include "../server.h"
#include "../server_room.h"
#include "effect_handler.h"
#include "effect_support.h"
#include "server_mutators.h"
#include "server_card.h"
#include "server_card_effects.h"
#include "server_cardzone.h"
#include "server_etb_counters.h"
#include "server_game.h"
#include "server_player.h"
#include "server_prompt.h"
#include "server_rules_support.h"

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

/// "As it enters, choose a type / color" (PROMPT-S4b): asks, or applies a list of one, for @p card. Returns true when a
/// prompt is now open.
bool offerEnterChoice(Server_Game *game,
                      const rules::CardScriptLibrary &library,
                      const rules::EtbChooseSpec &spec,
                      Server_Player *controller,
                      Server_Card *card,
                      bool asked,
                      GameEventStorage &ges)
{
    const QString what = QStringLiteral("enters with a choice");
    if (!spec.isReadable()) {
        refuse(game, controller, card, spec.unsupported.join(QStringLiteral(", ")), ges, what);
        return false;
    }
    const QStringList creatureTypes = library.creatureTypes();
    const rules::ChooseSpec choose = rules::ChooseSpec::parse(spec.link, &creatureTypes);
    if (!choose.reasons.isEmpty()) {
        refuse(game, controller, card, choose.reasons.join(QStringLiteral(", ")), ges, what);
        return false;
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
        return false;
    }
    if (game->getPendingResolve() || asked) {
        refuse(game, controller, card, QStringLiteral("another question is waiting for an answer"), ges, what);
        return false;
    }
    PendingResolve pending;
    pending.promptId = game->newPromptId();
    pending.casterId = controller->getPlayerId();
    pending.responderId = controller->getPlayerId();
    pending.cardId = card->getId();
    pending.cardName = card->getName();
    pending.enterCopy = true;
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
    pending.deadline = game->promptDeadline();
    game->openPrompt(pending, ges);
    return true;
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

/// DEVOUR: asks the controller which permanents to sacrifice as @p card enters. Returns true when a prompt is open.
bool offerEnterDevour(Server_Game *game,
                      const rules::CardScriptLibrary &library,
                      const rules::EtbDevour &devour,
                      Server_Player *controller,
                      Server_Card *card,
                      bool asked,
                      GameEventStorage &ges)
{
    const QString what = QStringLiteral("devours");
    const QList<Server_Card *> candidates = devourCandidates(game, library, devour, controller, card);
    if (candidates.isEmpty()) {
        card->setEtbReplacementApplied(true); // nothing to sacrifice: it enters without counters
        return false;
    }
    if (game->getPendingResolve() || asked) {
        refuse(game, controller, card, QStringLiteral("another question is waiting for an answer"), ges, what);
        return false;
    }
    PendingResolve pending;
    pending.promptId = game->newPromptId();
    pending.casterId = controller->getPlayerId();
    pending.responderId = controller->getPlayerId();
    pending.cardId = card->getId();
    pending.cardName = card->getName();
    pending.enterCopy = true;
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
    pending.deadline = game->promptDeadline();
    game->openPrompt(pending, ges);
    return true;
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
        }
    }
    // The card is what it is: its enter-state replacements and enters triggers go on from here.
    game->noteEntered(card);
    game->applyEnterReplacements(ges);
    game->offerTriggers(ges);
    return Response::RespOk;
}

} // namespace

void offerEnterCopies(Server_Game *game, GameEventStorage &ges)
{
    const rules::CardScriptLibrary *library =
        game->getAutomateCardEffects() ? game->getRoom()->getServer()->getCardScriptLibrary() : nullptr;
    if (!library) {
        return;
    }
    bool asked = false;
    for (const QPointer<QObject> &enteredCard : game->enteredCards()) {
        auto *card = qobject_cast<Server_Card *>(enteredCard.data());
        Server_CardZone *table = card ? card->getZone() : nullptr;
        auto *controller = table ? qobject_cast<Server_Player *>(table->getPlayer()) : nullptr;
        if (!controller || controller->getConceded() || table->getName() != QLatin1String(ZoneNames::TABLE) ||
            card->getFaceDown() || card->isOfferedTrigger() || card->getEtbReplacementApplied() ||
            !card->getCopyOf().isEmpty() || !card->getTokenScript().isEmpty()) {
            continue;
        }
        const rules::CardFace *face = serverrules::faceOf(*library, card);
        if (!face) {
            continue;
        }
        QString devourUnreadable;
        bool devourSeveral = false;
        const rules::EtbDevour devour = devourOf(*face, devourUnreadable, devourSeveral);
        if (devour.isValid() || !devourUnreadable.isEmpty()) {
            if (rules::checkSupport(*face).etbVetoed) {
                continue;
            }
            if (!devour.isValid() || devourSeveral) {
                refuse(game, controller, card,
                       devourSeveral ? QStringLiteral("more than one Devour keyword") : devourUnreadable, ges,
                       QStringLiteral("devours"));
                continue;
            }
            if (offerEnterDevour(game, *library, devour, controller, card, asked, ges)) {
                game->dropEnteredEvent(card); // its enters triggers wait for the counters
                asked = true;
            }
            continue;
        }
        const rules::EtbCopySpec spec = rules::EtbCopySpec::parse(*face);
        if (!spec.present) {
            // The other enters replacement the server reads: a creature type or color chosen as it enters.
            const rules::EtbChooseSpec choose = rules::EtbChooseSpec::parse(*face);
            if (choose.present && !rules::checkSupport(*face).etbVetoed) {
                asked = offerEnterChoice(game, *library, choose, controller, card, asked, ges) || asked;
            }
            continue;
        }
        if (rules::checkSupport(*face).etbVetoed) {
            continue;
        }
        if (!spec.isReadable()) {
            refuse(game, controller, card, spec.unsupported.join(QStringLiteral(", ")), ges);
            continue;
        }
        if (game->getPendingResolve() || asked) {
            refuse(game, controller, card, QStringLiteral("another question is waiting for an answer"), ges);
            continue;
        }
        bool blocked = false;
        const QList<Server_Card *> candidates = candidatesFor(game, *library, spec, controller, card, blocked);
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
            continue;
        }
        PendingResolve pending;
        pending.promptId = game->newPromptId();
        pending.casterId = controller->getPlayerId();
        pending.responderId = controller->getPlayerId();
        pending.cardId = card->getId();
        pending.cardName = card->getName();
        pending.enterCopy = true;
        pending.spec.kind = PromptSpec::PickCards;
        pending.spec.min = spec.optional ? 0 : 1;
        pending.spec.max = 1;
        pending.spec.text = grave
                                ? QStringLiteral("Choose a card in a graveyard for %1 to enter as a copy of").arg(card->getName())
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
        pending.deadline = game->promptDeadline();
        game->openPrompt(pending, ges);
        game->dropEnteredEvent(card); // its enters triggers wait for what it becomes
        asked = true;
    }
}

Response::ResponseCode answerEnterCopy(Server_Game *game,
                                       const PendingResolve &pending,
                                       const QStringList &keys,
                                       GameEventStorage &ges)
{
    const rules::CardScriptLibrary *library = game->getRoom()->getServer()->getCardScriptLibrary();
    auto *controller = qobject_cast<Server_Player *>(game->getPlayers().value(pending.casterId, nullptr));
    Server_CardZone *table = controller ? controller->getZones().value(ZoneNames::TABLE) : nullptr;
    Server_Card *card = table ? table->getCard(pending.cardId) : nullptr;
    const rules::CardFace *face = card && library ? serverrules::faceOf(*library, card) : nullptr;
    if (!card || !face || controller->getConceded() || !card->getCopyOf().isEmpty() || card->getFaceDown()) {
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
    // The card is now what it is: its enter-state replacements and enters triggers go on from here.
    game->noteEntered(card);
    game->applyEnterReplacements(ges);
    game->offerTriggers(ges);
    return Response::RespOk;
}
