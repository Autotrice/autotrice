// Connive (CR 701.50): the resolve side. The support side is libcockatrice/rules/effects/connive.cpp.
//
// The conniving creature's controller draws a card, then discards a card (CR 701.50a). Where the resolve can stop
// (a plain chain, the link not gated), the draw runs first and the discard is a continuation link the resolver pauses
// before, so the player picks from the hand the draw really left, the drawn card included. Where it cannot stop, one
// PICK_CARDS prompt is asked up front with "the card you draw" standing for the unseen top card. If the discarded card
// is a nonland card, the creature gets a +1/+1 counter (replacement effects that change counters keep the link
// manual). A creature that has left the battlefield by then still draws and discards but gets no counter. The draw
// and the discard are the ordinary Draw and Discard undo steps and the counter is a CardCounter step, so the
// resolver undoes them itself. In the blind fallback the hand is read when the link is planned, so a card an
// earlier link of the same resolve draws is not offered. A discarded card whose types are unknown gets no counter
// and a notice. Generic over every card: it never reads a card name.
//
// Recruit (`DB$ Recruit`) shares the draw and the discard: its controller draws, discards, and if the discarded card is
// a nonland card creates 1/1 white Human Soldier creature token(s) instead of a counter. There is no conniving
// creature. Which card is discarded is only known when the drawn card is the one discarded, so the token is decided
// as the effect runs; how many tokens a doubler makes is worked out when it is planned. The tokens are a CreateTokens
// undo step recorded after the discard, so the resolver undoes them first. Other players recruiting stay manual.

#include "../../server.h"
#include "../../server_response_containers.h"
#include "../../server_room.h"
#include "../defined_resolver.h"
#include "../effect_handler.h"
#include "../effect_support_board_eval.h"
#include "../effect_support_counter_mill.h"
#include "../effect_support_draw.h"
#include "../effect_support_move_verdict.h"
#include "../effect_support_replacement_gates.h"
#include "../effect_support_token_planner.h"
#include "../server_cant_actions.h"
#include "../server_card.h"
#include "../server_cardzone.h"
#include "../server_etb_counters.h"
#include "../server_game.h"
#include "../server_gap_recorder.h"
#include "../server_mutators.h"
#include "../server_player.h"
#include "../server_prompt.h"
#include "../server_rules_support.h"
#include "../server_trigger_offers.h"
#include "library_ledger.h"
#include "replacement_body.h"
#include "resolve_arms.h"
#include "token_replace.h"

#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/defined_spec.h>
#include <libcockatrice/rules/gap_report.h>
#include <libcockatrice/rules/replacement_spec.h>
#include <libcockatrice/rules/token_effect.h>
#include <libcockatrice/utility/zone_names.h>

using effecthandlers::nameOf;

namespace
{

const QString kFamily = QStringLiteral("Connive");
const QString kPlusCounter = QStringLiteral("P1P1");
const QString kDrawKey = QStringLiteral("draw");
const QString kRecruit = QStringLiteral("Recruit");
const QString kSoldierScript = QStringLiteral("w_1_1_human_soldier");
// CY3: the discard half of a connive whose draw a replacement body changed. The resolver inserts this link after the
// draw's effects and pauses before it, so it reads the hand the draw really left. It crosses the pause as ids.
const QString kStage = QStringLiteral("ConniveStage");
const QString kStageCtrl = QStringLiteral("ConniveCtrl");
const QString kStageSubject = QStringLiteral("ConniveSubject");
// Several creatures connive (`Defined$ Convoked`): the ids of those after this one, in order. Each connives after the
// one before has drawn, discarded and countered, so each asks its own discard against the hand the last one left.
const QString kStageRest = QStringLiteral("ConniveRest");

QString restParam(const QList<int> &rest)
{
    if (rest.isEmpty()) {
        return {};
    }
    QStringList ids;
    for (int id : rest) {
        ids.append(QString::number(id));
    }
    return QStringLiteral(" | %1$ %2").arg(kStageRest, ids.join(QLatin1Char(',')));
}

QList<int> restOf(const rules::ScriptAbility &link)
{
    QList<int> rest;
    for (const QString &part : link.param(kStageRest).split(QLatin1Char(','), Qt::SkipEmptyParts)) {
        rest.append(part.toInt());
    }
    return rest;
}

class ConniveEffect : public PlannedEffect
{
public:
    ConniveEffect(const rules::CardScriptLibrary *_library,
                  Server_Player *_controller,
                  Server_Card *_subject,
                  QList<int> _discardIds,
                  int _drawnDiscards,
                  int _counters,
                  int _drawCount,
                  int _loseLife,
                  int _tokens = 0,
                  rules::TokenAppearance _look = rules::TokenAppearance(),
                  bool _announce = true)
        : library(_library), controller(_controller), subject(_subject), discardIds(std::move(_discardIds)),
          drawnDiscards(_drawnDiscards), counters(_counters), drawCount(_drawCount), loseLife(_loseLife),
          tokens(_tokens), look(std::move(_look)), announce(_announce)
    {
    }

    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &undoSteps) override
    {
        // Mode$ Connives: the creature connived. The continuation links of one connive (its draw and discard stages)
        // do not announce it again.
        if (announce && subject) {
            Server_Game *game = controller->getGame();
            const rules::CardScriptLibrary *scripts =
                game && game->getRoom() ? game->getRoom()->getServer()->getCardScriptLibrary() : nullptr;
            if (game && game->getAutomateCardEffects()) {
                TriggerEvent connived;
                connived.kind = rules::TriggerSpec::Event::Connives;
                connived.subject = subject;
                connived.subjectZoneChanges = subject->getZoneChanges();
                serverrules::applyPublicIdentity(connived, subject);
                connived.controllerId = controller->getPlayerId();
                connived.turnPlayerId = game->getActivePlayer();
                if (scripts) {
                    connived.facts = serverrules::factsOf(*scripts, subject, true);
                }
                game->noteTriggerEvent(connived);
            }
        }
        Server_CardZone *hand = controller->getZones().value(ZoneNames::HAND);
        Server_CardZone *table = controller->getZones().value(ZoneNames::TABLE);
        if (!hand) {
            return;
        }
        ResolveUndoStep drawn;
        if (drawCount > 0) {
            drawn = controller->drawCardsWithUndo(ges, drawCount, &undoSteps);
        }
        if (loseLife > 0) {
            mutators::changeLife(controller, ges, -loseLife, &undoSteps);
        }
        // The chosen hand cards, then the first drawnDiscards cards this connive drew (they are interchangeable).
        QList<Server_Card *> pickedCards;
        for (const int id : discardIds) {
            if (Server_Card *c = hand->getCard(id)) {
                pickedCards.append(c);
            }
        }
        for (int i = 0; i < drawnDiscards && i < drawn.drawnCardIds.size(); ++i) {
            if (Server_Card *c = hand->getCard(drawn.drawnCardIds.at(i))) {
                pickedCards.append(c);
            }
        }
        if (pickedCards.isEmpty()) {
            return; // nothing left to discard (an empty library and hand), or the cards left the hand
        }
        int nonlandCount = 0;
        const Server_Card *unknownCard = nullptr;
        for (const Server_Card *c : pickedCards) {
            const rules::CardFacts f = serverrules::factsOf(*library, c, true, false);
            if (!f.typesKnown) {
                unknownCard = unknownCard ? unknownCard : c;
            } else if (!f.types.contains(QStringLiteral("Land"))) {
                ++nonlandCount;
            }
        }
        const bool nonland = nonlandCount > 0;
        // A discard-to-battlefield replacement (Dodecapod) the server can't apply leaves the discard to the player.
        for (const Server_Card *c : pickedCards) {
            effectsupport::AutomatedMoveOptions moveOptions;
            moveOptions.cause = effectsupport::DiscardCause::Effect;
            moveOptions.causeControllerId = controller->getPlayerId();
            const effectsupport::AutomatedMoveResult move = effectsupport::automatedMove(
                *library, serverrules::livePlayers(controller->getGame()), c, controller, controller,
                QStringLiteral("Hand"), QStringLiteral("Graveyard"), moveOptions);
            if (!move.refusal.isEmpty() || move.verdict.blocker) {
                gaplog::noteResolveGap(
                    controller->getGame(), QStringLiteral("partial:step-skipped"),
                    subject ? subject->getName() : QStringLiteral("Connive"), {}, QStringLiteral("Connive"),
                    QStringLiteral("a replacement effect changes where discarded cards go"), QStringLiteral("resolve"));
                Event_GameLogNotice blockedNotice;
                blockedNotice.set_notice_type(Event_GameLogNotice::CARD_PARTIALLY_RESOLVED);
                blockedNotice.set_card_name(subject ? nameOf(subject).toStdString()
                                                    : std::string(tokens > 0 ? "Recruit" : "Connive"));
                blockedNotice.set_value(1);
                // The card is still in the hand and everyone reads this, so it is not named.
                blockedNotice.set_reason("a replacement effect changes where the discarded cards would go, so the "
                                         "discard and what follows from it are left to you; do them by hand");
                ges.enqueueGameEvent(blockedNotice, controller->getPlayerId());
                return;
            }
        }
        resolvearms::Step discarding{resolvearms::Step::Discard, {controller}, 0};
        discarding.discarded = pickedCards;
        discarding.causeControllerId = controller->getPlayerId();
        QVariantList
            fromIds; // the ids the cards had in hand: an earlier step's undo (a Dig body's) is checked against them
        for (const Server_Card *c : pickedCards) {
            fromIds.append(c->getId());
        }
        const qsizetype stepsBefore = undoSteps.size();
        resolvearms::executeDiscardStep(controller->getGame(), discarding, ges, undoSteps);
        if (undoSteps.size() == stepsBefore + 1 && undoSteps.last().kind == ResolveUndoStep::Discard &&
            undoSteps.last().discardedCardIds.size() == fromIds.size()) {
            undoSteps.last().data.insert(QStringLiteral("fromIds"), fromIds);
        }
        if (unknownCard) {
            const Server_Card *picked = unknownCard;
            rules::reportGap(QStringLiteral("manual:connive-types"), picked->getName());
            Event_GameLogNotice notice;
            notice.set_notice_type(Event_GameLogNotice::CARD_PARTIALLY_RESOLVED);
            notice.set_card_name(subject ? nameOf(subject).toStdString()
                                         : std::string(tokens > 0 ? "Recruit" : "Connive"));
            notice.set_value(1);
            notice.set_reason(
                (tokens > 0 ? QStringLiteral("recruit could not tell whether %1 is a land; create the token by hand "
                                             "if it was a nonland card")
                            : QStringLiteral("connive could not tell whether %1 is a land; add the counter by hand "
                                             "if it was a nonland card"))
                    .arg(picked->getName())
                    .toStdString());
            ges.enqueueGameEvent(notice, controller->getPlayerId());
            return;
        }
        if (tokens > 0) {
            if (!nonland || !table) {
                return;
            }
            effecthandlers::createTokens(ges, controller, table, look, kSoldierScript, tokens, &undoSteps);
            return;
        }
        const bool onTable = subject && table && table->getCard(subject->getId()) == subject;
        if (!nonland || counters <= 0 || !onTable) {
            return;
        }
        const int total = counters * nonlandCount; // one counter per nonland card discarded
        const int counterId = subject->counterIdForType(kPlusCounter);
        const int before = subject->getCounter(counterId);
        Command_SetCardCounter cmd;
        cmd.set_zone(ZoneNames::TABLE);
        cmd.set_card_id(subject->getId());
        cmd.set_counter_type(kPlusCounter.toStdString());
        cmd.set_counter_value(before + total);
        ResponseContainer rc(0);
        controller->cmdSetCardCounter(cmd, rc, ges);
        const int delta = subject->getCounter(counterId) - before;
        if (delta != 0) {
            ResolveUndoStep step;
            step.kind = ResolveUndoStep::CardCounter;
            step.playerId = controller->getPlayerId();
            step.cardId = subject->getId();
            step.counterId = counterId;
            step.counterType = Server_Card::normalizeCounterType(kPlusCounter);
            step.delta = delta;
            undoSteps.append(step);
        }
    }

private:
    const rules::CardScriptLibrary *library;
    Server_Player *controller;
    Server_Card *subject;
    QList<int> discardIds; ///< hand cards the player chose to discard
    int drawnDiscards;     ///< how many of the cards this connive draws are discarded as well
    int counters;
    int drawCount;
    int loseLife;
    int tokens;
    rules::TokenAppearance look;
    bool announce;
};

class ConniveHandler : public EffectHandler
{
public:
    QString family() const override
    {
        return kFamily;
    }

    QStringList apis() const override
    {
        return {QStringLiteral("Connive"), kRecruit};
    }

    // CY3: the draw half of a connive whose draw a body replaces. Each outcome is a body run that reads the real top of
    // the library, so a draw replaced by the same body several times runs one body per stage: this link plans the
    // first and a draw stage plans the rest against the library the first left. The last stage ends in the discard.
    QString planReplacedDraw(const rules::ScriptAbility &link,
                             const EffectPlanContext &ctx,
                             Server_Player *controller,
                             int subjectId,
                             int num,
                             int left,
                             int counters,
                             const effectsupport::DrawReplacementPlan &drawPlan,
                             EffectPlan &out) const
    {
        if (counters > 1 && num > 1) {
            const QString reason =
                QStringLiteral("connive %1 needs no counter replacement; resolve it by hand").arg(num);
            gaplog::noteResolveGap(ctx.game, QStringLiteral("refused:resolve"), nameOf(ctx.spell), {}, link.api, reason,
                                   QStringLiteral("resolve"));
            return reason;
        }
        const auto makeDraw = [this, &ctx](Server_Player *who, int amount) -> std::shared_ptr<PlannedEffect> {
            return std::make_shared<ConniveEffect>(ctx.library, who, nullptr, QList<int>(), 0, 0, amount, 0);
        };
        effectsupport::DrawReplacementPlan now = drawPlan;
        bool split = now.outcomes.size() > 1 && now.outcomes.size() == left;
        for (const effectsupport::DrawOutcome &o : now.outcomes) {
            split = split && o.body && !o.optional && o.replacedDraws <= 1;
        }
        if (split) {
            now.outcomes = {now.outcomes.first()};
        }
        if (const QString reason = effecthandlers::planDrawOutcomes(ctx, controller, now, makeDraw, out.effects);
            !reason.isEmpty()) {
            out.effects.clear();
            return reason;
        }
        if (drawPlan.loseLife > 0) {
            out.effects.append(std::make_shared<ConniveEffect>(ctx.library, controller, nullptr, QList<int>(), 0, 0, 0,
                                                               drawPlan.loseLife));
        }
        if (split) {
            out.continuation = QStringLiteral("DB$ Connive | %1$ Draw | %2$ %3 | %4$ %5 | ConniveNum$ %6 | "
                                              "ConniveLeft$ %7")
                                   .arg(kStage, kStageCtrl)
                                   .arg(controller->getPlayerId())
                                   .arg(kStageSubject)
                                   .arg(subjectId)
                                   .arg(num)
                                   .arg(left - 1);
        } else {
            out.continuation = QStringLiteral("DB$ Connive | %1$ Discard | %2$ %3 | %4$ %5 | ConniveNum$ %6")
                                   .arg(kStage, kStageCtrl)
                                   .arg(controller->getPlayerId())
                                   .arg(kStageSubject)
                                   .arg(subjectId)
                                   .arg(num);
        }
        out.continuationRefusal =
            QStringLiteral("a draw replacement changes the cards %1 draws before discarding, and this chain can't "
                           "stop to ask the discard afterwards; resolve it by hand")
                .arg(controller->getPlayerName());
        return {};
    }

    // CY3: the later draws of a connive N whose draw was replaced more than once, planned on the live library.
    QString planDrawStage(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &out) const
    {
        Server_Player *controller = nullptr;
        const int controllerId = link.param(kStageCtrl).toInt();
        for (Server_Player *p : ctx.players) {
            if (p->getPlayerId() == controllerId) {
                controller = p;
            }
        }
        const auto refuse = [&](const QString &reason, const QString &api) {
            gaplog::noteResolveGap(ctx.game, QStringLiteral("refused:resolve"), nameOf(ctx.spell), {}, api, reason,
                                   QStringLiteral("resolve"));
            return reason;
        };
        if (!controller) {
            return refuse(QStringLiteral("the player who connives has left the game; resolve it by hand"), link.api);
        }
        const int num = qMax(1, link.param(QStringLiteral("ConniveNum"), QStringLiteral("1")).toInt());
        const int left = qMax(1, link.param(QStringLiteral("ConniveLeft"), QStringLiteral("1")).toInt());
        const int subjectId = link.param(kStageSubject).toInt();
        const effectsupport::DrawReplacementPlan drawPlan = effectsupport::planDrawReplacement(
            ctx.game, *ctx.library, controller, left,
            ctx.libraryPlan ? ctx.libraryPlan->checkFor(controller) : effectsupport::DrawCheckContext(),
            effectsupport::DrawBodies::Allow);
        if (drawPlan.refusedBy) {
            return refuse(drawPlan.refusalReason, drawPlan.gapApi);
        }
        Server_CardZone *deck = controller->getZones().value(ZoneNames::DECK);
        if (drawPlan.outcomes.isEmpty()) {
            // The replacement is gone: the rest are ordinary draws, and the discard follows.
            if (!deck || drawPlan.draws > deck->getCards().size()) {
                return refuse(QStringLiteral("%1's library is too small for the rest of the connive draws; resolve it "
                                             "by hand")
                                  .arg(controller->getPlayerName()),
                              QStringLiteral("Draw"));
            }
            out.effects.append(std::make_shared<ConniveEffect>(ctx.library, controller, nullptr, QList<int>(), 0, 0,
                                                               drawPlan.draws, drawPlan.loseLife));
            out.continuation = QStringLiteral("DB$ Connive | %1$ Discard | %2$ %3 | %4$ %5 | ConniveNum$ %6%7")
                                   .arg(kStage, kStageCtrl)
                                   .arg(controllerId)
                                   .arg(kStageSubject)
                                   .arg(subjectId)
                                   .arg(num)
                                   .arg(restParam(restOf(link)));
            out.continuationRefusal = QStringLiteral("this chain can't stop to ask the discard; resolve it by hand");
            return {};
        }
        if (link.has(kStageRest)) {
            return refuse(QStringLiteral("a draw replacement changes how several creatures connive; resolve it by "
                                         "hand"),
                          link.api);
        }
        Server_Card *subject = nullptr;
        if (Server_CardZone *table = controller->getZones().value(ZoneNames::TABLE)) {
            subject = table->getCard(subjectId);
        }
        const int counters = subject ? effectsupport::replacedCounterCount(*ctx.library, ctx.players, subject,
                                                                           controller, kPlusCounter, 1, controller)
                                     : 0;
        return planReplacedDraw(link, ctx, controller, subjectId, num, left, counters, drawPlan, out);
    }

    // CY3: discard N against the live hand, then a +1/+1 counter per nonland card discarded (CR 701.50a). The creature
    // may have left since; the cards' types are still read from the discarded cards (CR 701.50b).
    QString planDiscardStage(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &out) const
    {
        Server_Player *controller = nullptr;
        const int controllerId = link.param(kStageCtrl).toInt();
        for (Server_Player *p : ctx.players) {
            if (p->getPlayerId() == controllerId) {
                controller = p;
            }
        }
        Server_CardZone *hand = controller ? controller->getZones().value(ZoneNames::HAND) : nullptr;
        Server_CardZone *table = controller ? controller->getZones().value(ZoneNames::TABLE) : nullptr;
        if (!hand || !table) {
            const QString reason = QStringLiteral("the player who connives has left the game; resolve it by hand");
            gaplog::noteResolveGap(ctx.game, QStringLiteral("refused:resolve"), nameOf(ctx.spell), {}, link.api, reason,
                                   QStringLiteral("resolve"));
            return reason;
        }
        const int num = qMax(1, link.param(QStringLiteral("ConniveNum"), QStringLiteral("1")).toInt());
        // The next creature to connive starts with its own draw once this one has discarded.
        QList<int> rest = restOf(link);
        const auto chainNext = [&]() {
            if (rest.isEmpty()) {
                return;
            }
            const int next = rest.takeFirst();
            out.continuation = QStringLiteral("DB$ Connive | %1$ Draw | %2$ %3 | %4$ %5 | ConniveNum$ 1%6")
                                   .arg(kStage, kStageCtrl)
                                   .arg(controller->getPlayerId())
                                   .arg(kStageSubject)
                                   .arg(next)
                                   .arg(restParam(rest));
            out.continuationRefusal = QStringLiteral("this chain can't stop to ask the discard; resolve it by hand");
        };
        Server_Card *subject = table->getCard(link.param(kStageSubject).toInt());
        const int counters = subject ? effectsupport::replacedCounterCount(*ctx.library, ctx.players, subject,
                                                                           controller, kPlusCounter, 1, controller)
                                     : 0;
        if (counters > 1 && num > 1) {
            const QString reason =
                QStringLiteral("connive %1 needs no counter replacement; resolve it by hand").arg(num);
            gaplog::noteResolveGap(ctx.game, QStringLiteral("refused:resolve"), nameOf(ctx.spell), {}, link.api, reason,
                                   QStringLiteral("resolve"));
            return reason;
        }
        if (hand->getCards().isEmpty() || !serverrules::canDiscard(controller, ctx.caster)) {
            // Nothing to discard (or a "can't discard" static stops this cause making the player), but the creature
            // still connived (CR 701.50a): announce it.
            out.effects.append(
                std::make_shared<ConniveEffect>(ctx.library, controller, subject, QList<int>(), 0, 0, 0, 0));
            chainNext();
            return {};
        }
        const int count = qMin(num, int(hand->getCards().size()));
        PromptSpec prompt;
        prompt.kind = PromptSpec::PickCards;
        prompt.responderId = controller->getPlayerId();
        prompt.min = count;
        prompt.max = count;
        const QString who = subject ? nameOf(subject) : QStringLiteral("Connive");
        prompt.text = count > 1 ? QStringLiteral("%1 connives %2: choose %2 cards to discard").arg(who).arg(count)
                                : QStringLiteral("%1 connives: choose a card to discard").arg(who);
        for (Server_Card *card : hand->getCards()) {
            PromptOption o;
            o.key = QStringLiteral("c%1").arg(card->getId());
            o.label = card->getName();
            o.playerId = controller->getPlayerId();
            o.zoneName = ZoneNames::HAND;
            o.cardId = card->getId();
            prompt.options.append(o);
        }
        QStringList keys;
        if (hand->getCards().size() <= num) {
            // Every card in the hand goes whatever is chosen, so nothing is asked.
            for (Server_Card *card : hand->getCards()) {
                keys.append(QStringLiteral("c%1").arg(card->getId()));
            }
        } else if (!ctx.ask(prompt, keys)) {
            return {}; // the resolver reports the question
        }
        QList<int> discardIds;
        for (const QString &key : keys) {
            const int id = key.mid(1).toInt();
            if (!hand->getCard(id)) {
                return QStringLiteral("the card chosen to discard is no longer in the hand");
            }
            discardIds.append(id);
        }
        out.effects.append(std::make_shared<ConniveEffect>(ctx.library, controller, subject, discardIds, 0, counters, 0,
                                                           0, 0, rules::TokenAppearance(), true));
        chainNext();
        return {};
    }

    QString plan(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &out) const override
    {
        if (!ctx.library) {
            return QStringLiteral("Connive needs the card scripts; resolve it by hand");
        }
        if (link.has(kStage)) {
            if (link.param(kStage) == QLatin1String("Draw")) {
                return planDrawStage(link, ctx, out);
            }
            return planDiscardStage(link, ctx, out);
        }
        const bool recruit = link.api == kRecruit;
        QList<int> rest; // the creatures after the first, when several connive
        Server_Card *subject = nullptr;
        Server_Player *controller = nullptr;
        if (recruit) {
            controller = ctx.caster;
            if (!controller || ctx.targeted) {
                return QStringLiteral("Recruit needs its controller; resolve it by hand");
            }
        } else if (link.has(QStringLiteral("ValidTgts"))) {
            if (!ctx.targeted) {
                return {}; // "up to one" target and none chosen: nothing connives
            }
            if (!ctx.targetCard || ctx.targetZone != ZoneNames::TABLE) {
                return QStringLiteral("Connive needs a creature as its target");
            }
            subject = ctx.targetCard;
            controller = ctx.targetController;
        } else {
            const QString defined =
                link.has(QStringLiteral("Defined")) ? link.param(QStringLiteral("Defined")) : QStringLiteral("Self");
            QList<EffectTarget> named;
            if (const QString reason =
                    definedresolver::resolveCards(rules::DefinedSpec::parse(defined), ctx, ZoneNames::TABLE, named);
                !reason.isEmpty()) {
                return reason;
            }
            if (named.isEmpty() && defined == QStringLiteral("Convoked")) {
                return {}; // nobody convoked (or they all left): no creature connives
            }
            if (named.isEmpty()) {
                return QStringLiteral("no creature is left to connive; resolve it by hand");
            }
            subject = named.first().card;
            controller = named.first().controller;
            for (int i = 1; i < named.size(); ++i) {
                const QString reason = QStringLiteral("several creatures connive and %1; resolve it by hand");
                const auto refuseMany = [&](const QString &why) {
                    const QString text = reason.arg(why);
                    gaplog::noteResolveGap(ctx.game, QStringLiteral("refused:resolve"), nameOf(ctx.spell), {}, link.api,
                                           text, QStringLiteral("resolve"));
                    return text;
                };
                if (named[i].controller != controller) {
                    return refuseMany(QStringLiteral("they have different controllers"));
                }
                if (ctx.isLeaving && ctx.isLeaving(named[i].card)) {
                    return refuseMany(QStringLiteral("%1 is leaving the battlefield").arg(nameOf(named[i].card)));
                }
                rest.append(named[i].card->getId());
            }
            if (!rest.isEmpty() && (link.has(QStringLiteral("ConniveNum")) || !ctx.canPauseAfter)) {
                const QString text =
                    QStringLiteral("several creatures connive and the chain can't stop for each discard; resolve it "
                                   "by hand");
                gaplog::noteResolveGap(ctx.game, QStringLiteral("refused:resolve"), nameOf(ctx.spell), {}, link.api,
                                       text, QStringLiteral("resolve"));
                return text;
            }
        }
        if (!controller || (!recruit && !subject)) {
            return QStringLiteral("the conniving creature is not on the battlefield; resolve it by hand");
        }
        if (!recruit && ctx.isLeaving && ctx.isLeaving(subject)) {
            return QStringLiteral("%1 is leaving the battlefield; connive by hand").arg(nameOf(subject));
        }
        if (!recruit && ctx.library) {
            if (const effectsupport::EventGateResult gate = effectsupport::counterGate(
                    ctx.game, *ctx.library, ctx.players,
                    effectsupport::CounterPlacement::onCard(subject, controller, kPlusCounter, controller, ctx.spell),
                    nameOf(ctx.spell), link.api);
                !gate.allowed()) {
                return gate.reason;
            }
        }
        // ConniveNum$ (Connive N): draw N, discard N. Recruit and a plain connive are N = 1.
        int num = 1;
        if (!recruit && link.has(QStringLiteral("ConniveNum"))) {
            const auto read = effectsupport::readCount(link, QStringLiteral("ConniveNum"), ctx);
            if (!read) {
                const QString reason =
                    QStringLiteral("Connive N has an amount the server can't work out; resolve it by hand");
                gaplog::noteResolveGap(ctx.game, QStringLiteral("refused:resolve"), nameOf(ctx.spell), {}, link.api,
                                       reason, QStringLiteral("resolve"));
                return reason;
            }
            num = *read;
        }
        // "If a creature you control would connive, instead you draw a card, then that creature connives": the holder
        // draws the extra cards first, so they join the draw and the discard count stays N.
        int extra = 0;
        if (!recruit) {
            const Server_Card *unknown = nullptr;
            const auto creature = rules::ValidSelector::parse(QStringLiteral("Creature"));
            if (creature.matches(serverrules::factsOf(*ctx.library, subject, true, false, false)) != rules::Match::No) {
                extra = effectsupport::replacedEventBonus(*ctx.library, ctx.players, controller,
                                                          rules::ReplacementSpec::ConniveEvent,
                                                          rules::ReplacementSpec::ConniveDrawLine, &unknown);
            }
            if (unknown) {
                const QString reason = QStringLiteral("%1 changes how %2 connives; resolve it by hand")
                                           .arg(nameOf(unknown), nameOf(subject));
                gaplog::noteResolveGap(ctx.game, QStringLiteral("refused:resolve"), nameOf(ctx.spell), {}, link.api,
                                       reason, QStringLiteral("resolve"));
                return reason;
            }
        }
        if (num == 0) {
            if (extra > 0) {
                const QString reason = QStringLiteral("a replacement adds a draw to connive 0; resolve it by hand");
                gaplog::noteResolveGap(ctx.game, QStringLiteral("refused:resolve"), nameOf(ctx.spell), {}, link.api,
                                       reason, QStringLiteral("resolve"));
                return reason;
            }
            // Nothing is drawn, discarded or put on, but the creature still connived (CR 701.50b).
            out.effects.append(
                std::make_shared<ConniveEffect>(ctx.library, controller, subject, QList<int>(), 0, 0, 0, 0));
            return {};
        }
        if (!rest.isEmpty() && extra > 0) {
            const QString text = QStringLiteral("a replacement changes how several creatures connive; resolve it by "
                                                "hand");
            gaplog::noteResolveGap(ctx.game, QStringLiteral("refused:resolve"), nameOf(ctx.spell), {}, link.api, text,
                                   QStringLiteral("resolve"));
            return text;
        }
        // CY3: a replacing body changes the hand the draw leaves in ways that are not known while planning, so with
        // outcomes the discard is a continuation link the resolver pauses before. Recruit keeps refusing bodies.
        const effectsupport::DrawReplacementPlan drawPlan = effectsupport::planDrawReplacement(
            ctx.game, *ctx.library, controller, num + extra,
            ctx.libraryPlan ? ctx.libraryPlan->checkFor(controller) : effectsupport::DrawCheckContext(),
            recruit ? effectsupport::DrawBodies::Refuse : effectsupport::DrawBodies::Allow);
        if (drawPlan.refusedBy) {
            gaplog::noteResolveGap(ctx.game, QStringLiteral("refused:resolve"), nameOf(ctx.spell), {}, drawPlan.gapApi,
                                   drawPlan.refusalReason, QStringLiteral("resolve"));
            return drawPlan.refusalReason;
        }
        const int counters = recruit ? 0
                                     : effectsupport::replacedCounterCount(*ctx.library, ctx.players, subject,
                                                                           controller, kPlusCounter, 1, controller);
        Server_CardZone *hand = controller->getZones().value(ZoneNames::HAND);
        Server_CardZone *deck = controller->getZones().value(ZoneNames::DECK);
        if (!hand || !deck) {
            return QStringLiteral("%1's hand or library is unavailable").arg(controller->getPlayerName());
        }
        // With extra draws only the plain case is done: every card drawn, then the discard asked.
        if (extra > 0 && (!drawPlan.outcomes.isEmpty() || drawPlan.draws != num + extra ||
                          deck->getCards().size() < num + extra || (counters > 1 && num > 1) || !ctx.canPauseAfter)) {
            const QString reason = QStringLiteral("an extra draw before this connive can't be done here; resolve it "
                                                  "by hand");
            gaplog::noteResolveGap(ctx.game, QStringLiteral("refused:resolve"), nameOf(ctx.spell), {}, link.api, reason,
                                   QStringLiteral("resolve"));
            return reason;
        }
        if (!rest.isEmpty() && (!drawPlan.outcomes.isEmpty() || drawPlan.draws != 1 || deck->getCards().isEmpty())) {
            const QString text = QStringLiteral("a draw replacement or an empty library changes how several creatures "
                                                "connive; resolve it by hand");
            gaplog::noteResolveGap(ctx.game, QStringLiteral("refused:resolve"), nameOf(ctx.spell), {}, link.api, text,
                                   QStringLiteral("resolve"));
            return text;
        }
        if (!drawPlan.outcomes.isEmpty()) {
            return planReplacedDraw(link, ctx, controller, subject ? subject->getId() : -1, num, num, counters,
                                    drawPlan, out);
        }
        if (extra == 0 && num > 1 && (drawPlan.draws != num || deck->getCards().size() < num || counters > 1)) {
            const QString reason =
                QStringLiteral(
                    "connive %1 needs %1 cards to draw and no draw or counter replacement; resolve it by hand")
                    .arg(num);
            gaplog::noteResolveGap(ctx.game, QStringLiteral("refused:resolve"), nameOf(ctx.spell), {}, link.api, reason,
                                   QStringLiteral("resolve"));
            return reason;
        }
        if (extra == 0 && num == 1 && drawPlan.draws > 1 && deck->getCards().size() > 1) {
            const QString reason =
                QStringLiteral("a draw replacement makes %1 draw %2 cards before discarding; resolve it by hand")
                    .arg(controller->getPlayerName())
                    .arg(drawPlan.draws);
            gaplog::noteResolveGap(ctx.game, QStringLiteral("refused:resolve"), nameOf(ctx.spell), {},
                                   QStringLiteral("Draw"), reason, QStringLiteral("resolve"));
            return reason;
        }
        // Recruit's token side, planned the way Endure plans its Spirit. The count is a doubler's, fixed now; whether
        // a token is made at all is decided as the effect runs.
        int tokens = 0;
        rules::TokenAppearance look;
        if (recruit) {
            const auto script = ctx.library->findToken(kSoldierScript);
            if (!script) {
                return QStringLiteral("the Human Soldier token script is missing; recruit by hand");
            }
            int replaced = 1;
            QString why;
            if (!effectsupport::replacedTokenCount(
                    *ctx.library, ctx.players, controller,
                    effectsupport::plannedTokenFacts(*ctx.library, kSoldierScript, true, false), 1, &replaced, &why)) {
                return why;
            }
            if (replaced > 0) {
                const rules::ScriptAbility tokenLink = rules::ScriptAbility::parse(
                    QStringLiteral("DB$ Token | TokenScript$ %1 | TokenAmount$ %2").arg(kSoldierScript).arg(replaced));
                effectsupport::TokenPlan tokenPlan;
                tokenPlan.total = ctx.tokensPlanned ? *ctx.tokensPlanned : 0;
                if (const QString reason = effectsupport::planTokens(*ctx.library, tokenLink, tokenPlan);
                    !reason.isEmpty()) {
                    return reason;
                }
                if (ctx.tokensPlanned) {
                    *ctx.tokensPlanned = tokenPlan.total;
                }
                tokens = replaced;
                look = rules::tokenAppearance(script->faces[0]);
            }
        }
        const bool canDraw = drawPlan.draws > 0 && !deck->getCards().isEmpty();
        if (!recruit && canDraw && ctx.canPauseAfter) {
            // P1b: draw first, then ask the discard against the hand the draw really left (CR 701.50a), so the drawn
            // card is a card the player sees and can pick like any other. The discard stage is the same link CY3 uses
            // for a replaced draw; the draw, the discard and the counter stay separate undo steps.
            out.effects.append(std::make_shared<ConniveEffect>(ctx.library, controller, nullptr, QList<int>(), 0, 0,
                                                               drawPlan.draws, drawPlan.loseLife));
            out.continuation = QStringLiteral("DB$ Connive | %1$ Discard | %2$ %3 | %4$ %5 | ConniveNum$ %6%7")
                                   .arg(kStage, kStageCtrl)
                                   .arg(controller->getPlayerId())
                                   .arg(kStageSubject)
                                   .arg(subject->getId())
                                   .arg(num)
                                   .arg(restParam(rest));
            out.continuationRefusal = QStringLiteral("this chain can't stop to ask the discard; resolve it by hand");
            return {};
        }
        if (!serverrules::canDiscard(controller, ctx.caster)) {
            // The discard can't be asked up front here; a "can't discard" static stops it, so it stays manual.
            const QString reason =
                QStringLiteral("a static stops %1 discarding; resolve it by hand").arg(controller->getPlayerName());
            gaplog::noteResolveGap(ctx.game, QStringLiteral("refused:resolve"), nameOf(ctx.spell), {}, link.api, reason,
                                   QStringLiteral("resolve"));
            return reason;
        }
        QList<int> discardIds;
        int drawnDiscards = 0;
        if (hand->getCards().isEmpty() && !canDraw) {
            // nothing to draw or discard
        } else if (hand->getCards().isEmpty()) {
            drawnDiscards = num; // every drawn card goes
        } else {
            PromptSpec prompt;
            prompt.kind = PromptSpec::PickCards;
            prompt.responderId = controller->getPlayerId();
            prompt.min = num;
            prompt.max = num;
            prompt.text =
                recruit   ? QStringLiteral("Recruit: choose a card to discard")
                : num > 1 ? QStringLiteral("%1 connives %2: choose %2 cards to discard").arg(nameOf(subject)).arg(num)
                          : QStringLiteral("%1 connives: choose a card to discard").arg(nameOf(subject));
            for (Server_Card *card : hand->getCards()) {
                PromptOption o;
                o.key = QStringLiteral("c%1").arg(card->getId());
                o.label = card->getName();
                o.playerId = controller->getPlayerId();
                o.zoneName = ZoneNames::HAND;
                o.cardId = card->getId();
                prompt.options.append(o);
            }
            if (canDraw) {
                // The drawn cards are unseen and interchangeable, so each is one option the player may pick.
                for (int i = 0; i < qMin(num, drawPlan.draws); ++i) {
                    PromptOption o;
                    o.key = kDrawKey + QString::number(i);
                    o.label =
                        num > 1 ? QStringLiteral("Drawn card %1").arg(i + 1) : QStringLiteral("The card you draw");
                    prompt.options.append(o);
                }
            }
            QStringList keys;
            if (!ctx.ask(prompt, keys)) {
                return {}; // the resolver reports the question
            }
            for (const QString &key : keys) {
                if (key.startsWith(kDrawKey)) {
                    ++drawnDiscards;
                } else {
                    const int id = key.mid(1).toInt();
                    if (!hand->getCard(id)) {
                        return QStringLiteral("the card chosen to discard is no longer in the hand");
                    }
                    discardIds.append(id);
                }
            }
        }
        out.effects.append(std::make_shared<ConniveEffect>(ctx.library, controller, subject, discardIds, drawnDiscards,
                                                           counters, drawPlan.draws, drawPlan.loseLife, tokens, look));
        return {};
    }

    // The draw, the discard and the counter are ordinary steps, which the resolver undoes itself.
    QString checkUndo(Server_Game *, const ResolveUndoStep &) const override
    {
        return {};
    }

    void undo(Server_Game *, const ResolveUndoStep &, GameEventStorage &) const override
    {
    }
};

} // namespace

std::shared_ptr<const EffectHandler> effecthandlers::makeConniveHandler()
{
    return std::make_shared<ConniveHandler>();
}
