// Regenerate: the resolve side. The support side is libcockatrice/rules/effects/regenerate.cpp.
//
// A regeneration shield is an until-end-of-turn buff (EndOfTurnBuff::regenShield) on one permanent, cleared by the
// turn-ended hook with the other buffs. The resolver's lethal-damage and Destroy paths use one up (see
// regenerateCard() in server_card_effects.cpp): the permanent is tapped and healed instead of destroyed, unless the
// destruction says it can't be regenerated. This handler grants the shield and undoes both that grant and a use.

#include "../defined_resolver.h"
#include "../effect_handler.h"
#include "../effect_support_utils.h"
#include "../server_card.h"
#include "../server_cardzone.h"
#include "../server_combat.h"
#include "../server_game.h"
#include "../server_gap_recorder.h"
#include "../server_mutators.h"
#include "../server_player.h"
#include "../server_rules_support.h"

#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/defined_spec.h>
#include <libcockatrice/rules/link_specs/regenerate_link_spec.h>
#include <libcockatrice/utility/zone_names.h>

using effecthandlers::nameOf;

namespace
{

const QString kFamily = QStringLiteral("Regenerate");
const QString kMode = QStringLiteral("mode");
const QString kGrant = QStringLiteral("grant");

/// Puts a regeneration shield on one permanent until end of turn (with its `RegenerationAbility$` follow-up, if any).
class GrantShieldEffect : public PlannedEffect
{
public:
    GrantShieldEffect(Server_Game *_game,
                      Server_Card *_card,
                      Server_AbstractPlayer *_controller,
                      const QString &_sourceName,
                      const QString &_followUp,
                      const QString &_face,
                      int _casterId,
                      const QPointer<QObject> &_sourceCard)
        : game(_game), card(_card), controller(_controller), sourceName(_sourceName), followUp(_followUp), face(_face),
          casterId(_casterId), sourceCard(_sourceCard)
    {
    }

    void execute(GameEventStorage &, QList<ResolveUndoStep> &undoSteps) override
    {
        EndOfTurnBuff shield;
        shield.targetPlayerId = controller->getPlayerId();
        shield.targetCardId = card->getId();
        shield.targetCard = card; // the object, kept across a later control change (which gives it a new id)
        shield.sourceName = sourceName;
        shield.regenShield = true;
        shield.regenFollowUpSvar = followUp;
        shield.regenFollowUpFace = face;
        shield.regenFollowUpCasterId = casterId;
        shield.regenFollowUpSource = sourceCard;
        effecthandlers::addBuffsWithUndo(game, {shield}, kFamily, undoSteps).data.insert(kMode, kGrant);
    }

private:
    Server_Game *game;
    Server_Card *card;
    Server_AbstractPlayer *controller;
    QString sourceName;
    QString followUp;
    QString face;
    int casterId;
    QPointer<QObject> sourceCard;
};

class RegenerateHandler : public EffectHandler
{
public:
    QString family() const override
    {
        return kFamily;
    }

    QStringList apis() const override
    {
        return {QStringLiteral("Regenerate")};
    }

    QString plan(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &out) const override
    {
        // t8-488: RegenerationAbility$ is carried on the shield and run once the shield is used (after the destroy
        // finishes). Its SVar has to be readable now; the chain itself is judged by the support check.
        const QString followUp = rules::RegenerateLinkSpec(link).regenerationAbility().trimmed();
        if (!followUp.isEmpty() && (!ctx.svars || !ctx.svars->contains(followUp))) {
            const QString reason =
                QStringLiteral("the regeneration follow-up (%1) is missing from the card").arg(followUp);
            gaplog::noteResolveGap(ctx.game, QStringLiteral("refused:resolve"), nameOf(ctx.spell), {}, link.api, reason,
                                   QStringLiteral("resolve"));
            return reason;
        }
        // RememberObjects$ that feeds the follow-up needs the shield to carry remembered objects; the support check
        // refuses it, and so does this.
        if (rules::RegenerateLinkSpec(link).hasRememberObjects()) {
            const QString reason =
                QStringLiteral("Regenerate RememberObjects is not resolved by the server yet; do it by hand");
            gaplog::noteResolveGap(ctx.game, QStringLiteral("refused:resolve"), nameOf(ctx.spell), {}, link.api, reason,
                                   QStringLiteral("resolve"));
            return reason;
        }
        QList<EffectTarget> subjects;
        if (rules::RegenerateLinkSpec(link).hasValidTgts()) {
            if (!ctx.targeted || !ctx.targetCard || ctx.targetZone != ZoneNames::TABLE) {
                return QStringLiteral("this effect needs a permanent as its target");
            }
            subjects.append({nullptr, ctx.targetCard, ctx.targetController});
        } else if (rules::RegenerateLinkSpec(link).hasDefined() &&
                   rules::RegenerateLinkSpec(link).defined().trimmed() != QLatin1String("Self")) {
            // COMBAT-REQS: Enchanted, Equipped, ParentTarget, Remembered, `Valid <selector>`: one shield each.
            if (const QString reason = definedresolver::resolveCards(
                    rules::DefinedSpec::parse(rules::RegenerateLinkSpec(link).defined().trimmed()), ctx,
                    ZoneNames::TABLE, subjects);
                !reason.isEmpty()) {
                return reason;
            }
        } else {
            Server_Card *card = ctx.sourcePermanent;
            if (!card || !card->getZone() || card->getZone()->getName() != ZoneNames::TABLE) {
                return QStringLiteral("the permanent to regenerate is not on the battlefield; do it by hand");
            }
            subjects.append({nullptr, card, qobject_cast<Server_Player *>(card->getZone()->getPlayer())});
        }
        const QString source = ctx.sourceLabel();
        // The follow-up is read from the source's face: the permanent an ability is on, or the spell's card (it may
        // have left the stack by the time the shield is used, so only its id is kept).
        const QString followUpFace = ctx.spell ? ctx.spell->getActiveFace() : QString();
        const QPointer<QObject> followUpSource =
            ctx.sourcePermanent ? QPointer<QObject>(ctx.sourcePermanent) : QPointer<QObject>(ctx.spell);
        const int casterId = ctx.caster ? ctx.caster->getPlayerId() : -1;
        for (const EffectTarget &each : subjects) {
            if (!each.card || !each.controller) {
                return QStringLiteral("the permanent to regenerate is not on the battlefield; do it by hand");
            }
        }
        QList<EffectTarget> live;
        if (const QString reason = effectsupport::liveSubjects(ctx, subjects, effectsupport::LeavingPolicy::Refuse,
                                                               QStringLiteral("regenerate it"), live);
            !reason.isEmpty()) {
            return reason;
        }
        for (const EffectTarget &each : live) {
            out.effects.append(std::make_shared<GrantShieldEffect>(ctx.game, each.card, each.controller, source,
                                                                   followUp, followUpFace, casterId, followUpSource));
        }
        return {};
    }

    QString checkUndo(Server_Game *game, const ResolveUndoStep &step) const override
    {
        if (step.data.value(kMode).toString() == kGrant) {
            // The shield is gone once it was used (or the turn ended, or its permanent left).
            for (const EndOfTurnBuff &buff : game->buffs().getEotBuffs()) {
                if (buff == step.addedBuffs.value(0)) {
                    return {};
                }
            }
            return QStringLiteral("the regeneration shield has already been used or has expired");
        }
        if (!recordedCard(game, step)) {
            return QStringLiteral("a regenerated permanent is no longer on the battlefield");
        }
        return {};
    }

    /// The card a consume step regenerated, in whatever zone it is now: a later step of the same resolve may have moved
    /// it, and that step's undo puts it back first. A follow-up may have changed its controller, which gives the card a
    /// new id but keeps the object (CR 400.7), so it is looked up by the object the step recorded; the old id is no
    /// identity (ids are reused).
    static Server_Card *recordedCard(Server_Game *game, const ResolveUndoStep &step)
    {
        const quintptr serial = quintptr(step.data.value(QStringLiteral("cardSerial")).toULongLong());
        if (Server_Card *bySerial = serverrules::findCardBySerial(game, serial)) {
            return bySerial;
        }
        const auto recorded = step.data.value(QStringLiteral("card")).value<QPointer<QObject>>();
        const auto *object = qobject_cast<Server_Card *>(recorded.data());
        return object ? serverrules::findCardByObject(game, object) : nullptr;
    }

    /// The permanent to act on when the step is undone: null when the card has left the battlefield since, also if it
    /// came back (a new object, which undo leaves alone).
    static Server_Card *subjectOf(Server_Game *game, const ResolveUndoStep &step)
    {
        Server_Card *card = recordedCard(game, step);
        const int zoneChanges = step.data.value(QStringLiteral("zoneChanges")).toInt();
        return card && card->getZoneChanges() == zoneChanges ? card : nullptr;
    }

    void undo(Server_Game *game, const ResolveUndoStep &step, GameEventStorage &ges) const override
    {
        if (step.data.value(kMode).toString() == kGrant) {
            game->buffs().removeEotBuffs(step.addedBuffs);
            return;
        }
        // A use of the shield: untap and re-mark the damage as it was, and give the shield back.
        Server_Card *permanent = subjectOf(game, step);
        Server_Player *p = permanent && permanent->getZone()
                               ? qobject_cast<Server_Player *>(permanent->getZone()->getPlayer())
                               : nullptr;
        if (!p) {
            return;
        }
        // The card may have a new id (a follow-up changed its controller): undo acts on where it is now.
        const int currentId = permanent->getId();
        if (!step.tappedBefore && permanent->getTapped()) {
            mutators::setCardTapped(p, ges, currentId, false, false);
        }
        if (step.delta > 0) {
            mutators::setCardDamage(p, ges, currentId, permanent->getDamage() + step.delta);
        }
        if (step.combatBefore) {
            game->getCombat() = *step.combatBefore;
            if (step.data.value(QStringLiteral("wasAttacking")).toBool() && !permanent->getAttacking()) {
                p->setCardAttrHelper(ges, p->getPlayerId(), ZoneNames::TABLE, currentId, AttrAttacking,
                                     QStringLiteral("1"));
            }
            combat::sendChanged(game, ges);
        }
        // The shield goes back on the permanent where it is now: the recorded place may be an old id.
        for (EndOfTurnBuff shield : step.addedBuffs) {
            shield.targetPlayerId = p->getPlayerId();
            shield.targetCardId = currentId;
            shield.targetCard = permanent;
            effecthandlers::detail::addEotBuffs(game, {shield});
        }
    }
};

} // namespace

std::shared_ptr<const EffectHandler> effecthandlers::makeRegenerateHandler()
{
    return std::make_shared<RegenerateHandler>();
}
