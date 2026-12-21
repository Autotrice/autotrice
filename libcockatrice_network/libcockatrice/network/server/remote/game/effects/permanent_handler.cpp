// PermanentEnters: Resolve on a permanent spell (a creature, artifact, enchantment, planeswalker, battle or land
// with no spell ability of its own). The spell goes from the stack onto its controller's battlefield through the
// ordinary move, which is what Play does; the enters replacements, enters-as-a-copy / enters-choose prompts and
// enters triggers then run in processGameCommand exactly as they do after a move by hand.

#include "../effect_handler.h"
#include "../server_card.h"
#include "../server_cardzone.h"
#include "../server_game.h"
#include "../server_mutators.h"
#include "../server_player.h"
#include "server_response_containers.h"

#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/rules/attach_spec.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/utility/zone_names.h>

using effecthandlers::findLivePlayer;

namespace
{

const QString kFamily = QStringLiteral("PermanentEnters");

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
        Server_CardZone *table = p ? p->getZones().value(ZoneNames::TABLE) : nullptr;
        if (!table || !table->getCard(step.cardId)) {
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
        Server_CardZone *table = p->getZones().value(ZoneNames::TABLE);
        Server_CardZone *stack = mover->getZones().value(ZoneNames::STACK);
        Server_Card *card = table->getCard(step.cardId);
        CardToMove back;
        back.set_card_id(step.cardId);
        const int stackPos = qMin(step.data.value(QStringLiteral("stackIndex")).toInt(), int(stack->getCards().size()));
        {
            const Server_AbstractPlayer::CrossOwnerMoves cross(mover);
            mutators::moveCard(mover, ges, table, {&back}, stack, stackPos, 0, false);
        }
        const int restoredId = card ? card->getId() : step.cardId;
        game->setStackSlot(mover->getPlayerId(), restoredId, step.data.value(QStringLiteral("globalIndex")).toInt());
    }
};

} // namespace

std::shared_ptr<const EffectHandler> effecthandlers::makePermanentEntersHandler()
{
    return std::make_shared<PermanentEntersHandler>();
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
    const int globalIndex = game->globalStackIndexOf(caster->getPlayerId(), cardId);

    CardToMove move;
    move.set_card_id(cardId);
    if (mutators::moveCard(caster, ges, stack, {&move}, table, 0, kAutoTableRow) != Response::RespOk) {
        return false;
    }
    ResolveUndoStep step;
    step.kind = ResolveUndoStep::Handler;
    step.handler = kFamily;
    step.playerId = caster->getPlayerId();
    step.cardId = spell->getId();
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
    ResolveUndoStep step;
    step.kind = ResolveUndoStep::Handler;
    step.handler = kFamily;
    step.playerId = spell->getZone()->getPlayer()->getPlayerId(); // whose battlefield it is on now
    step.cardId = spell->getId();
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
    // CURSE-ATTACH: a Curse's `K:Enchant:Player`/`Enchant:Opponent` sets playerTarget with valid == "Player"/
    // "Opponent"; AttachHandler::plan()'s Aura branch attaches it to ctx.targetPlayer instead of a card.
    if (spec.enchants.size() != 1 || !spec.enchants.first().isSupported() || spec.enchants.first().valid.isEmpty() ||
        spec.enchants.first().valid.contains(QLatin1Char('|'))) {
        return false;
    }
    link = rules::ScriptAbility::parse(QStringLiteral("SP$ Attach | ValidTgts$ %1").arg(spec.enchants.first().valid));
    return link.isValid();
}
