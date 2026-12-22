// ChangeX (DB$ ChangeX): the resolve side. The support side is libcockatrice/rules/script_support.cpp (the link is
// read only when Defined$ is the spell ability a trigger is about).
//
// Rewrites the X of the triggering spell: `Value$` is an integer, or `TriggeredSpellAbility>Count$xPaid/Twice` for
// twice the X that was paid (Unbound Flourishing). The spell's X is set on its stack card, which its own resolution
// (and every `Count$xPaid` reader) sees afterwards. A spell the server charged no X for (getXPaid() < 0) stays manual.
// One undo step puts the old X back; undo refuses once the card has left the stack. Generic: no card name is looked at.

#include "../effect_handler.h"
#include "../server_card.h"
#include "../server_cardzone.h"
#include "../server_game.h"
#include "../server_player.h"

#include <QVariantMap>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/utility/zone_names.h>

namespace
{

const QString kFamily = QStringLiteral("ChangeX");
const QString kOldX = QStringLiteral("oldX");
const QString kCard = QStringLiteral("card");
/// The one non-integer Value$ expression the support check accepts: twice the X paid for the triggering spell.
const QString kTwice = QStringLiteral("TriggeredSpellAbility>Count$xPaid/Twice");

/// The card of @p player's stack with @p cardId, or null.
Server_Card *stackCard(Server_Player *player, int cardId)
{
    Server_CardZone *stack = player ? player->getZones().value(ZoneNames::STACK, nullptr) : nullptr;
    if (!stack) {
        return nullptr;
    }
    for (Server_Card *card : stack->getCards()) {
        if (card->getId() == cardId) {
            return card;
        }
    }
    return nullptr;
}

class ChangeXEffect : public PlannedEffect
{
public:
    ChangeXEffect(Server_Card *_spell, int _oldX, int _newX) : spell(_spell), oldX(_oldX), newX(_newX)
    {
    }

    void execute(GameEventStorage &, QList<ResolveUndoStep> &undoSteps) override
    {
        Server_CardZone *zone = spell ? spell->getZone() : nullptr;
        if (!zone || zone->getName() != QLatin1String(ZoneNames::STACK)) {
            return; // it left the stack while the chain was planned: nothing to change
        }
        spell->setXPaid(newX);
        ResolveUndoStep step;
        step.kind = ResolveUndoStep::Handler;
        step.handler = kFamily;
        step.playerId = zone->getPlayer()->getPlayerId();
        step.data.insert(kCard, spell->getId());
        step.data.insert(kOldX, oldX);
        undoSteps.append(step);
    }

private:
    Server_Card *spell;
    int oldX;
    int newX;
};

class ChangeXHandler : public EffectHandler
{
public:
    QString family() const override
    {
        return kFamily;
    }

    QStringList apis() const override
    {
        return {QStringLiteral("ChangeX")};
    }

    QString plan(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &out) const override
    {
        Server_Card *spell = ctx.triggeredSpell;
        if (!spell || !spell->getZone() || spell->getZone()->getName() != QLatin1String(ZoneNames::STACK)) {
            return QStringLiteral("the triggering spell is no longer on the stack; resolve it by hand");
        }
        const int xPaid = spell->getXPaid();
        if (xPaid < 0) {
            return QStringLiteral("X of %1 is not known; resolve it by hand").arg(effecthandlers::nameOf(spell));
        }
        const QString value = link.param(QStringLiteral("Value")).trimmed();
        int newX = 0;
        bool ok = false;
        newX = value.toInt(&ok);
        if (!ok) {
            if (value == kTwice) {
                newX = xPaid * 2;
            } else {
                return QStringLiteral("this X is not one the server can work out; resolve it by hand");
            }
        }
        out.effects.append(std::make_shared<ChangeXEffect>(spell, xPaid, newX));
        return {};
    }

    QString checkUndo(Server_Game *game, const ResolveUndoStep &step) const override
    {
        Server_Player *player = effecthandlers::findLivePlayer(game, step.playerId);
        if (!player) {
            return QStringLiteral("the player is no longer in the game");
        }
        if (!stackCard(player, step.data.value(kCard).toInt())) {
            return QStringLiteral("the spell is no longer on the stack");
        }
        return {};
    }

    void undo(Server_Game *game, const ResolveUndoStep &step, GameEventStorage &) const override
    {
        Server_Player *player = effecthandlers::findLivePlayer(game, step.playerId);
        if (Server_Card *card = stackCard(player, step.data.value(kCard).toInt())) {
            card->setXPaid(step.data.value(kOldX).toInt());
        }
    }
};

} // namespace

std::shared_ptr<const EffectHandler> effecthandlers::makeChangeXHandler()
{
    return std::make_shared<ChangeXHandler>();
}
