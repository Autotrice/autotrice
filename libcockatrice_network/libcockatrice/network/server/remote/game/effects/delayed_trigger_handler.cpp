// DelayedTrigger: the resolve side. The support side is DelayedTriggerSpec in
// libcockatrice/rules/effects/effect_static.cpp. Resolving the link registers a one-shot trigger owned by the link's
// controller as an EffectStatic entry marked `delayed` (server_effect_statics.h). The existing trigger offer path
// offers it when the named phase begins (the trigger line is the link's own SVar, read as a `Mode$ Phase` trigger;
// DELAYED-TRIGGER: or as a `Mode$ ChangesZone` trigger that only a carried card leaving the battlefield sets off), the
// entry then stops offering, and it is removed once that offer has left the stack, at the end of the turn for
// `ThisTurn$`, or when its controller leaves. The cards `RememberObjects$` names travel on the entry and seed the
// offer's Execute chain as `Remembered`. Generic over every card: nothing here looks at a card name.

#include "../effect_handler.h"
#include "../server_card.h"
#include "../server_cardzone.h"
#include "../server_effect_statics.h"
#include "../server_game.h"
#include "../server_player.h"
#include "../server_rules_support.h"

#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effects/effect_static.h>
#include <libcockatrice/rules/valid_selector.h>
#include <libcockatrice/utility/zone_names.h>

namespace
{

const QString kFamily = QStringLiteral("DelayedTrigger");

class DelayedTriggerEffect : public PlannedEffect
{
public:
    DelayedTriggerEffect(Server_Game *_game, const EffectStatic &_entry, const QList<Server_Card *> &_cards)
        : game(_game), entry(_entry), cards(_cards)
    {
    }

    void execute(GameEventStorage &, QList<ResolveUndoStep> &undoSteps) override
    {
        for (const Server_Card *card : cards) {
            const Server_CardZone *zone = card->getZone();
            if (zone) {
                entry.remembered.append({card, card->getId(), zone->getName(), card->getZoneChanges()});
            }
        }
        entry.id = game->addEffectStatic(entry);
        ResolveUndoStep undoStep;
        undoStep.kind = ResolveUndoStep::Handler;
        undoStep.handler = kFamily;
        undoStep.playerId = entry.controllerId;
        undoStep.data.insert(QStringLiteral("effectId"), entry.id);
        undoSteps.append(undoStep);
    }

private:
    Server_Game *game;
    EffectStatic entry;
    QList<Server_Card *> cards;
};

class DelayedTriggerHandler : public EffectHandler
{
public:
    QString family() const override
    {
        return kFamily;
    }

    QStringList apis() const override
    {
        return {QStringLiteral("DelayedTrigger")};
    }

    QString plan(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &out) const override
    {
        const rules::CardFace *spellFace = ctx.spell ? serverrules::faceOf(*ctx.library, ctx.spell) : nullptr;
        const QMap<QString, QString> *svars = ctx.svars ? ctx.svars : spellFace ? &spellFace->svars : nullptr;
        if (!svars) {
            return QStringLiteral("this delayed trigger's script is not known; do it by hand");
        }
        const rules::DelayedTriggerSpec spec = rules::DelayedTriggerSpec::parse(link, *svars);
        if (!spec.supported()) {
            return QStringLiteral("this delayed trigger is done by hand");
        }
        Server_Card *source = ctx.spell && !ctx.spell->isOfferedTrigger() ? ctx.spell : ctx.sourcePermanent;
        if (!source || !source->getZone() || !source->getZone()->getPlayer() || !ctx.caster) {
            return QStringLiteral("the source of this delayed trigger has left; do it by hand");
        }
        const rules::CardFace *sourceFace = serverrules::faceOf(*ctx.library, source);
        if (!sourceFace || sourceFace->svars.value(spec.svar) != svars->value(spec.svar)) {
            return QStringLiteral("the face this delayed trigger comes from is not known; do it by hand");
        }

        QList<Server_Card *> cards;
        const QString filter =
            spec.rememberObjects.startsWith(QLatin1String("Targeted.")) ? spec.rememberObjects.mid(9) : QString();
        if (spec.rememberObjects == QLatin1String("Targeted") ||
            spec.rememberObjects == QLatin1String("ParentTarget") || !filter.isEmpty()) {
            QList<EffectTarget> named = ctx.targets;
            if (named.isEmpty() && (ctx.targetCard || ctx.targetPlayer)) {
                named.append({ctx.targetPlayer, ctx.targetCard, ctx.targetController});
            }
            if (named.isEmpty()) {
                if (!spec.onlyIfRemembered) {
                    return QStringLiteral(
                        "this delayed trigger needs the target of an earlier link, and there is none; do it by hand");
                }
            }
            for (const EffectTarget &target : named) {
                if (!target.card) {
                    return QStringLiteral("this delayed trigger remembers a player; do it by hand");
                }
                if (!filter.isEmpty()) {
                    const QString selector =
                        filter.startsWith(QLatin1String("You")) ? QStringLiteral("Card.") + filter : filter;
                    const rules::Match match = rules::ValidSelector::parse(selector).matches(
                        serverrules::factsOf(*ctx.library, target.card, target.controller == ctx.caster));
                    if (match == rules::Match::Unknown) {
                        return QStringLiteral("can't tell whether this delayed trigger remembers its target; "
                                              "do it by hand");
                    }
                    if (match != rules::Match::Yes) {
                        continue;
                    }
                }
                cards.append(target.card);
            }
        } else if (spec.rememberObjects == QLatin1String("Self")) {
            Server_Card *self = ctx.sourcePermanent ? ctx.sourcePermanent : ctx.spell;
            if (self) {
                cards.append(self);
            }
        } else if (!spec.rememberObjects.isEmpty()) { // Remembered, RememberedLKI
            if (!ctx.remembered || !ctx.remembered->produced) {
                return QStringLiteral(
                    "this delayed trigger uses cards remembered by another effect, which the server doesn't keep; "
                    "do it by hand");
            }
            cards = ctx.remembered->cards;
        }
        if (spec.onlyIfRemembered && cards.isEmpty()) {
            return {}; // "if the card is still there": nothing to carry, nothing is registered
        }

        EffectStatic entry;
        entry.controllerId = ctx.caster->getPlayerId();
        entry.sourcePlayerId = source->getZone()->getPlayer()->getPlayerId();
        entry.sourceCardId = source->getId();
        entry.sourceCard = source;
        entry.triggers = {spec.svar};
        entry.delayed = true;
        entry.duration = spec.thisTurn ? serverrules::Duration() : serverrules::Duration::permanent();
        entry.armed = !spec.nextTurn;
        entry.remembers = !spec.rememberObjects.isEmpty();
        out.effects.append(std::make_shared<DelayedTriggerEffect>(ctx.game, entry, cards));
        return {};
    }

    QString checkUndo(Server_Game *, const ResolveUndoStep &) const override
    {
        return {}; // a trigger that already fired or lapsed leaves nothing to take back
    }

    void undo(Server_Game *game, const ResolveUndoStep &step, GameEventStorage &) const override
    {
        game->removeEffectStaticById(step.data.value(QStringLiteral("effectId")).toInt());
    }
};

} // namespace

std::shared_ptr<const EffectHandler> effecthandlers::makeDelayedTriggerHandler()
{
    return std::make_shared<DelayedTriggerHandler>();
}
