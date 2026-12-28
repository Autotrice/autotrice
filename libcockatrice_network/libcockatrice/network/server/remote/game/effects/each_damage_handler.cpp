// EachDamage: the resolve side. The support side is libcockatrice/rules/effects/each_damage.cpp.
//
// "Each of these creatures deals damage to that creature" (a one-sided fight, many damagers). The damagers are
// DefinedDamagers$ or ValidCards$; the recipients are the link's target, Defined$ cards, or with EachToItself$ each
// damager itself. A planeswalker or battle recipient loses loyalty or defense counters instead of taking marked
// damage. Damage is marked at once (like Fight) and undone through the ordinary Damage step. Damage replacement
// and prevention send the link back to the player; Lifelink and Deathtouch (CR 702.15, 702.2), and Infect and
// Wither (T8-543: -1/-1 counters on a creature and, for Infect, poison counters on a player), are applied.

#include "../defined_resolver.h"
#include "../effect_handler.h"
#include "../effect_support.h"
#include "../server_card.h"
#include "../server_cardzone.h"
#include "../server_effect_statics.h"
#include "../server_game.h"
#include "../server_gap_recorder.h"
#include "../server_mutators.h"
#include "../server_player.h"
#include "../server_rules_support.h"
#include "damage_counter_removal.h"

#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/defined_spec.h>
#include <libcockatrice/rules/player_spec.h>
#include <libcockatrice/rules/replacement_spec.h>
#include <libcockatrice/rules/target_spec.h>
#include <libcockatrice/utility/zone_names.h>

using effecthandlers::nameOf;
using serverrules::hasType;
using serverrules::loyaltyCounterOf;

namespace
{

struct Hit
{
    Server_Card *card = nullptr;
    Server_Player *controller = nullptr;
    int damage = 0;
    Server_Player *player = nullptr;     ///< a player recipient (card and controller are null)
    const Server_Card *source = nullptr; ///< the damager, for the damage replacement lines
    Server_Player *sourceController = nullptr;
    int sourceControllerId = -1;
    bool lifelink = false;   ///< the damager has Lifelink: its controller gains the damage dealt (CR 702.15b)
    bool deathtouch = false; ///< the damager has Deathtouch: any damage to a creature is lethal (CR 702.2b)
    /// The recipient is a planeswalker or battle: the damage takes loyalty or defense counters off instead of
    /// marking damage (CR 120.3c, 120.3h).
    bool asCounter = false;
    int counterId = 0;
    QString counterType;
    /// PHANTOM: the recipient's "prevent that damage and remove a +1/+1 counter instead" line replaced this event.
    bool removesCounters = false;
    int countersRemoved = 0;
    QString counterTypeRemoved;
    int shielded = 0;           ///< the damage of the event a shield counter prevents: that counter is the one removed
    bool unpreventable = false; ///< the damage can't be prevented (CR 615.12): the line removes its counter anyway
    /// T8-543: Infect or Wither turns this damage into -1/-1 counters on a creature (or, for Infect, poison counters
    /// on a player): the counters after the replacement lines, and the damage they stand for.
    bool asMinusCounters = false;
    int minusCounters = 0;
    bool poison = false;
    int poisonCounters = 0;
    /// t8-484: the rest of the removal line's body, run after the counters come off.
    QList<std::shared_ptr<PlannedEffect>> followUp;
};

class EachDamageEffect : public PlannedEffect
{
public:
    explicit EachDamageEffect(const QList<Hit> &_hits) : hits(_hits)
    {
    }

    static void addLifelink(const Hit &hit, QList<Hit> &gains)
    {
        if (!hit.lifelink || !hit.sourceController || hit.damage <= 0) {
            return;
        }
        for (Hit &gain : gains) {
            if (gain.source == hit.source && gain.sourceController == hit.sourceController) {
                gain.damage += hit.damage;
                return;
            }
        }
        Hit gain;
        gain.source = hit.source;
        gain.sourceController = hit.sourceController;
        gain.damage = hit.damage;
        gains.append(gain);
    }

    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &undoSteps) override
    {
        QList<Hit> lifelinkGains; // one life gain per source and damage event (CR 702.15b)
        for (const Hit &hit : hits) {
            if (hit.removesCounters) {
                if (hit.countersRemoved > 0 && hit.card && hit.controller) {
                    Server_CardZone *table = hit.controller->getZones().value(ZoneNames::TABLE);
                    if (table && table->getCard(hit.card->getId()) == hit.card) {
                        const int counterId = hit.card->counterIdForType(hit.counterTypeRemoved);
                        const int before = hit.card->getCounter(counterId);
                        ResolveUndoStep step;
                        step.kind = ResolveUndoStep::CardCounter;
                        step.playerId = hit.controller->getPlayerId();
                        if (before > 0 &&
                            mutators::setCardCounter(ges, hit.controller->getPlayerId(), table, hit.card, counterId,
                                                     hit.counterTypeRemoved, before - hit.countersRemoved, &step)) {
                            undoSteps.append(step);
                        }
                    }
                }
                if (hit.shielded > 0) {
                    effectsupport::noticeEffectPrevented(ges, hit.controller->getPlayerId(), hit.card, hit.shielded,
                                                         QStringLiteral("shield counter"));
                }
                for (const std::shared_ptr<PlannedEffect> &effect : hit.followUp) {
                    effect->execute(ges, undoSteps);
                }
                if (!hit.unpreventable) {
                    continue; // what was left of the damage was prevented
                }
            }
            if (hit.asMinusCounters) {
                // T8-543: Infect or Wither damage to a creature is -1/-1 counters (CR 120.3d, 120.3h).
                effectsupport::putMinusOneCounters(ges, hit.controller, hit.card, hit.minusCounters, undoSteps);
                addLifelink(hit, lifelinkGains);
                continue;
            }
            if (hit.poison) {
                // T8-543: Infect damage to a player is poison counters (CR 120.3a).
                effectsupport::putPoisonCounters(ges, hit.player, hit.poisonCounters, undoSteps);
                addLifelink(hit, lifelinkGains);
                continue;
            }
            if (hit.asCounter) {
                // CR 120.3c, 120.3h: damage to a planeswalker takes loyalty counters off, to a battle defense
                // counters: the same counter step (and undo) DealDamage plans for them.
                if (hit.damage > 0 && hit.card && hit.controller) {
                    Server_CardZone *table = hit.controller->getZones().value(ZoneNames::TABLE);
                    if (table && table->getCard(hit.card->getId()) == hit.card) {
                        const int before = hit.card->getCounter(hit.counterId);
                        ResolveUndoStep step;
                        step.kind = ResolveUndoStep::CardCounter;
                        step.playerId = hit.controller->getPlayerId();
                        if (before > 0 &&
                            mutators::setCardCounter(ges, hit.controller->getPlayerId(), table, hit.card, hit.counterId,
                                                     hit.counterType, qMax(0, before - hit.damage), &step)) {
                            undoSteps.append(step);
                        }
                        if (before > 0 && hit.card->getCounter(hit.counterId) == 0) {
                            Event_GameLogNotice notice;
                            notice.set_notice_type(Event_GameLogNotice::LOYALTY_ZERO);
                            notice.set_card_id(hit.card->getId());
                            notice.set_card_name(nameOf(hit.card).toStdString());
                            ges.enqueueGameEvent(notice, hit.controller->getPlayerId());
                        }
                    }
                }
                addLifelink(hit, lifelinkGains);
                continue;
            }
            if (hit.player) {
                const int lifeBefore = hit.player->getLifeTotal();
                // S5c: this is damage, so `IsDamage$ True` life-loss replacements (Worship) apply.
                mutators::changeLife(hit.player, ges, -hit.damage, nullptr, true);
                const int lifeDelta = hit.player->getLifeTotal() - lifeBefore;
                if (lifeDelta != 0) {
                    ResolveUndoStep undoStep;
                    undoStep.kind = ResolveUndoStep::Life;
                    undoStep.playerId = hit.player->getPlayerId();
                    undoStep.lifeDelta = lifeDelta;
                    undoSteps.append(undoStep);
                }
                addLifelink(hit, lifelinkGains);
                continue;
            }
            const int before = hit.card->getDamage();
            mutators::setCardDamage(hit.controller, ges, hit.card->getId(), before + hit.damage);
            const int delta = hit.card->getDamage() - before;
            if (delta > 0) {
                ResolveUndoStep undoStep;
                undoStep.kind = ResolveUndoStep::Damage;
                undoStep.playerId = hit.controller->getPlayerId();
                undoStep.cardId = hit.card->getId();
                undoStep.delta = delta;
                undoSteps.append(undoStep);
            }
            addLifelink(hit, lifelinkGains);
        }
        for (const Hit &gain : lifelinkGains) {
            ResolveUndoStep undoStep;
            mutators::changeLife(gain.sourceController, ges, gain.damage, &undoStep);
            if (undoStep.lifeDelta != 0) {
                undoSteps.append(undoStep);
            }
        }
    }

private:
    QList<Hit> hits;
};

class EachDamageHandler : public EffectHandler
{
public:
    QString family() const override
    {
        return QStringLiteral("EachDamage");
    }

    QStringList apis() const override
    {
        return {QStringLiteral("EachDamage")};
    }

    bool multipleTargets() const override
    {
        return true;
    }

    QString plan(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &out) const override
    {
        const bool toItself = link.has(QStringLiteral("EachToItself"));
        const bool toEachOther = link.has(QStringLiteral("ToEachOther"));
        const auto refuse = [&](const QString &reason) {
            gaplog::noteResolveGap(ctx.game, QStringLiteral("refused:resolve"), nameOf(ctx.spell), {}, link.api, reason,
                                   QStringLiteral("resolve"));
            return reason;
        };

        // The damagers.
        QList<EffectTarget> damagers;
        const QString damagerSpec = link.has(QStringLiteral("DefinedDamagers"))
                                        ? link.param(QStringLiteral("DefinedDamagers")).trimmed()
                                        : QStringLiteral("Valid ") + link.param(QStringLiteral("ValidCards")).trimmed();
        if (toEachOther) {
            // Two targeted creatures (an earlier link's target and this link's, or both of this link's) each damage
            // the other.
            for (const EffectTarget &each : ctx.parentTargets) {
                if (each.card) {
                    damagers.append(each);
                }
            }
            if (ctx.targeted) {
                for (const EffectTarget &each : ctx.targets) {
                    if (each.card) {
                        damagers.append(each);
                    }
                }
            }
            if (damagers.size() != 2 || damagers.at(0).card == damagers.at(1).card) {
                return refuse(QStringLiteral("this effect needs exactly two different targeted creatures; do it by "
                                             "hand"));
            }
        } else if (damagerSpec == QLatin1String("ParentTarget")) {
            for (const EffectTarget &each : ctx.parentTargets) {
                if (each.card) {
                    damagers.append(each);
                }
            }
            if (damagers.isEmpty()) {
                return QStringLiteral("the damaging creatures are not permanents an earlier link targeted; do it by "
                                      "hand");
            }
        } else if (const QString reason = definedresolver::resolveCards(rules::DefinedSpec::parse(damagerSpec), ctx,
                                                                        ZoneNames::TABLE, damagers);
                   !reason.isEmpty()) {
            return reason;
        }

        // The recipients.
        QList<EffectTarget> recipients;
        QList<Server_Player *> playerRecipients;
        const bool playerTargets =
            !toItself && !toEachOther && link.has(QStringLiteral("ValidTgts")) &&
            rules::TargetSpec::parse(link.param(QStringLiteral("ValidTgts"))).players != rules::TargetSpec::None;
        // #2454: beside ValidTgts$, Defined$ (only `Targeted`, checkEachDamage) restates the link's own target: the
        // recipients are ctx.targets (Forge's getTargetEntities reads the targets first), not a player Defined$ names.
        const bool definedRecipients =
            !toItself && !toEachOther && !link.has(QStringLiteral("ValidTgts")) && link.has(QStringLiteral("Defined"));
        const rules::PlayerSpec definedPlayer =
            definedRecipients ? rules::PlayerSpec::parse(link.param(QStringLiteral("Defined"))) : rules::PlayerSpec();
        const bool definedPlayers = definedPlayer.kind == rules::PlayerSpec::Kind::You ||
                                    definedPlayer.kind == rules::PlayerSpec::Kind::Opponents ||
                                    definedPlayer.kind == rules::PlayerSpec::Kind::TargetedPlayer;
        if (playerTargets) {
            if (!ctx.targeted) {
                if (link.param(QStringLiteral("TargetMin")).trimmed() == QLatin1String("0")) {
                    return {};
                }
                return refuse(QStringLiteral("this effect needs a player as its target"));
            }
            // t8-844: "target player or planeswalker": a card target (the spec admits only planeswalkers and
            // battles) is a permanent recipient, a player target a life recipient.
            const bool cardsAllowed = rules::TargetSpec::parse(link.param(QStringLiteral("ValidTgts"))).hasCards;
            for (const EffectTarget &each : ctx.targets) {
                if (each.card && cardsAllowed) {
                    recipients.append(each);
                    continue;
                }
                if (!each.player || each.card) {
                    return refuse(QStringLiteral("this effect needs a player as its target; do it by hand"));
                }
                playerRecipients.append(each.player);
            }
            if (playerRecipients.isEmpty() && recipients.isEmpty()) {
                return refuse(QStringLiteral("this effect needs a player as its target; do it by hand"));
            }
        } else if (definedPlayers) {
            if (const QString reason = definedresolver::resolvePlayers(definedPlayer, ctx, playerRecipients);
                !reason.isEmpty()) {
                return refuse(reason);
            }
            if (playerRecipients.isEmpty()) {
                return {};
            }
        } else if (!toItself && !toEachOther) {
            if (link.has(QStringLiteral("ValidTgts"))) {
                if (!ctx.targeted || !ctx.targetCard || ctx.targetZone != ZoneNames::TABLE) {
                    if (link.param(QStringLiteral("TargetMin")).trimmed() == QLatin1String("0")) {
                        return {};
                    }
                    return QStringLiteral("this effect needs a creature on the battlefield as its target");
                }
                recipients.append(ctx.targets);
            } else if (const QString reason = definedresolver::resolveCards(
                           rules::DefinedSpec::parse(link.param(QStringLiteral("Defined")).trimmed()), ctx,
                           ZoneNames::TABLE, recipients);
                       !reason.isEmpty()) {
                return reason;
            }
            if (recipients.isEmpty()) {
                return {};
            }
        }

        const QString amountText = link.param(QStringLiteral("NumDmg")).trimmed();
        QList<Hit> hits;
        for (qsizetype damagerIndex = 0; damagerIndex < damagers.size(); ++damagerIndex) {
            const EffectTarget &damager = damagers.at(damagerIndex);
            if (!serverrules::onBattlefield(damager.card) || !damager.controller || ctx.leaving(damager.card)) {
                return QStringLiteral("a damaging creature is not on the battlefield; do it by hand");
            }
            rules::CardFacts facts = serverrules::factsOf(*ctx.library, damager.card, damager.controller == ctx.caster);
            int basePower = 0;
            int baseToughness = 0;
            if (!facts.powerKnown && damager.card->getPT().isEmpty() &&
                serverrules::basePtOf(*ctx.library, damager.card, basePower, baseToughness)) {
                facts.powerKnown = true;
                facts.power = basePower;
                facts.toughness = baseToughness;
            }
            if (!facts.keywordsKnown && !damager.card->getFaceDown()) {
                return QStringLiteral("the keywords of %1 are not known; do it by hand").arg(nameOf(damager.card));
            }
            QStringList damageKeywords = facts.keywords;
            if (serverrules::witherDamageActive(ctx.game, *ctx.library)) {
                damageKeywords.append(QStringLiteral("Wither")); // T8-848: a WitherDamage static
            }
            const effectsupport::KeywordDamage keywordDamage = effectsupport::keywordDamageOf(damageKeywords);
            int amount = 0;
            bool isInteger = false;
            amount = amountText.toInt(&isInteger);
            if (!isInteger) {
                if (amountText == QLatin1String("Count$CardPower") ||
                    amountText == QLatin1String("Count$CardToughness")) {
                    if (!facts.powerKnown) {
                        return QStringLiteral("the power of %1 is not known; do it by hand").arg(nameOf(damager.card));
                    }
                    amount = amountText == QLatin1String("Count$CardPower") ? facts.power : facts.toughness;
                } else if (!effectsupport::evalAmount(amountText, ctx, &amount)) {
                    return QStringLiteral("the amount of damage can't be worked out; do it by hand");
                }
            }
            amount = qMax(0, amount);
            if (amount == 0) {
                continue;
            }
            QList<EffectTarget> toHit = recipients;
            if (toItself) {
                toHit = {damager};
            } else if (toEachOther) {
                toHit = {damagers.at(1 - damagerIndex)};
            }
            for (const EffectTarget &recipient : toHit) {
                if (!serverrules::onBattlefield(recipient.card) || !recipient.controller ||
                    ctx.leaving(recipient.card)) {
                    return QStringLiteral("a creature to be damaged is not on the battlefield; do it by hand");
                }
                const rules::CardFacts recipientFacts =
                    serverrules::factsOf(*ctx.library, recipient.card, recipient.controller == ctx.caster);
                if (!recipientFacts.typesKnown) {
                    return refuse(QStringLiteral("can't tell what %1 is; do it by hand").arg(nameOf(recipient.card)));
                }
                const bool creature = recipientFacts.types.contains(QStringLiteral("Creature"));
                int counterId = 0;
                const bool counterRecipient = !creature && loyaltyCounterOf(*ctx.library, recipient.card, counterId);
                if (!creature && !counterRecipient) {
                    if (recipientFacts.types.contains(QStringLiteral("Planeswalker")) ||
                        recipientFacts.types.contains(QStringLiteral("Battle"))) {
                        return refuse(
                            QStringLiteral("%1 needs exactly one kind of counter to take damage; do it by hand")
                                .arg(nameOf(recipient.card)));
                    }
                    return QStringLiteral("%1 is not a creature; do it by hand").arg(nameOf(recipient.card));
                }
                if (ctx.game->preventShieldOf(recipient.controller->getPlayerId(), recipient.card->getId(),
                                              damager.card) > 0) {
                    return QStringLiteral("%1 has a damage prevention shield; do it by hand")
                        .arg(nameOf(recipient.card));
                }
                QString byEffect;
                if (effectsupport::effectPreventsDamage(ctx.game, *ctx.library, damager.card,
                                                        damager.controller->getPlayerId(), recipient.controller,
                                                        recipient.card, amount, false, &byEffect)) {
                    return QStringLiteral("%1 changes how damage is dealt; do it by hand").arg(byEffect);
                }
                Hit hit;
                hit.card = recipient.card;
                hit.controller = recipient.controller;
                hit.damage = amount;
                hit.source = damager.card;
                hit.sourceController = damager.controller;
                hit.sourceControllerId = damager.controller->getPlayerId();
                hit.lifelink = keywordDamage.lifelink;
                hit.deathtouch = keywordDamage.deathtouch;
                hit.asMinusCounters = keywordDamage.minusCounters && !counterRecipient;
                hit.unpreventable = effectsupport::damageCantBePrevented(
                    ctx.game, *ctx.library, damager.card, damager.controller->getPlayerId(), false, recipient.card);
                if (counterRecipient) {
                    // CR 120.3c, 120.3h: a planeswalker loses loyalty counters, a battle defense counters.
                    hit.asCounter = true;
                    hit.counterId = counterId;
                    hit.counterType = recipient.card->getCounterType(counterId);
                }
                hits.append(hit);
            }
            for (Server_Player *victim : playerRecipients) {
                if (!victim->hasLifeCounter()) {
                    return refuse(QStringLiteral("%1 has no life counter; do it by hand")
                                      .arg(QString::fromStdString(victim->getUserInfo()->name())));
                }
                if (keywordDamage.poison && victim->getPoisonCounterId() < 0) {
                    return refuse(QStringLiteral("%1 has no poison counter; do it by hand")
                                      .arg(QString::fromStdString(victim->getUserInfo()->name())));
                }
                if (ctx.game->preventShieldOf(victim->getPlayerId(), -1, damager.card) > 0) {
                    return refuse(QStringLiteral("%1 has a damage prevention shield; do it by hand")
                                      .arg(QString::fromStdString(victim->getUserInfo()->name())));
                }
                QString byEffect;
                if (effectsupport::effectPreventsDamage(ctx.game, *ctx.library, damager.card,
                                                        damager.controller->getPlayerId(), victim, nullptr, amount,
                                                        false, &byEffect)) {
                    return refuse(QStringLiteral("%1 changes how damage is dealt; do it by hand").arg(byEffect));
                }
                Hit hit;
                hit.damage = amount;
                hit.player = victim;
                hit.source = damager.card;
                hit.sourceController = damager.controller;
                hit.sourceControllerId = damager.controller->getPlayerId();
                hit.lifelink = keywordDamage.lifelink;
                hit.deathtouch = keywordDamage.deathtouch;
                hit.poison = keywordDamage.poison;
                hits.append(hit);
            }
        }
        if (hits.isEmpty()) {
            return {};
        }
        QList<effectsupport::DamageParties> parties;
        for (const Hit &hit : hits) {
            const Server_Player *victim = hit.player;
            if (hit.card && hit.card->getZone()) {
                victim = qobject_cast<Server_Player *>(hit.card->getZone()->getPlayer());
            }
            parties.append({hit.source, hit.sourceControllerId, victim, hit.card});
        }
        effectsupport::EventSubject damage = effectsupport::EventSubject::ofDamage(parties);
        damage.appliesCounterRemoval = true; // below
        if (const Server_Card *replacer =
                effectsupport::blockingReplacer(*ctx.library, ctx.players, rules::ReplacementSpec::DamageEvent, nullptr,
                                                {}, {}, true, false, nullptr, damage)) {
            return QStringLiteral("%1 changes how damage is dealt; do it by hand").arg(nameOf(replacer));
        }
        // PHANTOM: "prevent that damage and remove a +1/+1 counter instead": one damage event per recipient, however
        // many damagers it has (CR 510.2, 614.5), so the line is judged once for all of them.
        QList<Server_Card *> eventOrder;
        QHash<Server_Card *, QList<int>> eventHits;
        for (int i = 0; i < hits.size(); ++i) {
            Server_Card *each = hits.at(i).card;
            if (!each) {
                continue;
            }
            if (!eventHits.contains(each)) {
                eventOrder.append(each);
            }
            eventHits[each].append(i);
        }
        for (Server_Card *each : eventOrder) {
            const QList<int> event = eventHits.value(each);
            // CR 122.1c: one shield counter prevents all of the event's damage to its permanent and comes off.
            int shieldedHit = -1;
            for (int i : event) {
                if (effectsupport::shieldCounterPrevents(ctx.game, *ctx.library, hits.at(i).source,
                                                         hits.at(i).sourceControllerId, each)) {
                    shieldedHit = shieldedHit < 0 ? i : shieldedHit;
                    hits[shieldedHit].shielded += hits.at(i).damage;
                    hits[i].damage = 0;
                }
            }
            if (shieldedHit >= 0) {
                hits[shieldedHit].removesCounters = true;
                hits[shieldedHit].countersRemoved = 1;
                hits[shieldedHit].counterTypeRemoved = QStringLiteral("shield");
                continue;
            }
            if (!damagecounters::lineActive(*ctx.library, each)) {
                continue;
            }
            QList<damagecounters::Hit> damagers;
            for (int i : event) {
                damagers.append(
                    {hits.at(i).source, hits.at(i).sourceControllerId, hits.at(i).damage, hits.at(i).unpreventable});
            }
            const damagecounters::Outcome outcome = damagecounters::decide(
                ctx.game, *ctx.library, hits.at(event.first()).controller, each, damagers, false, 0, 0, ctx.ask);
            if (!outcome.refusal.isEmpty()) {
                return refuse(outcome.refusal);
            }
            if (outcome.asking) {
                return {};
            }
            if (!outcome.applies) {
                continue;
            }
            for (int i : event) {
                if (!hits[i].unpreventable) {
                    hits[i].damage = 0;
                }
            }
            hits[event.first()].removesCounters = true;
            hits[event.first()].countersRemoved = outcome.removed;
            hits[event.first()].counterTypeRemoved = outcome.counterType;
            hits[event.first()].followUp = outcome.followUp;
        }
        // T8-543: the counters the Infect or Wither damage puts, after the replacement lines (and after a PHANTOM
        // line may have prevented the damage).
        for (Hit &hit : hits) {
            if (hit.damage <= 0) {
                continue;
            }
            const Server_Player *sourceController = nullptr;
            for (const Server_Player *p : ctx.players) {
                if (p->getPlayerId() == hit.sourceControllerId) {
                    sourceController = p;
                }
            }
            if ((hit.asMinusCounters && hit.card) || (hit.poison && hit.player)) {
                // #2992: a counter line the server can't apply keeps all of the damage by hand.
                if (const Server_Card *replacer = effectsupport::counterBlocker(
                        *ctx.library, ctx.players,
                        hit.asMinusCounters && hit.card
                            ? effectsupport::CounterPlacement::onCard(hit.card, hit.controller, QStringLiteral("M1M1"),
                                                                      sourceController, ctx.spell)
                            : effectsupport::CounterPlacement::onPlayer(hit.player, QStringLiteral("poison"),
                                                                        sourceController, ctx.spell))) {
                    return refuse(
                        QStringLiteral("%1 changes how counters are put; do it by hand").arg(nameOf(replacer)));
                }
            }
            if (hit.asMinusCounters && hit.card && hit.controller) {
                hit.minusCounters =
                    effectsupport::replacedCounterCount(*ctx.library, ctx.players, hit.card, hit.controller,
                                                        QStringLiteral("M1M1"), hit.damage, sourceController);
            }
            if (hit.poison && hit.player) {
                hit.poisonCounters = effectsupport::replacedPlayerCounterCount(
                    *ctx.library, ctx.players, hit.player, QStringLiteral("poison"), hit.damage, sourceController);
            }
        }
        for (const Hit &hit : hits) {
            if (!hit.card || hit.asCounter || hit.asMinusCounters) {
                if (hit.card && hit.deathtouch && hit.damage > 0 && ctx.markDeathtouchDamage) {
                    ctx.markDeathtouchDamage(hit.card); // -1/-1 counters still count as deathtouch damage
                }
                continue; // a planeswalker or battle takes counter loss, not marked damage
            }
            ctx.markDamaged(hit.card, hit.damage);
            if (hit.deathtouch && hit.damage > 0 && ctx.markDeathtouchDamage) {
                ctx.markDeathtouchDamage(hit.card);
            }
        }
        out.effects.append(std::make_shared<EachDamageEffect>(hits));
        return {};
    }

    QString checkUndo(Server_Game *, const ResolveUndoStep &) const override
    {
        return {}; // only ordinary Damage steps are recorded
    }

    void undo(Server_Game *, const ResolveUndoStep &, GameEventStorage &) const override
    {
    }
};

} // namespace

std::shared_ptr<const EffectHandler> effecthandlers::makeEachDamageHandler()
{
    return std::make_shared<EachDamageHandler>();
}
