// TargetOnly: the resolve side. The support side is libcockatrice/rules/effects/target_only.cpp.
//
// The link changes nothing. Its targets are read, and rechecked for legality, by the resolver like any targeted link's
// (TGT-LINKS), and stay in the plan context for the links after it (`Defined$ Targeted` / `ParentTarget`), so the
// whole chain is one resolve and one undo.

#include "../defined_resolver.h"
#include "../effect_handler.h"
#include "../effect_support.h"
#include "../server_card.h"
#include "../server_card_effects.h"
#include "../server_cardzone.h"
#include "../server_game.h"
#include "../server_gap_recorder.h"
#include "../server_player.h"

#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/defined_spec.h>
#include <libcockatrice/rules/player_spec.h>
#include <libcockatrice/utility/zone_names.h>

namespace effecthandlers
{
QStringList counterTargetZones(const rules::ScriptAbility &link,
                               const QStringList &fallback); // counter_defined_handler.cpp
} // namespace effecthandlers

namespace
{

const QString kFamily = QStringLiteral("TargetOnly");

/// GRANT-TARGETONLY: the combat statics a `staticAbilities$` names, held by the targets until end of turn (the buff is
/// the grant: StaticGrants::of reads it, and undoing the resolve removes it).
class GrantStaticsEffect : public PlannedEffect
{
public:
    GrantStaticsEffect(Server_Game *_game, QList<EndOfTurnBuff> _buffs) : game(_game), buffs(std::move(_buffs))
    {
    }

    void execute(GameEventStorage &, QList<ResolveUndoStep> &undoSteps) override
    {
        if (buffs.isEmpty()) {
            return;
        }
        game->addEotBuffs(buffs);
        ResolveUndoStep step;
        step.kind = ResolveUndoStep::Handler;
        step.handler = kFamily;
        step.playerId = buffs.first().targetPlayerId;
        step.cardId = buffs.first().targetCardId;
        step.addedBuffs = buffs;
        undoSteps.append(step);
    }

private:
    Server_Game *game;
    QList<EndOfTurnBuff> buffs;
};

class TargetOnlyHandler : public EffectHandler
{
public:
    QString family() const override
    {
        return kFamily;
    }

    QStringList apis() const override
    {
        return {QStringLiteral("TargetOnly")};
    }

    /// TGTZONE / S1a1: `TgtZone$` (Battlefield, Graveyard, Exile, Stack, comma separated) picks the target in those
    /// zones instead of only on a battlefield.
    QStringList targetZonesFor(const rules::ScriptAbility &link) const override
    {
        return effecthandlers::counterTargetZones(link, targetZones());
    }

    bool multipleTargets() const override
    {
        return true;
    }

    QString plan(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &out) const override
    {
        QList<EffectTarget> named = ctx.targets;
        if (!ctx.targeted) {
            // A1: no ValidTgts$: `Defined$` Self / Targeted / Remembered / TriggeredCard (the forms the parser accepts)
            // name the cards; a bare `You` names a player and has nothing to remember.
            const QString text = link.param(QStringLiteral("Defined")).trimmed();
            const rules::DefinedSpec defined = rules::DefinedSpec::parse(text);
            using Kind = rules::DefinedSpec::Kind;
            QString reason;
            if (link.has(QStringLiteral("ValidTgts")) || !link.has(QStringLiteral("Defined"))) {
                reason = QStringLiteral("TargetOnly needs targets; resolve it by hand");
            } else if (rules::PlayerSpec::parse(text).kind == rules::PlayerSpec::Kind::You) {
                named.clear();
            } else if (defined.kind != Kind::Self && defined.kind != Kind::Targeted &&
                       defined.kind != Kind::Remembered && defined.kind != Kind::Triggered) {
                reason = QStringLiteral("this effect names a card the server can't find; apply it by hand");
            } else {
                reason = definedresolver::resolveCards(defined, ctx, ZoneNames::TABLE, named);
            }
            if (!reason.isEmpty()) {
                gaplog::noteResolveGap(ctx.game, QStringLiteral("refused:resolve"), effecthandlers::nameOf(ctx.spell),
                                       {}, link.api, reason, QStringLiteral("resolve"));
                return reason;
            }
        }
        // It only chooses: a chain made only of TargetOnly links counts as resolved in the resolver's plan; when a
        // later unsupported link needs the choice the resolver keeps the refusal naming that link.
        out.counts = false;
        // `RememberObjects$` remembers this link's own targets: `Targeted` / `ThisTargetedCard` (cards, and the
        // players a player target made) and `TargetedController` (the player whose zone the target is in).
        // `RememberTargets$ True` keeps the card targets, as it always did.
        const QString objects = link.param(QStringLiteral("RememberObjects")).trimmed();
        const bool rememberTargets = link.param(QStringLiteral("RememberTargets")).trimmed() == QLatin1String("True");
        const bool rememberCards = objects == QLatin1String("Targeted") || objects == QLatin1String("ThisTargetedCard");
        const bool rememberController = objects == QLatin1String("TargetedController");
        const bool remember = rememberTargets || rememberCards || rememberController;
        if (remember && ctx.remembered) {
            for (const EffectTarget &each : named) {
                if ((rememberTargets || rememberCards) && each.card && !ctx.remembered->cards.contains(each.card)) {
                    ctx.remembered->cards.append(each.card);
                }
                Server_Player *who = nullptr;
                if (rememberController) {
                    who = each.player;
                    if (!who && each.card && each.card->getZone()) {
                        who = qobject_cast<Server_Player *>(each.card->getZone()->getPlayer());
                    }
                } else if (rememberCards && each.player && !each.card) {
                    who = each.player;
                }
                if (who && !ctx.remembered->players.contains(who)) {
                    ctx.remembered->players.append(who);
                    ctx.remembered->playersProduced = true;
                }
            }
            ctx.remembered->produced = true;
        }
        // `ImprintCards$ Targeted` / `ThisTargetedCard`: the same own card targets go into the imprinted set, which a
        // later link reads as `Defined$ Imprinted` (and a static as `Card.IsImprinted`).
        const QString imprint = link.param(QStringLiteral("ImprintCards")).trimmed();
        if ((imprint == QLatin1String("Targeted") || imprint == QLatin1String("ThisTargetedCard") ||
             imprint == QLatin1String("TargetedSource")) &&
            ctx.remembered) {
            for (const EffectTarget &each : named) {
                if (each.card && !ctx.remembered->imprinted.contains(each.card)) {
                    ctx.remembered->imprinted.append(each.card);
                }
            }
        }
        const QString grants = link.param(QStringLiteral("staticAbilities")).trimmed();
        if (!grants.isEmpty()) {
            // The SVars are the granting card's: the offer is a token of that card, as for an Animate.
            if (!ctx.spell || ctx.spell->getFaceDown() || !ctx.spell->getActiveFace().isEmpty()) {
                const QString reason =
                    QStringLiteral("this grants statics from a card the server can't name; apply it by hand");
                gaplog::noteResolveGap(ctx.game, QStringLiteral("refused:resolve"), effecthandlers::nameOf(ctx.spell),
                                       {}, link.api, reason, QStringLiteral("resolve"));
                return reason;
            }
            QStringList names;
            for (const QString &name : grants.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
                names.append(name.trimmed());
            }
            QList<EndOfTurnBuff> buffs;
            for (const EffectTarget &each : named) {
                const Server_CardZone *zone = each.card ? each.card->getZone() : nullptr;
                auto *holder = zone ? qobject_cast<Server_Player *>(zone->getPlayer()) : nullptr;
                if (!holder || zone->getName() != QLatin1String(ZoneNames::TABLE)) {
                    continue;
                }
                EndOfTurnBuff buff;
                buff.sourceName = ctx.sourceLabel();
                buff.targetPlayerId = holder->getPlayerId();
                buff.targetCardId = each.card->getId();
                buff.addStatics = names;
                buff.grantProviderId = ctx.spell->getProviderId();
                buffs.append(buff);
            }
            out.counts = true;
            out.effects.append(std::make_shared<GrantStaticsEffect>(ctx.game, buffs));
        }
        return {};
    }

    QString checkUndo(Server_Game *, const ResolveUndoStep &) const override
    {
        return {}; // an Animate-style grant that already ended with the turn leaves nothing to take back
    }

    void undo(Server_Game *game, const ResolveUndoStep &step, GameEventStorage &) const override
    {
        game->removeEotBuffs(step.addedBuffs);
    }
};

} // namespace

std::shared_ptr<const EffectHandler> effecthandlers::makeTargetOnlyHandler()
{
    return std::make_shared<TargetOnlyHandler>();
}
