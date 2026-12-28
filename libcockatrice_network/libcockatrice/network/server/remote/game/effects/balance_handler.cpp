// Balance: the resolve side. The support side is libcockatrice/rules/effects/balance.cpp.
// Each player brings their permanents (or their hand) down to the smallest count among the players, in turn order:
// the excess is sacrificed or discarded. One planned effect holds every player's picks, so the link's moves undo as
// one unit (the core LeaveBattlefield and Discard undos).

#include "../effect_handler.h"
#include "../effect_support.h"
#include "../server_cant_actions.h"
#include "../server_card.h"
#include "../server_card_effects.h"
#include "../server_cardzone.h"
#include "../server_eval_cache.h"
#include "../server_game.h"
#include "../server_gap_recorder.h"
#include "../server_player.h"
#include "../server_rules_support.h"
#include "resolve_arms.h"

#include <QHash>
#include <QMap>
#include <QSet>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/replacement_spec.h>
#include <libcockatrice/rules/valid_selector.h>
#include <libcockatrice/utility/zone_names.h>
#include <optional>
#include <utility>

using effecthandlers::nameOf;

namespace
{

const QString kFamily = QStringLiteral("Balance");

/// One card a Balance link takes: whose zone it is in, where a sacrificed card goes (its owner's graveyard), and
/// whether it is a hand card (discarded) rather than a battlefield permanent (sacrificed).
struct Pick
{
    Server_Player *holder;
    Server_Player *owner;
    Server_Card *card;
    bool fromHand;
    QString destination; ///< where a sacrificed card goes (its owner's graveyard, or exile when redirected)
};

/// Every pick of one Balance link. Sacrifices go through the resolver's LeaveBattlefield step (the same move and
/// undo SacrificeAll uses); discards through the Discard arm. All their undo records land in the resolve's one list.
class BalanceEffect : public PlannedEffect
{
public:
    BalanceEffect(Server_Game *_game,
                  const rules::CardScriptLibrary *_library,
                  QList<Pick> _picks,
                  QString _spellName,
                  int _casterId = -1)
        : game(_game), library(_library), picks(std::move(_picks)), spellName(std::move(_spellName)),
          casterId(_casterId)
    {
    }

    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &undoSteps) override
    {
        QMap<QString, QMap<std::pair<Server_Player *, Server_Player *>, QList<Server_Card *>>> sacrificed;
        QList<Server_Player *> discarders;
        QHash<Server_Player *, QList<Server_Card *>> discarded;
        for (const Pick &pick : picks) {
            if (pick.fromHand) {
                if (!discarders.contains(pick.holder)) {
                    discarders.append(pick.holder);
                }
                discarded[pick.holder].append(pick.card);
            } else {
                const QString destination = pick.destination.isEmpty() ? QString(ZoneNames::GRAVE) : pick.destination;
                sacrificed[destination][{pick.holder, pick.owner}].append(pick.card);
            }
        }
        for (auto it = sacrificed.cbegin(); it != sacrificed.cend(); ++it) {
            resolvearms::Step step{resolvearms::Step::LeaveBattlefield, {}, 0};
            step.sacrificed = true;
            step.destination = it.key();
            step.cards = it.value();
            QList<Event_GameLogNotice> notices;
            resolvearms::runLeaveStep(
                game, *library, step, spellName, [](Server_Card *) { return 0; }, ges, undoSteps, notices);
            for (const Event_GameLogNotice &notice : notices) {
                ges.enqueueGameEvent(notice, picks.first().holder->getPlayerId());
            }
        }
        for (Server_Player *p : discarders) {
            resolvearms::Step step{resolvearms::Step::Discard, {p}, 0};
            step.discarded = discarded.value(p);
            step.causeControllerId = casterId;
            resolvearms::executeDiscardStep(game, step, ges, undoSteps);
        }
    }

private:
    Server_Game *game;
    const rules::CardScriptLibrary *library;
    QList<Pick> picks;
    QString spellName; ///< the card resolved, named in the gap log and the notices
    int casterId;      ///< the player whose spell or ability causes the discards
};

class BalanceHandler : public EffectHandler
{
public:
    QString family() const override
    {
        return kFamily;
    }

    QStringList apis() const override
    {
        return {QStringLiteral("Balance")};
    }

    QString plan(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &out) const override
    {
        auto refuse = [&](const QString &why) -> QString {
            if (!why.isEmpty()) {
                gaplog::noteResolveGap(ctx.game, QStringLiteral("refused:resolve"),
                                       ctx.spell ? ctx.spell->getName() : QStringLiteral("Balance"), {}, link.api, why,
                                       QStringLiteral("resolve"));
            }
            return why;
        };
        if (!ctx.remembered || !ctx.library) {
            return refuse(QStringLiteral("Balance needs the resolve's bookkeeping; resolve it by hand"));
        }
        const rules::EffectCheck *check = rules::EffectRegistry::instance().find(kFamily);
        if (!check || !check->checkWithSvars || !check->checkWithSvars(link, false, ctx.svars).isEmpty()) {
            return refuse(QStringLiteral("this Balance is not resolved by the server yet"));
        }
        const bool fromHand = link.param(QStringLiteral("Zone")).trimmed() == QLatin1String("Hand");
        const QString valid = link.param(QStringLiteral("Valid")).trimmed();
        const rules::ValidSelector selector =
            fromHand ? rules::ValidSelector() : rules::ValidSelector::parseWithSVars(valid, ctx.svars);
        // APNAP: the choices go in turn order from the active player.
        Server_Player *start = ctx.caster;
        for (Server_Player *p : ctx.players) {
            if (ctx.game && p->getPlayerId() == ctx.game->getActivePlayer()) {
                start = p;
            }
        }
        const QList<Server_Player *> order = effectsupport::inTurnOrderFrom(ctx.game, ctx.players, start, false);
        std::optional<serverrules::BoardEvalScope> evalScope;
        if (!fromHand) {
            evalScope.emplace(ctx.game, *ctx.library);
        }
        QList<QList<Server_Card *>> lists;
        for (Server_Player *p : order) {
            QList<Server_Card *> cards;
            if (fromHand) {
                if (Server_CardZone *hand = p->getZones().value(ZoneNames::HAND)) {
                    for (Server_Card *card : hand->getCards()) {
                        if (!ctx.remembered->balanceLeaving.contains(card)) {
                            cards.append(card);
                        }
                    }
                }
            } else if (Server_CardZone *table = p->getZones().value(ZoneNames::TABLE)) {
                for (Server_Card *card : table->getCards()) {
                    // A card an earlier Balance link of this chain already takes leaves once (a land creature
                    // sacrificed by the Land link is not counted again by the Creature link). A permanent a
                    // CantSacrifice static covers still counts: it is controlled, it just can't be picked.
                    if (!serverrules::exists(card) || ctx.remembered->balanceLeaving.contains(card)) {
                        continue;
                    }
                    rules::CardFacts facts = serverrules::factsOf(*ctx.library, card, p == ctx.caster,
                                                                  ctx.sourcePermanent && card == ctx.sourcePermanent);
                    effectsupport::applySpellChosenType(facts, ctx.remembered);
                    const rules::Match match = selector.matches(facts);
                    if (match == rules::Match::Unknown) {
                        return refuse(
                            QStringLiteral("can't tell whether %1 is %2; resolve it by hand").arg(nameOf(card), valid));
                    }
                    if (match == rules::Match::Yes) {
                        cards.append(card);
                    }
                }
            }
            lists.append(cards);
        }
        int min = -1;
        for (const QList<Server_Card *> &list : lists) {
            min = min < 0 ? int(list.size()) : qMin(min, int(list.size()));
        }
        min = qMax(min, 0);
        QList<Pick> picks;
        for (int i = 0; i < order.size(); ++i) {
            Server_Player *p = order.at(i);
            const QList<Server_Card *> &list = lists.at(i);
            const int excess = int(list.size()) - min;
            if (excess <= 0) {
                continue;
            }
            // CANT-ACTION: a `Mode$ CantDiscard` static names this player against the caster's effect: nothing is
            // discarded from them (their hand still counted toward the minimum).
            if (fromHand && !serverrules::canDiscard(p, ctx.caster)) {
                continue;
            }
            // Whoever can't give up the excess leaves the whole Balance to the players: taking fewer would leave
            // the board wrong, and the count itself already includes what can't be sacrificed.
            QList<Server_Card *> pickable;
            for (Server_Card *card : list) {
                if (fromHand ||
                    effectsupport::moveProhibitedRefusal(card, /*sacrifice=*/true, QStringLiteral("Graveyard"),
                                                         ctx.caster, ctx.game && ctx.game->isResolvingTriggered())
                        .isEmpty()) {
                    pickable.append(card);
                }
            }
            if (pickable.size() < excess) {
                return refuse(
                    QStringLiteral("%1 can't %2 %3 card(s); resolve it by hand")
                        .arg(p->getPlayerName(), fromHand ? QStringLiteral("discard") : QStringLiteral("sacrifice"))
                        .arg(excess));
            }
            QList<Server_Card *> chosen;
            if (excess == list.size()) {
                chosen = list; // everything goes: nobody has a choice
            } else {
                if (!ctx.ask) {
                    return refuse(QStringLiteral("Balance needs %1 to choose the cards to %2")
                                      .arg(p->getPlayerName(),
                                           fromHand ? QStringLiteral("discard") : QStringLiteral("sacrifice")));
                }
                PromptSpec prompt;
                prompt.kind = PromptSpec::PickCards;
                prompt.responderId = p->getPlayerId();
                prompt.min = prompt.max = excess;
                prompt.text = fromHand ? QStringLiteral("Choose %1 to discard").arg(excess)
                                       : QStringLiteral("Choose %1 to sacrifice").arg(excess);
                for (Server_Card *card : pickable) {
                    PromptOption option;
                    option.key = QStringLiteral("c%1").arg(card->getId());
                    option.label = nameOf(card);
                    option.playerId = p->getPlayerId();
                    option.zoneName = fromHand ? QString(ZoneNames::HAND) : QString(ZoneNames::TABLE);
                    option.cardId = card->getId();
                    prompt.options.append(option);
                }
                QStringList keys;
                if (!ctx.ask(prompt, keys)) {
                    return {}; // the question is open: the resolver reports it, nothing has changed
                }
                for (const QString &key : keys) {
                    for (Server_Card *card : list) {
                        if (key == QStringLiteral("c%1").arg(card->getId())) {
                            chosen.append(card);
                        }
                    }
                }
                if (chosen.size() != excess) {
                    return refuse(QStringLiteral("the chosen cards for %1 no longer fit the board; resolve it by hand")
                                      .arg(p->getPlayerName()));
                }
            }
            for (Server_Card *card : chosen) {
                ctx.remembered->balanceLeaving.insert(card);
                Server_Player *owner = p;
                if (fromHand) {
                    // A discard-to-battlefield replacement (Dodecapod) the server can't apply: leave it to the player.
                    effectsupport::AutomatedMoveOptions moveOptions;
                    moveOptions.cause = effectsupport::DiscardCause::Effect;
                    moveOptions.causeControllerId = ctx.caster ? ctx.caster->getPlayerId() : -1;
                    const effectsupport::AutomatedMoveResult move =
                        effectsupport::automatedMove(*ctx.library, ctx.players, card, p, p, QStringLiteral("Hand"),
                                                     QStringLiteral("Graveyard"), moveOptions);
                    if (!move.refusal.isEmpty() || move.verdict.blocker) {
                        return refuse(QStringLiteral("%1 changes where a discarded card goes; resolve it by hand")
                                          .arg(nameOf(move.verdict.blocker ? move.verdict.blocker : card)));
                    }
                    picks.append({p, owner, card, true, QString()});
                    continue;
                }
                if (const QString reason = effectsupport::findOwner(ctx.game, card, p, owner); !reason.isEmpty()) {
                    return refuse(reason);
                }
                effectsupport::AutomatedMoveOptions moveOptions;
                moveOptions.sacrifice = true;
                moveOptions.causePlayer = ctx.caster;
                const effectsupport::AutomatedMoveResult move = effectsupport::automatedMove(
                    *ctx.library, ctx.players, card, p, owner, QStringLiteral("Battlefield"),
                    effectsupport::forgeZone(ZoneNames::GRAVE), moveOptions);
                if (move.prohibited || !move.refusal.isEmpty()) {
                    return refuse(
                        move.refusal.isEmpty()
                            ? QStringLiteral("%1 changes where cards go; resolve it by hand").arg(nameOf(card))
                            : move.refusal);
                }
                if (move.verdict.blocker) {
                    return refuse(QStringLiteral("%1 changes where cards go; resolve it by hand")
                                      .arg(nameOf(move.verdict.blocker)));
                }
                QString sacrificeDestination = ZoneNames::GRAVE;
                if (move.verdict.redirector) {
                    // An unearthed permanent is exiled instead of going to the graveyard; the verdict says where it
                    // goes, so apply that move and sacrifice the rest normally.
                    const bool selfExile =
                        move.verdict.redirector == card &&
                        (card->isUnearthed() || effectsupport::exiledIfLeaves(card, p)) &&
                        move.verdict.zone == QLatin1String(ZoneNames::EXILE) && move.verdict.followUp.svar.isEmpty() &&
                        move.verdict.followUp.counterType.isEmpty() && !move.verdict.shuffle && !move.verdict.madness;
                    if (!selfExile) {
                        return refuse(QStringLiteral("%1 changes where cards go; resolve it by hand")
                                          .arg(nameOf(move.verdict.redirector)));
                    }
                    sacrificeDestination = move.verdict.zone;
                }
                if (ctx.markLeaving) {
                    ctx.markLeaving(card, sacrificeDestination);
                }
                picks.append({p, owner, card, false, sacrificeDestination});
            }
        }
        if (!picks.isEmpty()) {
            out.effects.append(std::make_shared<BalanceEffect>(ctx.game, ctx.library, picks,
                                                               ctx.spell ? nameOf(ctx.spell) : QString(kFamily),
                                                               ctx.caster ? ctx.caster->getPlayerId() : -1));
        }
        return {};
    }

    QString checkUndo(Server_Game *, const ResolveUndoStep &) const override
    {
        return {};
    }

    void undo(Server_Game *, const ResolveUndoStep &, GameEventStorage &) const override
    {
    }
};

} // namespace

std::shared_ptr<const EffectHandler> effecthandlers::makeBalanceHandler()
{
    return std::make_shared<BalanceHandler>();
}
