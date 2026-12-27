// Debuff: the resolve side. The support side is libcockatrice/rules/effects/debuff.cpp.
//
// The permanent loses keywords until end of turn, until its resolver's next turn, or, with `Duration$ Permanent`,
// until it leaves the battlefield. The loss is an EndOfTurnBuff::removeKeywords entry that combatKeywordsOf (and
// keywordsSoFar for the statics) applies after every grant; the buff is dropped at the turn's end unless it is
// permanent, when the permanent leaves the battlefield, and undone by removing it.
#include "../defined_resolver.h"
#include "../effect_handler.h"
#include "../effect_support.h"
#include "../server_card.h"
#include "../server_cardzone.h"
#include "../server_game.h"
#include "../server_gap_recorder.h"
#include "../server_player.h"
#include "../server_rules_support.h"

#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/defined_spec.h>
#include <libcockatrice/rules/valid_selector.h>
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

const QString kPowerFamily = QStringLiteral("ExchangePower");

/// Exchanges two permanents' powers until end of combat. Undo drops both buffs.
class ExchangePowerEffect : public PlannedEffect
{
public:
    ExchangePowerEffect(Server_Game *_game, QList<EndOfTurnBuff> _buffs) : game(_game), buffs(std::move(_buffs))
    {
    }

    void execute(GameEventStorage &, QList<ResolveUndoStep> &undoSteps) override
    {
        game->addEotBuffs(buffs);
        ResolveUndoStep step;
        step.kind = ResolveUndoStep::Handler;
        step.handler = kPowerFamily;
        step.playerId = buffs.value(0).targetPlayerId;
        step.cardId = buffs.value(0).targetCardId;
        step.addedBuffs = buffs;
        undoSteps.append(step);
    }

private:
    Server_Game *game;
    QList<EndOfTurnBuff> buffs;
};

class ExchangePowerHandler : public EffectHandler
{
public:
    QString family() const override
    {
        return kPowerFamily;
    }

    QStringList apis() const override
    {
        return {QStringLiteral("ExchangePower")};
    }

    QString plan(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &out) const override
    {
        auto onBattlefield = [](const Server_Card *card) { return serverrules::onBattlefield(card); };
        Server_Card *a = ctx.sourcePermanent;
        Server_Card *b = ctx.targetCard;
        if (!onBattlefield(a) || !onBattlefield(b)) {
            out.counts = false; // nothing to exchange
            return {};
        }
        if (!ctx.library) {
            return refuseExchangePower(ctx, link, a);
        }
        Server_Player *ac = qobject_cast<Server_Player *>(a->getZone()->getPlayer());
        Server_Player *bc = ctx.targetController;
        if (!ac || !bc) {
            out.counts = false;
            return {};
        }
        const rules::CardFacts af = serverrules::factsOf(*ctx.library, a, ac == ctx.caster);
        const rules::CardFacts bf = serverrules::factsOf(*ctx.library, b, bc == ctx.caster);
        if (!af.powerKnown || !bf.powerKnown) {
            return refuseExchangePower(ctx, link, !af.powerKnown ? a : b);
        }
        const QString sourceName = ctx.spell && !ctx.spell->getFaceDown() ? ctx.spell->getName() : QString();
        EndOfTurnBuff toA;
        toA.targetPlayerId = ac->getPlayerId();
        toA.targetCardId = a->getId();
        toA.sourceName = sourceName;
        toA.setsPT = true;
        toA.setsPower = true;
        toA.setsToughness = false;
        toA.setPower = bf.power;
        toA.duration = serverrules::Duration::endOfCombat();
        EndOfTurnBuff toB = toA;
        toB.targetPlayerId = bc->getPlayerId();
        toB.targetCardId = b->getId();
        toB.setPower = af.power;
        out.effects.append(std::make_shared<ExchangePowerEffect>(ctx.game, QList<EndOfTurnBuff>{toA, toB}));
        return {};
    }

    QString checkUndo(Server_Game *game, const ResolveUndoStep &step) const override
    {
        for (const EndOfTurnBuff &buff : step.addedBuffs) {
            bool found = false;
            for (const EndOfTurnBuff &live : game->getEotBuffs()) {
                found = found || live == buff;
            }
            if (!found) {
                return QStringLiteral("the power exchange has already lapsed or been undone");
            }
        }
        return {};
    }

    void undo(Server_Game *game, const ResolveUndoStep &step, GameEventStorage &) const override
    {
        game->removeEotBuffs(step.addedBuffs);
    }

private:
    static QString
    refuseExchangePower(const EffectPlanContext &ctx, const rules::ScriptAbility &link, const Server_Card *card)
    {
        const QString why = QStringLiteral("the power of %1 is not known; do it by hand").arg(nameOf(card));
        gaplog::recordGap(ctx.game, QStringLiteral("refused:resolve"), nameOf(ctx.spell), {}, link.api, why,
                          QStringLiteral("resolve"));
        return why;
    }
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
        }
        QList<EffectTarget> live;
        if (const QString reason = effectsupport::liveSubjects(ctx, subjects, effectsupport::LeavingPolicy::Refuse,
                                                               QStringLiteral("do it"), live);
            !reason.isEmpty()) {
            return reason;
        }
        subjects = live;
        QStringList keywords;
        for (const QString &part :
             link.param(QStringLiteral("Keywords")).split(QStringLiteral(" & "), Qt::SkipEmptyParts)) {
            keywords.append(part.trimmed());
        }
        // AllSuffixKeywords$ walk: the shared removal matcher takes every keyword ending with the suffix, so the
        // family is stored as one marker and stays dynamic for keywords granted later.
        for (const QString &part :
             link.param(QStringLiteral("AllSuffixKeywords")).split(QLatin1Char('&'), Qt::SkipEmptyParts)) {
            if (const QString suffix = part.trimmed(); !suffix.isEmpty()) {
                keywords.append(QStringLiteral("AllSuffixKeywords:") + suffix);
            }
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

std::shared_ptr<const EffectHandler> effecthandlers::makeExchangePowerHandler()
{
    return std::make_shared<ExchangePowerHandler>();
}
