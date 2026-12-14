// Connive (CR 701.50): the resolve side. The support side is libcockatrice/rules/effects/connive.cpp.
//
// The conniving creature's controller draws a card, then discards a card (one PICK_CARDS prompt: a card in hand now,
// or "the card you draw", which is chosen without showing the top of the library). If the discarded card is a nonland
// card, the creature gets a +1/+1 counter (replacement effects that change counters keep the link manual). A creature
// that has left the battlefield by then still draws and discards but gets no counter. The draw and the discard are the
// ordinary Draw and Discard undo steps and the counter is a CardCounter step, so the resolver undoes them itself.
// The hand is read when the link is planned, so a card an earlier link of the same resolve draws is not offered (Learn
// has the same limit). A discarded card whose types are unknown gets no counter and a notice. Generic over every card:
// it never reads a card name.
//
// Recruit (`DB$ Recruit`) shares the draw and the discard: its controller draws, discards, and if the discarded card is
// a nonland card creates 1/1 white Human Soldier creature token(s) instead of a counter. There is no conniving
// creature. Which card is discarded is only known when the drawn card is the one discarded, so the token is decided
// as the effect runs; how many tokens a doubler makes is worked out when it is planned. The tokens are a CreateTokens
// undo step recorded after the discard, so the resolver undoes them first. Other players recruiting stay manual.

#include "../../server_response_containers.h"
#include "../defined_resolver.h"
#include "../effect_handler.h"
#include "../effect_support.h"
#include "../server_card.h"
#include "../server_cardzone.h"
#include "../server_game.h"
#include "../server_gap_recorder.h"
#include "../server_mutators.h"
#include "../server_player.h"
#include "../server_prompt.h"
#include "../server_rules_support.h"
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

class ConniveEffect : public PlannedEffect
{
public:
    ConniveEffect(const rules::CardScriptLibrary *_library,
                  Server_Player *_controller,
                  Server_Card *_subject,
                  int _discardId,
                  int _counters,
                  int _drawCount,
                  int _loseLife,
                  int _tokens = 0,
                  rules::TokenAppearance _look = rules::TokenAppearance())
        : library(_library), controller(_controller), subject(_subject), discardId(_discardId), counters(_counters),
          drawCount(_drawCount), loseLife(_loseLife), tokens(_tokens), look(std::move(_look))
    {
    }

    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &undoSteps) override
    {
        Server_CardZone *hand = controller->getZones().value(ZoneNames::HAND);
        Server_CardZone *table = controller->getZones().value(ZoneNames::TABLE);
        if (!hand) {
            return;
        }
        ResolveUndoStep drawn;
        if (drawCount > 0) {
            QSet<int> beforeIds;
            for (const Server_Card *c : hand->getCards()) {
                beforeIds.insert(c->getId());
            }
            controller->drawCards(ges, drawCount);
            drawn.kind = ResolveUndoStep::Draw;
            drawn.playerId = controller->getPlayerId();
            for (const Server_Card *c : hand->getCards()) {
                if (!beforeIds.contains(c->getId())) {
                    drawn.drawnCardIds.append(c->getId());
                }
            }
            if (!drawn.drawnCardIds.isEmpty()) {
                undoSteps.append(drawn);
                controller->noteDrawEvents(drawn.drawnCardIds.size());
            }
        }
        if (loseLife > 0) {
            ResolveUndoStep lifeStep;
            mutators::changeLife(controller, ges, -loseLife, &lifeStep);
            if (lifeStep.lifeDelta != 0) {
                undoSteps.append(lifeStep);
            }
        }
        const int pickedId = discardId == kDrawnCard ? drawn.drawnCardIds.value(0, -1) : discardId;
        Server_Card *picked = pickedId >= 0 ? hand->getCard(pickedId) : nullptr;
        if (!picked) {
            return; // nothing left to discard (an empty library and hand), or the card left the hand
        }
        const rules::CardFacts facts = serverrules::factsOf(*library, picked, true, false);
        const bool nonland = facts.typesKnown && !facts.types.contains(QStringLiteral("Land"));
        resolvearms::Step discarding{resolvearms::Step::Discard, {controller}, 0};
        discarding.discarded = {picked};
        resolvearms::executeDiscardStep(controller->getGame(), discarding, ges, undoSteps);
        if (!facts.typesKnown) {
            rules::reportGap(QStringLiteral("manual:connive-types"), picked->getName());
            Event_GameLogNotice notice;
            notice.set_notice_type(Event_GameLogNotice::CARD_PARTIALLY_RESOLVED);
            notice.set_card_name(subject ? subject->getName().toStdString()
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
            ResolveUndoStep step;
            step.kind = ResolveUndoStep::CreateTokens;
            step.playerId = controller->getPlayerId();
            for (int i = 0; i < tokens; ++i) {
                const int x = qMax(0, table->getFreeGridColumn(-1, look.row, look.name, false));
                Server_Card *token = controller->createTokenCard(
                    table, {look.name, QString()}, x, look.row, look.annotation, true, ges, false, look.color, look.pt);
                token->setTokenScript(kSoldierScript);
                step.createdTokenIds.append(token->getId());
            }
            undoSteps.append(step);
            return;
        }
        const bool onTable = subject && table && table->getCard(subject->getId()) == subject;
        if (!nonland || counters <= 0 || !onTable) {
            return;
        }
        const int counterId = subject->counterIdForType(kPlusCounter);
        const int before = subject->getCounter(counterId);
        Command_SetCardCounter cmd;
        cmd.set_zone(ZoneNames::TABLE);
        cmd.set_card_id(subject->getId());
        cmd.set_counter_type(kPlusCounter.toStdString());
        cmd.set_counter_value(before + counters);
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

    static constexpr int kDrawnCard = -2; ///< discardId: the card this connive draws

private:
    const rules::CardScriptLibrary *library;
    Server_Player *controller;
    Server_Card *subject;
    int discardId;
    int counters;
    int drawCount;
    int loseLife;
    int tokens;
    rules::TokenAppearance look;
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

    QString plan(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &out) const override
    {
        if (!ctx.library) {
            return QStringLiteral("Connive needs the card scripts; resolve it by hand");
        }
        const bool recruit = link.api == kRecruit;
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
            if (named.size() != 1) {
                return named.isEmpty() ? QStringLiteral("no creature is left to connive; resolve it by hand")
                                       : QStringLiteral("several creatures connive; resolve it by hand");
            }
            subject = named.first().card;
            controller = named.first().controller;
        }
        if (!controller || (!recruit && !subject)) {
            return QStringLiteral("the conniving creature is not on the battlefield; resolve it by hand");
        }
        if (!recruit && ctx.isLeaving && ctx.isLeaving(subject)) {
            return QStringLiteral("%1 is leaving the battlefield; connive by hand").arg(nameOf(subject));
        }
        if (!recruit) {
            if (const Server_Card *replacer = effectsupport::blockingReplacer(*ctx.library, ctx.players,
                                                                              rules::ReplacementSpec::AddCounterEvent)) {
                const QString reason = QStringLiteral("%1 changes how this happens; resolve it by hand").arg(nameOf(replacer));
                gaplog::recordGap(ctx.game, QStringLiteral("refused:resolve"), nameOf(ctx.spell), {}, link.api, reason,
                                  QStringLiteral("resolve"));
                return reason;
            }
        }
        const effectsupport::DrawReplacementPlan drawPlan =
            effectsupport::planDrawReplacement(ctx.game, *ctx.library, controller, 1);
        if (drawPlan.refusedBy) {
            gaplog::recordGap(ctx.game, QStringLiteral("refused:resolve"), nameOf(ctx.spell), {}, drawPlan.gapApi,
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
        if (drawPlan.draws > 1 && deck->getCards().size() > 1) {
            const QString reason =
                QStringLiteral("a draw replacement makes %1 draw %2 cards before discarding; resolve it by hand")
                    .arg(controller->getPlayerName())
                    .arg(drawPlan.draws);
            gaplog::recordGap(ctx.game, QStringLiteral("refused:resolve"), nameOf(ctx.spell), {}, QStringLiteral("Draw"),
                              reason, QStringLiteral("resolve"));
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
        int discardId = -1;
        if (hand->getCards().isEmpty() && !canDraw) {
            discardId = -1; // nothing to draw or discard
        } else if (hand->getCards().isEmpty()) {
            discardId = ConniveEffect::kDrawnCard;
        } else {
            PromptSpec prompt;
            prompt.kind = PromptSpec::PickCards;
            prompt.responderId = controller->getPlayerId();
            prompt.min = 1;
            prompt.max = 1;
            prompt.text = recruit ? QStringLiteral("Recruit: choose a card to discard")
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
                PromptOption o;
                o.key = kDrawKey;
                o.label = QStringLiteral("The card you draw");
                prompt.options.append(o);
            }
            QStringList keys;
            if (!ctx.ask(prompt, keys)) {
                return {}; // the resolver reports the question
            }
            if (keys.value(0) == kDrawKey) {
                discardId = ConniveEffect::kDrawnCard;
            } else {
                discardId = keys.value(0).mid(1).toInt();
                if (!hand->getCard(discardId)) {
                    return QStringLiteral("the card chosen to discard is no longer in the hand");
                }
            }
        }
        out.effects.append(std::make_shared<ConniveEffect>(ctx.library, controller, subject, discardId, counters,
                                                          drawPlan.draws, drawPlan.loseLife, tokens, look));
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
