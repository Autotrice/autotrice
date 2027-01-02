// Soulbond (CR 702.95): the resolve side. The support side is libcockatrice/rules/effects/soulbond.cpp.
//
// `DB$ Soulbond | Pair$ Pick` (this creature entered): its controller picks an unpaired creature they control.
// `DB$ Soulbond | Pair$ Entering` (another creature they control entered): that creature is the partner. Either way
// both must still be unpaired creatures on the same battlefield when the trigger resolves, or nothing happens. The pair
// is each card's `pairedWith` record; it ends by itself when either leaves, changes controller or stops being a
// creature (serverrules::livePartnerOf). Pairing changes what `Paired`/`PairedWith` statics see, so the cached board
// reads are dropped. Undo clears both records.
#include "../effect_handler.h"
#include "../effect_support_utils.h"
#include "../server_card.h"
#include "../server_cardzone.h"
#include "../server_eval_cache.h"
#include "../server_game.h"
#include "../server_gap_recorder.h"
#include "../server_player.h"
#include "../server_rules_support.h"

#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/effects/soulbond_spec.h>
#include <libcockatrice/utility/zone_names.h>

using effecthandlers::nameOf;

namespace
{

const QString kFamily = QStringLiteral("Soulbond");

/// PHASING/UNDO: the physical card on @p playerId's battlefield, even while phased out. Undo must find and unpair a
/// card that phased out after the pair was made, so this walks tableCardsOf on purpose instead of the existence gate.
Server_Card *physicalTableCard(Server_Game *game, int playerId, int cardId)
{
    auto *player = qobject_cast<Server_Player *>(game->getPlayers().value(playerId, nullptr));
    if (!player) {
        return nullptr;
    }
    for (Server_Card *card : serverrules::tableCardsOf(player)) {
        if (card->getId() == cardId) {
            return card;
        }
    }
    return nullptr;
}

/// 0 when @p card is an unpaired creature on a battlefield, 1 when it is not, -1 when its types can't be told.
int pairable(const rules::CardScriptLibrary &library, const Server_Card *card)
{
    if (!serverrules::onBattlefield(card) || serverrules::livePartnerOf(library, card)) {
        return 1;
    }
    const rules::CardFacts facts = serverrules::factsOf(library, card, true);
    if (!facts.typesKnown) {
        return -1;
    }
    return facts.types.contains(QStringLiteral("Creature")) ? 0 : 1;
}

class PairEffect : public PlannedEffect
{
public:
    PairEffect(Server_Game *_game, Server_Card *_a, Server_Card *_b) : game(_game), a(_a), b(_b)
    {
    }

    void execute(GameEventStorage &, QList<ResolveUndoStep> &undoSteps) override
    {
        a->setPairedWith(b);
        b->setPairedWith(a);
        serverrules::invalidateActiveEvalCache(game);
        ResolveUndoStep undoStep =
            effecthandlers::handlerStep(kFamily, a->getZone()->getPlayer()->getPlayerId(), a->getId());
        undoStep.drawnCardIds = {b->getZone()->getPlayer()->getPlayerId(), b->getId()};
        undoSteps.append(undoStep);
    }

private:
    Server_Game *game;
    Server_Card *a;
    Server_Card *b;
};

class Handler : public EffectHandler
{
public:
    QString family() const override
    {
        return kFamily;
    }

    QStringList apis() const override
    {
        return {kFamily};
    }

    QString plan(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &out) const override
    {
        const std::shared_ptr<const rules::SoulbondSpec> soulbondSpec = rules::SoulbondSpec::cached(link);
        const rules::SoulbondSpec::Pair mode = soulbondSpec->pair;
        Server_Card *source = ctx.sourcePermanent;
        const auto refuse = [&](const QString &reason) {
            gaplog::noteResolveGap(ctx.game, QStringLiteral("refused:resolve"), nameOf(ctx.spell), {}, link.api, reason,
                                   QStringLiteral("resolve"));
            return reason;
        };
        if (!ctx.game || !ctx.library || !ctx.caster || !soulbondSpec->isValidPair()) {
            return refuse(QStringLiteral("this Soulbond can't be done by the server; pair by hand"));
        }
        if (!serverrules::onBattlefield(source)) {
            return {}; // the soulbond creature left: nothing to pair
        }
        auto *sourceHolder = qobject_cast<Server_Player *>(source->getZone()->getPlayer());
        if (sourceHolder != ctx.caster) {
            return {}; // changed controller since the trigger went off: the pair is not the caster's to make
        }
        const int sourceState = pairable(*ctx.library, source);
        if (sourceState < 0) {
            return refuse(QStringLiteral("can't tell whether %1 is a creature; pair by hand").arg(nameOf(source)));
        }
        if (sourceState > 0) {
            return {}; // already paired, or no longer a creature
        }
        Server_Card *partner = nullptr;
        if (mode == rules::SoulbondSpec::Pair::Entering) {
            partner = ctx.triggeredCard;
            if (!partner) {
                return refuse(QStringLiteral("the creature that entered is unknown; pair by hand"));
            }
        } else {
            QList<Server_Card *> candidates;
            for (Server_Card *card : effectsupport::livePermanentsOf(ctx, ctx.caster)) {
                if (card == source) {
                    continue;
                }
                const int state = pairable(*ctx.library, card);
                if (state < 0) {
                    return refuse(
                        QStringLiteral("can't tell whether %1 is a creature; pair by hand").arg(nameOf(card)));
                }
                if (state == 0) {
                    candidates.append(card);
                }
            }
            if (candidates.isEmpty()) {
                return {}; // nothing to pair with
            }
            PromptSpec prompt;
            prompt.kind = PromptSpec::PickCards;
            prompt.min = 0; // CR 702.95a: "you may pair", so declining is an answer
            prompt.max = 1;
            prompt.text = QStringLiteral("Pair %1 with an unpaired creature you control.").arg(nameOf(source));
            for (const Server_Card *card : candidates) {
                PromptOption o;
                o.key = QString::number(card->getId());
                o.label = card->getName();
                o.playerId = ctx.caster->getPlayerId();
                o.zoneName = card->getZone()->getName();
                o.cardId = card->getId();
                prompt.options.append(o);
            }
            QStringList keys;
            if (!ctx.ask(prompt, keys)) {
                return {}; // the question is out; the resolver re-plans with the answer
            }
            if (keys.isEmpty()) {
                return {}; // declined: the creature stays unpaired
            }
            for (Server_Card *card : candidates) {
                if (keys.value(0) == QString::number(card->getId())) {
                    partner = card;
                }
            }
            if (!partner) {
                return refuse(QStringLiteral("the chosen creature is no longer there; pair by hand"));
            }
        }
        if (partner == source || !serverrules::onBattlefield(partner) || partner->getZone() != source->getZone() ||
            (ctx.leaving(partner))) {
            return {}; // the partner left or changed controller
        }
        const int partnerState = pairable(*ctx.library, partner);
        if (partnerState < 0) {
            return refuse(QStringLiteral("can't tell whether %1 is a creature; pair by hand").arg(nameOf(partner)));
        }
        if (partnerState > 0) {
            return {}; // already paired, or not a creature
        }
        out.effects.append(std::make_shared<PairEffect>(ctx.game, source, partner));
        return {};
    }

    QString checkUndo(Server_Game *game, const ResolveUndoStep &step) const override
    {
        Server_Card *a = physicalTableCard(game, step.playerId, step.cardId);
        Server_Card *b = physicalTableCard(game, step.drawnCardIds.value(0, -1), step.drawnCardIds.value(1, -1));
        if (a && b && (a->getPairedWith() != b || b->getPairedWith() != a)) {
            return QStringLiteral("the pair has changed since");
        }
        return {}; // a creature that left took its pair with it
    }

    void undo(Server_Game *game, const ResolveUndoStep &step, GameEventStorage &) const override
    {
        Server_Card *a = physicalTableCard(game, step.playerId, step.cardId);
        Server_Card *b = physicalTableCard(game, step.drawnCardIds.value(0, -1), step.drawnCardIds.value(1, -1));
        if (a && a->getPairedWith() == b) {
            a->setPairedWith(nullptr);
        }
        if (b && b->getPairedWith() == a) {
            b->setPairedWith(nullptr);
        }
        serverrules::invalidateActiveEvalCache(game);
    }
};

} // namespace

std::shared_ptr<const EffectHandler> effecthandlers::makeSoulbondHandler()
{
    return std::make_shared<Handler>();
}
