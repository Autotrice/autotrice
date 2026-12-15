// CHARM-CHOICE-TAIL: Charm's `ChoiceRestriction$` ("choose one that hasn't been chosen [this turn]"). `YourLastCombat`
// is not supported: the server keeps no per-player combat history, so it can't tell which combat was the caster's
// last. The source permanent remembers the modes each of its restricted Charm abilities chose (CardRulesState::
// charmPicks, cleared when it changes zone: a new object remembers nothing). The Charm prompt drops the modes the
// restriction bars (charmModeBarred), and once the answer is in the resolver splices a CharmMemory link ahead of the
// chosen modes; its effect records the picks and undo takes them back out again. The memory is server-only.
#include "../effect_handler.h"
#include "../server_card.h"
#include "../server_cardzone.h"
#include "../server_game.h"
#include "../server_player.h"

#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/utility/zone_names.h>

namespace
{

const QString kFamily = QStringLiteral("CharmMemory");
const QString kThisGame = QStringLiteral("ThisGame");
const QString kThisTurn = QStringLiteral("ThisTurn");

bool knownRestriction(const QString &restriction)
{
    return restriction == kThisGame || restriction == kThisTurn;
}

/// The permanent that remembers (the source, while it is on a battlefield), or nullptr.
const Server_Card *rememberer(const Server_Card *source)
{
    return source && source->getZone() && source->getZone()->getName() == ZoneNames::TABLE ? source : nullptr;
}

class RememberEffect : public PlannedEffect
{
public:
    RememberEffect(Server_Game *_game, Server_Card *_source, const CardRulesState::CharmPick &_pick)
        : game(_game), source(_source), pick(_pick)
    {
    }

    void execute(GameEventStorage &, QList<ResolveUndoStep> &undoSteps) override
    {
        source->charmPicks().append(pick);
        ResolveUndoStep undoStep;
        undoStep.kind = ResolveUndoStep::Handler;
        undoStep.handler = kFamily;
        undoStep.playerId = source->getZone()->getPlayer()->getPlayerId();
        undoStep.cardId = source->getId();
        undoStep.counterType = pick.ability;
        undoStep.delta = pick.epoch;
        undoStep.drawnCardIds = {pick.playerId};
        undoStep.data.insert(QStringLiteral("modes"), pick.modes);
        undoSteps.append(undoStep);
    }

private:
    Server_Game *game;
    Server_Card *source;
    CardRulesState::CharmPick pick;
};

const QString kModeFamily = QStringLiteral("ChosenModeRecord");

/// E3: sets the source's chosen mode; undo puts the old one back.
class ChosenModeEffect : public PlannedEffect
{
public:
    ChosenModeEffect(Server_Card *_source, const QString &_mode) : source(_source), mode(_mode)
    {
    }

    void execute(GameEventStorage &, QList<ResolveUndoStep> &undoSteps) override
    {
        ResolveUndoStep undoStep;
        undoStep.kind = ResolveUndoStep::Handler;
        undoStep.handler = kFamily;
        undoStep.playerId = source->getZone()->getPlayer()->getPlayerId();
        undoStep.cardId = source->getId();
        undoStep.counterType = kModeFamily;
        undoStep.data.insert(QStringLiteral("old"), source->getChosenMode());
        undoSteps.append(undoStep);
        source->setChosenMode(mode);
    }

private:
    Server_Card *source;
    QString mode;
};

Server_Card *sourceOf(Server_Game *game, const ResolveUndoStep &step)
{
    auto *player = qobject_cast<Server_Player *>(game->getPlayers().value(step.playerId, nullptr));
    Server_CardZone *table = player ? player->getZones().value(ZoneNames::TABLE) : nullptr;
    return table ? table->getCard(step.cardId) : nullptr;
}

CardRulesState::CharmPick pickOf(const ResolveUndoStep &step)
{
    CardRulesState::CharmPick pick;
    pick.ability = step.counterType;
    pick.epoch = step.delta;
    pick.playerId = step.drawnCardIds.value(0, -1);
    pick.modes = step.data.value(QStringLiteral("modes")).toStringList();
    return pick;
}

class Handler : public EffectHandler
{
public:
    QString family() const override
    {
        return kFamily;
    }

    QStringList apis() const override
    {
        return {kFamily, kModeFamily};
    }

    QString plan(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &out) const override
    {
        Server_Card *source = ctx.sourcePermanent;
        if (link.api == kModeFamily) {
            out.counts = false;
            const QString mode = link.param(QStringLiteral("Mode")).trimmed();
            if (rememberer(source) && !mode.isEmpty()) {
                out.effects.append(std::make_shared<ChosenModeEffect>(source, mode));
            }
            return {}; // a source that left the battlefield has nothing to record on
        }
        const QStringList modes = link.param(QStringLiteral("Modes")).split(',', Qt::SkipEmptyParts);
        if (!ctx.game || !ctx.caster || !rememberer(source) || modes.isEmpty() ||
            !knownRestriction(link.param(QStringLiteral("Restriction")).trimmed())) {
            out.counts = false;
            return {}; // nothing to remember: the source is gone, or the Charm carries no restriction
        }
        CardRulesState::CharmPick pick;
        pick.ability = link.param(QStringLiteral("Ability"));
        pick.epoch = ctx.game->getTurnEpoch();
        pick.playerId = ctx.caster->getPlayerId();
        pick.modes = modes;
        out.counts = false;
        out.effects.append(std::make_shared<RememberEffect>(ctx.game, source, pick));
        return {};
    }

    QString checkUndo(Server_Game *, const ResolveUndoStep &) const override
    {
        return {}; // a source that left the battlefield forgot its picks already
    }

    void undo(Server_Game *game, const ResolveUndoStep &step, GameEventStorage &) const override
    {
        Server_Card *source = sourceOf(game, step);
        if (step.counterType == kModeFamily) {
            if (source) {
                source->setChosenMode(step.data.value(QStringLiteral("old")).toString());
            }
            return;
        }
        if (source && !source->getCharmPicks().isEmpty() && source->getCharmPicks().last() == pickOf(step)) {
            source->charmPicks().removeLast();
        }
    }
};

} // namespace

bool effecthandlers::charmModeBarred(const Server_Card *source,
                                     const Server_Game *game,
                                     int /*casterId*/,
                                     const rules::ScriptAbility &charm,
                                     const QString &mode)
{
    const QString restriction = charm.param(QStringLiteral("ChoiceRestriction")).trimmed();
    if (!knownRestriction(restriction) || !rememberer(source) || !game) {
        return false;
    }
    const QString ability = charm.param(QStringLiteral("Choices"));
    const QList<CardRulesState::CharmPick> &picks = source->getCharmPicks();
    for (const CardRulesState::CharmPick &pick : picks) {
        if (pick.ability == ability && (restriction == kThisGame || pick.epoch == game->getTurnEpoch()) &&
            pick.modes.contains(mode)) {
            return true;
        }
    }
    return false;
}

rules::ScriptAbility effecthandlers::charmMemoryLink(const rules::ScriptAbility &charm, const QStringList &picked)
{
    return rules::ScriptAbility::parse(QStringLiteral("DB$ CharmMemory | Ability$ %1 | Restriction$ %2 | Modes$ %3")
                                           .arg(charm.param(QStringLiteral("Choices")),
                                                charm.param(QStringLiteral("ChoiceRestriction")).trimmed(),
                                                picked.join(QLatin1Char(','))));
}

std::shared_ptr<const EffectHandler> effecthandlers::makeCharmMemoryHandler()
{
    return std::make_shared<Handler>();
}
