// PreventDamage: the resolve side. The support side is libcockatrice/rules/effects/prevent_damage.cpp.
//
// A prevention shield is an until-end-of-turn buff (EndOfTurnBuff::preventAmount) on one permanent, cleared by the
// turn-ended hook with the other buffs. The resolver's damage steps and the combat damage deal use it up
// (effectsupport::usePreventShields): the next that much damage dealt to the permanent is not dealt. This handler
// grants the shield and undoes both that grant and a use. A shield on a player is keyed with card id -1 (the resolver's
// player damage steps and combat damage to a player use it too); manual damage never passes through a shield.

#include "../effect_handler.h"
#include "../effect_support.h"
#include "../server_card.h"
#include "../server_cardzone.h"
#include "../server_game.h"
#include "../server_gap_recorder.h"
#include "../server_player.h"

#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/replacement_spec.h>
#include <libcockatrice/utility/zone_names.h>

using effecthandlers::findLivePlayer;
using effecthandlers::nameOf;

namespace
{

const QString kFamily = QStringLiteral("PreventDamage");
const QString kMode = QStringLiteral("mode");
const QString kGrant = QStringLiteral("grant");

/// Puts a prevention shield on one permanent until end of turn.
class GrantPreventionEffect : public PlannedEffect
{
public:
    GrantPreventionEffect(Server_Game *_game,
                          Server_Card *_card,
                          Server_AbstractPlayer *_controller,
                          int _amount,
                          const QString &_sourceName,
                          const rules::ReplacementSpec::ShieldFollowUp &_followUp,
                          int _followUpPlayerId)
        : game(_game), card(_card), controller(_controller), amount(_amount), sourceName(_sourceName),
          followUp(_followUp), followUpPlayerId(_followUpPlayerId)
    {
    }

    void execute(GameEventStorage &, QList<ResolveUndoStep> &undoSteps) override
    {
        EndOfTurnBuff shield;
        shield.targetPlayerId = controller->getPlayerId();
        shield.targetCardId = card ? card->getId() : -1;
        shield.sourceName = sourceName;
        shield.preventAmount = amount;
        // S5a: the shield's follow-up, run when it actually prevents damage (the amount is known then).
        if (followUp.present) {
            shield.preventFollowUpPlayerId = followUpPlayerId;
            if (followUp.api == rules::ReplacementSpec::ShieldFollowUp::Api::GainLife) {
                shield.preventFollowUpGainLife = true;
            } else {
                shield.preventFollowUpCounterType = followUp.counterType;
            }
        }
        game->addEotBuffs({shield});
        ResolveUndoStep undoStep;
        undoStep.kind = ResolveUndoStep::Handler;
        undoStep.handler = kFamily;
        undoStep.playerId = shield.targetPlayerId;
        undoStep.cardId = shield.targetCardId;
        undoStep.addedBuffs = {shield};
        undoStep.data.insert(kMode, kGrant);
        undoSteps.append(undoStep);
    }

private:
    Server_Game *game;
    Server_Card *card;
    Server_AbstractPlayer *controller;
    int amount;
    QString sourceName;
    rules::ReplacementSpec::ShieldFollowUp followUp;
    int followUpPlayerId = -1;
};

class PreventDamageHandler : public EffectHandler
{
public:
    QString family() const override
    {
        return kFamily;
    }

    QStringList apis() const override
    {
        return {QStringLiteral("PreventDamage")};
    }

    /// A divided shield (DividedAsYouChoose$) puts one shield on each of several targets.
    bool multipleTargets() const override
    {
        return true;
    }

    /// DividedAsYouChoose$ N: the caster splits N among the targets (at least 1 each) through a DIVIDE prompt; one
    /// target takes it all without asking. Each target gets its own shield of its share.
    static QString planDivided(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &out)
    {
        const auto refuse = [&](const QString &reason) {
            gaplog::recordGap(ctx.game, QStringLiteral("refused:resolve"), nameOf(ctx.spell), {}, link.api, reason,
                              QStringLiteral("resolve"));
            return reason;
        };
        if (link.has(QStringLiteral("PreventionSubAbility")) || link.has(QStringLiteral("ShieldEffectTarget"))) {
            return refuse(QStringLiteral("a divided shield can't run a follow-up; prevent the damage by hand"));
        }
        if (!link.has(QStringLiteral("ValidTgts")) || !ctx.targeted ||
            (ctx.targetCard && ctx.targetZone != ZoneNames::TABLE)) {
            return refuse(QStringLiteral("a divided shield needs its targets; prevent the damage by hand"));
        }
        QList<EffectTarget> hit = ctx.targets;
        if (hit.isEmpty() && (ctx.targetCard || ctx.targetPlayer)) {
            hit.append({ctx.targetPlayer, ctx.targetCard, ctx.targetController});
        }
        for (EffectTarget &each : hit) {
            if (each.card) {
                if (!each.controller || (ctx.isLeaving && ctx.isLeaving(each.card))) {
                    return refuse(QStringLiteral("%1 is leaving the battlefield; prevent the damage by hand")
                                      .arg(nameOf(each.card)));
                }
            } else if (each.player) {
                each.controller = each.player; // a shield on a player is keyed to the player with card id -1
            } else {
                return refuse(QStringLiteral("a target of this effect is gone; prevent the damage by hand"));
            }
        }
        int total = 0;
        if (hit.isEmpty() || !effectsupport::amountOf(link, QStringLiteral("DividedAsYouChoose"), ctx, &total) ||
            total < 1) {
            return refuse(
                QStringLiteral("the divided amount to prevent can't be worked out; prevent the damage by hand"));
        }
        if (hit.size() > total) {
            return refuse(QStringLiteral("%1 targets share only %2 damage to prevent, but each needs at least 1; "
                                         "prevent the damage by hand")
                              .arg(hit.size())
                              .arg(total));
        }
        QList<int> split;
        if (hit.size() == 1) {
            split.append(total);
        } else {
            PromptSpec spec;
            spec.kind = PromptSpec::Divide;
            spec.min = 1; // the least any one target may get
            spec.max = total;
            spec.total = total;
            spec.text = QStringLiteral("Divide %1 damage to prevent among the targets").arg(total);
            for (int i = 0; i < hit.size(); ++i) {
                PromptOption o;
                o.suggested = total / hit.size() + (i < total % hit.size() ? 1 : 0);
                if (hit[i].card) {
                    o.key = QStringLiteral("c%1").arg(hit[i].card->getId());
                    o.label = hit[i].card->getName();
                    o.playerId = hit[i].controller->getPlayerId();
                    o.zoneName = ZoneNames::TABLE;
                    o.cardId = hit[i].card->getId();
                } else {
                    o.key = QStringLiteral("p%1").arg(hit[i].player->getPlayerId());
                    o.label = hit[i].player->getPlayerName();
                    o.playerId = hit[i].player->getPlayerId();
                }
                spec.options.append(o);
            }
            QStringList amounts;
            if (!ctx.ask || !ctx.ask(spec, amounts)) {
                return {}; // the question is pending (or refused by the resolver); nothing is planned
            }
            for (const QString &each : amounts) {
                split.append(each.toInt());
            }
            if (split.size() != hit.size()) {
                return refuse(
                    QStringLiteral("the division of the prevented damage is not readable; prevent it by hand"));
            }
        }
        const QString source = ctx.spell && !ctx.spell->getFaceDown() ? ctx.spell->getName() : QString();
        for (int i = 0; i < hit.size(); ++i) {
            if (split[i] < 1) {
                return refuse(QStringLiteral("each target needs at least 1 damage prevented; prevent it by hand"));
            }
        }
        for (int i = 0; i < hit.size(); ++i) {
            out.effects.append(std::make_shared<GrantPreventionEffect>(ctx.game, hit[i].card, hit[i].controller,
                                                                       split[i], source,
                                                                       rules::ReplacementSpec::ShieldFollowUp(), -1));
        }
        return {};
    }

    QString plan(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &out) const override
    {
        if (link.has(QStringLiteral("DividedAsYouChoose"))) {
            return planDivided(link, ctx, out);
        }
        if (ctx.targets.size() > 1) {
            // Several arrows without a divided total: the shield would land on the first target only.
            const QString reason = QStringLiteral("this effect takes one target; prevent the damage by hand");
            gaplog::recordGap(ctx.game, QStringLiteral("refused:resolve"), nameOf(ctx.spell), {}, link.api, reason,
                              QStringLiteral("resolve"));
            return reason;
        }
        Server_Card *card = nullptr;
        Server_AbstractPlayer *controller = nullptr;
        if (link.has(QStringLiteral("ValidTgts"))) {
            if (ctx.targeted && !ctx.targetCard && ctx.targetPlayer) {
                // A player target: the shield is keyed to the player with card id -1.
                card = nullptr;
                controller = ctx.targetPlayer;
            } else if (!ctx.targeted || !ctx.targetCard || ctx.targetZone != ZoneNames::TABLE) {
                return QStringLiteral("this effect needs a permanent as its target; prevent the damage by hand");
            } else {
                card = ctx.targetCard;
                controller = ctx.targetController;
            }
        } else if (link.param(QStringLiteral("Defined")).trimmed() == QLatin1String("You")) {
            // Defined$ You: a shield on the caster, keyed to the player with card id -1.
            card = nullptr;
            controller = ctx.caster;
        } else {
            const QString defined = link.param(QStringLiteral("Defined")).trimmed();
            card = defined == QLatin1String("Enchanted") || defined == QLatin1String("Equipped")
                       ? (ctx.sourcePermanent ? ctx.sourcePermanent->getParentCard() : nullptr)
                       : ctx.sourcePermanent;
            if (!card || !card->getZone() || card->getZone()->getName() != ZoneNames::TABLE) {
                return QStringLiteral("the permanent to protect is not on the battlefield; prevent the damage by hand");
            }
            controller = card->getZone()->getPlayer();
        }
        if (!controller || (card && ctx.isLeaving && ctx.isLeaving(card))) {
            return QStringLiteral("%1 is leaving the battlefield; prevent the damage by hand")
                .arg(card ? nameOf(card) : QString());
        }
        const QString text = link.param(QStringLiteral("Amount"), QStringLiteral("1")).trimmed();
        int amount = EndOfTurnBuff::kPreventAll;
        if (text != QLatin1String("All")) {
            bool literal = false;
            text.toInt(&literal);
            // The count is worked out here, once; the shield keeps that number. A literal below 1 is refused, a
            // computed 0 (or less) just makes no shield.
            if (!effectsupport::amountOf(link, QStringLiteral("Amount"), ctx, &amount, QStringLiteral("1")) ||
                (literal && amount < 1)) {
                return QStringLiteral("the amount to prevent can't be worked out; prevent the damage by hand");
            }
            if (amount < 1) {
                return {};
            }
        }
        // S5a: the shield's follow-up (`PreventionSubAbility$` with `ShieldEffectTarget$`), run when it prevents
        // damage. Its subject is worked out now: the shield is on one target.
        rules::ReplacementSpec::ShieldFollowUp followUp;
        int followUpPlayerId = -1;
        if (link.has(QStringLiteral("PreventionSubAbility")) || link.has(QStringLiteral("ShieldEffectTarget"))) {
            if (!ctx.svars || !rules::ReplacementSpec::ShieldFollowUp::parse(link, *ctx.svars, followUp)) {
                return QStringLiteral("the shield's follow-up can't be read; prevent the damage by hand");
            }
            if (followUp.target == rules::ReplacementSpec::ShieldFollowUp::Target::You) {
                followUpPlayerId = ctx.caster ? ctx.caster->getPlayerId() : -1;
            } else if (ctx.targetCard) {
                followUpPlayerId = ctx.targetController ? ctx.targetController->getPlayerId() : -1;
            } else if (ctx.targetPlayer) {
                followUpPlayerId = ctx.targetPlayer->getPlayerId();
            }
            if (followUpPlayerId < 0 ||
                (followUp.api == rules::ReplacementSpec::ShieldFollowUp::Api::PutCounter &&
                 (!card || !card->getZone() || card->getZone()->getName() != ZoneNames::TABLE))) {
                return QStringLiteral(
                    "the shield's follow-up has no target the server can find; prevent the damage by hand");
            }
        }
        const QString source = ctx.spell && !ctx.spell->getFaceDown() ? ctx.spell->getName() : QString();
        out.effects.append(std::make_shared<GrantPreventionEffect>(
            ctx.game, card, controller, qMin(amount, EndOfTurnBuff::kPreventAll), source, followUp, followUpPlayerId));
        return {};
    }

    QString checkUndo(Server_Game *game, const ResolveUndoStep &step) const override
    {
        if (step.data.value(kMode).toString() == kGrant) {
            // The shield is gone once it was used up (or the turn ended, or its permanent left).
            for (const EndOfTurnBuff &buff : game->getEotBuffs()) {
                if (buff == step.addedBuffs.value(0)) {
                    return {};
                }
            }
            return QStringLiteral("the damage prevention shield has already been used or has expired");
        }
        return {};
    }

    void undo(Server_Game *game, const ResolveUndoStep &step, GameEventStorage &) const override
    {
        if (step.addedBuffs.isEmpty()) {
            return;
        }
        if (step.data.value(kMode).toString() == kGrant) {
            game->removeEotBuffs(step.addedBuffs);
            return;
        }
        // A use of the shield: what it had left (delta) is replaced by the shield as it was.
        if (step.delta > 0) {
            EndOfTurnBuff rest = step.addedBuffs.first();
            rest.preventAmount = step.delta;
            game->removeEotBuffs({rest});
        }
        game->addEotBuffs(step.addedBuffs);
    }
};

} // namespace

std::shared_ptr<const EffectHandler> effecthandlers::makePreventDamageHandler()
{
    return std::make_shared<PreventDamageHandler>();
}
