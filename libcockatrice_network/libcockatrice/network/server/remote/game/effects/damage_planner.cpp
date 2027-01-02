// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#include "damage_planner.h"

#include "../effect_support_card_snapshot.h"
#include "../effect_support_counter_mill.h"
#include "../effect_support_damage.h"
#include "../effect_support_identity.h"
#include "../effect_support_offer_lifecycle.h"
#include "../effect_support_replacement_gates.h"
#include "../server_buff_store.h"
#include "../server_card.h"
#include "../server_card_effects.h"
#include "../server_cardzone.h"
#include "../server_combat.h"
#include "../server_eval_cache.h"
#include "../server_game.h"
#include "../server_gap_recorder.h"
#include "../server_keyword_statics.h"
#include "../server_life_statics.h"
#include "../server_mutators.h"
#include "../server_player.h"
#include "../server_rules_support.h"
#include "../server_turn_service.h"
#include "damage_counter_removal.h"
#include "life_replace.h"
#include "replacement_body.h"

#include <QHash>
#include <algorithm>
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
        mutators::changeLife(gainer, ges, amount, &undoSteps);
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
    // Damage a resolved Effect prevents is not planned; its notices go out when the steps run.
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

bool keywordStateInDoubt(bool unknown, bool unscopedUnknown, const QStringList &uncertain)
{
    if (!unknown) {
        return false;
    }
    if (unscopedUnknown) {
        return true;
    }
    const effectsupport::KeywordDamage doubtful = effectsupport::keywordDamageOf(uncertain);
    return doubtful.lifelink || doubtful.deathtouch || doubtful.minusCounters;
}

bool damageKeywordsInDoubt(const rules::CardScriptLibrary &library,
                           const Server_Card *liveSource,
                           bool keywordsKnown,
                           bool keywordsIncomplete)
{
    if (!keywordsKnown) {
        return true;
    }
    if (!keywordsIncomplete) {
        return false;
    }
    const Server_CardZone *zone = liveSource ? liveSource->getZone() : nullptr;
    if (!zone || zone->getName() != ZoneNames::TABLE) {
        return true;
    }
    bool unknown = false;
    bool unscopedUnknown = false;
    QStringList uncertain;
    (void)combatKeywordsOf(library, liveSource, &unknown, &uncertain, &unscopedUnknown);
    return keywordStateInDoubt(unknown, unscopedUnknown, uncertain);
}

namespace
{

struct PreparedDamageHit
{
    bool active = false;
    bool poison = false;
    bool deathtouch = false;
    bool lifelink = false;
    bool asCounters = false;
    /// Set by the preflight for a hit nothing prevents or turns into counters: @c amount is what it deals. All
    /// the damage of an event is dealt at once (CR 510.2), so this stays right while the other hits are applied.
    bool judged = false;
    int amount = 0;
    QString counterKind;     ///< a planeswalker's or battle's counters the damage takes off
    bool isCreature = false; ///< for infect and wither: true when the types can't be read, too
    bool usesUp = false;     ///< a shield or a once-only Effect line changes this hit and is used up by it
};

struct PendingLifelink
{
    const Server_Card *source = nullptr;
    int controllerId = -1;
    int amount = 0;
    int resultIndex = -1;
};

QString prepareDamageHits(Server_Game *game,
                          const rules::CardScriptLibrary &library,
                          const QList<DamageEventHit> &hits,
                          QList<PreparedDamageHit> &prepared)
{
    prepared.clear();
    prepared.reserve(hits.size());
    QHash<const Server_Card *, QStringList> sourceKeywords;
    for (const DamageEventHit &hit : hits) {
        PreparedDamageHit out;
        out.poison = hit.poison;
        out.deathtouch = hit.deathtouch;
        out.lifelink = hit.lifelink;
        out.asCounters = hit.asCounters;
        if (hit.amount > 0 && hit.victim && hit.source) {
            auto it = sourceKeywords.find(hit.source);
            if (it == sourceKeywords.end()) {
                const rules::CardFacts facts = serverrules::factsOf(library, hit.source, true, false);
                QStringList keywords;
                if (facts.keywordsKnown) {
                    if (damageKeywordsInDoubt(library, hit.source, true, facts.keywordsIncomplete)) {
                        return QStringLiteral("can't tell what %1 does when it deals damage; resolve it by hand")
                            .arg(nameOf(hit.source));
                    }
                    keywords = facts.keywords;
                } else {
                    const Server_CardZone *zone = hit.source->getZone();
                    if (!zone || zone->getName() != ZoneNames::TABLE) {
                        return QStringLiteral("can't tell what %1 does when it deals damage; resolve it by hand")
                            .arg(nameOf(hit.source));
                    }
                    // A token without a script (or a card the facts cannot read) has no printed keywords; combat
                    // keywords still read its state and only refuse when a damage-changing keyword is in doubt.
                    bool unknown = false;
                    bool unscopedUnknown = false;
                    QStringList uncertain;
                    keywords = combatKeywordsOf(library, hit.source, &unknown, &uncertain, &unscopedUnknown);
                    if (keywordStateInDoubt(unknown, unscopedUnknown, uncertain)) {
                        return QStringLiteral("can't tell what %1 does when it deals damage; resolve it by hand")
                            .arg(nameOf(hit.source));
                    }
                }
                if (serverrules::witherDamageActive(game, library)) {
                    keywords.append(QStringLiteral("Wither")); // A WitherDamage static
                }
                it = sourceKeywords.insert(hit.source, keywords);
            }
            const effectsupport::KeywordDamage kind = effectsupport::keywordDamageOf(it.value());
            out.poison = out.poison || kind.poison;
            out.deathtouch = out.deathtouch || kind.deathtouch;
            out.lifelink = out.lifelink || kind.lifelink;
            out.asCounters = out.asCounters || kind.minusCounters;
        }
        out.active = hit.amount > 0 && hit.victim &&
                     (!hit.victimCard || (hit.victimCard->getZone() &&
                                          hit.victimCard->getZone()->getName() == QLatin1String(ZoneNames::TABLE)));
        prepared.append(out);
    }
    return {};
}

bool hasCombatFog(Server_Game *game, QString *by = nullptr)
{
    for (const EndOfTurnBuff &buff : game->buffs().getEotBuffs()) {
        if (buff.combatFog) {
            if (by) {
                *by = buff.sourceName;
            }
            return true;
        }
    }
    return false;
}

/// Whether infect and wither damage to @p card comes as -1/-1 counters: it is a creature, or its types can't be read.
bool damagedAsCreature(const rules::CardScriptLibrary &library, const Server_Card *card)
{
    const rules::CardFacts facts = serverrules::factsOf(library, card, false);
    return facts.types.isEmpty() || facts.types.contains(QStringLiteral("Creature"));
}

/// The shield used up after @p shieldUsed more of it: a once-only shield is gone after one event whatever it had left,
/// and which shield took the damage isn't told here, so then none is counted on any more.
int useShieldOf(const Server_Game *game, int before, int shieldUsed)
{
    if (shieldUsed <= 0) {
        return before;
    }
    for (const EndOfTurnBuff &buff : game->buffs().getEotBuffs()) {
        if (buff.preventOnce && buff.preventAmount > 0) {
            return EndOfTurnBuff::kPreventAll;
        }
    }
    return qMin(before, EndOfTurnBuff::kPreventAll - shieldUsed) + shieldUsed;
}

QString preflightDamageEvent(Server_Game *game,
                             const rules::CardScriptLibrary &library,
                             const QList<DamageEventHit> &hits,
                             const DamageEventOptions &options,
                             QList<PreparedDamageHit> &prepared,
                             bool noteGap,
                             DamageForecastUse *use = nullptr)
{
    // @p use: a forecast of events that follow each other; what the earlier ones used up is gone for this one.
    for (int i = 0; i < hits.size() && i < prepared.size(); ++i) {
        if (!prepared.at(i).active) {
            continue;
        }
        const DamageEventHit &hit = hits.at(i);
        const int victimId = hit.victim->getPlayerId();
        const int cardId = hit.victimCard ? hit.victimCard->getId() : -1;
        const int controllerId = hit.sourceController ? hit.sourceController->getPlayerId() : hit.sourceControllerId;
        const bool isCombat = hit.combat || options.combat;
        if (!hit.unpreventable && isCombat &&
            effectsupport::effectTokenPrevention(game, library, hit.source, controllerId, hit.victim, hit.victimCard,
                                                 hit.amount)
                .controller) {
            continue;
        }
        const bool reflectFirst = game->buffs().preventShieldOf(victimId, cardId, hit.source, true) > 0;
        if (!hit.unpreventable && isCombat && !reflectFirst && hasCombatFog(game) &&
            !effectsupport::damageCantBePrevented(game, library, hit.source, controllerId, true, hit.victimCard)) {
            continue;
        }
        if (!hit.unpreventable && !reflectFirst) {
            QString by;
            effectsupport::PreventingEffect once;
            if (use) {
                once.spent = use->effects;
            }
            if (effectsupport::effectPreventsDamage(game, library, hit.source, controllerId, hit.victim, hit.victimCard,
                                                    hit.amount, hit.combat, &by, &once)) {
                if (once.contested) {
                    if (noteGap) {
                        gaplog::noteResolveGap(game, QStringLiteral("refused:resolve"),
                                               hit.source ? nameOf(hit.source) : QString(), {}, {},
                                               QStringLiteral("once-effect:order"), QStringLiteral("resolve"));
                    }
                    return QStringLiteral("%1 and another prevention would both stop this damage; resolve it by hand")
                        .arg(by);
                }
                prepared[i].usesUp = once.effectId >= 0;
                if (use && once.effectId >= 0) {
                    use->effects.append(once.effectId);
                }
                continue;
            }
        }
        bool applies = false;
        bool useShield = false;
        if (options.removal) {
            options.removal(victimId, cardId, applies, useShield);
        }
        const int shield =
            (applies && !useShield)
                ? 0
                : qMax(0, game->buffs().preventShieldOf(victimId, cardId, hit.source) - (use ? use->shield : 0));
        int stopped = 0;
        QString by;
        int counters = 0;
        QString counterType;
        int shieldUsed = 0;
        QString refusal;
        QList<int> retire = use ? use->effects : QList<int>();
        const int amount = effectsupport::replacedDamageAmount(
            game, library, hit.source, controllerId, hit.victim, hit.victimCard, hit.amount, hit.combat, &stopped, &by,
            applies ? nullptr : &counters, &counterType, shield, &shieldUsed, hit.unpreventable, &refusal, &retire);
        if (!refusal.isEmpty()) {
            return refusal;
        }
        prepared[i].judged = !applies && !reflectFirst && shield == 0 && shieldUsed == 0 && stopped == 0 &&
                             counters == 0 && retire.isEmpty() && hit.retireEffectId < 0;
        prepared[i].amount = amount;
        prepared[i].usesUp = shieldUsed > 0 || retire.size() > (use ? use->effects.size() : 0);
        if (use) {
            use->effects = retire;
            use->shield = useShieldOf(game, use->shield, shieldUsed);
        }
        if (prepared.at(i).judged && hit.victimCard) {
            bool kindKnown = false;
            prepared[i].counterKind = serverrules::damageCounterKind(library, hit.victimCard, kindKnown);
            prepared[i].isCreature = damagedAsCreature(library, hit.victimCard);
        }
        if (counters > 0 && hit.victimCard) {
            if (const Server_Card *replacer =
                    effectsupport::counterBlocker(library, serverrules::livePlayers(game),
                                                  effectsupport::CounterPlacement::onCard(
                                                      hit.victimCard, hit.victim, counterType, hit.sourceController))) {
                return QStringLiteral("%1 changes how counters are put; resolve it by hand").arg(nameOf(replacer));
            }
        }
        if (prepared.at(i).asCounters && hit.victimCard) {
            if (damagedAsCreature(library, hit.victimCard)) {
                if (const Server_Card *replacer = effectsupport::counterBlocker(
                        library, serverrules::livePlayers(game),
                        effectsupport::CounterPlacement::onCard(hit.victimCard, hit.victim, QStringLiteral("M1M1"),
                                                                hit.sourceController))) {
                    return QStringLiteral("%1 changes how counters are put; resolve it by hand").arg(nameOf(replacer));
                }
            }
        }
        if (prepared.at(i).poison && !hit.victimCard) {
            if (const Server_Card *replacer =
                    effectsupport::counterBlocker(library, serverrules::livePlayers(game),
                                                  effectsupport::CounterPlacement::onPlayer(
                                                      hit.victim, QStringLiteral("poison"), hit.sourceController))) {
                return QStringLiteral("%1 changes how counters are put; resolve it by hand").arg(nameOf(replacer));
            }
        }
    }
    return {};
}

/// CR 605.3: why a hit can't be dealt where no prompt can wait. Supported prevention and amount lines are applied by
/// the event itself (appliesPrevention / appliesDamageAmount true); any other replacement line, a redirect and a
/// replacement body are refused.
QString immediateRefusal(Server_Game *game,
                         const rules::CardScriptLibrary &library,
                         const QList<DamageEventHit> &hits,
                         const QList<PreparedDamageHit> &prepared,
                         const QList<int> &spent = {})
{
    for (int i = 0; i < hits.size() && i < prepared.size(); ++i) {
        if (!prepared.at(i).active) {
            continue;
        }
        const DamageEventHit &hit = hits.at(i);
        const int controllerId = hit.sourceController ? hit.sourceController->getPlayerId() : hit.sourceControllerId;
        const effectsupport::DamageParties parties{hit.source, controllerId, hit.victim, hit.victimCard, hit.combat};
        if (const Server_Card *replacer =
                blockingReplacer(library, serverrules::livePlayers(game), rules::ReplacementSpec::DamageEvent, nullptr,
                                 {}, {}, true, true, nullptr, effectsupport::EventSubject::ofDamage({parties}))) {
            return QStringLiteral("%1 changes how damage is dealt; tap it by hand").arg(replacer->getName());
        }
        const effectsupport::DamageRedirect redirect = effectsupport::damageRedirect(
            game, library, hit.source, controllerId, hit.victim, hit.victimCard, hit.amount, hit.combat, spent);
        if (!redirect.refusal.isEmpty()) {
            return redirect.refusal;
        }
        if (redirect.applies()) {
            return QStringLiteral("%1 sends this damage elsewhere; tap it by hand")
                .arg(redirect.holder ? redirect.holder->getName() : redirect.name);
        }
        const effectsupport::DamageBodyHit body = effectsupport::damageBody(
            game, library, hit.source, controllerId, hit.victim, hit.victimCard, hit.amount, hit.combat, spent);
        if (!body.refusal.isEmpty()) {
            return body.refusal;
        }
        if (body.holder || body.effectId >= 0) {
            return QStringLiteral("%1 replaces this damage; tap it by hand")
                .arg(body.holder ? body.holder->getName() : QStringLiteral("an effect"));
        }
    }
    return {};
}

} // namespace

QString checkDamageEvent(Server_Game *game,
                         const rules::CardScriptLibrary &library,
                         const QList<DamageEventHit> &hits,
                         const DamageEventOptions &options)
{
    // The checks only read, so all the hits are judged from one reading of the board.
    const serverrules::BoardEvalScope evalScope(game, library);
    QList<PreparedDamageHit> prepared;
    QString refusal = prepareDamageHits(game, library, hits, prepared);
    if (!refusal.isEmpty()) {
        return refusal;
    }
    if (options.immediate) {
        refusal = immediateRefusal(game, library, hits, prepared);
        if (!refusal.isEmpty()) {
            return refusal;
        }
    }
    return preflightDamageEvent(game, library, hits, options, prepared, true);
}

bool EventShieldCounters::held(const Server_Game *game, const Server_Card *card)
{
    return card && game->getAutomateCardEffects() &&
           card->getCounter(card->counterIdForType(QStringLiteral("shield"))) > 0;
}

QString applyDamageEvent(Server_Game *game,
                         const rules::CardScriptLibrary &library,
                         const QList<DamageEventHit> &hits,
                         const DamageEventOptions &options,
                         QList<DamageEventResult> *results)
{
    if (!game || !options.ges) {
        return {};
    }
    // Open while the board is only read, and closed before each change below: not every change drops the cache.
    std::optional<serverrules::BoardEvalScope> reads;
    reads.emplace(game, library);
    QList<PreparedDamageHit> prepared;
    QString refusal = prepareDamageHits(game, library, hits, prepared);
    if (!refusal.isEmpty()) {
        return refusal;
    }
    refusal = preflightDamageEvent(game, library, hits, options, prepared, false);
    if (!refusal.isEmpty()) {
        return refusal;
    }
    GameEventStorage &ges = *options.ges;
    ResolveRecord localRecord;
    ResolveRecord &record = options.record ? *options.record : localRecord;
    QList<ResolveUndoStep> &steps = record.steps;
    QSet<int> localRetire;
    QSet<int> &retireEffects = options.effectsToRetire ? *options.effectsToRetire : localRetire;
    EventShieldCounters shieldCounterUsed;
    QList<PendingLifelink> pendingLifelink;
    if (results) {
        results->clear();
        results->reserve(hits.size());
        for (int i = 0; i < hits.size(); ++i) {
            results->append(DamageEventResult());
        }
    }
    const int noticePlayerId = options.noticePlayerId >= 0 ? options.noticePlayerId : game->turn().getActivePlayer();
    const auto appendStep = [&](const ResolveUndoStep &step) { steps.append(step); };
    const auto addRetire = [&](int effectId) {
        if (effectId >= 0) {
            retireEffects.insert(effectId);
        }
    };
    const auto addPrevented = [&](int amount) {
        if (options.preventedTotal && amount > 0) {
            *options.preventedTotal += amount;
        }
    };
    // A caller that collects the events gets them once all the damage is dealt, from one reading of the board.
    struct DealtHit
    {
        const DamageEventHit *hit;
        int controllerId;
        Server_Player *victim;
        Server_Card *victimCard;
        int amount;
        int marked; ///< the victim's marked damage right after this hit
    };
    QList<DealtHit> dealtHits;
    const auto noteDamage = [&](const DamageEventHit &hit, Server_Player *victim, Server_Card *victimCard, int amount) {
        if (amount <= 0 || !victim) {
            return;
        }
        const int controllerId = hit.sourceController ? hit.sourceController->getPlayerId() : hit.sourceControllerId;
        if (hit.source && controllerId >= 0 && options.damageEvents) {
            dealtHits.append(
                {&hit, controllerId, victim, victimCard, amount, victimCard ? victimCard->getDamage() : 0});
        } else if (hit.source && controllerId >= 0) {
            const TriggerEvent event =
                effectsupport::damageEvent(library, const_cast<Server_Card *>(hit.source), controllerId, victim,
                                           victimCard, hit.combat, hit.sourceAttacking, amount);
            game->noteTriggerEvent(event);
        } else if (!victimCard && game->getAutomateCardEffects()) {
            game->notePlayerDamage(victim->getPlayerId(), amount, hit.combat);
        }
    };

    // Set once an Effect, a shield or a counter line was used up: the hits after that are judged again.
    bool judgeAgain = false;
    for (int hitIndex = 0; hitIndex < hits.size(); ++hitIndex) {
        const DamageEventHit &hit = hits.at(hitIndex);
        const PreparedDamageHit &kind = prepared.at(hitIndex);
        if (!kind.active) {
            continue;
        }
        DamageEventResult localResult;
        DamageEventResult &result = results ? (*results)[hitIndex] : localResult;
        const int controllerId = hit.sourceController ? hit.sourceController->getPlayerId() : hit.sourceControllerId;
        Server_Player *controller = hit.sourceController ? hit.sourceController : findLivePlayer(game, controllerId);
        Server_Player *victim = hit.victim;
        Server_Card *victimCard = hit.victimCard;
        const int victimId = victim->getPlayerId();
        const int cardId = victimCard ? victimCard->getId() : -1;
        const bool isCombat = hit.combat || options.combat;

        const bool judged = kind.judged && !judgeAgain;
        if (hit.retireEffectId >= 0) {
            reads.reset();
            judgeAgain = true;
            ResolveUndoStep retired;
            if (effectsupport::retireEffectStatic(game, hit.retireEffectId, retired)) {
                appendStep(retired);
            }
        }
        if (!judged && !reads) {
            reads.emplace(game, library); // this hit is judged on the board the hits before it left
        }
        // Applied ahead of any other prevention or amount change (rule 616.1).
        if (!judged && !hit.unpreventable && isCombat) {
            const effectsupport::DamageTokenPrevention tokens = effectsupport::effectTokenPrevention(
                game, library, hit.source, controllerId, victim, victimCard, hit.amount);
            if (tokens.controller) {
                reads.reset();
                judgeAgain = true;
                effectsupport::noticeEffectPrevented(ges, noticePlayerId, victimCard, hit.amount, tokens.effectName);
                if (!victimCard) {
                    game->notePlayerDamagePrevented(victimId, hit.amount);
                }
                addPrevented(hit.amount);
                if (options.addTokensOwed) {
                    options.addTokensOwed(tokens.controller, tokens.tokenScript, hit.amount);
                }
                addRetire(tokens.effectId);
                result.prevented = true;
                continue;
            }
        }
        const bool reflectFirst = game->buffs().preventShieldOf(victimId, cardId, hit.source, true) > 0;
        if (!judged && !hit.unpreventable && isCombat && !reflectFirst) {
            QString fogBy;
            if (hasCombatFog(game, &fogBy) &&
                !effectsupport::damageCantBePrevented(game, library, hit.source, controllerId, true, victimCard)) {
                reads.reset();
                effectsupport::noticeEffectPrevented(ges, noticePlayerId, victimCard, hit.amount, fogBy);
                if (!victimCard) {
                    game->notePlayerDamagePrevented(victimId, hit.amount);
                }
                addPrevented(hit.amount);
                result.prevented = true;
                continue;
            }
        }
        if (!judged && !hit.unpreventable && !reflectFirst) {
            QString byEffect;
            effectsupport::PreventingEffect once;
            if (effectsupport::effectPreventsDamage(game, library, hit.source, controllerId, victim, victimCard,
                                                    hit.amount, hit.combat, &byEffect, &once)) {
                reads.reset();
                judgeAgain = true;
                if (once.effectId >= 0) {
                    ResolveUndoStep retired;
                    if (effectsupport::retireEffectStatic(game, once.effectId, retired)) {
                        appendStep(retired);
                    }
                }
                if (once.gainLifePlayerId >= 0) {
                    if (auto *gainer = qobject_cast<Server_Player *>(game->getPlayers().value(once.gainLifePlayerId))) {
                        mutators::changeLife(gainer, ges, hit.amount, &steps);
                    }
                }
                effectsupport::noticeEffectPrevented(ges, noticePlayerId, victimCard, hit.amount, byEffect);
                if (!victimCard) {
                    game->notePlayerDamagePrevented(victimId, hit.amount);
                }
                addPrevented(hit.amount);
                result.prevented = true;
                continue;
            }
        }
        if (!hit.unpreventable && !reflectFirst && shieldCounterUsed.covers(victimCard, hit.unpreventable) &&
            !effectsupport::damageCantBePrevented(game, library, hit.source, controllerId, true, victimCard)) {
            effectsupport::noticeEffectPrevented(ges, noticePlayerId, victimCard, hit.amount,
                                                 QStringLiteral("shield counter"));
            addPrevented(hit.amount);
            result.prevented = true;
            continue;
        }

        bool removalApplies = false;
        bool removalUseShield = false;
        if (options.removal) {
            options.removal(victimId, cardId, removalApplies, removalUseShield);
        }
        int stoppedByLines = 0;
        int shieldUsed = 0;
        QString linesBy;
        int countersOwed = 0;
        QString counterKind;
        const int shield =
            (removalApplies && !removalUseShield) ? 0 : game->buffs().preventShieldOf(victimId, cardId, hit.source);
        QList<int> amountEffectsUsed;
        int amount = judged ? kind.amount
                            : effectsupport::replacedDamageAmount(
                                  game, library, hit.source, controllerId, victim, victimCard, hit.amount, hit.combat,
                                  &stoppedByLines, &linesBy, removalApplies ? nullptr : &countersOwed, &counterKind,
                                  shield, &shieldUsed, hit.unpreventable, nullptr, &amountEffectsUsed);
        for (int effectId : amountEffectsUsed) {
            addRetire(effectId);
        }
        if (removalApplies && amount > 0 && !hit.unpreventable &&
            !effectsupport::damageCantBePrevented(game, library, hit.source, controllerId, hit.combat, victimCard)) {
            stoppedByLines += amount;
            linesBy = nameOf(victimCard);
            amount = 0;
        }
        if (shieldUsed > 0) {
            reads.reset();
            judgeAgain = true;
            const auto shieldCounters = [&] {
                return victimCard ? victimCard->getCounter(victimCard->counterIdForType(QStringLiteral("shield"))) : 0;
            };
            const int before = shieldCounters();
            const int prevented =
                effectsupport::usePreventShields(game, victim, victimCard, shieldUsed, record, ges, noticePlayerId,
                                                 hit.source, &library, hit.combat, hit.unpreventable);
            addPrevented(prevented);
            if (victimCard && shieldCounters() < before) {
                shieldCounterUsed.spend(victimCard);
            }
        }
        if (countersOwed > 0 && victimCard) {
            reads.reset();
            judgeAgain = true;
            if (const Server_Card *replacer = effectsupport::counterBlocker(
                    library, serverrules::livePlayers(game),
                    effectsupport::CounterPlacement::onCard(victimCard, victim, counterKind, controller))) {
                return QStringLiteral("%1 changes how counters are put; resolve it by hand").arg(nameOf(replacer));
            }
            Server_CardZone *victimTable = victim->getZones().value(ZoneNames::TABLE);
            // Damage dealt as counters (CR 120.3d, Wither/infect) is a put: addCounters applies the replacements.
            QList<ResolveUndoStep> counterSteps;
            if (victimTable &&
                effecthandlers::addCounters(ges, victim, victimTable, victimCard, counterKind, countersOwed,
                                            {controller}, &counterSteps, false) > 0 &&
                !counterSteps.isEmpty()) {
                appendStep(counterSteps.first());
            }
        }
        if (stoppedByLines > 0) {
            reads.reset();
            effectsupport::noticeEffectPrevented(ges, noticePlayerId, victimCard, stoppedByLines, linesBy);
            if (!victimCard) {
                game->notePlayerDamagePrevented(victimId, stoppedByLines);
            }
            addPrevented(stoppedByLines);
            result.prevented = true;
        }
        if (countersOwed == 0 && amount != hit.amount && amount + stoppedByLines + shieldUsed != hit.amount &&
            options.summary) {
            *options.summary += QStringLiteral("; other effects change %1's %2 damage to %3 to %4")
                                    .arg(hit.source ? nameOf(hit.source) : QStringLiteral("a source"))
                                    .arg(hit.amount)
                                    .arg(victimCard ? nameOf(victimCard) : victim->getPlayerName())
                                    .arg(amount);
        }
        if (amount <= 0) {
            continue;
        }
        result.dealt = amount;
        if (victimCard) {
            if (!judged && !reads) {
                reads.emplace(game, library);
            }
            bool counterKindKnown = false;
            const QString counterKindForTarget =
                judged ? kind.counterKind : serverrules::damageCounterKind(library, victimCard, counterKindKnown);
            if (!counterKindForTarget.isEmpty()) {
                reads.reset();
                Server_CardZone *victimTable = victim->getZones().value(ZoneNames::TABLE);
                const int held = victimCard->getCounter(victimCard->counterIdForType(counterKindForTarget));
                const int taken = qMin(held, amount);
                QList<ResolveUndoStep> offSteps;
                if (taken > 0 && victimTable) {
                    if (effecthandlers::removeCounters(ges, victim, victimTable, victimCard, counterKindForTarget,
                                                       taken, &offSteps) > 0) {
                        appendStep(offSteps.first());
                        if (options.summary) {
                            *options.summary +=
                                QStringLiteral("; %1 lost %2 %3 counter(s)")
                                    .arg(nameOf(victimCard), QString::number(taken), counterKindForTarget);
                        }
                        if (held == taken && serverrules::loyaltyCountersOn(victimCard) == 0 &&
                            options.noCountersLeft) {
                            options.noCountersLeft->append({victim, victimCard});
                        }
                    }
                }
                noteDamage(hit, victim, victimCard, amount);
                result.cardDamage = true;
            } else {
                const bool isCreature = judged ? kind.isCreature : damagedAsCreature(library, victimCard);
                reads.reset();
                if (kind.asCounters && isCreature) {
                    const QString counterType = QStringLiteral("M1M1");
                    if (const Server_Card *replacer = effectsupport::counterBlocker(
                            library, serverrules::livePlayers(game),
                            effectsupport::CounterPlacement::onCard(victimCard, victim, counterType, controller))) {
                        return QStringLiteral("%1 changes how counters are put; resolve it by hand")
                            .arg(nameOf(replacer));
                    }
                    Server_CardZone *victimTable = victim->getZones().value(ZoneNames::TABLE);
                    QList<ResolveUndoStep> counterSteps;
                    const int landing =
                        victimTable ? effecthandlers::addCounters(ges, victim, victimTable, victimCard, counterType,
                                                                  amount, {controller}, &counterSteps, false)
                                    : 0;
                    if (landing > 0 && !counterSteps.isEmpty()) {
                        appendStep(counterSteps.first());
                        if (options.summary) {
                            *options.summary +=
                                QStringLiteral("; %1 gets %2 -1/-1 counter(s)").arg(nameOf(victimCard)).arg(landing);
                        }
                    }
                    result.asCounters = true;
                    result.deathtouchDamage = kind.deathtouch;
                    result.lethal = kind.deathtouch;
                    if (kind.deathtouch) {
                        if (options.damaged) {
                            options.damaged->append({victimCard, victim, 0, true});
                        }
                        if (options.damagedNames) {
                            options.damagedNames->insert({victimId, victimCard->getId()}, nameOf(victimCard));
                        }
                    }
                    noteDamage(hit, victim, victimCard, amount);
                    result.cardDamage = true;
                } else {
                    const int before = victimCard->getDamage();
                    mutators::setCardDamage(victim, ges, victimCard->getId(), before + amount);
                    const int delta = victimCard->getDamage() - before;
                    if (delta > 0 && options.addDamageUndo) {
                        ResolveUndoStep dmgStep;
                        dmgStep.kind = ResolveUndoStep::Damage;
                        dmgStep.playerId = victimId;
                        dmgStep.cardId = victimCard->getId();
                        dmgStep.delta = delta;
                        appendStep(dmgStep);
                    }
                    if (options.damaged) {
                        options.damaged->append({victimCard, victim, delta, kind.deathtouch});
                    }
                    if (options.damagedNames) {
                        options.damagedNames->insert({victimId, victimCard->getId()}, nameOf(victimCard));
                    }
                    result.marked = delta;
                    result.deathtouchDamage = kind.deathtouch;
                    result.lethal = kind.deathtouch;
                    result.cardDamage = true;
                    if (delta > 0) {
                        noteDamage(hit, victim, victimCard, delta);
                    }
                }
            }
        } else {
            reads.reset();
            const bool poison = kind.poison;
            if (poison) {
                if (const Server_Card *replacer = effectsupport::counterBlocker(
                        library, serverrules::livePlayers(game),
                        effectsupport::CounterPlacement::onPlayer(victim, QStringLiteral("poison"), controller))) {
                    return QStringLiteral("%1 changes how counters are put; resolve it by hand").arg(nameOf(replacer));
                }
                const int landing = effectsupport::replacedPlayerCounterCount(
                    library, serverrules::livePlayers(game), victim, QStringLiteral("poison"), amount, controller);
                effectsupport::putPoisonCounters(ges, victim, landing, steps);
                result.poisonCounters = landing;
                if (options.summary && (landing != amount || hit.redirected)) {
                    *options.summary +=
                        QStringLiteral("; %1 gets %2 poison counter(s)").arg(victim->getPlayerName()).arg(landing);
                }
            }
            if (hit.commander) {
                ResolveUndoStep commanderStep;
                commanderStep.kind = ResolveUndoStep::Counter;
                commanderStep.playerId = victimId;
                commanderStep.counterId = victim->getCommanderDamageCounterId(hit.source);
                commanderStep.delta = amount;
                bool changed = false;
                if (poison) {
                    commanderStep.noLifeMirror = true;
                    changed = victim->changeCounter(commanderStep.counterId, amount, ges, false);
                } else {
                    changed = victim->changeCounter(commanderStep.counterId, amount, ges);
                }
                if (!changed) {
                    continue;
                }
                appendStep(commanderStep);
                result.commanderDamage = true;
            } else if (!poison) {
                mutators::changeLife(victim, ges, -amount, &steps, true);
                result.lifeLost = amount;
            }
            noteDamage(hit, victim, nullptr, amount);
        }
        if (kind.lifelink && controllerId >= 0 && amount > 0) {
            bool merged = false;
            for (PendingLifelink &entry : pendingLifelink) {
                if (entry.source == hit.source && entry.controllerId == controllerId) {
                    entry.amount += amount;
                    merged = true;
                    break;
                }
            }
            if (!merged) {
                pendingLifelink.append({hit.source, controllerId, amount, results ? hitIndex : -1});
            }
        }
    }
    reads.reset();
    if (!dealtHits.isEmpty()) {
        const serverrules::BoardEvalScope eventReads(game, library);
        for (const DealtHit &dealt : std::as_const(dealtHits)) {
            TriggerEvent event = effectsupport::damageEvent(
                library, const_cast<Server_Card *>(dealt.hit->source), dealt.controllerId, dealt.victim,
                dealt.victimCard, dealt.hit->combat, dealt.hit->sourceAttacking, dealt.amount);
            if (dealt.victimCard) {
                event.damagedMarkedAtEvent = dealt.marked;
            }
            options.damageEvents->append(event);
        }
    }
    for (const PendingLifelink &entry : pendingLifelink) {
        if (entry.amount <= 0 || entry.controllerId < 0) {
            continue;
        }
        if (Server_Player *gainer = findLivePlayer(game, entry.controllerId)) {
            mutators::changeLife(gainer, ges, entry.amount, &steps);
            if (results && entry.resultIndex >= 0 && entry.resultIndex < results->size()) {
                (*results)[entry.resultIndex].lifeGained = entry.amount;
            }
        }
    }
    if (!options.effectsToRetire) {
        for (int effectId : retireEffects) {
            ResolveUndoStep retired;
            if (effectsupport::retireEffectStatic(game, effectId, retired)) {
                appendStep(retired);
            }
        }
    }
    if (options.retireSpentShields) {
        effectsupport::retireSpentPreventShields(game, record);
    }
    if (!options.record && options.undoSteps) {
        options.undoSteps->append(steps);
    }
    return {};
}

QString immediateDamageRefusal(Server_Game *game, const rules::CardScriptLibrary &library, const DamageEventHit &hit)
{
    DamageEventOptions options;
    options.immediate = true;
    return checkDamageEvent(game, library, {hit}, options);
}

DamageForecast forecastImmediateDamage(Server_Game *game,
                                       const rules::CardScriptLibrary &library,
                                       const DamageEventHit &hit,
                                       DamageForecastUse *use)
{
    const serverrules::BoardEvalScope evalScope(game, library);
    // Only a question: what the lines refuse is no gap until the damage is really dealt.
    const gaplog::QuietProbe quiet;
    const gaplog::ResolveRefusalScope unrecorded(game);
    DamageForecastUse own;
    DamageForecastUse &used = use ? *use : own;
    DamageForecast out;
    QList<PreparedDamageHit> prepared;
    out.refusal = prepareDamageHits(game, library, {hit}, prepared);
    if (out.refusal.isEmpty()) {
        out.refusal = immediateRefusal(game, library, {hit}, prepared, used.effects);
    }
    if (out.refusal.isEmpty()) {
        out.refusal = preflightDamageEvent(game, library, {hit}, {}, prepared, false, &used);
    }
    if (!out.refusal.isEmpty() || !hit.victim || hit.victimCard ||
        game->buffs().preventShieldOf(hit.victim->getPlayerId(), -1, hit.source, true) > 0) {
        return out; // a reflecting shield deals the damage again, to a player this does not judge
    }
    out.known = true;
    out.dealt = prepared.first().amount;
    out.usesUp = prepared.first().usesUp;
    out.lifeLost = out.dealt;
    if (out.dealt > 0 && !prepared.first().poison) { // poison counters are no life, but they aren't free either
        const Server_Card *unreadable = nullptr;
        out.lifeLost = serverrules::canLoseLife(hit.victim)
                           ? qMax(out.dealt, effectsupport::replacedLifeLoss(library, serverrules::livePlayers(game),
                                                                             out.dealt, hit.victim, true, &unreadable))
                           : 0;
    }
    return out;
}

QString dealImmediateDamage(Server_Game *game,
                            const rules::CardScriptLibrary &library,
                            GameEventStorage &ges,
                            const DamageEventHit &hit,
                            ImmediateDamageOutcome &outcome)
{
    DamageEventOptions options;
    options.ges = &ges;
    ResolveRecord record; // keeps the steps even if the event stops halfway, so undo can take back what was done
    options.record = &record;
    options.damageEvents = &outcome.events;
    options.noticePlayerId = hit.victim ? hit.victim->getPlayerId() : -1;
    options.retireSpentShields = true;
    QList<DamageEventResult> results;
    const QString refusal = applyDamageEvent(game, library, {hit}, options, &results);
    outcome.steps += record.steps;
    if (refusal.isEmpty() && !results.isEmpty()) {
        outcome.dealt = results.first().dealt;
    }
    return refusal;
}

QString DamagePlanner::refusal(const Server_Card *source, bool sourceMine, const QString &damageApi)
{
    return damageRefusal(source, sourceMine, damageApi);
}

bool DamagePlanner::divide(const QList<Target> &targets, int total, QList<int> &split)
{
    return divideAmong(targets, total, QStringLiteral("damage"), split);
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

void DamagePlanner::enterHit(const DamageHit &hit, int defaultController)
{
    if (hit.source) {
        // The source of a hit is only read, never changed; the planner's own source member is not const.
        effectDamageSource = const_cast<Server_Card *>(hit.source);
        Server_CardZone *zone = hit.source->getZone();
        auto *owner = zone && zone->getName() == ZoneNames::TABLE ? zone->getPlayer() : nullptr;
        effectDamageSourceController = owner ? owner->getPlayerId() : defaultController;
    }
}

void DamagePlanner::noteOnceOnly(int effectId)
{
    if (batchHits < 2 || effectId < 0) {
        return;
    }
    const auto user = onceOnlyUser.constFind(effectId);
    if (user == onceOnlyUser.cend()) {
        onceOnlyUser.insert(effectId, effectDamageSource);
    } else if (user.value() != effectDamageSource) {
        onceContested = true;
    }
}

QString DamagePlanner::sharedShieldRefusal(const QList<DamageHit> &hits, int defaultController)
{
    Server_Card *victimCard = hits.first().card;
    Server_Player *victim =
        victimCard ? qobject_cast<Server_Player *>(victimCard->getZone()->getPlayer()) : hits.first().player;
    const int victimId = victim->getPlayerId();
    const int cardId = victimCard ? victimCard->getId() : -1;
    QList<DamageHit> shielded;
    int shield = 0;
    int total = 0;
    for (const DamageHit &hit : hits) {
        enterHit(hit, defaultController);
        const int stops = game->buffs().preventShieldOf(victimId, cardId, effectDamageSource);
        if (stops <= 0 || damageUnpreventable ||
            effectsupport::damageCantBePrevented(game, library, effectDamageSource, effectDamageSourceController, false,
                                                 victimCard)) {
            continue;
        }
        shielded.append(hit);
        shield = stops;
        total += hit.amount;
    }
    if (shielded.size() < 2) {
        return {};
    }
    const QString refusal = QStringLiteral("%1 has a prevention shield and several sources damage it at once, so which "
                                           "damage it prevents is a choice; resolve it by hand")
                                .arg(victimCard ? nameOf(victimCard) : victim->getPlayerName());
    for (const EndOfTurnBuff &buff : game->buffs().getEotBuffs()) {
        if (buff.preventAmount <= 0 || buff.preventCombatOnly ||
            (!buff.preventAnyVictim && (buff.targetPlayerId != victimId || buff.targetCardId != cardId))) {
            continue;
        }
        const auto covers = std::count_if(shielded.cbegin(), shielded.cend(), [&](const DamageHit &hit) {
            return BuffStore::preventShieldFrom(buff, hit.source);
        });
        // A shield for one source's damage, or for the next source only, isn't shared by all of them.
        if (covers > 0 && (covers < shielded.size() || (buff.preventOnce && !buff.preventAnyVictim))) {
            return refusal;
        }
    }
    shield -= victimCard ? plannedPrevented.value(victimCard) : plannedPlayerPrevented.value(victim);
    if (shield <= 0 || shield >= total) {
        return {};
    }
    // CR 615.7: the shield runs out, and the victim's side picks the damage it stops. That only matters when the hits
    // do different things or other lines change how much they deal, other than by one factor for all of them.
    std::optional<std::tuple<bool, bool, bool, int>> first;
    for (const DamageHit &hit : std::as_const(shielded)) {
        enterHit(hit, defaultController);
        if (const QString reason = damageRefusal(hit.source, hit.sourceMine); !reason.isEmpty()) {
            return reason;
        }
        const effectsupport::KeywordDamage kind = effectsupport::keywordDamageOf(damageKeywords);
        const auto dealt = [&](int amount) {
            return effectsupport::replacedDamageAmount(game, library, effectDamageSource, effectDamageSourceController,
                                                       victim, victimCard, amount, false);
        };
        const int factor = dealt(1);
        const std::tuple<bool, bool, bool, int> does(kind.lifelink, victimCard ? kind.minusCounters : kind.poison,
                                                     victimCard && kind.deathtouch, factor);
        if (!first) {
            first = does;
        }
        if (does != *first || dealt(hit.amount) != factor * hit.amount) {
            return refusal;
        }
    }
    return {};
}

QString DamagePlanner::dealBatch(const QList<DamageHit> &hits)
{
    Server_Card *const savedSource = effectDamageSource;
    const int savedController = effectDamageSourceController;
    const auto enter = [&](const DamageHit &hit) { enterHit(hit, savedController); };
    const auto battlefieldOf = [](const DamageHit &hit) {
        return hit.card
                   ? qobject_cast<Server_Player *>(hit.card->getZone() ? hit.card->getZone()->getPlayer() : nullptr)
                   : nullptr;
    };
    eventRemoval.clear();
    eventLineAfterShield.clear();
    eventShieldCards.clear();
    eventShieldStep.clear();
    eventShields.clear();
    QString result;
    // CR 120.2, 510.2: the hits of one batch are one simultaneous damage event. A permanent several of them hit takes
    // a shield counter (CR 122.1c) or a "prevent that damage and remove a counter" line (CR 614.5) once for all of it.
    QHash<Server_Card *, QList<int>> eventHits;
    QList<Server_Card *> eventOrder;
    for (int i = 0; i < hits.size(); ++i) {
        Server_Card *each = hits.at(i).card;
        if (each && hits.at(i).amount > 0) {
            if (!eventHits.contains(each)) {
                eventOrder.append(each);
            }
            eventHits[each].append(i);
        }
    }
    for (Server_Card *each : eventOrder) {
        const QList<int> event = eventHits.value(each);
        Server_Player *battlefield = battlefieldOf(hits.at(event.first()));
        const bool shielded = EventShieldCounters::held(game, each);
        const bool line = damagecounters::lineActive(library, each);
        if (event.size() < 2 || !battlefield || (!shielded && !line)) {
            continue; // one hit is its own event: damageCardDirect judges it
        }
        QList<damagecounters::Hit> damagers;
        bool allUnpreventable = true;
        for (int i : event) {
            const DamageHit &hit = hits.at(i);
            enter(hit);
            // An EOT prevention shield next to a shield counter or a counter line is ordered by the player (CR 616.1)
            // for each source: not planned for an event of several.
            if (game->buffs().preventShieldOf(battlefield->getPlayerId(), each->getId(), hit.source) > 0) {
                result = QStringLiteral("%1 has a prevention shield and is damaged by several creatures at once; "
                                        "resolve it by hand")
                             .arg(nameOf(each));
                break;
            }
            const bool unpreventable =
                damageUnpreventable || effectsupport::damageCantBePrevented(game, library, hit.source,
                                                                            effectDamageSourceController, false, each);
            allUnpreventable = allUnpreventable && unpreventable;
            damagers.append({hit.source, effectDamageSourceController, hit.amount, unpreventable});
        }
        if (!result.isEmpty()) {
            break;
        }
        // CR 122.1c: a shield counter is prevention, so damage that can't be prevented leaves it alone and the
        // counter line is judged as for any other damage.
        if (shielded && !allUnpreventable) {
            eventShieldCards.insert(each);
            damagecounters::Outcome none; // the shield counter prevents the damage; a counter line has none left
            eventRemoval.insert(each, none);
            // The hits that can't be prevented go through the shield counter; the counter line is judged for them.
            QList<damagecounters::Hit> through;
            for (const damagecounters::Hit &d : damagers) {
                if (d.unpreventable) {
                    through.append(d);
                }
            }
            if (line && !through.isEmpty()) {
                enter(hits.at(event.first()));
                damagecounters::Outcome after = damagecounters::decide(game, library, battlefield, each, through, false,
                                                                       0, plannedCounterLoss.value(each), ask);
                if (!after.refusal.isEmpty()) {
                    result = after.refusal;
                    break;
                }
                if (after.asking) {
                    result = QStringLiteral("asking");
                    break;
                }
                eventLineAfterShield.insert(each, after);
            }
            continue;
        }
        enter(hits.at(event.first()));
        damagecounters::Outcome outcome = damagecounters::decide(game, library, battlefield, each, damagers, false, 0,
                                                                 plannedCounterLoss.value(each), ask);
        if (!outcome.refusal.isEmpty()) {
            result = outcome.refusal;
            break;
        }
        if (outcome.asking) {
            result = QStringLiteral("asking"); // `halted` is set; the callers return prompts.refusal
            break;
        }
        eventRemoval.insert(each, outcome);
    }
    // What several sources share on one victim: a shield is used up across them (CR 615.7).
    QHash<QPair<const Server_Card *, const Server_Player *>, QList<DamageHit>> byVictim;
    batchHits = 0;
    batchTakers.clear();
    batchChained.clear();
    for (const DamageHit &hit : hits) {
        if (hit.amount > 0 && (hit.card ? battlefieldOf(hit) != nullptr : hit.player != nullptr)) {
            ++batchHits;
            if (hit.card) {
                batchTakers.insert(hit.card);
            }
            byVictim[{hit.card, hit.card ? nullptr : hit.player}].append(hit);
        }
    }
    for (auto it = byVictim.cbegin(); result.isEmpty() && it != byVictim.cend(); ++it) {
        if (it.value().size() > 1) {
            result = sharedShieldRefusal(it.value(), savedController);
        }
    }
    onceOnlyUser.clear();
    onceContested = false;
    for (int i = 0; result.isEmpty() && i < hits.size(); ++i) {
        const DamageHit &hit = hits.at(i);
        enter(hit);
        result = damageRefusal(hit.source, hit.sourceMine);
        if (result.isEmpty()) {
            if (hit.card) {
                Server_Player *battlefield = battlefieldOf(hit);
                result = battlefield ? damageCard(hit.card, battlefield, hit.amount)
                                     : QStringLiteral("%1 is not on a battlefield").arg(nameOf(hit.card));
            } else if (hit.player) {
                result = damagePlayers({hit.player}, hit.amount);
            }
        }
        if (result.isEmpty() && onceContested) {
            result =
                QStringLiteral("an effect that works once would change the damage of more than one source; resolve "
                               "it by hand");
        }
    }
    batchHits = 0;
    eventRemoval.clear();
    eventLineAfterShield.clear();
    eventShieldCards.clear();
    eventShieldStep.clear();
    eventShields.clear();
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
        // A creature that died deals its damage as it last was, so its departed keywords decide.
        const rules::CardFacts facts =
            lastKnown ? *lastKnown : serverrules::factsOf(library, source, sourceMine, false);
        // CR 708.2a: a face-down permanent has no abilities of its own, but it still keeps keywords granted from
        // outside, so an unreadable keyword state is refused for it too. Only a doubt about a keyword that changes
        // damage matters: one about flying doesn't stop the damage.
        if (damageKeywordsInDoubt(library, lastKnown ? nullptr : source, facts.keywordsKnown,
                                  facts.keywordsIncomplete)) {
            return QStringLiteral("can't tell what %1 does when it deals damage; resolve it by hand")
                .arg(nameOf(source));
        }
        sourceKeywords = facts.keywords;
    } else {
        // A spell or an ability whose DamageSource$ names no other permanent deals damage as its own source: read
        // its source's keywords (live while it is the same object, else its last-known facts), or the spell's printed
        // and stack-granted keywords.
        bool readSource = false;
        if (card->isOfferedTrigger()) {
            const serverrules::OwnSourceKeywords own = serverrules::ownSourceKeywords(
                library, card, sourcePermanent, effectDamageSourceController == caster->getPlayerId());
            if (own.sourceKnown) {
                if (damageKeywordsInDoubt(library, own.liveSource, own.keywordsKnown, own.keywordsIncomplete)) {
                    return QStringLiteral("can't tell what %1 does when it deals damage; resolve it by hand")
                        .arg(own.name.isEmpty() ? nameOf(card) : own.name);
                }
                sourceKeywords = own.keywords;
                readSource = true;
            }
        }
        if (!readSource) {
            // An `AffectedZone$ Stack` static can give the spell Lifelink, Deathtouch, Infect or Wither
            // the printed face doesn't have; read it the same way, live.
            sourceKeywords.append(grantedStackKeywordsOf(game, library, card).keywords);
        }
    }
    damageKeywords = sourceKeywords;
    if (serverrules::witherDamageActive(game, library)) {
        damageKeywords.append(QStringLiteral("Wither")); // A WitherDamage static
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

void DamagePlanner::appendDamage(Step step)
{
    step.dealsDamage = true;
    nameEventSource(step);
    steps.append(step);
}

bool DamagePlanner::preventedByEffect(Server_Player *victim, Server_Card *victimCard, int amount)
{
    if (damageUnpreventable) {
        return false;
    }
    // CR 616.1: the damaged player orders a redirection (Reflect Damage) and a prevention; the redirect is taken
    // first, so the shield's reflect is not swallowed by an Effect's prevention.
    if (game->buffs().preventShieldOf(victim->getPlayerId(), victimCard ? victimCard->getId() : -1, effectDamageSource,
                                      true) > 0) {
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
        noteOnceOnly(once.effectId);
        if (once.effectId >= 0 && !retiredEffects.contains(once.effectId)) {
            retiredEffects.append(once.effectId);
            Step retire{stepkind::Handler, {}, 0};
            retire.effect = std::make_shared<RetireEffectEffect>(game, once.effectId);
            steps.append(retire);
        }
        // "you gain life equal to the damage prevented this way". A turn-long shield has no Effect
        // to retire but still gains the life.
        if (once.gainLifePlayerId >= 0) {
            Step gain{stepkind::Handler, {}, 0};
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
        keepShield ? 0
                   : game->buffs().preventShieldOf(victim->getPlayerId(), victimCard ? victimCard->getId() : -1,
                                                   effectDamageSource) -
                         (victimCard ? plannedPrevented.value(victimCard) : plannedPlayerPrevented.value(victim));
    // Each victim of one damage step gets a fresh retire list seeded from what was already retired before the
    // step started (so once-only effects apply to all victims in this step without doubling again in later steps).
    const QList<int> usedBefore = stepRetired ? *stepRetired : (damageLinkRetired ? *damageLinkRetired : retiredBefore);
    QList<int> victimRetiredEffects = usedBefore;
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
    // The once-only amount lines that just applied are used up with the rest of the resolve.
    for (int effectId : victimRetiredEffects) {
        if (!usedBefore.contains(effectId)) {
            noteOnceOnly(effectId);
        }
        if (!retiredEffects.contains(effectId)) {
            Step retire{stepkind::Handler, {}, 0};
            retire.effect = std::make_shared<RetireEffectEffect>(game, effectId);
            steps.append(retire);
            retiredEffects.append(effectId);
        }
    }
    if (shieldUsed > 0) {
        (victimCard ? plannedPrevented[victimCard] : plannedPlayerPrevented[victim]) += shieldUsed;
        // CR 122.1c: one shield counter prevents all the damage of the event to its permanent, so the later hits of
        // the event add to the first one's Prevent step, which takes the counter off once.
        const auto merged =
            eventShields.covers(victimCard, false) ? eventShieldStep.find(victimCard) : eventShieldStep.end();
        if (merged != eventShieldStep.end()) {
            steps[merged.value()].amount += shieldUsed;
        } else {
            Step prevent{stepkind::Prevent, {}, shieldUsed};
            prevent.card = victimCard;
            prevent.controller = victim;
            prevent.source = effectDamageSource;
            prevent.unpreventable = damageUnpreventable;
            if (victimCard && eventShieldCards.contains(victimCard)) {
                eventShieldStep.insert(victimCard, steps.size());
                eventShields.spend(victimCard);
            }
            steps.append(prevent);
        }
    }
    if (stopped > 0) {
        effectPrevented.append({victimCard, stopped, by, victimCard ? -1 : victim->getPlayerId()});
    }
    if (counters > 0 && victimCard) {
        // "Put that many counters on it instead": the victim's own line turns the damage into counters.
        // They are put on, so "that many plus one" / doubling lines apply (CR 614.5).
        const int landing =
            effectsupport::replacedCounterCount(library, players, victimCard, victim, counterType, counters, caster);
        Step put{stepkind::NamedCounter, {}, landing};
        put.card = victimCard;
        put.controller = victim;
        put.counterType = counterType == QLatin1String("+1/+1") ? QStringLiteral("P1P1") : QStringLiteral("M1M1");
        steps.append(put);
        if (put.counterType == QLatin1String("M1M1")) {
            // The counters, not marked damage, decide lethality (the toughness already counts them), so the
            // creature joins the lethal pass without planned damage.
            damageCounterCards.insert(victimCard);
            if (!damageOrder.contains(victimCard)) {
                damageOrder.append(victimCard);
                damageController.insert(victimCard, victim);
            }
        }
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
            Step gain{stepkind::Life, {gainer}, entry.amount};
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
    // A resolved Effect that prevents all of this damage.
    if (amount > 0 && preventedByEffect(battlefield, permanent, amount)) {
        return effectRefusal;
    }
    // "prevent that damage and remove a +1/+1 counter". Each link is its own damage event.
    damagecounters::Outcome removal;
    if (amount > 0) {
        auto *pending = &eventRemoval;
        auto event = pending->find(permanent);
        if (eventLineAfterShield.contains(permanent) &&
            (damageUnpreventable ||
             effectsupport::damageCantBePrevented(game, library, effectDamageSource, effectDamageSourceController,
                                                  false, permanent))) {
            pending = &eventLineAfterShield; // an unpreventable hit: the shield doesn't stop it, the line still applies
            event = pending->find(permanent);
        }
        if (event != pending->end()) {
            // One event: judged once for all of its hits; the counters come off with this card's first hit only.
            removal = event.value();
            event.value().removed = 0;
            event.value().followUp.clear();
        } else {
            removal = damagecounters::decide(
                game, library, battlefield, permanent,
                {{effectDamageSource, effectDamageSourceController, amount, damageUnpreventable}}, false,
                game->buffs().preventShieldOf(battlefield->getPlayerId(), permanent->getId(), effectDamageSource) -
                    plannedPrevented.value(permanent),
                plannedCounterLoss.value(permanent), ask);
            if (!removal.refusal.isEmpty()) {
                return removal.refusal;
            }
            if (removal.asking) {
                return QStringLiteral("asking"); // `halted` is set; the callers return prompts.refusal
            }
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
            Step lose{stepkind::NamedCounter, {}, -removal.removed};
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
        // The rest of the removal line's body (a token, a reflexive trigger, a sacrifice) runs after
        // the counters come off, with the removed count remembered.
        for (const std::shared_ptr<PlannedEffect> &effect : removal.followUp) {
            Step step{stepkind::Handler, {}, 0};
            step.effect = effect;
            steps.append(step);
        }
    }
    // Prevention shields on the permanent were used above, ordered with the other lines.
    // Damage past what would be lethal (CR 120.4a: the toughness left, or the one loyalty/defense
    // counter) is stored for later links, or dealt to the permanent's controller instead.
    if (amount > 0 && (!excessSVar.isEmpty() || !excessDamageTo.isEmpty())) {
        int plannedPower = 0;
        int plannedToughness = 0;
        if (plannedPt) {
            plannedPt(permanent, plannedPower, plannedToughness, false);
        }
        const creaturedamage::LethalLeft lethal =
            creaturedamage::lethalLeft(library, permanent, keywordDamage.deathtouch,
                                       permanent->getDamage() + plannedDamage.value(permanent), plannedToughness);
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
            // Infect and Wither deal damage to a creature as -1/-1 counters (CR 120.3d, 120.3h), put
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
                Step step{stepkind::NamedCounter, {}, landing};
                step.card = permanent;
                step.controller = battlefield;
                step.counterType = QStringLiteral("M1M1");
                step.damageAmount = amount;
                appendDamage(step);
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
            Step step{stepkind::Damage, {}, amount};
            step.card = permanent;
            step.controller = battlefield;
            appendDamage(step);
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
        Step step{stepkind::CardCounter, {}, amount};
        step.card = permanent;
        step.controller = battlefield;
        step.counterId = counterId;
        appendDamage(step);
        if (amount > 0 && keywordDamage.lifelink) {
            gainLifelink(amount);
        }
        return QString();
    }
    const rules::CardFace *permanentFace =
        permanent->getFaceDown() ? nullptr : serverrules::printedFaceOf(library, permanent);
    if (permanentFace &&
        (hasType(permanentFace, QStringLiteral("Planeswalker")) || hasType(permanentFace, QStringLiteral("Battle")))) {
        return QStringLiteral("%1 has no loyalty or defense counter to take damage; resolve it by hand")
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
        // CR 120.3b: the source's controller gives the poison counters.
        Server_Player *sourceController = findLivePlayer(game, effectDamageSourceController);
        Server_Player *giver = sourceController ? sourceController : caster;
        // A counter line the server can't apply (Melira, the Living Cure) keeps the damage by hand.
        for (const Server_Player *p : hurt > 0 ? to : QList<Server_Player *>()) {
            if (const Server_Card *replacer = effectsupport::counterBlocker(
                    library, players,
                    effectsupport::CounterPlacement::onPlayer(p, QStringLiteral("poison"), giver, card))) {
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
                effectsupport::replacedPlayerCounterCount(library, players, p, QStringLiteral("poison"), hurt, giver);
            Step step{stepkind::PlayerCounter, {p}, landing};
            step.counterType = QStringLiteral("poison");
            step.damageAmount = hurt;
            appendDamage(step);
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
    Step hurtStep{stepkind::Life, to, -hurt};
    appendDamage(hurtStep);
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
    noteOnceOnly(effectId);
    if (effectId >= 0 && !retiredEffects.contains(effectId)) {
        retiredEffects.append(effectId);
        Step retire{stepkind::Handler, {}, 0};
        retire.effect = std::make_shared<RetireEffectEffect>(game, effectId);
        steps.append(retire);
    }
}

QString DamagePlanner::dealRedirected(const effectsupport::DamageRedirect &redirect, int amount)
{
    useUpEffect(redirect.effectId);
    if (redirect.holder) {
        // Each hit is judged alone here, so what the holder uses once for a whole event can't be shared with another
        // hit on it.
        const bool takesAnother = batchHits > 1 && batchTakers.contains(redirect.holder);
        batchTakers.insert(redirect.holder);
        if (takesAnother &&
            (EventShieldCounters::held(game, redirect.holder) || damagecounters::lineActive(library, redirect.holder) ||
             game->buffs().preventShieldOf(redirect.holderController->getPlayerId(), redirect.holder->getId(),
                                           effectDamageSource) > 0)) {
            return QStringLiteral("%1 takes redirected damage and something prevents damage to it; resolve it by hand")
                .arg(nameOf(redirect.holder));
        }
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

EffectPlanContext DamagePlanner::bodyContext(bool &asking)
{
    EffectPlanContext context;
    context.game = game;
    context.library = &library;
    context.players = players;
    context.plannedAscend = spellAscends;
    context.caster = caster;
    context.spell = card;
    context.sourcePermanent = sourcePermanent;
    context.svars = &face.svars;
    // A body that makes the controller pick (choose an opponent). An unanswered question stops the plan
    // ("asking"): the resolve is redone with the answer.
    context.ask = [this, &asking](const PromptSpec &spec, QStringList &keys) {
        const bool answered = ask(spec, keys);
        asking = asking || !answered;
        return answered;
    };
    context.markDamaged = [this](Server_Card *c, int n) { markPlannedDamage(c, n); };
    return context;
}

QString DamagePlanner::damagePlayers(const QList<Server_Player *> &to, int amount, const EffectPlanContext *context)
{
    for (const Server_Player *p : to) {
        if (!p->hasLifeCounter()) {
            return QStringLiteral("%1 has no life counter").arg(p->getPlayerName());
        }
    }
    // Infect deals damage to a player as poison counters instead of life loss (CR 120.3a); Wither leaves a
    // player's damage alone.
    QList<Server_Player *> hurtNow;
    for (Server_Player *p : to) {
        if (const QString refused = hitRefusal(p, nullptr, amount); !refused.isEmpty()) {
            return refused;
        }
        if (bodyFirst) {
            // The permanent-held redirect body replaces this damage (the gate was skipped for it).
            bool bodyAsking = false;
            std::optional<EffectPlanContext> own;
            if (!context) {
                own = bodyContext(bodyAsking);
            }
            effecthandlers::DamageRedirectBodyPlan body = effecthandlers::planDamageRedirectBody(
                game, library, players, context ? *context : *own, effectDamageSource, effectDamageSourceController, p,
                nullptr, amount, false, effectDamageSource, linkRetired(), damageUnpreventable);
            if (!body.refusal.isEmpty()) {
                return body.refusal;
            }
            if (bodyAsking) {
                return QStringLiteral("asking"); // the question is reported; the resolve is redone with the answer
            }
            if (body.applied && rememberAmountLink) {
                return QStringLiteral("a redirect body replaces this damage, so the damage dealt cannot be "
                                      "remembered; resolve it by hand");
            }
            if (body.chain && batchHits > 1) {
                // The bodies are planned before any of them runs, so a second one would count on the same cards.
                if (batchChained.contains(p)) {
                    return QStringLiteral("an effect replaces the damage several sources deal to %1 at once; resolve "
                                          "it by hand")
                        .arg(p->getPlayerName());
                }
                batchChained.insert(p);
            }
            if (body.applied) {
                for (const std::shared_ptr<PlannedEffect> &effect : body.effects) {
                    Step step{stepkind::Handler, {}, 0};
                    step.effect = effect;
                    steps.append(step);
                }
                useUpEffect(body.retireEffectId);
                if (const int rest = amount - body.redirected; rest > 0) {
                    if (const QString reason = applyPlayerDamage({p}, rest); !reason.isEmpty()) {
                        return reason;
                    }
                }
                continue;
            }
            // No body matches this damage: it is dealt like any other. The gate stays skipped only because the
            // board-wide body line it would block is not this event's replacer.
        }
        const effectsupport::DamageRedirect redirect = effectsupport::damageRedirect(
            game, library, effectDamageSource, effectDamageSourceController, p, nullptr, amount, false, linkRetired());
        if (!redirect.refusal.isEmpty()) {
            return redirect.refusal;
        }
        if (redirect.applies()) {
            if (const QString reason = dealRedirected(redirect, amount); !reason.isEmpty()) {
                return reason;
            }
            continue;
        }
        // A resolved Effect that prevents all of this damage.
        if (preventedByEffect(p, nullptr, amount)) {
            if (!effectRefusal.isEmpty()) {
                return effectRefusal;
            }
            continue;
        }
        const int rest = replacedByPermanents(p, nullptr, amount); // the player's shield is used with the other lines
        if (!replacedRefusal.isEmpty()) {
            return replacedRefusal;
        }
        if (rest > 0 && rest == amount) {
            hurtNow.append(p);
        } else if (rest > 0) {
            if (const QString reason = applyPlayerDamage({p}, rest); !reason.isEmpty()) {
                return reason;
            }
        }
    }
    return hurtNow.isEmpty() ? QString() : applyPlayerDamage(hurtNow, amount);
}

QString DamagePlanner::damageCard(Server_Card *permanent, Server_Player *battlefield, int amount)
{
    // Before a redirection sends it elsewhere; damageCardDirect asks again for where it ends up.
    if (const QString refused = hitRefusal(battlefield, permanent, amount); !refused.isEmpty()) {
        return refused;
    }
    if (amount > 0 && bodyFirst) {
        // A DamageBodyLine of a permanent or Effect replaces damage to a card too. The body's links
        // read the damaged card as `Remembered` when they name `Defined$ ReplacedTarget`.
        bool bodyAsking = false;
        const EffectPlanContext context = bodyContext(bodyAsking);
        effecthandlers::DamageRedirectBodyPlan body = effecthandlers::planDamageRedirectBody(
            game, library, players, context, effectDamageSource, effectDamageSourceController, battlefield, permanent,
            amount, false, effectDamageSource, linkRetired(), damageUnpreventable);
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
                Step step{stepkind::Handler, {}, 0};
                step.effect = effect;
                steps.append(step);
            }
            useUpEffect(body.retireEffectId);
            if (body.redirected > 0 && body.redirected < amount) {
                amount -= body.redirected; // A split sent part of it on; the rest is dealt normally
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
    QList<int> redirectingEffects; // Once-only Effect lines that send one assignment's damage elsewhere
    for (const CombatHit &hit : hits) {
        effectsupport::DamageRedirect redirect = effectsupport::damageRedirect(
            game, library, hit.source, hit.controller->getPlayerId(), hit.victim, hit.victimCard, hit.amount, true);
        QString refused = redirect.refusal;
        if (refused.isEmpty() && redirect.effectId >= 0) {
            // All the damage of the step is one event, so a once-only line two assignments would both hit is the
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
