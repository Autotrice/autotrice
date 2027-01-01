#include "effect_handler.h"

#include "effects/bid_life_expand.h"
#include "effects/choice_handlers.h"
#include "effects/minigame_expand.h"
#include "effects/resolve_arms.h"
#include "server_card.h"
#include "server_game.h"
#include "server_player.h"
#include "server_rules_support.h"

#include <libcockatrice/utility/zone_names.h>

namespace effecthandlers
{
// SEEK-MAKECARD: declared here, not in effect_handler.h, so this slice doesn't touch the header other slices edit.
std::shared_ptr<const EffectHandler> makeSeekHandler();
std::shared_ptr<const EffectHandler> makeMakeCardHandler();
// RING-VENTURE
std::shared_ptr<const EffectHandler> makeDesignationHandler();
// RING-TEMPTS
std::shared_ptr<const EffectHandler> makeRingTemptsHandler();
// W11: defined in effects/animate_handler.cpp
std::shared_ptr<const EffectHandler> makePermanentCreatureHandler();
// API-ADD-PHASE: defined in effects/add_phase_handler.cpp
std::shared_ptr<const EffectHandler> makeAddPhaseHandler();
// STICKERSHEET: defined in effects/put_sticker_handler.cpp
std::shared_ptr<const EffectHandler> makePutStickerHandler();
} // namespace effecthandlers

QString EffectPlanContext::sourceLabel() const
{
    return effecthandlers::sourceLabelOf(spell);
}

QString EffectPlanContext::sourceLabelOr(const QString &fallback) const
{
    const QString label = sourceLabel();
    return label.isEmpty() ? fallback : label;
}

QStringList EffectHandler::targetZones() const
{
    return {QString::fromLatin1(ZoneNames::TABLE)};
}

bool EffectHandler::legalTargets(const rules::ScriptAbility &,
                                 const EffectPlanContext &,
                                 const Server_Card *,
                                 Response_ValidTargets &) const
{
    return false;
}

namespace effecthandlers
{
/// FLASHBACK-GRANT: the Pump / PumpAll form that gives graveyard cards Flashback (effects/effect_static_handler.cpp).
std::shared_ptr<const EffectHandler> makeFlashbackGrantHandler();
} // namespace effecthandlers

namespace effecthandlers
{
std::shared_ptr<const EffectHandler> makeStoreSvarHandler(); // dice_handler.cpp
}

EffectHandlerRegistry::EffectHandlerRegistry()
{
    // One line per built-in family; each family's handler lives in its own file under effects/.
    add(effecthandlers::makeTapUntapHandler());
    add(effecthandlers::makeCounterDefinedHandler());
    add(effecthandlers::makeMultiplyCounterHandler());
    add(effecthandlers::makeShuffleHandler());
    add(effecthandlers::makeTapUntapAllHandler());
    add(effecthandlers::makeDayTimeHandler());
    add(effecthandlers::makeVoteDoneHandler());
    add(effecthandlers::makeRestartGameHandler());
    add(effecthandlers::makeChangeSpeedHandler());
    add(effecthandlers::makeNotedPlayersHandler());
    add(effecthandlers::makePhasesHandler());
    add(effecthandlers::makeExtraTurnHandler());
    add(effecthandlers::makeManaHandler());
    add(effecthandlers::makeChangeXHandler());
    add(effecthandlers::makeProliferateHandler());
    add(effecthandlers::makeTimeTravelHandler());
    add(effecthandlers::makeDiceHandler());
    add(effecthandlers::makeStoreSvarHandler());
    add(effecthandlers::makeAmassHandler());
    add(effecthandlers::makeAssimilateHandler());
    add(effecthandlers::makeEmpowerHandler());
    add(effecthandlers::makeManifestHandler());
    add(effecthandlers::makeIncubateHandler());
    add(effecthandlers::makeProtectionHandler());
    add(effecthandlers::makeSetStateHandler());
    add(effecthandlers::makeZoneHandler());
    add(effecthandlers::makeAirbendHandler());
    add(effecthandlers::makeExploreHandler());
    add(effecthandlers::makeAttachHandler());
    add(effecthandlers::makePermanentEntersHandler());
    add(effecthandlers::makeMutateMergeHandler());
    add(effecthandlers::makeChooseHandler());
    add(effecthandlers::makeChooseCardHandler());
    add(effecthandlers::makeChooseSourceHandler());
    add(effecthandlers::makeChooseDirectionHandler());
    add(effecthandlers::makeChooseEvenOddHandler());
    add(effecthandlers::makeLibraryLookHandler());
    add(effecthandlers::makeDigUntilHandler());
    add(effecthandlers::makeDiscoverHandler());
    add(effecthandlers::makeSeekHandler());
    add(effecthandlers::makeDesignationHandler());
    add(effecthandlers::makeRingTemptsHandler());
    add(effecthandlers::makeMakeCardHandler());
    add(effecthandlers::makeCascadeHandler());
    add(effecthandlers::makeRippleHandler());
    add(effecthandlers::makeZoneAllHandler());
    add(effecthandlers::makeBalanceHandler());
    add(effecthandlers::makeFixedTokensHandler());
    add(effecthandlers::makeTokenAttachedHandler());
    add(effecthandlers::makeGainControlHandler());
    add(effecthandlers::makeControlPlayerHandler());
    add(effecthandlers::makeFightHandler());
    add(effecthandlers::makeTargetOnlyHandler());
    add(effecthandlers::makeEffectStaticHandler());
    add(effecthandlers::makeFlashbackGrantHandler());
    add(effecthandlers::makeDelayedTriggerHandler());
    add(effecthandlers::makeRegenerateHandler());
    add(effecthandlers::makePreventDamageHandler());
    add(effecthandlers::makeAnimateHandler());
    add(effecthandlers::makePermanentCreatureHandler());
    add(effecthandlers::makeCounterPickHandler());
    add(effecthandlers::makeCopyHandler());
    add(effecthandlers::makeCopySpellHandler());
    add(effecthandlers::makeChangeTargetsHandler());
    add(effecthandlers::makeChangeTextHandler());
    add(effecthandlers::makeExchangeTextBoxHandler());
    add(effecthandlers::makeImmediateTriggerHandler());
    add(effecthandlers::makeAttackExertHandler());
    add(effecthandlers::makeAttackEnlistHandler());
    add(effecthandlers::makePlayHandler());
    add(effecthandlers::makePeekRevealHandler());
    add(effecthandlers::makeRevealLookHandler());
    add(effecthandlers::makeDrawHandler());
    add(effecthandlers::makeGameEndHandler());
    add(effecthandlers::makeLifeHandler());
    add(effecthandlers::makeDebuffHandler());
    add(effecthandlers::makeExchangePowerHandler());
    add(effecthandlers::makeFogHandler());
    add(effecthandlers::makeGoadHandler());
    add(effecthandlers::makeCharmMemoryHandler());
    add(effecthandlers::makeAlterAttributeHandler());
    add(effecthandlers::makeMustBlockHandler());
    add(effecthandlers::makeCombatBlockHandler());
    add(effecthandlers::makeLearnHandler());
    add(effecthandlers::makeConniveHandler());       // API-SMALL-3
    add(effecthandlers::makeSoulbondHandler());      // E5
    add(effecthandlers::makeDetainHandler());        // API-SMALL-4
    add(effecthandlers::makeEndureHandler());        // API-SMALL-3
    add(effecthandlers::makeProtectionAllHandler()); // API-SMALL-3
    add(effecthandlers::makeEachDamageHandler());
    add(effecthandlers::makeRemoveFromCombatHandler());
    add(effecthandlers::makeAddPhaseHandler());   // API-ADD-PHASE
    add(effecthandlers::makePutStickerHandler()); // STICKERSHEET
    add(std::make_shared<bidlifeexpand::BidLifeHandler>());
    add(std::make_shared<minigames::ClashHandler>());
    add(std::make_shared<minigames::TwoPilesHandler>());
    // The plan arms, asked for what the handlers above leave.
    addArm(resolvearms::makeMillArmHandler());
    addArm(resolvearms::makeLifeArmHandler());
    addArm(resolvearms::makeDestroyArmHandler());
    addArm(resolvearms::makeCounterSpellArmHandler());
    addArm(resolvearms::makeDealDamageArmHandler());
    addArm(resolvearms::makeTokenArmHandler());
    addArm(resolvearms::makeDiscardSacrificeArmHandler());
    addArm(resolvearms::makePumpArmHandler());
}

const EffectHandlerRegistry &EffectHandlerRegistry::instance()
{
    // Not const itself: the tests' access changes it.
    static EffectHandlerRegistry registry;
    return registry;
}

const resolvearms::ArmHandler *EffectHandlerRegistry::findArm(const QString &api) const
{
    return armByApi.value(api).get();
}

void EffectHandlerRegistry::addArm(const std::shared_ptr<const resolvearms::ArmHandler> &arm)
{
    for (const QString &api : arm->apis()) {
        armByApi.insert(api, arm);
    }
}

void EffectHandlerRegistry::add(const std::shared_ptr<const EffectHandler> &handler)
{
    if (!handler) {
        return;
    }
    remove(handler->family());
    byFamily.insert(handler->family(), handler);
    for (const QString &api : handler->apis()) {
        byApi.insert(api, handler);
    }
}

void EffectHandlerRegistry::remove(const QString &family)
{
    const auto handler = byFamily.take(family);
    if (!handler) {
        return;
    }
    for (auto it = byApi.begin(); it != byApi.end();) {
        it = it.value() == handler ? byApi.erase(it) : std::next(it);
    }
}

const EffectHandler *EffectHandlerRegistry::find(const QString &api) const
{
    return byApi.value(api).get();
}

const EffectHandler *EffectHandlerRegistry::findFamily(const QString &family) const
{
    return byFamily.value(family).get();
}

QStringList EffectHandlerRegistry::apis() const
{
    return byApi.keys();
}

namespace effecthandlers
{

Server_Player *findLivePlayer(Server_Game *game, int playerId)
{
    auto *player = qobject_cast<Server_Player *>(game->getPlayers().value(playerId, nullptr));
    return (player && !player->getConceded()) ? player : nullptr;
}

QString sourceLabelOf(const Server_Card *source)
{
    return source && !source->getFaceDown() ? source->getName() : QString();
}

QString nameOf(const Server_Card *card)
{
    if (!card) {
        return {};
    }
    const serverrules::CardPublicIdentity identity = serverrules::publicIdentityOf(card);
    return identity.faceDown ? QStringLiteral("a face-down card") : identity.name;
}

ResolveUndoStep handlerStep(const QString &family, int playerId, int cardId)
{
    ResolveUndoStep step;
    step.kind = ResolveUndoStep::Handler;
    step.handler = family;
    step.playerId = playerId;
    step.cardId = cardId;
    return step;
}

namespace detail
{
void addEotBuffs(Server_Game *game, const QList<EndOfTurnBuff> &buffs)
{
    game->buffs().addEotBuffs(buffs);
}
} // namespace detail

void addBuffsRecordedByCaller(Server_Game *game, const QList<EndOfTurnBuff> &buffs)
{
    detail::addEotBuffs(game, buffs);
}

ResolveUndoStep &addEotBuffsWithUndo(Server_Game *game,
                                     const QList<EndOfTurnBuff> &buffs,
                                     QList<ResolveUndoStep> &undoSteps,
                                     ResolveUndoStep::Kind kind,
                                     const QString &family)
{
    const qsizetype before = game->buffs().getEotBuffs().size();
    detail::addEotBuffs(game, buffs);
    const QList<EndOfTurnBuff> &live = game->buffs().getEotBuffs();
    ResolveUndoStep step = handlerStep(family, buffs.first().targetPlayerId, buffs.first().targetCardId);
    step.kind = kind;
    step.addedBuffs = live.size() >= before ? live.mid(before) : buffs;
    undoSteps.append(step);
    return undoSteps.last();
}

ResolveUndoStep &addBuffsWithUndo(Server_Game *game,
                                  const QList<EndOfTurnBuff> &buffs,
                                  const QString &family,
                                  QList<ResolveUndoStep> &undoSteps)
{
    return addEotBuffsWithUndo(game, buffs, undoSteps, ResolveUndoStep::Handler, family);
}

bool hasEndStepDuty(const Server_Game *game, int playerId, int cardId, const QString &source)
{
    for (const EndStepDuty &have : game->getEndStepDuties()) {
        if (have.playerId == playerId && have.cardId == cardId && (source.isEmpty() || have.source == source)) {
            return true;
        }
    }
    return false;
}

bool addEndStepDutyWithUndo(Server_Game *game, const EndStepDuty &duty, QList<ResolveUndoStep> &undoSteps)
{
    if (hasEndStepDuty(game, duty.playerId, duty.cardId)) {
        return false;
    }
    game->addEndStepDuty(duty);
    ResolveUndoStep step;
    step.kind = ResolveUndoStep::EotBuff;
    step.playerId = duty.playerId;
    step.cardId = duty.cardId;
    step.data.insert(QStringLiteral("endStepDuty"), true);
    undoSteps.append(step);
    return true;
}

} // namespace effecthandlers
