// PermanentEnters: Resolve on a permanent spell (a creature, artifact, enchantment, planeswalker, battle or land
// with no spell ability of its own). The spell goes from the stack onto its controller's battlefield through the
// ordinary move, which is what Play does; the enters replacements, enters-as-a-copy / enters-choose prompts and
// enters triggers then run in processGameCommand exactly as they do after a move by hand.

#include "../effect_handler.h"
#include "../server_arrow.h"
#include "../server_card.h"
#include "../server_cardzone.h"
#include "../server_eval_cache.h"
#include "../server_game.h"
#include "../server_mutators.h"
#include "../server_player.h"
#include "../server_rules_support.h"
#include "../server_stack_service.h"
#include "server_response_containers.h"

#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/event_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/event_create_token.pb.h>
#include <libcockatrice/protocol/pb/event_delete_arrow.pb.h>
#include <libcockatrice/protocol/pb/event_destroy_card.pb.h>
#include <libcockatrice/rules/attach_spec.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/link_builder.h>
#include <libcockatrice/utility/zone_names.h>

using effecthandlers::findLivePlayer;

namespace
{

const QString kFamily = QStringLiteral("PermanentEnters");

// Undo restores the physical card even if it phased out.
Server_Card *findPhysicalCard(Server_Player *player, int cardId)
{
    for (Server_Card *card : serverrules::tableCardsOf(player)) {
        if (card->getId() == cardId) {
            return card;
        }
    }
    return nullptr;
}

class PermanentEntersHandler : public EffectHandler
{
public:
    QString family() const override
    {
        return kFamily;
    }

    QStringList apis() const override
    {
        return {}; // never named by a script: the resolver plans it for a spell with no spell ability
    }

    QString plan(const rules::ScriptAbility &, const EffectPlanContext &, EffectPlan &) const override
    {
        return QStringLiteral("a permanent spell enters the battlefield through the resolver");
    }

    QString checkUndo(Server_Game *game, const ResolveUndoStep &step) const override
    {
        Server_Player *p = findLivePlayer(game, step.playerId);
        if (!findPhysicalCard(p, step.cardId)) {
            return QStringLiteral("the permanent is no longer on the battlefield");
        }
        Server_Player *mover = findLivePlayer(game, step.data.value(QStringLiteral("moverId"), step.playerId).toInt());
        if (!mover || !mover->getZones().value(ZoneNames::STACK)) {
            return QStringLiteral("%1's zones are unavailable").arg(p->getPlayerName());
        }
        return {};
    }

    void undo(Server_Game *game, const ResolveUndoStep &step, GameEventStorage &ges) const override
    {
        Server_Player *p = findLivePlayer(game, step.playerId);
        // A spell moved onto another player's battlefield is taken back by the player who moved it.
        Server_Player *mover = findLivePlayer(game, step.data.value(QStringLiteral("moverId"), step.playerId).toInt());
        if (!mover) {
            mover = p;
        }
        Server_Card *card = findPhysicalCard(p, step.cardId);
        if (!card) {
            return;
        }
        Server_CardZone *table = card->getZone();
        Server_CardZone *stack = mover->getZones().value(ZoneNames::STACK);
        CardToMove back;
        back.set_card_id(step.cardId);
        const int stackPos = qMin(step.data.value(QStringLiteral("stackIndex")).toInt(), int(stack->getCards().size()));
        {
            const Server_AbstractPlayer::CrossOwnerMoves cross(mover);
            mutators::moveCard(mover, ges, table, {&back}, stack, stackPos, 0, false);
        }
        const int restoredId = card ? card->getId() : step.cardId;
        game->stack().setStackSlot(mover->getPlayerId(), restoredId,
                                   step.data.value(QStringLiteral("globalIndex")).toInt());
    }
};

const QString kMutateFamily = QStringLiteral("MutateMerge");

/// Undoes the merge of a mutating spell: the last merged card goes back to its caster's stack.
class MutateMergeHandler : public EffectHandler
{
public:
    QString family() const override
    {
        return kMutateFamily;
    }

    QStringList apis() const override
    {
        return {}; // never named by a script: the resolver records it for a mutating permanent spell
    }

    QString plan(const rules::ScriptAbility &, const EffectPlanContext &, EffectPlan &) const override
    {
        return QStringLiteral("a mutating spell merges through the resolver");
    }

    QString checkUndo(Server_Game *game, const ResolveUndoStep &step) const override
    {
        Server_Player *p = findLivePlayer(game, step.playerId);
        const Server_Card *host = findPhysicalCard(p, step.cardId);
        if (!host || host->getMergedCards().isEmpty() ||
            host->getMergedCards().last()->getId() != step.data.value(QStringLiteral("spellId")).toInt()) {
            return QStringLiteral("the merged permanent is no longer as the spell left it");
        }
        Server_Player *mover = findLivePlayer(game, step.data.value(QStringLiteral("moverId")).toInt());
        if (!mover || !mover->getZones().value(ZoneNames::STACK)) {
            return QStringLiteral("the caster's stack is unavailable");
        }
        return {};
    }

    void undo(Server_Game *game, const ResolveUndoStep &step, GameEventStorage &ges) const override
    {
        Server_Player *p = findLivePlayer(game, step.playerId);
        Server_Player *mover = findLivePlayer(game, step.data.value(QStringLiteral("moverId")).toInt());
        Server_Card *host = findPhysicalCard(p, step.cardId);
        if (!mover || !host) {
            return;
        }
        Server_CardZone *stack = mover->getZones().value(ZoneNames::STACK);
        Server_Card *card = host->takeLastMergedCard();
        host->setMergedTop(step.data.value(QStringLiteral("oldTop")).toInt());
        host->setAnnotation(step.data.value(QStringLiteral("oldAnnotation")).toString());
        stack->insertCard(
            card, qMin(step.data.value(QStringLiteral("stackIndex")).toInt(), int(stack->getCards().size())), 0);
        Event_CreateToken event;
        event.set_zone_name(stack->getName().toStdString());
        event.set_card_id(card->getId());
        event.set_card_name(serverrules::publicIdentityOf(card).name.toStdString());
        event.set_card_provider_id(card->getProviderId().toStdString());
        event.set_x(0);
        event.set_y(0);
        ges.enqueueGameEvent(event, mover->getPlayerId());
        game->stack().setStackSlot(mover->getPlayerId(), card->getId(),
                                   step.data.value(QStringLiteral("globalIndex")).toInt());
        // The merge deleted the spell's arrows (it left the stack): draw them again, as the move back would.
        for (const ResolveArrowSnapshot &snap : step.counteredArrows) {
            Server_Player *drawer = findLivePlayer(game, snap.startPlayerId);
            Server_Player *targetPlayer = findLivePlayer(game, snap.targetPlayerId);
            if (!drawer || !targetPlayer || drawer->getArrows().contains(snap.id)) {
                continue;
            }
            Server_ArrowTarget *targetItem = targetPlayer;
            if (!snap.targetZone.isEmpty()) {
                Server_CardZone *targetZone = targetPlayer->getZones().value(snap.targetZone);
                targetItem = targetZone ? targetZone->getCard(snap.targetCardId) : nullptr;
            }
            if (!targetItem) {
                continue;
            }
            auto *arrow = new Server_Arrow(snap.id >= 0 ? snap.id : int(game->generateArrowId()), card, targetItem,
                                           snap.arrowColor, snap.phaseCreated, snap.phaseDeleted);
            arrow->setDrawnLegality(static_cast<Server_Arrow::DrawnLegality>(snap.drawnLegality));
            arrow->setDrawnLegalLinks(snap.drawnLegalLinks);
            drawer->addArrow(arrow);
            Event_CreateArrow created;
            arrow->getInfo(created.mutable_arrow_info());
            ges.enqueueGameEvent(created, drawer->getPlayerId());
        }
        serverrules::invalidateActiveEvalCache(game);
    }
};

} // namespace

std::shared_ptr<const EffectHandler> effecthandlers::makePermanentEntersHandler()
{
    return std::make_shared<PermanentEntersHandler>();
}

std::shared_ptr<const EffectHandler> effecthandlers::makeMutateMergeHandler()
{
    return std::make_shared<MutateMergeHandler>();
}

bool effecthandlers::mergeSpellIntoHost(Server_Game *game,
                                        const rules::CardScriptLibrary &library,
                                        Server_Player *caster,
                                        Server_Card *spell,
                                        Server_Card *host,
                                        bool over,
                                        GameEventStorage &ges,
                                        QList<ResolveUndoStep> &undoSteps,
                                        QString *reason)
{
    Server_CardZone *stack = caster->getZones().value(ZoneNames::STACK);
    Server_CardZone *hostZone = host->getZone();
    if (!stack || stack->getCard(spell->getId()) != spell || !hostZone || !hostZone->getPlayer()) {
        return false;
    }
    const int cardId = spell->getId();
    const int stackIndex = qMax(0, int(stack->getCards().indexOf(spell)));
    const int globalIndex = game->stack().globalStackIndexOf(caster->getPlayerId(), cardId);
    const QString oldAnnotation = host->getAnnotation();
    const int oldTop = host->getMergedTop();
    // The merge keeps the host's id and battlefield, so the header is the same before and after it.
    ResolveUndoStep step =
        effecthandlers::handlerStep(kMutateFamily, hostZone->getPlayer()->getPlayerId(), host->getId());
    snapshotArrowsOf(game, spell, step.counteredArrows);
    if (!serverrules::mergeCardInto(game, library, host, spell, over, reason)) {
        return false;
    }
    // The spell is in no zone now: an arrow from it (the target's) or to it would read a null zone when the game state
    // is sent, so they go as a move off the stack takes them (undo draws them again).
    for (Server_AbstractPlayer *player : game->getPlayers().values()) {
        QList<int> doomed;
        for (const Server_Arrow *arrow : player->getArrows()) {
            if (arrow->getStartCard() == spell || arrow->getTargetItem() == spell) {
                doomed.append(arrow->getId());
            }
        }
        for (int arrowId : doomed) {
            Event_DeleteArrow gone;
            gone.set_arrow_id(arrowId);
            ges.enqueueGameEvent(gone, player->getPlayerId());
            player->deleteArrow(arrowId);
        }
    }
    Event_DestroyCard gone;
    gone.set_zone_name(stack->getName().toStdString());
    gone.set_card_id(static_cast<google::protobuf::uint32>(cardId));
    ges.enqueueGameEvent(gone, caster->getPlayerId());
    step.data.insert(QStringLiteral("spellId"), cardId);
    step.data.insert(QStringLiteral("moverId"), caster->getPlayerId());
    step.data.insert(QStringLiteral("stackIndex"), stackIndex);
    step.data.insert(QStringLiteral("globalIndex"), globalIndex);
    step.data.insert(QStringLiteral("oldTop"), oldTop);
    step.data.insert(QStringLiteral("oldAnnotation"), oldAnnotation);
    undoSteps.append(step);
    return true;
}

bool effecthandlers::enterPermanentSpell(Server_Game *game,
                                         Server_Player *caster,
                                         Server_Card *spell,
                                         GameEventStorage &ges,
                                         QList<ResolveUndoStep> &undoSteps)
{
    Server_CardZone *stack = caster->getZones().value(ZoneNames::STACK);
    Server_CardZone *table = caster->getZones().value(ZoneNames::TABLE);
    if (!stack || !table || stack->getCard(spell->getId()) != spell) {
        return false;
    }
    const int cardId = spell->getId();
    const int stackIndex = qMax(0, int(stack->getCards().indexOf(spell)));
    const int globalIndex = game->stack().globalStackIndexOf(caster->getPlayerId(), cardId);

    CardToMove move;
    move.set_card_id(cardId);
    // RespOk is also what a refused enter answers (the card stays), so the spell must really have left the stack.
    if (mutators::moveCard(caster, ges, stack, {&move}, table, 0, kAutoTableRow) != Response::RespOk ||
        stack->getCard(cardId) == spell) {
        return false;
    }
    ResolveUndoStep step = effecthandlers::handlerStep(kFamily, caster->getPlayerId(), spell->getId());
    step.data.insert(QStringLiteral("stackIndex"), stackIndex);
    step.data.insert(QStringLiteral("globalIndex"), globalIndex);
    undoSteps.append(step);
    game->noteResolveEntered(); // processGameCommand then applies the enters replacements and offers its triggers
    return true;
}

ResolveUndoStep effecthandlers::movedPermanentSpellStep(Server_Game *game,
                                                        int moverId,
                                                        const Server_Card *spell,
                                                        int stackIndex,
                                                        int globalIndex)
{
    ResolveUndoStep step = effecthandlers::handlerStep(kFamily, spell->getZone()->getPlayer()->getPlayerId(),
                                                       spell->getId()); // whose battlefield it is on now
    step.data.insert(QStringLiteral("stackIndex"), stackIndex);
    step.data.insert(QStringLiteral("globalIndex"), globalIndex);
    step.data.insert(QStringLiteral("moverId"), moverId);
    Q_UNUSED(game);
    return step;
}

bool effecthandlers::auraSpellLink(const rules::CardFace &face, rules::ScriptAbility &link)
{
    if (!face.types.split(QLatin1Char(' '), Qt::SkipEmptyParts).contains(QLatin1String("Aura"))) {
        return false;
    }
    const rules::AttachSpec spec = rules::AttachSpec::parse(face);
    // A Curse's `K:Enchant:Player`/`Enchant:Opponent` sets playerTarget with valid == "Player"/
    // "Opponent"; AttachHandler::plan()'s Aura branch attaches it to ctx.targetPlayer instead of a card.
    if (spec.enchants.size() != 1 || !spec.enchants.first().isSupported() || spec.enchants.first().valid.isEmpty() ||
        spec.enchants.first().valid.contains(QLatin1Char('|'))) {
        return false;
    }
    const QString valid = spec.enchants.first().valid;
    // CR 303.4a: an Aura spell targets what its enchant ability says, so a graveyard restriction picks a card there.
    const bool inGraveyard = valid.contains(QLatin1String("inZoneGraveyard"));
    rules::AttachLink attach{.validTgts = valid};
    if (inGraveyard) {
        attach.tgtZone = QStringLiteral("Graveyard");
    }
    link = attach.toAbility();
    return link.isValid();
}
