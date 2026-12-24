// CHARM-CHOICE-TAIL: Charm's `ChoiceRestriction$` ("choose one that hasn't been chosen [this turn / during your last
// combat]"). The source permanent remembers the modes each of its restricted Charm abilities chose and the combat each
// pick was made in (CardRulesState::charmPicks, cleared when it changes zone: a new object remembers nothing). The
// Charm prompt drops the modes the restriction bars (charmModeBarred), and once the answer is in the resolver splices a
// CharmMemory link ahead of the chosen modes; its effect records the picks and undo takes them back out again. The
// memory is server-only.
#include "../effect_handler.h"
#include "../server_card.h"
#include "../server_cardzone.h"
#include "../server_combat.h"
#include "../server_game.h"
#include "../server_player.h"

#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/turn_history.h>
#include <libcockatrice/utility/zone_names.h>

namespace
{

const QString kFamily = QStringLiteral("CharmMemory");
const QString kThisGame = QStringLiteral("ThisGame");
const QString kThisTurn = QStringLiteral("ThisTurn");
const QString kYourLastCombat = QStringLiteral("YourLastCombat");

bool knownRestriction(const QString &restriction)
{
    return restriction == kThisGame || restriction == kThisTurn || restriction == kYourLastCombat;
}

/// A combat's identity: the turn it was in and which combat of that turn it was. Turn epochs only grow, so the pair
/// orders one player's combats; `combat` is 0 for a pick made outside combat, which is never a combat pick.
using CombatId = QPair<int, int>;

/// Whether @p casterId is in a combat of theirs right now: the active player, between beginning of combat and end of
/// combat. After combat (the second main phase) there is none; the combat that just ended is then their last one.
bool inOwnCombat(const Server_Game *game, int casterId)
{
    return game && casterId == game->getActivePlayer() && game->getActivePhase() >= combat::FIRST_PHASE - 1 &&
           game->getActivePhase() <= combat::LAST_PHASE;
}

/// The combat being played right now, as the picks record it. Outside combat there is none, so `combat` is 0.
CombatId currentCombat(const Server_Game *game, int casterId)
{
    if (!inOwnCombat(game, casterId)) {
        return {game ? game->getTurnEpoch() : -1, 0};
    }
    const std::shared_ptr<const rules::TurnHistory> history = game->getTurnHistory();
    return {game->getTurnEpoch(), history ? history->combatsBegun : 0};
}

/// The player's last combat before the current one, from the combats recorded as each began (not from the picks, so a
/// combat in which nothing was picked still counts); {-1, 0} when there is none.
CombatId lastCombatOf(const Server_Game *game, int casterId)
{
    const std::shared_ptr<const rules::TurnHistory> history = game->getTurnHistory();
    if (!history) {
        return {-1, 0};
    }
    QList<QPair<int, int>> log = history->combatLog.value(casterId);
    if (inOwnCombat(game, casterId) && !log.isEmpty() && log.last() == currentCombat(game, casterId)) {
        log.removeLast(); // the combat in progress is not the last one
    }
    return log.isEmpty() ? CombatId{-1, 0} : log.last();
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
        undoStep.data.insert(QStringLiteral("combat"), pick.combat);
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
    pick.combat = step.data.value(QStringLiteral("combat")).toInt();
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
        pick.combat = currentCombat(ctx.game, ctx.caster->getPlayerId()).second;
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
                                     int casterId,
                                     const rules::ScriptAbility &charm,
                                     const QString &mode)
{
    const QString restriction = charm.param(QStringLiteral("ChoiceRestriction")).trimmed();
    if (!knownRestriction(restriction) || !rememberer(source) || !game) {
        return false;
    }
    const QString ability = charm.param(QStringLiteral("Choices"));
    const QList<CardRulesState::CharmPick> &picks = source->getCharmPicks();
    // YourLastCombat: "choose one that wasn't chosen during your last combat". The last combat is the one before the
    // current combat in this player's record of combats (picks made in the current combat don't count, and a pick made
    // outside combat is not a combat pick at all).
    const CombatId lastCombat = restriction == kYourLastCombat ? lastCombatOf(game, casterId) : CombatId{-1, 0};
    for (const CardRulesState::CharmPick &pick : picks) {
        if (pick.ability != ability) {
            continue;
        }
        const bool bars = restriction == kThisGame ||
                          (restriction == kThisTurn && pick.epoch == game->getTurnEpoch()) ||
                          (restriction == kYourLastCombat && pick.combat > 0 && pick.playerId == casterId &&
                           CombatId{pick.epoch, pick.combat} == lastCombat);
        if (bars && pick.modes.contains(mode)) {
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
