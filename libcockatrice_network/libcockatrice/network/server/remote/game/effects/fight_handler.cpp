// Fight: the resolve side. The support side is libcockatrice/rules/effects/fight.cpp.

#include "../defined_resolver.h"
#include "../effect_handler.h"
#include "../effect_support.h"
#include "../server_card.h"
#include "../server_cardzone.h"
#include "../server_game.h"
#include "../server_mutators.h"
#include "../server_player.h"
#include "../server_rules_support.h"
#include "damage_counter_removal.h"

#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/defined_spec.h>
#include <libcockatrice/rules/replacement_spec.h>
#include <libcockatrice/utility/zone_names.h>

using effecthandlers::nameOf;

namespace
{

const QString kFamily = QStringLiteral("Fight");

/// Marks each fighter's damage at once. The lethal pass runs after every link (the damage is planned through
/// EffectPlanContext::markDamaged), and undo takes the damage back through the ordinary Damage step.
class FightEffect : public PlannedEffect
{
public:
    struct Fighter
    {
        Server_Card *card = nullptr;
        Server_Player *controller = nullptr;
        int damage = 0; ///< what the other fighter deals to it
    };

    FightEffect(const Fighter &_first, const Fighter &_second) : first(_first), second(_second)
    {
    }

    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &undoSteps) override
    {
        for (const Fighter *fighter : {&first, &second}) {
            if (fighter->damage <= 0) {
                continue;
            }
            const int before = fighter->card->getDamage();
            mutators::setCardDamage(fighter->controller, ges, fighter->card->getId(), before + fighter->damage);
            const int delta = fighter->card->getDamage() - before;
            if (delta > 0) {
                ResolveUndoStep undoStep;
                undoStep.kind = ResolveUndoStep::Damage;
                undoStep.playerId = fighter->controller->getPlayerId();
                undoStep.cardId = fighter->card->getId();
                undoStep.delta = delta;
                undoSteps.append(undoStep);
            }
        }
    }

private:
    Fighter first;
    Fighter second;
};

class FightHandler : public EffectHandler
{
public:
    QString family() const override
    {
        return kFamily;
    }

    QStringList apis() const override
    {
        return {QStringLiteral("Fight")};
    }

    bool multipleTargets() const override
    {
        return true;
    }

    QString plan(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &out) const override
    {
        // The fighters: the Defined$ cards (TARGETS-NONE-2), then the link's own targets.
        QList<EffectTarget> fighterTargets;
        // FIGHT-DIVIDED: Defined$ ParentTarget plus this link's own target: the earlier link's card fights it. With
        // TargetMin$ 0 ("up to one") and nothing chosen there is no fight.
        const bool parentFights =
            ctx.targeted && link.param(QStringLiteral("Defined")).trimmed() == QLatin1String("ParentTarget");
        if (parentFights) {
            if (ctx.targets.isEmpty()) {
                return {};
            }
            if (!ctx.parentTargetCard || !ctx.parentTargetController) {
                return QStringLiteral(
                    "the earlier target is not one creature on the battlefield; resolve the fight by hand");
            }
            fighterTargets.append({nullptr, ctx.parentTargetCard, ctx.parentTargetController});
        } else if (link.has(QStringLiteral("Defined"))) {
            if (ctx.targeted && rules::DefinedSpec::parse(link.param(QStringLiteral("Defined"))).needsTarget()) {
                return QStringLiteral("a fight can't name its own targets twice; resolve it by hand");
            }
            if (const QString reason = definedresolver::resolveCards(
                    rules::DefinedSpec::parse(link.param(QStringLiteral("Defined"))), ctx, ZoneNames::TABLE,
                    fighterTargets);
                !reason.isEmpty()) {
                return reason;
            }
        }
        if (ctx.targeted) {
            fighterTargets.append(ctx.targets);
        }
        if (fighterTargets.size() != 2 || !fighterTargets[0].card || !fighterTargets[1].card) {
            return QStringLiteral("a fight needs exactly two creatures; resolve it by hand");
        }
        FightEffect::Fighter fighters[2];
        int powers[2] = {0, 0};
        for (int i = 0; i < 2; ++i) {
            const EffectTarget &target = fighterTargets[i];
            if (!target.controller || ctx.isLeaving(target.card)) {
                return QStringLiteral("%1 would fight after leaving the battlefield; resolve it by hand")
                    .arg(nameOf(target.card));
            }
            // Power at resolve time, from the same P/T the board shows (statics included).
            rules::CardFacts facts = serverrules::factsOf(*ctx.library, target.card, target.controller == ctx.caster);
            int basePower = 0;
            int baseToughness = 0;
            if (!facts.powerKnown && target.card->getPT().isEmpty() &&
                serverrules::basePtOf(*ctx.library, target.card, basePower, baseToughness)) {
                facts.powerKnown = true; // no displayed P/T yet: the script's, as the lethal pass does for toughness
                facts.power = basePower;
            }
            if (!facts.powerKnown) {
                return QStringLiteral("the power of %1 is not known; resolve it by hand").arg(nameOf(target.card));
            }
            if (!facts.keywordsKnown && !target.card->getFaceDown()) {
                return QStringLiteral("the keywords of %1 are not known; resolve it by hand").arg(nameOf(target.card));
            }
            for (const QString &keyword : facts.keywords) {
                const QString name = keyword.section(QLatin1Char(':'), 0, 0).trimmed();
                for (const char *banned : {"Lifelink", "Infect", "Wither", "Deathtouch"}) {
                    if (name == QLatin1String(banned)) {
                        return QStringLiteral("%1 has %2; resolve it by hand").arg(nameOf(target.card), name);
                    }
                }
            }
            powers[i] = qMax(0, facts.power);
            fighters[i].card = target.card;
            fighters[i].controller = target.controller;
        }
        if (fighters[0].card == fighters[1].card) {
            return QStringLiteral("a creature can't fight itself; resolve it by hand");
        }
        if (const Server_Card *replacer = effectsupport::blockingReplacer(
                *ctx.library, ctx.players, rules::ReplacementSpec::DamageEvent, nullptr, {}, {}, true)) {
            return QStringLiteral("%1 changes how damage is dealt; resolve it by hand").arg(nameOf(replacer));
        }
        for (const FightEffect::Fighter &fighter : fighters) {
            if (ctx.game->preventShieldOf(fighter.controller->getPlayerId(), fighter.card->getId()) > 0) {
                return QStringLiteral("%1 has a damage prevention shield; resolve the fight by hand").arg(nameOf(fighter.card));
            }
            if (damagecounters::lineActive(*ctx.library, fighter.card)) {
                return QStringLiteral("%1 loses counters instead of taking damage; resolve the fight by hand")
                    .arg(nameOf(fighter.card));
            }
        }
        for (int i = 0; i < 2; ++i) {
            const FightEffect::Fighter &attacker = fighters[1 - i];
            const FightEffect::Fighter &victim = fighters[i];
            QString byEffect;
            if (powers[1 - i] > 0 &&
                effectsupport::effectPreventsDamage(ctx.game, *ctx.library, attacker.card,
                                                    attacker.controller->getPlayerId(), victim.controller, victim.card,
                                                    powers[1 - i], false, &byEffect)) {
                return QStringLiteral("%1 changes how damage is dealt; resolve it by hand").arg(byEffect);
            }
        }
        fighters[0].damage = powers[1];
        fighters[1].damage = powers[0];
        for (const FightEffect::Fighter &fighter : fighters) {
            if (fighter.damage > 0) {
                ctx.markDamaged(fighter.card, fighter.damage);
            }
        }
        out.effects.append(std::make_shared<FightEffect>(fighters[0], fighters[1]));
        return {};
    }

    QString checkUndo(Server_Game *, const ResolveUndoStep &) const override
    {
        return {}; // the fight records ordinary Damage steps; this handler never records a Handler step
    }

    void undo(Server_Game *, const ResolveUndoStep &, GameEventStorage &) const override
    {
    }
};

} // namespace

std::shared_ptr<const EffectHandler> effecthandlers::makeFightHandler()
{
    return std::make_shared<FightHandler>();
}
