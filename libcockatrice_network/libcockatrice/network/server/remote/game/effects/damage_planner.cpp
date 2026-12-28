// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#include "damage_planner.h"

#include "../server_card.h"
#include "../server_card_effects.h"
#include "../server_cardzone.h"
#include "../server_game.h"
#include "../server_gap_recorder.h"
#include "../server_keyword_statics.h"
#include "../server_mutators.h"
#include "../server_player.h"
#include "../server_rules_support.h"
#include "damage_counter_removal.h"
#include "replacement_body.h"

#include <libcockatrice/rules/valid_selector.h>
#include <libcockatrice/utility/zone_names.h>

using effecthandlers::findLivePlayer;
using effecthandlers::nameOf;
using effectsupport::blockingReplacer;
using serverrules::factsOf;
using serverrules::hasType;
using serverrules::isCreature;
using serverrules::loyaltyCounterOf;

namespace damageplanner
{

void RetireEffectEffect::execute(GameEventStorage &, QList<ResolveUndoStep> &undoSteps)
{
    ResolveUndoStep step;
    if (effectsupport::retireEffectStatic(game, effectId, step)) {
        undoSteps.append(step);
    }
}

void GainPreventedLifeEffect::execute(GameEventStorage &ges, QList<ResolveUndoStep> &undoSteps)
{
    if (auto *gainer = qobject_cast<Server_Player *>(game->getPlayers().value(playerId))) {
        ResolveUndoStep step;
        mutators::changeLife(gainer, ges, amount, &step);
        undoSteps.append(step);
    }
}

DamagePlanner::DamagePlanner(Server_Game *_game,
                             const rules::CardScriptLibrary &_library,
                             const QList<Server_Player *> &_players,
                             Server_Player *_caster,
                             Server_Card *_card,
                             Server_Card *_sourcePermanent,
                             const rules::CardFace &_face,
                             bool _spellAscends,
                             QList<Step> &_steps,
                             const QSet<const Server_Card *> &_leaving,
                             std::function<bool(const PromptSpec &, QStringList &)> _ask)
    : bodyFirst(effecthandlers::hasDamageRedirectBody(_game, _library)), effectDamageSource(nullptr),
      effectDamageSourceController(-1), game(_game), library(_library), players(_players), caster(_caster), card(_card),
      sourcePermanent(_sourcePermanent), face(_face), spellAscends(_spellAscends), steps(_steps), leaving(_leaving),
      ask(std::move(_ask))
{
    // FX-PREVENT: damage a resolved Effect prevents is not planned; its notices go out when the steps run.
    effectDamageSource = card->isOfferedTrigger() ? sourcePermanent : card;
    if (card->isOfferedTrigger() && !effectDamageSource) {
        // CR 113.7a / 608.2h: the source left while the trigger was on the stack; the card in its new zone is still
        // the source for prevention and replacement lines.
        effectDamageSource = effectsupport::departedOfferedSource(card);
    }
    effectDamageSourceController = caster->getPlayerId();
    if (effectDamageSource && effectDamageSource != card) {
        Server_CardZone *zone = effectDamageSource->getZone();
        auto *sourceOwner = zone && zone->getName() == ZoneNames::TABLE ? zone->getPlayer() : nullptr;
        if (sourceOwner) {
            effectDamageSourceController = sourceOwner->getPlayerId();
        }
    }
}

QList<int> DamagePlanner::linkRetired() const
{
    return damageLinkRetired ? *damageLinkRetired : retiredEffects;
}

QString DamagePlanner::refusal(const Server_Card *source, bool sourceMine, const QString &damageApi)
{
    return damageRefusal(source, sourceMine, damageApi);
}

QString DamagePlanner::toCard(Server_Card *permanent, Server_Player *battlefield, int amount)
{
    return damageCard(permanent, battlefield, amount);
}

QString DamagePlanner::toPlayers(const QList<Server_Player *> &to, int amount)
{
    return applyPlayerDamage(to, amount);
}

bool DamagePlanner::divide(const QList<Target> &targets, int total, QList<int> &split)
{
    return divideAmong(targets, total, QStringLiteral("damage"), split);
}

CombatApplied DamagePlanner::applyCombatAssignment(const CombatAssignment &a,
                                                   GameEventStorage &ges,
                                                   QList<ResolveUndoStep> &undoSteps)
{
    CombatApplied result;
    if (!a.victim || a.amount <= 0) {
        return result;
    }
    result.dealt = a.amount;
    if (Server_Card *target = a.victimCard) {
        if (a.asCounters) {
            // CR 120.3d: Infect and Wither damage is -1/-1 counters, put through the counter replacements.
            const QString kind = QStringLiteral("M1M1");
            const int landing =
                effectsupport::replacedCounterCount(library, players, target, a.victim, kind, a.amount, a.controller);
            Server_CardZone *table = a.victim->getZones().value(ZoneNames::TABLE);
            ResolveUndoStep counterStep;
            counterStep.kind = ResolveUndoStep::CardCounter;
            counterStep.playerId = a.victim->getPlayerId();
            const int before = target->getCounter(target->counterIdForType(kind));
            if (table && landing > 0 &&
                mutators::setCardCounterByType(ges, a.victim->getPlayerId(), table, target, kind, before + landing,
                                               &counterStep)) {
                undoSteps.append(counterStep);
            }
        } else {
            const int before = target->getDamage();
            // Like the combat loop today, marked damage has no undo step of its own: it is cleared with the unit.
            mutators::setCardDamage(a.victim, ges, target->getId(), before + a.amount);
            result.marked = target->getDamage() - before;
        }
        result.lethal = a.deathtouch;
        combatDamaged.append({target, a.victim, result.marked, a.deathtouch});
    } else {
        ResolveUndoStep step;
        if (a.poison) {
            const int landing = effectsupport::replacedPlayerCounterCount(
                library, players, a.victim, QStringLiteral("poison"), a.amount, a.controller);
            effectsupport::putPoisonCounters(ges, a.victim, landing, undoSteps);
        } else {
            // S5c: combat damage, so `IsDamage$ True` life-loss replacements apply.
            mutators::changeLife(a.victim, ges, -a.amount, &step, true);
            undoSteps.append(step);
        }
    }
    if (a.lifelink && a.controller) {
        ResolveUndoStep gain;
        mutators::changeLife(a.controller, ges, result.dealt, &gain);
        undoSteps.append(gain);
        result.lifeGained = result.dealt;
    }
    return result;
}

void DamagePlanner::beginLink(const rules::ScriptAbility &link)
{
    Q_UNUSED(link);
    damagedByLink.clear();
    damagedPlayersByLink.clear();
    damageDealtByLink = 0;
    excessStored = 0;
    excessRedirected = 0;
}

QString DamagePlanner::dealBatch(const QList<DamageHit> &hits)
{
    Server_Card *const savedSource = effectDamageSource;
    const int savedController = effectDamageSourceController;
    QString result;
    for (const DamageHit &hit : hits) {
        if (hit.source) {
            // The source is only read, never changed; the planner's own source member is not const.
            effectDamageSource = const_cast<Server_Card *>(hit.source);
            Server_CardZone *zone = hit.source->getZone();
            auto *owner = zone && zone->getName() == ZoneNames::TABLE ? zone->getPlayer() : nullptr;
            effectDamageSourceController = owner ? owner->getPlayerId() : savedController;
        }
        result = damageRefusal(hit.source, hit.sourceMine);
        if (result.isEmpty()) {
            if (hit.card) {
                auto *battlefield =
                    qobject_cast<Server_Player *>(hit.card->getZone() ? hit.card->getZone()->getPlayer() : nullptr);
                result = battlefield ? damageCard(hit.card, battlefield, hit.amount)
                                     : QStringLiteral("%1 is not on a battlefield").arg(nameOf(hit.card));
            } else if (hit.player) {
                result = hit.player->hasLifeCounter()
                             ? applyPlayerDamage({hit.player}, hit.amount)
                             : QStringLiteral("%1 has no life counter").arg(hit.player->getPlayerName());
            }
        }
        if (!result.isEmpty()) {
            break;
        }
    }
    effectDamageSource = savedSource;
    effectDamageSourceController = savedController;
    return result;
}

QString DamagePlanner::damageRefusal(const Server_Card *source,
                                     bool sourceMine,
                                     const QString &damageApi,
                                     const rules::CardFacts *lastKnown)
{
    QStringList sourceKeywords = face.keywords;
    if (source) {
        // T8-914: a creature that died deals its damage as it last was, so its departed keywords decide.
        const rules::CardFacts facts =
            lastKnown ? *lastKnown : serverrules::factsOf(library, source, sourceMine, false);
        if (!facts.keywordsKnown) {
            return QStringLiteral("can't tell what %1 does when it deals damage; resolve it by hand")
                .arg(nameOf(source));
        }
        sourceKeywords = facts.keywords;
    } else {
        // A spell or an ability whose DamageSource$ names no other permanent deals damage as its own source: read
        // the live keywords of the source permanent (an Equipment's granted Deathtouch and Lifelink included), its
        // last-known facts once it has left, or the spell's printed and stack-granted keywords.
        const Server_Card *defaultSource = card->isOfferedTrigger() ? sourcePermanent : nullptr;
        const auto &event = card->getOfferedEvent();
        bool readSource = false;
        if (defaultSource) {
            const Server_CardZone *zone = defaultSource->getZone();
            const bool live = zone && zone->getName() == ZoneNames::TABLE && serverrules::exists(defaultSource);
            if (live) {
                const rules::CardFacts facts = serverrules::factsOf(
                    library, defaultSource, effectDamageSourceController == caster->getPlayerId(), false);
                if (!facts.keywordsKnown) {
                    return QStringLiteral("can't tell what %1 does when it deals damage; resolve it by hand")
                        .arg(nameOf(defaultSource));
                }
                sourceKeywords = facts.keywords;
                readSource = true;
            } else if (event.cardIsSource && event.cardLki) {
                if (!event.cardLki->keywordsKnown) {
                    return QStringLiteral("can't tell what %1 does when it deals damage; resolve it by hand")
                        .arg(nameOf(defaultSource));
                }
                sourceKeywords = event.cardLki->keywords;
                readSource = true;
            } else if (card->getOfferedSourceFacts()) {
                // LKI (CR 113.7a / 608.2h): the source left the battlefield after the ability was put on the stack
                // (sacrificed as a cost, died to a state-based action, destroyed in response). Its keywords are the
                // ones it had there, including an Equipment's granted Deathtouch and Lifelink.
                const rules::CardFacts &facts = *card->getOfferedSourceFacts();
                if (!facts.keywordsKnown) {
                    return QStringLiteral("can't tell what %1 does when it deals damage; resolve it by hand")
                        .arg(nameOf(defaultSource));
                }
                sourceKeywords = facts.keywords;
                readSource = true;
            } else if (defaultSource != card) {
                const rules::CardFacts facts = serverrules::factsOf(
                    library, defaultSource, effectDamageSourceController == caster->getPlayerId(), false);
                if (facts.keywordsKnown) {
                    sourceKeywords = facts.keywords;
                    readSource = true;
                }
            }
        } else if (card->isOfferedTrigger()) {
            // CR 113.7a / 608.2h: the source left the battlefield while its trigger was on the stack, so
            // sourcePermanent was cleared. The event's last-known facts, or the facts recorded on the token when
            // its source left (an Equipment's granted Deathtouch and Lifelink included), give its keywords.
            const Server_Card *departed = effectsupport::departedOfferedSource(card);
            const Server_Card *named = departed ? departed : card;
            if (event.cardIsSource && event.cardLki) {
                if (!event.cardLki->keywordsKnown) {
                    return QStringLiteral("can't tell what %1 does when it deals damage; resolve it by hand")
                        .arg(nameOf(named));
                }
                sourceKeywords = event.cardLki->keywords;
                readSource = true;
            } else if (card->getOfferedSourceFacts()) {
                const rules::CardFacts &facts = *card->getOfferedSourceFacts();
                if (!facts.keywordsKnown) {
                    return QStringLiteral("can't tell what %1 does when it deals damage; resolve it by hand")
                        .arg(nameOf(named));
                }
                sourceKeywords = facts.keywords;
                readSource = true;
            }
        }
        if (!readSource) {
            // STACK-LIFELINK: an `AffectedZone$ Stack` static can give the spell Lifelink, Deathtouch, Infect or Wither
            // the printed face doesn't have; read it the same way, live.
            sourceKeywords.append(grantedStackKeywordsOf(game, library, card).keywords);
        }
    }
    damageKeywords = sourceKeywords;
    if (serverrules::witherDamageActive(game, library)) {
        damageKeywords.append(QStringLiteral("Wither")); // T8-848: a WitherDamage static
    }
    gateHits = !bodyFirst; // who is hit isn't known yet: hitRefusal asks the lines for each hit
    gateApi = damageApi;
    gateSourceKnown = !lastKnown && (!source || source == effectDamageSource);
    return QString();
}

QString DamagePlanner::hitRefusal(const Server_Player *victim, const Server_Card *victimCard, int amount) const
{
    if (!gateHits || amount <= 0) {
        return {};
    }
    const effectsupport::DamageParties hit{gateSourceKnown ? effectDamageSource : nullptr, effectDamageSourceController,
                                           victim, victimCard};
    const effectsupport::EventGateResult gate = effectsupport::eventGate(
        game, library, players, rules::ReplacementSpec::DamageEvent, nullptr, {}, {}, true, true, nameOf(card), gateApi,
        QStringLiteral("resolve"), nullptr, effectsupport::EventSubject::ofDamage({hit}));
    return gate.allowed() ? QString() : gate.reason;
}

void DamagePlanner::nameEventSource(Step &step)
{
    if (eventSourceNamed) {
        step.dealtBy = effectDamageSource;
        step.dealtByController = effectDamageSourceController;
    }
}

bool DamagePlanner::preventedByEffect(Server_Player *victim, Server_Card *victimCard, int amount)
{
    if (damageUnpreventable) {
        return false;
    }
    // CR 616.1: the damaged player orders a redirection (Reflect Damage) and a prevention; the redirect is taken
    // first, so the shield's reflect is not swallowed by an Effect's prevention.
    if (game->preventShieldOf(victim->getPlayerId(), victimCard ? victimCard->getId() : -1, effectDamageSource, true) >
        0) {
        return false;
    }
    QString by;
    effectsupport::PreventingEffect once;
    once.spent = linkRetired();
    if (!effectsupport::effectPreventsDamage(game, library, effectDamageSource, effectDamageSourceController, victim,
                                             victimCard, amount, false, &by, &once)) {
        return false;
    }
    if (once.contested) {
        gaplog::noteResolveGap(game, QStringLiteral("refused:resolve"), nameOf(card), {}, {},
                               QStringLiteral("once-effect:order"), QStringLiteral("resolve"));
        effectRefusal = QStringLiteral("%1 and another prevention would both stop this damage; resolve it by "
                                       "hand")
                            .arg(by);
    } else if (once.contested) {
        gaplog::noteResolveGap(game, QStringLiteral("refused:resolve"), nameOf(card), {}, {},
                               QStringLiteral("once-effect:order"), QStringLiteral("resolve"));
        effectRefusal = QStringLiteral("%1 and another prevention would both stop this damage; resolve it by "
                                       "hand")
                            .arg(by);
    } else {
        if (once.effectId >= 0 && !retiredEffects.contains(once.effectId)) {
            retiredEffects.append(once.effectId);
            Step retire{Step::Handler, {}, 0};
            retire.effect = std::make_shared<RetireEffectEffect>(game, once.effectId);
            steps.append(retire);
        }
        // RX2: "you gain life equal to the damage prevented this way". t8-487: a turn-long shield has no Effect
        // to retire but still gains the life.
        if (once.gainLifePlayerId >= 0) {
            Step gain{Step::Handler, {}, 0};
            gain.effect = std::make_shared<GainPreventedLifeEffect>(game, once.gainLifePlayerId, amount);
            steps.append(gain);
        }
    }
    effectPrevented.append({victimCard, amount, by, victimCard ? -1 : victim->getPlayerId()});
    return true;
}

int DamagePlanner::replacedByPermanents(Server_Player *victim,
                                        Server_Card *victimCard,
                                        int amount,
                                        bool keepShield,
                                        const QList<int> *stepRetired)
{
    int stopped = 0;
    int counters = 0;
    int shieldUsed = 0;
    QString by;
    const QList<int> retiredBefore = retiredEffects;
    QString counterType;
    const int shield =
        keepShield
            ? 0
            : game->preventShieldOf(victim->getPlayerId(), victimCard ? victimCard->getId() : -1, effectDamageSource) -
                  (victimCard ? plannedPrevented.value(victimCard) : plannedPlayerPrevented.value(victim));
    // Each victim of one damage step gets a fresh retire list seeded from what was already retired before the
    // step started (so once-only effects apply to all victims in this step without doubling again in later steps).
    QList<int> victimRetiredEffects =
        stepRetired ? *stepRetired : (damageLinkRetired ? *damageLinkRetired : retiredBefore);
    const int result =
        effectsupport::replacedDamageAmount(game, library, effectDamageSource, effectDamageSourceController, victim,
                                            victimCard, amount, false, &stopped, &by, &counters, &counterType, shield,
                                            &shieldUsed, damageUnpreventable, &replacedRefusal, &victimRetiredEffects);
    if (!replacedRefusal.isEmpty()) {
        retiredEffects = retiredBefore;
        return result;
    }
    if (counters > 0 && victimCard) {
        if (const Server_Card *replacer = effectsupport::counterBlocker(
                library, players,
                effectsupport::CounterPlacement::onCard(victimCard, victim, counterType, caster, card))) {
            replacedRefusal =
                QStringLiteral("%1 changes how counters are put; resolve it by hand").arg(nameOf(replacer));
            retiredEffects = retiredBefore;
            return result;
        }
    }
    // t8-588: the once-only amount lines that just applied are used up with the rest of the resolve.
    for (int effectId : victimRetiredEffects) {
        if (!retiredEffects.contains(effectId)) {
            Step retire{Step::Handler, {}, 0};
            retire.effect = std::make_shared<RetireEffectEffect>(game, effectId);
            steps.append(retire);
            retiredEffects.append(effectId);
        }
    }
    if (shieldUsed > 0) {
        (victimCard ? plannedPrevented[victimCard] : plannedPlayerPrevented[victim]) += shieldUsed;
        Step prevent{Step::Prevent, {}, shieldUsed};
        prevent.card = victimCard;
        prevent.controller = victim;
        prevent.source = effectDamageSource;
        prevent.unpreventable = damageUnpreventable;
        steps.append(prevent);
    }
    if (stopped > 0) {
        effectPrevented.append({victimCard, stopped, by, victimCard ? -1 : victim->getPlayerId()});
    }
    if (counters > 0 && victimCard) {
        // "Put that many counters on it instead": the victim's own line turns the damage into counters.
        // COUNTER-REPLACE: they are put on, so "that many plus one" / doubling lines apply (CR 614.5).
        const int landing =
            effectsupport::replacedCounterCount(library, players, victimCard, victim, counterType, counters, caster);
        Step put{Step::NamedCounter, {}, landing};
        put.card = victimCard;
        put.controller = victim;
        put.counterType = counterType == QLatin1String("+1/+1") ? QStringLiteral("P1P1") : QStringLiteral("M1M1");
        steps.append(put);
    }
    return result;
}

bool DamagePlanner::divideAmong(const QList<Target> &hit,
                                int total,
                                const QString &what,
                                QList<int> &split,
                                Server_Player *responder,
                                int minEach)
{
    if (hit.size() == 1) {
        split.append(total);
    } else if (hit.size() > 1) {
        PromptSpec spec;
        spec.kind = PromptSpec::Divide;
        if (responder) {
            spec.responderId = responder->getPlayerId();
        }
        spec.min = minEach; // the least any one target may get
        spec.max = total;
        spec.total = total;
        spec.text = QStringLiteral("Divide %1 %2 among the targets").arg(total).arg(what);
        for (int i = 0; i < hit.size(); ++i) {
            PromptOption o;
            o.suggested = total / hit.size() + (i < total % hit.size() ? 1 : 0);
            if (hit[i].card) {
                o.key = effectsupport::cardOptionKey(hit[i].card);
                o.label = hit[i].card->getName();
                o.playerId = hit[i].controller ? hit[i].controller->getPlayerId() : -1;
                o.zoneName = hit[i].zone.isEmpty() ? QString(ZoneNames::TABLE) : hit[i].zone;
                o.cardId = hit[i].card->getId();
            } else {
                o.key = QStringLiteral("p%1").arg(hit[i].player->getPlayerId());
                o.label = hit[i].player->getPlayerName();
                o.playerId = hit[i].player->getPlayerId();
            }
            spec.options.append(o);
        }
        QStringList amounts;
        if (!ask(spec, amounts)) {
            return false;
        }
        for (const QString &each : amounts) {
            split.append(each.toInt());
        }
    }
    return true;
}

void DamagePlanner::gainLifelink(int amount)
{
    if (amount <= 0 || effectDamageSourceController < 0) {
        return;
    }
    for (PendingLifelink &entry : pendingLifelink) {
        if (entry.source == effectDamageSource && entry.controllerId == effectDamageSourceController) {
            entry.amount += amount;
            return;
        }
    }
    pendingLifelink.append({effectDamageSource, effectDamageSourceController, amount});
}

void DamagePlanner::clearLifelink()
{
    pendingLifelink.clear();
}

void DamagePlanner::flushLifelink()
{
    for (const PendingLifelink &entry : pendingLifelink) {
        if (entry.amount <= 0 || entry.controllerId < 0) {
            continue;
        }
        if (Server_Player *gainer = findLivePlayer(game, entry.controllerId)) {
            Step gain{Step::Life, {gainer}, entry.amount};
            steps.append(gain);
        }
    }
    pendingLifelink.clear();
}

void DamagePlanner::markDeathtouchDamage(Server_Card *card)
{
    if (!card) {
        return;
    }
    deathtouchDamaged.insert(card);
    // Wither/Infect damage is put as counters and no Damage step joins the lethal pass, so add the creature here.
    if (!plannedDamage.contains(card)) {
        auto *battlefield = card->getZone() ? qobject_cast<Server_Player *>(card->getZone()->getPlayer()) : nullptr;
        if (battlefield) {
            if (!damageOrder.contains(card)) {
                damageOrder.append(card);
                damageController.insert(card, battlefield);
            }
            plannedDamage.insert(card, 0);
        }
    }
}

QString DamagePlanner::damageCardDirect(Server_Card *permanent, Server_Player *battlefield, int amount)
{
    if (const QString refused = hitRefusal(battlefield, permanent, amount); !refused.isEmpty()) {
        return refused;
    }
    const effectsupport::KeywordDamage keywordDamage = effectsupport::keywordDamageOf(damageKeywords);
    if (leaving.contains(permanent)) {
        return QStringLiteral("%1 would be damaged after leaving the battlefield; resolve it by hand")
            .arg(nameOf(permanent));
    }
    // FX-PREVENT: a resolved Effect that prevents all of this damage.
    if (amount > 0 && preventedByEffect(battlefield, permanent, amount)) {
        return effectRefusal;
    }
    // F2-7: "prevent that damage and remove a +1/+1 counter". Each link is its own damage event.
    damagecounters::Outcome removal;
    if (amount > 0) {
        removal = damagecounters::decide(
            game, library, battlefield, permanent,
            {{effectDamageSource, effectDamageSourceController, amount, damageUnpreventable}}, false,
            game->preventShieldOf(battlefield->getPlayerId(), permanent->getId(), effectDamageSource) -
                plannedPrevented.value(permanent),
            plannedCounterLoss.value(permanent), ask);
        if (!removal.refusal.isEmpty()) {
            return removal.refusal;
        }
        if (removal.asking) {
            return QStringLiteral("asking"); // `halted` is set; the callers return prompts.refusal
        }
    }
    amount = replacedByPermanents(battlefield, permanent, amount, removal.applies && !removal.useShield);
    if (!replacedRefusal.isEmpty()) {
        return replacedRefusal;
    }
    if (removal.applies) {
        if (amount > 0 && !damageUnpreventable &&
            !effectsupport::damageCantBePrevented(game, library, effectDamageSource, effectDamageSourceController,
                                                  false, permanent)) {
            effectPrevented.append({permanent, amount, permanent->getName(), -1});
            amount = 0;
        }
        if (removal.removed > 0) {
            Step lose{Step::NamedCounter, {}, -removal.removed};
            lose.card = permanent;
            lose.controller = battlefield;
            lose.counterType = removal.counterType;
            steps.append(lose);
            plannedCounterLoss[permanent] += removal.removed;
            if (permanent->getDamage() > 0 && !plannedDamage.contains(permanent)) {
                // Damage it already has may be lethal without the counter.
                plannedDamage.insert(permanent, 0);
                damageOrder.append(permanent);
                damageController.insert(permanent, battlefield);
            }
        }
        // t8-484: the rest of the removal line's body (a token, a reflexive trigger, a sacrifice) runs after
        // the counters come off, with the removed count remembered.
        for (const std::shared_ptr<PlannedEffect> &effect : removal.followUp) {
            Step step{Step::Handler, {}, 0};
            step.effect = effect;
            steps.append(step);
        }
    }
    // REPL-S4: prevention shields on the permanent were used above, ordered with the other lines.
    // EXCESS-DAMAGE: damage past what would be lethal (CR 120.4a: the toughness left, or the one loyalty/defense
    // counter) is stored for later links, or dealt to the permanent's controller instead.
    if (amount > 0 && (!excessSVar.isEmpty() || !excessDamageTo.isEmpty())) {
        const creaturedamage::LethalLeft lethal = creaturedamage::lethalLeft(
            library, permanent, keywordDamage.deathtouch, permanent->getDamage() + plannedDamage.value(permanent));
        if (lethal.status == creaturedamage::LethalLeftStatus::Unknown) {
            return lethal.reason;
        }
        const int excess = lethal.status == creaturedamage::LethalLeftStatus::Known ? qMax(0, amount - lethal.left) : 0;
        if (!excessSVar.isEmpty()) {
            bool stores = excessSVarCondition.isEmpty();
            if (!stores) {
                rules::CardFacts facts =
                    factsOf(library, permanent, battlefield == caster, sourcePermanent && permanent == sourcePermanent);
                facts.isTargetedCard = true;
                facts.targetedCardKnown = true;
                const rules::Match m = rules::ValidSelector::parse(excessSVarCondition).matches(facts);
                if (m == rules::Match::Unknown) {
                    return QStringLiteral("can't tell whether %1 is %2; resolve it by hand")
                        .arg(nameOf(permanent), excessSVarCondition);
                }
                stores = m == rules::Match::Yes;
            }
            if (stores) {
                excessStored += excess;
            }
        }
        if (!excessDamageTo.isEmpty() && excess > 0) {
            bool redirects = excessDamageCondition.isEmpty();
            if (!redirects && effectDamageSource) {
                rules::CardFacts facts = serverrules::factsOf(
                    library, effectDamageSource, effectDamageSourceController == caster->getPlayerId(), false);
                facts.isTargetedCard = true;
                facts.targetedCardKnown = true;
                const rules::Match m = rules::ValidSelector::parse(excessDamageCondition).matches(facts);
                if (m == rules::Match::Unknown) {
                    return QStringLiteral("can't tell whether %1 is %2; resolve it by hand")
                        .arg(nameOf(effectDamageSource), excessDamageCondition);
                }
                redirects = m == rules::Match::Yes;
            }
            if (redirects) {
                amount -= excess;
                excessRedirected += excess;
                if (dealExcessToPlayer) {
                    // The excess is its own damage event: once-only lines the creature's damage just used up
                    // are spent for it, so take a fresh snapshot instead of the link's.
                    const std::optional<QList<int>> linkBefore = damageLinkRetired;
                    if (damageLinkRetired) {
                        damageLinkRetired = retiredEffects;
                    }
                    const QString reason = dealExcessToPlayer(battlefield, excess);
                    damageLinkRetired = linkBefore;
                    if (!reason.isEmpty()) {
                        return reason;
                    }
                }
            }
        }
    }
    int counterId = 0;
    if (isCreature(library, permanent)) {
        if (amount > 0) {
            // T8-543: Infect and Wither deal damage to a creature as -1/-1 counters (CR 120.3d, 120.3h), put
            // through the counter replacement lines as a fight's damage is.
            if (keywordDamage.minusCounters) {
                Server_Player *sourceController = findLivePlayer(game, effectDamageSourceController);
                if (const Server_Card *replacer = effectsupport::counterBlocker(
                        library, players,
                        effectsupport::CounterPlacement::onCard(permanent, battlefield, QStringLiteral("M1M1"),
                                                                sourceController ? sourceController : caster, card))) {
                    const QString reason =
                        QStringLiteral("%1 changes how counters are put; resolve it by hand").arg(nameOf(replacer));
                    gaplog::noteResolveGap(game, QStringLiteral("refused:resolve"), nameOf(card), {}, {}, reason,
                                           QStringLiteral("resolve"));
                    return reason;
                }
                const int landing = effectsupport::replacedCounterCount(library, players, permanent, battlefield,
                                                                        QStringLiteral("M1M1"), amount,
                                                                        sourceController ? sourceController : caster);
                Step step{Step::NamedCounter, {}, landing};
                step.card = permanent;
                step.controller = battlefield;
                step.counterType = QStringLiteral("M1M1");
                step.dealsDamage = true;
                step.damageAmount = amount;
                steps.append(step);
                damageDealtByLink += amount;
                // The counters, not marked damage, decide lethality (the toughness already counts them), so the
                // card joins the lethal pass without planned damage; deathtouch damage is still lethal (CR 702.2b).
                if (!damageOrder.contains(permanent)) {
                    damageOrder.append(permanent);
                    damageController.insert(permanent, battlefield);
                }
                if (!damagedByLink.contains(permanent)) {
                    damagedByLink.append(permanent);
                }
                if (keywordDamage.lifelink) {
                    gainLifelink(amount);
                }
                if (keywordDamage.deathtouch) {
                    markDeathtouchDamage(permanent);
                }
                return QString();
            }
            if (!plannedDamage.contains(permanent)) {
                damageOrder.append(permanent);
                damageController.insert(permanent, battlefield);
            }
            plannedDamage[permanent] += amount;
            plannedMaxSingle[permanent] = qMax(plannedMaxSingle.value(permanent), amount);
            damageDealtByLink += amount;
            if (!damagedByLink.contains(permanent)) {
                damagedByLink.append(permanent);
            }
            Step step{Step::Damage, {}, amount};
            step.card = permanent;
            step.controller = battlefield;
            step.dealsDamage = true;
            nameEventSource(step);
            steps.append(step);
            if (keywordDamage.lifelink) {
                gainLifelink(amount);
            }
            if (keywordDamage.deathtouch) {
                markDeathtouchDamage(permanent);
            }
        }
        return QString();
    }
    if (loyaltyCounterOf(library, permanent, counterId)) {
        damageDealtByLink += amount;
        if (amount > 0 && !damagedByLink.contains(permanent)) {
            damagedByLink.append(permanent);
        }
        Step step{Step::CardCounter, {}, amount};
        step.card = permanent;
        step.controller = battlefield;
        step.counterId = counterId;
        step.dealsDamage = true;
        nameEventSource(step);
        steps.append(step);
        if (amount > 0 && keywordDamage.lifelink) {
            gainLifelink(amount);
        }
        return QString();
    }
    const rules::CardFace *permanentFace =
        permanent->getFaceDown() ? nullptr : serverrules::printedFaceOf(library, permanent);
    if (permanentFace &&
        (hasType(permanentFace, QStringLiteral("Planeswalker")) || hasType(permanentFace, QStringLiteral("Battle")))) {
        return QStringLiteral("%1 needs exactly one kind of counter to take damage; resolve it by hand")
            .arg(nameOf(permanent));
    }
    return QStringLiteral("%1 is not a creature, planeswalker or battle; resolve it by hand").arg(nameOf(permanent));
}

QString DamagePlanner::applyPlayerDamage(const QList<Server_Player *> &to, int hurt)
{
    for (const Server_Player *p : to) {
        if (const QString refused = hitRefusal(p, nullptr, hurt); !refused.isEmpty()) {
            return refused;
        }
    }
    const effectsupport::KeywordDamage keywordDamage = effectsupport::keywordDamageOf(damageKeywords);
    if (keywordDamage.poison) {
        // #2992: a counter line the server can't apply (Melira, the Living Cure) keeps the damage by hand.
        for (const Server_Player *p : hurt > 0 ? to : QList<Server_Player *>()) {
            if (const Server_Card *replacer = effectsupport::counterBlocker(
                    library, players,
                    effectsupport::CounterPlacement::onPlayer(p, QStringLiteral("poison"), caster, card))) {
                const QString reason =
                    QStringLiteral("%1 changes how counters are put; resolve it by hand").arg(nameOf(replacer));
                gaplog::noteResolveGap(game, QStringLiteral("refused:resolve"), nameOf(card), {}, {}, reason,
                                       QStringLiteral("resolve"));
                return reason;
            }
        }
        for (Server_Player *p : to) {
            if (p->getPoisonCounterId() < 0) {
                const QString reason = QStringLiteral("%1 has no poison counter").arg(p->getPlayerName());
                gaplog::noteResolveGap(game, QStringLiteral("refused:resolve"), nameOf(card), {}, {}, reason,
                                       QStringLiteral("resolve"));
                return reason;
            }
            const int landing =
                effectsupport::replacedPlayerCounterCount(library, players, p, QStringLiteral("poison"), hurt, caster);
            Step step{Step::PlayerCounter, {p}, landing};
            step.counterType = QStringLiteral("poison");
            step.dealsDamage = true;
            step.damageAmount = hurt;
            nameEventSource(step);
            steps.append(step);
            damageDealtByLink += hurt;
            if (!damagedPlayersByLink.contains(p)) {
                damagedPlayersByLink.append(p);
            }
        }
        if (keywordDamage.lifelink && hurt > 0) {
            gainLifelink(hurt * static_cast<int>(to.size()));
        }
        return QString();
    }
    Step hurtStep{Step::Life, to, -hurt};
    hurtStep.dealsDamage = true;
    nameEventSource(hurtStep);
    steps.append(hurtStep);
    damageDealtByLink += hurt * static_cast<int>(to.size());
    for (Server_Player *p : to) {
        if (!damagedPlayersByLink.contains(p)) {
            damagedPlayersByLink.append(p);
        }
    }
    if (keywordDamage.lifelink && hurt > 0) {
        gainLifelink(hurt * static_cast<int>(to.size()));
    }
    return QString();
}

void DamagePlanner::useUpEffect(int effectId)
{
    if (effectId >= 0 && !retiredEffects.contains(effectId)) {
        retiredEffects.append(effectId);
        Step retire{Step::Handler, {}, 0};
        retire.effect = std::make_shared<RetireEffectEffect>(game, effectId);
        steps.append(retire);
    }
}

QString DamagePlanner::dealRedirected(const effectsupport::DamageRedirect &redirect, int amount)
{
    useUpEffect(redirect.effectId);
    if (redirect.holder) {
        return damageCardDirect(redirect.holder, redirect.holderController, amount);
    }
    if (!redirect.player->hasLifeCounter()) {
        return QStringLiteral("%1 has no life counter").arg(redirect.player->getPlayerName());
    }
    return applyPlayerDamage({redirect.player}, amount);
}

void DamagePlanner::markPlannedDamage(Server_Card *c, int amount)
{
    if (!plannedDamage.contains(c)) {
        if (auto *battlefield = qobject_cast<Server_Player *>(c->getZone() ? c->getZone()->getPlayer() : nullptr)) {
            damageOrder.append(c);
            damageController.insert(c, battlefield);
        }
    }
    plannedDamage[c] += amount;
    plannedMaxSingle[c] = qMax(plannedMaxSingle.value(c), amount);
}

QString DamagePlanner::damageCard(Server_Card *permanent, Server_Player *battlefield, int amount)
{
    // Before a redirection sends it elsewhere; damageCardDirect asks again for where it ends up.
    if (const QString refused = hitRefusal(battlefield, permanent, amount); !refused.isEmpty()) {
        return refused;
    }
    if (amount > 0 && bodyFirst) {
        // S2b/t8-482: a DamageBodyLine of a permanent or Effect replaces damage to a card too. The body's links
        // read the damaged card as `Remembered` when they name `Defined$ ReplacedTarget`.
        EffectPlanContext bodyContext;
        bodyContext.game = game;
        bodyContext.library = &library;
        bodyContext.players = players;
        bodyContext.plannedAscend = spellAscends;
        bodyContext.caster = caster;
        bodyContext.spell = card;
        bodyContext.sourcePermanent = sourcePermanent;
        bodyContext.svars = &face.svars;
        // t8-1051: a body that makes the controller pick (choose an opponent). An unanswered question stops the plan
        // ("asking"): the resolve is redone with the answer.
        bool bodyAsking = false;
        bodyContext.ask = [this, &bodyAsking](const PromptSpec &spec, QStringList &keys) {
            const bool answered = ask(spec, keys);
            bodyAsking = bodyAsking || !answered;
            return answered;
        };
        bodyContext.markDamaged = [this](Server_Card *c, int n) { markPlannedDamage(c, n); };
        effecthandlers::DamageRedirectBodyPlan body = effecthandlers::planDamageRedirectBody(
            game, library, players, bodyContext, effectDamageSource, effectDamageSourceController, battlefield,
            permanent, amount, false, effectDamageSource, linkRetired());
        if (!body.refusal.isEmpty()) {
            return body.refusal;
        }
        if (bodyAsking) {
            return QStringLiteral("asking"); // the question is reported; the resolve is redone with the answer
        }
        if (body.applied && rememberAmountLink) {
            return QStringLiteral("a redirect body replaces this damage, so the damage dealt cannot be remembered; "
                                  "resolve it by hand");
        }
        if (body.applied) {
            for (const std::shared_ptr<PlannedEffect> &effect : body.effects) {
                Step step{Step::Handler, {}, 0};
                step.effect = effect;
                steps.append(step);
            }
            useUpEffect(body.retireEffectId);
            if (body.redirected > 0 && body.redirected < amount) {
                amount -= body.redirected; // t8-919: a split sent part of it on; the rest is dealt normally
            } else if (!body.updated) {
                return QString(); // replaced: the damage is not dealt
            }
        }
    }
    if (amount > 0) {
        const effectsupport::DamageRedirect redirect =
            effectsupport::damageRedirect(game, library, effectDamageSource, effectDamageSourceController, battlefield,
                                          permanent, amount, false, linkRetired());
        if (!redirect.refusal.isEmpty()) {
            return redirect.refusal;
        }
        if (redirect.applies()) {
            return dealRedirected(redirect, amount);
        }
    }
    return damageCardDirect(permanent, battlefield, amount);
}

QString
planCombatRedirects(Server_Game *game,
                    const rules::CardScriptLibrary &library,
                    const QList<CombatHit> &hits,
                    const std::function<bool(const Server_Player *, const Server_Card *)> &hasRemoval,
                    const std::function<QString(const CombatHit &, const effectsupport::DamageRedirect &)> &onRedirect,
                    QMap<int, effectsupport::DamageRedirect> &redirects)
{
    QList<int> redirectingEffects; // RX3: once-only Effect lines that send one assignment's damage elsewhere
    for (const CombatHit &hit : hits) {
        effectsupport::DamageRedirect redirect = effectsupport::damageRedirect(
            game, library, hit.source, hit.controller->getPlayerId(), hit.victim, hit.victimCard, hit.amount, true);
        QString refused = redirect.refusal;
        if (refused.isEmpty() && redirect.effectId >= 0) {
            // RX3: all the damage of the step is one event, so a once-only line two assignments would both hit is the
            // player's to order.
            if (redirectingEffects.contains(redirect.effectId)) {
                refused = QStringLiteral("%1 would redirect the damage of more than one source at once; "
                                         "send the damage by hand")
                              .arg(redirect.name);
                gaplog::noteResolveGap(game, QStringLiteral("refused:combat-damage"), redirect.name, {},
                                       QStringLiteral("DamageDone"), QStringLiteral("once-effect:order"),
                                       QStringLiteral("combat"));
            } else {
                redirectingEffects.append(redirect.effectId);
            }
        }
        if (refused.isEmpty() && redirect.holder &&
            (damagecounters::lineActive(library, redirect.holder) ||
             (hit.victimCard && hasRemoval(hit.victim, hit.victimCard)))) {
            refused = QStringLiteral("%1 redirects this damage and a counter-removal line also applies; "
                                     "send the damage by hand")
                          .arg(redirect.holder->getName());
            gaplog::noteResolveGap(game, QStringLiteral("refused:combat-damage"), redirect.holder->getName(), {},
                                   QStringLiteral("DamageDone"), refused, QStringLiteral("combat"));
        }
        if (!refused.isEmpty()) {
            return refused;
        }
        if (redirect.applies()) {
            const QString refusedHere = onRedirect(hit, redirect);
            if (!refusedHere.isEmpty()) {
                return refusedHere;
            }
            redirects.insert(hit.index, redirect);
        }
    }
    return {};
}

QString
planCombatCountersInstead(Server_Game *game, const rules::CardScriptLibrary &library, const QList<CombatHit> &hits)
{
    for (const CombatHit &hit : hits) {
        int counters = 0;
        QString kind;
        QString reason;
        effectsupport::replacedDamageAmount(game, library, hit.source, hit.controller->getPlayerId(), hit.victim,
                                            hit.victimCard, hit.amount, true, nullptr, nullptr, &counters, &kind, 0,
                                            nullptr, false, &reason);
        if (!reason.isEmpty()) {
            return reason;
        }
        if (const Server_Card *replacer =
                counters > 0 ? effectsupport::counterBlocker(library, serverrules::livePlayers(game),
                                                             effectsupport::CounterPlacement::onCard(
                                                                 hit.victimCard, hit.victim, kind, hit.controller))
                             : nullptr) {
            return QStringLiteral("%1 changes how counters are put; send the damage by hand").arg(nameOf(replacer));
        }
    }
    return {};
}

QString planCombatOnceOnly(Server_Game *game, const rules::CardScriptLibrary &library, const QList<CombatHit> &hits)
{
    QList<int> seen;
    for (const CombatHit &hit : hits) {
        effectsupport::PreventingEffect once;
        QString byEffect;
        if (!effectsupport::effectPreventsDamage(game, library, hit.source, hit.controller->getPlayerId(), hit.victim,
                                                 hit.victimCard, hit.amount, true, &byEffect, &once) ||
            (once.effectId < 0 && !once.contested)) {
            continue;
        }
        if (once.contested || seen.contains(once.effectId)) {
            const QString reason = once.contested
                                       ? QStringLiteral("%1 and another prevention would both stop this damage; "
                                                        "send the damage by hand")
                                             .arg(byEffect)
                                       : QStringLiteral("%1 would stop the damage of more than one source at once; "
                                                        "send the damage by hand")
                                             .arg(byEffect);
            gaplog::noteResolveGap(game, QStringLiteral("refused:combat-damage"), byEffect, {},
                                   QStringLiteral("DamageDone"), QStringLiteral("once-effect:order"),
                                   QStringLiteral("combat"));
            return reason;
        }
        seen.append(once.effectId);
    }
    return {};
}

} // namespace damageplanner
