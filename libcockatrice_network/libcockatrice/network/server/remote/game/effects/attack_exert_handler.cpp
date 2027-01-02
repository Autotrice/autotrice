// AttackExert: the resolve side. The support side is libcockatrice/rules/effects/attack_exert.cpp. The link is the one
// an OptionalAttackCost offer resolves (rules::OptionalAttackCost::resolveLink): pay the exert cost by marking the
// attacker exerted, so it skips its controller's next untap step (Server_Game::holdUntapRestricted reads the mark).

#include "../defined_resolver.h"
#include "../effect_handler.h"
#include "../server_card.h"
#include "../server_cardzone.h"
#include "../server_game.h"
#include "../server_player.h"
#include "../server_rules_support.h"

#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/defined_spec.h>
#include <libcockatrice/utility/zone_names.h>

using effecthandlers::findLivePlayer;
using effecthandlers::nameOf;

namespace
{

const QString kFamily = QStringLiteral("AttackExert");

class ExertEffect : public PlannedEffect
{
public:
    ExertEffect(Server_Card *_card, Server_Player *_controller) : card(_card), controller(_controller)
    {
    }

    void execute(GameEventStorage &, QList<ResolveUndoStep> &undoSteps) override
    {
        if (card->getExerted()) {
            return; // already exerted: nothing to change or undo
        }
        card->setExerted(true);
        // P5d: Mode$ Exerted triggers see the exerted permanent.
        controller->getGame()->noteCardEvent(rules::TriggerSpec::Event::Exerted, card);
        ResolveUndoStep undoStep = effecthandlers::handlerStep(kFamily, controller->getPlayerId(), card->getId());
        undoSteps.append(undoStep);
    }

private:
    Server_Card *card;
    Server_Player *controller;
};

class AttackExertHandler : public EffectHandler
{
public:
    QString family() const override
    {
        return kFamily;
    }

    QStringList apis() const override
    {
        return {QStringLiteral("AttackExert")};
    }

    QString plan(const rules::ScriptAbility &, const EffectPlanContext &ctx, EffectPlan &out) const override
    {
        QList<EffectTarget> subjects;
        if (const QString reason = definedresolver::resolveCards(rules::DefinedSpec::parse(QStringLiteral("Self")), ctx,
                                                                 ZoneNames::TABLE, subjects);
            !reason.isEmpty()) {
            return reason;
        }
        if (subjects.isEmpty()) {
            return QStringLiteral("the creature is no longer on the battlefield, so it can't be exerted");
        }
        for (const EffectTarget &each : subjects) {
            out.effects.append(std::make_shared<ExertEffect>(each.card, each.controller));
        }
        return {};
    }

    static Server_Card *findPhysicalCard(Server_Game *game, int playerId, int cardId)
    {
        // Undo restores the physical card even if it phased out.
        for (Server_Card *card : serverrules::tableCardsOf(findLivePlayer(game, playerId))) {
            if (card->getId() == cardId) {
                return card;
            }
        }
        return nullptr;
    }

    QString checkUndo(Server_Game *game, const ResolveUndoStep &step) const override
    {
        const Server_Card *permanent = findPhysicalCard(game, step.playerId, step.cardId);
        if (!permanent) {
            return QStringLiteral("an exerted permanent is no longer on the battlefield");
        }
        if (!permanent->getExerted()) {
            return QStringLiteral("%1 is no longer exerted").arg(nameOf(permanent));
        }
        return {};
    }

    void undo(Server_Game *game, const ResolveUndoStep &step, GameEventStorage &) const override
    {
        if (Server_Card *permanent = findPhysicalCard(game, step.playerId, step.cardId)) {
            permanent->setExerted(false);
        }
    }
};

} // namespace

std::shared_ptr<const EffectHandler> effecthandlers::makeAttackExertHandler()
{
    return std::make_shared<AttackExertHandler>();
}
