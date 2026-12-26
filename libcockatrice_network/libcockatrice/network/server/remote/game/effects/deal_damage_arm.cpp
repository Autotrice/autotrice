// DAMAGE-PARAMS: `ReplaceDyingDefined$` on DealDamage and DamageAll ("If that creature would die this turn, exile it
// instead"). The server-side state is an EndOfTurnBuff::exileIfDies on the card, added by an ordinary Pump step (so
// undo removes it), kept in the game with the other until-end-of-turn buffs (server-only, so a reconnect needs nothing
// and the turn's end, or the card leaving the battlefield, drops it). effectsupport::moveVerdict reads it for every
// later death. Deaths inside this same resolve are planned before the buff exists, so planDyingExile also remembers the
// creatures in PlanArmContext::dyingExile and the lethal-damage pass sends those to exile through leaveOrExile.
#include "../defined_resolver.h"
#include "../server_card.h"
#include "../server_cardzone.h"
#include "../server_game.h"
#include "../server_player.h"
#include "../server_rules_support.h"
#include "resolve_arms.h"

#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/defined_spec.h>
#include <libcockatrice/rules/valid_selector.h>

namespace resolvearms
{

bool resolveDamageDefinedCards(const PlanArmContext &arm,
                               const QString &defined,
                               QList<EffectTarget> &out,
                               QString &reason)
{
    // DAMAGE-DEFINED: the card-valued Defined$ forms (DEFINED-S1) DealDamage reads besides Targeted and
    // TriggeredTarget, which the resolver keeps handling itself (allTargets / triggeredTargetPermanent).
    // script_support.cpp keeps the chain manual for every other DefinedSpec::Kind, so false here always means "ask
    // damagePlayers instead".
    const rules::DefinedSpec spec = rules::DefinedSpec::parse(defined);
    using Kind = rules::DefinedSpec::Kind;
    if (!spec.usesParentTarget() && spec.kind != Kind::Self && spec.kind != Kind::Enchanted &&
        spec.kind != Kind::Equipped && spec.kind != Kind::Remembered && spec.kind != Kind::ChosenCard &&
        spec.kind != Kind::ValidCards && spec.kind != Kind::Triggered && spec.kind != Kind::TriggeredAttacker &&
        spec.kind != Kind::TriggeredBlocker) {
        return false;
    }
    reason = definedresolver::resolveCards(spec, arm.handlerContext, ZoneNames::TABLE, out);
    return true;
}

QString planDyingExile(PlanArmContext &arm, const rules::ScriptAbility &link)
{
    const QString who = link.param(QStringLiteral("ReplaceDyingDefined")).trimmed();
    if (who.isEmpty()) {
        return {};
    }
    // ReplaceDyingCondition$ Kicked: the exile rider only applies when the spell was kicked (Scorching Lava).
    if (link.param(QStringLiteral("ReplaceDyingCondition")).trimmed() == QLatin1String("Kicked")) {
        const auto *spell = arm.handlerContext.spell;
        if (!spell || spell->getTimesKicked() < 0) {
            return QStringLiteral("ReplaceDyingCondition$ Kicked: whether the spell was kicked is unknown; resolve it "
                                  "by hand");
        }
        if (spell->getTimesKicked() == 0) {
            return {};
        }
    }
    // A `.Creature` suffix names the creatures among the targets: mark only those.
    const QString cardSet = who.section(QLatin1Char('.'), 0, 0);
    const bool creaturesOnly = who.section(QLatin1Char('.'), 1).trimmed() == QLatin1String("Creature");
    const bool remembered = cardSet == QLatin1String("Remembered");
    const bool targeted = cardSet == QLatin1String("Targeted") || cardSet == QLatin1String("ThisTargetedCard");
    if (!remembered && !targeted) {
        return QStringLiteral("ReplaceDyingDefined$ %1 is not read by the server; resolve it by hand").arg(who);
    }
    static const rules::ValidSelector creature = rules::ValidSelector::parse(QStringLiteral("Creature"));
    QList<std::pair<Server_Card *, Server_Player *>> marked;
    auto onBattlefield = [](Server_Card *c) {
        return c && c->getZone() && c->getZone()->getName() == QLatin1String(ZoneNames::TABLE);
    };
    auto isCreature = [&](Server_Card *c) {
        return creature.matches(serverrules::factsOf(arm.library, c, false)) == rules::Match::Yes;
    };
    if (link.api == QLatin1String("DamageAll")) {
        if (!remembered) {
            return QStringLiteral("DamageAll names no targets for ReplaceDyingDefined$ %1; resolve it by hand")
                .arg(who);
        }
        for (Server_Player *p : arm.players) {
            Server_CardZone *table = p->getZones().value(ZoneNames::TABLE);
            for (Server_Card *c : table ? table->getCards() : QList<Server_Card *>()) {
                if (arm.handlerContext.isDamaged && arm.handlerContext.isDamaged(c) && isCreature(c)) {
                    marked.append({c, p});
                }
            }
        }
    } else {
        for (const Target &each : arm.allTargets) {
            if (!each.card || !onBattlefield(each.card) || !each.controller) {
                continue;
            }
            if (creaturesOnly && !isCreature(each.card)) {
                continue;
            }
            // Remembered holds the creatures the damage reached; Targeted holds the target whether or not it was hurt.
            if (remembered &&
                !(arm.handlerContext.isDamaged && arm.handlerContext.isDamaged(each.card) && isCreature(each.card))) {
                continue;
            }
            marked.append({each.card, each.controller});
        }
    }
    Step step{Step::Pump, {}, 0};
    for (const auto &[c, controller] : marked) {
        if (arm.dyingExile.contains(c)) {
            continue;
        }
        arm.dyingExile.insert(c);
        EndOfTurnBuff buff;
        buff.targetPlayerId = controller->getPlayerId();
        buff.targetCardId = c->getId();
        buff.exileIfDies = true;
        buff.sourceName = arm.card && !arm.card->getFaceDown() ? arm.card->getName() : QString();
        step.buffs.append(buff);
    }
    if (!step.buffs.isEmpty()) {
        arm.steps.append(step);
    }
    return {};
}

void rememberDamaged(PlanArmContext &arm,
                     const rules::ScriptAbility &link,
                     const QList<Server_Card *> &damaged,
                     const QList<Server_Player *> &damagedPlayers)
{
    if (link.param(QStringLiteral("RememberDamaged")).trimmed() != QLatin1String("True")) {
        return;
    }
    arm.remembered.produced = true;
    arm.remembered.damageSkipped = false; // a damage link did run after the skipped one
    for (Server_Card *card : damaged) {
        if (!arm.remembered.cards.contains(card)) {
            arm.remembered.cards.append(card);
        }
    }
    // A damage link can hurt players too (the Minion of Leshrac's "if it dealt damage to you this way"): Forge's
    // remembered set holds them, so a later `ConditionPlayerDefined$ Remembered` names them.
    for (Server_Player *player : damagedPlayers) {
        if (!arm.remembered.players.contains(player)) {
            arm.remembered.players.append(player);
        }
    }
    if (!damagedPlayers.isEmpty()) {
        arm.remembered.playersProduced = true;
    }
}

bool triggeredTargetPermanent(const PlanArmContext &arm, const QString &defined, Target &out)
{
    if (defined != QLatin1String("TriggeredTarget") || !arm.card || !arm.card->isOfferedTrigger() ||
        arm.card->getOfferedEvent().damagedCardZoneChanges < 0) {
        return false;
    }
    // A permanent that moved since is a new object (rule 400.7): the record then names nothing.
    Server_Card *hit = arm.card->getOfferedEvent().damagedCardPtr();
    Server_CardZone *zone = hit ? hit->getZone() : nullptr;
    auto *controller = zone ? qobject_cast<Server_Player *>(zone->getPlayer()) : nullptr;
    if (controller && zone->getName() == QLatin1String(ZoneNames::TABLE) && serverrules::exists(hit)) {
        out.card = hit;
        out.controller = controller;
    }
    return true;
}

QString leaveOrExile(PlanArmContext &arm, Server_Card *creature, Server_Player *battlefield, Step &step)
{
    if (!arm.dyingExile.contains(creature)) {
        return arm.leave(creature, battlefield, step);
    }
    Step exiled{Step::LeaveBattlefield, {}, 0};
    exiled.destination = ZoneNames::EXILE;
    const QString reason = arm.leave(creature, battlefield, exiled);
    if (reason.isEmpty()) {
        arm.steps.append(exiled);
    }
    return reason;
}

} // namespace resolvearms
