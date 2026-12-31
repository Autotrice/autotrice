// Attach: the resolve side for an Aura spell. The support side is libcockatrice/rules/effects/attach.cpp.
// Resolving an Aura puts it on the battlefield attached to its one target, which is the card's own parent link
// (the same thing dragging it there by hand does).
// ATTACH-NONSPELL: a `DB$ Attach` step attaches each permanent `Object$` names (default: the source permanent) to
// its target or to the one card `Defined$` names. A host an earlier link of the same resolve puts onto the
// battlefield (`Defined$ Remembered` after a ChangeZone) is read when the step runs; elsewhere it does nothing.
// TOKEN-ATTACHED: a `DB$ Token | AttachedTo$ <host>` link (Roles, Equipment tokens) makes the token and attaches it in
// the same step, so it enters attached; the recorded step is the ordinary CreateTokens one the resolver undoes.

#include "../defined_resolver.h"
#include "../effect_handler.h"
#include "../effect_support_card_snapshot.h"
#include "../effect_support_token_planner.h"
#include "../server_card.h"
#include "../server_cardzone.h"
#include "../server_eval_cache.h"
#include "../server_game.h"
#include "../server_gap_recorder.h"
#include "../server_keyword_statics.h"
#include "../server_mutators.h"
#include "../server_player.h"
#include "../server_prompt.h"
#include "../server_rules_support.h"
#include "defined_choosers.h"
#include "server_response_containers.h"
#include "token_replace.h"

#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/event_attach_card.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/rules/attach_spec.h>
#include <libcockatrice/rules/cant_attach.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/defined_spec.h>
#include <libcockatrice/rules/replacement_spec.h>
#include <libcockatrice/rules/token_effect.h>
#include <libcockatrice/rules/valid_selector.h>
#include <libcockatrice/utility/zone_names.h>

using effecthandlers::findLivePlayer;
using effecthandlers::nameOf;

namespace
{

const QString kFamily = QStringLiteral("Attach");
constexpr int kMaxChoices = 40;

/// Moves the Aura from the stack to the battlefield and attaches it. Undo detaches it and puts it back on the
/// stack where it was, and is refused once the Aura or its host has left the battlefield.
class AttachEffect : public PlannedEffect
{
public:
    AttachEffect(Server_Game *_game,
                 Server_Player *_caster,
                 Server_Card *_aura,
                 Server_Card *_host,
                 Server_Player *_hostController)
        : game(_game), caster(_caster), aura(_aura), host(_host), hostController(_hostController)
    {
    }

    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &undoSteps) override
    {
        Server_CardZone *stack = caster->getZones().value(ZoneNames::STACK);
        Server_CardZone *table = caster->getZones().value(ZoneNames::TABLE);
        Server_CardZone *hostTable = hostController->getZones().value(ZoneNames::TABLE);
        if (!stack || !table || !hostTable || stack->getCard(aura->getId()) != aura ||
            hostTable->getCard(host->getId()) != host) {
            return;
        }
        const int auraId = aura->getId();
        const int stackIndex = qMax(0, int(stack->getCards().indexOf(aura)));
        const int globalIndex = game->globalStackIndexOf(caster->getPlayerId(), auraId);

        CardToMove move;
        move.set_card_id(auraId);
        // RespOk is also what a refused enter answers (the card stays), so the card must really have left the stack.
        if (mutators::moveCard(caster, ges, stack, {&move}, table, 0, kAutoTableRow) != Response::RespOk ||
            stack->getCard(auraId) == aura) {
            return;
        }
        ResolveUndoStep undoStep;
        undoStep.kind = ResolveUndoStep::Handler;
        undoStep.handler = kFamily;
        undoStep.playerId = caster->getPlayerId();
        undoStep.cardId = auraId;
        undoStep.data.insert(QStringLiteral("hostPlayer"), hostController->getPlayerId());
        undoStep.data.insert(QStringLiteral("hostCard"), host->getId());
        undoStep.data.insert(QStringLiteral("stackIndex"), stackIndex);
        undoStep.data.insert(QStringLiteral("globalIndex"), globalIndex);
        undoSteps.append(undoStep);

        Command_AttachCard cmd;
        cmd.set_start_zone(ZoneNames::TABLE);
        cmd.set_card_id(auraId);
        cmd.set_target_player_id(hostController->getPlayerId());
        cmd.set_target_zone(ZoneNames::TABLE);
        cmd.set_target_card_id(host->getId());
        ResponseContainer rc(0);
        if (caster->cmdAttachCard(cmd, rc, ges) != Response::RespOk) {
            return; // stays on the battlefield for the players to attach by hand
        }
        Event_GameLogNotice notice;
        notice.set_notice_type(Event_GameLogNotice::AURA_ATTACHED);
        notice.set_card_id(auraId);
        notice.set_card_name(nameOf(aura).toStdString());
        notice.set_value(host->getId());
        notice.set_reason(nameOf(host).toStdString());
        ges.enqueueGameEvent(notice, caster->getPlayerId());
    }

private:
    Server_Game *game;
    Server_Player *caster;
    Server_Card *aura;
    Server_Card *host;
    Server_Player *hostController;
};

/// Moves a Curse (an Aura with `K:Enchant:Player`/`Enchant:Opponent`) from the stack to the battlefield and attaches
/// it to a player directly (no host card). Undo detaches it and puts it back on the stack where it was, and is
/// refused once the Aura has left the battlefield.
class AttachToPlayerEffect : public PlannedEffect
{
public:
    AttachToPlayerEffect(Server_Game *_game, Server_Player *_caster, Server_Card *_aura, Server_Player *_hostPlayer)
        : game(_game), caster(_caster), aura(_aura), hostPlayer(_hostPlayer)
    {
    }

    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &undoSteps) override
    {
        Server_CardZone *stack = caster->getZones().value(ZoneNames::STACK);
        Server_CardZone *table = caster->getZones().value(ZoneNames::TABLE);
        if (!stack || !table || !hostPlayer || stack->getCard(aura->getId()) != aura) {
            return;
        }
        const int auraId = aura->getId();
        const int stackIndex = qMax(0, int(stack->getCards().indexOf(aura)));
        const int globalIndex = game->globalStackIndexOf(caster->getPlayerId(), auraId);

        CardToMove move;
        move.set_card_id(auraId);
        // RespOk is also what a refused enter answers (the card stays), so the card must really have left the stack.
        if (mutators::moveCard(caster, ges, stack, {&move}, table, 0, kAutoTableRow) != Response::RespOk ||
            stack->getCard(auraId) == aura) {
            return;
        }
        ResolveUndoStep undoStep;
        undoStep.kind = ResolveUndoStep::Handler;
        undoStep.handler = kFamily;
        undoStep.playerId = caster->getPlayerId();
        undoStep.cardId = auraId;
        undoStep.data.insert(QStringLiteral("mode"), QStringLiteral("player"));
        undoStep.data.insert(QStringLiteral("hostPlayer"), hostPlayer->getPlayerId());
        undoStep.data.insert(QStringLiteral("stackIndex"), stackIndex);
        undoStep.data.insert(QStringLiteral("globalIndex"), globalIndex);
        undoSteps.append(undoStep);

        aura->setEnchantedPlayerId(hostPlayer->getPlayerId());
        Event_AttachCard event;
        event.set_start_zone(ZoneNames::TABLE);
        event.set_card_id(auraId);
        event.set_target_player_id(hostPlayer->getPlayerId());
        ges.enqueueGameEvent(event, caster->getPlayerId());

        Event_GameLogNotice notice;
        notice.set_notice_type(Event_GameLogNotice::AURA_ATTACHED);
        notice.set_card_id(auraId);
        notice.set_card_name(nameOf(aura).toStdString());
        notice.set_reason(hostPlayer->getPlayerName().toStdString());
        ges.enqueueGameEvent(notice, caster->getPlayerId());
    }

private:
    Server_Game *game;
    Server_Player *caster;
    Server_Card *aura;
    Server_Player *hostPlayer;
};

/// GRAVE-HOST: moves an Aura (Animate Dead, Dance of the Dead) from the stack to the battlefield attached to a card in
/// a graveyard, recorded as ids on the Aura (there is no parent card). Nothing moves when that card has left the
/// graveyard (the resolver binns the spell, 608.3b). Undo clears the host and puts the Aura back on the stack.
class AttachToGraveCardEffect : public PlannedEffect
{
public:
    AttachToGraveCardEffect(Server_Game *_game,
                            Server_Player *_caster,
                            Server_Card *_aura,
                            Server_Card *_host,
                            Server_Player *_hostOwner)
        : game(_game), caster(_caster), aura(_aura), host(_host), hostOwner(_hostOwner)
    {
    }

    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &undoSteps) override
    {
        Server_CardZone *stack = caster->getZones().value(ZoneNames::STACK);
        Server_CardZone *table = caster->getZones().value(ZoneNames::TABLE);
        Server_CardZone *grave = hostOwner->getZones().value(ZoneNames::GRAVE);
        if (!stack || !table || !grave || stack->getCard(aura->getId()) != aura ||
            grave->getCard(host->getId()) != host) {
            return;
        }
        const int auraId = aura->getId();
        const int stackIndex = qMax(0, int(stack->getCards().indexOf(aura)));
        const int globalIndex = game->globalStackIndexOf(caster->getPlayerId(), auraId);

        CardToMove move;
        move.set_card_id(auraId);
        // RespOk is also what a refused enter answers (the card stays), so the card must really have left the stack.
        if (mutators::moveCard(caster, ges, stack, {&move}, table, 0, kAutoTableRow) != Response::RespOk ||
            stack->getCard(auraId) == aura) {
            return;
        }
        ResolveUndoStep undoStep;
        undoStep.kind = ResolveUndoStep::Handler;
        undoStep.handler = kFamily;
        undoStep.playerId = caster->getPlayerId();
        undoStep.cardId = auraId;
        undoStep.data.insert(QStringLiteral("mode"), QStringLiteral("grave"));
        undoStep.data.insert(QStringLiteral("stackIndex"), stackIndex);
        undoStep.data.insert(QStringLiteral("globalIndex"), globalIndex);
        undoSteps.append(undoStep);

        aura->setEnchantedGraveHost(host->getId(), hostOwner->getPlayerId(), host->getZoneChanges(), host->getSerial());

        Event_GameLogNotice notice;
        notice.set_notice_type(Event_GameLogNotice::AURA_ATTACHED);
        notice.set_card_id(auraId);
        notice.set_card_name(nameOf(aura).toStdString());
        notice.set_reason(nameOf(host).toStdString());
        ges.enqueueGameEvent(notice, caster->getPlayerId());
    }

private:
    Server_Game *game;
    Server_Player *caster;
    Server_Card *aura;
    Server_Card *host;
    Server_Player *hostOwner;
};

/// An Aura spell whose target can't be enchanted when it resolves: nothing moves (the resolver binns the spell); it
/// only says why.
class AuraFizzleEffect : public PlannedEffect
{
public:
    AuraFizzleEffect(Server_Player *_caster, Server_Card *_aura, const QString &_reason)
        : caster(_caster), aura(_aura), reason(_reason)
    {
    }

    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &) override
    {
        Event_GameLogNotice notice;
        notice.set_notice_type(Event_GameLogNotice::CARD_PARTIALLY_RESOLVED);
        notice.set_card_name(nameOf(aura).toStdString());
        notice.set_value(1);
        notice.set_reason(QStringLiteral("fizzled, its target is illegal: %1").arg(reason).toStdString());
        ges.enqueueGameEvent(notice, caster->getPlayerId());
    }

private:
    Server_Player *caster;
    Server_Card *aura;
    QString reason;
};

/// An activated `AB$ Attach` (Equip included): attaches the source permanent to the chosen permanent. Undo puts it
/// back on the host it had (or detaches it) and is refused once either card has left the battlefield.
class EquipEffect : public PlannedEffect
{
public:
    EquipEffect(Server_Player *_controller, Server_Card *_source, Server_Card *_host, Server_Player *_hostController)
        : controller(_controller), source(_source), host(_host), hostController(_hostController)
    {
    }

    /// The source is the card an earlier link of this resolve targeted and may hand to another player (Aura Graft):
    /// it is found on whichever battlefield it stands on when this step runs.
    void followSource()
    {
        sourceMayMove = true;
    }

    /// t8-411: effects that run only once the attach really happened (an `Event$ Attached` replacement's choice, CR
    /// 701.3b: attaching to what it is already attached to does nothing, so nothing is chosen either).
    void setFollowUps(QList<std::shared_ptr<PlannedEffect>> effects)
    {
        followUps = std::move(effects);
    }

    [[nodiscard]] Server_Card *attacher() const
    {
        return source;
    }

    /// CR 701.3b: attaching to what it is already attached to does nothing.
    [[nodiscard]] bool alreadyAttached() const
    {
        return source->getParentCard() == host;
    }

    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &undoSteps) override
    {
        if (sourceMayMove) {
            Server_CardZone *zone = source->getZone();
            if (!zone || zone->getName() != QLatin1String(ZoneNames::TABLE)) {
                return; // it left the battlefield
            }
            controller = qobject_cast<Server_Player *>(zone->getPlayer());
            if (!controller) {
                return;
            }
        }
        if (!hostController) {
            // ATTACH-NONSPELL: a host an earlier link moved; it must be on a battlefield by now, else nothing happens.
            Server_CardZone *zone = host->getZone();
            hostController = zone && zone->getName() == QLatin1String(ZoneNames::TABLE)
                                 ? qobject_cast<Server_Player *>(zone->getPlayer())
                                 : nullptr;
            if (!hostController) {
                return;
            }
        }
        Server_CardZone *table = controller->getZones().value(ZoneNames::TABLE);
        Server_CardZone *hostTable = hostController->getZones().value(ZoneNames::TABLE);
        if (!table || !hostTable || table->getCard(source->getId()) != source ||
            hostTable->getCard(host->getId()) != host || source->getParentCard() == host) {
            return; // the board moved on, or it is already attached there: nothing to do
        }
        const Server_Card *before = source->getParentCard();
        ResolveUndoStep undoStep;
        undoStep.kind = ResolveUndoStep::Handler;
        undoStep.handler = kFamily;
        undoStep.playerId = controller->getPlayerId();
        undoStep.cardId = source->getId();
        undoStep.data.insert(QStringLiteral("mode"), QStringLiteral("equip"));
        undoStep.data.insert(QStringLiteral("hostPlayer"), hostController->getPlayerId());
        undoStep.data.insert(QStringLiteral("hostCard"), host->getId());
        undoStep.data.insert(QStringLiteral("timestampBefore"), source->getTimestamp());
        if (!before && source->getEnchantedGraveCardId() >= 0) {
            // GRAVE-HOST: an Aura attached to a graveyard card moves to a real host; undo puts the graveyard host back.
            undoStep.data.insert(QStringLiteral("graveCard"), source->getEnchantedGraveCardId());
            undoStep.data.insert(QStringLiteral("graveOwner"), source->getEnchantedGraveOwnerId());
            undoStep.data.insert(QStringLiteral("graveZoneChanges"), source->getEnchantedGraveZoneChanges());
            undoStep.data.insert(QStringLiteral("graveObject"),
                                 QVariant::fromValue<qulonglong>(source->getEnchantedGraveHostObject()));
        }
        if (before && before->getZone() && before->getZone()->getPlayer()) {
            undoStep.data.insert(QStringLiteral("beforePlayer"), before->getZone()->getPlayer()->getPlayerId());
            undoStep.data.insert(QStringLiteral("beforeCard"), before->getId());
        }

        Command_AttachCard cmd;
        cmd.set_start_zone(ZoneNames::TABLE);
        cmd.set_card_id(source->getId());
        cmd.set_target_player_id(hostController->getPlayerId());
        cmd.set_target_zone(ZoneNames::TABLE);
        cmd.set_target_card_id(host->getId());
        ResponseContainer rc(0);
        if (controller->cmdAttachCard(cmd, rc, ges) != Response::RespOk) {
            return; // stays where it was for the players to attach by hand
        }
        source->setEnchantedGraveHost(-1, -1); // a real host now (a no-op for any other source)
        undoSteps.append(undoStep);
        Event_GameLogNotice notice;
        notice.set_notice_type(Event_GameLogNotice::AURA_ATTACHED);
        notice.set_card_id(source->getId());
        notice.set_card_name(nameOf(source).toStdString());
        notice.set_value(host->getId());
        notice.set_reason(nameOf(host).toStdString());
        ges.enqueueGameEvent(notice, controller->getPlayerId());
        for (const std::shared_ptr<PlannedEffect> &followUp : followUps) {
            followUp->execute(ges, undoSteps);
        }
    }

private:
    Server_Player *controller;
    Server_Card *source;
    Server_Card *host;
    Server_Player *hostController;
    bool sourceMayMove = false;
    QList<std::shared_ptr<PlannedEffect>> followUps;
};

/// t8-411: appends @p equip to @p out. When its permanent has an `Event$ Attached` ChooseColor replacement (Sanctuary
/// Blade), the choice is planned now (the player is asked) and rides on the equip, so it happens when its Equip or
/// another card's `Attach` attaches the permanent, and only when the attach really takes place. The token-tail attach
/// and `AttachedTo$` entering don't come through here: they refuse (attach by hand). Returns the refusal.
QString appendEquip(const EffectPlanContext &ctx,
                    EffectPlan &out,
                    const std::shared_ptr<EquipEffect> &equip,
                    bool *paused = nullptr)
{
    out.effects.append(equip);
    if (equip->alreadyAttached()) {
        return {}; // nothing is attached, so nothing is chosen
    }
    const rules::CardFace *face = ctx.library ? serverrules::faceOf(*ctx.library, equip->attacher()) : nullptr;
    const QStringList svars = face ? rules::ReplacementSpec::attachedChooseSvars(*face) : QStringList();
    if (svars.isEmpty()) {
        return {};
    }
    EffectPlanContext choiceCtx = ctx;
    bool asking = false;
    if (ctx.ask) {
        // An unanswered prompt returns false without a refusal: stop planning the later links (the caller's later
        // attaches too), which are asked once this one is answered.
        choiceCtx.ask = [&ctx, paused, &asking](const PromptSpec &spec, QStringList &keys) {
            const bool answered = ctx.ask(spec, keys);
            if (!answered) {
                asking = true;
                if (paused) {
                    *paused = true;
                }
            }
            return answered;
        };
    }
    // CR 109.5: the Equipment's controller chooses, also when another player's effect attaches it.
    if (const Server_CardZone *zone = equip->attacher()->getZone()) {
        if (auto *owner = qobject_cast<Server_Player *>(zone->getPlayer())) {
            choiceCtx.promptResponderId = owner->getPlayerId();
        }
    }
    choiceCtx.sourcePermanent = equip->attacher();
    choiceCtx.svars = &face->svars;
    // t8-965: each link is planned on its own, in order (its SubAbility$ is the next link, planned here).
    EffectPlan choicePlan;
    for (const QString &svar : svars) {
        rules::ScriptAbility choice = rules::ScriptAbility::parse(face->svars.value(svar));
        choice.params.removeIf([](const QPair<QString, QString> &p) { return p.first == QLatin1String("SubAbility"); });
        const EffectHandler *handler = EffectHandlerRegistry::instance().find(choice.api);
        if (!handler) {
            return QStringLiteral("the choice of %1 can't be planned; attach it by hand")
                .arg(nameOf(equip->attacher()));
        }
        if (const QString reason = handler->plan(choice, choiceCtx, choicePlan); !reason.isEmpty()) {
            return reason;
        }
        if (asking) {
            break; // an unanswered prompt: the later links are asked once this one is answered
        }
    }
    equip->setFollowUps(choicePlan.effects);
    return {};
}

/// KW-RECONFIGURE: an activated `AB$ Unattach | Defined$ Self`: the source permanent comes off its host. Undo puts it
/// back on that host and is refused once either card has left the battlefield or the source was moved on.
class UnattachEffect : public PlannedEffect
{
public:
    UnattachEffect(Server_Player *_controller, Server_Card *_source) : controller(_controller), source(_source)
    {
    }

    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &undoSteps) override
    {
        Server_CardZone *table = controller->getZones().value(ZoneNames::TABLE);
        const Server_Card *before = source->getParentCard();
        if (!table || table->getCard(source->getId()) != source || !before || !before->getZone() ||
            !before->getZone()->getPlayer()) {
            return; // the board moved on, or it is already unattached: nothing to do
        }
        ResolveUndoStep undoStep;
        undoStep.kind = ResolveUndoStep::Handler;
        undoStep.handler = kFamily;
        undoStep.playerId = controller->getPlayerId();
        undoStep.cardId = source->getId();
        undoStep.data.insert(QStringLiteral("mode"), QStringLiteral("unattach"));
        undoStep.data.insert(QStringLiteral("beforePlayer"), before->getZone()->getPlayer()->getPlayerId());
        undoStep.data.insert(QStringLiteral("beforeCard"), before->getId());
        undoStep.data.insert(QStringLiteral("timestampBefore"), source->getTimestamp());

        Command_AttachCard cmd;
        cmd.set_start_zone(ZoneNames::TABLE);
        cmd.set_card_id(source->getId());
        ResponseContainer rc(0);
        if (controller->cmdAttachCard(cmd, rc, ges) != Response::RespOk) {
            return; // stays attached for the players to detach by hand
        }
        undoSteps.append(undoStep);
    }

private:
    Server_Player *controller;
    Server_Card *source;
};

/// M5c: what an earlier Animate link of this resolve plans @p card to become (see RememberedCards).
QStringList plannedTypesOf(const EffectPlanContext &ctx, const Server_Card *card)
{
    return ctx.remembered ? ctx.remembered->plannedTypes.value(card) : QStringList{};
}
QStringList plannedEnchantOf(const EffectPlanContext &ctx, const Server_Card *card)
{
    return ctx.remembered ? ctx.remembered->plannedEnchant.value(card) : QStringList{};
}

/// ATTACH-PLAYER: a `DB$ Attach` that puts Auras (Curses) on a player directly, moving them off a previous player or
/// card host. Undo puts each one back where it was and is refused once it moved on.
class AttachToPlayerStepEffect : public PlannedEffect
{
public:
    AttachToPlayerStepEffect(QList<Server_Card *> _attachers, Server_Player *_host)
        : attachers(std::move(_attachers)), host(_host)
    {
    }

    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &undoSteps) override
    {
        if (!host) {
            return;
        }
        for (Server_Card *card : attachers) {
            Server_CardZone *zone = card ? card->getZone() : nullptr;
            auto *holder = zone ? qobject_cast<Server_Player *>(zone->getPlayer()) : nullptr;
            if (!card || !holder || zone->getName() != QLatin1String(ZoneNames::TABLE) || card->getFaceDown() ||
                card->getEnchantedPlayerId() == host->getPlayerId()) {
                continue;
            }
            const Server_Card *beforeCard = card->getParentCard();
            ResolveUndoStep undoStep;
            undoStep.kind = ResolveUndoStep::Handler;
            undoStep.handler = kFamily;
            undoStep.playerId = holder->getPlayerId();
            undoStep.cardId = card->getId();
            undoStep.data.insert(QStringLiteral("mode"), QStringLiteral("playerstep"));
            undoStep.data.insert(QStringLiteral("hostPlayer"), host->getPlayerId());
            if (card->getEnchantedPlayerId() >= 0) {
                undoStep.data.insert(QStringLiteral("beforePlayer"), card->getEnchantedPlayerId());
            }
            if (beforeCard && beforeCard->getZone() && beforeCard->getZone()->getPlayer()) {
                undoStep.data.insert(QStringLiteral("beforeCard"), beforeCard->getId());
                undoStep.data.insert(QStringLiteral("beforeCardPlayer"),
                                     beforeCard->getZone()->getPlayer()->getPlayerId());
            }
            if (beforeCard) {
                Command_AttachCard detach;
                detach.set_start_zone(ZoneNames::TABLE);
                detach.set_card_id(card->getId());
                ResponseContainer rc(0);
                if (holder->cmdAttachCard(detach, rc, ges) != Response::RespOk) {
                    continue;
                }
            }
            card->setEnchantedPlayerId(host->getPlayerId());
            Event_AttachCard event;
            event.set_start_zone(ZoneNames::TABLE);
            event.set_card_id(card->getId());
            event.set_target_player_id(host->getPlayerId());
            ges.enqueueGameEvent(event, holder->getPlayerId());
            Event_GameLogNotice notice;
            notice.set_notice_type(Event_GameLogNotice::AURA_ATTACHED);
            notice.set_card_id(card->getId());
            notice.set_card_name(nameOf(card).toStdString());
            notice.set_reason(host->getPlayerName().toStdString());
            ges.enqueueGameEvent(notice, holder->getPlayerId());
            undoSteps.append(undoStep);
        }
    }

private:
    QList<Server_Card *> attachers;
    Server_Player *host;
};

/// ATTACH-NONSPELL: why @p attacher can't be attached to @p host, or empty. An Equipment goes on a creature, a
/// Fortification on a land, an Aura on what its Enchant keyword allows; anything else is attached by hand. @p game is
/// read for the Enchant an animation gives the Aura (M5c).
QString attachRefusal(const Server_Game *game,
                      const rules::CardScriptLibrary &library,
                      const Server_Card *attacher,
                      const Server_Card *host,
                      bool hostYours,
                      bool *unsure = nullptr,
                      const QStringList &plannedTypes = {},
                      const QStringList &plannedEnchant = {},
                      const QList<Server_Card *> *remembered = nullptr)
{
    const rules::CardFace *face = serverrules::faceOf(library, attacher);
    // The current types, not the printed ones: an animation can turn a creature into an Aura (a Licid). An earlier
    // Animate link of this same resolve has not run yet, so its planned result is passed in.
    const QStringList types =
        plannedTypes.isEmpty() ? serverrules::factsOf(library, attacher, true).types : plannedTypes;
    rules::CardFacts facts = serverrules::factsOf(library, host, hostYours);
    if (remembered) {
        // An Enchant that names what an earlier link remembered (Animate Dead: `Creature.IsRemembered`).
        facts.rememberedKnown = true;
        facts.isRemembered = remembered->contains(const_cast<Server_Card *>(host));
    }
    auto is = [&](const QString &selector) { return rules::ValidSelector::parse(selector).matches(facts); };
    rules::Match match = rules::Match::Unknown;
    if (types.contains(QLatin1String("Equipment")) && !types.contains(QLatin1String("Creature"))) {
        match = is(QStringLiteral("Creature"));
    } else if (types.contains(QLatin1String("Fortification"))) {
        match = is(QStringLiteral("Land"));
    } else if (types.contains(QLatin1String("Aura"))) {
        rules::AttachSpec spec;
        if (face) {
            spec = rules::AttachSpec::parse(*face);
        }
        // M5c: an animated Aura's `Enchant:<selector>` rides on its buff (or the plan of one), and an Animate may
        // take a printed one away: judge the effective list, not the printed keywords.
        spec.enchants.clear();
        for (const QString &keyword : serverrules::effectiveEnchantKeywords(game, attacher, face, plannedEnchant)) {
            rules::AttachSpec::Enchant enchant;
            if (rules::AttachSpec::parseEnchant(keyword, enchant)) {
                spec.enchants.append(enchant);
            }
        }
        if (spec.enchants.size() == 1 && spec.enchants.first().isSupported()) {
            // A player-only Enchant (a Curse) answers No for a permanent host.
            match = spec.enchants.first().matchesCard(facts);
        }
    }
    switch (match) {
        case rules::Match::Yes:
            return {};
        case rules::Match::No:
            return QStringLiteral("%1 can't be attached to %2; attach it by hand").arg(nameOf(attacher), nameOf(host));
        case rules::Match::Unknown:
            break;
    }
    if (unsure) {
        *unsure = true;
    }
    return QStringLiteral("the server can't tell whether %1 can be attached to %2; attach it by hand")
        .arg(nameOf(attacher), nameOf(host));
}

/// KW-PROTECTION: protection from the attaching Aura or Equipment stops it enchanting or equipping the permanent.
QString protectionRefusal(const rules::CardScriptLibrary &library,
                          const Server_Card *host,
                          const Server_Card *attacher,
                          bool *unsure = nullptr)
{
    switch (protectedFrom(library, host, attacher)) {
        case rules::Match::Yes:
            return QStringLiteral("%1 has protection from %2 and can't be enchanted or equipped by it")
                .arg(nameOf(host), nameOf(attacher));
        case rules::Match::Unknown:
            if (unsure) {
                *unsure = true;
            }
            return QStringLiteral("%1 has protection that isn't checked; attach %2 by hand")
                .arg(nameOf(host), nameOf(attacher));
        case rules::Match::No:
            break;
    }
    return {};
}

/// CANTATTACH: why a `Mode$ CantAttach` static on a face-up permanent stops @p attacher becoming attached to @p host,
/// or empty. Each static's ValidCard$ is judged on the attacher and Target$ on the host, both from the static's
/// source (`Self`, `Other`, `EnchantedBy`, `YouCtrl`). A static whose readable parts all hold refuses the attach; one
/// with a part the server can't read (rules::CantAttachStatic::reasons, or an Unknown answer) leaves it to the
/// player unless a part it can read already rules it out.
/// @p enteringFace and @p enterer: @p attacher is about to enter attached, with that face and under that player.
QString cantAttachRefusal(Server_Game *game,
                          const rules::CardScriptLibrary &library,
                          const Server_Card *attacher,
                          const Server_Card *host,
                          bool *unsure = nullptr,
                          const rules::CardFace *enteringFace = nullptr,
                          Server_Player *enterer = nullptr)
{
    if (!game || !attacher || !host) {
        return {};
    }
    auto controllerId = [](const Server_Card *card) {
        return card->getZone() && card->getZone()->getPlayer() ? card->getZone()->getPlayer()->getPlayerId() : -1;
    };
    const int attacherController = enterer ? enterer->getPlayerId() : controllerId(attacher);
    const int hostController = controllerId(host);
    const QList<Server_Player *> players = serverrules::livePlayers(game);
    auto refusalFrom = [&](Server_Player *controller, const Server_Card *card, const rules::CardFace *face) -> QString {
        for (const rules::ScriptAbility &line : face->statics) {
            const rules::CantAttachStatic spec = rules::CantAttachStatic::parse(line);
            if (!spec.present) {
                continue;
            }
            auto judge = [&](bool has, const rules::ValidSelector &selector, const Server_Card *subject,
                             int subjectController) {
                if (!has) {
                    return rules::Match::Yes;
                }
                if (!selector.unsupported.isEmpty()) {
                    return rules::Match::Unknown;
                }
                const rules::CardFacts facts =
                    serverrules::factsOf(library, subject, subjectController == controller->getPlayerId(),
                                         subject == card, card->getParentCard() == subject, card);
                return selector.matches(facts);
            };
            QList<rules::Match> parts = {judge(spec.hasCard, spec.card, attacher, attacherController),
                                         judge(spec.hasTarget, spec.target, host, hostController),
                                         judge(spec.hasCardToTarget, spec.cardToTarget, attacher, attacherController)};
            if (spec.condition.conditional) {
                rules::Match met = rules::Match::Unknown;
                if (spec.condition.reasons.isEmpty()) {
                    rules::BoardView board = serverrules::buildBoard(
                        players, library, controller, card, serverrules::anyTypeChangingStatic(players, library));
                    board.yourTurn = game->getActivePlayer() == controller->getPlayerId();
                    met = spec.condition.evaluate(spec.condition.measure(board, face->svars));
                }
                parts.append(met);
            }
            if (parts.contains(rules::Match::No)) {
                continue; // this static doesn't cover this attach
            }
            if (spec.isSupported() && !parts.contains(rules::Match::Unknown)) {
                return QStringLiteral("%1 can't be attached to %2: %3 forbids it")
                    .arg(nameOf(attacher), nameOf(host), nameOf(card));
            }
            if (unsure) {
                *unsure = true;
            }
            return QStringLiteral("%1 may stop %2 being attached to %3, which the server can't tell; attach it by hand")
                .arg(nameOf(card), nameOf(attacher), nameOf(host));
        }
        return {};
    };
    for (Server_Player *controller : players) {
        for (const Server_Card *card : serverrules::permanentsOf(controller)) {
            const rules::CardFace *face =
                (card->getFaceDown() || !serverrules::exists(card)) ? nullptr : serverrules::faceOf(library, card);
            if (!face) {
                continue;
            }
            if (const QString reason = refusalFrom(controller, card, face); !reason.isEmpty()) {
                return reason;
            }
        }
    }
    // A card that enters attached is not on the battlefield yet, but its own limit already counts (Konda's Banner).
    return enteringFace && enterer ? refusalFrom(enterer, attacher, enteringFace) : QString();
}

/// TOKEN-TAIL: `DB$ Attach` after a `RememberTokens$` Token link. The token does not exist while the chain is planned,
/// so the step finds it when it runs: the one token the nearest earlier CreateTokens step of this resolve made. Either
/// the fixed permanent goes onto the token (`Defined$ Remembered`, the Equipment or Aura is `Object$`) or the token
/// goes onto the fixed permanent (`Object$ Remembered`). Anything but exactly one token on the battlefield, or an
/// attach the rules forbid, does nothing. The attach itself is an EquipEffect, so its undo is the equip undo.
class TokenLaterAttachEffect : public PlannedEffect
{
public:
    TokenLaterAttachEffect(Server_Game *_game,
                           const rules::CardScriptLibrary *_library,
                           Server_Card *_fixed,
                           Server_Player *_fixedController,
                           bool _fixedIsHost)
        : game(_game), library(_library), fixed(_fixed), fixedController(_fixedController), fixedIsHost(_fixedIsHost)
    {
    }

    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &undoSteps) override
    {
        const ResolveUndoStep *made = nullptr;
        for (int i = undoSteps.size() - 1; i >= 0 && !made; --i) {
            if (undoSteps.at(i).kind == ResolveUndoStep::CreateTokens) {
                made = &undoSteps.at(i);
            }
        }
        if (!made || made->createdTokenIds.size() != 1) {
            return;
        }
        Server_Player *tokenOwner = findLivePlayer(game, made->playerId);
        Server_CardZone *tokenTable = tokenOwner ? tokenOwner->getZones().value(ZoneNames::TABLE) : nullptr;
        Server_Card *token = tokenTable ? tokenTable->getCard(made->createdTokenIds.first()) : nullptr;
        Server_CardZone *fixedZone = fixed->getZone();
        if (!token || !fixedZone || fixedZone->getName() != QLatin1String(ZoneNames::TABLE) || !fixedController ||
            fixedZone != fixedController->getZones().value(ZoneNames::TABLE) || token == fixed) {
            return;
        }
        Server_Card *host = fixedIsHost ? fixed : token;
        Server_Card *attacher = fixedIsHost ? token : fixed;
        if (host->getParentCard() || attacher->getFaceDown() || host->getFaceDown()) {
            return;
        }
        const bool hostYours = fixedController == tokenOwner;
        if (!attachRefusal(game, *library, attacher, host, hostYours).isEmpty() ||
            !protectionRefusal(*library, host, attacher).isEmpty() ||
            !cantAttachRefusal(game, *library, attacher, host).isEmpty()) {
            return;
        }
        EquipEffect(fixedIsHost ? tokenOwner : fixedController, attacher, host,
                    fixedIsHost ? fixedController : tokenOwner)
            .execute(ges, undoSteps);
    }

private:
    Server_Game *game;
    const rules::CardScriptLibrary *library;
    Server_Card *fixed;
    Server_Player *fixedController;
    bool fixedIsHost;
};

class AttachHandler : public EffectHandler
{
public:
    QString family() const override
    {
        return kFamily;
    }

    QStringList apis() const override
    {
        return {QStringLiteral("Attach"), QStringLiteral("Unattach")};
    }

    /// KW-RECONFIGURE / UNATTACH-DEFINED: `AB$ Unattach | Defined$ Self` detaches the source permanent; a `DB$`
    /// step also detaches the cards `Defined$` names (an Aura's host, a card an earlier link chose). Changes
    /// nothing while planning.
    static QString planUnattach(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &out)
    {
        const QString defined = link.param(QStringLiteral("Defined")).trimmed();
        if (!defined.isEmpty() && defined != QLatin1String("Self")) {
            QList<EffectTarget> cards;
            if (const QString reason =
                    definedresolver::resolveCards(rules::DefinedSpec::parse(defined), ctx, ZoneNames::TABLE, cards);
                !reason.isEmpty()) {
                gaplog::noteResolveGap(ctx.game, QStringLiteral("refused:resolve"), nameOf(ctx.spell), {},
                                       QStringLiteral("Unattach"), reason, QStringLiteral("resolve"));
                return reason;
            }
            for (const EffectTarget &each : cards) {
                Server_Card *card = each.card;
                Server_Player *holder = each.controller;
                if (!card || !holder || !card->getParentCard()) {
                    continue; // not attached to a card: nothing to detach
                }
                if (card->getFaceDown() || card->getDestroyOnZoneChange()) {
                    const QString reason = QStringLiteral("a copy or face-down permanent is unattached by hand");
                    gaplog::noteResolveGap(ctx.game, QStringLiteral("refused:resolve"), nameOf(card), {},
                                           QStringLiteral("Unattach"), reason, QStringLiteral("resolve"));
                    return reason;
                }
                out.effects.append(std::make_shared<UnattachEffect>(holder, card));
            }
            return {};
        }
        Server_Card *source = ctx.sourcePermanent;
        QString reason;
        if (!source || !source->getZone() || source->getZone()->getName() != QLatin1String(ZoneNames::TABLE) ||
            source->getZone()->getPlayer() != ctx.caster) {
            reason = QStringLiteral("only a permanent you control can be unattached by the server");
        } else if (source->getFaceDown() || source->getDestroyOnZoneChange()) {
            reason = QStringLiteral("a copy or face-down permanent is unattached by hand");
        }
        if (!reason.isEmpty()) {
            gaplog::noteResolveGap(ctx.game, QStringLiteral("refused:resolve"), source ? nameOf(source) : QString(), {},
                                   QStringLiteral("Unattach"), reason, QStringLiteral("resolve"));
            return reason;
        }
        out.effects.append(std::make_shared<UnattachEffect>(ctx.caster, source));
        return {};
    }

    /// The one card `Defined$` names as the host. @p none is set when it names nothing (the step does nothing).
    static QString resolveDefinedHost(const rules::ScriptAbility &link,
                                      const EffectPlanContext &ctx,
                                      Server_Card *&host,
                                      Server_Player *&hostController,
                                      bool &none)
    {
        QList<Server_Card *> hosts;
        // ATTACH-UNTARGETED: no `Defined$` (and no target): the host is the source permanent.
        if (!link.has(QStringLiteral("Defined"))) {
            if (link.has(QStringLiteral("ValidTgts")) || ctx.targeted) {
                return QStringLiteral(
                    "this attach names no host; attach by hand"); // a targeted step's host is its target
            }
            Server_Card *source = ctx.sourcePermanent;
            Server_CardZone *sourceZone = source ? source->getZone() : nullptr;
            if (!sourceZone || sourceZone->getName() != QLatin1String(ZoneNames::TABLE)) {
                return QStringLiteral("this attaches to the source permanent, which is not on the battlefield; "
                                      "attach by hand");
            }
            host = source;
            hostController = qobject_cast<Server_Player *>(sourceZone->getPlayer());
            if (ctx.isLeaving && ctx.isLeaving(host)) {
                return QStringLiteral("%1 is leaving the battlefield; attach by hand").arg(nameOf(host));
            }
            return {};
        }
        const rules::DefinedSpec spec = rules::DefinedSpec::parse(link.param(QStringLiteral("Defined")));
        if (spec.kind == rules::DefinedSpec::Remembered && ctx.remembered && ctx.remembered->produced &&
            ctx.remembered->pendingTokenGroups.isEmpty()) {
            hosts = ctx.remembered->cards; // possibly still on their way to the battlefield
        } else {
            QList<EffectTarget> found;
            if (const QString reason = definedresolver::resolveCards(spec, ctx, ZoneNames::TABLE, found);
                !reason.isEmpty()) {
                return reason;
            }
            for (const EffectTarget &each : found) {
                hosts.append(each.card);
                hostController = each.controller;
            }
        }
        if (hosts.isEmpty()) {
            none = true; // nothing to attach to: the step does nothing
            return {};
        }
        if (hosts.size() > 1) {
            return QStringLiteral("this names more than one permanent to attach to; attach it by hand");
        }
        host = hosts.first();
        if (ctx.isLeaving && ctx.isLeaving(host)) {
            return QStringLiteral("%1 is leaving the battlefield; attach by hand").arg(nameOf(host));
        }
        return {};
    }

    /// The objects: Object$ (default the source permanent). With a target of its own, `ParentTarget` is the
    /// earlier link's target.
    static QString resolveObjects(const rules::ScriptAbility &link,
                                  const EffectPlanContext &ctx,
                                  bool targetIsObject,
                                  QList<EffectTarget> &objects)
    {
        const QString objectForm = link.param(QStringLiteral("Object"), QStringLiteral("Self")).trimmed();
        if (targetIsObject) {
            objects.append({nullptr, ctx.targetCard, ctx.targetController});
        } else if (ctx.targeted && objectForm == QLatin1String("ParentTarget")) {
            if (!ctx.parentTargetCard || !ctx.parentTargetController ||
                ctx.parentTargetCard->getZone() != ctx.parentTargetController->getZones().value(ZoneNames::TABLE)) {
                return QStringLiteral("this needs the permanent an earlier link targeted; attach it by hand");
            }
            objects.append({nullptr, ctx.parentTargetCard, ctx.parentTargetController});
        } else if (const QString reason = definedresolver::resolveCards(rules::DefinedSpec::parse(objectForm), ctx,
                                                                        ZoneNames::TABLE, objects);
                   !reason.isEmpty()) {
            return reason;
        }
        return {};
    }

    /// Why @p attacher can't go onto @p host, or empty: the type rule, protection and CantAttach statics. @p unsure
    /// is set when the reason is that the server can't tell, not a rule that forbids the attach.
    static QString attachBlocked(const EffectPlanContext &ctx,
                                 const Server_Card *attacher,
                                 const Server_Card *host,
                                 bool hostYours,
                                 bool &unsure)
    {
        unsure = false;
        if (const QString reason =
                attachRefusal(ctx.game, *ctx.library, attacher, host, hostYours, &unsure, plannedTypesOf(ctx, attacher),
                              plannedEnchantOf(ctx, attacher),
                              ctx.remembered && ctx.remembered->produced ? &ctx.remembered->cards : nullptr);
            !reason.isEmpty()) {
            return reason;
        }
        if (const QString protection = protectionRefusal(*ctx.library, host, attacher, &unsure);
            !protection.isEmpty()) {
            return protection;
        }
        return cantAttachRefusal(ctx.game, *ctx.library, attacher, host, &unsure);
    }

    /// ATTACH-REMEMBER: `RememberAttached$ True` remembers the attached permanent for the later links of this resolve.
    static bool remembersAttached(const rules::ScriptAbility &link, const EffectPlanContext &ctx)
    {
        return ctx.remembered && link.param(QStringLiteral("RememberAttached")).trimmed() == QLatin1String("True");
    }

    static void rememberAttached(const EffectPlanContext &ctx, Server_Card *attached)
    {
        if (!ctx.remembered->cards.contains(attached)) {
            ctx.remembered->cards.append(attached);
        }
    }

    /// ATTACH-PLAYER: the players a `Defined$` host form names, for an Aura that enchants a player. @p shape says the
    /// value is a player form at all (so the card reader is not consulted); @p out is what it resolved to.
    static QString resolvePlayerHosts(const rules::ScriptAbility &link,
                                      const EffectPlanContext &ctx,
                                      QList<Server_Player *> &out,
                                      bool &shape)
    {
        shape = false;
        QString value;
        if (link.has(QStringLiteral("Defined"))) {
            const QString defined = link.param(QStringLiteral("Defined")).trimmed();
            if (defined == QLatin1String("Targeted")) {
                // A player target: the host is that player (a card target stays with the card reader).
                if (ctx.targetPlayer && !ctx.targetCard) {
                    shape = true;
                    out.append(ctx.targetPlayer);
                }
                return {};
            }
            if (rules::DefinedSpec::parse(defined).isSupported()) {
                return {}; // a card form
            }
            if (rules::PlayerSpec::parse(defined).kind == rules::PlayerSpec::Kind::Unsupported) {
                return {};
            }
            shape = true;
            value = defined;
        }
        if (!shape) {
            return {};
        }
        return definedresolver::resolvePlayers(rules::PlayerSpec::parse(value), ctx, out);
    }

    /// ATTACH-PLAYER: `PlayerChoices$` picks the player an Aura (a Curse) is attached to. One legal player is taken
    /// without asking; a candidate set the server can't judge refuses the step.
    QString planPlayerChoice(const rules::ScriptAbility &link,
                             const EffectPlanContext &ctx,
                             bool targetIsObject,
                             EffectPlan &out) const
    {
        // ATTACH-CHOOSER: the picking player (Kudzu's TriggeredCardController), else the caster.
        Server_Player *chooser = ctx.caster;
        bool chooserPending = false;
        if (const QString reason = effecthandlers::chooserOrAsk(link, ctx, ctx.caster, chooser, chooserPending);
            !reason.isEmpty()) {
            return reason;
        }
        if (chooserPending) {
            return {}; // asked: the resolver reports the question
        }
        if (!ctx.library) {
            return QStringLiteral("the server has no card scripts; attach it by hand");
        }
        QList<EffectTarget> objects;
        if (const QString reason = resolveObjects(link, ctx, targetIsObject, objects); !reason.isEmpty()) {
            return reason;
        }
        if (objects.size() != 1 || !objects.first().card) {
            return objects.isEmpty() ? QString() : QStringLiteral("this attaches several permanents; attach by hand");
        }
        Server_Card *attacher = objects.first().card;
        if (attacher->getFaceDown() || attacher->isOfferedTrigger()) {
            return QStringLiteral("a face-down permanent is attached by hand");
        }
        // As it transforms, it is judged by the face it turns to: the turn itself has not run yet.
        const rules::CardFace *face = ctx.turningTo && attacher == ctx.sourcePermanent
                                          ? ctx.turningTo
                                          : serverrules::faceOf(*ctx.library, attacher);
        const rules::AttachSpec spec = face ? rules::AttachSpec::parse(*face) : rules::AttachSpec();
        if (spec.enchants.size() != 1 || !spec.enchants.first().playerTarget) {
            return QStringLiteral("%1 can't be attached to a player; attach it by hand").arg(nameOf(attacher));
        }
        const rules::AttachSpec::Enchant &enchant = spec.enchants.first();
        const int attacherController =
            objects.first().controller ? objects.first().controller->getPlayerId() : ctx.caster->getPlayerId();
        QList<Server_Player *> candidates;
        const rules::PlayerSpec who = rules::PlayerSpec::parse(link.param(QStringLiteral("PlayerChoices")));
        if (const QString reason = definedresolver::resolvePlayers(who, ctx, candidates); !reason.isEmpty()) {
            return reason;
        }
        candidates.removeIf(
            [&](Server_Player *p) { return !enchant.allowsPlayer(p->getPlayerId(), attacherController); });
        if (candidates.isEmpty()) {
            return {}; // nothing legal to choose: the step does nothing
        }
        Server_Player *host = candidates.size() == 1 ? candidates.first() : nullptr;
        if (!host) {
            PromptSpec prompt;
            prompt.kind = PromptSpec::PickPlayer;
            prompt.responderId = chooser ? chooser->getPlayerId() : ctx.caster->getPlayerId();
            prompt.min = 1;
            prompt.max = 1;
            prompt.text = link.has(QStringLiteral("ChoiceTitle")) ? link.param(QStringLiteral("ChoiceTitle"))
                                                                  : QStringLiteral("Choose a player to attach to");
            for (Server_Player *p : candidates) {
                prompt.options.append({QStringLiteral("p%1").arg(p->getPlayerId()),
                                       QString::fromStdString(p->getUserInfo()->name()), p->getPlayerId()});
            }
            QStringList keys;
            if (!ctx.ask || !ctx.ask(prompt, keys)) {
                return {}; // asked: the resolver reports the question
            }
            for (Server_Player *p : candidates) {
                if (keys.first() == QStringLiteral("p%1").arg(p->getPlayerId())) {
                    host = p;
                }
            }
            if (!host) {
                return QStringLiteral("the chosen player is no longer there; attach it by hand");
            }
        }
        out.effects.append(std::make_shared<AttachToPlayerStepEffect>(QList<Server_Card *>{attacher}, host));
        return {};
    }

    /// ATTACH-CHOICES: every Aura `Object$` names on the target moves to one chosen permanent with the target's
    /// controller. An Aura that can't enchant the chosen permanent stays where it is (CR 701.3b); a permanent none
    /// of them can enchant is not offered.
    QString planMoveAllChoice(const rules::ScriptAbility &link,
                              const EffectPlanContext &ctx,
                              const Server_Player *chooser,
                              const QString &choices,
                              EffectPlan &out) const
    {
        const rules::ValidSelector selector = rules::ValidSelector::parse(choices);
        if (!ctx.library || !selector.unsupported.isEmpty()) {
            return QStringLiteral("Choices$ %1 is not resolved by the server yet").arg(choices);
        }
        Server_Player *side = ctx.targetController;
        Server_CardZone *table = side ? side->getZones().value(ZoneNames::TABLE) : nullptr;
        if (!ctx.targetCard || !table || ctx.targetCard->getZone() != table) {
            return QStringLiteral("this ability needs a permanent as its target");
        }
        // `Object$ Valid Aura.AttachedTo Targeted`, the only object form the support check lets through here: the
        // Auras on the target, whoever controls them.
        const rules::ValidSelector aura = rules::ValidSelector::parse(QStringLiteral("Aura"));
        QList<EffectTarget> objects;
        for (Server_Card *card : ctx.targetCard->getAttachedCards()) {
            auto *owner = qobject_cast<Server_Player *>(card->getZone() ? card->getZone()->getPlayer() : nullptr);
            if (!owner || card->getFaceDown()) {
                return QStringLiteral("something face down is attached to it; attach by hand");
            }
            const rules::Match match = aura.matches(serverrules::factsOf(
                *ctx.library, card, owner == ctx.caster, ctx.sourcePermanent && card == ctx.sourcePermanent, false));
            if (match == rules::Match::Unknown) {
                return QStringLiteral("can't tell whether %1 is an Aura; attach by hand").arg(nameOf(card));
            }
            if (match == rules::Match::Yes) {
                EffectTarget object;
                object.card = card;
                object.controller = owner;
                objects.append(object);
            }
        }
        if (objects.isEmpty()) {
            return {}; // no Auras on it: nothing moves
        }
        PromptSpec prompt;
        prompt.kind = PromptSpec::PickCards;
        prompt.responderId = chooser ? chooser->getPlayerId() : ctx.caster->getPlayerId();
        prompt.min = 1;
        prompt.max = 1;
        prompt.text = QStringLiteral("Choose a permanent to move the Auras to");
        QHash<QString, Server_Card *> hosts;
        QHash<QString, QList<EffectTarget>> movers;
        for (Server_Card *card : table->getCards()) {
            if (!serverrules::exists(card) || card == ctx.targetCard || card->getParentCard() ||
                card->isOfferedTrigger() || card->getFaceDown() || (ctx.isLeaving && ctx.isLeaving(card))) {
                continue;
            }
            const rules::Match match = selector.matches(serverrules::factsOf(
                *ctx.library, card, side == ctx.caster, ctx.sourcePermanent && card == ctx.sourcePermanent, false));
            if (match == rules::Match::Unknown) {
                return QStringLiteral("can't tell whether %1 is %2; attach it by hand").arg(nameOf(card), choices);
            }
            if (match != rules::Match::Yes) {
                continue;
            }
            QList<EffectTarget> legal;
            for (const EffectTarget &object : objects) {
                bool unsure = false;
                // "You" in an Aura's Enchant line is the Aura's controller, not the player resolving this.
                const QString blocked = attachBlocked(ctx, object.card, card, side == object.controller, unsure);
                if (unsure) {
                    return blocked;
                }
                if (blocked.isEmpty() && object.card != card) {
                    legal.append(object);
                }
            }
            if (legal.isEmpty()) {
                continue;
            }
            PromptOption o;
            o.key = QStringLiteral("c%1:%2").arg(side->getPlayerId()).arg(card->getId());
            o.label = nameOf(card);
            o.playerId = side->getPlayerId();
            o.zoneName = ZoneNames::TABLE;
            o.cardId = card->getId();
            prompt.options.append(o);
            hosts.insert(o.key, card);
            movers.insert(o.key, legal);
        }
        if (prompt.options.size() > kMaxChoices) {
            return QStringLiteral("too many permanents to choose from; attach by hand");
        }
        if (prompt.options.isEmpty()) {
            return {}; // nothing legal to choose: the Auras stay
        }
        QString chosenKey = prompt.options.first().key;
        if (prompt.options.size() > 1) {
            QStringList keys;
            if (!ctx.ask || !ctx.ask(prompt, keys)) {
                return {}; // asked: the resolver reports the question
            }
            chosenKey = keys.first();
        }
        Server_Card *host = hosts.value(chosenKey);
        if (!host) {
            return QStringLiteral("the chosen permanent is no longer there; attach it by hand");
        }
        for (const EffectTarget &object : movers.value(chosenKey)) {
            bool paused = false;
            if (const QString reason = appendEquip(
                    ctx, out, std::make_shared<EquipEffect>(object.controller, object.card, host, side), &paused);
                !reason.isEmpty()) {
                return reason;
            }
            if (paused) {
                return {}; // asked: the resolver reports the question; later Equipment wait for the replan
            }
            if (remembersAttached(link, ctx)) {
                rememberAttached(ctx, object.card);
            }
        }
        return {};
    }

    /// ATTACH-CHOICES: `Choices$` makes the caster pick a card from a valid selector (PickCards; `Optional$ True` is
    /// the resolver's yes/no question before it). With `Object$` (default Self) the choice is the host; with only
    /// `Defined$` the host is fixed and the choice is the Aura or Equipment. `Move$ True` skips the object's current
    /// host. A candidate the server can't judge (attach rule, protection, CantAttach) refuses the step instead of being
    /// left out.
    QString planChoice(const rules::ScriptAbility &link,
                       const EffectPlanContext &ctx,
                       bool targetIsObject,
                       EffectPlan &out) const
    {
        // ATTACH-CHOOSER: the picking player (Kudzu's TriggeredCardController), else the caster.
        Server_Player *chooser = ctx.caster;
        bool chooserPending = false;
        if (const QString reason = effecthandlers::chooserOrAsk(link, ctx, ctx.caster, chooser, chooserPending);
            !reason.isEmpty()) {
            return reason;
        }
        if (chooserPending) {
            return {}; // asked: the resolver reports the question
        }
        const QString valid = link.param(QStringLiteral("Choices"));
        static const QString kSharesControllerWithTarget = QStringLiteral(".sharesControllerWith Targeted");
        if (valid.endsWith(kSharesControllerWithTarget)) {
            return planMoveAllChoice(link, ctx, chooser, valid.chopped(kSharesControllerWithTarget.size()), out);
        }
        // ATTACH-CHOICES: `Choices$ <sel>.sharesControllerWith AttachedBy Targeted` (Simic Guildmage) is the plain
        // selector plus "same controller as the card the target is attached to": the reference is judged here, from
        // the fixed card's host, not by ValidSelector (which has no facts for it).
        static const QString kSharesControllerWithHost = QStringLiteral(".sharesControllerWith AttachedBy Targeted");
        QString choicesText = valid;
        const bool sharesControllerWithHost = choicesText.endsWith(kSharesControllerWithHost);
        if (sharesControllerWithHost) {
            choicesText.chop(kSharesControllerWithHost.size());
        }
        // ATTACH-CHOICES: `<sel>.sharesCardTypeWith AttachedBy Targeted.<Type>` alternatives (Enchantment Alteration):
        // a candidate counts when it matches an alternative's selector and the card the Aura is attached to has that
        // alternative's type. Judged below from the fixed card's host.
        const QList<rules::SharesTypeWithHostChoice> sameTypeAsHost = rules::parseSharesTypeWithHostChoices(valid);
        QList<rules::ValidSelector> altSelectors;
        for (const rules::SharesTypeWithHostChoice &alt : sameTypeAsHost) {
            altSelectors.append(rules::ValidSelector::parse(alt.selector));
        }
        const rules::ValidSelector selector =
            sameTypeAsHost.isEmpty() ? rules::ValidSelector::parse(choicesText) : rules::ValidSelector();
        bool selectorsOk = ctx.library && selector.unsupported.isEmpty();
        for (const rules::ValidSelector &alt : altSelectors) {
            selectorsOk = selectorsOk && alt.unsupported.isEmpty();
        }
        if (!selectorsOk || (!sameTypeAsHost.isEmpty() && link.has(QStringLiteral("Defined")))) {
            return QStringLiteral("Choices$ %1 is not resolved by the server yet").arg(valid);
        }
        const bool pickAttacher = !link.has(QStringLiteral("Object")) && link.has(QStringLiteral("Defined"));
        const bool moving =
            link.param(QStringLiteral("Move")).trimmed().compare(QLatin1String("True"), Qt::CaseInsensitive) == 0;

        Server_Card *fixed = nullptr; // the host (pickAttacher) or the attached card
        Server_Player *fixedController = nullptr;
        if (pickAttacher) {
            bool none = false;
            if (const QString reason = resolveDefinedHost(link, ctx, fixed, fixedController, none);
                !reason.isEmpty() || none) {
                return reason;
            }
            if (fixed->isOfferedTrigger() || fixed->getFaceDown() || fixed->getParentCard()) {
                return QStringLiteral("%1 can't be attached to by the server; attach it by hand").arg(nameOf(fixed));
            }
        } else {
            QList<EffectTarget> objects;
            if (const QString reason = resolveObjects(link, ctx, targetIsObject, objects); !reason.isEmpty()) {
                return reason;
            }
            if (objects.size() != 1 || !objects.first().card) {
                return objects.isEmpty() ? QString()
                                         : QStringLiteral("this attaches several permanents; attach by hand");
            }
            fixed = objects.first().card;
            fixedController = objects.first().controller;
            if (fixed->getFaceDown() || fixed->isOfferedTrigger()) {
                return QStringLiteral("a face-down permanent is attached by hand");
            }
        }

        struct Candidate
        {
            Server_Card *card;
            Server_Player *controller;
        };
        QStringList hostTypes; // the types of the card the Aura is attached to (sameTypeAsHost)
        if (!sameTypeAsHost.isEmpty()) {
            const Server_Card *auraHost = fixed->getParentCard();
            if (!auraHost) {
                return QStringLiteral("%1 isn't attached to anything; attach it by hand").arg(nameOf(fixed));
            }
            const rules::CardFacts hostFacts = serverrules::factsOf(*ctx.library, auraHost, true, false, false);
            if (!hostFacts.typesKnown || hostFacts.typesMutable) {
                return QStringLiteral("can't tell the types of %1; attach it by hand").arg(nameOf(auraHost));
            }
            hostTypes = hostFacts.types;
        }
        QMap<QString, Candidate> byKey;
        PromptSpec prompt;
        prompt.kind = PromptSpec::PickCards;
        prompt.responderId = chooser ? chooser->getPlayerId() : ctx.caster->getPlayerId();
        prompt.min = 1; // `Optional$ True` is the resolver's own yes/no question, asked before this pick
        prompt.max = 1;
        prompt.text = link.has(QStringLiteral("ChoiceTitle")) ? link.param(QStringLiteral("ChoiceTitle"))
                                                              : QStringLiteral("Choose a permanent to attach");
        for (Server_Player *p : ctx.players) {
            for (Server_Card *card : serverrules::permanentsOf(p)) {
                if (card == fixed || (ctx.isLeaving && ctx.isLeaving(card)) || card->isOfferedTrigger() ||
                    card->getFaceDown()) {
                    continue;
                }
                if (sharesControllerWithHost) {
                    // ATTACH-CHOICES: only a permanent the controller of the Aura's host controls.
                    const Server_Card *host = fixed->getParentCard();
                    Server_Player *hostController =
                        host && host->getZone() ? qobject_cast<Server_Player *>(host->getZone()->getPlayer()) : nullptr;
                    if (!hostController || p != hostController) {
                        continue;
                    }
                }
                rules::CardFacts candidateFacts = serverrules::factsOf(
                    *ctx.library, card, p == ctx.caster, ctx.sourcePermanent && card == ctx.sourcePermanent,
                    ctx.sourcePermanent && ctx.sourcePermanent->getParentCard() == card);
                candidateFacts.rememberedKnown =
                    ctx.remembered && ctx.remembered->produced && ctx.remembered->pendingTokenGroups.isEmpty();
                candidateFacts.isRemembered = candidateFacts.rememberedKnown && ctx.remembered->cards.contains(card);
                rules::Match m = rules::Match::No;
                if (sameTypeAsHost.isEmpty()) {
                    m = selector.matches(candidateFacts);
                } else {
                    for (int i = 0; i < sameTypeAsHost.size() && m != rules::Match::Yes; ++i) {
                        if (!hostTypes.contains(sameTypeAsHost[i].hostType)) {
                            continue;
                        }
                        const rules::Match one = altSelectors[i].matches(candidateFacts);
                        if (one == rules::Match::Yes || (one == rules::Match::Unknown && m == rules::Match::No)) {
                            m = one;
                        }
                    }
                }
                if (m == rules::Match::Unknown) {
                    return QStringLiteral("can't tell whether %1 is %2; attach it by hand").arg(nameOf(card), valid);
                }
                if (m != rules::Match::Yes) {
                    continue;
                }
                QString blocked;
                bool unsure = false;
                if (pickAttacher) {
                    const bool hostYours = fixedController
                                               ? fixedController == ctx.caster
                                               : fixed->getZone() && fixed->getZone()->getPlayer() == ctx.caster;
                    if (card->getParentCard() == fixed) {
                        continue; // already attached there
                    }
                    blocked = attachBlocked(ctx, card, fixed, hostYours, unsure);
                } else {
                    // The host can't itself be attached to something; Move$ skips the host it is on now.
                    if (card->getParentCard() || (moving && card == fixed->getParentCard())) {
                        continue;
                    }
                    blocked = attachBlocked(ctx, fixed, card, p == ctx.caster, unsure);
                }
                if (unsure) {
                    // Leaving it out could hide the choice the player wants, or auto-take the only other one.
                    return blocked;
                }
                if (!blocked.isEmpty()) {
                    continue; // not a legal choice
                }
                PromptOption o;
                o.key = QStringLiteral("c%1:%2").arg(p->getPlayerId()).arg(card->getId());
                o.label = nameOf(card);
                o.playerId = p->getPlayerId();
                o.zoneName = ZoneNames::TABLE;
                o.cardId = card->getId();
                prompt.options.append(o);
                byKey.insert(o.key, {card, p});
            }
        }
        if (prompt.options.size() > kMaxChoices) {
            return QStringLiteral("too many permanents to choose from; attach by hand");
        }
        if (prompt.options.isEmpty()) {
            return {}; // nothing legal to choose: the step does nothing
        }
        // A deferred RepeatEach pass skips expandLink, so its `Optional$ True` was not asked yet; ask now that a legal
        // choice exists (no pointless question when nothing can be attached).
        if (link.has(QStringLiteral("OptionalChoiceUnasked"))) {
            PromptSpec may;
            may.kind = PromptSpec::Confirm;
            may.responderId = chooser ? chooser->getPlayerId() : ctx.caster->getPlayerId();
            const QString desc = link.param(QStringLiteral("SpellDescription")).trimmed();
            may.text = QStringLiteral("Do you want to %1?").arg(desc.isEmpty() ? QStringLiteral("attach") : desc);
            may.options = {{QStringLiteral("yes"), QStringLiteral("Yes")},
                           {QStringLiteral("no"), QStringLiteral("No")}};
            QStringList mayKeys;
            if (!ctx.ask || !ctx.ask(may, mayKeys)) {
                return {}; // asked: the resolver reports the question
            }
            if (mayKeys.value(0) != QLatin1String("yes")) {
                return {}; // declined: nothing attached, nothing remembered
            }
        }
        QString chosenKey;
        if (prompt.options.size() == 1) {
            chosenKey = prompt.options.first().key;
        } else {
            QStringList keys;
            if (!ctx.ask || !ctx.ask(prompt, keys)) {
                return {}; // asked: the resolver reports the question
            }
            chosenKey = keys.first();
        }
        const Candidate chosen = byKey.value(chosenKey);
        if (!chosen.card) {
            return QStringLiteral("the chosen permanent is no longer there; attach it by hand");
        }
        if (pickAttacher) {
            if (const QString reason = appendEquip(
                    ctx, out, std::make_shared<EquipEffect>(chosen.controller, chosen.card, fixed, fixedController));
                !reason.isEmpty()) {
                return reason;
            }
            if (remembersAttached(link, ctx) && chosen.card->getParentCard() != fixed) {
                rememberAttached(ctx, chosen.card);
            }
        } else {
            auto attach = std::make_shared<EquipEffect>(fixedController, fixed, chosen.card, chosen.controller);
            if (link.param(QStringLiteral("Object")).trimmed() == QLatin1String("ParentTarget")) {
                attach->followSource();
            }
            if (const QString reason = appendEquip(ctx, out, attach); !reason.isEmpty()) {
                return reason;
            }
            if (remembersAttached(link, ctx) && fixed->getParentCard() != chosen.card &&
                !(ctx.isLeaving && ctx.isLeaving(fixed))) {
                rememberAttached(ctx, fixed);
            }
        }
        return {};
    }

    /// ATTACH-NONSPELL: a `DB$ Attach` step. Plans one attach per object; changes nothing.
    QString planStep(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &out) const
    {
        if (remembersAttached(link, ctx)) {
            ctx.remembered->produced = true; // even when nothing ends up attached, the remembering is known (empty)
            if (!ctx.remembered->pendingTokenGroups.isEmpty()) {
                return QStringLiteral("this remembers an attach while tokens are pending; attach by hand");
            }
        }
        // TOKEN-TAIL: attaches the token an earlier `RememberTokens$` Token link of this resolve makes.
        const bool tokenIsHost = link.param(QStringLiteral("Defined")).trimmed() == QLatin1String("Remembered");
        const bool tokenIsObject = link.param(QStringLiteral("Object")).trimmed() == QLatin1String("Remembered");
        if (ctx.remembered && !ctx.remembered->pendingTokenGroups.isEmpty() && (tokenIsHost || tokenIsObject)) {
            if (ctx.remembered->pendingTokenGroups.size() != 1 || !ctx.remembered->cards.isEmpty() ||
                tokenIsHost == tokenIsObject || link.has(QStringLiteral("ValidTgts")) ||
                link.has(QStringLiteral("Choices"))) {
                return QStringLiteral("this attaches tokens made earlier in this resolve; attach by hand");
            }
            QList<EffectTarget> fixedCards;
            if (tokenIsHost) {
                if (const QString reason = resolveObjects(link, ctx, false, fixedCards); !reason.isEmpty()) {
                    return reason;
                }
            } else {
                Server_Card *host = nullptr;
                Server_Player *hostController = nullptr;
                bool none = false;
                if (const QString reason = resolveDefinedHost(link, ctx, host, hostController, none);
                    !reason.isEmpty() || none) {
                    return reason;
                }
                fixedCards.append({nullptr, host, hostController});
            }
            if (fixedCards.size() != 1 || !fixedCards.first().card || !fixedCards.first().controller) {
                return QStringLiteral("this attaches several permanents; attach by hand");
            }
            // t8-411: this step attaches without `appendEquip`, so an Equipment whose attach asks for a colour
            // (Sanctuary Blade) would be attached with no choice: attach it by hand.
            if (tokenIsHost && ctx.library) {
                const rules::CardFace *fixedFace = serverrules::faceOf(*ctx.library, fixedCards.first().card);
                if (fixedFace && !rules::ReplacementSpec::attachedChooseSvars(*fixedFace).isEmpty()) {
                    return QStringLiteral("%1 asks for a choice as it becomes attached; attach it by hand")
                        .arg(nameOf(fixedCards.first().card));
                }
            }
            out.effects.append(std::make_shared<TokenLaterAttachEffect>(ctx.game, ctx.library, fixedCards.first().card,
                                                                        fixedCards.first().controller, !tokenIsHost));
            return {};
        }
        // ATTACH-PARAMS: `TargetMin$ 0` is "up to one target": with none chosen the step does nothing. `Object$
        // Targeted` makes the target the attached card and `Defined$` names the host.
        const bool hasTargetClause = link.has(QStringLiteral("ValidTgts"));
        if (hasTargetClause && !ctx.targetCard &&
            link.param(QStringLiteral("TargetMin")).trimmed() == QLatin1String("0")) {
            return {};
        }
        const QString objectParam = link.param(QStringLiteral("Object")).trimmed();
        const bool targetIsObject = hasTargetClause && (objectParam == QLatin1String("Targeted") ||
                                                        objectParam == QLatin1String("ThisTargetedCard"));
        if (targetIsObject && (!ctx.targetCard || !ctx.targetController ||
                               ctx.targetCard->getZone() != ctx.targetController->getZones().value(ZoneNames::TABLE))) {
            return QStringLiteral("this ability needs a permanent as its target");
        }

        if (link.has(QStringLiteral("PlayerChoices"))) {
            return planPlayerChoice(link, ctx, targetIsObject, out);
        }
        if (link.has(QStringLiteral("Choices"))) {
            return planChoice(link, ctx, targetIsObject, out);
        }
        // ATTACH-PLAYER: the host may be a player (a Curse) rather than a permanent.
        QList<Server_Player *> playerHosts;
        bool playerHostShape = false;
        if (const QString reason = resolvePlayerHosts(link, ctx, playerHosts, playerHostShape); !reason.isEmpty()) {
            return reason;
        }
        if (playerHostShape) {
            if (playerHosts.size() > 1) {
                return QStringLiteral("this names more than one player to attach to; attach it by hand");
            }
            if (playerHosts.isEmpty()) {
                return {}; // the named player left: nothing to attach to
            }
            Server_Player *playerHost = playerHosts.first();
            QList<EffectTarget> objects;
            if (const QString reason = resolveObjects(link, ctx, targetIsObject, objects); !reason.isEmpty()) {
                return reason;
            }
            for (const EffectTarget &object : objects) {
                Server_Card *card = object.card;
                if (!card) {
                    return QStringLiteral("only a card can be attached to a player; attach it by hand");
                }
                if (card->getFaceDown() || card->isOfferedTrigger()) {
                    return QStringLiteral("a face-down permanent is attached by hand");
                }
                const rules::CardFace *face = serverrules::faceOf(*ctx.library, card);
                const rules::AttachSpec spec = face ? rules::AttachSpec::parse(*face) : rules::AttachSpec();
                if (spec.enchants.size() != 1 || !spec.enchants.first().playerTarget) {
                    return QStringLiteral("%1 can't be attached to a player; attach it by hand").arg(nameOf(card));
                }
                const int controllerId =
                    object.controller ? object.controller->getPlayerId() : ctx.caster->getPlayerId();
                if (!spec.enchants.first().allowsPlayer(playerHost->getPlayerId(), controllerId)) {
                    return QStringLiteral("%1 can't enchant %2; attach it by hand")
                        .arg(nameOf(card), playerHost->getPlayerName());
                }
                out.effects.append(std::make_shared<AttachToPlayerStepEffect>(QList<Server_Card *>{card}, playerHost));
            }
            return {};
        }
        Server_Card *host = nullptr;
        Server_Player *hostController = nullptr; // null: read when the step runs (a card an earlier link moves)
        if (ctx.targeted && !targetIsObject) {
            if (!ctx.targetCard || !ctx.targetController || ctx.targetZone != QLatin1String(ZoneNames::TABLE)) {
                return QStringLiteral("this ability needs a permanent as its target");
            }
            host = ctx.targetCard;
            hostController = ctx.targetController;
        } else {
            bool none = false;
            if (const QString reason = resolveDefinedHost(link, ctx, host, hostController, none);
                !reason.isEmpty() || none) {
                return reason;
            }
        }
        if (host->getParentCard() || host->isOfferedTrigger() || host->getFaceDown()) {
            return QStringLiteral("%1 can't be attached to by the server; attach it by hand").arg(nameOf(host));
        }

        QList<EffectTarget> objects;
        if (const QString reason = resolveObjects(link, ctx, targetIsObject, objects); !reason.isEmpty()) {
            return reason;
        }
        const bool hostYours = hostController ? hostController == ctx.caster
                                              : host->getZone() && host->getZone()->getPlayer() == ctx.caster;
        for (const EffectTarget &object : objects) {
            Server_Card *card = object.card;
            if (card == host) {
                if (objects.size() == 1) {
                    return QStringLiteral("%1 can't be attached to itself").arg(nameOf(card));
                }
                continue;
            }
            if (card->getFaceDown() || card->isOfferedTrigger()) {
                return QStringLiteral("a face-down permanent is attached by hand");
            }
            if (const QString reason =
                    attachRefusal(ctx.game, *ctx.library, card, host, hostYours, nullptr, plannedTypesOf(ctx, card),
                                  plannedEnchantOf(ctx, card),
                                  ctx.remembered && ctx.remembered->produced ? &ctx.remembered->cards : nullptr);
                !reason.isEmpty()) {
                return reason;
            }
            if (const QString protection = protectionRefusal(*ctx.library, host, card); !protection.isEmpty()) {
                return protection;
            }
            if (const QString rule = cantAttachRefusal(ctx.game, *ctx.library, card, host); !rule.isEmpty()) {
                return rule;
            }
            bool paused = false;
            if (const QString reason = appendEquip(
                    ctx, out, std::make_shared<EquipEffect>(object.controller, card, host, hostController), &paused);
                !reason.isEmpty()) {
                return reason;
            }
            if (paused) {
                return {}; // asked: the resolver reports the question; later Equipment wait for the replan
            }
            // Only a real attach is remembered: an already-attached or leaving card is a no-op.
            if (remembersAttached(link, ctx) && card->getParentCard() != host &&
                !(ctx.isLeaving && (ctx.isLeaving(card) || ctx.isLeaving(host)))) {
                rememberAttached(ctx, card);
            }
        }
        return {};
    }

    /// GRAVE-HOST: an Aura whose `Enchant` names a graveyard card (`TgtZone$ Graveyard`) targets there, not on the
    /// battlefield.
    QStringList targetZonesFor(const rules::ScriptAbility &link) const override
    {
        if (link.param(QStringLiteral("TgtZone")).trimmed() == QLatin1String("Graveyard")) {
            return {ZoneNames::GRAVE};
        }
        return targetZones();
    }

    QString plan(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &out) const override
    {
        if (link.api == QLatin1String("Unattach")) {
            return planUnattach(link, ctx, out);
        }
        // ATTACH-UNTARGETED: an `AB$ Attach` with only `Defined$` is a step too (mirrors attach.cpp checkAttach).
        const bool untargetedAbility = link.kind == QLatin1String("AB") && !link.has(QStringLiteral("ValidTgts")) &&
                                       link.has(QStringLiteral("Defined"));
        if (link.kind == QLatin1String("DB") || link.has(QStringLiteral("Choices")) ||
            link.has(QStringLiteral("PlayerChoices")) || untargetedAbility) {
            return planStep(link, ctx, out);
        }
        if (ctx.sourcePermanent) {
            Server_Card *source = ctx.sourcePermanent;
            Server_CardZone *sourceZone = source->getZone();
            if (!sourceZone || sourceZone->getName() != QLatin1String(ZoneNames::TABLE) ||
                sourceZone->getPlayer() != ctx.caster) {
                return QStringLiteral("only a permanent you control can be attached by the server");
            }
            if (source->getDestroyOnZoneChange() || source->getFaceDown()) {
                return QStringLiteral("a copy or face-down permanent is attached by hand");
            }
            if (!ctx.targeted || !ctx.targetCard) {
                return QStringLiteral("this ability needs a permanent as its target");
            }
            if (ctx.targetCard == source || ctx.targetCard->getParentCard() || !ctx.targetController ||
                ctx.targetCard->getZone() != ctx.targetController->getZones().value(ZoneNames::TABLE)) {
                return QStringLiteral("%1 can't be attached to by the server; attach it by hand")
                    .arg(nameOf(ctx.targetCard));
            }
            if (const QString protection = protectionRefusal(*ctx.library, ctx.targetCard, source);
                !protection.isEmpty()) {
                return protection;
            }
            if (const QString rule = cantAttachRefusal(ctx.game, *ctx.library, source, ctx.targetCard);
                !rule.isEmpty()) {
                return rule;
            }
            if (const QString reason = appendEquip(
                    ctx, out, std::make_shared<EquipEffect>(ctx.caster, source, ctx.targetCard, ctx.targetController));
                !reason.isEmpty()) {
                return reason;
            }
            Q_UNUSED(link);
            return {};
        }
        Server_Card *aura = ctx.spell;
        Server_CardZone *stack = ctx.caster->getZones().value(ZoneNames::STACK);
        if (ctx.sourcePermanent || !aura || !stack || stack->getCard(aura->getId()) != aura) {
            return QStringLiteral("only an Aura spell on the stack can be attached by the server");
        }
        if (aura->getDestroyOnZoneChange() || aura->getFaceDown()) {
            return QStringLiteral("a copy or face-down Aura is attached by hand");
        }
        if (!ctx.targeted || (!ctx.targetCard && !ctx.targetPlayer)) {
            return QStringLiteral("this Aura needs a target");
        }
        const rules::CardFace *face = serverrules::printedFaceOf(*ctx.library, aura);
        if (!face) {
            return QStringLiteral("no card script for this Aura");
        }
        const rules::AttachSpec spec = rules::AttachSpec::parse(*face);
        if (spec.enchants.isEmpty() || !spec.enchants.first().isSupported()) {
            return QStringLiteral("this is not an Aura the server understands");
        }
        if (spec.enchants.first().playerTarget) {
            // CURSE-ATTACH: a Curse (`K:Enchant:Player`/`Enchant:Opponent`) attaches to a player directly, not a
            // card; the card-only checks below (already-attached, protection, CantAttach statics) don't apply.
            if (!ctx.targetPlayer) {
                return QStringLiteral("this Aura needs a player as its target");
            }
            out.effects.append(std::make_shared<AttachToPlayerEffect>(ctx.game, ctx.caster, aura, ctx.targetPlayer));
            out.placesSpell = true;
            Q_UNUSED(link);
            return {};
        }
        if (!ctx.targetCard) {
            return QStringLiteral("this Aura needs a permanent as its target");
        }
        if (ctx.targetCard != aura && ctx.targetController && ctx.targetCard->getZone() &&
            ctx.targetCard->getZone() == ctx.targetController->getZones().value(ZoneNames::GRAVE)) {
            // GRAVE-HOST: the Aura enters attached to a card in a graveyard.
            out.effects.append(std::make_shared<AttachToGraveCardEffect>(ctx.game, ctx.caster, aura, ctx.targetCard,
                                                                         ctx.targetController));
            out.placesSpell = true;
            Q_UNUSED(link);
            return {};
        }
        if (ctx.targetCard == aura || ctx.targetCard->getParentCard()) {
            return QStringLiteral("%1 can't be enchanted by the server; attach it by hand").arg(nameOf(ctx.targetCard));
        }
        // 608.3b / 303.4: an Aura that can't legally enchant its target (protection, a CantAttach static) doesn't
        // resolve: it goes to the graveyard. A refusal the server can't judge stays with the players.
        bool unsure = false;
        QString illegal = protectionRefusal(*ctx.library, ctx.targetCard, aura, &unsure);
        if (illegal.isEmpty() && !unsure) {
            illegal = cantAttachRefusal(ctx.game, *ctx.library, aura, ctx.targetCard, &unsure);
        }
        if (unsure) {
            return illegal;
        }
        if (!illegal.isEmpty()) {
            out.effects.append(std::make_shared<AuraFizzleEffect>(ctx.caster, aura, illegal));
            return {}; // the resolver sends the spell to the graveyard, as for any spell that does nothing
        }
        out.effects.append(
            std::make_shared<AttachEffect>(ctx.game, ctx.caster, aura, ctx.targetCard, ctx.targetController));
        out.placesSpell = true;
        Q_UNUSED(link);
        return {};
    }

    QString checkUndo(Server_Game *game, const ResolveUndoStep &step) const override
    {
        if (step.data.value(QStringLiteral("mode")).toString() == QLatin1String("unattach")) {
            Server_Player *owner = findLivePlayer(game, step.playerId);
            Server_CardZone *ownTable = owner ? owner->getZones().value(ZoneNames::TABLE) : nullptr;
            Server_Card *source = ownTable ? ownTable->getCard(step.cardId) : nullptr;
            if (!source) {
                return QStringLiteral("the unattached permanent is no longer on the battlefield");
            }
            if (source->getParentCard()) {
                return QStringLiteral("the permanent has been attached somewhere since");
            }
            if (step.data.value(QStringLiteral("bestowed")).toBool() &&
                !step.data.contains(QStringLiteral("beforeCard"))) {
                return {}; // a stale bestowed mark ended with no host: only the mark comes back
            }
            Server_Player *beforeOwner = findLivePlayer(game, step.data.value(QStringLiteral("beforePlayer")).toInt());
            Server_CardZone *beforeTable = beforeOwner ? beforeOwner->getZones().value(ZoneNames::TABLE) : nullptr;
            if (!beforeTable || !beforeTable->getCard(step.data.value(QStringLiteral("beforeCard")).toInt())) {
                return QStringLiteral("the permanent it was attached to is gone");
            }
            return {};
        }
        if (step.data.value(QStringLiteral("mode")).toString() == QLatin1String("playerstep")) {
            Server_Player *owner = findLivePlayer(game, step.playerId);
            Server_CardZone *ownTable = owner ? owner->getZones().value(ZoneNames::TABLE) : nullptr;
            Server_Card *source = ownTable ? ownTable->getCard(step.cardId) : nullptr;
            if (!source) {
                return QStringLiteral("the attached permanent is no longer on the battlefield");
            }
            if (source->getEnchantedPlayerId() != step.data.value(QStringLiteral("hostPlayer")).toInt()) {
                return QStringLiteral("the permanent is no longer attached where the ability put it");
            }
            if (step.data.contains(QStringLiteral("beforeCard"))) {
                Server_Player *beforeOwner =
                    findLivePlayer(game, step.data.value(QStringLiteral("beforeCardPlayer")).toInt());
                Server_CardZone *beforeTable = beforeOwner ? beforeOwner->getZones().value(ZoneNames::TABLE) : nullptr;
                if (!beforeTable || !beforeTable->getCard(step.data.value(QStringLiteral("beforeCard")).toInt())) {
                    return QStringLiteral("the permanent it was attached to before is gone");
                }
            } else if (step.data.contains(QStringLiteral("beforePlayer")) &&
                       !findLivePlayer(game, step.data.value(QStringLiteral("beforePlayer")).toInt())) {
                return QStringLiteral("the player it enchanted before is no longer in the game");
            }
            return {};
        }
        if (step.data.value(QStringLiteral("mode")).toString() == QLatin1String("equip")) {
            Server_Player *owner = findLivePlayer(game, step.playerId);
            Server_CardZone *ownTable = owner ? owner->getZones().value(ZoneNames::TABLE) : nullptr;
            Server_Card *source = ownTable ? ownTable->getCard(step.cardId) : nullptr;
            if (!source) {
                return QStringLiteral("the attached permanent is no longer on the battlefield");
            }
            Server_Player *hostOwner = findLivePlayer(game, step.data.value(QStringLiteral("hostPlayer")).toInt());
            Server_CardZone *hostTable = hostOwner ? hostOwner->getZones().value(ZoneNames::TABLE) : nullptr;
            Server_Card *host =
                hostTable ? hostTable->getCard(step.data.value(QStringLiteral("hostCard")).toInt()) : nullptr;
            if (!host || source->getParentCard() != host) {
                return QStringLiteral("the permanent is no longer attached where the ability put it");
            }
            if (step.data.contains(QStringLiteral("beforeCard"))) {
                Server_Player *beforeOwner =
                    findLivePlayer(game, step.data.value(QStringLiteral("beforePlayer")).toInt());
                Server_CardZone *beforeTable = beforeOwner ? beforeOwner->getZones().value(ZoneNames::TABLE) : nullptr;
                if (!beforeTable || !beforeTable->getCard(step.data.value(QStringLiteral("beforeCard")).toInt())) {
                    return QStringLiteral("the permanent it was attached to before is gone");
                }
            }
            return {};
        }
        Server_Player *p = findLivePlayer(game, step.playerId);
        Server_CardZone *table = p ? p->getZones().value(ZoneNames::TABLE) : nullptr;
        if (!table || !table->getCard(step.cardId)) {
            return QStringLiteral("the Aura is no longer on the battlefield");
        }
        if (step.data.value(QStringLiteral("mode")).toString() == QLatin1String("grave")) {
            // the graveyard host is not required to still be there to put the Aura back
        } else if (step.data.value(QStringLiteral("mode")).toString() == QLatin1String("player")) {
            if (!findLivePlayer(game, step.data.value(QStringLiteral("hostPlayer")).toInt())) {
                return QStringLiteral("the enchanted player is no longer in the game");
            }
        } else {
            Server_Player *hostOwner = findLivePlayer(game, step.data.value(QStringLiteral("hostPlayer")).toInt());
            Server_CardZone *hostTable = hostOwner ? hostOwner->getZones().value(ZoneNames::TABLE) : nullptr;
            if (!hostTable || !hostTable->getCard(step.data.value(QStringLiteral("hostCard")).toInt())) {
                return QStringLiteral("the enchanted permanent is no longer on the battlefield");
            }
        }
        if (!p->getZones().value(ZoneNames::STACK)) {
            return QStringLiteral("%1's zones are unavailable").arg(p->getPlayerName());
        }
        return {};
    }

    void undo(Server_Game *game, const ResolveUndoStep &step, GameEventStorage &ges) const override
    {
        const QString mode = step.data.value(QStringLiteral("mode")).toString();
        if (mode == QLatin1String("playerstep")) {
            Server_Player *owner = findLivePlayer(game, step.playerId);
            Server_CardZone *table = owner ? owner->getZones().value(ZoneNames::TABLE) : nullptr;
            Server_Card *source = table ? table->getCard(step.cardId) : nullptr;
            if (!source) {
                return;
            }
            if (source->getEnchantedPlayerId() >= 0) {
                source->setEnchantedPlayerId(-1);
                Event_AttachCard detach;
                detach.set_start_zone(ZoneNames::TABLE);
                detach.set_card_id(step.cardId);
                ges.enqueueGameEvent(detach, step.playerId);
            }
            if (step.data.contains(QStringLiteral("beforeCard"))) {
                Command_AttachCard cmd;
                cmd.set_start_zone(ZoneNames::TABLE);
                cmd.set_card_id(step.cardId);
                cmd.set_target_player_id(step.data.value(QStringLiteral("beforeCardPlayer")).toInt());
                cmd.set_target_zone(ZoneNames::TABLE);
                cmd.set_target_card_id(step.data.value(QStringLiteral("beforeCard")).toInt());
                ResponseContainer rc(0);
                owner->cmdAttachCard(cmd, rc, ges);
            } else if (step.data.contains(QStringLiteral("beforePlayer"))) {
                const int before = step.data.value(QStringLiteral("beforePlayer")).toInt();
                source->setEnchantedPlayerId(before);
                Event_AttachCard attach;
                attach.set_start_zone(ZoneNames::TABLE);
                attach.set_card_id(step.cardId);
                attach.set_target_player_id(before);
                ges.enqueueGameEvent(attach, step.playerId);
            }
            return;
        }
        if (mode == QLatin1String("equip") || mode == QLatin1String("unattach")) {
            Server_Player *owner = findLivePlayer(game, step.playerId);
            Command_AttachCard cmd;
            cmd.set_start_zone(ZoneNames::TABLE);
            cmd.set_card_id(step.cardId);
            if (step.data.contains(QStringLiteral("beforeCard"))) {
                cmd.set_target_player_id(step.data.value(QStringLiteral("beforePlayer")).toInt());
                cmd.set_target_zone(ZoneNames::TABLE);
                cmd.set_target_card_id(step.data.value(QStringLiteral("beforeCard")).toInt());
            }
            if (step.data.value(QStringLiteral("bestowed")).toBool()) {
                Server_CardZone *table = owner->getZones().value(ZoneNames::TABLE);
                if (Server_Card *source = table ? table->getCard(step.cardId) : nullptr) {
                    source->setBestowed(true);
                    serverrules::invalidateActiveEvalCache(owner->getGame()); // the printed face is cached per card
                }
            }
            // A stale bestowed mark that was cleared with nothing attached: the mark is all there is to put back.
            if (step.data.value(QStringLiteral("bestowed")).toBool() &&
                !step.data.contains(QStringLiteral("beforeCard"))) {
                return;
            }
            ResponseContainer rc(0);
            owner->cmdAttachCard(cmd, rc, ges);
            if (step.data.contains(QStringLiteral("graveCard"))) {
                Server_CardZone *auraTable = owner->getZones().value(ZoneNames::TABLE);
                if (Server_Card *aura = auraTable ? auraTable->getCard(step.cardId) : nullptr) {
                    aura->setEnchantedGraveHost(step.data.value(QStringLiteral("graveCard")).toInt(),
                                                step.data.value(QStringLiteral("graveOwner")).toInt(),
                                                step.data.value(QStringLiteral("graveZoneChanges"), -1).toInt(),
                                                quintptr(step.data.value(QStringLiteral("graveObject")).toULongLong()));
                }
            }
            if (step.data.contains(QStringLiteral("timestampBefore"))) {
                if (Server_CardZone *table = owner->getZones().value(ZoneNames::TABLE)) {
                    if (Server_Card *source = table->getCard(step.cardId)) {
                        source->setTimestamp(step.data.value(QStringLiteral("timestampBefore")).toULongLong());
                    }
                }
            }
            return;
        }
        Server_Player *p = findLivePlayer(game, step.playerId);
        Server_CardZone *table = p->getZones().value(ZoneNames::TABLE);
        Server_CardZone *stack = p->getZones().value(ZoneNames::STACK);
        Server_Card *aura = table->getCard(step.cardId);
        if (step.data.value(QStringLiteral("mode")).toString() == QLatin1String("grave")) {
            aura->setEnchantedGraveHost(-1, -1, -1, 0);
        } else if (step.data.value(QStringLiteral("mode")).toString() == QLatin1String("player")) {
            if (aura->getEnchantedPlayerId() >= 0) {
                aura->setEnchantedPlayerId(-1);
                Event_AttachCard detach;
                detach.set_start_zone(ZoneNames::TABLE);
                detach.set_card_id(step.cardId);
                ges.enqueueGameEvent(detach, step.playerId);
            }
        } else if (aura->getParentCard()) {
            Command_AttachCard detach;
            detach.set_start_zone(ZoneNames::TABLE);
            detach.set_card_id(step.cardId);
            ResponseContainer rc(0);
            p->cmdAttachCard(detach, rc, ges);
        }
        CardToMove back;
        back.set_card_id(step.cardId);
        const int stackPos = qMin(step.data.value(QStringLiteral("stackIndex")).toInt(), int(stack->getCards().size()));
        mutators::moveCard(p, ges, table, {&back}, stack, stackPos, 0, false);
        game->setStackSlot(step.playerId, step.cardId, step.data.value(QStringLiteral("globalIndex")).toInt());
    }
};

/// TOKEN-TAIL (rule 303.7): a Role token that stops being the newest Role one player controls on a permanent goes to
/// the graveyard (a token ceases to exist). Undone by the resolver's LeaveBattlefield undo, which makes the token again
/// and attaches it back.
class OlderRoleLeavesEffect : public PlannedEffect
{
public:
    OlderRoleLeavesEffect(const rules::CardScriptLibrary *_library,
                          Server_Card *_host,
                          Server_Card *_role,
                          Server_Player *_controller)
        : library(_library), host(_host), role(_role), controller(_controller)
    {
    }

    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &undoSteps) override
    {
        Server_CardZone *table = controller->getZones().value(ZoneNames::TABLE);
        Server_CardZone *grave = controller->getZones().value(ZoneNames::GRAVE);
        if (!table || !grave || table->getCard(role->getId()) != role || role->getParentCard() != host) {
            return;
        }
        // 303.7 only applies once the new Role is on the host too; a new Role left unattached changes nothing.
        bool newerRole = false;
        for (Server_Card *attached : host->getAttachedCards()) {
            const rules::CardFace *face = attached != role ? serverrules::printedFaceOf(*library, attached) : nullptr;
            if (face && face->types.contains(QLatin1String("Role")) && attached->getZone() == table) {
                newerRole = true;
            }
        }
        if (!newerRole) {
            return;
        }
        ResolveUndoStep undoStep;
        undoStep.kind = ResolveUndoStep::LeaveBattlefield;
        undoStep.leftBattlefield.append(effectsupport::snapshotCard(role, controller->getPlayerId(),
                                                                    controller->getPlayerId(), ZoneNames::GRAVE, 0));
        undoStep.leftBattlefield.last().damage = role->getDamage();
        effectsupport::moveCards(ges, controller, table, {role}, grave, 0);
        undoSteps.append(undoStep);
    }

private:
    const rules::CardScriptLibrary *library;
    Server_Card *host;
    Server_Card *role;
    Server_Player *controller;
};

/// TOKEN-ATTACHED: makes the planned Aura or Equipment tokens and attaches each to the host at once (no separate attach
/// trigger). The host must still be on the battlefield and the attach legal for the new token (Enchant restriction,
/// protection, CantAttach); otherwise the token is left unattached, which the unattached-Aura state-based action
/// reports, as for an Aura that can't legally enter attached. Undo is the CreateTokens step: the resolver removes the
/// tokens.
class TokenAttachedEffect : public PlannedEffect
{
public:
    struct Batch
    {
        QString script;
        rules::TokenAppearance look;
        int amount;
    };

    TokenAttachedEffect(Server_Game *_game,
                        const rules::CardScriptLibrary *_library,
                        Server_Player *_owner,
                        Server_Card *_host,
                        Server_Player *_hostController,
                        QList<Batch> _batches,
                        QString _pt,
                        Server_Player *_hostPlayer = nullptr)
        : game(_game), library(_library), owner(_owner), host(_host), hostController(_hostController),
          hostPlayer(_hostPlayer), batches(std::move(_batches)), pt(std::move(_pt))
    {
    }

    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &undoSteps) override
    {
        Server_CardZone *table = owner->getZones().value(ZoneNames::TABLE);
        Server_CardZone *hostTable = hostController ? hostController->getZones().value(ZoneNames::TABLE) : nullptr;
        if (!table || (!hostPlayer && !hostTable)) {
            return;
        }
        ResolveUndoStep undoStep;
        undoStep.kind = ResolveUndoStep::CreateTokens;
        undoStep.playerId = owner->getPlayerId();
        for (const Batch &batch : batches) {
            for (int i = 0; i < batch.amount; ++i) {
                const rules::TokenAppearance &look = batch.look;
                Server_Card *token =
                    owner->createTokenCard(table, {look.name, QString(), batch.script, look.types}, -1, look.row,
                                           look.annotation, true, ges, false, look.color, pt.isEmpty() ? look.pt : pt);
                if (!token) {
                    break;
                }
                undoStep.createdTokenIds.append(token->getId());
                made.append(token);
                if (hostPlayer) {
                    // t8-683: a Curse token enchants the player (the server checked it can when it planned the
                    // tokens); a player who left meanwhile leaves the token unattached.
                    if (hostPlayer->getConceded()) {
                        continue;
                    }
                    token->setEnchantedPlayerId(hostPlayer->getPlayerId());
                    Event_AttachCard attached;
                    attached.set_start_zone(ZoneNames::TABLE);
                    attached.set_card_id(token->getId());
                    attached.set_target_player_id(hostPlayer->getPlayerId());
                    ges.enqueueGameEvent(attached, owner->getPlayerId());
                    Event_GameLogNotice playerNotice;
                    playerNotice.set_notice_type(Event_GameLogNotice::AURA_ATTACHED);
                    playerNotice.set_card_id(token->getId());
                    playerNotice.set_card_name(nameOf(token).toStdString());
                    playerNotice.set_reason(hostPlayer->getPlayerName().toStdString());
                    ges.enqueueGameEvent(playerNotice, owner->getPlayerId());
                    continue;
                }
                if (hostTable->getCard(host->getId()) != host) {
                    continue; // the host left the battlefield first: the token stays unattached
                }
                bool unsure = false;
                if (!attachRefusal(game, *library, token, host, owner == hostController, &unsure).isEmpty() ||
                    !protectionRefusal(*library, host, token).isEmpty() ||
                    !cantAttachRefusal(game, *library, token, host).isEmpty()) {
                    continue;
                }
                Command_AttachCard cmd;
                cmd.set_start_zone(ZoneNames::TABLE);
                cmd.set_card_id(token->getId());
                cmd.set_target_player_id(hostController->getPlayerId());
                cmd.set_target_zone(ZoneNames::TABLE);
                cmd.set_target_card_id(host->getId());
                ResponseContainer rc(0);
                if (owner->cmdAttachCard(cmd, rc, ges) != Response::RespOk) {
                    continue;
                }
                Event_GameLogNotice notice;
                notice.set_notice_type(Event_GameLogNotice::AURA_ATTACHED);
                notice.set_card_id(token->getId());
                notice.set_card_name(nameOf(token).toStdString());
                notice.set_value(host->getId());
                notice.set_reason(nameOf(host).toStdString());
                ges.enqueueGameEvent(notice, owner->getPlayerId());
            }
        }
        if (!undoStep.createdTokenIds.isEmpty()) {
            undoSteps.append(undoStep);
        }
    }

    /// `RememberTokens$ True`: the tokens this effect made, which the resolver files under tokenGroup.
    [[nodiscard]] QList<Server_Card *> madeTokens() const override
    {
        return made;
    }

private:
    Server_Game *game;
    const rules::CardScriptLibrary *library;
    Server_Player *owner;
    Server_Card *host;
    Server_Player *hostController;
    QList<Server_Card *> made;
    Server_Player *hostPlayer; ///< t8-683: the player a Curse token enchants instead of `host`, or null
    QList<Batch> batches;
    QString pt;
};

/// `RememberTokens$ True` on an attached Token link: the tokens are made when the plan runs, so a later link reads
/// them by token group, as it reads an unattached Token link's.
static void fileRememberedTokens(const rules::TokenEffect &effect, const EffectPlanContext &ctx, PlannedEffect &made)
{
    if (effect.rememberTokens && ctx.remembered && ctx.nextTokenGroup) {
        made.tokenGroup = (*ctx.nextTokenGroup)++;
        ctx.remembered->pendingTokenGroups.append(made.tokenGroup);
        ctx.remembered->certainTokenGroup = made.tokenGroup;
    }
}

/// TOKEN-ATTACHED: the Token links that carry `AttachedTo$`. Every other Token link stays with the built-in arm.
class TokenAttachedHandler : public EffectHandler
{
public:
    QString family() const override
    {
        return QStringLiteral("TokenAttached");
    }

    QStringList apis() const override
    {
        return {QStringLiteral("Token")};
    }

    bool handles(const rules::ScriptAbility &link) const override
    {
        return link.has(QStringLiteral("AttachedTo"));
    }

    QString plan(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &out) const override
    {
        const rules::TokenEffect effect = rules::TokenEffect::parse(link, ctx.svars);
        if (!effect.unsupported.isEmpty() || effect.attachedTo.isEmpty()) {
            return QStringLiteral("Token is not resolved by the server yet (%1)")
                .arg(effect.unsupported.join(QStringLiteral(", ")));
        }
        effectsupport::TokenPlan tokenPlan;
        tokenPlan.total = ctx.tokensPlanned ? *ctx.tokensPlanned : 0;
        if (const QString reason = effectsupport::planTokens(*ctx.library, link, tokenPlan, &ctx); !reason.isEmpty()) {
            return reason;
        }
        QList<Server_Player *> owners;
        if (const QString reason = definedresolver::resolvePlayers(tokenPlan.owner, ctx, owners); !reason.isEmpty()) {
            return reason;
        }
        if (owners.size() != 1) {
            return QStringLiteral("a token attached for %1 players is created and attached by hand").arg(owners.size());
        }
        Server_Player *owner = owners.first();
        if (effect.attachedToPlayer) {
            // t8-683: `AttachedTo$ TriggeredDefendingPlayer`: every token must be an Aura that enchants a player.
            QList<Server_Player *> hostPlayers;
            if (const QString reason =
                    definedresolver::resolvePlayers(rules::PlayerSpec::parse(effect.attachedTo), ctx, hostPlayers);
                !reason.isEmpty()) {
                return reason;
            }
            if (hostPlayers.size() != 1 || !hostPlayers.first() || hostPlayers.first()->getConceded()) {
                return QStringLiteral("the player to attach the token to isn't there; create it by hand");
            }
            if (const QString reason =
                    effectsupport::applyTokenReplacements(*ctx.library, ctx.players, owner, tokenPlan);
                !reason.isEmpty()) {
                return reason;
            }
            if (ctx.tokensPlanned) {
                *ctx.tokensPlanned = tokenPlan.total;
            }
            QList<TokenAttachedEffect::Batch> playerBatches;
            for (const auto &[script, count] : tokenPlan.tokens) {
                const rules::CardFace &face = ctx.library->findToken(script)->faces[0];
                const rules::AttachSpec attach = rules::AttachSpec::parse(face);
                if (!face.types.contains(QLatin1String("Aura")) || attach.enchants.size() != 1 ||
                    !attach.enchants.first().playerTarget || !attach.enchants.first().isSupported()) {
                    return QStringLiteral("a token that can't enchant a player can't be attached to one by the "
                                          "server");
                }
                playerBatches.append({script, rules::tokenAppearance(face), count});
                for (int n = 0; n < count; ++n) {
                    if (ctx.plannedTokenFacts) {
                        rules::CardFacts facts = effectsupport::plannedTokenFacts(
                            *ctx.library, script, owner == ctx.caster, false, tokenPlan.pt);
                        facts.controllerId = owner->getPlayerId();
                        ctx.plannedTokenFacts->append(facts);
                    }
                }
            }
            if (!playerBatches.isEmpty()) {
                auto effectPtr = std::make_shared<TokenAttachedEffect>(
                    ctx.game, ctx.library, owner, nullptr, nullptr, playerBatches, tokenPlan.pt, hostPlayers.first());
                fileRememberedTokens(effect, ctx, *effectPtr);
                out.effects.append(effectPtr);
            }
            return {};
        }
        QList<EffectTarget> hosts;
        if (const QString reason = definedresolver::resolveCards(rules::DefinedSpec::parse(effect.attachedTo), ctx,
                                                                 ZoneNames::TABLE, hosts);
            !reason.isEmpty()) {
            return reason;
        }
        if (hosts.size() != 1 || !hosts.first().card || !hosts.first().controller) {
            return QStringLiteral("the permanent to attach the token to isn't there; create it by hand");
        }
        Server_Card *host = hosts.first().card;
        Server_Player *hostController = hosts.first().controller;
        if (const QString reason = effectsupport::applyTokenReplacements(*ctx.library, ctx.players, owner, tokenPlan);
            !reason.isEmpty()) {
            return reason;
        }
        if (ctx.tokensPlanned) {
            *ctx.tokensPlanned = tokenPlan.total;
        }
        QList<TokenAttachedEffect::Batch> batches;
        QList<std::pair<Server_Card *, Server_Player *>> oldRoles;
        int planned = 0;
        for (const auto &[script, count] : tokenPlan.tokens) {
            const rules::CardFace &face = ctx.library->findToken(script)->faces[0];
            const bool role = face.types.contains(QLatin1String("Role"));
            if (!face.types.contains(QLatin1String("Aura")) && !face.types.contains(QLatin1String("Equipment"))) {
                return QStringLiteral("a token that is not an Aura or Equipment can't be attached by the server");
            }
            // A Role: only one per controller may enchant a permanent (303.7), the older one going to the graveyard.
            // Generic over the Role subtype (every Role type line). A Role the server can't read stays manual.
            if (role) {
                if (count > 1 || planned > 0) {
                    return QStringLiteral("more than one Role for one permanent is made by hand");
                }
                for (Server_Card *attached : host->getAttachedCards()) {
                    const rules::CardFace *other = serverrules::printedFaceOf(*ctx.library, attached);
                    auto *zone = attached->getZone();
                    const bool isRole = other && other->types.contains(QLatin1String("Role"));
                    if (!other && attached->getTokenScript().isEmpty()) {
                        return QStringLiteral("%1 has an attachment the server can't read; the Role is made by hand")
                            .arg(nameOf(host));
                    }
                    if (isRole && zone && zone->getPlayer() == owner) {
                        auto *oldController = qobject_cast<Server_Player *>(zone->getPlayer());
                        if (!oldController || attached->getTokenScript().isEmpty()) {
                            return QStringLiteral("%1 already has a Role card from this player; the old one goes to "
                                                  "the graveyard by hand")
                                .arg(nameOf(host));
                        }
                        oldRoles.append({attached, oldController});
                    }
                }
            }
            planned += count;
            batches.append({script, rules::tokenAppearance(face), count});
            for (int n = 0; n < count; ++n) {
                if (ctx.plannedTokenFacts) {
                    rules::CardFacts facts = effectsupport::plannedTokenFacts(*ctx.library, script, owner == ctx.caster,
                                                                              false, tokenPlan.pt);
                    facts.controllerId = owner->getPlayerId();
                    ctx.plannedTokenFacts->append(facts);
                }
            }
        }
        if (!batches.isEmpty()) {
            auto effectPtr = std::make_shared<TokenAttachedEffect>(ctx.game, ctx.library, owner, host, hostController,
                                                                   batches, tokenPlan.pt);
            fileRememberedTokens(effect, ctx, *effectPtr);
            out.effects.append(effectPtr);
            for (const auto &[old, oldController] : oldRoles) {
                out.effects.append(std::make_shared<OlderRoleLeavesEffect>(ctx.library, host, old, oldController));
            }
        }
        return {};
    }

    // The tokens are recorded as an ordinary CreateTokens step, which the resolver undoes itself.
    QString checkUndo(Server_Game *, const ResolveUndoStep &) const override
    {
        return {};
    }

    void undo(Server_Game *, const ResolveUndoStep &, GameEventStorage &) const override
    {
    }
};

} // namespace

QString effecthandlers::enteringCantAttachRefusal(const EffectPlanContext &ctx,
                                                  const Server_Card *card,
                                                  const rules::CardFace *enterFace,
                                                  Server_Player *enterer,
                                                  const Server_Card *host,
                                                  bool *unsure)
{
    return cantAttachRefusal(ctx.game, *ctx.library, card, host, unsure, enterFace, enterer);
}

std::shared_ptr<const EffectHandler> effecthandlers::makeAttachHandler()
{
    return std::make_shared<AttachHandler>();
}

std::shared_ptr<const EffectHandler> effecthandlers::makeTokenAttachedHandler()
{
    return std::make_shared<TokenAttachedHandler>();
}
