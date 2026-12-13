// AlterAttribute (Suspected): the resolve side. The support side is libcockatrice/rules/effects/alter_attribute.cpp.
//
// A suspected permanent has menace and can't block (CR 701.60). The state is Server_Card's `suspected` flag: cleared
// when the permanent leaves the battlefield, sent to clients as ServerInfo_Card.suspected (so a reconnect keeps it),
// captured by undo snapshots, and read by combat (menace in combatKeywordsOf, can't-block in the block command).
// Generic over every card: it reads the link's `Defined$` / `ValidTgts$` and never a card name.
//
// PREPARED-1 (CR 723): `Attributes$ Prepared` gives a permanent that has a prepare spell (a script with
// `AlternateMode:Prepare`) the prepared designation, `Activate$ False` removes it. Server_Card's `prepared` flag:
// cleared when the permanent leaves the battlefield, kept through a change of control, captured by undo snapshots. A
// permanent without a prepare spell, or one that already has the designation, is left alone and nothing is undone for
// it. PREPARED-3: the cast of the copy of the prepare spell (Server_Player::castPreparedFromTable) is undone here too.

#include "../defined_resolver.h"
#include "../effect_handler.h"
#include "../effect_support.h"
#include "../server_card.h"
#include "../server_cardzone.h"
#include "../server_game.h"
#include "../server_gap_recorder.h"
#include "../server_player.h"
#include "../server_prepared.h"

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
const QString kCastKey = QStringLiteral("castPrepared"); ///< PREPARED-3: the step undoes a cast of the prepare spell
const QString kCopyKey = QStringLiteral("copyId");
const QString kPaidKey = QStringLiteral("paid");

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
        if (step.data.value(kCastKey).toBool()) {
            // PREPARED-3: the copy must still be on its caster's stack, its permanent still there and unprepared.
            Server_CardZone *stack = p ? p->getZones().value(ZoneNames::STACK) : nullptr;
            const int copyId = step.data.value(kCopyKey).toInt();
            if (!permanent || permanent->isPrepared()) {
                return QStringLiteral("the permanent that was cast from is no longer unprepared on the battlefield");
            }
            if (!stack || !stack->getCard(copyId)) {
                return QStringLiteral("the copy of the prepare spell is no longer on the stack");
            }
            if (step.data.value(kPaidKey).toBool() && !p->lastPaymentIsFor(copyId)) {
                return QStringLiteral("the payment for the copy of the prepare spell can't be taken back");
            }
            return {};
        }
        if (step.data.value(kAttrKey).toString() == kPrepared) {
            if (!permanent) {
                return QStringLiteral(
                    "a permanent that changed whether it is prepared is no longer on the battlefield");
            }
            if (permanent->isPrepared() == step.data.value(kBeforeKey).toBool()) {
                return QStringLiteral("%1 is no longer as the resolve left it (prepared or not)")
                    .arg(nameOf(permanent));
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

    void undo(Server_Game *game, const ResolveUndoStep &step, GameEventStorage &ges) const override
    {
        Server_Player *p = findLivePlayer(game, step.playerId);
        Server_CardZone *table = p ? p->getZones().value(ZoneNames::TABLE) : nullptr;
        if (step.data.value(kCastKey).toBool()) {
            // PREPARED-3: one unit. The payment goes first (it needs the spell on the stack), then the copy, then the
            // designation comes back.
            Server_CardZone *stack = p ? p->getZones().value(ZoneNames::STACK) : nullptr;
            Server_CardZone *grave = p ? p->getZones().value(ZoneNames::GRAVE) : nullptr;
            const int copyId = step.data.value(kCopyKey).toInt();
            if (p && step.data.value(kPaidKey).toBool()) {
                p->undoLastPaymentFor(copyId, ges);
            }
            if (Server_Card *copy = stack ? stack->getCard(copyId) : nullptr) {
                effectsupport::moveCards(ges, p, stack, {copy}, grave, 0);
            }
            if (Server_Card *permanent = table ? table->getCard(step.cardId) : nullptr) {
                permanent->setPrepared(true);
            }
            return;
        }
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


std::shared_ptr<const EffectHandler> effecthandlers::makeAlterAttributeHandler()
{
    return std::make_shared<AlterAttributeHandler>();
}
