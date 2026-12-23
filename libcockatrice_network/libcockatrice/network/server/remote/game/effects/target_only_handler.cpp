// TargetOnly: the resolve side. The support side is libcockatrice/rules/effects/target_only.cpp.
//
// The link changes nothing. Its targets are read, and rechecked for legality, by the resolver like any targeted link's
// (TGT-LINKS), and stay in the plan context for the links after it (`Defined$ Targeted` / `ParentTarget`), so the
// whole chain is one resolve and one undo.

#include "../defined_resolver.h"
#include "../effect_handler.h"
#include "../effect_support.h"
#include "../server_card.h"
#include "../server_cardzone.h"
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
                gaplog::recordGap(ctx.game, QStringLiteral("refused:resolve"), effecthandlers::nameOf(ctx.spell), {},
                                  link.api, reason, QStringLiteral("resolve"));
                return reason;
            }
        }
        out.counts = false; // it only chooses: a resolve with nothing else supported is still "not automated"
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
        if ((imprint == QLatin1String("Targeted") || imprint == QLatin1String("ThisTargetedCard")) && ctx.remembered) {
            for (const EffectTarget &each : named) {
                if (each.card && !ctx.remembered->imprinted.contains(each.card)) {
                    ctx.remembered->imprinted.append(each.card);
                }
            }
        }
        return {};
    }

    QString checkUndo(Server_Game *, const ResolveUndoStep &) const override
    {
        return {}; // never records a step
    }

    void undo(Server_Game *, const ResolveUndoStep &, GameEventStorage &) const override
    {
    }
};

} // namespace

std::shared_ptr<const EffectHandler> effecthandlers::makeTargetOnlyHandler()
{
    return std::make_shared<TargetOnlyHandler>();
}
