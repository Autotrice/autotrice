// Enters-as-a-copy and EnterPromptQueue CR 616.1c/d -> 616.1e -> 616.1f loop: see server_enter_copy.h.

#include "server_enter_copy.h"

#include "../server.h"
#include "../server_room.h"
#include "copy_origin.h"
#include "effect_handler.h"
#include "effect_support_board_eval.h"
#include "effect_support_card_snapshot.h"
#include "effect_support_counter_mill.h"
#include "effect_support_move_verdict.h"
#include "effect_support_utils.h"
#include "effects/transform_lines.h"
#include "resolve_pause.h"
#include "server_cant_actions.h"
#include "server_card.h"
#include "server_card_effects.h"
#include "server_cardzone.h"
#include "server_combat.h"
#include "server_cost_parts.h"
#include "server_enter_event.h"
#include "server_etb_counters.h"
#include "server_eval_cache.h"
#include "server_game.h"
#include "server_gap_recorder.h"
#include "server_keyword_statics.h"
#include "server_life_statics.h"
#include "server_mutators.h"
#include "server_player.h"
#include "server_prompt.h"
#include "server_rules_support.h"
#include "server_saga.h"
#include "undo_entries.h"

#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/event_attach_card.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_closed.pb.h>
#include <libcockatrice/protocol/pb/event_reveal_cards.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/choose_spec.h>
#include <libcockatrice/rules/copy_spec.h>
#include <libcockatrice/rules/count_expr.h>
#include <libcockatrice/rules/etb_counter.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/valid_selector.h>
#include <libcockatrice/utility/zone_names.h>

namespace
{

void refuse(Server_Game *game,
            Server_Player *controller,
            const Server_Card *card,
            const QString &reason,
            GameEventStorage &ges,
            const QString &what = QStringLiteral("enters as a copy"))
{
    gaplog::noteResolveGap(game, QStringLiteral("pick:enter-choice-manual"), card->getName(), {}, {},
                           QStringLiteral("%1: %2").arg(what, reason), QStringLiteral("enter-copy")); // GAP-LOG-2
    game->enqueueRefusal(gaplog::resolveRefusedNotice(card->getId(), effecthandlers::nameOf(card), ZoneNames::TABLE,
                                                      QStringLiteral("%1 by hand: %2").arg(what, reason), true),
                         controller->getPlayerId(), card, ges);
}

/// Per-card enter work joins the batch or resolve record it belongs to; a prompt answer outside one keeps its own
/// record.
void recordChoiceWork(Server_Game *game, const ResolveRecord &record)
{
    if (game->enterWorkCollector() || game->getActiveResolveRecord()) {
        game->recordEnterWork(record);
    } else {
        game->pushResolveRecord(record);
    }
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

/// exileAsEntered for a card that entered outside a resolve: the exile gets an undo record of its own.
void exileWithOwnRecord(Server_Game *game,
                        Server_Player *controller,
                        Server_Card *card,
                        Server_Card *chosen,
                        GameEventStorage &ges)
{
    ResolveRecord record;
    record.noSpell = true;
    record.spellName = QStringLiteral("Enters with a choice");
    record.casterPlayerId = controller->getPlayerId();
    exileAsEntered(game, controller, card, chosen, ges, record.steps);
    if (chosen) {
        recordChoiceWork(game, record);
    }
}

/// Applies the answer to an enters-with-a-choice prompt; the card keeps no choice when the player declined.
Response::ResponseCode answerEnterChoice(Server_Game *game,
                                         const rules::CardScriptLibrary *library,
                                         const PendingResolve &pending,
                                         Server_Player *controller,
                                         Server_Card *card,
                                         const rules::CardFace *face,
                                         const QStringList &keys,
                                         GameEventStorage &ges)
{
    const rules::EtbChooseSpec spec = rules::EtbChooseSpec::parse(*face);
    if (!spec.isReadable()) {
        game->closePrompt(Event_PromptClosed::STALE, QStringLiteral("the choice is no longer on offer"), ges);
        return Response::RespContextError;
    }
    // The prompt is min 1 / max 1: an empty or multiple answer is an error and the prompt stays open (CR 704.5f).
    if (keys.size() != 1) {
        return Response::RespContextError;
    }
    // Living Lore: the graveyard card picked to be exiled as the permanent enters.
    if (spec.exileChoice) {
        const auto candidates = enterExileCandidates(*library, spec, controller);
        Server_CardZone *table = controller->getZones().value(ZoneNames::TABLE);
        if (!candidates || !table || table->getCard(card->getId()) != card) {
            game->closePrompt(Event_PromptClosed::STALE, QStringLiteral("the choice is no longer on offer"), ges);
            return Response::RespContextError;
        }
        Server_Card *chosen = nullptr;
        for (Server_Card *candidate : *candidates) {
            if (effectsupport::cardOptionKey(candidate) == keys.first()) {
                chosen = candidate;
            }
        }
        if (!chosen) {
            return Response::RespContextError;
        }
        game->getEnterPrompts().onPromptAnswered(pending.promptId);
        game->closePrompt(Event_PromptClosed::ANSWERED, QString(), ges);
        exileWithOwnRecord(game, controller, card, chosen, ges);
        game->openDeferredEnterPrompt(ges);
        return Response::RespOk;
    }
    if (spec.evenOddChoice || spec.directionChoice) {
        const QString first = spec.directionChoice ? QStringLiteral("Left") : QStringLiteral("Odd");
        const QString second = spec.directionChoice ? QStringLiteral("Right") : QStringLiteral("Even");
        if (keys.isEmpty() || (keys.first() != first && keys.first() != second)) {
            return Response::RespContextError;
        }
        Server_CardZone *table = controller->getZones().value(ZoneNames::TABLE);
        if (!table || table->getCard(card->getId()) != card) {
            game->closePrompt(Event_PromptClosed::STALE, QStringLiteral("the choice is no longer on offer"), ges);
            return Response::RespContextError;
        }
        game->getEnterPrompts().onPromptAnswered(pending.promptId);
        game->closePrompt(Event_PromptClosed::ANSWERED, QString(), ges);
        ResolveRecord record;
        record.noSpell = true;
        record.spellName = QStringLiteral("Enters with a choice");
        record.casterPlayerId = controller->getPlayerId();
        effecthandlers::applyChosenParity(card, controller, keys.first(), ges, record.steps);
        game->pushResolveRecord(record);
        game->openDeferredEnterPrompt(ges);
        return Response::RespOk;
    }
    // The named mode the permanent enters with (the Siege cycles).
    if (!spec.modeSvars.isEmpty()) {
        if (!spec.modeSvars.contains(keys.first())) {
            return Response::RespContextError;
        }
        Server_CardZone *table = controller->getZones().value(ZoneNames::TABLE);
        if (!table || table->getCard(card->getId()) != card) {
            game->closePrompt(Event_PromptClosed::STALE, QStringLiteral("the choice is no longer on offer"), ges);
            return Response::RespContextError;
        }
        game->getEnterPrompts().onPromptAnswered(pending.promptId);
        game->closePrompt(Event_PromptClosed::ANSWERED, QString(), ges);
        ResolveRecord record;
        record.noSpell = true;
        record.spellName = QStringLiteral("Enters with a choice");
        record.casterPlayerId = controller->getPlayerId();
        effecthandlers::applyChosenMode(card, controller, keys.first(), ges, record.steps);
        game->pushResolveRecord(record);
        game->openDeferredEnterPrompt(ges);
        return Response::RespOk;
    }
    // t8-742: the number named as the permanent enters (PickMode: the option; PickAmounts: the one amount).
    if (spec.numberChoice) {
        bool numeric = false;
        const int value = keys.first().toInt(&numeric);
        if (!numeric || value < spec.number.min || value > spec.number.max) {
            return Response::RespContextError;
        }
        if (spec.payLife) {
            const std::optional<int> ceiling =
                library ? asEntersLifeCeiling(game, *library, controller, card, *face, spec) : std::nullopt;
            if (!ceiling || value > *ceiling) {
                return Response::RespContextError;
            }
        }
        Server_CardZone *table = controller->getZones().value(ZoneNames::TABLE);
        if (!table || table->getCard(card->getId()) != card) {
            game->closePrompt(Event_PromptClosed::STALE, QStringLiteral("the choice is no longer on offer"), ges);
            return Response::RespContextError;
        }
        game->getEnterPrompts().onPromptAnswered(pending.promptId);
        game->closePrompt(Event_PromptClosed::ANSWERED, QString(), ges);
        ResolveRecord record;
        record.noSpell = true;
        record.spellName = QStringLiteral("Enters with a choice");
        record.casterPlayerId = controller->getPlayerId();
        if (spec.payLife && value > 0 && controller->hasLifeCounter()) {
            mutators::changeLife(controller, ges, -value, &record.steps);
        }
        effecthandlers::applyChosenNumber(card, controller, value, spec.secretNumber, ges, record.steps);
        game->pushResolveRecord(record);
        game->openDeferredEnterPrompt(ges);
        return Response::RespOk;
    }
    // T5B: the chosen form of a GenericChoice of self-Clone branches: apply its exceptions to the card itself.
    if (!spec.branchSvars.isEmpty()) {
        // KW-TRIBUTE: the controller named which opponent decides; that opponent now gets the pay-or-not question.
        if (spec.opponentChooses() && pending.spec.kind == PromptSpec::PickPlayer) {
            int chosenId = -1;
            for (Server_Player *p : serverrules::liveOpponents(game, controller)) {
                if (keys.first() == QStringLiteral("p%1").arg(p->getPlayerId())) {
                    chosenId = p->getPlayerId();
                }
            }
            if (chosenId < 0) {
                // A well-formed player key that is no longer a live opponent: they left, so close the stale prompt.
                bool wellFormed = false;
                if (keys.first().startsWith(QLatin1Char('p'))) {
                    keys.first().mid(1).toInt(&wellFormed);
                }
                if (wellFormed) {
                    game->closePrompt(Event_PromptClosed::STALE, QStringLiteral("the chosen opponent left the game"),
                                      ges);
                }
                return Response::RespContextError;
            }
            PendingResolve next = pending;
            next.responderId = chosenId;
            next.spec.kind = PromptSpec::PickMode;
            next.spec.options.clear();
            next.spec.text = QStringLiteral("Pay tribute for %1?").arg(card->getName());
            for (const QString &name : spec.branchSvars) {
                const rules::ScriptAbility branch = rules::ScriptAbility::parse(face->svars.value(name));
                next.spec.options.append({name, branch.param(QStringLiteral("SpellDescription"), name)});
            }
            next.deadline = game->promptDeadline();
            game->openPrompt(next, ges); // same prompt id: the card's queue entry keeps waiting on it
            return Response::RespOk;
        }
        rules::CopySpec branchSpec;
        const rules::ScriptAbility branch = rules::ScriptAbility::parse(face->svars.value(keys.value(0)));
        // KW-RIOT: a branch that gives the card a counter or haste as it enters instead of changing its form.
        const bool grantsCounter = branch.api == QLatin1String("PutCounter");
        const bool grantsHaste = branch.api == QLatin1String("Animate");
        const bool grantsNothing = branch.api == QLatin1String("Pump"); // KW-UNLEASH: "no counter"
        if (!spec.branchSvars.contains(keys.first()) || (!grantsCounter && !grantsHaste && !grantsNothing &&
                                                         !rules::CopySpec::parse(branch, face->svars, branchSpec))) {
            return Response::RespContextError;
        }
        if (grantsCounter || grantsHaste || grantsNothing) {
            Server_CardZone *table = controller->getZones().value(ZoneNames::TABLE);
            if (!table || table->getCard(card->getId()) != card) {
                game->closePrompt(Event_PromptClosed::STALE, QStringLiteral("the choice is no longer on offer"), ges);
                return Response::RespContextError;
            }
            game->getEnterPrompts().onPromptAnswered(pending.promptId);
            game->closePrompt(Event_PromptClosed::ANSWERED, QString(), ges);
            ResolveRecord record;
            record.noSpell = true;
            record.spellName = QStringLiteral("Enters with a choice");
            record.casterPlayerId = controller->getPlayerId();
            if (grantsCounter && keys.first() == rules::keywordSVar(u"TributeCounter")) {
                // KW-TRIBUTE: the opponent paid, which "if tribute wasn't paid" reads.
                card->setTributePaid(true);
                ResolveUndoStep step;
                step.kind = ResolveUndoStep::TributePaid;
                step.playerId = controller->getPlayerId();
                step.cardId = card->getId();
                record.steps.append(step);
            }
            if (grantsNothing && keys.first() == rules::keywordSVar(u"TributeNone")) {
                // KW-TRIBUTE: the opponent declined, which "if tribute wasn't paid" reads.
                card->setTributeDeclined(true);
                ResolveUndoStep step;
                step.kind = ResolveUndoStep::TributePaid;
                step.playerId = controller->getPlayerId();
                step.cardId = card->getId();
                record.steps.append(step);
            }
            if (grantsHaste) {
                card->setEnterHaste(true);
                ResolveUndoStep step;
                step.kind = ResolveUndoStep::EnterHaste;
                step.playerId = controller->getPlayerId();
                step.cardId = card->getId();
                record.steps.append(step);
            } else if (grantsCounter) {
                const QString type =
                    Server_Card::normalizeCounterType(branch.param(QStringLiteral("CounterType")).trimmed());
                int amount = branch.param(QStringLiteral("CounterNum")).trimmed().toInt();
                // COUNTER-REPLACE: counters already on the battlefield (Hardened Scales) change how many land.
                amount = effectsupport::replacedCounterCount(*library, serverrules::livePlayers(game), card, controller,
                                                             type, amount, controller, enteringWith(game, card));
                if (amount > 0) {
                    const int counterId = card->counterIdForType(type);
                    const int before = card->getCounter(counterId);
                    effecthandlers::addCounters(ges, controller, controller->getZones().value(ZoneNames::TABLE), card,
                                                type, amount);
                    const int after = card->getCounter(card->counterIdForType(type));
                    if (after != before) {
                        ResolveUndoStep step;
                        step.kind = ResolveUndoStep::CardCounter;
                        step.playerId = controller->getPlayerId();
                        step.cardId = card->getId();
                        step.counterId = card->counterIdForType(type);
                        step.counterType = type;
                        step.delta = after - before;
                        record.steps.append(step);
                    }
                }
            }
            game->pushResolveRecord(record);
            game->openDeferredEnterPrompt(ges);
            return Response::RespOk;
        }
        game->getEnterPrompts().onPromptAnswered(pending.promptId);
        game->closePrompt(Event_PromptClosed::ANSWERED, QString(), ges);
        if (!keys.isEmpty()) {
            ResolveRecord record;
            record.noSpell = true;
            record.spellName = QStringLiteral("Enters as a choice");
            record.casterPlayerId = controller->getPlayerId();
            effecthandlers::applyCloneCopy(card, controller, effecthandlers::ownCopyOrigin(*library, card), ges,
                                           record.steps, &branchSpec);
            game->pushResolveRecord(record);
        }
        game->openDeferredEnterPrompt(ges);
        return Response::RespOk;
    }
    if (spec.playerChoice) {
        QList<int> live;
        for (Server_Player *p : serverrules::livePlayers(game)) {
            live.append(p->getPlayerId());
        }
        const QList<int> options = spec.choosablePlayerIds(live, controller->getPlayerId());
        const int chosenId = keys.first().startsWith(QLatin1Char('p')) ? keys.first().mid(1).toInt() : -1;
        if (!options.contains(chosenId)) {
            return Response::RespContextError; // the player's mistake: the prompt stays open
        }
        game->getEnterPrompts().onPromptAnswered(pending.promptId);
        game->closePrompt(Event_PromptClosed::ANSWERED, QString(), ges);
        ResolveRecord record;
        record.noSpell = true;
        record.spellName = QStringLiteral("Enters with a choice");
        record.casterPlayerId = controller->getPlayerId();
        effecthandlers::makeChosenPlayerEffect(card, chosenId)->execute(ges, record.steps);
        game->pushResolveRecord(record);
        game->openDeferredEnterPrompt(ges);
        return Response::RespOk;
    }
    const QStringList creatureTypes = library->creatureTypes();
    const QStringList landTypes = library->landTypes();
    const rules::ChooseSpec choose = rules::ChooseSpec::parse(spec.link, &creatureTypes, nullptr, &landTypes);
    // N3: a typed name was checked against the library and the filter when the answer was taken; check it again.
    const bool nameOk =
        !choose.open || keys.isEmpty() ||
        rules::resolveTypedCardName(*library, keys.first(), choose.validCards).status == rules::NamedCardResult::Ok;
    if (!choose.reasons.isEmpty()) {
        game->closePrompt(Event_PromptClosed::STALE, QStringLiteral("the choice is no longer on offer"), ges);
        return Response::RespContextError;
    }
    // A bad key is the player's mistake, not a stale prompt: keep the prompt open.
    if (!nameOk || (!choose.open && !choose.options.contains(keys.first()))) {
        return Response::RespContextError;
    }
    game->getEnterPrompts().onPromptAnswered(pending.promptId);
    game->closePrompt(Event_PromptClosed::ANSWERED, QString(), ges);
    if (!keys.isEmpty()) {
        ResolveRecord record;
        record.noSpell = true;
        record.spellName = QStringLiteral("Enters with a choice");
        record.casterPlayerId = controller->getPlayerId();
        if (choose.kind == rules::ChooseSpec::Name) {
            effecthandlers::applyCardName(card, controller, keys.first(), ges, record.steps);
        } else {
            effecthandlers::applyChoice(card, controller, choose.kind == rules::ChooseSpec::Color, keys.first(), ges,
                                        record.steps);
        }
        game->pushResolveRecord(record);
    }
    game->openDeferredEnterPrompt(ges);
    return Response::RespOk;
}

/// T8-511: the first readable "as this is turned face up" question on @p face, or None.
rules::ReplacementSpec::TurnFaceUpPrompt turnUpPromptOf(const rules::CardFace &face)
{
    for (const rules::ScriptAbility &line : face.replacements) {
        const rules::ReplacementSpec spec = rules::ReplacementSpec::parse(face, line);
        if (spec.kind == rules::ReplacementSpec::TurnFaceUpPromptLine) {
            return spec.turnFaceUpPrompt;
        }
    }
    return {};
}

/// The permanents @p selector names on any battlefield, with @p source judged as the source (so `Other` leaves it
/// out). With @p leftOut only ones the server can copy are offered, and it says whether another one was left out.
QList<Server_Card *> turnUpCandidates(Server_Game *game,
                                      const rules::CardScriptLibrary &library,
                                      Server_Player *controller,
                                      Server_Card *source,
                                      const rules::ValidSelector &selector,
                                      bool *leftOut = nullptr)
{
    QList<Server_Card *> out;
    for (Server_Player *p : serverrules::livePlayers(game)) {
        const Server_CardZone *table = p->getZones().value(ZoneNames::TABLE);
        for (Server_Card *candidate : table ? table->getCards() : QList<Server_Card *>()) {
            if (!serverrules::exists(candidate) || candidate->isOfferedTrigger()) {
                continue;
            }
            const rules::CardFacts facts =
                serverrules::factsOf(library, candidate, p == controller, candidate == source);
            const rules::Match match = selector.matches(facts);
            if (match == rules::Match::No) {
                continue;
            }
            CopyOrigin origin;
            if (match == rules::Match::Yes &&
                (!leftOut || effecthandlers::copyOriginOf(library, candidate, origin).isEmpty())) {
                out.append(candidate);
            } else if (leftOut) {
                *leftOut = true;
            }
        }
    }
    return out;
}

/// One option per candidate permanent, keyed by its id (as the enter prompts key cards).
void appendCardOptions(PromptSpec &spec, const QList<Server_Card *> &candidates)
{
    for (const Server_Card *candidate : candidates) {
        PromptOption o;
        o.key = effectsupport::cardOptionKey(candidate);
        o.label = candidate->getName();
        o.playerId = candidate->getZone()->getPlayer()->getPlayerId();
        o.zoneName = candidate->getZone()->getName();
        o.cardId = candidate->getId();
        spec.options.append(o);
    }
}

/// T8-511: the question a permanent's turn-up replacement asks, or nullopt when there is nothing to ask (or no
/// candidate for it; a copy that the server can't make is then refused with a notice).
std::optional<PendingResolve> turnUpQuestionFor(Server_Game *game,
                                                const rules::CardScriptLibrary &library,
                                                Server_Player *controller,
                                                Server_Card *card,
                                                GameEventStorage &ges)
{
    const rules::CardFace *face = serverrules::faceOf(library, card);
    if (!face) {
        return std::nullopt;
    }
    const rules::ReplacementSpec::TurnFaceUpPrompt spec = turnUpPromptOf(*face);
    if (spec.kind == rules::ReplacementSpec::TurnFaceUpPrompt::Kind::None) {
        return std::nullopt;
    }
    PendingResolve pending = questionFor(controller, card);
    pending.turnUpChoice = true;
    pending.spec.min = spec.optional ? 0 : 1;
    pending.spec.max = 1;
    if (spec.kind == rules::ReplacementSpec::TurnFaceUpPrompt::Kind::Branch) {
        pending.spec.kind = PromptSpec::PickMode;
        pending.spec.text = QStringLiteral("Choose what %1 becomes as it turns face up").arg(card->getName());
        for (const QString &name : spec.branches) {
            const rules::ScriptAbility branch = rules::ScriptAbility::parse(face->svars.value(name));
            pending.spec.options.append({name, branch.param(QStringLiteral("SpellDescription"), name)});
        }
        return pending;
    }
    if (spec.kind == rules::ReplacementSpec::TurnFaceUpPrompt::Kind::Attach) {
        const QList<Server_Card *> candidates =
            turnUpCandidates(game, library, controller, card, rules::ValidSelector::parse(spec.choices));
        if (candidates.isEmpty()) {
            return std::nullopt;
        }
        pending.spec.kind = PromptSpec::PickCards;
        pending.spec.text = spec.choiceTitle.isEmpty()
                                ? QStringLiteral("Choose a permanent for %1 to attach to").arg(card->getName())
                                : spec.choiceTitle;
        appendCardOptions(pending.spec, candidates);
        return pending;
    }
    bool leftOut = false;
    const QList<Server_Card *> candidates =
        turnUpCandidates(game, library, controller, card, spec.clone.choicesSelector, &leftOut);
    if (candidates.isEmpty()) {
        if (leftOut) {
            refuse(game, controller, card, QStringLiteral("the server can't copy what is on the battlefield"), ges,
                   QStringLiteral("turns face up as a copy"));
        }
        return std::nullopt;
    }
    pending.spec.kind = PromptSpec::PickCards;
    pending.spec.text = QStringLiteral("Choose a permanent for %1 to become a copy of").arg(card->getName());
    pending.spec.text += enterCopyLeftOutText(leftOut);
    appendCardOptions(pending.spec, candidates);
    return pending;
}

/// The face's first readable `K:Devour` keyword or R: Moved sacrifice question; @p unreadable gets the reason for
/// one the server can't read, and @p several is set when the face has more than one.
rules::EtbDevour devourOf(const rules::CardFace &face, QString &unreadable, bool &several)
{
    const rules::EtbDevour found = rules::EtbDevour::parseFace(face);
    unreadable = found.unsupported.join(QStringLiteral(", "));
    several = found.unsupported.contains(QStringLiteral("etbdevour:several"));
    return found;
}

/// The permanents @p entering's controller may sacrifice for @p selectorText: not one entering with it (CR 614.13a).
QList<Server_Card *> sacrificeCandidates(const Server_Game *game,
                                         const rules::CardScriptLibrary &library,
                                         const QString &selectorText,
                                         Server_Player *controller,
                                         Server_Card *entering)
{
    const QSet<const Server_Card *> batch = enteringWith(game, entering);
    costparts::SacrificeFilter filter;
    filter.forCost = false;
    filter.unknownCountsWhenTypesKnown = true;
    filter.skip = &batch;
    filter.skipOfferedTriggers = true; // PHASING: phased-out permanents can't be devoured.
    return costparts::sacrificeCandidates(library, rules::ValidSelector::parse(selectorText), controller, filter);
}

/// The cards in @p controller's hand that match @p selectorText: what an enter discard may take (Mox Diamond).
QList<Server_Card *>
discardCandidates(const rules::CardScriptLibrary &library, const QString &selectorText, Server_Player *controller)
{
    QList<Server_Card *> candidates;
    const rules::ValidSelector selector = rules::ValidSelector::parse(selectorText);
    const Server_CardZone *hand = controller->getZones().value(ZoneNames::HAND);
    for (Server_Card *card : hand ? hand->getCards() : QList<Server_Card *>()) {
        const rules::CardFacts facts = serverrules::factsOf(library, card, true, false);
        const rules::Match m = selector.matches(facts);
        if (m == rules::Match::Yes || (m == rules::Match::Unknown && facts.typesKnown)) {
            candidates.append(card);
        }
    }
    return candidates;
}

/// T6: the face's sacrifice-or-graveyard enter question (Lotus Vale family); @p several is set when it has more than
/// one, and @p unreadable gets the reasons of one the server can't read.
rules::ReplacementSpec::EnterPrompt payBeforeOf(const rules::CardFace &face, QStringList &unreadable, bool &several)
{
    rules::ReplacementSpec::EnterPrompt found;
    several = false;
    for (const rules::ScriptAbility &line : face.replacements) {
        const rules::ReplacementSpec spec = rules::ReplacementSpec::parse(face, line);
        if (spec.enterPrompt.kind != rules::ReplacementSpec::EnterPrompt::Kind::PayBefore) {
            continue;
        }
        if (!spec.enterPrompt.reasons.isEmpty()) {
            unreadable.append(spec.enterPrompt.reasons);
            continue;
        }
        if (found.kind == rules::ReplacementSpec::EnterPrompt::Kind::PayBefore) {
            several = true;
            continue;
        }
        found = spec.enterPrompt;
    }
    return found;
}

/// T6: sacrifices @p chosen for @p controller into @p record; returns how many really left.
int sacrificeChosen(Server_Game *game,
                    const rules::CardScriptLibrary &library,
                    Server_Player *controller,
                    const QList<Server_Card *> &chosen,
                    ResolveRecord &record,
                    GameEventStorage &ges)
{
    QList<QPair<Server_Player *, Server_Card *>> leaving;
    for (Server_Card *c : chosen) {
        serverrules::noteSacrifice(game, controller, c); // before the move, while it is what it was
        leaving.append({controller, c});
    }
    int moved = 0;
    for (const creaturedamage::ZeroToughnessMove &move :
         creaturedamage::moveZeroToughness(game, library, leaving, record, ges, controller->getPlayerId())) {
        moved += move.moved ? 1 : 0;
    }
    return moved;
}

/// T6: applies the answer to a sacrifice-or-graveyard question: the card stays only if exactly @p amount permanents
/// were sacrificed, else it goes to its owner's graveyard ("if you don't, put it into its owner's graveyard"). A
/// partial answer sacrifices nothing: the line keeps the card only when all of it was paid, never half. Returns
/// whether the card stayed.
bool finishPayBefore(Server_Game *game,
                     const rules::CardScriptLibrary &library,
                     Server_Player *controller,
                     Server_Card *card,
                     const QList<Server_Card *> &chosen,
                     int amount,
                     GameEventStorage &ges,
                     bool discard = false)
{
    ResolveRecord record;
    record.noSpell = true;
    record.spellName = discard ? QStringLiteral("Enter discard") : QStringLiteral("Enter sacrifice");
    record.casterPlayerId = controller->getPlayerId();
    if (chosen.size() != amount) {
        // Not paid: no permanent is consumed, and the card never entered (the "if you don't" branch). The move's own
        // events are dropped: a permanent that was never on the battlefield fires neither enter nor dies triggers.
        QList<QPair<Server_Player *, Server_Card *>> leaving;
        leaving.append({controller, card});
        creaturedamage::moveZeroToughness(game, library, leaving, record, ges, controller->getPlayerId());
        const QList<TriggerEvent> events = game->takeTriggerEvents();
        QList<TriggerEvent> kept;
        for (TriggerEvent event : events) {
            if (event.subject == card) {
                continue;
            }
            // The other cards of a batch still moved (two tokens made together, one of them not paid for).
            const bool wasBatch = !event.batch.isEmpty();
            event.batch.removeIf([card](const ZoneBatchCard &entry) { return entry.cardKey == card->getSerial(); });
            if (!wasBatch || !event.batch.isEmpty()) {
                kept.append(event);
            }
        }
        game->setTriggerEvents(kept);
        if (!record.steps.isEmpty()) {
            game->pushResolveRecord(record);
        }
        return false;
    }
    if (discard) {
        // "You may discard a card": the chosen cards go from hand to graveyard as one undoable Discard step.
        Server_CardZone *hand = controller->getZones().value(ZoneNames::HAND);
        Server_CardZone *grave = controller->getZones().value(ZoneNames::GRAVE);
        QList<int> ids;
        for (const Server_Card *c : chosen) {
            ids.append(c->getId());
        }
        Server_CardZone *exile = controller->getZones().value(ZoneNames::EXILE);
        // A graveyard replacement (Rest in Peace) sends the discarded card to exile instead; the prompt was only
        // offered when every candidate's verdict is that or nothing.
        QList<Server_Card *> toGrave;
        QList<Server_Card *> toExile;
        for (Server_Card *c : chosen) {
            effectsupport::AutomatedMoveOptions moveOptions;
            moveOptions.cause = effectsupport::DiscardCause::Effect;
            moveOptions.causeControllerId =
                controller->getPlayerId(); // the entering card's controller pays its own discard
            const effectsupport::MoveVerdict verdict =
                effectsupport::automatedMove(library, serverrules::livePlayers(game), c, controller, controller,
                                             QStringLiteral("Hand"), QStringLiteral("Graveyard"), moveOptions)
                    .verdict;
            if (exile && effectsupport::exileRedirect(verdict)) {
                toExile.append(c);
            } else {
                toGrave.append(c);
            }
        }
        if (hand && grave) {
            ResolveUndoStep step;
            step.kind = ResolveUndoStep::Discard;
            step.playerId = controller->getPlayerId();
            if (!toExile.isEmpty()) {
                effectsupport::moveCards(ges, controller, hand, toExile, exile, 0);
            }
            effectsupport::moveCards(ges, controller, hand, toGrave, grave, 0);
            for (const int id : ids) {
                if (Server_Card *gone = grave->getCard(id)) {
                    step.discardedCardIds.append(id);
                    game->noteDiscard(gone, controller->getPlayerId());
                }
            }
            for (const Server_Card *c : toExile) {
                if (Server_Card *gone = exile ? exile->getCard(c->getId()) : nullptr) {
                    step.discardedCardIds.append(gone->getId());        // undo brings it back from exile
                    game->noteDiscard(gone, controller->getPlayerId()); // still discarded (CR 701.9c), but exiled
                }
            }
            if (!step.discardedCardIds.isEmpty()) {
                record.steps.append(step);
            }
        }
    } else {
        sacrificeChosen(game, library, controller, chosen, record, ges);
    }
    if (!record.steps.isEmpty()) {
        game->pushResolveRecord(record);
        QList<QPair<int, int>> offers;
        game->offerTriggers(ges, &offers);
        game->addOffersToLastResolve(offers);
    }
    return true;
}

/// Amplify: handCardsToReveal for a card that is already on the battlefield.
QList<Server_Card *> revealCandidates(const rules::CardScriptLibrary &library,
                                      const QString &selectorText,
                                      Server_Player *controller,
                                      Server_Card *entering)
{
    return handCardsToReveal(library, selectorText, controller, serverrules::factsOf(library, entering, true, true),
                             {entering});
}

/// Applies the answer to a devour prompt: sacrifices the chosen permanents and puts N counters per one that went.
Response::ResponseCode answerEnterDevour(Server_Game *game,
                                         const rules::CardScriptLibrary *library,
                                         const PendingResolve &pending,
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
        const QList<Server_Card *> candidates =
            devour.reveal ? revealCandidates(*library, devour.selector, controller, card)
                          : sacrificeCandidates(game, *library, devour.selector, controller, card);
        for (const QString &key : keys) {
            Server_Card *match = nullptr;
            for (Server_Card *candidate : candidates) {
                if (effectsupport::cardOptionKey(candidate) == key) {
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
        game->closePrompt(Event_PromptClosed::STALE,
                          devour.reveal ? QStringLiteral("a chosen card can no longer be revealed")
                                        : QStringLiteral("a chosen permanent can no longer be sacrificed"),
                          ges);
        return Response::RespContextError;
    }
    game->getEnterPrompts().onPromptAnswered(pending.promptId);
    game->closePrompt(Event_PromptClosed::ANSWERED, QString(), ges);
    bool recorded = false;
    if (!devour.reveal && chosen.isEmpty()) {
        card->setDevoured(QList<rules::CardFacts>{}); // answered: it devoured nothing (not the same as unrecorded)
    }
    if (devour.reveal && !chosen.isEmpty()) {
        // Amplify: the reveal changes no zone; everyone sees what was shown, then the counters go on as one record.
        // A public reveal (no zone change): every player sees the cards, the way an explore shows its card.
        Event_RevealCards reveal;
        reveal.set_zone_name(ZoneNames::HAND);
        reveal.set_number_of_cards(static_cast<quint32>(chosen.size()));
        for (Server_Card *c : chosen) {
            reveal.add_card_id(c->getId());
            c->getInfo(reveal.add_cards());
        }
        ges.enqueueGameEvent(reveal, controller->getPlayerId());
        ResolveRecord record;
        record.noSpell = true;
        record.spellName = QStringLiteral("Amplify");
        record.casterPlayerId = controller->getPlayerId();
        Server_CardZone *table = controller->getZones().value(ZoneNames::TABLE);
        const QString type = QStringLiteral("+1/+1");
        const int amount = effectsupport::replacedCounterCount(*library, serverrules::livePlayers(game), card,
                                                               controller, type, chosen.size() * devour.perCreature,
                                                               controller, enteringWith(game, card));
        if (amount > 0 && table) {
            effecthandlers::addCounters(ges, controller, table, card, type, amount, &record.steps);
        }
        if (!record.steps.isEmpty()) {
            game->pushResolveRecord(record);
            recorded = true;
        }
    } else if (!chosen.isEmpty()) {
        ResolveRecord record;
        record.noSpell = true;
        record.spellName = QStringLiteral("Devour");
        record.casterPlayerId = controller->getPlayerId();
        QList<QPair<Server_Player *, Server_Card *>> leaving;
        QList<QPair<QPointer<Server_Card>, rules::CardFacts>> devouredCards;
        for (Server_Card *c : chosen) {
            serverrules::noteSacrifice(game, controller, c); // before the move, while it is what it was
            // The devoured card as it was: the trigger is judged once it is gone (Mode$ Devoured).
            devouredCards.append({c, serverrules::factsOf(*library, c, true, false)});
            leaving.append({controller, c});
        }
        const auto moves =
            creaturedamage::moveZeroToughness(game, *library, leaving, record, ges, controller->getPlayerId());
        int devoured = 0;
        QList<rules::CardFacts> devouredFacts; // Count$Devoured: what this permanent really devoured
        for (int i = 0; i < moves.size(); ++i) {
            const creaturedamage::ZeroToughnessMove &move = moves[i];
            if (move.moved) {
                ++devoured;
                devouredFacts.append(devouredCards[i].second);
                // T5b keyword actions: each card that really was sacrificed to the Devour question.
                Server_Card *cardMoved = devouredCards[i].first.data();
                TriggerEvent event;
                event.kind = rules::TriggerSpec::Event::Devoured;
                event.subject = cardMoved;
                event.subjectZoneChanges = cardMoved ? cardMoved->getZoneChanges() : -1;
                event.controllerId = controller->getPlayerId();
                event.facts = devouredCards[i].second;
                if (event.facts.nameless) {
                    event.faceDown = true;
                } else if (cardMoved) {
                    serverrules::applyPublicIdentity(event, cardMoved);
                } else {
                    event.name = move.name; // the public name captured before a token ceased to exist
                }
                event.turnPlayerId = game->getActivePlayer();
                game->noteTriggerEvent(event);
            } else {
                refuse(game, controller, card, QStringLiteral("%1 stays: %2").arg(move.name, move.reason), ges,
                       QStringLiteral("sacrificing"));
            }
        }
        card->setDevoured(devouredFacts);
        Server_CardZone *table = controller->getZones().value(ZoneNames::TABLE);
        const QString type = QStringLiteral("+1/+1");
        const int amount =
            effectsupport::replacedCounterCount(*library, serverrules::livePlayers(game), card, controller, type,
                                                devoured * devour.perCreature, controller, enteringWith(game, card));
        if (amount > 0 && table) {
            effecthandlers::addCounters(ges, controller, table, card, type, amount, &record.steps);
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

/// T6: applies the answer to a sacrifice-or-graveyard question (Lotus Vale family): the chosen permanents are
/// sacrificed, and the card stays only if enough of them left; otherwise it goes to its owner's graveyard.
Response::ResponseCode answerEnterPayBefore(Server_Game *game,
                                            const rules::CardScriptLibrary *library,
                                            const PendingResolve &pending,
                                            Server_Player *controller,
                                            Server_Card *card,
                                            const rules::CardFace *face,
                                            const QStringList &keys,
                                            GameEventStorage &ges)
{
    QStringList unreadable;
    bool several = false;
    const rules::ReplacementSpec::EnterPrompt spec = payBeforeOf(*face, unreadable, several);
    bool stale = several || spec.kind != rules::ReplacementSpec::EnterPrompt::Kind::PayBefore;
    QList<Server_Card *> chosen;
    QList<Server_Card *> candidates = stale ? QList<Server_Card *>()
                                      : spec.payDiscard
                                          ? discardCandidates(*library, spec.paySelector, controller)
                                          : sacrificeCandidates(game, *library, spec.paySelector, controller, card);
    for (const QString &key : keys) {
        Server_Card *match = nullptr;
        for (Server_Card *candidate : candidates) {
            if (effectsupport::cardOptionKey(candidate) == key) {
                match = candidate;
            }
        }
        stale = stale || !match;
        if (match) {
            chosen.append(match);
            candidates.removeOne(match);
        }
    }
    if (stale) {
        game->closePrompt(Event_PromptClosed::STALE, QStringLiteral("a chosen permanent can no longer be sacrificed"),
                          ges);
        return Response::RespContextError;
    }
    game->getEnterPrompts().onPromptAnswered(pending.promptId);
    if (chosen.size() != spec.payAmount) {
        game->getEnterPrompts().markNotEntered(pending.promptId);
    }
    game->closePrompt(Event_PromptClosed::ANSWERED, QString(), ges);
    finishPayBefore(game, *library, controller, card, chosen, spec.payAmount, ges, spec.payDiscard);
    game->openDeferredEnterPrompt(ges);
    return Response::RespOk;
}

/// The face's first readable `K:Backup` keyword; @p unreadable gets the reason for one the server can't read, and
/// @p several is set when the face has more than one.
rules::EtbBackup backupOf(const rules::CardFace &face, QString &unreadable, bool &several)
{
    rules::EtbBackup found;
    several = false;
    for (const QString &keyword : face.keywords) {
        const rules::EtbBackup backup = rules::EtbBackup::parse(keyword);
        if (!backup.unsupported.isEmpty()) {
            unreadable = backup.unsupported.join(QStringLiteral(", "));
        } else if (backup.isValid()) {
            several = several || found.isValid();
            if (!found.isValid()) {
                found = backup;
            }
        }
    }
    return found;
}

/// The creatures @p card's Backup may target: every creature on a battlefield (the source included: targeting
/// itself gives only the counters) that shroud, hexproof or protection allow. One the server can't judge is not
/// offered. The source comes first, then its controller's creatures, then the rest.
QList<Server_Card *> backupCandidates(Server_Game *game,
                                      const rules::CardScriptLibrary &library,
                                      Server_Card *source,
                                      Server_Player *controller)
{
    QList<Server_Card *> out;
    // Card ids are per player (every player's cards start at 0), so the same id on two battlefields is two creatures.
    QSet<const Server_Card *> seen;
    const rules::ValidSelector creature = rules::ValidSelector::parse(QStringLiteral("Creature"));
    auto consider = [&](Server_Player *owner, Server_Card *candidate) {
        if (!candidate || !owner || candidate->getFaceDown() || !serverrules::exists(candidate) ||
            candidate->isOfferedTrigger() || seen.contains(candidate)) {
            return;
        }
        const rules::CardFacts facts =
            serverrules::factsOf(library, candidate, owner == controller, false, false, source);
        if (creature.matches(facts) != rules::Match::Yes) {
            return;
        }
        QString reason;
        if (targetKeywordVerdict(library, candidate, owner, controller, source, reason) !=
            TargetKeywordVerdict::Allowed) {
            return;
        }
        seen.insert(candidate);
        out.append(candidate);
    };
    consider(controller, source);
    const QList<serverrules::Permanent> permanents = serverrules::permanentsInPlay(game);
    for (const auto &[holder, candidate] : permanents) {
        if (holder == controller) {
            consider(holder, candidate);
        }
    }
    for (const auto &[holder, candidate] : permanents) {
        if (holder != controller) {
            consider(holder, candidate);
        }
    }
    return out;
}

/// Plans the Backup SVar as an Animate on @p target. The source is the Backup creature (its name and SVars are the
/// grantor's) while the animation's subject is the target: an Animate with no `Defined$` animates the target. Returns
/// a refusal reason, or an empty string with the effects in @p out.
QString planBackupGrant(Server_Game *game,
                        const rules::CardScriptLibrary &library,
                        Server_Player *controller,
                        Server_Card *card,
                        Server_Card *target,
                        const rules::CardFace &face,
                        const rules::EtbBackup &backup,
                        EffectPlan &out)
{
    const EffectHandler *handler = EffectHandlerRegistry::instance().find(QStringLiteral("Animate"));
    if (!handler) {
        return QStringLiteral("Animate is not available");
    }
    const rules::ScriptAbility link = rules::ScriptAbility::parse(face.svars.value(backup.svar));
    EffectPlanContext ctx = effectsupport::makePlanContext(game, library, controller, card, target, &face.svars,
                                                           serverrules::livePlayers(game));
    ctx.targeted = true;
    ctx.targetCard = target;
    ctx.targetController = qobject_cast<Server_Player *>(target->getZone()->getPlayer());
    ctx.targets = {{nullptr, target, ctx.targetController}};
    return handler->plan(link, ctx, out);
}

/// Puts the Backup counters on @p target and runs the planned grant, as one undo unit (the steps name the target, so
/// undo takes back exactly what the answer did). @p offerNow offers the triggers the changes cause and ties them to
/// the record; otherwise they are offered when the entry finishes.
void applyBackup(Server_Game *game,
                 const rules::CardScriptLibrary &library,
                 Server_Player *controller,
                 Server_Card *card,
                 Server_Card *target,
                 const rules::EtbBackup &backup,
                 const EffectPlan &grant,
                 GameEventStorage &ges,
                 bool offerNow)
{
    ResolveRecord record;
    record.noSpell = true;
    record.spellName = QStringLiteral("Backup");
    record.casterPlayerId = controller->getPlayerId();
    applyBackupCounters(game, library, controller, card, target, backup.count, ges, record);
    for (const std::shared_ptr<PlannedEffect> &effect : grant.effects) {
        effect->execute(ges, record.steps);
    }
    QList<QPair<int, int>> offers;
    if (offerNow) {
        game->offerTriggers(ges, &offers);
    }
    if (!record.steps.isEmpty()) {
        game->pushResolveRecord(record);
        if (offerNow) {
            game->addOffersToLastResolve(offers);
        }
    }
}

/// Applies the answer to a Backup prompt: the chosen creature gets the counters and, when it is another creature,
/// the SVar's animation. A grant the server can't run leaves the whole Backup to the players.
Response::ResponseCode answerEnterBackup(Server_Game *game,
                                         const rules::CardScriptLibrary *library,
                                         const PendingResolve &pending,
                                         Server_Player *controller,
                                         Server_Card *card,
                                         const rules::CardFace *face,
                                         const QStringList &keys,
                                         GameEventStorage &ges)
{
    QString unreadable;
    bool several = false;
    const rules::EtbBackup backup = backupOf(*face, unreadable, several);
    Server_Card *target = nullptr;
    bool stale = !backup.isValid() || several || keys.size() != 1;
    if (!stale) {
        for (Server_Card *candidate : backupCandidates(game, *library, card, controller)) {
            if (effectsupport::cardOptionKey(candidate) == keys.first()) {
                target = candidate;
            }
        }
        stale = !target;
    }
    if (stale) {
        game->closePrompt(Event_PromptClosed::STALE, QStringLiteral("the chosen creature can no longer be targeted"),
                          ges);
        return Response::RespContextError;
    }
    // Plan the grant before changing anything: a Backup the server can't finish stays entirely manual.
    EffectPlan grant;
    const QString grantReason =
        target == card ? QString() : planBackupGrant(game, *library, controller, card, target, *face, backup, grant);
    game->getEnterPrompts().onPromptAnswered(pending.promptId);
    game->closePrompt(Event_PromptClosed::ANSWERED, QString(), ges);
    if (!grantReason.isEmpty()) {
        refuse(game, controller, card, grantReason, ges, QStringLiteral("enters with Backup"));
        game->openDeferredEnterPrompt(ges);
        return Response::RespOk;
    }
    applyBackup(game, *library, controller, card, target, backup, grant, ges, true);
    game->openDeferredEnterPrompt(ges);
    return Response::RespOk;
}

} // namespace

std::optional<QList<Server_Card *>> enterExileCandidates(const rules::CardScriptLibrary &library,
                                                         const rules::EtbChooseSpec &spec,
                                                         Server_Player *controller)
{
    const rules::ValidSelector selector =
        rules::ValidSelector::parse(spec.link.param(QStringLiteral("ChangeType")).trimmed());
    QList<Server_Card *> candidates;
    const Server_CardZone *grave = controller->getZones().value(ZoneNames::GRAVE);
    for (Server_Card *card : grave ? grave->getCards() : QList<Server_Card *>()) {
        rules::CardFacts facts = serverrules::factsOf(library, card, true, false);
        facts.ownerKnown = true;
        facts.ownerId = controller->getPlayerId();
        facts.youOwn = true;
        const rules::Match match = selector.matches(facts);
        if (match == rules::Match::Yes) {
            candidates.append(card);
        } else if (match != rules::Match::No) {
            return std::nullopt;
        }
    }
    return candidates;
}

void exileAsEntered(Server_Game *game,
                    Server_Player *controller,
                    Server_Card *card,
                    Server_Card *chosen,
                    GameEventStorage &ges,
                    QList<ResolveUndoStep> &steps)
{
    QList<Server_Card *> remembered;
    if (chosen) {
        effecthandlers::makeGraveyardExileEffect(game, chosen, controller)->execute(ges, steps);
        remembered.append(chosen);
    }
    effecthandlers::makeRememberEffect(card, remembered, {}, effecthandlers::RememberMode::Replace)
        ->execute(ges, steps);
}

rules::BoardView
entryBoard(Server_Game *game, const rules::CardScriptLibrary &library, Server_Player *controller, Server_Card *card);

std::optional<int> evaluateEtbCopyGate(Server_Game *game,
                                       const rules::CardScriptLibrary &library,
                                       Server_Player *controller,
                                       Server_Card *card,
                                       const rules::CardFace &face,
                                       const rules::EtbCopySpec &spec)
{
    const rules::CountExpr gate = rules::CountExpr::parse(face.svars.value(spec.checkSvar), face.svars);
    return gate.evaluate(entryBoard(game, library, controller, card));
}

/// The board an as-it-enters amount reads, from @p controller's side.
rules::BoardView
entryBoard(Server_Game *game, const rules::CardScriptLibrary &library, Server_Player *controller, Server_Card *card)
{
    const QList<Server_Player *> all = serverrules::livePlayers(game);
    rules::BoardView board = serverrules::buildBoard(all, library, controller, card, true);
    board.yourTurn = game->getActivePlayer() == controller->getPlayerId();
    board.commanderCasts = serverrules::commanderCastCount(controller);
    board.turnHistory = serverrules::turnHistoryFor(game);
    board.viewerId = controller->getPlayerId();
    for (const Server_Player *other : all) {
        if (other != controller) {
            board.opponentIds.append(other->getPlayerId());
        }
    }
    return board;
}

std::optional<int> asEntersLifeCeiling(Server_Game *game,
                                       const rules::CardScriptLibrary &library,
                                       Server_Player *controller,
                                       Server_Card *card,
                                       const rules::CardFace &face,
                                       const rules::EtbChooseSpec &spec)
{
    const int life =
        controller->hasLifeCounter() ? qMax(0, serverrules::payableLife(controller, rules::LifePayment::NotACost)) : 0;
    if (spec.payLifeMax.isEmpty()) {
        return life;
    }
    const std::optional<int> cap = rules::CountExpr::parseAmount(spec.payLifeMax, face.svars)
                                       .evaluate(entryBoard(game, library, controller, card));
    if (!cap) {
        return std::nullopt;
    }
    return qBound(0, *cap, life);
}

std::optional<PendingResolve> evaluateEtbCopyPrompt(Server_Game *game,
                                                    const rules::CardScriptLibrary &library,
                                                    Server_Player *controller,
                                                    Server_Card *card,
                                                    GameEventStorage &ges,
                                                    bool &settled,
                                                    bool &refused)
{
    settled = false;
    refused = false;
    const rules::CardFace *face = serverrules::faceOf(library, card);
    if (!face) {
        return std::nullopt;
    }
    const rules::EtbCopySpec spec = rules::EtbCopySpec::parse(*face);
    if (!spec.present) {
        return std::nullopt;
    }
    if (rules::checkSupport(*face).etbVetoed) {
        return std::nullopt;
    }
    if (!spec.isReadable()) {
        refuse(game, controller, card, spec.unsupported.join(QStringLiteral(", ")), ges);
        settled = true;
        refused = true;
        return std::nullopt;
    }
    // T5B: the CountExpr a CheckSVar$ line names gates the question (Protean Raider: only if you attacked).
    if (!spec.checkSvar.isEmpty()) {
        const std::optional<int> value = evaluateEtbCopyGate(game, library, controller, card, *face, spec);
        if (!value) {
            refuse(game, controller, card, QStringLiteral("the server can't tell whether the copy condition holds"),
                   ges);
            settled = true;
            refused = true;
            return std::nullopt;
        }
        if (*value <= 0) {
            settled = true;
            return std::nullopt;
        }
    }
    bool blocked = false;
    const QList<Server_Card *> candidates =
        enterCopyCandidates(game, library, spec, controller, card, enteringWith(game, card), blocked);
    const bool grave = spec.clone.choiceZone == QLatin1String("Graveyard");
    if (candidates.isEmpty()) {
        if (blocked) {
            refuse(game, controller, card,
                   grave ? QStringLiteral("the server can't copy what is in a graveyard")
                         : QStringLiteral("the server can't copy what is on the battlefield"),
                   ges);
            refused = true;
        }
        settled = true;
        return std::nullopt;
    }
    PendingResolve pending = questionFor(controller, card);
    pending.spec.kind = PromptSpec::PickCards;
    pending.spec.min = spec.optional ? 0 : 1;
    pending.spec.max = 1;
    pending.spec.text =
        grave ? QStringLiteral("Choose a card in a graveyard for %1 to enter as a copy of").arg(card->getName())
              : QStringLiteral("Choose a permanent for %1 to enter as a copy of").arg(card->getName());
    pending.spec.text += enterCopyLeftOutText(blocked);
    for (const Server_Card *candidate : candidates) {
        PromptOption o;
        o.key = effectsupport::cardOptionKey(candidate);
        o.label = candidate->getName();
        o.playerId = candidate->getZone()->getPlayer()->getPlayerId();
        o.zoneName = candidate->getZone()->getName();
        o.cardId = candidate->getId();
        pending.spec.options.append(o);
    }
    return pending;
}

QList<Server_Card *> enterCopyCandidates(Server_Game *game,
                                         const rules::CardScriptLibrary &library,
                                         const rules::EtbCopySpec &spec,
                                         Server_Player *controller,
                                         const Server_Card *entering,
                                         const QSet<const Server_Card *> &notThereYet,
                                         bool &blocked)
{
    QList<Server_Card *> candidates;
    blocked = false;
    const bool grave = spec.clone.choiceZone == QLatin1String("Graveyard");
    for (Server_Player *player : serverrules::livePlayers(game)) {
        const Server_CardZone *zone = player->getZones().value(grave ? ZoneNames::GRAVE : ZoneNames::TABLE);
        for (Server_Card *card : zone ? zone->getCards() : QList<Server_Card *>()) {
            if (card == entering || notThereYet.contains(card) || !serverrules::exists(card)) {
                continue;
            }
            rules::CardFacts facts = serverrules::factsOf(library, card, player == controller, false);
            if (grave) {
                facts.ownerKnown = true;
                facts.youOwn = player == controller;
                facts.offBattlefield = true;
            }
            const rules::Match match = spec.clone.choicesSelector.matches(facts);
            if (match == rules::Match::No) {
                continue;
            }
            CopyOrigin origin;
            if (match == rules::Match::Yes && effecthandlers::copyOriginOf(library, card, origin).isEmpty()) {
                candidates.append(card);
            } else {
                blocked = true;
            }
        }
    }
    return candidates;
}

QString enterCopyLeftOutText(bool blocked)
{
    return blocked
               ? QStringLiteral(" (something here can't be copied by the server and is not listed; to copy that, do "
                                "it by hand)")
               : QString();
}

/// Molten Sentry: flips the coin as @p card enters and gives it the form of that face, as its own undoable record.
/// False when a branch can't be read, and nothing happened.
bool enterAsFlippedForm(Server_Game *game,
                        const rules::CardScriptLibrary &library,
                        const rules::CardFace &face,
                        const rules::EtbChooseSpec &spec,
                        Server_Player *controller,
                        Server_Card *card,
                        QList<ResolveUndoStep> &undoSteps,
                        GameEventStorage &ges)
{
    const int side = static_cast<int>(rng->rand(1, 2));
    rules::CopySpec form;
    if (!rules::CopySpec::parse(rules::ScriptAbility::parse(face.svars.value(spec.branchSvars.value(side - 1))),
                                face.svars, form)) {
        return false;
    }
    effecthandlers::makeUncalledCoinFlipEffect(controller, side)->execute(ges, undoSteps);
    effecthandlers::applyCloneCopy(card, controller, effecthandlers::ownCopyOrigin(library, card), ges, undoSteps,
                                   &form);
    if (form.setsPower && form.setsToughness) {
        // The face's own `*/*` is no base for the form's exception, so the form's P/T is written on the permanent.
        undoSteps.last().data.insert(QStringLiteral("beforePt"), card->getPT());
        controller->setCardAttrHelper(ges, controller->getPlayerId(), ZoneNames::TABLE, card->getId(), AttrPT,
                                      QStringLiteral("%1/%2").arg(form.setPower).arg(form.setToughness));
    }
    return true;
}

/// Sheltered Valley: sacrifices every other permanent matching @p spec's selector as @p card enters.
void sacrificeAllAsEntering(Server_Game *game,
                            const rules::CardScriptLibrary &library,
                            const rules::EtbChooseSpec &spec,
                            Server_Player *controller,
                            Server_Card *card,
                            ResolveRecord &record,
                            GameEventStorage &ges)
{
    const rules::ValidSelector selector = rules::ValidSelector::parse(spec.sacrificeAll);
    QList<Server_Card *> others;
    // The helper already drops the entering card and its batch (CR 614.13a), phased-out permanents (CR 702.26b) and any
    // CantSacrifice static, except one that only stops triggered abilities (the callers' ReplacementScope). Every other
    // permanent that matches is sacrificed (CR 701.21a), so a permanent whose match can't be told leaves the whole
    // sacrifice to the players, as SacrificeAll does: sacrificing the rest and silently keeping it would be wrong.
    for (Server_Card *other : sacrificeCandidates(game, library, spec.sacrificeAll, controller, card)) {
        const rules::Match match = selector.matches(serverrules::factsOf(library, other, true, false));
        if (match == rules::Match::Unknown) {
            refuse(game, controller, card, effectsupport::sweepUnknownReason(other, spec.sacrificeAll), ges,
                   QStringLiteral("enters sacrificing"));
            return;
        }
        if (match == rules::Match::Yes) {
            others.append(other);
        }
    }
    if (!others.isEmpty()) {
        sacrificeChosen(game, library, controller, others, record, ges);
    }
}

std::optional<PendingResolve> evaluateEtbChoicePrompt(Server_Game *game,
                                                      const rules::CardScriptLibrary &library,
                                                      Server_Player *controller,
                                                      Server_Card *card,
                                                      GameEventStorage &ges,
                                                      bool &settled,
                                                      bool &refused)
{
    settled = false;
    refused = false;
    const rules::CardFace *face = serverrules::faceOf(library, card);
    if (!face) {
        return std::nullopt;
    }
    const rules::EtbChooseSpec spec = rules::EtbChooseSpec::parse(*face);
    if (!spec.present) {
        return std::nullopt;
    }
    const QString what = QStringLiteral("enters with a choice");
    const bool vetoed = rules::checkSupport(*face).etbVetoed;
    if (vetoed || !spec.isReadable()) {
        refuse(game, controller, card, spec.refusalReason(card->getName(), vetoed ? kVetoedChoice : QString()), ges,
               what);
        settled = true;
        refused = true;
        return std::nullopt;
    }
    if (spec.coinFlip) {
        settled = true;
        ResolveRecord record;
        record.noSpell = true;
        record.spellName = QStringLiteral("Enters as a coin flip");
        record.casterPlayerId = controller->getPlayerId();
        if (enterAsFlippedForm(game, library, *face, spec, controller, card, record.steps, ges)) {
            recordChoiceWork(game, record);
        } else {
            refuse(game, controller, card, QStringLiteral("etbflip:branch"), ges, what);
            refused = true;
        }
        return std::nullopt;
    }
    if (!spec.sacrificeAll.isEmpty()) {
        settled = true;
        ResolveRecord record;
        record.noSpell = true;
        record.spellName = QStringLiteral("Sacrifices as it enters");
        record.casterPlayerId = controller->getPlayerId();
        sacrificeAllAsEntering(game, library, spec, controller, card, record, ges);
        if (!record.steps.isEmpty()) {
            recordChoiceWork(game, record);
        }
        return std::nullopt;
    }
    // Living Lore: exile a card from your graveyard as this enters and remember it; ask only between several.
    if (spec.exileChoice) {
        const auto candidates = enterExileCandidates(library, spec, controller);
        if (!candidates) {
            refuse(game, controller, card, QStringLiteral("a graveyard card can't be judged"), ges, what);
            settled = true;
            refused = true;
            return std::nullopt;
        }
        if (candidates->size() < 2) {
            exileWithOwnRecord(game, controller, card, candidates->value(0, nullptr), ges);
            settled = true;
            return std::nullopt;
        }
        PendingResolve pending = questionFor(controller, card);
        pending.enterChoice = true;
        pending.spec.kind = PromptSpec::PickCards;
        pending.spec.min = 1;
        pending.spec.max = 1;
        pending.spec.text = QStringLiteral("Choose a card to exile as %1 enters").arg(card->getName());
        appendCardOptions(pending.spec, *candidates);
        return pending;
    }
    // T5B: a GenericChoice of self-Clone forms (Primal Clay, Aquamorph Entity): the chooser picks one form.
    if (!spec.branchSvars.isEmpty()) {
        PendingResolve pending = questionFor(controller, card);
        if (spec.opponentChooses()) {
            // KW-TRIBUTE: the opponent answers. With several opponents the controller first picks which one decides.
            const QList<Server_Player *> opponents = serverrules::liveOpponents(game, controller);
            if (opponents.isEmpty()) {
                refuse(game, controller, card, QStringLiteral("there is no opponent to choose"), ges, what);
                settled = true;
                refused = true;
                return std::nullopt;
            }
            if (opponents.size() > 1) {
                pending.enterChoice = true;
                pending.spec.kind = PromptSpec::PickPlayer;
                pending.spec.min = 1;
                pending.spec.max = 1;
                pending.spec.text = QStringLiteral("Choose which opponent decides tribute for %1").arg(card->getName());
                for (Server_Player *p : opponents) {
                    pending.spec.options.append({QStringLiteral("p%1").arg(p->getPlayerId()),
                                                 QString::fromStdString(p->getUserInfo()->name()), p->getPlayerId()});
                }
                return pending;
            }
            pending.responderId = opponents.first()->getPlayerId();
        }
        pending.enterChoice = true;
        pending.spec.kind = PromptSpec::PickMode;
        pending.spec.min = 1;
        pending.spec.max = 1;
        pending.spec.text = spec.opponentChooses() ? QStringLiteral("Pay tribute for %1?").arg(card->getName())
                                                   : QStringLiteral("Choose what %1 enters as").arg(card->getName());
        for (const QString &name : spec.branchSvars) {
            const rules::ScriptAbility branch = rules::ScriptAbility::parse(face->svars.value(name));
            pending.spec.options.append({name, branch.param(QStringLiteral("SpellDescription"), name)});
        }
        return pending;
    }
    if (spec.playerChoice) {
        QList<int> live;
        for (Server_Player *p : serverrules::livePlayers(game)) {
            live.append(p->getPlayerId());
        }
        const QList<int> options = spec.choosablePlayerIds(live, controller->getPlayerId());
        if (options.isEmpty()) {
            refuse(game, controller, card, QStringLiteral("there is no player to choose"), ges, what);
            settled = true;
            refused = true;
            return std::nullopt;
        }
        if (options.size() == 1) { // nothing to ask
            ResolveRecord record;
            record.noSpell = true;
            record.spellName = QStringLiteral("Enters with a choice");
            record.casterPlayerId = controller->getPlayerId();
            effecthandlers::makeChosenPlayerEffect(card, options.first())->execute(ges, record.steps);
            recordChoiceWork(game, record);
            settled = true;
            return std::nullopt;
        }
        PendingResolve pending = questionFor(controller, card);
        pending.enterChoice = true;
        pending.spec.kind = PromptSpec::PickPlayer;
        pending.spec.min = 1;
        pending.spec.max = 1;
        pending.spec.text = spec.link.param(QStringLiteral("ChoiceTitle"),
                                            QStringLiteral("Choose a player for %1").arg(card->getName()));
        for (int id : options) {
            if (auto *p = qobject_cast<Server_Player *>(game->getPlayers().value(id))) {
                pending.spec.options.append(
                    {QStringLiteral("p%1").arg(id), QString::fromStdString(p->getUserInfo()->name()), id});
            }
        }
        return pending;
    }
    if (spec.evenOddChoice || spec.directionChoice) {
        PendingResolve pending = questionFor(controller, card);
        pending.enterChoice = true;
        pending.spec = spec.directionChoice
                           ? effecthandlers::enterDirectionPrompt(controller->getPlayerId(), card->getName())
                           : effecthandlers::enterEvenOddPrompt(controller->getPlayerId(), card->getName());
        return pending;
    }
    if (!spec.modeSvars.isEmpty()) {
        PendingResolve pending = questionFor(controller, card);
        pending.enterChoice = true;
        pending.spec = effecthandlers::enterModePrompt(spec, *face, controller->getPlayerId(), card->getName());
        return pending;
    }
    if (spec.numberChoice) {
        // A random number is drawn by the game; one with a single legal value needs no question either.
        if (spec.number.random || (!spec.number.unbounded && spec.number.min == spec.number.max)) {
            ResolveRecord record;
            record.noSpell = true;
            record.spellName = QStringLiteral("Enters with a choice");
            record.casterPlayerId = controller->getPlayerId();
            const int value =
                spec.number.random ? static_cast<int>(rng->rand(spec.number.min, spec.number.max)) : spec.number.min;
            effecthandlers::applyChosenNumber(card, controller, value, spec.secretNumber, ges, record.steps);
            recordChoiceWork(game, record);
            settled = true;
            return std::nullopt;
        }
        rules::EtbChooseSpec asked = spec;
        if (spec.payLife) {
            const std::optional<int> ceiling = asEntersLifeCeiling(game, library, controller, card, *face, spec);
            if (!ceiling) {
                refuse(game, controller, card, QStringLiteral("the life that may be paid can't be read"), ges, what);
                settled = true;
                refused = true;
                return std::nullopt;
            }
            asked.number.max = *ceiling;
            if (*ceiling == 0) { // nothing to pay
                ResolveRecord record;
                record.noSpell = true;
                record.spellName = QStringLiteral("Enters with a choice");
                record.casterPlayerId = controller->getPlayerId();
                effecthandlers::applyChosenNumber(card, controller, 0, false, ges, record.steps);
                recordChoiceWork(game, record);
                settled = true;
                return std::nullopt;
            }
        }
        PendingResolve pending = questionFor(controller, card);
        pending.enterChoice = true;
        pending.spec = effecthandlers::enterNumberPrompt(asked, controller->getPlayerId(), card->getName());
        return pending;
    }
    const QStringList creatureTypes = library.creatureTypes();
    const QStringList landTypes = library.landTypes();
    const rules::ChooseSpec choose = rules::ChooseSpec::parse(spec.link, &creatureTypes, nullptr, &landTypes);
    if (!choose.reasons.isEmpty()) {
        refuse(game, controller, card, choose.reasons.join(QStringLiteral(", ")), ges, what);
        settled = true;
        refused = true;
        return std::nullopt;
    }
    const bool isColor = choose.kind == rules::ChooseSpec::Color;
    const bool isName = choose.kind == rules::ChooseSpec::Name;
    if (choose.options.size() == 1) { // nothing to ask
        ResolveRecord record;
        record.noSpell = true;
        record.spellName = QStringLiteral("Enters with a choice");
        record.casterPlayerId = controller->getPlayerId();
        if (isName) {
            effecthandlers::applyCardName(card, controller, choose.options.first(), ges, record.steps);
        } else {
            effecthandlers::applyChoice(card, controller, isColor, choose.options.first(), ges, record.steps);
        }
        recordChoiceWork(game, record);
        settled = true;
        return std::nullopt;
    }
    PendingResolve pending = questionFor(controller, card);
    pending.enterChoice = true;
    pending.spec.kind = choose.open ? PromptSpec::PickText : PromptSpec::PickMode;
    pending.spec.min = 1;
    pending.spec.max = 1;
    pending.spec.text = isName    ? QStringLiteral("Choose a card name for %1").arg(card->getName())
                        : isColor ? QStringLiteral("Choose a color for %1").arg(card->getName())
                                  : QStringLiteral("Choose a type for %1").arg(card->getName());
    if (choose.open) {
        pending.spec.nameFilter = choose.validCards;
        if (!choose.promptText.isEmpty()) {
            pending.spec.text = choose.promptText;
        } else if (!choose.validDescription.isEmpty()) {
            pending.spec.text += QStringLiteral(" (%1)").arg(choose.validDescription);
        }
    }
    for (const QString &option : choose.options) {
        PromptOption o;
        o.key = option;
        o.label = option;
        pending.spec.options.append(o);
    }
    return pending;
}

QList<Server_Card *> handCardsToReveal(const rules::CardScriptLibrary &library,
                                       const QString &selectorText,
                                       Server_Player *controller,
                                       const rules::CardFacts &entering,
                                       const QSet<const Server_Card *> &excluded)
{
    QList<Server_Card *> candidates;
    const rules::ValidSelector selector = rules::ValidSelector::parse(selectorText);
    const Server_CardZone *hand = controller->getZones().value(ZoneNames::HAND);
    for (Server_Card *card : hand ? hand->getCards() : QList<Server_Card *>()) {
        if (excluded.contains(card)) {
            continue;
        }
        rules::CardFacts facts = serverrules::factsOf(library, card, true, false);
        facts.sourceTypeRef.known = entering.typesKnown;
        facts.sourceTypeRef.typesMutable = false;
        facts.sourceTypeRef.changeling = entering.changeling;
        facts.sourceTypeRef.types = entering.types;
        facts.typesMutable = false;
        if (selector.matches(facts) == rules::Match::Yes) {
            candidates.append(card);
        }
    }
    return candidates;
}

std::optional<PendingResolve> evaluateEtbDevourPrompt(Server_Game *game,
                                                      const rules::CardScriptLibrary &library,
                                                      Server_Player *controller,
                                                      Server_Card *card,
                                                      GameEventStorage &ges,
                                                      bool &settled,
                                                      bool &refused)
{
    settled = false;
    refused = false;
    const rules::CardFace *face = serverrules::faceOf(library, card);
    if (!face) {
        return std::nullopt;
    }
    QString devourUnreadable;
    bool devourSeveral = false;
    const rules::EtbDevour devour = devourOf(*face, devourUnreadable, devourSeveral);
    if (!devour.isValid() && devourUnreadable.isEmpty()) {
        return std::nullopt;
    }
    if (rules::checkSupport(*face).etbVetoed) {
        return std::nullopt;
    }
    if (!devour.isValid() || devourSeveral) {
        refuse(game, controller, card,
               devourSeveral ? QStringLiteral("more than one Devour keyword") : devourUnreadable, ges,
               QStringLiteral("devours"));
        settled = true;
        refused = true;
        return std::nullopt;
    }
    const QList<Server_Card *> candidates = devour.reveal
                                                ? revealCandidates(library, devour.selector, controller, card)
                                                : sacrificeCandidates(game, library, devour.selector, controller, card);
    if (candidates.isEmpty()) {
        if (!devour.reveal) {
            card->setDevoured(QList<rules::CardFacts>{}); // nothing to sacrifice: it devoured nothing
        }
        settled = true;
        return std::nullopt;
    }
    PendingResolve pending = questionFor(controller, card);
    pending.enterDevour = true;
    pending.spec.kind = PromptSpec::PickCards;
    pending.spec.min = 0;
    pending.spec.max = candidates.size();
    pending.spec.hidesAmounts = devour.reveal; // how many cards of the type are in hand is hidden information
    pending.spec.text =
        devour.reveal
            ? QStringLiteral("Reveal any number of cards from your hand that share a creature type with %1 (%2 +1/+1 "
                             "counter(s) each)")
                  .arg(card->getName())
                  .arg(devour.perCreature)
            : QStringLiteral("Sacrifice any number of permanents to devour %1 for %2 (%3 +1/+1 counter(s) each)")
                  .arg(devour.perCreature)
                  .arg(card->getName())
                  .arg(devour.perCreature);
    for (const Server_Card *candidate : candidates) {
        PromptOption o;
        o.key = effectsupport::cardOptionKey(candidate);
        o.label = candidate->getName();
        o.playerId = controller->getPlayerId();
        o.zoneName = devour.reveal ? ZoneNames::HAND : ZoneNames::TABLE;
        o.cardId = candidate->getId();
        pending.spec.options.append(o);
    }
    return pending;
}

std::optional<PendingResolve> evaluateEtbPayBeforePrompt(Server_Game *game,
                                                         const rules::CardScriptLibrary &library,
                                                         Server_Player *controller,
                                                         Server_Card *card,
                                                         GameEventStorage &ges,
                                                         bool &settled,
                                                         bool &refused)
{
    settled = false;
    refused = false;
    const rules::CardFace *face = serverrules::faceOf(library, card);
    if (!face) {
        return std::nullopt;
    }
    QStringList unreadable;
    bool several = false;
    const rules::ReplacementSpec::EnterPrompt spec = payBeforeOf(*face, unreadable, several);
    if (spec.kind != rules::ReplacementSpec::EnterPrompt::Kind::PayBefore && !several && unreadable.isEmpty()) {
        return std::nullopt;
    }
    if (rules::checkSupport(*face).etbVetoed) {
        return std::nullopt;
    }
    const QString what =
        spec.payDiscard ? QStringLiteral("enters with a discard") : QStringLiteral("enters with a sacrifice");
    if (several || spec.kind != rules::ReplacementSpec::EnterPrompt::Kind::PayBefore) {
        refuse(game, controller, card,
               several ? QStringLiteral("more than one enter sacrifice") : unreadable.join(QStringLiteral(", ")), ges,
               what);
        settled = true;
        refused = true;
        return std::nullopt;
    }
    const QList<Server_Card *> candidates =
        spec.payDiscard ? discardCandidates(library, spec.paySelector, controller)
                        : sacrificeCandidates(game, library, spec.paySelector, controller, card);
    if (spec.payDiscard) {
        // A graveyard replacement the server can't apply to a discarded card (anything but an exile redirect, or
        // an undecided one) leaves the discard to the player.
        for (const Server_Card *candidate : candidates) {
            effectsupport::AutomatedMoveOptions moveOptions;
            moveOptions.cause = effectsupport::DiscardCause::Effect;
            moveOptions.causeControllerId =
                controller->getPlayerId(); // the entering card's controller pays its own discard
            const effectsupport::AutomatedMoveResult move =
                effectsupport::automatedMove(library, serverrules::livePlayers(game), candidate, controller, controller,
                                             QStringLiteral("Hand"), QStringLiteral("Graveyard"), moveOptions);
            const effectsupport::MoveVerdict &verdict = move.verdict;
            const bool toExile =
                effectsupport::exileRedirect(verdict) && !verdict.shuffle && !verdict.madness && !verdict.reveal;
            if (!move.refusal.isEmpty() || verdict.blocker || (verdict.redirector && !toExile)) {
                refuse(game, controller, card,
                       QStringLiteral("%1 changes where a discarded card goes")
                           .arg((verdict.blocker ? verdict.blocker : verdict.redirector)->getName()),
                       ges, what);
                settled = true;
                refused = true;
                return std::nullopt;
            }
        }
    }
    PendingResolve pending = questionFor(controller, card);
    pending.enterPayBefore = true;
    pending.spec.kind = PromptSpec::PickCards;
    pending.spec.min = 0;
    pending.spec.max = qMin(spec.payAmount, candidates.size());
    pending.spec.text =
        spec.payDiscard ? QStringLiteral("Discard a card to keep %1, or it goes to the graveyard").arg(card->getName())
        : candidates.isEmpty()
            ? QStringLiteral("%1 enters: sacrifice %2 permanent(s) or it goes to the graveyard (none to sacrifice)")
                  .arg(card->getName())
                  .arg(spec.payAmount)
            : QStringLiteral("Sacrifice exactly %1 permanent(s) to keep %2, or it goes to the graveyard")
                  .arg(spec.payAmount)
                  .arg(card->getName());
    for (const Server_Card *candidate : candidates) {
        PromptOption o;
        o.key = effectsupport::cardOptionKey(candidate);
        o.label = candidate->getName();
        o.playerId = controller->getPlayerId();
        o.zoneName = spec.payDiscard ? ZoneNames::HAND : ZoneNames::TABLE;
        o.cardId = candidate->getId();
        pending.spec.options.append(o);
    }
    return pending;
}

std::optional<PendingResolve> evaluateEtbBackupPrompt(Server_Game *game,
                                                      const rules::CardScriptLibrary &library,
                                                      Server_Player *controller,
                                                      Server_Card *card,
                                                      GameEventStorage &ges,
                                                      bool &settled,
                                                      bool &refused)
{
    settled = false;
    refused = false;
    const rules::CardFace *face = serverrules::faceOf(library, card);
    if (!face) {
        return std::nullopt;
    }
    QString unreadable;
    bool several = false;
    const rules::EtbBackup backup = backupOf(*face, unreadable, several);
    if (!backup.isValid() && unreadable.isEmpty()) {
        return std::nullopt;
    }
    if (rules::checkSupport(*face).etbVetoed) {
        return std::nullopt;
    }
    const QString what = QStringLiteral("enters with Backup");
    if (!backup.isValid() || several) {
        refuse(game, controller, card, several ? QStringLiteral("more than one Backup keyword") : unreadable, ges,
               what);
        settled = true;
        refused = true;
        return std::nullopt;
    }
    const QStringList grantProblems = rules::backupGrantProblems(backup.svar, face->svars);
    if (!grantProblems.isEmpty()) {
        refuse(game, controller, card, grantProblems.join(QStringLiteral(", ")), ges, what);
        settled = true;
        refused = true;
        return std::nullopt;
    }
    const QList<Server_Card *> candidates = backupCandidates(game, library, card, controller);
    if (candidates.isEmpty()) {
        settled = true; // nothing it may target: nothing to ask or do
        return std::nullopt;
    }
    if (candidates.size() == 1) {
        // No choice to make: apply it to the one creature it may target (the source itself, usually).
        Server_Card *only = candidates.first();
        EffectPlan grant;
        const QString reason =
            only == card ? QString() : planBackupGrant(game, library, controller, card, only, *face, backup, grant);
        if (!reason.isEmpty()) {
            refuse(game, controller, card, reason, ges, what);
            settled = true;
            refused = true;
            return std::nullopt;
        }
        applyBackup(game, library, controller, card, only, backup, grant, ges, false);
        settled = true;
        return std::nullopt;
    }
    if (candidates.size() > 40) {
        refuse(game, controller, card, QStringLiteral("more than 40 creatures to choose from"), ges, what);
        settled = true;
        refused = true;
        return std::nullopt;
    }
    PendingResolve pending = questionFor(controller, card);
    pending.enterBackup = true;
    pending.spec.kind = PromptSpec::PickCards;
    pending.spec.min = 1;
    pending.spec.max = 1;
    pending.spec.text = QStringLiteral("Choose the creature that gets %1 +1/+1 counter(s) from %2's Backup")
                            .arg(backup.count)
                            .arg(card->getName());
    for (const Server_Card *candidate : candidates) {
        PromptOption o;
        o.key = effectsupport::cardOptionKey(candidate);
        o.label = candidate->getName();
        o.playerId = candidate->getZone()->getPlayer()->getPlayerId();
        o.zoneName = ZoneNames::TABLE;
        o.cardId = candidate->getId();
        pending.spec.options.append(o);
    }
    return pending;
}

/// KW-SNEAK: a permanent cast for its Sneak cost enters tapped and attacking the defender of the attacker
/// returned to pay for it (rule 508.4). The payment recorded the payer and defender under the spell's id in the same
/// map ninjutsu uses; the entry is dropped once the permanent has entered. Card ids are only unique per player, so
/// the payer is part of the key and the lookup stays on the payer's battlefield.
static void applySneakEnter(Server_Game *game, GameEventStorage &ges)
{
    CombatState &combatState = game->getCombat();
    if (combatState.getNinjutsuDefenders().isEmpty()) {
        return;
    }
    const QMap<QPair<int, int>, QPair<int, int>> pending = combatState.getNinjutsuDefenders();
    for (auto it = pending.cbegin(); it != pending.cend(); ++it) {
        auto *owner = qobject_cast<Server_Player *>(game->getPlayers().value(it.key().first, nullptr));
        Server_CardZone *table = owner ? owner->getZones().value(ZoneNames::TABLE, nullptr) : nullptr;
        Server_Card *card = table ? table->getCard(it.key().second) : nullptr;
        if (!card) {
            continue; // still on the stack (or gone): not a permanent that entered
        }
        combatState.clearNinjutsuDefender(it.key().first, it.key().second);
        if (it.value().first < 0) {
            continue;
        }
        // Tapped first, so the attack's changed event carries it.
        enterTapped(owner, card, ges);
        if (combat::enterAttacking(game, ges, owner, card, it.value().first, it.value().second).isEmpty()) {
            gaplog::noteResolveGap(game, QStringLiteral("sneak:no-defender"), card->getName(), {}, {},
                                   QStringLiteral("the attacker's defender is gone; the permanent is not attacking"),
                                   QStringLiteral("enter"));
        }
    }
}

void offerEnterCopies(Server_Game *game, GameEventStorage &ges)
{
    EnterBatch::run(game, ges, true);
    applySneakEnter(game, ges);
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
    notice.set_card_name(effecthandlers::nameOf(card).toStdString());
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

Server_Card *EnterPromptQueue::presentTurnUpCard(const Server_Game *game, const TurnUpEntry &entry)
{
    auto *card = qobject_cast<Server_Card *>(entry.card.data());
    Server_CardZone *zone = card ? card->getZone() : nullptr;
    auto *controller = zone ? qobject_cast<Server_Player *>(zone->getPlayer()) : nullptr;
    const bool here = controller && !controller->getConceded() &&
                      game->getPlayers().value(controller->getPlayerId(), nullptr) == controller &&
                      zone->getName() == QLatin1String(ZoneNames::TABLE) && zone->getCards().contains(card) &&
                      card->getZoneChanges() == entry.zoneChanges && !card->getFaceDown() &&
                      (!entry.transform || card->getActiveFace() == entry.face);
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

int EnterPromptQueue::indexOfTurnUp(int promptId) const
{
    for (int i = 0; i < turnUps.size(); ++i) {
        if (turnUps[i].promptId != 0 && turnUps[i].promptId == promptId) {
            return i;
        }
    }
    return -1;
}

Server_Card *EnterPromptQueue::cardOf(const Server_Game *game, const PendingResolve &pending) const
{
    if (pending.turnUpChoice) {
        const int index = indexOfTurnUp(pending.promptId);
        Server_Card *card = index >= 0 ? presentTurnUpCard(game, turnUps[index]) : nullptr;
        // Under another player's control by now: the question was its old controller's.
        return card && card->getZone()->getPlayer()->getPlayerId() == pending.casterId ? card : nullptr;
    }
    const int index = indexOfPrompt(pending.promptId);
    Server_Card *card = index >= 0 ? presentCard(game, entries[index]) : nullptr;
    // Under another player's control by now: the question was its old controller's.
    return card && card->getZone()->getPlayer()->getPlayerId() == pending.casterId ? card : nullptr;
}

void EnterPromptQueue::holdPlan(Server_Game *game,
                                Server_Card *card,
                                const EnterPlan &plan,
                                const std::optional<PendingResolve> &tapQuestion,
                                bool promptFresh)
{
    const QSet<const Server_Card *> together = enteringWith(game, card);
    const std::optional<TriggerEvent> event = game->takeEnteredEvent(card);
    if (!event) {
        return;
    }
    Entry entry;
    entry.event = *event;
    entry.event.enterHeld = true;
    entry.plan = plan;
    entry.tapQuestion = tapQuestion;
    entry.promptFresh = promptFresh && tapQuestion.has_value();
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

void EnterPromptQueue::hold(Server_Game *game, Server_Card *card, const std::optional<PendingResolve> &tapQuestion)
{
    TriggerEvent synthetic;
    for (const QPointer<QObject> &enteredCard : game->enteredCards()) {
        if (enteredCard.data() == card) {
            synthetic.subject = enteredCard;
            synthetic.subjectZoneChanges = card->getZoneChanges();
            synthetic.token = card->getDestroyOnZoneChange();
            break;
        }
    }
    holdPlan(game, card, EnterPlan::fromEvent(game, synthetic), tapQuestion);
}

bool EnterPromptQueue::holdTurnUp(Server_Game *game, Server_Card *card, bool paid)
{
    const rules::CardScriptLibrary *library = game && game->getAutomateCardEffects() && game->getRoom()
                                                  ? game->getRoom()->getServer()->getCardScriptLibrary()
                                                  : nullptr;
    const rules::CardFace *face = library && card ? serverrules::faceOf(*library, card) : nullptr;
    if (!face || card->getFaceDown()) {
        return false;
    }
    bool asks = false;
    for (const rules::ScriptAbility &line : face->replacements) {
        asks = asks || rules::ReplacementSpec::parse(*face, line).kind == rules::ReplacementSpec::TurnFaceUpPromptLine;
    }
    if (!asks) {
        return false;
    }
    TurnUpEntry entry;
    entry.card = card;
    entry.zoneChanges = card->getZoneChanges();
    entry.playerId = card->getZone()->getPlayer()->getPlayerId();
    entry.paid = paid;
    turnUps.append(entry);
    return true;
}

bool EnterPromptQueue::holdTransform(Server_Game *game, Server_Card *card)
{
    const rules::CardScriptLibrary *library = game && game->getAutomateCardEffects() && game->getRoom()
                                                  ? game->getRoom()->getServer()->getCardScriptLibrary()
                                                  : nullptr;
    const rules::CardFace *face = library && card ? serverrules::faceOf(*library, card) : nullptr;
    if (!face || card->getFaceDown() || !effecthandlers::hasTransformLines(*face)) {
        return false;
    }
    TurnUpEntry entry;
    entry.card = card;
    entry.zoneChanges = card->getZoneChanges();
    entry.playerId = card->getZone()->getPlayer()->getPlayerId();
    entry.transform = true;
    entry.face = card->getActiveFace();
    turnUps.append(entry);
    return true;
}

bool EnterPromptQueue::answerTransform(int promptId, const QStringList &keys)
{
    const int index = indexOfTurnUp(promptId);
    if (index < 0 || !turnUps[index].transform) {
        return false;
    }
    turnUps[index].answers.append(keys);
    return true;
}

bool EnterPromptQueue::hasPendingTurnUp(const Server_Card *card) const
{
    for (const TurnUpEntry &entry : turnUps) {
        if (entry.card.data() == card) {
            return true;
        }
    }
    return false;
}

void EnterPromptQueue::onCopyAnswered(int promptId, bool copied, bool intoPlayTapped)
{
    const int index = indexOfPrompt(promptId);
    if (index < 0) {
        return;
    }
    Entry &entry = entries[index];
    if (!entry.plan.pendingLineKey.isEmpty()) {
        entry.plan.usedLines.insert(entry.plan.pendingLineKey);
        entry.plan.pendingLineKey.clear();
    }
    if (copied) {
        ++entry.plan.copyCount;
        entry.plan.tapDecided = false;
        if (intoPlayTapped) {
            entry.plan.effectTapped = true;
        }
    }
}

void EnterPromptQueue::onPromptAnswered(int promptId)
{
    const int index = indexOfPrompt(promptId);
    if (index < 0) {
        return;
    }
    Entry &entry = entries[index];
    if (!entry.plan.pendingLineKey.isEmpty()) {
        entry.plan.usedLines.insert(entry.plan.pendingLineKey);
        entry.plan.pendingLineKey.clear();
    }
}

void EnterPromptQueue::markNotEntered(int promptId)
{
    const int index = indexOfPrompt(promptId);
    if (index >= 0) {
        entries[index].neverEntered = true;
    }
}

void EnterPromptQueue::onTapUnlessAnswered(int promptId, bool paidOrRevealed)
{
    const int index = indexOfPrompt(promptId);
    if (index < 0) {
        return;
    }
    Entry &entry = entries[index];
    if (!entry.plan.pendingLineKey.isEmpty()) {
        entry.plan.usedLines.insert(entry.plan.pendingLineKey);
        entry.plan.pendingLineKey.clear();
    }
    entry.plan.tapDecided = true;
    entry.plan.finalTapped = !paidOrRevealed;
}

void EnterPromptQueue::closed(Server_Game *game, const PendingResolve &pending, bool answered, GameEventStorage &ges)
{
    if (pending.turnUpChoice) {
        const int turnUp = indexOfTurnUp(pending.promptId);
        if (turnUp < 0) {
            return;
        }
        if (turnUps[turnUp].transform) {
            TurnUpEntry &waiting = turnUps[turnUp];
            waiting.promptId = 0;
            waiting.settled = !answered; // answered: advance() plans it again with the answer
            Server_Card *card = answered ? nullptr : presentTurnUpCard(game, waiting);
            if (card) {
                effecthandlers::emitManualEnterNotice(
                    ges, waiting.playerId, card,
                    QStringLiteral("the question it asks as it transforms was not answered; do it by hand"));
            }
            return;
        }
        TurnUpEntry entry = turnUps.takeAt(turnUp);
        entry.answered = answered;
        entry.settled = true;
        finishTurnUp(game, entry, ges);
        return;
    }
    const int index = indexOfPrompt(pending.promptId);
    if (index < 0) {
        return;
    }
    Entry &entry = entries[index];
    entry.promptId = 0;
    entry.promptFresh = false;
    entry.settled = true;
    entry.promptAnswered = true;
    entry.recordsAtAnswer = game->getResolveDepth();
    if (answered) {
        return;
    }
    if (!entry.plan.pendingLineKey.isEmpty()) {
        entry.plan.usedLines.insert(entry.plan.pendingLineKey);
        entry.plan.pendingLineKey.clear();
    }
    Server_Card *card = presentCard(game, entry);
    auto *controller = card ? qobject_cast<Server_Player *>(card->getZone()->getPlayer()) : nullptr;
    if (!controller) {
        return;
    }
    if (pending.enterPayBefore) {
        // T6: an unanswered sacrifice question takes the "if you don't" branch: the card goes to the graveyard, and
        // since it never entered, its held Entered event is not offered.
        if (const rules::CardScriptLibrary *library = game->getRoom()->getServer()->getCardScriptLibrary()) {
            if (!finishPayBefore(game, *library, controller, card, {}, 1, ges)) {
                entry.neverEntered = true;
            }
        }
    } else if (pending.enterAttachHost) {
        entry.plan.manualFallback = true;
        refuse(game, controller, card, QStringLiteral("the question was not answered"), ges,
               QStringLiteral("enters attached"));
    } else if (!pending.enterCopy) {
        entry.plan.tapDecided = true;
        entry.plan.finalTapped = true;
    } else if (pending.spec.min == 0) {
        // Optional copy or devour declined/timed out: fall through to remaining 616.1e checks.
        if (pending.enterDevour && !pending.spec.hidesAmounts) {
            card->setDevoured(QList<rules::CardFacts>{}); // declined: it devoured nothing (not unrecorded)
        }
    } else {
        entry.plan.manualFallback = true;
        refuse(game, controller, card, QStringLiteral("the question was not answered"), ges,
               pending.enterChoice   ? QStringLiteral("enters with a choice")
               : pending.enterBackup ? QStringLiteral("enters with Backup")
                                     : QStringLiteral("enters as a copy"));
    }
}

void EnterPromptQueue::dropUndone(const Server_Game *game)
{
    entries.removeIf([game](const Entry &entry) { return !presentCard(game, entry); });
}

void EnterPromptQueue::noteRefusedPlan(const EnterPlan &plan)
{
    for (EnterPlan &existing : refusedPlans) {
        if (existing.card == plan.card && existing.zoneChanges == plan.zoneChanges) {
            existing = plan;
            return;
        }
    }
    refusedPlans.append(plan);
}

std::optional<EnterPlan> EnterPromptQueue::takeRefusedPlan(const Server_Card *card, int zoneChanges)
{
    for (int i = 0; i < refusedPlans.size(); ++i) {
        if (refusedPlans[i].card == card && refusedPlans[i].zoneChanges == zoneChanges) {
            return refusedPlans.takeAt(i);
        }
    }
    return std::nullopt;
}

void EnterPromptQueue::clearRefusedPlans()
{
    refusedPlans.clear();
}

int EnterPromptQueue::nextToAsk(const Server_Game *game) const
{
    // An active player who has just left still has a seat to count from (CR 800.4m).
    const QList<int> seats = game->seatsFrom(game->getActivePlayer(), game->turnOrderStep());
    const auto rankOf = [&](const Entry &entry) {
        const Server_Card *card = presentCard(game, entry);
        const int id =
            card && card->getZone() && card->getZone()->getPlayer() ? card->getZone()->getPlayer()->getPlayerId() : -1;
        const qsizetype at = seats.indexOf(id);
        return at < 0 ? 0 : int(at);
    };
    const auto inProgress = [](const Entry &entry) { return entry.cardAnswerRecord > 0 || entry.promptAnswered; };
    int best = -1;
    for (int i = 0; i < entries.size(); ++i) {
        if (best < 0 || entries[i].batch < entries[best].batch) {
            best = i;
            continue;
        }
        if (entries[i].batch == entries[best].batch) {
            const int rI = rankOf(entries[i]);
            const int rBest = rankOf(entries[best]);
            if (rI < rBest || (rI == rBest && inProgress(entries[i]) && !inProgress(entries[best]))) {
                best = i;
            }
        }
    }
    return best;
}

bool EnterPromptQueue::reEvaluateNextPrompt(Server_Game *game, Entry &entry, GameEventStorage &ges)
{
    const rules::CardScriptLibrary *library =
        game->getAutomateCardEffects() ? game->getRoom()->getServer()->getCardScriptLibrary() : nullptr;
    Server_Card *card = presentCard(game, entry);
    auto *controller = card ? qobject_cast<Server_Player *>(card->getZone()->getPlayer()) : nullptr;
    if (!library || !controller || card->getFaceDown() || (entry.plan.manualFallback && !entry.plan.onlyHostLeft)) {
        entry.tapQuestion.reset();
        entry.promptFresh = false;
        return false;
    }

    serverrules::BoardEvalScope evalScope(game, *library);

    if (std::optional<PendingResolve> q =
            EnterBatch::evaluateCopyOrChoiceOrDevour(game, *library, controller, card, entry.plan, ges)) {
        entry.tapQuestion = q;
        entry.promptFresh = true;
        return true;
    }

    const rules::CardFace *face = serverrules::faceOf(*library, card);
    if (!face) {
        entry.tapQuestion.reset();
        entry.promptFresh = false;
        return false;
    }

    if (!rules::checkSupport(*face).etbVetoed && !entry.plan.manualFallback) {
        card->setEtbReplacementApplied(true);
    }

    if (!entry.plan.manualFallback || entry.plan.onlyHostLeft) {
        const QSet<const Server_Card *> enteringSet = enteringWith(game, card);
        if (std::optional<PendingResolve> q = EnterBatch::evaluateTapAndUntap(game, *library, controller, card, *face,
                                                                              enteringSet, entry.plan, ges)) {
            entry.tapQuestion = q;
            entry.promptFresh = true;
            return true;
        }
    }

    entry.tapQuestion.reset();
    entry.promptFresh = false;
    return false;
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
    if (!entry.promptFresh) {
        reEvaluateNextPrompt(game, entry, ges);
    }
    entry.promptFresh = false;
    std::optional<PendingResolve> question = entry.tapQuestion;
    entry.tapQuestion.reset();
    if (!question) {
        return;
    }
    question->promptId = game->newPromptId();
    question->deadline = game->promptDeadline();
    entry.settled = false;
    entry.promptId = question->promptId;
    game->openPrompt(*question, ges);
}

void EnterPromptQueue::finishEntry(Server_Game *game, Entry &entry, GameEventStorage &ges)
{
    // The running command's own events are put aside: they are offered when that command is done.
    const QList<TriggerEvent> commandEvents = game->takeTriggerEvents();
    TriggerEvent event = entry.event;
    event.enterReplaced = true;
    if (!entry.neverEntered) {
        game->setTriggerEvents({event});
    }
    if (game->getResolveDepth() > entry.recordsAtAnswer) {
        entry.cardAnswerRecord = game->getResolveDepth();
    }
    QList<QPair<int, int>> offers;
    QList<ResolveUndoStep> steps;
    finishingBatch = entry.batch;
    const rules::CardScriptLibrary *library =
        game->getAutomateCardEffects() ? game->getRoom()->getServer()->getCardScriptLibrary() : nullptr;
    if (Server_Card *card = presentCard(game, entry)) {
        auto *controller = qobject_cast<Server_Player *>(card->getZone()->getPlayer());
        const rules::CardFace *face = library && !card->getFaceDown() ? serverrules::faceOf(*library, card) : nullptr;
        std::optional<SagaLoreWatch> ownWatch;
        if (!game->getSagaLoreWatchOpen()) {
            ownWatch.emplace(game);
        }
        const QMap<int, int> countersBefore = card->getCounters();
        const bool tappedBefore = card->getTapped();
        const bool preparedBefore = card->isPrepared();
        const bool doesntUntapBefore = card->getDoesntUntap();
        const bool doesntUntapOnceBefore = card->getDoesntUntapOnce();
        if (library && controller && face) {
            if (!rules::checkSupport(*face).etbVetoed && !entry.plan.manualFallback) {
                card->setEtbReplacementApplied(true);
            }
            EnterBatch::applyNonInteractive(game, *library, controller, card, entry.plan, enteringWith(game, card),
                                            ges);
            if (event.token) {
                EnterBatch::refreshTokenHistory(game, *library, card);
            }
        }
        game->refreshEnteredFacts(ges);
        offerSagaEntry(game, game->enteredCards(), ges, &offers);
        const int playerId = card->getZone()->getPlayer()->getPlayerId();
        const QMap<int, int> countersAfter = card->getCounters();
        for (auto it = countersAfter.cbegin(); it != countersAfter.cend(); ++it) {
            const int added = it.value() - countersBefore.value(it.key(), 0);
            if (added != 0) {
                ResolveUndoStep step;
                step.kind = ResolveUndoStep::CardCounter;
                step.playerId = playerId;
                step.cardId = card->getId();
                step.counterId = it.key();
                step.counterType = card->getCounterType(it.key());
                step.delta = added;
                steps.append(step);
            }
        }
        if (card->getTapped() != tappedBefore) {
            ResolveUndoStep tapStep = effecthandlers::handlerStep(QStringLiteral("TapUntap"), playerId, card->getId());
            tapStep.tappedBefore = tappedBefore;
            steps.append(tapStep);
        }
        if (!preparedBefore && card->isPrepared()) {
            ResolveUndoStep prepStep =
                effecthandlers::handlerStep(QStringLiteral("AlterAttribute"), playerId, card->getId());
            prepStep.data.insert(QStringLiteral("attribute"), QStringLiteral("Prepared"));
            prepStep.data.insert(QStringLiteral("before"), false);
            steps.append(prepStep);
        }
        if (!doesntUntapBefore && card->getDoesntUntap()) {
            ResolveUndoStep noUntapStep;
            noUntapStep.kind = ResolveUndoStep::EotBuff;
            noUntapStep.playerId = playerId;
            noUntapStep.cardId = card->getId();
            noUntapStep.data.insert(QStringLiteral("hadDoesntUntap"), doesntUntapBefore);
            noUntapStep.data.insert(QStringLiteral("hadDoesntUntapOnce"), doesntUntapOnceBefore);
            steps.append(noUntapStep);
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
    // One undo takes back the answer and all replacements/offers that came of it; an answer without a card-local record
    // attaches only offers to the resolve that put the card there (whose own undo removes the card).
    if (entry.cardAnswerRecord > 0) {
        const bool joined = game->addToResolve(entry.cardAnswerRecord, offers, steps);
        // The answer's tap, counters and offers now ride on that record: the command answering the prompt makes no
        // Snapshot entry of them too, or undo would take them back twice (#2458). Only when something was joined, so
        // a command that merely cancelled the prompt (the card left the battlefield) keeps its own entry. So does one
        // whose record is gone (#3695).
        if (joined && (!steps.isEmpty() || !offers.isEmpty())) {
            undoentries::noteJoinedRecord(game);
        }
    } else {
        game->addToResolve(entry.originRecord, offers, {});
    }
}

namespace
{
/// Whether @p pending asks about a spell or ability on its caster's stack that is no longer there. A resolve that has
/// run its first part (paused) is not counted: it goes on without its card.
bool stackCardGone(const Server_Game *game, const PendingResolve &pending)
{
    const bool aboutStackCard = pending.cardId >= 0 && !pending.paused && !pending.enterCopy &&
                                !pending.optionalUntap && !pending.openingHand && pending.enterTapUnlessLife <= 0 &&
                                !pending.enterTapUnlessReveal && !pending.madness && !pending.miracle;
    if (!aboutStackCard) {
        return false;
    }
    const Server_AbstractPlayer *caster = game->getPlayer(pending.casterId);
    Server_CardZone *stack = caster ? caster->getZones().value(ZoneNames::STACK) : nullptr;
    return !stack || !stack->getCard(pending.cardId);
}
} // namespace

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
        if (open && stackCardGone(game, *open)) {
            // Moved off the stack by hand (#4596). Left open, it would keep the card's own enter question waiting.
            game->closePrompt(Event_PromptClosed::STALE, QStringLiteral("the spell is no longer on the stack"), ges);
            open = game->getPendingResolve();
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
            Entry &entry = entries[done];
            if (game->getResolveDepth() > entry.recordsAtAnswer) {
                entry.cardAnswerRecord = game->getResolveDepth();
                entry.recordsAtAnswer = game->getResolveDepth();
            }
            if (presentCard(game, entry) && reEvaluateNextPrompt(game, entry, ges)) {
                entry.settled = false;
                entry.promptId = 0;
                continue;
            }
            Entry finished = entries.takeAt(done);
            finishEntry(game, finished, ges);
            continue;
        }
        if (open) {
            break;
        }
        if (entries.isEmpty()) {
            advanceTurnUps(game, ges); // T8-511: a turn-up question waits for the enter ones
            break;
        }
        ask(game, entries[nextToAsk(game)], ges);
    }
    advancing = false;
}

void EnterPromptQueue::advanceTurnUps(Server_Game *game, GameEventStorage &ges)
{
    while (true) {
        if (game->getPendingResolve()) {
            return;
        }
        for (TurnUpEntry &entry : turnUps) {
            if (!entry.settled && !presentTurnUpCard(game, entry)) {
                entry.settled = true; // it left: nothing is asked about it any more
            }
        }
        int settled = -1;
        for (int i = 0; i < turnUps.size() && settled < 0; ++i) {
            if (turnUps[i].settled) {
                settled = i;
            }
        }
        if (settled >= 0) {
            TurnUpEntry entry = turnUps.takeAt(settled);
            finishTurnUp(game, entry, ges);
            continue;
        }
        if (turnUps.isEmpty()) {
            return;
        }
        askTurnUp(game, turnUps.first(), ges);
        if (game->getPendingResolve()) {
            return;
        }
        // nothing was asked: the entry is settled and finished on the next pass
    }
}

void EnterPromptQueue::askTurnUp(Server_Game *game, TurnUpEntry &entry, GameEventStorage &ges)
{
    const rules::CardScriptLibrary *library = game->getAutomateCardEffects() && game->getRoom()
                                                  ? game->getRoom()->getServer()->getCardScriptLibrary()
                                                  : nullptr;
    Server_Card *card = presentTurnUpCard(game, entry);
    auto *controller = card ? qobject_cast<Server_Player *>(card->getZone()->getPlayer()) : nullptr;
    entry.settled = true;
    if (!library || !card || !controller) {
        return;
    }
    if (entry.transform) {
        runTransform(game, entry, ges);
        return;
    }
    std::optional<PendingResolve> question = turnUpQuestionFor(game, *library, controller, card, ges);
    if (!question) {
        return; // nothing to ask: it turns up with no choice
    }
    question->promptId = game->newPromptId();
    question->deadline = game->promptDeadline();
    entry.promptId = question->promptId;
    entry.settled = false;
    game->openPrompt(*question, ges);
}

void EnterPromptQueue::runTransform(Server_Game *game, TurnUpEntry &entry, GameEventStorage &ges)
{
    Server_Card *card = presentTurnUpCard(game, entry);
    auto *controller = qobject_cast<Server_Player *>(card->getZone()->getPlayer());
    const rules::CardScriptLibrary &library = *game->getRoom()->getServer()->getCardScriptLibrary();
    const rules::CardFace *face = serverrules::faceOf(library, card);
    if (!face) {
        return;
    }
    PromptCursor cursor(entry.answers);
    QList<std::shared_ptr<PlannedEffect>> planned;
    QString reason;
    {
        // Planning only reads the board; the scope ends before anything changes it.
        const serverrules::BoardEvalScope evalScope(game, library);
        EffectPlanContext ctx = effectsupport::makePlanContext(game, library, controller, nullptr, card, &face->svars,
                                                               serverrules::livePlayers(game));
        ctx.ask = [&cursor](const PromptSpec &spec, QStringList &keys) { return cursor.ask(spec, keys); };
        reason = effecthandlers::planTransformLines(ctx, card, controller, *face, planned);
    }
    if (reason.isEmpty()) {
        reason = cursor.refusal;
    }
    if (!reason.isEmpty()) {
        // The permanent has already turned, so nothing can be refused: the players are told what is left to them.
        effecthandlers::emitManualEnterNotice(ges, controller->getPlayerId(), card, reason);
        return;
    }
    if (cursor.needed.valid) {
        PendingResolve question = questionFor(controller, card);
        question.turnUpChoice = true;
        question.spec = cursor.needed;
        question.responderId = cursor.needed.responderId >= 0 ? cursor.needed.responderId : controller->getPlayerId();
        question.promptId = game->newPromptId();
        question.deadline = game->promptDeadline();
        entry.promptId = question.promptId;
        entry.settled = false;
        game->openPrompt(question, ges);
        return;
    }
    QList<ResolveUndoStep> steps;
    for (const std::shared_ptr<PlannedEffect> &effect : planned) {
        effect->execute(ges, steps);
    }
    serverrules::invalidateActiveEvalCache(game);
    if (!steps.isEmpty()) {
        // Undone with the resolve that turned it (day becoming night by an effect). In any other command its own
        // snapshot entry is the undo unit.
        game->addToResolve(game->getCommandResolveDepth(), {}, steps);
    }
}

void EnterPromptQueue::finishTurnUp(Server_Game *game, TurnUpEntry &entry, GameEventStorage &ges)
{
    if (entry.transform) {
        if (Server_Card *card = presentTurnUpCard(game, entry)) {
            game->noteCardEvent(rules::TriggerSpec::Event::Transformed, card);
        }
        game->offerTriggers(ges);
        return;
    }
    if (Server_Card *card = presentTurnUpCard(game, entry)) {
        // A paid flip (the morph or disguise special action) is its controller's own doing (ValidCause$); a plain
        // flip does not say who turned it up, so no cause is given.
        game->noteCardEvent(rules::TriggerSpec::Event::TurnFaceUp, card, entry.paid ? entry.playerId : -1);
    }
    game->offerTriggers(ges);
}

/// AURA-HOST (CR 303.4f): applies the answer to an Aura entering without being cast: it is attached to the chosen
/// permanent or player. A board that moved on closes the question as stale.
Response::ResponseCode answerEnterAttachHost(Server_Game *game,
                                             Server_Player *controller,
                                             const PendingResolve &pending,
                                             Server_Card *card,
                                             const QStringList &keys,
                                             GameEventStorage &ges)
{
    if (!keys.isEmpty() && (card->getParentCard() || card->getEnchantedPlayerId() >= 0)) {
        game->closePrompt(Event_PromptClosed::STALE, QStringLiteral("the Aura has been attached since"), ges);
        return Response::RespContextError;
    }
    Server_Card *hostCard = nullptr;
    Server_Player *hostPlayer = nullptr;
    if (!keys.isEmpty()) {
        const QString key = keys.first();
        if (pending.spec.kind == PromptSpec::PickCards) {
            hostCard = effectsupport::cardOfOptionKey(game, key, ZoneNames::TABLE);
        } else if (key.startsWith(QLatin1Char('p'))) {
            hostPlayer = effecthandlers::findLivePlayer(game, key.mid(1).toInt());
        }
        if (!hostCard && !hostPlayer) {
            game->closePrompt(Event_PromptClosed::STALE, QStringLiteral("the chosen host is no longer there"), ges);
            return Response::RespContextError;
        }
    }
    game->getEnterPrompts().onPromptAnswered(pending.promptId);
    game->closePrompt(Event_PromptClosed::ANSWERED, QString(), ges);
    if (hostCard) {
        Command_AttachCard cmd;
        cmd.set_start_zone(ZoneNames::TABLE);
        cmd.set_card_id(card->getId());
        cmd.set_target_player_id(hostCard->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(ZoneNames::TABLE);
        cmd.set_target_card_id(hostCard->getId());
        ResponseContainer rc(0);
        controller->cmdAttachCard(cmd, rc, ges); // a host that can't take it leaves the Aura for the SBA
    } else if (hostPlayer) {
        card->setEnchantedPlayerId(hostPlayer->getPlayerId());
        Event_AttachCard attach;
        attach.set_start_zone(ZoneNames::TABLE);
        attach.set_card_id(card->getId());
        attach.set_target_player_id(hostPlayer->getPlayerId());
        ges.enqueueGameEvent(attach, controller->getPlayerId());
        Event_GameLogNotice notice;
        notice.set_notice_type(Event_GameLogNotice::AURA_ATTACHED);
        notice.set_card_id(card->getId());
        notice.set_card_name(effecthandlers::nameOf(card).toStdString());
        notice.set_reason(hostPlayer->getPlayerName().toStdString());
        ges.enqueueGameEvent(notice, controller->getPlayerId());
    }
    game->openDeferredEnterPrompt(ges);
    return Response::RespOk;
}

/// T8-511: applies the answer to a turn-up choice prompt (a morph form, an attach, a copy); an empty answer
/// declines an optional one. The TurnFaceUp event is offered when the prompt closes.
Response::ResponseCode
answerTurnUpChoice(Server_Game *game, const PendingResolve &pending, const QStringList &keys, GameEventStorage &ges)
{
    const rules::CardScriptLibrary *library = game->getRoom()->getServer()->getCardScriptLibrary();
    auto *controller = qobject_cast<Server_Player *>(game->getPlayers().value(pending.casterId, nullptr));
    Server_Card *card = game->getEnterPrompts().cardOf(game, pending);
    const rules::CardFace *face = card && library ? serverrules::faceOf(*library, card) : nullptr;
    if (!card || !controller || !face || card->getFaceDown()) {
        game->closePrompt(Event_PromptClosed::STALE, QStringLiteral("the permanent is no longer on the battlefield"),
                          ges);
        return Response::RespContextError;
    }
    if (game->getEnterPrompts().answerTransform(pending.promptId, keys)) {
        game->closePrompt(Event_PromptClosed::ANSWERED, QString(), ges);
        game->openDeferredEnterPrompt(ges); // runs it, or asks the next question
        return Response::RespOk;
    }
    const rules::ReplacementSpec::TurnFaceUpPrompt spec = turnUpPromptOf(*face);
    if (spec.kind == rules::ReplacementSpec::TurnFaceUpPrompt::Kind::None) {
        game->closePrompt(Event_PromptClosed::STALE, QStringLiteral("the choice is no longer on offer"), ges);
        return Response::RespContextError;
    }
    if (spec.kind == rules::ReplacementSpec::TurnFaceUpPrompt::Kind::Branch) {
        rules::CopySpec branchSpec;
        const QString branchName = keys.value(0);
        const rules::ScriptAbility branch = rules::ScriptAbility::parse(face->svars.value(branchName));
        if (keys.size() != 1 || !spec.branches.contains(branchName) ||
            !rules::CopySpec::parse(branch, face->svars, branchSpec)) {
            return Response::RespContextError; // a bad key is the player's mistake: the prompt stays open
        }
        ResolveRecord record;
        record.noSpell = true;
        record.spellName = QStringLiteral("Turned face up as a choice");
        record.casterPlayerId = controller->getPlayerId();
        QList<ResolveUndoStep> steps; // the answer command's own snapshot is the undo unit
        effecthandlers::applyCloneCopy(card, controller, effecthandlers::ownCopyOrigin(*library, card), ges, steps,
                                       &branchSpec);
        if (branchSpec.setsPower && branchSpec.setsToughness) {
            // The face's own `*` gives no base for the copy's exception to apply to, so the chosen form's P/T is
            // written as the permanent's P/T.
            controller->setCardAttrHelper(
                ges, controller->getPlayerId(), ZoneNames::TABLE, card->getId(), AttrPT,
                QStringLiteral("%1/%2").arg(branchSpec.setPower).arg(branchSpec.setToughness));
        }
        game->closePrompt(Event_PromptClosed::ANSWERED, QString(), ges);
        return Response::RespOk;
    }
    if (spec.kind == rules::ReplacementSpec::TurnFaceUpPrompt::Kind::Attach) {
        Server_Card *host = nullptr;
        const QList<Server_Card *> candidates =
            turnUpCandidates(game, *library, controller, card, rules::ValidSelector::parse(spec.choices));
        if (!keys.isEmpty()) {
            for (Server_Card *candidate : candidates) {
                if (effectsupport::cardOptionKey(candidate) == keys.first()) {
                    host = candidate;
                }
            }
            if (!host) {
                game->closePrompt(Event_PromptClosed::STALE, QStringLiteral("the chosen permanent is no longer there"),
                                  ges);
                return Response::RespContextError;
            }
        }
        if (host) {
            Command_AttachCard cmd;
            cmd.set_start_zone(ZoneNames::TABLE);
            cmd.set_card_id(card->getId());
            cmd.set_target_player_id(host->getZone()->getPlayer()->getPlayerId());
            cmd.set_target_zone(ZoneNames::TABLE);
            cmd.set_target_card_id(host->getId());
            ResponseContainer rc(0);
            controller->cmdAttachCard(cmd, rc, ges);
        }
        game->closePrompt(Event_PromptClosed::ANSWERED, QString(), ges);
        return Response::RespOk;
    }
    Server_Card *chosen = nullptr;
    bool leftOut = false;
    const QList<Server_Card *> candidates =
        turnUpCandidates(game, *library, controller, card, spec.clone.choicesSelector, &leftOut);
    if (!keys.isEmpty()) {
        for (Server_Card *candidate : candidates) {
            if (effectsupport::cardOptionKey(candidate) == keys.first()) {
                chosen = candidate;
            }
        }
        if (!chosen) {
            game->closePrompt(Event_PromptClosed::STALE, QStringLiteral("the chosen permanent can no longer be copied"),
                              ges);
            return Response::RespContextError;
        }
    }
    CopyOrigin origin;
    if (chosen && effecthandlers::copyOriginOf(*library, chosen, origin).isEmpty()) {
        const QString beforeCopy = card->getCopyOf();
        const CardRulesState::CopyMods beforeMods = card->getCopyMods();
        const QString beforeNote = card->getAnnotation();
        QList<ResolveUndoStep> steps; // the answer command's own snapshot is the undo unit
        effecthandlers::applyCloneCopy(card, controller, origin, ges, steps, &spec.clone);
        if (spec.clone.duration == rules::CopySpec::Duration::UntilFaceDown) {
            // Ends when it is turned face down (Server_Game::sweepDurations, FaceDown), not at cleanup or a turn start.
            card->setTempCopy(beforeCopy, beforeMods, beforeNote, serverrules::Duration::untilFaceDown());
        }
    }
    game->closePrompt(Event_PromptClosed::ANSWERED, QString(), ges);
    return Response::RespOk;
}

Response::ResponseCode
answerEnterCopy(Server_Game *game, const PendingResolve &pending, const QStringList &keys, GameEventStorage &ges)
{
    const rules::CardScriptLibrary *library = game->getRoom()->getServer()->getCardScriptLibrary();
    auto *controller = qobject_cast<Server_Player *>(game->getPlayers().value(pending.casterId, nullptr));
    Server_Card *card = game->getEnterPrompts().cardOf(game, pending);
    const rules::CardFace *face = card && library ? serverrules::faceOf(*library, card) : nullptr;
    if (!card || !controller || !face || card->getFaceDown()) {
        game->closePrompt(Event_PromptClosed::STALE, QStringLiteral("the card is no longer on the battlefield"), ges);
        return Response::RespContextError;
    }
    if (pending.turnUpChoice) {
        return answerTurnUpChoice(game, pending, keys, ges);
    }
    if (pending.enterAttachHost) {
        return answerEnterAttachHost(game, controller, pending, card, keys, ges);
    }
    if (pending.enterChoice) {
        return answerEnterChoice(game, library, pending, controller, card, face, keys, ges);
    }
    if (pending.enterDevour) {
        return answerEnterDevour(game, library, pending, controller, card, face, keys, ges);
    }
    if (pending.enterPayBefore) {
        return answerEnterPayBefore(game, library, pending, controller, card, face, keys, ges);
    }
    if (pending.enterBackup) {
        return answerEnterBackup(game, library, pending, controller, card, face, keys, ges);
    }
    const rules::EtbCopySpec spec = rules::EtbCopySpec::parse(*face);
    if (!spec.present || !spec.isReadable()) {
        game->closePrompt(Event_PromptClosed::STALE, QStringLiteral("the card no longer enters as a copy"), ges);
        return Response::RespContextError;
    }
    Server_Card *chosen = nullptr;
    CopyOrigin origin;
    if (!keys.isEmpty()) {
        bool blocked = false;
        for (Server_Card *candidate :
             enterCopyCandidates(game, *library, spec, controller, card, enteringWith(game, card), blocked)) {
            if (effectsupport::cardOptionKey(candidate) == keys.first()) {
                chosen = candidate;
            }
        }
        if (!chosen || !effecthandlers::copyOriginOf(*library, chosen, origin).isEmpty()) {
            game->closePrompt(Event_PromptClosed::STALE, QStringLiteral("the chosen permanent can no longer be copied"),
                              ges);
            return Response::RespContextError;
        }
    }
    game->getEnterPrompts().onCopyAnswered(pending.promptId, chosen != nullptr, chosen && spec.clone.intoPlayTapped);
    game->closePrompt(Event_PromptClosed::ANSWERED, QString(), ges);
    if (chosen) {
        ResolveRecord record;
        record.noSpell = true;
        record.spellName = QStringLiteral("Enters as a copy");
        record.casterPlayerId = controller->getPlayerId();
        effecthandlers::applyCloneCopy(card, controller, origin, ges, record.steps, &spec.clone);
        game->pushResolveRecord(record);
    }
    game->openDeferredEnterPrompt(ges); // CR 616.1f: re-evaluate against the copied profile before finishing entry
    return Response::RespOk;
}
