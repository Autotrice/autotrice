// Protection (gain protection from a colour until end of turn): the resolve side. The support side is
// libcockatrice/rules/effects/protection.cpp.
//
// The grant is an until-end-of-turn buff (EndOfTurnBuff::addKeywords "Protection:Card.<Color>") on one permanent,
// cleared by the turn-ended hook with the other buffs. `Gains$ Choice` asks the caster for one colour (PickMode);
// fixed colours (`Gains$ red`, `Gains$ black,red`) grant each. The server does not enforce protection: combat and
// targeting already see the keyword and send the damage or the target to the players by hand. Undo removes the buff.

#include "../effect_handler.h"
#include "../server_card.h"
#include "../server_cardzone.h"
#include "../server_game.h"
#include "../server_player.h"

#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/utility/zone_names.h>

using effecthandlers::nameOf;

// Defined in libcockatrice/rules/effects/protection.cpp, the one reading of `Choices$` the support check also uses.
namespace rules
{
struct ProtectionChoice
{
    QString key;
    QString label;
    QString keyword;
};
bool parseProtectionChoices(const QString &list, QList<ProtectionChoice> &out);
} // namespace rules

namespace
{

const QString kFamily = QStringLiteral("Protection");

QString keywordFor(const QString &color)
{
    return QStringLiteral("Protection:Card.%1").arg(color.at(0).toUpper() + color.mid(1));
}

class GrantProtectionEffect : public PlannedEffect
{
public:
    GrantProtectionEffect(Server_Game *_game, EndOfTurnBuff _buff) : game(_game), buff(std::move(_buff))
    {
    }

    void execute(GameEventStorage &, QList<ResolveUndoStep> &undoSteps) override
    {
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
    EndOfTurnBuff buff;
};

class ProtectionHandler : public EffectHandler
{
public:
    QString family() const override
    {
        return kFamily;
    }

    QStringList apis() const override
    {
        return {QStringLiteral("Protection")};
    }

    QString plan(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &out) const override
    {
        Server_Card *card = nullptr;
        Server_AbstractPlayer *controller = nullptr;
        if (link.has(QStringLiteral("ValidTgts"))) {
            if (!ctx.targeted || !ctx.targetCard || ctx.targetZone != ZoneNames::TABLE) {
                return QStringLiteral("this effect needs a permanent as its target");
            }
            card = ctx.targetCard;
            controller = ctx.targetController;
        } else {
            card = ctx.sourcePermanent;
            if (!card || !card->getZone() || card->getZone()->getName() != ZoneNames::TABLE) {
                return QStringLiteral("the permanent to protect is not on the battlefield; do it by hand");
            }
            controller = card->getZone()->getPlayer();
        }
        if (!controller || (ctx.isLeaving && ctx.isLeaving(card))) {
            return QStringLiteral("%1 is leaving the battlefield; give it protection by hand").arg(nameOf(card));
        }
        const QString gains = link.param(QStringLiteral("Gains")).trimmed();
        QStringList keywords;
        if (gains == QLatin1String("Choice")) {
            QList<rules::ProtectionChoice> options;
            if (!rules::parseProtectionChoices(link.param(QStringLiteral("Choices")), options)) {
                return QStringLiteral("the protection choices are not understood; give protection by hand");
            }
            bool onlyColors = true;
            PromptSpec prompt;
            prompt.kind = PromptSpec::PickMode;
            prompt.min = 1;
            prompt.max = 1;
            for (const rules::ProtectionChoice &choice : options) {
                PromptOption o;
                o.key = choice.key;
                o.label = choice.label;
                prompt.options.append(o);
                onlyColors = onlyColors && choice.keyword.startsWith(QLatin1String("Protection:Card.")) &&
                             choice.key != QLatin1String("colorless");
            }
            prompt.text = onlyColors ? QStringLiteral("Choose a color for protection (%1)").arg(nameOf(card))
                                     : QStringLiteral("Choose a quality for protection (%1)").arg(nameOf(card));
            QStringList keys;
            if (!ctx.ask(prompt, keys)) {
                return {};
            }
            for (const rules::ProtectionChoice &choice : options) {
                if (!keys.isEmpty() && choice.key == keys.first()) {
                    keywords.append(choice.keyword);
                }
            }
        } else {
            for (const QString &part : gains.split(QLatin1Char(','))) {
                if (!part.trimmed().isEmpty()) {
                    keywords.append(keywordFor(part.trimmed()));
                }
            }
        }
        if (keywords.isEmpty()) {
            return QStringLiteral("no color was chosen; give protection by hand");
        }
        EndOfTurnBuff buff;
        buff.targetPlayerId = controller->getPlayerId();
        buff.targetCardId = card->getId();
        buff.sourceName = ctx.spell && !ctx.spell->getFaceDown() ? ctx.spell->getName() : QString();
        buff.addKeywords = keywords;
        out.effects.append(std::make_shared<GrantProtectionEffect>(ctx.game, buff));
        return {};
    }

    QString checkUndo(Server_Game *game, const ResolveUndoStep &step) const override
    {
        for (const EndOfTurnBuff &buff : game->getEotBuffs()) {
            if (buff == step.addedBuffs.value(0)) {
                return {};
            }
        }
        return QStringLiteral("the protection has already ended");
    }

    void undo(Server_Game *game, const ResolveUndoStep &step, GameEventStorage &) const override
    {
        game->removeEotBuffs(step.addedBuffs);
    }
};

} // namespace

std::shared_ptr<const EffectHandler> effecthandlers::makeProtectionHandler()
{
    return std::make_shared<ProtectionHandler>();
}
