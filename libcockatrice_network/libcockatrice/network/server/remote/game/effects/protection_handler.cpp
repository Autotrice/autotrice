// Protection (gain protection from a colour until end of turn): the resolve side. The support side is
// libcockatrice/rules/effects/protection.cpp.
//
// The grant is an until-end-of-turn buff (EndOfTurnBuff::addKeywords "Protection:Card.<Color>") on each permanent,
// cleared by the turn-ended hook with the other buffs. `Gains$ Choice` asks the caster for one colour (PickMode);
// fixed colours (`Gains$ red`, `Gains$ black,red`) grant each. The server does not enforce protection: combat and
// targeting already see the keyword and send the damage or the target to the players by hand. Undo removes the buff.

#include "../effect_handler.h"
#include "../server_card.h"
#include "../server_cardzone.h"
#include "../server_game.h"
#include "../server_player.h"

#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/defined_spec.h>
#include <libcockatrice/rules/protection_choices.h>
#include <libcockatrice/utility/zone_names.h>

using effecthandlers::nameOf;

namespace
{

const QString kFamily = QStringLiteral("Protection");

QString keywordFor(const QString &color)
{
    return QStringLiteral("Protection:Card.%1").arg(color.at(0).toUpper() + color.mid(1));
}

/// The colour a card's colour letter names (`w` -> `red`-style lower case), empty for colourless or unknown.
QString protectionColor(QChar letter)
{
    switch (letter.toUpper().toLatin1()) {
        case 'W':
            return QStringLiteral("white");
        case 'U':
            return QStringLiteral("blue");
        case 'B':
            return QStringLiteral("black");
        case 'R':
            return QStringLiteral("red");
        case 'G':
            return QStringLiteral("green");
        default:
            return {};
    }
}

class GrantProtectionEffect : public PlannedEffect
{
public:
    GrantProtectionEffect(Server_Game *_game, QList<EndOfTurnBuff> _buffs) : game(_game), buffs(std::move(_buffs))
    {
    }

    void execute(GameEventStorage &, QList<ResolveUndoStep> &undoSteps) override
    {
        game->addEotBuffs(buffs);
        ResolveUndoStep undoStep;
        undoStep.kind = ResolveUndoStep::Handler;
        undoStep.handler = kFamily;
        undoStep.playerId = buffs.first().targetPlayerId;
        undoStep.cardId = buffs.first().targetCardId;
        undoStep.addedBuffs = buffs;
        undoSteps.append(undoStep);
    }

private:
    Server_Game *game;
    QList<EndOfTurnBuff> buffs;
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

    /// One choice of color, and every target gains protection from it.
    bool multipleTargets() const override
    {
        return true;
    }

    QString plan(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &out) const override
    {
        QList<QPair<Server_AbstractPlayer *, Server_Card *>> subjects; // (controller, card)
        if (link.has(QStringLiteral("ValidTgts"))) {
            if (!ctx.targeted) {
                return {}; // TargetMin$ 0 with nothing chosen: it resolves doing nothing
            }
            if (!ctx.targetCard || ctx.targetZone != ZoneNames::TABLE) {
                return QStringLiteral("this effect needs a permanent as its target");
            }
            for (const EffectTarget &target : ctx.targets) {
                subjects.append({target.controller, target.card});
            }
            if (subjects.isEmpty()) {
                subjects.append({ctx.targetController, ctx.targetCard});
            }
        } else if (rules::DefinedSpec::parse(link.param(QStringLiteral("Defined"))).kind ==
                   rules::DefinedSpec::Targeted) {
            // `Defined$ Targeted` with no arrow of its own: the target an earlier link of the chain took.
            if (ctx.targets.isEmpty()) {
                if (!ctx.targetCard) {
                    return {}; // TargetMin$ 0 with nothing chosen: nothing to protect
                }
                subjects.append({ctx.targetController, ctx.targetCard});
            } else {
                for (const EffectTarget &target : ctx.targets) {
                    subjects.append({target.controller, target.card});
                }
            }
        } else {
            Server_Card *card = ctx.sourcePermanent;
            if (!card || !card->getZone() || card->getZone()->getName() != ZoneNames::TABLE) {
                return QStringLiteral("the permanent to protect is not on the battlefield; do it by hand");
            }
            subjects.append({card->getZone()->getPlayer(), card});
        }
        QStringList names;
        for (const auto &[controller, card] : subjects) {
            if (!card || !controller || (ctx.isLeaving && ctx.isLeaving(card))) {
                return QStringLiteral("%1 is leaving the battlefield; give it protection by hand")
                    .arg(card ? nameOf(card) : QString());
            }
            names.append(nameOf(card));
        }
        const QString who = names.join(QStringLiteral(", "));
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
            prompt.text = onlyColors ? QStringLiteral("Choose a color for protection (%1)").arg(who)
                                     : QStringLiteral("Choose a quality for protection (%1)").arg(who);
            // CHOOSER-PLAYER-PARAMS-A: `Choser$ Controller` asks the protected permanent's controller for the
            // colour. Several targets with different controllers have no one choice.
            if (link.param(QStringLiteral("Choser")).trimmed() == QLatin1String("Controller")) {
                Server_AbstractPlayer *controller = subjects.first().first;
                for (const auto &subject : subjects) {
                    if (subject.first != controller) {
                        return QStringLiteral("the targets have different controllers; give protection by hand");
                    }
                }
                if (controller && (!ctx.caster || controller->getPlayerId() != ctx.caster->getPlayerId())) {
                    prompt.responderId = controller->getPlayerId();
                }
            }
            QStringList keys;
            if (!ctx.ask(prompt, keys)) {
                return {};
            }
            for (const rules::ProtectionChoice &choice : options) {
                if (!keys.isEmpty() && choice.key == keys.first()) {
                    keywords.append(choice.keyword);
                }
            }
        } else if (gains == QLatin1String("ChosenColor")) {
            // The colour chosen for the source (Floating Shield). A cost may have sacrificed it already, so the
            // ability's stack token keeps the choice (server_abilities.cpp); the source is the fallback.
            QString chosen = ctx.spell ? ctx.spell->getChosenColor().trimmed() : QString();
            if (chosen.isEmpty() && ctx.sourcePermanent) {
                chosen = ctx.sourcePermanent->getChosenColor().trimmed();
            }
            for (const QString &part : chosen.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
                keywords.append(keywordFor(part.trimmed().toLower()));
            }
        } else if (gains.startsWith(QLatin1String("Defined "))) {
            // The triggered card of the event (Opal Titan): protection from each of its colours.
            Server_Card *from = ctx.triggeredCard;
            if (!from) {
                return QStringLiteral("the card this trigger is about is gone; give protection by hand");
            }
            for (const QChar letter : from->getColor()) {
                const QString color = protectionColor(letter);
                if (!color.isEmpty()) {
                    keywords.append(keywordFor(color));
                }
            }
            // A colourless card has no colours: protection from each of them is nothing.
            if (keywords.isEmpty()) {
                return {};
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
        // Duration$ Permanent keeps the protection until the permanent leaves the battlefield; the default is the
        // turn's end.
        if (link.param(QStringLiteral("Duration")).trimmed() == QLatin1String("Permanent")) {
            buff.duration = serverrules::Duration::permanent();
        }
        buff.sourceName = ctx.spell && !ctx.spell->getFaceDown() ? ctx.spell->getName() : QString();
        buff.addKeywords = keywords;
        QList<EndOfTurnBuff> buffs;
        for (const auto &[controller, card] : subjects) {
            buff.targetPlayerId = controller->getPlayerId();
            buff.targetCardId = card->getId();
            buffs.append(buff);
        }
        out.effects.append(std::make_shared<GrantProtectionEffect>(ctx.game, buffs));
        return {};
    }

    QString checkUndo(Server_Game *game, const ResolveUndoStep &step) const override
    {
        for (const EndOfTurnBuff &buff : game->getEotBuffs()) {
            if (step.addedBuffs.contains(buff)) {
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
