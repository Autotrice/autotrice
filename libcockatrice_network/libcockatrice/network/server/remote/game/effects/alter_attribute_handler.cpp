// AlterAttribute (Suspected): the resolve side. The support side is libcockatrice/rules/effects/alter_attribute.cpp.
//
// A suspected permanent has menace and can't block (CR 701.60). The state is Server_Card's `suspected` flag: cleared
// when the permanent leaves the battlefield, sent to clients as ServerInfo_Card.suspected (so a reconnect keeps it),
// captured by undo snapshots, and read by combat (menace in combatKeywordsOf, can't-block in the block command).
// Generic over every card: it reads the link's `Defined$` / `ValidTgts$` and never a card name.
//
// PREPARED-1 (CR 723): `Attributes$ Prepared` gives a permanent that has a prepare spell (a script with
// `AlternateMode:Prepare`) the prepared designation, `Activate$ False` removes it. Server_Card's `prepared` flag: cleared
// when the permanent leaves the battlefield, kept through a change of control, captured by undo snapshots. A permanent
// without a prepare spell, or one that already has the designation, is left alone and nothing is undone for it.
// Casting the copy of the prepare spell stays manual: becoming prepared logs that and records a gap.

#include "../defined_resolver.h"
#include "../effect_handler.h"
#include "../server_card.h"
#include "../server_cardzone.h"
#include "../server_game.h"
#include "../server_gap_recorder.h"
#include "../server_player.h"

#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/defined_spec.h>
#include <libcockatrice/utility/zone_names.h>

using effecthandlers::findLivePlayer;
using effecthandlers::nameOf;

namespace
{

const QString kFamily = QStringLiteral("AlterAttribute");

const QString kAttrKey = QStringLiteral("attribute");
const QString kBeforeKey = QStringLiteral("before");
const QString kPrepared = QStringLiteral("Prepared");

/// CR 723.2a: whether @p card is a permanent with a prepare spell. A copy has its copied card's (723.2b); a token made
/// from a script, a face-down permanent and a card the library does not know have none.
bool hasPrepareSpell(const rules::CardScriptLibrary *library, const Server_Card *card)
{
    if (!library || card->getFaceDown()) {
        return false;
    }
    QString name = card->getName();
    if (!card->getCopyOf().isEmpty()) {
        name = card->getCopyOf();
    } else if (!card->getTokenScript().isEmpty()) {
        return false;
    }
    const auto lookup = library->find(name);
    return lookup && lookup.script->alternateMode == QLatin1String("Prepare") && lookup.script->faces.size() >= 2;
}

/// Gives one permanent the prepared designation or takes it away (CR 723.3a, 723.3b). Nothing changes (and nothing is
/// undone) for one that already is, is not, or has no prepare spell.
class PrepareEffect : public PlannedEffect
{
public:
    PrepareEffect(Server_AbstractPlayer *_controller,
                  Server_Card *_card,
                  bool _prepare,
                  const rules::CardScriptLibrary *_library)
        : controller(_controller), card(_card), prepare(_prepare), library(_library)
    {
    }

    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &undoSteps) override
    {
        Server_CardZone *table = controller->getZones().value(ZoneNames::TABLE);
        if (!table || table->getCard(card->getId()) != card || card->isPrepared() == prepare ||
            (prepare && !hasPrepareSpell(library, card))) {
            return;
        }
        card->setPrepared(prepare);
        ResolveUndoStep undoStep;
        undoStep.kind = ResolveUndoStep::Handler;
        undoStep.handler = kFamily;
        undoStep.playerId = controller->getPlayerId();
        undoStep.cardId = card->getId();
        undoStep.data.insert(kAttrKey, kPrepared);
        undoStep.data.insert(kBeforeKey, !prepare);
        undoSteps.append(undoStep);
        if (prepare) {
            // 723.3c: the copy of the prepare spell may be cast while this lasts; the server does not cast it yet.
            gaplog::recordGap(controller->getGame(), QStringLiteral("partial:prepared-cast-copy"), card->getName(),
                              QStringLiteral("AlterAttribute"), QStringLiteral("AlterAttribute"),
                              QStringLiteral("prepared: the copy of the prepare spell is cast by hand"),
                              QStringLiteral("resolve"));
            Event_GameLogNotice notice;
            notice.set_notice_type(Event_GameLogNotice::CARD_PARTIALLY_RESOLVED);
            notice.set_card_id(card->getId());
            notice.set_card_name(nameOf(card).toStdString());
            notice.set_reason(
                QStringLiteral("%1 is prepared: its copy may be cast by hand").arg(nameOf(card)).toStdString());
            ges.enqueueGameEvent(notice, controller->getPlayerId());
        }
    }

private:
    Server_AbstractPlayer *controller;
    Server_Card *card;
    bool prepare;
    const rules::CardScriptLibrary *library;
};

/// Makes one permanent suspected. Nothing changes (and nothing is undone) for one that already is.
class SuspectEffect : public PlannedEffect
{
public:
    SuspectEffect(Server_AbstractPlayer *_controller, Server_Card *_card) : controller(_controller), card(_card)
    {
    }

    void execute(GameEventStorage &, QList<ResolveUndoStep> &undoSteps) override
    {
        Server_CardZone *table = controller->getZones().value(ZoneNames::TABLE);
        if (!table || table->getCard(card->getId()) != card || card->isSuspected()) {
            return;
        }
        card->setSuspected(true);
        ResolveUndoStep undoStep;
        undoStep.kind = ResolveUndoStep::Handler;
        undoStep.handler = kFamily;
        undoStep.playerId = controller->getPlayerId();
        undoStep.cardId = card->getId();
        undoSteps.append(undoStep);
    }

private:
    Server_AbstractPlayer *controller;
    Server_Card *card;
};

class AlterAttributeHandler : public EffectHandler
{
public:
    QString family() const override
    {
        return kFamily;
    }

    QStringList apis() const override
    {
        return {QStringLiteral("AlterAttribute")};
    }

    QString plan(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &out) const override
    {
        const QString attribute = link.param(QStringLiteral("Attributes")).trimmed();
        const bool suspect = attribute == QLatin1String("Suspected") && !link.has(QStringLiteral("Activate"));
        const bool prepared = attribute == kPrepared;
        const bool unprepare = prepared && link.param(QStringLiteral("Activate")).trimmed() == QLatin1String("False");
        if (!suspect && !(prepared && (!link.has(QStringLiteral("Activate")) || unprepare))) {
            return QStringLiteral("this change is done by hand");
        }
        QList<EffectTarget> subjects;
        if (link.has(QStringLiteral("ValidTgts"))) {
            if (!ctx.targeted || !ctx.targetCard) {
                if (link.param(QStringLiteral("TargetMin")).trimmed() == QLatin1String("0")) {
                    return {}; // "up to one target" with none chosen
                }
                return QStringLiteral("this effect needs a permanent as its target");
            }
            if (ctx.targetZone != ZoneNames::TABLE) {
                return QStringLiteral("this effect needs a permanent as its target");
            }
            subjects.append({nullptr, ctx.targetCard, ctx.targetController});
        } else {
            const QString defined =
                link.has(QStringLiteral("Defined")) ? link.param(QStringLiteral("Defined")) : QStringLiteral("Self");
            if (const QString reason =
                    definedresolver::resolveCards(rules::DefinedSpec::parse(defined), ctx, ZoneNames::TABLE, subjects);
                !reason.isEmpty()) {
                return reason;
            }
        }
        QList<std::shared_ptr<PlannedEffect>> planned;
        for (const EffectTarget &subject : subjects) {
            Server_Card *card = subject.card;
            Server_AbstractPlayer *controller = subject.controller;
            if (!card || !controller || (ctx.isLeaving && ctx.isLeaving(card))) {
                return QStringLiteral("%1 is leaving the battlefield; suspect it by hand").arg(nameOf(card));
            }
            if (prepared) {
                planned.append(std::make_shared<PrepareEffect>(controller, card, !unprepare, ctx.library));
            } else {
                planned.append(std::make_shared<SuspectEffect>(controller, card));
            }
        }
        for (const auto &effect : planned) {
            out.effects.append(effect);
        }
        return {};
    }

    QString checkUndo(Server_Game *game, const ResolveUndoStep &step) const override
    {
        Server_Player *p = findLivePlayer(game, step.playerId);
        Server_CardZone *table = p ? p->getZones().value(ZoneNames::TABLE) : nullptr;
        const Server_Card *permanent = table ? table->getCard(step.cardId) : nullptr;
        if (step.data.value(kAttrKey).toString() == kPrepared) {
            if (!permanent) {
                return QStringLiteral("a permanent that changed whether it is prepared is no longer on the battlefield");
            }
            if (permanent->isPrepared() == step.data.value(kBeforeKey).toBool()) {
                return QStringLiteral("%1 is no longer as the resolve left it (prepared or not)").arg(nameOf(permanent));
            }
            return {};
        }
        if (!permanent) {
            return QStringLiteral("a suspected permanent is no longer on the battlefield");
        }
        if (!permanent->isSuspected()) {
            return QStringLiteral("%1 is no longer suspected").arg(nameOf(permanent));
        }
        return {};
    }

    void undo(Server_Game *game, const ResolveUndoStep &step, GameEventStorage &) const override
    {
        Server_Player *p = findLivePlayer(game, step.playerId);
        Server_CardZone *table = p ? p->getZones().value(ZoneNames::TABLE) : nullptr;
        if (Server_Card *permanent = table ? table->getCard(step.cardId) : nullptr) {
            if (step.data.value(kAttrKey).toString() == kPrepared) {
                permanent->setPrepared(step.data.value(kBeforeKey).toBool());
                return;
            }
            permanent->setSuspected(false);
        }
    }
};

} // namespace

std::shared_ptr<const EffectHandler> effecthandlers::makeAlterAttributeHandler()
{
    return std::make_shared<AlterAttributeHandler>();
}
