// Debuff: the resolve side. The support side is libcockatrice/rules/effects/debuff.cpp.
//
// The permanent loses keywords until end of turn, until its resolver's next turn, or, with `Duration$ Permanent`,
// until it leaves the battlefield. The loss is an EndOfTurnBuff::removeKeywords entry that combatKeywordsOf (and
// keywordsSoFar for the statics) applies after every grant; the buff is dropped at the turn's end unless it is
// permanent, when the permanent leaves the battlefield, and undone by removing it.
#include "../defined_resolver.h"
#include "../effect_handler.h"
#include "../server_card.h"
#include "../server_cardzone.h"
#include "../server_game.h"
#include "../server_player.h"

#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/defined_spec.h>
#include <libcockatrice/utility/zone_names.h>

using effecthandlers::findLivePlayer;
using effecthandlers::nameOf;

namespace
{

const QString kFamily = QStringLiteral("Debuff");

/// Grants the buff to one permanent. Undo drops it again; it is refused once the buff has lapsed.
class GrantEffect : public PlannedEffect
{
public:
    GrantEffect(Server_Game *_game,
                Server_Card *_card,
                Server_AbstractPlayer *_controller,
                int _casterId,
                const QString &_sourceName,
                const QStringList &_keywords,
                bool _untilNextTurn,
                bool _permanent)
        : game(_game), card(_card), controller(_controller), casterId(_casterId), sourceName(_sourceName),
          keywords(_keywords), untilNextTurn(_untilNextTurn), permanent(_permanent)
    {
    }

    void execute(GameEventStorage &, QList<ResolveUndoStep> &undoSteps) override
    {
        EndOfTurnBuff buff;
        buff.targetPlayerId = controller->getPlayerId();
        buff.targetCardId = card->getId();
        buff.sourceName = sourceName;
        buff.removeKeywords = keywords;
        if (permanent) {
            buff.duration = serverrules::Duration::permanent(); // kept until the permanent leaves the battlefield
        } else if (untilNextTurn) {
            buff.duration = serverrules::Duration::untilTurnOf(casterId); // lapses when the caster's next turn begins
        }
        game->addEotBuffs({buff});
        ResolveUndoStep undoStep;
        undoStep.kind = ResolveUndoStep::Handler;
        undoStep.handler = kFamily;
        undoStep.playerId = buff.targetPlayerId;
        undoStep.cardId = buff.targetCardId;
        undoStep.addedBuffs = {buff};
        undoSteps.append(undoStep);
    }

private:
    Server_Game *game;
    Server_Card *card;
    Server_AbstractPlayer *controller;
    int casterId;
    QString sourceName;
    QStringList keywords;
    bool untilNextTurn;
    bool permanent;
};

class Handler : public EffectHandler
{
public:
    QString family() const override
    {
        return kFamily;
    }

    QStringList apis() const override
    {
        return {QStringLiteral("Debuff")};
    }

    QString plan(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &out) const override
    {
        QList<EffectTarget> subjects;
        const QString defined = link.param(QStringLiteral("Defined")).trimmed();
        if (link.has(QStringLiteral("ValidTgts"))) {
            if (!ctx.targeted || !ctx.targetCard || ctx.targetZone != ZoneNames::TABLE) {
                return QStringLiteral("this effect needs a permanent as its target");
            }
            subjects.append({nullptr, ctx.targetCard, ctx.targetController});
        } else if (!defined.isEmpty() && defined != QLatin1String("Self")) {
            if (const QString reason =
                    definedresolver::resolveCards(rules::DefinedSpec::parse(defined), ctx, ZoneNames::TABLE, subjects);
                !reason.isEmpty()) {
                return reason;
            }
        } else {
            Server_Card *card = ctx.sourcePermanent;
            if (!card || !card->getZone() || card->getZone()->getName() != ZoneNames::TABLE) {
                return QStringLiteral("the permanent is not on the battlefield; do it by hand");
            }
            subjects.append({nullptr, card, qobject_cast<Server_Player *>(card->getZone()->getPlayer())});
        }
        for (const EffectTarget &each : subjects) {
            if (!each.card || !each.controller || !ctx.caster) {
                return QStringLiteral("the permanent is not on the battlefield; do it by hand");
            }
            if (ctx.isLeaving && ctx.isLeaving(each.card)) {
                return QStringLiteral("%1 is leaving the battlefield; do it by hand").arg(nameOf(each.card));
            }
        }
        QStringList keywords;
        for (const QString &part :
             link.param(QStringLiteral("Keywords")).split(QStringLiteral(" & "), Qt::SkipEmptyParts)) {
            keywords.append(part.trimmed());
        }
        if (keywords.isEmpty()) {
            return QStringLiteral("this effect names no keyword to remove");
        }
        const QString duration = link.param(QStringLiteral("Duration")).trimmed();
        const bool untilNextTurn = duration == QLatin1String("UntilYourNextTurn");
        const bool permanent = duration == QLatin1String("Permanent");
        const QString source = ctx.spell && !ctx.spell->getFaceDown() ? ctx.spell->getName() : QString();
        for (const EffectTarget &each : subjects) {
            out.effects.append(std::make_shared<GrantEffect>(ctx.game, each.card, each.controller,
                                                             ctx.caster->getPlayerId(), source, keywords, untilNextTurn,
                                                             permanent));
        }
        return {};
    }

    QString checkUndo(Server_Game *game, const ResolveUndoStep &step) const override
    {
        for (const EndOfTurnBuff &buff : game->getEotBuffs()) {
            if (buff == step.addedBuffs.value(0)) {
                return {};
            }
        }
        return QStringLiteral("the keyword loss has already lapsed or been undone");
    }

    void undo(Server_Game *game, const ResolveUndoStep &step, GameEventStorage &) const override
    {
        game->removeEotBuffs(step.addedBuffs);
    }
};

} // namespace

std::shared_ptr<const EffectHandler> effecthandlers::makeDebuffHandler()
{
    return std::make_shared<Handler>();
}
