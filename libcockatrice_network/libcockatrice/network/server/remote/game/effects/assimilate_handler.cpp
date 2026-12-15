// Assimilate: the resolve side. The support side is libcockatrice/rules/effects/assimilate.cpp.
//
// "Assimilate target creature card from a graveyard": the card goes onto the battlefield under the caster's control
// with a +1/+1 counter, as a Borg artifact creature that lost its other creature types. The link is rewritten to the
// graveyard-to-battlefield ChangeZone it stands for (rules::assimilateAsChangeZone) and planned by the ChangeZone
// handler, whose steps (and undo) it records, so the move, the control change, the counter and the type change are
// one undoable unit. Only the targeted graveyard form is supported; the support check refuses the others.

#include "../effect_handler.h"

#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/utility/zone_names.h>

namespace
{

class AssimilateHandler : public EffectHandler
{
public:
    AssimilateHandler() : zone(effecthandlers::makeZoneHandler())
    {
    }

    QString family() const override
    {
        return QStringLiteral("Assimilate");
    }

    QStringList apis() const override
    {
        return {QStringLiteral("Assimilate")};
    }

    QStringList targetZones() const override
    {
        return {ZoneNames::GRAVE};
    }

    QStringList targetZonesFor(const rules::ScriptAbility &link) const override
    {
        return zone->targetZonesFor(rules::assimilateAsChangeZone(link));
    }

    bool multipleTargets() const override
    {
        return zone->multipleTargets();
    }

    bool legalTargets(const rules::ScriptAbility &link,
                      const EffectPlanContext &ctx,
                      const Server_Card *spell,
                      Response_ValidTargets &out) const override
    {
        return zone->legalTargets(rules::assimilateAsChangeZone(link), ctx, spell, out);
    }

    QString plan(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &out) const override
    {
        // The rewritten link's StaticEffect$ names an SVar the card does not have; the planning context gets it added.
        const QMap<QString, QString> extended = rules::assimilateSvars(ctx.svars);
        EffectPlanContext inner = ctx;
        inner.svars = &extended;
        return zone->plan(rules::assimilateAsChangeZone(link), inner, out);
    }

    // The steps are the ChangeZone handler's (it recorded them), so its undo reverses them; these are not reached.
    QString checkUndo(Server_Game *game, const ResolveUndoStep &step) const override
    {
        return zone->checkUndo(game, step);
    }

    void undo(Server_Game *game, const ResolveUndoStep &step, GameEventStorage &ges) const override
    {
        zone->undo(game, step, ges);
    }

private:
    std::shared_ptr<const EffectHandler> zone;
};

} // namespace

std::shared_ptr<const EffectHandler> effecthandlers::makeAssimilateHandler()
{
    return std::make_shared<AssimilateHandler>();
}
