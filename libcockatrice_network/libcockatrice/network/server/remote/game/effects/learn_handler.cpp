// Learn (CR 701.48): the resolve side. The support side is libcockatrice/rules/effects/learn.cpp.
//
// "You may reveal a Lesson card you own from outside the game and put it into your hand, or discard a card to draw a
// card." The sideboard is the outside of the game: one PICK_MODE prompt offers only what is possible (fetch a Lesson
// from the sideboard, rummage when the hand isn't empty) and always "do neither"; a second PICK_CARDS prompt picks the
// card. The rummage is the ordinary discard and draw steps, so their undo is the usual one. The fetch moves the card
// sideboard to hand and records one Handler step that moves it back. Known limit: the hand is read when the link is
// planned, so a card an earlier link of the same resolve draws can't be picked for the rummage.

#include "../effect_handler.h"
#include "../effect_support.h"
#include "../server_card.h"
#include "../server_cardzone.h"
#include "../server_effect_statics.h"
#include "../server_eval_cache.h"
#include "../server_game.h"
#include "../server_gap_recorder.h"
#include "../server_mutators.h"
#include "../server_player.h"
#include "../server_prompt.h"
#include "../server_rules_support.h"
#include "library_ledger.h"
#include "replacement_body.h"
#include "resolve_arms.h"

#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/parsed_specs.h>
#include <libcockatrice/rules/replacement_spec.h>
#include <libcockatrice/utility/zone_names.h>

using effecthandlers::findLivePlayer;

namespace
{

const QString kFamily = QStringLiteral("Learn");
const QString kCard = QStringLiteral("card");

PromptOption modeOption(const QString &key, const QString &label)
{
    PromptOption option;
    option.key = key;
    option.label = label;
    return option;
}

PromptOption cardOption(const Server_Card *card, int playerId, const QString &zone, int position)
{
    PromptOption option;
    option.key = QStringLiteral("c%1").arg(card->getId());
    option.label = card->getName();
    option.playerId = playerId;
    option.zoneName = zone;
    option.cardId = position; // a hidden zone (the sideboard) is addressed by position
    return option;
}

const QString kReturned = QStringLiteral("returned");

/// t8-638c: what the learn replacement lines in play say about @p player's learn. `returners` are the cards in
/// @p player's own graveyard whose `LearnReturnLine` offers to return them instead (Retriever Phoenix); `unknown`
/// names a holder of any other line for the Learn event (battlefield or graveyard, or an Effect's), which keeps the
/// learn manual.
struct LearnLines
{
    QList<Server_Card *> returners;
    const Server_Card *unknown = nullptr;
};

LearnLines learnLinesOf(const EffectPlanContext &ctx, const Server_Player *player)
{
    LearnLines out;
    if (ctx.players.isEmpty() || !ctx.players.first()->getGame() || !ctx.library) {
        return out;
    }
    serverrules::BoardEvalScope evalScope(ctx.players.first()->getGame(), *ctx.library);
    for (Server_Player *holder : ctx.players) {
        for (const char *zoneName : {ZoneNames::TABLE, ZoneNames::GRAVE}) {
            const Server_CardZone *zone = holder->getZones().value(zoneName);
            const bool onTable = QLatin1String(zoneName) == QLatin1String(ZoneNames::TABLE);
            for (Server_Card *card : zone ? zone->getCards() : QList<Server_Card *>()) {
                if (onTable && (card->getFaceDown() || card->getPhasedOut())) {
                    continue;
                }
                const rules::CardFace *face = serverrules::faceOf(*ctx.library, card);
                for (const rules::ScriptAbility &r : face ? face->replacements : QList<rules::ScriptAbility>()) {
                    const rules::ReplacementSpec spec = rules::cachedReplacementSpec(*face, r);
                    if (!(spec.events & rules::ReplacementSpec::LearnEvent) || spec.isInert()) {
                        continue;
                    }
                    if (spec.kind == rules::ReplacementSpec::LearnReturnLine) {
                        if (!onTable && holder == player) {
                            out.returners.append(card); // `ValidPlayer$ You`, `ActiveZones$ Graveyard`
                        }
                    } else {
                        out.unknown = out.unknown ? out.unknown : card;
                    }
                }
            }
        }
    }
    for (const serverrules::EffectReplacementSource &source :
         serverrules::effectReplacementSources(ctx.players.first()->getGame(), *ctx.library)) {
        for (const rules::ScriptAbility &r : source.lines) {
            const rules::ReplacementSpec spec = rules::cachedReplacementSpec(*source.face, r);
            if ((spec.events & rules::ReplacementSpec::LearnEvent) && !spec.isInert()) {
                out.unknown = out.unknown ? out.unknown : source.card;
            }
        }
    }
    return out;
}

/// t8-638c: the replaced learn: the holder returns from the graveyard to the battlefield instead.
class LearnReturnEffect : public PlannedEffect
{
public:
    LearnReturnEffect(Server_Player *_player, Server_Card *_holder) : player(_player), holder(_holder)
    {
    }

    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &undoSteps) override
    {
        Server_CardZone *grave = player->getZones().value(ZoneNames::GRAVE);
        Server_CardZone *table = player->getZones().value(ZoneNames::TABLE);
        const int id = holder->getId();
        if (!grave || !table || grave->getCard(id) != holder) {
            return; // it left the graveyard: nothing returns
        }
        CardToMove move;
        move.set_card_id(id);
        if (mutators::moveCard(player, ges, grave, {&move}, table, 0, kAutoTableRow) != Response::RespOk ||
            !table->getCard(id)) {
            return;
        }
        ResolveUndoStep step;
        step.kind = ResolveUndoStep::Handler;
        step.handler = kFamily;
        step.playerId = player->getPlayerId();
        step.data.insert(kReturned, id);
        undoSteps.append(step);
    }

private:
    Server_Player *player;
    Server_Card *holder;
};

class LearnEffect : public PlannedEffect
{
public:
    LearnEffect(const rules::CardScriptLibrary *_library,
                Server_Player *_player,
                Server_Card *_fetch,
                Server_Card *_discard,
                bool _drawPlanned = false)
        : library(_library), player(_player), fetch(_fetch), discard(_discard), drawPlanned(_drawPlanned)
    {
    }

    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &undoSteps) override
    {
        Server_CardZone *hand = player->getZones().value(ZoneNames::HAND);
        if (fetch) {
            Server_CardZone *sideboard = player->getZones().value(ZoneNames::SIDEBOARD);
            const int position = sideboard ? int(sideboard->getCards().indexOf(fetch)) : -1;
            if (!hand || position < 0) {
                return; // the card is gone from the sideboard: nothing to fetch
            }
            const int fetchId = fetch->getId();
            // CR 701.48a: the Lesson is revealed from outside the game before it goes into the hand (CR 701.20).
            player->revealCards(sideboard, {fetch}, {fetchId}, false, -1, false, ges);
            CardToMove move;
            move.set_card_id(position); // a hidden zone addresses a card by position
            if (mutators::moveCard(player, ges, sideboard, {&move}, hand, 0, 0) == Response::RespOk) {
                ResolveUndoStep step;
                step.kind = ResolveUndoStep::Handler;
                step.handler = kFamily;
                step.playerId = player->getPlayerId();
                step.data.insert(kCard, fetchId);
                undoSteps.append(step);
            }
            return;
        }
        if (!discard || !hand || hand->getCard(discard->getId()) != discard) {
            return; // the card left the hand: no rummage
        }
        resolvearms::Step discarding{resolvearms::Step::Discard, {player}, 0};
        discarding.discarded = {discard};
        resolvearms::executeDiscardStep(player->getGame(), discarding, ges, undoSteps);
        if (drawPlanned) {
            return; // C1-10: a body replaced the draw; plan() queued the draws and the body as separate effects
        }

        int draws = 1;
        int loseLife = 0;
        if (library && player->getGame()) {
            const effectsupport::DrawReplacementPlan drawPlan =
                effectsupport::planDrawReplacement(player->getGame(), *library, player, 1);
            if (drawPlan.refusedBy) {
                gaplog::noteResolveGap(player->getGame(), QStringLiteral("refused:learn-draw"),
                                       drawPlan.refusedBy->getName(), {}, drawPlan.gapApi, drawPlan.refusalReason,
                                       QStringLiteral("learn"));
                Event_GameLogNotice notice;
                notice.set_notice_type(Event_GameLogNotice::CARD_PARTIALLY_RESOLVED);
                notice.set_card_name("Learn");
                notice.set_reason(drawPlan.refusalReason.toStdString());
                ges.enqueueGameEvent(notice, player->getPlayerId());
                return;
            }
            draws = drawPlan.draws;
            loseLife = drawPlan.loseLife;
        }
        if (draws > 0) {
            QSet<int> beforeIds;
            for (const Server_Card *c : hand->getCards()) {
                beforeIds.insert(c->getId());
            }
            player->drawCards(ges, draws);
            ResolveUndoStep drawn;
            drawn.kind = ResolveUndoStep::Draw;
            drawn.playerId = player->getPlayerId();
            for (const Server_Card *c : hand->getCards()) {
                if (!beforeIds.contains(c->getId())) {
                    drawn.drawnCardIds.append(c->getId());
                }
            }
            if (!drawn.drawnCardIds.isEmpty()) {
                undoSteps.append(drawn);
                player->noteDrawEvents(drawn.drawnCardIds.size());
            }
        }
        if (loseLife > 0) {
            ResolveUndoStep lifeStep;
            mutators::changeLife(player, ges, -loseLife, &lifeStep);
            if (lifeStep.lifeDelta != 0) {
                undoSteps.append(lifeStep);
            }
        }
    }

private:
    const rules::CardScriptLibrary *library;
    Server_Player *player;
    Server_Card *fetch;
    Server_Card *discard;
    bool drawPlanned;
};

/// C1-10: one planned piece of a replaced rummage draw: draw cards, then lose life, with the resolver's own undo
/// steps.
class RummageDrawEffect : public PlannedEffect
{
public:
    RummageDrawEffect(Server_Player *_player, int _draws, int _loseLife)
        : player(_player), draws(_draws), loseLife(_loseLife)
    {
    }

    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &undoSteps) override
    {
        Server_CardZone *hand = player->getZones().value(ZoneNames::HAND);
        if (hand && draws > 0) {
            QSet<int> beforeIds;
            for (const Server_Card *c : hand->getCards()) {
                beforeIds.insert(c->getId());
            }
            player->drawCards(ges, draws);
            ResolveUndoStep drawn;
            drawn.kind = ResolveUndoStep::Draw;
            drawn.playerId = player->getPlayerId();
            for (const Server_Card *c : hand->getCards()) {
                if (!beforeIds.contains(c->getId())) {
                    drawn.drawnCardIds.append(c->getId());
                }
            }
            if (!drawn.drawnCardIds.isEmpty()) {
                undoSteps.append(drawn);
                player->noteDrawEvents(drawn.drawnCardIds.size());
            }
        }
        if (loseLife > 0) {
            ResolveUndoStep lifeStep;
            mutators::changeLife(player, ges, -loseLife, &lifeStep);
            if (lifeStep.lifeDelta != 0) {
                undoSteps.append(lifeStep);
            }
        }
    }

private:
    Server_Player *player;
    int draws;
    int loseLife;
};

class LearnHandler : public EffectHandler
{
public:
    QString family() const override
    {
        return kFamily;
    }

    QStringList apis() const override
    {
        return {QStringLiteral("Learn")};
    }

    QString plan(const rules::ScriptAbility &, const EffectPlanContext &ctx, EffectPlan &out) const override
    {
        Server_Player *player = ctx.caster;
        if (!player || !ctx.library) {
            return QStringLiteral("Learn needs the card scripts; resolve it by hand");
        }
        if (ctx.targeted) {
            return QStringLiteral("Learn with a target is not resolved by the server yet");
        }
        const LearnLines lines = learnLinesOf(ctx, player);
        if (lines.unknown) {
            return QStringLiteral("%1 changes how learning works; resolve it by hand")
                .arg(effecthandlers::nameOf(lines.unknown));
        }
        for (Server_Card *holder : lines.returners) {
            // The return is a Graveyard -> Battlefield move: a replacement of it (Grafdigger's Cage, Containment
            // Priest) keeps the learn manual.
            if (const Server_Card *replacer = effectsupport::blockingReplacer(
                    *ctx.library, ctx.players, rules::ReplacementSpec::MoveEvent, holder, QStringLiteral("Graveyard"),
                    QStringLiteral("Battlefield"))) {
                return QStringLiteral("%1 changes where cards go; resolve it by hand")
                    .arg(effecthandlers::nameOf(replacer));
            }
            // CR 616.1: a replacement of "would learn" that the holder may decline; accepting replaces the learn.
            PromptSpec ask;
            ask.kind = PromptSpec::Confirm;
            ask.responderId = player->getPlayerId();
            ask.text = QStringLiteral("Return %1 to the battlefield instead of learning?").arg(holder->getName());
            ask.options = {{QStringLiteral("yes"), QStringLiteral("Yes")},
                           {QStringLiteral("no"), QStringLiteral("No")}};
            QStringList answer;
            if (!ctx.ask(ask, answer)) {
                return {}; // the resolver reports the question
            }
            if (answer.value(0) == QLatin1String("yes")) {
                out.effects.append(std::make_shared<LearnReturnEffect>(player, holder));
                return {};
            }
        }
        Server_CardZone *hand = player->getZones().value(ZoneNames::HAND);
        Server_CardZone *sideboard = player->getZones().value(ZoneNames::SIDEBOARD);
        QList<Server_Card *> lessons;
        if (sideboard) {
            for (Server_Card *card : sideboard->getCards()) {
                const rules::CardFacts facts = serverrules::factsOf(*ctx.library, card, true, false);
                if (facts.typesKnown && facts.types.contains(QStringLiteral("Lesson"))) {
                    lessons.append(card);
                }
            }
        }
        const QList<Server_Card *> inHand = hand ? hand->getCards() : QList<Server_Card *>();
        if (lessons.isEmpty() && inHand.isEmpty()) {
            return {}; // nothing to fetch and nothing to discard
        }

        PromptSpec mode;
        mode.kind = PromptSpec::PickMode;
        mode.responderId = player->getPlayerId();
        mode.min = 1;
        mode.max = 1;
        mode.text = QStringLiteral("Learn");
        if (!lessons.isEmpty()) {
            mode.options.append(
                modeOption(QStringLiteral("fetch"), QStringLiteral("Put a Lesson from your sideboard into your hand")));
        }
        if (!inHand.isEmpty()) {
            mode.options.append(
                modeOption(QStringLiteral("rummage"), QStringLiteral("Discard a card, then draw a card")));
        }
        mode.options.append(modeOption(QStringLiteral("none"), QStringLiteral("Do neither")));
        QStringList keys;
        if (!ctx.ask(mode, keys)) {
            return {}; // the resolver reports the question
        }
        const QString choice = keys.value(0);
        if (choice != QLatin1String("fetch") && choice != QLatin1String("rummage")) {
            return {};
        }
        const bool fetch = choice == QLatin1String("fetch");
        const QList<Server_Card *> &candidates = fetch ? lessons : inHand;

        PromptSpec pick;
        pick.kind = PromptSpec::PickCards;
        pick.responderId = player->getPlayerId();
        pick.min = 1;
        pick.max = 1;
        pick.text = fetch ? QStringLiteral("Choose a Lesson to put into your hand")
                          : QStringLiteral("Choose a card to discard");
        for (int i = 0; i < candidates.size(); ++i) {
            const Server_Card *card = candidates.at(i);
            pick.options.append(cardOption(card, player->getPlayerId(), fetch ? ZoneNames::SIDEBOARD : ZoneNames::HAND,
                                           fetch ? int(sideboard->getCards().indexOf(card)) : card->getId()));
        }
        keys.clear();
        if (!ctx.ask(pick, keys)) {
            return {};
        }
        Server_Card *chosen = nullptr;
        for (Server_Card *card : candidates) {
            if (card->getId() == keys.value(0).mid(1).toInt()) {
                chosen = card;
            }
        }
        if (!chosen) {
            return QStringLiteral("the card chosen for Learn is no longer there; resolve it by hand");
        }
        if (!fetch) {
            effectsupport::DrawCheckContext dctx =
                ctx.libraryPlan ? ctx.libraryPlan->checkFor(player) : effectsupport::DrawCheckContext();
            dctx.handSizeDelta -= 1; // the discard comes first
            const effectsupport::DrawReplacementPlan drawPlan = effectsupport::planDrawReplacement(
                ctx.game, *ctx.library, player, 1, dctx, effectsupport::DrawBodies::Allow);
            if (drawPlan.refusedBy) {
                gaplog::noteResolveGap(ctx.game, QStringLiteral("refused:resolve"), effecthandlers::nameOf(ctx.spell),
                                       {}, drawPlan.gapApi, drawPlan.refusalReason, QStringLiteral("resolve"));
                return drawPlan.refusalReason;
            }
            if (!drawPlan.outcomes.isEmpty()) {
                // C1-10: the discard, then each replaced draw as its own effect (a body after the draws before it).
                out.effects.append(std::make_shared<LearnEffect>(ctx.library, player, nullptr, chosen, true));
                if (const QString reason = effecthandlers::planDrawOutcomes(
                        ctx, player, drawPlan,
                        [](Server_Player *who, int amount) -> std::shared_ptr<PlannedEffect> {
                            return std::make_shared<RummageDrawEffect>(who, amount, 0);
                        },
                        out.effects);
                    !reason.isEmpty()) {
                    out.effects.clear();
                    return reason;
                }
                if (drawPlan.loseLife > 0) {
                    out.effects.append(std::make_shared<RummageDrawEffect>(player, 0, drawPlan.loseLife));
                }
                return {};
            }
        }
        out.effects.append(
            std::make_shared<LearnEffect>(ctx.library, player, fetch ? chosen : nullptr, fetch ? nullptr : chosen));
        return {};
    }

    QString checkUndo(Server_Game *game, const ResolveUndoStep &step) const override
    {
        Server_Player *p = findLivePlayer(game, step.playerId);
        Server_CardZone *hand = p ? p->getZones().value(ZoneNames::HAND) : nullptr;
        if (step.data.contains(kReturned)) {
            Server_CardZone *table = p ? p->getZones().value(ZoneNames::TABLE) : nullptr;
            if (!table || !table->getCard(step.data.value(kReturned).toInt())) {
                return QStringLiteral("the card returned instead of learning has left the battlefield");
            }
            return {};
        }
        if (!hand || !hand->getCard(step.data.value(kCard).toInt())) {
            return QStringLiteral("the Lesson learned is no longer in the hand");
        }
        return {};
    }

    void undo(Server_Game *game, const ResolveUndoStep &step, GameEventStorage &ges) const override
    {
        Server_Player *p = findLivePlayer(game, step.playerId);
        CardToMove move;
        if (step.data.contains(kReturned)) {
            move.set_card_id(step.data.value(kReturned).toInt());
            mutators::moveCard(p, ges, p->getZones().value(ZoneNames::TABLE), {&move},
                               p->getZones().value(ZoneNames::GRAVE), 0, 0, false);
            return;
        }
        move.set_card_id(step.data.value(kCard).toInt());
        mutators::moveCard(p, ges, p->getZones().value(ZoneNames::HAND), {&move},
                           p->getZones().value(ZoneNames::SIDEBOARD), 0, 0, false);
    }
};

} // namespace

std::shared_ptr<const EffectHandler> effecthandlers::makeLearnHandler()
{
    return std::make_shared<LearnHandler>();
}
