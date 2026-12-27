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

QString planDamageSource(PlanArmContext &arm,
                         const DamageSourceInput &in,
                         const rules::ScriptAbility &link,
                         DamageSourcePlan &plan)
{
    // DAMAGE-SOURCE: who deals this link's damage. The plan starts as the ability's own source; a named source
    // replaces it. Anything that can't be read is a refusal (returned); a source that is gone sets plan.skipLink.
    plan.source = in.defaultSource;
    plan.controllerId = in.defaultController;
    const bool relativeSources = link.param(QStringLiteral("RelativeTarget")).trimmed() == QLatin1String("True");
    // ThisTargetedCard is Forge's word for the link's own Targeted card.
    if (const QString from = link.param(QStringLiteral("DamageSource")).trimmed() == QLatin1String("ThisTargetedCard")
                                 ? QStringLiteral("Targeted")
                                 : link.param(QStringLiteral("DamageSource")).trimmed();
        from == QLatin1String("TriggeredCardLKICopy") && arm.card->isOfferedTrigger() &&
        arm.card->getOfferedEvent().departedCard) {
        // T8-914: the creature that died (a Dies trigger) deals the damage as the object it last was. It sits
        // in a graveyard now, still the same object (the offer drops it once it moved again); its last-known
        // keywords decide lifelink / deathtouch / infect / wither, which stay manual.
        const DepartedEventCard &gone = *arm.card->getOfferedEvent().departedCard;
        Server_Card *dead = arm.card->getOfferedEvent().newCardPtr();
        Server_CardZone *deadZone = dead ? dead->getZone() : nullptr;
        auto *deadController = static_cast<Server_Player *>(nullptr);
        for (Server_Player *p : arm.players) {
            if (p->getPlayerId() == gone.controllerId) {
                deadController = p;
            }
        }
        if (!dead || !deadZone || deadZone->getName() != QLatin1String(ZoneNames::GRAVE) || !deadController ||
            !gone.facts.keywordsKnown) {
            return QStringLiteral("the creature that died can't be identified; deal the damage by hand");
        }
        plan.eventSourceNamed = true;
        plan.source = dead;
        plan.controllerId = deadController->getPlayerId();
        plan.namedSource = dead;
        plan.namedLastKnown = &gone.facts;
        plan.namedSourceMine = deadController == arm.caster;
    } else if (const QString from2 = from;
               from2 == QLatin1String("TriggeredCard") || from2 == QLatin1String("TriggeredCardLKICopy")) {
        Server_Card *entered = arm.handlerContext.triggeredCard;
        Server_CardZone *enteredZone = entered ? entered->getZone() : nullptr;
        auto *enteredController = enteredZone ? qobject_cast<Server_Player *>(enteredZone->getPlayer()) : nullptr;
        if (!enteredController || enteredZone->getName() != QLatin1String(ZoneNames::TABLE) ||
            !serverrules::exists(entered)) {
            return QStringLiteral("the permanent that entered is no longer on a battlefield; deal the damage by hand");
        }
        plan.source = entered;
        plan.controllerId = enteredController->getPlayerId();
        plan.namedSource = entered;
        plan.namedSourceMine = enteredController == arm.caster;
    } else if (from == QLatin1String("Targeted") || from == QLatin1String("ParentTarget")) {
        // TARGET-DAMAGE-SOURCE: a card an earlier targeted link chose deals the damage. Its own keywords,
        // protection and prevention apply, not the spell's. A source that is no longer a legal target
        // deals no damage (608.2b), and the rest of the spell still happens. A Targeted link with its own
        // arrows and no earlier targeted link names its own target (a creature damaging itself).
        if ((from == QLatin1String("Targeted") && in.targeted && (!in.parentTargets.isEmpty() || in.skippedBefore)) ||
            (from == QLatin1String("ParentTarget") && in.skippedBefore)) {
            return QStringLiteral("damage from %1 is not read by the server here; resolve it by hand").arg(from);
        }
        const QList<Target> &sourceSet = from == QLatin1String("Targeted") ? arm.allTargets : in.parentTargets;
        if (sourceSet.isEmpty()) {
            ++arm.supportedEffects;
            plan.skipLink = true;
            return {};
        }
        Server_Card *chosen = sourceSet.size() == 1 ? sourceSet.first().card : nullptr;
        Server_CardZone *chosenZone = chosen ? chosen->getZone() : nullptr;
        auto *chosenController = chosenZone ? qobject_cast<Server_Player *>(chosenZone->getPlayer()) : nullptr;
        if (!chosen || !chosenController || chosenZone->getName() != QLatin1String(ZoneNames::TABLE)) {
            return QStringLiteral("the damage source must be one permanent on a battlefield; deal the damage by hand");
        }
        if (!serverrules::exists(chosen) || in.leaving.contains(chosen)) {
            ++arm.supportedEffects;
            plan.skipLink = true;
            return {}; // phased out or gone before the damage: nothing deals it
        }
        plan.source = chosen;
        plan.controllerId = chosenController->getPlayerId();
        plan.namedSource = chosen;
        plan.namedSourceMine = chosenController == arm.caster;
    } else if (from == QLatin1String("Remembered")) {
        // REMEMBERED-DAMAGE-SOURCE: the one permanent an earlier link of this resolve remembered deals the
        // damage. Anything else (none, several, off the battlefield) is dealt by hand.
        Server_Card *rememberedSource = arm.remembered.cards.size() == 1 ? arm.remembered.cards.first() : nullptr;
        Server_CardZone *rememberedZone = rememberedSource ? rememberedSource->getZone() : nullptr;
        auto *rememberedController =
            rememberedZone ? qobject_cast<Server_Player *>(rememberedZone->getPlayer()) : nullptr;
        if (!rememberedController || rememberedZone->getName() != QLatin1String(ZoneNames::TABLE) ||
            !serverrules::exists(rememberedSource)) {
            return QStringLiteral("the remembered damage source is not one permanent on a battlefield; "
                                  "deal the damage by hand");
        }
        // An earlier handler step changes the source after this plan reads its power, so a computed amount
        // would come out short. A plain number is unaffected.
        bool literal = false;
        link.param(QStringLiteral("NumDmg")).trimmed().toInt(&literal);
        if (!literal && std::any_of(arm.steps.cbegin(), arm.steps.cend(),
                                    [](const Step &earlier) { return earlier.kind == Step::Handler; })) {
            return QStringLiteral("an earlier step changes the damage source before this damage is "
                                  "counted; deal the damage by hand");
        }
        if (in.leaving.contains(rememberedSource)) {
            return QStringLiteral("the remembered damage source leaves before the damage; deal it by hand");
        }
        plan.eventSourceNamed = true;
        plan.source = rememberedSource;
        plan.controllerId = rememberedController->getPlayerId();
        plan.namedSource = rememberedSource;
        plan.namedSourceMine = rememberedController == arm.caster;
    } else if (const rules::DefinedSpec spec = rules::DefinedSpec::parse(from);
               spec.kind == rules::DefinedSpec::Enchanted || spec.kind == rules::DefinedSpec::Equipped ||
               spec.kind == rules::DefinedSpec::TriggeredTarget || spec.kind == rules::DefinedSpec::TriggeredAttacker ||
               spec.kind == rules::DefinedSpec::TriggeredSource || spec.kind == rules::DefinedSpec::ChosenCard ||
               spec.kind == rules::DefinedSpec::Imprinted) {
        // The attached-to permanent, or the damaged or attacking creature of the trigger. One that can't be
        // identified now (unattached, moved, phased out) leaves the damage to the players.
        QList<EffectTarget> named;
        if (const QString unread =
                definedresolver::resolveCards(spec, arm.handlerContext, QLatin1String(ZoneNames::TABLE), named);
            !unread.isEmpty()) {
            return unread;
        }
        if (named.size() != 1 || !serverrules::exists(named.first().card)) {
            return QStringLiteral("the damage source can't be identified; deal the damage by hand");
        }
        // An earlier handler step (Amass onto an Army already on the board) changes the source after this
        // plan reads its power, so a computed amount would come out short. A plain number is unaffected.
        if (spec.kind == rules::DefinedSpec::ChosenCard || spec.kind == rules::DefinedSpec::Imprinted) {
            bool literal = false;
            link.param(QStringLiteral("NumDmg")).trimmed().toInt(&literal);
            const bool laterChange = std::any_of(arm.steps.cbegin(), arm.steps.cend(),
                                                 [](const Step &earlier) { return earlier.kind == Step::Handler; });
            if (!literal && laterChange) {
                return QStringLiteral("an earlier step changes the damage source before this damage is "
                                      "counted; deal the damage by hand");
            }
        }
        plan.source = named.first().card;
        plan.controllerId = named.first().controller->getPlayerId();
        plan.namedSource = named.first().card;
        plan.namedSourceMine = named.first().controller == arm.caster;
    } else if (!relativeSources && !from.isEmpty() && from != QLatin1String("Self") &&
               from != QLatin1String("EffectSource") && from != QLatin1String("OriginalHost")) {
        return QStringLiteral("damage from %1 is not read by the server; resolve it by hand").arg(from);
    }
    return {};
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
