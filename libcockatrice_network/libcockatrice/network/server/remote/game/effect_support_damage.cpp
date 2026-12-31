// Prevention shields and damage replacements, split out of effect_support.cpp (#4657).

#include "../server.h"
#include "../server_room.h"
#include "defined_resolver.h"
#include "effect_support.h"
#include "effect_support_internal.h"
#include "effects/exiled_with.h"
#include "effects/link_condition_gate.h"
#include "effects/replacement_order.h"
#include "left_effects.h"
#include "server_arrow.h"
#include "server_cant_actions.h"
#include "server_cant_target.h"
#include "server_card.h"
#include "server_card_effects.h"
#include "server_cardzone.h"
#include "server_combat.h"
#include "server_counter.h"
#include "server_effect_statics.h"
#include "server_etb_counters.h"
#include "server_eval_cache.h"
#include "server_game.h"
#include "server_gap_recorder.h"
#include "server_granted_abilities.h"
#include "server_keyword_statics.h"
#include "server_lost_abilities.h"
#include "server_mana.h"
#include "server_mutators.h"
#include "server_player.h"
#include "server_response_containers.h"
#include "server_rules_support.h"

#include <QRegularExpression>
#include <QScopeGuard>
#include <QSet>
#include <algorithm>
#include <array>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_create_token.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/event_destroy_card.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_counter.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/ability_grant.h>
#include <libcockatrice/rules/alt_cast_spec.h>
#include <libcockatrice/rules/cant_prevent_static.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/cost_payment.h>
#include <libcockatrice/rules/count_expr.h>
#include <libcockatrice/rules/defined_spec.h>
#include <libcockatrice/rules/dice_spec.h>
#include <libcockatrice/rules/effects/effect_static.h>
#include <libcockatrice/rules/flow_spec.h>
#include <libcockatrice/rules/gap_report.h>
#include <libcockatrice/rules/keyword_grant.h>
#include <libcockatrice/rules/optional_attack_cost.h>
#include <libcockatrice/rules/parsed_specs.h>
#include <libcockatrice/rules/replacement_spec.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/token_effect.h>
#include <libcockatrice/rules/triggers/chapter.h>
#include <libcockatrice/rules/zone_words.h>
#include <libcockatrice/utility/string_limits.h>
#include <libcockatrice/utility/zone_names.h>
#include <limits>
#include <optional>
#include <set>

using effecthandlers::findLivePlayer;
using effecthandlers::nameOf;
using serverrules::faceOf;

namespace effectsupport
{
void retireSpentPreventShields(Server_Game *game, ResolveRecord &record)
{
    const QList<EndOfTurnBuff> buffs = game->getEotBuffs(); // a copy: the loop removes from the live list
    for (const EndOfTurnBuff &buff : buffs) {
        if (!buff.preventSpent) {
            continue;
        }
        game->removeEotBuffs({buff});
        ResolveUndoStep undoStep;
        undoStep.kind = ResolveUndoStep::Handler;
        undoStep.handler = QStringLiteral("PreventDamage");
        undoStep.playerId = buff.targetPlayerId;
        undoStep.cardId = buff.targetCardId;
        undoStep.delta = 0; // nothing was left over to take back: undo only puts the spent shield back
        undoStep.addedBuffs = {buff};
        record.steps.append(undoStep);
    }
}

int usePreventShields(Server_Game *game,
                      Server_Player *controller,
                      const Server_Card *card,
                      int amount,
                      ResolveRecord &record,
                      GameEventStorage &ges,
                      int noticePlayerId,
                      const Server_Card *damageSource,
                      const rules::CardScriptLibrary *library,
                      bool combat,
                      bool forceUnpreventable)
{
    const int playerId = controller->getPlayerId();
    // CANT-PREVENT (CR 615.12): damage that can't be prevented is not stopped by a prevention shield, but a redirection
    // shield (Reflect Damage, CR 614.9) still sends it back.
    const Server_AbstractPlayer *sourceController =
        damageSource && damageSource->getZone() ? damageSource->getZone()->getPlayer() : nullptr;
    const bool unpreventable =
        forceUnpreventable ||
        (library && damageCantBePrevented(game, *library, damageSource,
                                          sourceController ? sourceController->getPlayerId() : -1, combat, card));
    const int cardId = card ? card->getId() : -1; // no card: a shield on the player
    int remaining = amount;
    QStringList sources;
    // A shield already spent by this damage event covers the event's other victims first (CR 615.7): taking it out and
    // re-adding it moves it to the back of the list, so walk the spent ones ahead of the rest.
    QList<EndOfTurnBuff> buffs = game->getEotBuffs();
    std::stable_partition(buffs.begin(), buffs.end(), [](const EndOfTurnBuff &b) { return b.preventSpent; });
    for (const EndOfTurnBuff &buff : buffs) {
        if (remaining <= 0) {
            break;
        }
        // CHOOSESOURCE-PREVENT: a shield with no victim filter is on any victim; the others sit on their subject.
        if (buff.preventAmount <= 0 || (buff.preventCombatOnly && !game->inCombatDamageStep()) ||
            (!buff.preventAnyVictim && (buff.targetPlayerId != playerId || buff.targetCardId != cardId))) {
            continue;
        }
        if (unpreventable && !buff.preventReflect) {
            continue;
        }
        // CHOOSESOURCE-PREVENT: a shield tied to a chosen source stops only that source's damage.
        if (buff.preventsOnlyFromSource() && (!damageSource || !Server_Game::preventShieldFrom(buff, damageSource))) {
            continue;
        }
        const int taken = qMin(remaining, buff.preventAmount);
        remaining -= taken;
        // A once-only shield is gone after one damage event, whatever it had left.
        // A once-only shield with no victim filter covers every victim of this one event (CR 615.7): it is kept as
        // spent until the event ends, and the caller retires it then.
        const bool spends = buff.preventOnce && buff.preventAnyVictim;
        const int left = spends ? buff.preventAmount : (buff.preventOnce ? 0 : buff.preventAmount - taken);
        game->removeEotBuffs({buff});
        if (left > 0) {
            EndOfTurnBuff rest = buff;
            rest.preventSpent = spends;
            rest.preventAmount = left >= EndOfTurnBuff::kPreventAll ? EndOfTurnBuff::kPreventAll : left;
            game->addEotBuffs({rest});
        }
        ResolveUndoStep undoStep;
        undoStep.kind = ResolveUndoStep::Handler;
        undoStep.handler = QStringLiteral("PreventDamage");
        undoStep.playerId = playerId;
        undoStep.cardId = cardId;
        undoStep.delta = left; // what the shield had left; the step's buff is the shield as it was
        undoStep.addedBuffs = {buff};
        record.steps.append(undoStep);
        // RX2: "you gain life equal to the damage prevented this way".
        if (buff.preventGainLifePlayerId >= 0 && taken > 0) {
            if (auto *gainer = qobject_cast<Server_Player *>(game->getPlayers().value(buff.preventGainLifePlayerId))) {
                mutators::changeLife(gainer, ges, taken, &record.steps);
            }
        }
        // Deflecting Palm: "CARDNAME deals that much damage to that source's controller". It is damage: the player's
        // prevention and amount lines (doubling, "prevent N") and effect prevention see it, and a `LifeReduced` line
        // that names damage (Worship) limits it. A shield on that player is not drawn from here, so one in play is
        // reported instead of applied silently.
        if (buff.preventReflect && taken > 0 && damageSource && damageSource->getZone()) {
            auto *reflected = qobject_cast<Server_Player *>(damageSource->getZone()->getPlayer());
            if (reflected && !reflected->getConceded() && reflected->hasLifeCounter()) {
                int dealt = taken;
                bool unreadShield = false;
                bool sourceKeywordsUnread = false;
                if (library) {
                    // The chosen source still deals this damage (CR 614.9 redirects it), so its controller and whether
                    // it was combat damage carry over to the prevention and amount lines the reflected damage meets.
                    const int controllerId = reflected->getPlayerId();
                    if (effectPreventsDamage(game, *library, damageSource, controllerId, reflected, nullptr, dealt,
                                             combat, nullptr)) {
                        dealt = 0;
                    } else {
                        dealt = replacedDamageAmount(game, *library, damageSource, controllerId, reflected, nullptr,
                                                     dealt, combat);
                    }
                    // Lifelink, infect, wither, toxic and "whenever it deals damage" triggers of the source change what
                    // its damage does; the server only takes the life, so say so.
                    const rules::CardFacts facts = serverrules::factsOf(*library, damageSource, false, false);
                    const KeywordDamage kind = keywordDamageOf(facts.keywords);
                    sourceKeywordsUnread = !facts.keywordsKnown || kind.lifelink || kind.minusCounters;
                    for (const QString &keyword : facts.keywords) {
                        const QString name = keyword.section(QLatin1Char(':'), 0, 0).trimmed();
                        sourceKeywordsUnread = sourceKeywordsUnread || name == QLatin1String("Toxic");
                    }
                }
                for (const EndOfTurnBuff &other : game->getEotBuffs()) {
                    if (other.preventSpent) {
                        continue; // already used by this damage event (it may be the shield being used now)
                    }
                    unreadShield = unreadShield ||
                                   (other.preventAmount > 0 && other.targetPlayerId == reflected->getPlayerId() &&
                                    other.targetCardId < 0) ||
                                   (other.preventAmount > 0 && other.preventAnyVictim);
                }
                if (unreadShield || sourceKeywordsUnread) {
                    const QString reason =
                        unreadShield ? QStringLiteral("a prevention shield may change the reflected damage")
                                     : QStringLiteral("the source's damage keywords change the reflected damage");
                    gaplog::noteResolveGap(game, QStringLiteral("partial:reflected-damage"), buff.sourceName, {},
                                           QStringLiteral("PreventDamage"), reason,
                                           QStringLiteral("usePreventShields"));
                    Event_GameLogNotice notice;
                    notice.set_notice_type(Event_GameLogNotice::CARD_PARTIALLY_RESOLVED);
                    notice.set_card_name(buff.sourceName.toStdString());
                    notice.set_reason((unreadShield ? QStringLiteral("a shield may prevent the damage dealt to %1; "
                                                                     "adjust life by hand")
                                                    : QStringLiteral("the source's keywords (lifelink, infect, wither, "
                                                                     "toxic) may change the damage dealt to %1; "
                                                                     "adjust by hand"))
                                          .arg(reflected->getPlayerName())
                                          .toStdString());
                    ges.enqueueGameEvent(notice, noticePlayerId);
                }
                if (dealt > 0) {
                    mutators::changeLife(reflected, ges, -dealt, &record.steps, true);
                }
            }
        }
        // S5a: the shield's own follow-up (`PreventionSubAbility$`), with the damage it prevented as its amount. The
        // steps are recorded after the shield's, so undo takes them back before restoring the shield.
        if (taken > 0 && buff.preventFollowUpPlayerId >= 0) {
            if (buff.preventFollowUpGainLife) {
                if (auto *gainer =
                        qobject_cast<Server_Player *>(game->getPlayers().value(buff.preventFollowUpPlayerId))) {
                    mutators::changeLife(gainer, ges, taken, &record.steps);
                }
            } else if (!buff.preventFollowUpCounterType.isEmpty() && card) {
                auto *target = const_cast<Server_Card *>(card);
                Server_CardZone *table = target->getZone();
                auto *battlefield = table ? qobject_cast<Server_Player *>(table->getPlayer()) : nullptr;
                if (battlefield && table->getName() == QLatin1String(ZoneNames::TABLE)) {
                    // COUNTER-REPLACE (CR 614.5): "that many plus one" and kin apply to these counters too.
                    const int landing =
                        library ? replacedCounterCount(*library, serverrules::livePlayers(game), target, battlefield,
                                                       buff.preventFollowUpCounterType, taken, controller)
                                : taken;
                    effecthandlers::addCounters(ges, battlefield, table, target, buff.preventFollowUpCounterType,
                                                landing, &record.steps, controller, false);
                }
            }
        }
        if (!buff.sourceName.isEmpty() && !sources.contains(buff.sourceName)) {
            sources.append(buff.sourceName);
        }
    }
    // CR 122.1c: what the prevention shields left is prevented by a shield counter, which comes off.
    if (remaining > 0 && !unpreventable && card && card->getZone() &&
        card->getZone()->getName() == QLatin1String(ZoneNames::TABLE) &&
        card->getCounter(card->counterIdForType(QStringLiteral("shield"))) > 0) {
        auto *target = const_cast<Server_Card *>(card);
        Server_CardZone *table = target->getZone();
        const QString type = QStringLiteral("shield");
        ResolveUndoStep counterStep;
        counterStep.kind = ResolveUndoStep::CardCounter;
        counterStep.playerId = playerId;
        if (mutators::setCardCounterByType(ges, playerId, table, target, type,
                                           target->getCounter(target->counterIdForType(type)) - 1, &counterStep)) {
            record.steps.append(counterStep);
            remaining = 0;
            sources.append(QStringLiteral("shield counter"));
        }
    }
    const int prevented = amount - remaining;
    if (prevented > 0) {
        Event_GameLogNotice notice;
        notice.set_notice_type(Event_GameLogNotice::DAMAGE_PREVENTED);
        notice.set_card_id(cardId);
        notice.set_card_name(card ? nameOf(card).toStdString() : controller->getPlayerName().toStdString());
        notice.set_value(prevented);
        notice.set_reason(sources.join(QStringLiteral(", ")).toStdString());
        ges.enqueueGameEvent(notice, noticePlayerId);
    }
    return prevented;
}

void noticeEffectPrevented(GameEventStorage &ges,
                           int noticePlayerId,
                           const Server_Card *victimCard,
                           int amount,
                           const QString &effectName)
{
    effecthandlers::notice(ges, noticePlayerId, Event_GameLogNotice::DAMAGE_PREVENTED,
                           victimCard ? victimCard->getName() : QString(), effectName, amount,
                           victimCard ? victimCard->getId() : -1);
}

namespace
{
/// One damage line (a Prevention's filters) against this damage. @p holder is the permanent carrying the line (null for
/// an Effect's line, which is not on the battlefield and so is nobody's `Self`); @p holderId its controller.
bool damageLineHits(const rules::CardScriptLibrary &library,
                    const rules::ReplacementSpec::Prevention &p,
                    const Server_Card *holder,
                    int holderId,
                    const Server_Card *source,
                    int sourceControllerId,
                    const Server_Player *victim,
                    const Server_Card *victimCard,
                    bool combat,
                    int amount,
                    int activePlayerId,
                    const CombatState &combatState,
                    const QString &holderChosenColor = {},
                    const QString &holderChosenName = {})
{
    if (combat ? p.nonCombatOnly : p.combatOnly) {
        return false;
    }
    // DAMAGE-PARAMS-2: `PlayerTurn$ True` is the holder's controller's turn; `DamageAmount$ <op><n>` bounds the damage.
    if (p.playerTurn && (!holder || activePlayerId != holderId)) {
        return false;
    }
    if (p.hellbent) {
        const auto *owner = holder && holder->getZone() ? holder->getZone()->getPlayer() : nullptr;
        const Server_CardZone *hand = owner ? owner->getZones().value(ZoneNames::HAND) : nullptr;
        if (!hand || !hand->getCards().isEmpty()) {
            return false;
        }
    }
    if (!p.amountOp.isEmpty() && !valueInBound(p.amountOp, amount, p.amountN)) {
        return false;
    }
    if (p.blockedByHolder || p.blockingHolder) {
        if (!source || !holder) {
            return false;
        }
        // The attacker's entry lists its blockers: the source for `blockedBySource`, the holder for `blockingSource`.
        const auto sourceKey = qMakePair(sourceControllerId, source->getId());
        const auto holderKey = qMakePair(holderId, holder->getId());
        const auto &attacker = p.blockedByHolder ? sourceKey : holderKey;
        const CombatAttack *attack = combatState.findAttack(attacker.first, attacker.second);
        if (!attack || !attack->blockers.contains(p.blockedByHolder ? holderKey : sourceKey)) {
            return false;
        }
    }
    if (p.spellTargetsHolder) {
        // t8-831: the source is a spell on the stack with an arrow from it to the holder.
        const auto *caster = source && source->getZone() && source->getZone()->getName() == ZoneNames::STACK
                                 ? qobject_cast<Server_Player *>(source->getZone()->getPlayer())
                                 : nullptr;
        if (!caster || !holder) {
            return false;
        }
        bool targeted = false;
        for (const Server_Arrow *arrow : caster->getArrows()) {
            targeted = targeted || (arrow && arrow->getStartCard() == source && arrow->getTargetItem() == holder);
        }
        if (!targeted) {
            return false;
        }
    }
    if (!p.anySource) {
        if (!source) {
            return false;
        }
        rules::CardFacts facts =
            serverrules::factsOf(library, source, sourceControllerId == holderId, holder && source == holder,
                                 holder && holder->getParentCard() == source, holder);
        if (!holderChosenColor.isEmpty() || !holderChosenName.isEmpty()) {
            // 504: an Effect's line reads the choice its spell made (`ChosenColor` / `NamedCard`); the source card
            // that holds the line never had it.
            facts.sourceChosenKnown = true;
            if (!holderChosenColor.isEmpty()) {
                facts.sourceChosenColor = holderChosenColor;
            }
            if (!holderChosenName.isEmpty()) {
                facts.sourceChosenName = holderChosenName;
            }
        }
        if (combat) {
            facts.attacking = source->getAttacking();
        }
        if (p.source.matches(facts) != rules::Match::Yes) {
            return false;
        }
    }
    if (p.sharesColorWithSource) {
        // "by another creature": a creature never shares colors with itself for this purpose.
        if (!source || !victimCard || source == victimCard) {
            return false;
        }
        const rules::CardFacts sf = serverrules::factsOf(library, source, sourceControllerId == holderId, false, false);
        const rules::CardFacts vf =
            serverrules::factsOf(library, victimCard, victim->getPlayerId() == holderId, false, false);
        if (!sf.colorsKnown || !vf.colorsKnown) {
            return false;
        }
        bool shared = false;
        for (const QString &c : sf.colors) {
            shared = shared || vf.colors.contains(c);
        }
        if (!shared) {
            return false;
        }
    }
    if (!p.anyTarget) {
        bool hit = false;
        const bool mine = victim->getPlayerId() == holderId;
        if (victimCard) {
            if (p.hasTargetCard) {
                hit = p.targetCard.matches(serverrules::factsOf(
                          library, victimCard, mine, holder && victimCard == holder,
                          holder && holder->getParentCard() == victimCard, holder)) == rules::Match::Yes;
            }
            hit = hit || (p.targetChosenCtrl && holder && holder->getChosenPlayerId() >= 0 &&
                          holder->getChosenPlayerId() == victim->getPlayerId());
        } else {
            hit = p.targetPlayer || (p.targetYou && mine) || (p.targetOpponent && !mine) ||
                  (p.targetEnchantedPlayer && holder && holder->getEnchantedPlayerId() == victim->getPlayerId()) ||
                  (p.targetChosenPlayer && holder && holder->getChosenPlayerId() >= 0 &&
                   holder->getChosenPlayerId() == victim->getPlayerId());
        }
        if (!hit) {
            return false;
        }
    }
    return true;
}

/// S5b: whether the held-set filters of Effect line @p i hold for this damage: the source / damaged card is one the
/// Effect remembers or imprints, or the damaged player is one it remembers. A card victim reads the remembered cards,
/// a player victim the remembered players.
bool heldSetsHold(const serverrules::EffectReplacementSource &entry,
                  int i,
                  const Server_Card *source,
                  int sourceControllerId,
                  const Server_Card *victimCard,
                  const Server_Player *victim)
{
    const auto &[notRemembered, controllerRemembered] = entry.needsSourceForm[i];
    if ((notRemembered && entry.remembered.contains(source)) ||
        (controllerRemembered && !entry.rememberedPlayers.contains(sourceControllerId))) {
        return false;
    }
    if (i < entry.needsTargetController.size() && entry.needsTargetController[i]) {
        const Server_Player *damaged = victim;
        if (!damaged && victimCard && victimCard->getZone()) {
            damaged = qobject_cast<const Server_Player *>(victimCard->getZone()->getPlayer());
        }
        if (!damaged || !entry.rememberedPlayers.contains(damaged->getPlayerId())) {
            return false;
        }
    }
    const auto &[bySource, byTarget] = entry.needsRemembered[i];
    const auto &[impSource, impTarget] = entry.needsImprinted[i];
    if (bySource && !entry.remembered.contains(source)) {
        return false;
    }
    if (byTarget && !(victimCard ? entry.remembered.contains(victimCard)
                                 : victim && entry.rememberedPlayers.contains(victim->getPlayerId()))) {
        return false;
    }
    return (!impSource || entry.imprinted.contains(source)) && (!impTarget || entry.imprinted.contains(victimCard));
}
} // namespace

bool shieldCounterPrevents(Server_Game *game,
                           const rules::CardScriptLibrary &library,
                           const Server_Card *source,
                           int sourceControllerId,
                           const Server_Card *victimCard)
{
    return game->getAutomateCardEffects() && victimCard &&
           victimCard->getCounter(victimCard->counterIdForType(QStringLiteral("shield"))) > 0 &&
           !damageCantBePrevented(game, library, source, sourceControllerId, false, victimCard);
}

bool effectPreventsDamage(Server_Game *game,
                          const rules::CardScriptLibrary &library,
                          const Server_Card *source,
                          int sourceControllerId,
                          const Server_Player *victim,
                          const Server_Card *victimCard,
                          int amount,
                          bool combat,
                          QString *effectName,
                          PreventingEffect *by)
{
    if (amount <= 0 || !victim || !game->getAutomateCardEffects()) {
        return false;
    }
    if (damageCantBePrevented(game, library, source, sourceControllerId, combat, victimCard)) {
        return false;
    }
    // KW-PROTECTION: damage from a source the victim permanent has protection from is prevented.
    if (victimCard && source && protectedFrom(library, victimCard, source) == rules::Match::Yes) {
        if (effectName) {
            *effectName = QStringLiteral("protection");
        }
        return true;
    }
    // PUMP-PREVENT: a Pump's `KW$ Prevent all [combat] damage that would be dealt to / by CARDNAME.` is an
    // until-end-of-turn grant on the permanent: damage to it, or from it, is prevented while the buff holds.
    if (victimCard || source) {
        const auto holds = [&](const Server_Card *card, const char *suffix) {
            const Server_CardZone *zone = card ? card->getZone() : nullptr;
            const Server_AbstractPlayer *owner = zone ? zone->getPlayer() : nullptr;
            if (!owner) {
                return false;
            }
            const QString any = QStringLiteral("Prevent all damage that would be dealt ") + QLatin1String(suffix);
            const QString combatOnly =
                QStringLiteral("Prevent all combat damage that would be dealt ") + QLatin1String(suffix);
            bool granted = false;
            for (const EndOfTurnBuff &buff : game->getEotBuffs()) {
                if (buff.targetPlayerId != owner->getPlayerId() || buff.targetCardId != card->getId() ||
                    (buff.duration.tiedToSource() && !game->buffSourceHolds(buff))) {
                    continue;
                }
                // A Debuff's loss wins over every grant, as it does in combatKeywordsOf.
                if (buff.removeKeywords.contains(any) || (combat && buff.removeKeywords.contains(combatOnly))) {
                    return false;
                }
                if (buff.addKeywords.contains(any) || (combat && buff.addKeywords.contains(combatOnly))) {
                    granted = true;
                }
            }
            if (granted) {
                return true;
            }
            // PRINTED-PREVENT: the same sentences printed on the card (K:) or granted by a continuous static are read
            // from the board like any other combat keyword. An unevaluated static (unknown) leaves the list
            // incomplete: only a keyword that is certainly there counts, a missing one is not taken as "prevented"
            // (the caller's refusal paths flag it).
            bool unknown = false;
            QStringList keywords = combatKeywordsOf(library, card, &unknown);
            // #3058: a spell gets the sentence from an `AffectedZone$ Stack` grant (Hidden Retreat).
            keywords.append(grantedStackKeywordsOf(game, library, card).keywords);
            return keywords.contains(any) || (combat && keywords.contains(combatOnly));
        };
        if (holds(victimCard, "to CARDNAME.") || holds(victimCard, "to and dealt by CARDNAME.") ||
            holds(source, "by CARDNAME.") || holds(source, "to and dealt by CARDNAME.")) {
            if (effectName) {
                *effectName = QStringLiteral("damage prevention");
            }
            return true;
        }
    }
    // PLAYER-PROTECTION: a player who gained protection from everything (Pump `Defined$ You`) takes no damage, and one
    // who gained protection from a colour (ProtectionAll `ValidPlayers$ You`) takes none from a source of that colour.
    if (!victimCard) {
        for (const EndOfTurnBuff &buff : game->getEotBuffs()) {
            if (buff.targetPlayerId == victim->getPlayerId() && buff.targetCardId == -1 &&
                buff.addKeywords.contains(QString::fromLatin1(rules::kPlayerProtectionKeyword))) {
                if (effectName) {
                    *effectName = QStringLiteral("protection");
                }
                return true;
            }
        }
        const rules::Match colored =
            serverrules::playerProtectedFrom(game, library, victim, source, sourceControllerId);
        if (colored == rules::Match::Yes) {
            if (effectName) {
                *effectName = QStringLiteral("protection");
            }
            return true;
        }
        if (colored == rules::Match::Unknown) {
            gaplog::noteResolveGap(game, QStringLiteral("keyword:Protection.unknown-source"),
                                   source ? source->getName() : QString());
        }
    }
    const auto lineHits = [&](const rules::ReplacementSpec::Prevention &p, const Server_Card *holder, int holderId,
                              const QString &holderColor = {}, const QString &holderName = {}) {
        return damageLineHits(library, p, holder, holderId, source, sourceControllerId, victim, victimCard, combat,
                              amount, game->getActivePlayer(), game->getCombat(), holderColor, holderName);
    };
    // RX1: a once-only line is only the answer when nothing else prevents the damage; it is used up by the caller.
    int retiringId = -1;
    int retiringHits = 0;
    QString retiringName;
    int retiringGainer = -1;
    for (const serverrules::EffectReplacementSource &entry : serverrules::effectReplacementSources(game, library)) {
        for (int i = 0; i < entry.lines.size(); ++i) {
            const rules::ReplacementSpec spec = rules::cachedReplacementSpec(*entry.face, entry.lines[i]);
            if (!heldSetsHold(entry, i, source, sourceControllerId, victimCard, victim) ||
                !spec.prevention.supported() ||
                !spec.prevention.redirectTo.isEmpty() || // RX3: sends the damage on (damageRedirect), prevents none
                // S5a: an Effect's line reads `Self` / `EffectSource` against its source card.
                !lineHits(spec.prevention, entry.card, entry.controller->getPlayerId(), entry.chosenColor,
                          entry.chosenName)) {
                continue;
            }
            const bool retires = i < entry.retiresEffect.size() && entry.retiresEffect[i];
            if (!retires || !by) {
                if (effectName) {
                    *effectName = entry.card->getName();
                }
                // t8-487: a turn-long shield that gains life (Chant of Vitu-Ghazi) reports its controller for every
                // prevented amount; the caller adds the life.
                if (!retires && by && i < entry.gainsLife.size() && entry.gainsLife[i]) {
                    by->gainLifePlayerId = entry.controller->getPlayerId();
                }
                return true;
            }
            if (by->spent.contains(entry.effectId)) {
                continue; // used up earlier in this resolve
            }
            if (++retiringHits == 1) {
                retiringId = entry.effectId;
                retiringName = entry.card->getName();
                retiringGainer =
                    i < entry.gainsLife.size() && entry.gainsLife[i] ? entry.controller->getPlayerId() : -1;
            }
        }
    }
    // A face-up permanent's own supported `Prevent$ True` line.
    for (Server_AbstractPlayer *each : game->getPlayers()) {
        auto *holderPlayer = qobject_cast<Server_Player *>(each);
        if (!holderPlayer || holderPlayer->getConceded()) {
            continue;
        }
        for (const Server_Card *holder : serverrules::permanentsOf(holderPlayer)) {
            const rules::CardFace *face =
                (holder->getFaceDown() || holder->isOfferedTrigger()) ? nullptr : faceOf(library, holder);
            for (const rules::ScriptAbility &line : face ? face->replacements : QList<rules::ScriptAbility>()) {
                const rules::ReplacementSpec spec = rules::cachedReplacementSpec(*face, line);
                if (spec.kind != rules::ReplacementSpec::DamagePrevention ||
                    !lineHits(spec.prevention, holder, holderPlayer->getPlayerId())) {
                    continue;
                }
                // IsPresent$ / CheckSVar$ gate ("as long as you control another creature"): read from the holder's
                // side, after the cheap filters. An undecidable gate does not prevent (the damage is dealt).
                if (spec.prevention.condition.conditional) {
                    const QList<Server_Player *> live = serverrules::livePlayers(game);
                    rules::BoardView board = serverrules::buildBoard(live, library, holderPlayer, holder,
                                                                     serverrules::anyTypeChangingStatic(live, library));
                    board.yourTurn = game->getActivePlayer() == holderPlayer->getPlayerId();
                    if (spec.prevention.condition.evaluate(spec.prevention.condition.measure(board, face->svars)) !=
                        rules::Match::Yes) {
                        continue;
                    }
                }
                if (effectName) {
                    *effectName = holder->getName();
                }
                return true;
            }
        }
    }
    if (retiringHits > 0) {
        by->effectId = retiringId;
        by->gainLifePlayerId = retiringGainer;
        by->contested = retiringHits > 1 ||
                        game->preventShieldOf(victim->getPlayerId(), victimCard ? victimCard->getId() : -1, source) > 0;
        if (effectName) {
            *effectName = retiringName;
        }
        return true;
    }
    return false;
}

bool retireEffectStatic(Server_Game *game, int effectId, ResolveUndoStep &step)
{
    const QList<EffectStatic> &entries = game->getEffectStatics();
    for (int i = 0; i < entries.size(); ++i) {
        if (entries[i].id != effectId) {
            continue;
        }
        const EffectStatic entry = entries[i];
        game->removeEffectStaticById(effectId);
        serverrules::invalidateActiveEvalCache(game);
        step = ResolveUndoStep();
        step.kind = ResolveUndoStep::Handler;
        step.handler = QStringLiteral("EffectStatic");
        step.playerId = entry.controllerId;
        step.cardId = entry.sourceCardId;
        step.data.insert(QStringLiteral("ended"), true);
        step.data.insert(QStringLiteral("endedIndex"), i);
        step.data.insert(QStringLiteral("endedMoment"), game->effectsNextMoment());
        step.data.insert(QStringLiteral("endedEntry"), QVariant::fromValue(entry));
        return true;
    }
    return false;
}

namespace
{
/// The "prevent that damage and create tokens" line for this combat damage, whether or not it can be prevented. @p line
/// gets the card it comes from.
DamageTokenPrevention tokenPreventionLine(Server_Game *game,
                                          const rules::CardScriptLibrary &library,
                                          const Server_Card *source,
                                          int sourceControllerId,
                                          const Server_Player *victim,
                                          const Server_Card *victimCard,
                                          int amount,
                                          const Server_Card **line = nullptr)
{
    if (amount <= 0 || !victim || !game->getAutomateCardEffects()) {
        return {};
    }
    for (const serverrules::EffectReplacementSource &entry : serverrules::effectReplacementSources(game, library)) {
        for (int i = 0; i < entry.lines.size(); ++i) {
            const rules::ReplacementSpec spec = rules::cachedReplacementSpec(*entry.face, entry.lines[i]);
            if (spec.prevention.tokenScript.isEmpty() || !spec.prevention.supported() ||
                !heldSetsHold(entry, i, source, sourceControllerId, victimCard, victim) ||
                // S5a: an Effect's line reads `Self` / `EffectSource` against its source card.
                !damageLineHits(library, spec.prevention, entry.card, entry.controller->getPlayerId(), source,
                                sourceControllerId, victim, victimCard, true, amount, game->getActivePlayer(),
                                game->getCombat(), entry.chosenColor, entry.chosenName)) {
                continue;
            }
            if (line) {
                *line = entry.card;
            }
            return {entry.controller, spec.prevention.tokenScript, entry.card->getName(),
                    spec.prevention.retiresEffect ? entry.effectId : -1};
        }
    }
    return {};
}
} // namespace

DamageTokenPrevention effectTokenPrevention(Server_Game *game,
                                            const rules::CardScriptLibrary &library,
                                            const Server_Card *source,
                                            int sourceControllerId,
                                            const Server_Player *victim,
                                            const Server_Card *victimCard,
                                            int amount)
{
    const DamageTokenPrevention tokens =
        tokenPreventionLine(game, library, source, sourceControllerId, victim, victimCard, amount);
    return tokens.controller && damageCantBePrevented(game, library, source, sourceControllerId, true, victimCard)
               ? DamageTokenPrevention()
               : tokens;
}

const Server_Card *unreadPreventionExtra(Server_Game *game,
                                         const rules::CardScriptLibrary &library,
                                         const Server_Card *source,
                                         int sourceControllerId,
                                         const Server_Player *victim,
                                         const Server_Card *victimCard,
                                         int amount)
{
    if (amount <= 0 || !victim || !damageCantBePrevented(game, library, source, sourceControllerId, true, victimCard)) {
        return nullptr;
    }
    const Server_Card *tokenLine = nullptr;
    tokenPreventionLine(game, library, source, sourceControllerId, victim, victimCard, amount, &tokenLine);
    if (tokenLine) {
        return tokenLine;
    }
    // UNPREVENTABLE-EFFECTS: "that many +1/+1 counters" come on top of the damage, but the lethal-damage check reads
    // the displayed toughness without them, so a creature the counters would save is left to the players. Damage
    // that stays short of the toughness is dealt and the counters put as usual.
    const rules::CardFace *face = (victimCard && !victimCard->getFaceDown()) ? faceOf(library, victimCard) : nullptr;
    for (const rules::ScriptAbility &line : face ? face->replacements : QList<rules::ScriptAbility>()) {
        const rules::ReplacementSpec spec = rules::cachedReplacementSpec(*face, line);
        if (!preventsIntoCounters(spec, line) || !countersEvenIfUnpreventable(line) ||
            spec.damageAmount.counterType != QLatin1String("+1/+1") ||
            !damageLineHits(library, spec.damageAmount.filter, victimCard, victim->getPlayerId(), source,
                            sourceControllerId, victim, victimCard, true, amount, game->getActivePlayer(),
                            game->getCombat())) {
            continue;
        }
        const QString pt = victimCard->getPT();
        bool known = false;
        const int toughness =
            pt.contains(QLatin1Char('/')) ? pt.section(QLatin1Char('/'), 1).trimmed().toInt(&known) : 0;
        // CR 120.6: lethal when the marked damage with this damage reaches the toughness.
        const creaturedamage::LethalVerdict verdict =
            known ? creaturedamage::lethalVerdict(library, victimCard, victimCard->getDamage() + amount, toughness,
                                                  amount, false, victimCard->getDamage())
                  : creaturedamage::LethalVerdict::Lethal;
        if (verdict == creaturedamage::LethalVerdict::Lethal ||
            verdict == creaturedamage::LethalVerdict::SourceUnknown) {
            return victimCard;
        }
    }
    return nullptr;
}

int replacedDamageAmount(Server_Game *game,
                         const rules::CardScriptLibrary &library,
                         const Server_Card *source,
                         int sourceControllerId,
                         const Server_Player *victim,
                         const Server_Card *victimCard,
                         int amount,
                         bool combat,
                         int *prevented,
                         QString *preventedBy,
                         int *counters,
                         QString *counterType,
                         int shield,
                         int *shieldUsed,
                         bool forceUnpreventable,
                         QString *refusal,
                         QList<int> *retire)
{
    if (prevented) {
        *prevented = 0;
    }
    if (refusal) {
        refusal->clear();
    }
    if (counters) {
        *counters = 0;
    }
    serverrules::BoardEvalScope evalScope(game, library);
    if (shieldUsed) {
        *shieldUsed = 0;
    }
    if (amount <= 0 || !victim) {
        return amount;
    }
    if (!game->getAutomateCardEffects()) {
        const int used = qMax(0, qMin(amount, shield));
        if (shieldUsed) {
            *shieldUsed = used;
        }
        return amount - used;
    }
    // CANT-PREVENT (CR 615.12): the "prevent N" / "prevent half" / "prevent all but N" lines and the shield do nothing
    // to this damage, and the shield keeps all it has. Doubling, tripling, additions, "minus N" and "put that many
    // counters on it instead" are not prevention and still apply.
    const bool unpreventable =
        forceUnpreventable || damageCantBePrevented(game, library, source, sourceControllerId, combat, victimCard);
    if (unpreventable) {
        // A redirecting shield (Reflect Damage, CR 614.9) is not prevention: it still applies (CR 615.12).
        shield = qMin(
            shield, game->preventShieldOf(victim->getPlayerId(), victimCard ? victimCard->getId() : -1, source, true));
    }
    // CR 122.1c: a shield counter prevents the damage and comes off (usePreventShields). It is prevention, so
    // damage that can't be prevented goes through it.
    if (!unpreventable && victimCard &&
        victimCard->getCounter(victimCard->counterIdForType(QStringLiteral("shield"))) > 0) {
        shield = EndOfTurnBuff::kPreventAll;
    }
    // DAMAGE-AMOUNTS: every line is one step of a chain; the order is chosen below, with the counter lines and the
    // prevention shield (CR 616.1).
    enum StepKind
    {
        PreventStep,
        ShieldStep,
        HalfStep,
        HalfStepUp, // `HalfDown`: the other half is prevented, so the damage left is rounded up
        HalveStep,  // `HalfDown` without prevention: the damage itself becomes half, rounded down
        AllButStep,
        MinusStep,
        DoubleStep,
        TripleStep,
        PlusStep,
        RaiseStep, // the powers of the "less than its power becomes its power" lines
        SetStep,   // `VarValue$ <n>`: the damage becomes n
        CountersStep,
    };
    // One DamageDone line that turns this damage into counters.
    struct CounterLine
    {
        const Server_Card *holder = nullptr;
        QString type;
        int fixed = 0;            // a `CounterNum$ <n>` line (Ironscale Hydra); 0 is "that many"
        bool keepsDamage = false; // the line prevents nothing here, but its counters still come (CR 615.12)
    };
    QList<CounterLine> counterLines;
    struct OrderStep
    {
        int kind = 0;
        int n = 0; // the step's number, or the CounterLine index for CountersStep
        QString name;
    };
    QList<OrderStep> chain; // every replacement that applies to this damage event
    int preventN = 0;
    QString preventBy;
    // One DamageAmount line's steps, read against its holder's side of the table. An undecidable gate or count leaves
    // the line out (the damage is dealt).
    const auto applyLine = [&](const rules::CardFace &lineFace, const Server_Card *holder, Server_Player *holderPlayer,
                               const rules::ScriptAbility &line, const rules::ReplacementSpec &spec,
                               std::optional<int> chosenNumber = std::nullopt) {
        int lineAmount = spec.damageAmount.amount;
        if (spec.damageAmount.filter.condition.conditional || !spec.damageAmount.amountVar.isEmpty()) {
            const QList<Server_Player *> live = serverrules::livePlayers(game);
            rules::BoardView board = serverrules::buildBoard(live, library, holderPlayer, holder,
                                                             serverrules::anyTypeChangingStatic(live, library));
            board.yourTurn = game->getActivePlayer() == holderPlayer->getPlayerId();
            board.chosenNumber =
                chosenNumber; // an Effect's `SetChosenNumber$`, read by `Plus.Y` with Y:Count$ChosenNumber
            const rules::StaticCondition &gate = spec.damageAmount.filter.condition;
            if (gate.conditional && gate.evaluate(gate.measure(board, lineFace.svars)) != rules::Match::Yes) {
                return;
            }
            if (!spec.damageAmount.amountVar.isEmpty()) {
                const std::optional<int> counted =
                    rules::CountExpr::parseAmount(spec.damageAmount.amountVar, lineFace.svars).evaluate(board);
                if (!counted) {
                    return;
                }
                lineAmount = qMax(0, *counted);
            }
        }
        switch (spec.damageAmount.mode) {
            case rules::ReplacementSpec::DamageAmount::PreventN:
                preventN += lineAmount;
                preventBy = holder->getName();
                break;
            case rules::ReplacementSpec::DamageAmount::Double:
                chain.append({DoubleStep, 0, {}});
                break;
            case rules::ReplacementSpec::DamageAmount::Triple:
                chain.append({TripleStep, 0, {}});
                break;
            case rules::ReplacementSpec::DamageAmount::Plus:
                chain.append({PlusStep, lineAmount, {}});
                break;
            case rules::ReplacementSpec::DamageAmount::Minus:
                chain.append({MinusStep, spec.damageAmount.amount, {}});
                break;
            case rules::ReplacementSpec::DamageAmount::HalfUp:
                chain.append({HalfStep, 0, holder->getName()});
                break;
            case rules::ReplacementSpec::DamageAmount::HalfDown:
                if (line.param(QStringLiteral("PreventionEffect")).trimmed() == QLatin1String("True")) {
                    chain.append({HalfStepUp, 0, holder->getName()});
                } else {
                    chain.append({HalveStep, 0, {}}); // Ghosts of the Innocent: "deals half that damage, rounded down"
                }
                break;
            case rules::ReplacementSpec::DamageAmount::SetTo:
                chain.append({SetStep, lineAmount, {}});
                break;
            case rules::ReplacementSpec::DamageAmount::PreventAllButN:
                chain.append({AllButStep, spec.damageAmount.amount, holder->getName()});
                break;
            case rules::ReplacementSpec::DamageAmount::ToCounters: {
                const bool keepsDamage = unpreventable && preventsIntoCounters(spec, line);
                // A card's duplicate line is the same replacement effect (Test Twin Venom), so it applies once.
                const bool duplicate =
                    std::any_of(counterLines.cbegin(), counterLines.cend(), [&](const CounterLine &line0) {
                        return line0.holder == holder && line0.type == spec.damageAmount.counterType &&
                               line0.fixed == spec.damageAmount.counterAmount && line0.keepsDamage == keepsDamage;
                    });
                if (!duplicate) {
                    counterLines.append(
                        {holder, spec.damageAmount.counterType, spec.damageAmount.counterAmount, keepsDamage});
                }
                break;
            }
            case rules::ReplacementSpec::DamageAmount::RaiseToPower: {
                const rules::CardFacts facts = serverrules::factsOf(library, holder, true, true, false, holder);
                if (facts.powerKnown) {
                    chain.append({RaiseStep, facts.power, {}});
                }
                break;
            }
        }
    };
    for (Server_AbstractPlayer *each : game->getPlayers()) {
        auto *holderPlayer = qobject_cast<Server_Player *>(each);
        if (!holderPlayer || holderPlayer->getConceded()) {
            continue;
        }
        // A card's own line works on the battlefield and, when it says `ActiveZones$ Command`, from the command zone
        // too (a Vanguard / Plane card, #2292). A card is in one zone, so its line is read once.
        const auto activeInHolderZone = [](const Server_Card *holder, const rules::ScriptAbility &line) {
            const Server_CardZone *zone = holder ? holder->getZone() : nullptr;
            if (!zone || zone->getName() != QLatin1String(ZoneNames::COMMAND)) {
                return true; // the battlefield path is unchanged
            }
            for (const QString &raw :
                 line.param(QStringLiteral("ActiveZones")).split(QLatin1Char(','), Qt::SkipEmptyParts)) {
                if (raw.trimmed() == QLatin1String("Command")) {
                    return true;
                }
            }
            return false;
        };
        for (const char *zoneName : {ZoneNames::TABLE, ZoneNames::COMMAND}) {
            Server_CardZone *zone = holderPlayer->getZones().value(zoneName);
            for (const Server_Card *holder : zone ? zone->getCards() : QList<Server_Card *>()) {
                if (holder->getFaceDown() || holder->isOfferedTrigger() || !serverrules::exists(holder)) {
                    continue;
                }
                const rules::CardFace *face = faceOf(library, holder);
                for (const rules::ScriptAbility &line : face ? face->replacements : QList<rules::ScriptAbility>()) {
                    if (!activeInHolderZone(holder, line)) {
                        continue;
                    }
                    const rules::ReplacementSpec spec = rules::cachedReplacementSpec(*face, line);
                    if (spec.kind == rules::ReplacementSpec::DamageAmountLine &&
                        spec.damageAmount.mode == rules::ReplacementSpec::DamageAmount::ToCounters &&
                        (!counters || !victimCard || (spec.damageAmount.countersOnHolder && holder != victimCard) ||
                         (spec.damageAmount.filter.anyTarget && holder != victimCard))) {
                        // The counters go on the damaged card (or on the holder when it is the damaged one); only a
                        // caller that puts them takes these lines.
                        continue;
                    }
                    if (unpreventable &&
                        ((preventsIntoCounters(spec, line) && !countersEvenIfUnpreventable(line)) ||
                         (spec.kind == rules::ReplacementSpec::DamageAmountLine &&
                          (spec.damageAmount.mode == rules::ReplacementSpec::DamageAmount::PreventN ||
                           spec.damageAmount.mode == rules::ReplacementSpec::DamageAmount::HalfUp ||
                           spec.damageAmount.mode == rules::ReplacementSpec::DamageAmount::HalfDown ||
                           spec.damageAmount.mode == rules::ReplacementSpec::DamageAmount::PreventAllButN)))) {
                        continue;
                    }
                    // t8-588: a once-only line belongs to an Effect (it retires it); a permanent's copy never applies.
                    if (spec.kind != rules::ReplacementSpec::DamageAmountLine ||
                        spec.damageAmount.filter.retiresEffect ||
                        !damageLineHits(library, spec.damageAmount.filter, holder, holderPlayer->getPlayerId(), source,
                                        sourceControllerId, victim, victimCard, combat, amount, game->getActivePlayer(),
                                        game->getCombat())) {
                        continue;
                    }
                    applyLine(*face, holder, holderPlayer, line, spec);
                }
            }
        }
    }
    // An Effect's DamageDone amount line (a resolving Effect held in the command zone) applies the same steps; its
    // held sets decide whether the source / victim is one the Effect knows.
    for (const serverrules::EffectReplacementSource &entry : serverrules::effectReplacementSources(game, library)) {
        for (int i = 0; i < entry.lines.size(); ++i) {
            const rules::ReplacementSpec spec = rules::cachedReplacementSpec(*entry.face, entry.lines[i]);
            if (spec.kind != rules::ReplacementSpec::DamageAmountLine ||
                (spec.damageAmount.mode == rules::ReplacementSpec::DamageAmount::ToCounters &&
                 (!counters || !victimCard || (spec.damageAmount.countersOnHolder && entry.card != victimCard) ||
                  (spec.damageAmount.filter.anyTarget && entry.card != victimCard))) ||
                (unpreventable &&
                 (preventsIntoCounters(spec, entry.lines[i]) && !countersEvenIfUnpreventable(entry.lines[i]))) ||
                (unpreventable && (spec.damageAmount.mode == rules::ReplacementSpec::DamageAmount::PreventN ||
                                   spec.damageAmount.mode == rules::ReplacementSpec::DamageAmount::HalfUp ||
                                   spec.damageAmount.mode == rules::ReplacementSpec::DamageAmount::HalfDown ||
                                   spec.damageAmount.mode == rules::ReplacementSpec::DamageAmount::PreventAllButN)) ||
                !heldSetsHold(entry, i, source, sourceControllerId, victimCard, victim) ||
                !damageLineHits(library, spec.damageAmount.filter, entry.card, entry.controller->getPlayerId(), source,
                                sourceControllerId, victim, victimCard, combat, amount, game->getActivePlayer(),
                                game->getCombat(), entry.chosenColor, entry.chosenName)) {
                continue;
            }
            // t8-588: a once-only amount line (Desperate Gambit) changes one damage event; the caller that passes
            // @p retire uses the Effect up, and an Effect already listed there is spent.
            if (retire && spec.damageAmount.filter.retiresEffect) {
                if (retire->contains(entry.effectId)) {
                    continue;
                }
                retire->append(entry.effectId);
            }
            applyLine(*entry.face, entry.card, entry.controller, entry.lines[i], spec, entry.chosenNumber);
        }
    }
    if (preventN > 0) {
        chain.append({PreventStep, preventN, preventBy});
    }
    if (shield > 0) {
        chain.append({ShieldStep, shield, {}});
    }
    for (int i = 0; i < counterLines.size(); ++i) {
        chain.append({CountersStep, i, {}});
    }
    // CR 616.1: the affected player orders every replacement effect on this damage event, so the server tries every
    // order and takes the outcome that player wants: more +1/+1 counters (and other helpful counters), fewer -1/-1
    // counters (and other harmful ones), less damage; when those are equal, the one that uses the least shield.
    // Past eight lines the fixed order is used instead of trying them all.
    const auto stepLess = [&](const OrderStep &a, const OrderStep &b) {
        if (a.kind != b.kind) {
            return a.kind < b.kind;
        }
        if (a.kind == CountersStep) {
            const CounterLine &ca = counterLines.at(a.n);
            const CounterLine &cb = counterLines.at(b.n);
            if (ca.type != cb.type) {
                return ca.type < cb.type;
            }
            if (ca.fixed != cb.fixed) {
                return ca.fixed < cb.fixed;
            }
            if (ca.keepsDamage != cb.keepsDamage) {
                return ca.keepsDamage < cb.keepsDamage;
            }
            const QString na = ca.holder ? ca.holder->getName() : QString();
            const QString nb = cb.holder ? cb.holder->getName() : QString();
            return na < nb;
        }
        if (a.n != b.n) {
            return a.n < b.n;
        }
        return a.name < b.name;
    };
    struct Outcome
    {
        int dealt = 0;
        int stopped = 0;
        int shieldUsed = 0;
        QString preventedBy;
        QMap<QString, int> counters;
    };
    const auto apply = [&](const QList<OrderStep> &order) {
        Outcome out;
        out.dealt = amount;
        for (const OrderStep &step : order) {
            const int before = out.dealt;
            switch (step.kind) {
                case PreventStep:
                    out.dealt -= qMin(out.dealt, step.n);
                    out.stopped += before - out.dealt;
                    if (out.dealt != before) {
                        out.preventedBy = step.name;
                    }
                    break;
                case ShieldStep:
                    out.dealt -= qMin(out.dealt, step.n);
                    out.shieldUsed += before - out.dealt;
                    break;
                case HalfStep:
                    out.dealt /= 2;
                    out.stopped += before - out.dealt;
                    if (out.dealt != before) {
                        out.preventedBy = step.name;
                    }
                    break;
                case HalfStepUp:
                    out.dealt -= out.dealt / 2;
                    out.stopped += before - out.dealt;
                    if (out.dealt != before) {
                        out.preventedBy = step.name;
                    }
                    break;
                case HalveStep:
                    out.dealt /= 2;
                    break;
                case AllButStep:
                    out.dealt = qMin(out.dealt, step.n);
                    out.stopped += before - out.dealt;
                    if (out.dealt != before) {
                        out.preventedBy = step.name;
                    }
                    break;
                case MinusStep:
                    out.dealt = qMax(0, out.dealt - step.n);
                    break;
                case DoubleStep:
                    out.dealt *= 2;
                    break;
                case TripleStep:
                    out.dealt *= 3;
                    break;
                case PlusStep:
                    out.dealt += out.dealt > 0 ? step.n : 0;
                    break;
                case RaiseStep:
                    out.dealt = (out.dealt > 0 && out.dealt < step.n) ? step.n : out.dealt;
                    break;
                case SetStep:
                    out.dealt = out.dealt > 0 ? step.n : 0;
                    break;
                case CountersStep: {
                    if (out.dealt <= 0) {
                        break; // the damage was already replaced (or prevented)
                    }
                    const CounterLine &line = counterLines.at(step.n);
                    const int put = line.fixed > 0 ? line.fixed : out.dealt;
                    if (put > 0) {
                        out.counters[line.type] += put;
                    }
                    if (!line.keepsDamage) {
                        out.stopped += out.dealt;
                        out.dealt = 0;
                        if (out.preventedBy.isEmpty() && line.holder) {
                            out.preventedBy = line.holder->getName();
                        }
                    }
                    break;
                }
            }
        }
        return out;
    };
    QStringList counterTypes;
    for (const CounterLine &line : counterLines) {
        if (!counterTypes.contains(line.type)) {
            counterTypes.append(line.type);
        }
    }
    QMap<QString, CounterWish> wishes;
    for (const QString &type : counterTypes) {
        wishes.insert(type, counterWish(type));
    }
    const auto sameWishMetrics = [&](const Outcome &a, const Outcome &b) {
        if (a.dealt != b.dealt) {
            return false;
        }
        for (const QString &type : counterTypes) {
            if (a.counters.value(type, 0) != b.counters.value(type, 0)) {
                return false;
            }
        }
        return true;
    };
    // 1: @p a is better on every wish and strictly better on one; -1: @p b; 2: the wishes conflict.
    const auto compareWishes = [&](const Outcome &a, const Outcome &b) {
        bool better = false;
        bool worse = false;
        if (a.dealt != b.dealt) {
            if (a.dealt < b.dealt) {
                better = true;
            } else {
                worse = true;
            }
        }
        for (const QString &type : counterTypes) {
            const int ca = a.counters.value(type, 0);
            const int cb = b.counters.value(type, 0);
            if (ca == cb) {
                continue;
            }
            const CounterWish wish = wishes.value(type);
            if (wish == CounterWish::Most) {
                if (ca > cb) {
                    better = true;
                } else {
                    worse = true;
                }
            } else if (wish == CounterWish::Fewest) {
                if (ca < cb) {
                    better = true;
                } else {
                    worse = true;
                }
            } else {
                return 2; // an unknown counter kind has no clear wish: leave it to the players
            }
        }
        if (better && worse) {
            return 2;
        }
        if (better) {
            return 1;
        }
        if (worse) {
            return -1;
        }
        return 0;
    };
    QList<Outcome> frontier;
    const auto consider = [&](const Outcome &outcome) {
        for (Outcome &known : frontier) {
            if (sameWishMetrics(known, outcome)) {
                if (outcome.shieldUsed < known.shieldUsed) {
                    known = outcome;
                }
                return;
            }
        }
        for (int i = int(frontier.size()) - 1; i >= 0; --i) {
            if (compareWishes(outcome, frontier.at(i)) == 1) {
                frontier.removeAt(i);
            }
        }
        for (const Outcome &known : frontier) {
            if (compareWishes(known, outcome) == 1) {
                return; // a better order already found
            }
        }
        frontier.append(outcome);
    };
    std::sort(chain.begin(), chain.end(), stepLess);
    consider(apply(chain));
    if (chain.size() > 1 && chain.size() <= 8) {
        QList<OrderStep> order = chain;
        while (std::next_permutation(order.begin(), order.end(), stepLess)) {
            consider(apply(order));
        }
    }
    const auto refuseCounters = [&](const QString &reason) {
        gaplog::noteResolveGap(game, QStringLiteral("refused:damage-counters"), nameOf(victimCard), {},
                               QStringLiteral("DamageDone"), reason, QStringLiteral("resolve"));
        if (refusal) {
            *refusal = reason;
        }
        return amount;
    };
    if (frontier.size() > 1) {
        QStringList holders;
        for (const CounterLine &line : counterLines) {
            const QString name = nameOf(line.holder);
            if (!name.isEmpty() && !holders.contains(name)) {
                holders.append(name);
            }
        }
        const QString listed = holders.isEmpty() ? nameOf(victimCard) : holders.join(QStringLiteral(" and "));
        return refuseCounters(
            QStringLiteral("%1: the replacement effects on this damage pull different ways and no order is clearly "
                           "best; resolve it by hand")
                .arg(listed));
    }
    const Outcome chosen = frontier.first();
    if (chosen.counters.size() > 1) {
        const QStringList kinds = chosen.counters.keys();
        return refuseCounters(
            QStringLiteral("%1 would get both %2 counters from this damage and the server puts one kind at a time; "
                           "resolve it by hand")
                .arg(nameOf(victimCard), kinds.join(QStringLiteral(" and "))));
    }
    if (counters && !chosen.counters.isEmpty()) {
        *counters = chosen.counters.constBegin().value();
        if (counterType) {
            *counterType = chosen.counters.constBegin().key();
        }
    }
    if (shieldUsed) {
        *shieldUsed = chosen.shieldUsed;
    }
    if (prevented) {
        *prevented = chosen.stopped;
    }
    if (preventedBy && chosen.stopped > 0) {
        *preventedBy = chosen.preventedBy;
    }
    return chosen.dealt;
}

DamageRedirect damageRedirect(Server_Game *game,
                              const rules::CardScriptLibrary &library,
                              const Server_Card *source,
                              int sourceControllerId,
                              const Server_Player *victim,
                              const Server_Card *victimCard,
                              int amount,
                              bool combat,
                              const QList<int> &spent)
{
    DamageRedirect out;
    if (amount <= 0 || !victim || !game->getAutomateCardEffects()) {
        return out;
    }
    serverrules::BoardEvalScope evalScope(game, library);
    bool scanPermanents = true;
    if (serverrules::BoardEvalCache *cache = serverrules::activeEvalCache(game, library)) {
        serverrules::ensureReplacementIndex(*cache);
        scanPermanents = (cache->replacementEventsMask & rules::ReplacementSpec::DamageEvent) != 0;
    }
    const auto refuse = [&](const Server_Card *holder, const QString &reason) {
        gaplog::noteResolveGap(game, QStringLiteral("refused:damage-redirect"), holder ? holder->getName() : QString(),
                               {}, QStringLiteral("DamageDone"), reason, QStringLiteral("resolve"));
        out.refusal = reason;
    };
    int hits = 0;
    // RX3: a resolved Effect's once-only line that sends the damage to a player ("the next time ... that damage is
    // dealt to you / to that source's controller instead"). Used up by the caller, once it deals the damage there.
    QString effectName;
    for (const serverrules::EffectReplacementSource &entry : serverrules::effectReplacementSources(game, library)) {
        for (int i = 0; i < entry.lines.size(); ++i) {
            const rules::ReplacementSpec spec = rules::cachedReplacementSpec(*entry.face, entry.lines[i]);
            // t8-831: a chosen-source line is a shield (ChosenSourceShieldEffect), applied by usePreventShields.
            if (spec.prevention.redirectTo.isEmpty() || spec.prevention.chosenSource || !spec.prevention.supported() ||
                spent.contains(entry.effectId)) {
                continue;
            }
            if (!heldSetsHold(entry, i, source, sourceControllerId, victimCard, victim) ||
                // S5a: an Effect's line reads `Self` / `EffectSource` against its source card.
                !damageLineHits(library, spec.prevention, entry.card, entry.controller->getPlayerId(), source,
                                sourceControllerId, victim, victimCard, combat, amount, game->getActivePlayer(),
                                game->getCombat(), entry.chosenColor, entry.chosenName)) {
                continue;
            }
            ++hits;
            effectName = entry.card->getName();
            out.effectId = entry.effectId;
            out.name = effectName;
            out.holder = nullptr;
            out.holderController = nullptr;
            out.player = spec.prevention.redirectTo == QLatin1String("You") ? entry.controller
                                                                            : findLivePlayer(game, sourceControllerId);
            if (!out.player) {
                out = {};
                refuse(nullptr, QStringLiteral("%1 redirects this damage and the server can't tell to whom; "
                                               "deal it by hand")
                                    .arg(effectName));
                return out;
            }
        }
    }
    const QMap<int, Server_AbstractPlayer *> noPlayers;
    for (Server_AbstractPlayer *each : scanPermanents ? game->getPlayers() : noPlayers) {
        auto *holderPlayer = qobject_cast<Server_Player *>(each);
        if (!holderPlayer || holderPlayer->getConceded()) {
            continue;
        }
        for (Server_Card *holder : serverrules::permanentsOf(holderPlayer)) {
            const rules::CardFace *printed = serverrules::printedFaceOf(library, holder);
            if (!printed || printed->replacements.isEmpty() || holder->getFaceDown() || holder->isOfferedTrigger()) {
                continue;
            }
            const rules::CardFace *face = faceOf(library, holder);
            for (const rules::ScriptAbility &line : face ? face->replacements : QList<rules::ScriptAbility>()) {
                const rules::ReplacementSpec spec = rules::cachedReplacementSpec(*face, line);
                // t6-repl-dmg-redirect: "as long as CARDNAME is untapped": the gate is measured from the holder.
                const rules::StaticCondition &gate = spec.damageRedirect.filter.condition;
                if (gate.conditional && serverrules::gateConditionHolds(game, library, gate, *face, holderPlayer,
                                                                        holder) != rules::Match::Yes) {
                    continue;
                }
                if (spec.kind != rules::ReplacementSpec::DamageRedirectLine ||
                    !damageLineHits(library, spec.damageRedirect.filter, holder, holderPlayer->getPlayerId(), source,
                                    sourceControllerId, victim, victimCard, combat, amount, game->getActivePlayer(),
                                    game->getCombat())) {
                    continue;
                }
                ++hits;
                if (hits == 1 || !out.holder) {
                    out.effectId = -1;
                    out.player = nullptr;
                }
                out.holder = holder;
                out.holderController = holderPlayer;
                effectName = holder->getName();
            }
        }
    }
    if (hits == 0) {
        return out;
    }
    if (hits > 1) {
        const QString holderName = effectName;
        out = {};
        refuse(nullptr, QStringLiteral("several effects would redirect this damage (%1 and another); "
                                       "the damaged player picks the order, so deal it by hand")
                            .arg(holderName));
        return out;
    }
    const rules::CardFacts facts =
        out.holder ? serverrules::factsOf(library, out.holder, true, true) : rules::CardFacts();
    if (out.holder && (!facts.typesKnown || !facts.types.contains(QStringLiteral("Creature")))) {
        const Server_Card *holder = out.holder;
        out = {};
        refuse(
            holder,
            QStringLiteral("%1 is not a creature, so the redirected damage is dealt by hand").arg(holder->getName()));
        return out;
    }
    // Prevention, protection, shields and amount lines on the original victim are ordered with the redirect by the
    // damaged player (CR 616.1), so the server only redirects damage nothing else would change.
    int stopped = 0;
    int shieldUsed = 0;
    const int shield = game->preventShieldOf(victim->getPlayerId(), victimCard ? victimCard->getId() : -1, source);
    if (effectPreventsDamage(game, library, source, sourceControllerId, victim, victimCard, amount, combat, nullptr) ||
        replacedDamageAmount(game, library, source, sourceControllerId, victim, victimCard, amount, combat, &stopped,
                             nullptr, nullptr, nullptr, shield, &shieldUsed) != amount ||
        stopped > 0 || shieldUsed > 0) {
        const QString name = effectName;
        const Server_Card *holder = out.holder;
        out = {};
        refuse(holder, QStringLiteral("%1 redirects this damage and another effect also changes it; "
                                      "the damaged player picks the order, so deal it by hand")
                           .arg(name));
        return out;
    }
    // RX3: the damage is dealt to the other player as a fresh event: what would change it there is the player's to
    // order, so anything on that player stops the redirect.
    if (out.player) {
        int destStopped = 0;
        int destShieldUsed = 0;
        const int destShield = game->preventShieldOf(out.player->getPlayerId(), -1, source);
        if (effectPreventsDamage(game, library, source, sourceControllerId, out.player, nullptr, amount, combat,
                                 nullptr) ||
            replacedDamageAmount(game, library, source, sourceControllerId, out.player, nullptr, amount, combat,
                                 &destStopped, nullptr, nullptr, nullptr, destShield, &destShieldUsed) != amount ||
            destStopped > 0 || destShieldUsed > 0) {
            const QString name = effectName;
            out = {};
            refuse(nullptr, QStringLiteral("%1 redirects this damage and another effect also changes it where it is "
                                           "sent; the damaged player picks the order, so deal it by hand")
                                .arg(name));
        }
    }
    return out;
}

DamageBodyHit damageBody(Server_Game *game,
                         const rules::CardScriptLibrary &library,
                         const Server_Card *source,
                         int sourceControllerId,
                         const Server_Player *victim,
                         const Server_Card *victimCard,
                         int amount,
                         bool combat,
                         const QList<int> &spent)
{
    DamageBodyHit out;
    if (amount <= 0 || !victim || !game->getAutomateCardEffects()) {
        return out;
    }
    serverrules::BoardEvalScope evalScope(game, library);
    if (serverrules::BoardEvalCache *cache = serverrules::activeEvalCache(game, library)) {
        serverrules::ensureReplacementIndex(*cache);
        // t8-960: a line an Animate granted lives on the buff, not on any printed face the index reads.
        if (!hasAnyGrantedLines(game, GrantedLineKind::DamageLines) &&
            (cache->replacementEventsMask & rules::ReplacementSpec::DamageEvent) == 0) {
            return out;
        }
    }
    const auto refuse = [&](const Server_Card *holder, const QString &reason) {
        gaplog::noteResolveGap(game, QStringLiteral("refused:damage-body"), holder ? holder->getName() : QString(), {},
                               QStringLiteral("DamageDone"), reason, QStringLiteral("resolve"));
        out = {};
        out.refusal = reason;
    };
    int hits = 0;
    for (Server_AbstractPlayer *each : game->getPlayers()) {
        auto *holderPlayer = qobject_cast<Server_Player *>(each);
        if (!holderPlayer || holderPlayer->getConceded()) {
            continue;
        }
        for (Server_Card *holder : serverrules::permanentsOf(holderPlayer)) {
            const rules::CardFace *printed = serverrules::printedFaceOf(library, holder);
            if (!printed || printed->replacements.isEmpty() || holder->getFaceDown() || holder->isOfferedTrigger()) {
                continue;
            }
            const rules::CardFace *face = faceOf(library, holder);
            for (const rules::ScriptAbility &line : face ? face->replacements : QList<rules::ScriptAbility>()) {
                const rules::ReplacementSpec spec = rules::cachedReplacementSpec(*face, line);
                // t6-repl-dmg-redirect: a permanent's own line may be gated ("while equipped"): measure it here.
                const rules::StaticCondition &gate = spec.damageBody.filter.condition;
                if (gate.conditional && serverrules::gateConditionHolds(game, library, gate, *face, holderPlayer,
                                                                        holder) != rules::Match::Yes) {
                    continue;
                }
                if (spec.kind != rules::ReplacementSpec::DamageBodyLine ||
                    !damageLineHits(library, spec.damageBody.filter, holder, holderPlayer->getPlayerId(), source,
                                    sourceControllerId, victim, victimCard, combat, amount, game->getActivePlayer(),
                                    game->getCombat())) {
                    continue;
                }
                ++hits;
                out.holder = holder;
                out.holderController = holderPlayer;
                out.body = spec.damageBody;
                out.spec = spec;
                out.effectId = -1;
            }
        }
    }
    // t8-960: a DamageBodyLine an Animate granted until end of turn (Sokrates): judged like the permanent's own line,
    // read from the animating card's face where its SVars live. The shared accessor drops a line a later ability loss
    // took away; if the loss order can't be told, the damage is left to the players.
    for (const EndOfTurnBuff &buff : game->getEotBuffs()) {
        if (buff.sourceName.isEmpty()) {
            continue;
        }
        auto *holderPlayer = qobject_cast<Server_Player *>(game->getPlayers().value(buff.targetPlayerId, nullptr));
        Server_Card *holder = serverrules::tableCard(game, buff.targetPlayerId, buff.targetCardId);
        if (!holder || holder->getFaceDown()) {
            continue;
        }
        const QList<LiveGrantedLine> grantedLines = liveGrantedLines(game, buff, holder, GrantedLineKind::DamageLines);
        if (grantedLines.isEmpty()) {
            continue;
        }
        const auto lookup = library.find(buff.sourceName);
        if (!lookup) {
            continue;
        }
        const int index = lookup.script->faceIndex(buff.sourceName);
        const rules::CardFace &grantor = lookup.script->faces[index >= 0 ? index : lookup.face];
        for (const LiveGrantedLine &granted : grantedLines) {
            for (const QString &name : granted.lines) {
                if (!grantor.svars.contains(name)) {
                    continue;
                }
                const rules::ReplacementSpec spec =
                    rules::cachedReplacementSpec(grantor, rules::ScriptAbility::parse(grantor.svars.value(name)));
                if (spec.kind != rules::ReplacementSpec::DamageBodyLine ||
                    !damageLineHits(library, spec.damageBody.filter, holder, holderPlayer->getPlayerId(), source,
                                    sourceControllerId, victim, victimCard, combat, amount, game->getActivePlayer(),
                                    game->getCombat())) {
                    continue;
                }
                if (!granted.certain) {
                    refuse(holder, QStringLiteral("%1's granted replacement may be lost to an ability-removing effect; "
                                                  "resolve it by hand")
                                       .arg(holder->getName()));
                    return out;
                }
                ++hits;
                out.holder = holder;
                out.holderController = holderPlayer;
                out.body = spec.damageBody;
                out.spec = spec;
                out.effectId = -1;
            }
        }
    }
    // S5b: a resolved Effect's DamageBodyLine, judged with the Effect's card as the line's holder and the held sets
    // it remembers read by its source / target selectors. Only the lines this slice reads: a remembered selector, or
    // a body that sends the damage to what the Effect remembers.
    for (const serverrules::EffectReplacementSource &entry : serverrules::effectReplacementSources(game, library)) {
        if (spent.contains(entry.effectId)) {
            continue; // a once-only Effect used up earlier in this resolve
        }
        for (int i = 0; i < entry.lines.size(); ++i) {
            const rules::ReplacementSpec spec = rules::cachedReplacementSpec(*entry.face, entry.lines[i]);
            const auto &[bySource, byTarget] = entry.needsRemembered[i];
            const bool inSlice =
                (spec.damageBody.api == rules::ReplacementSpec::DamageBody::Redirect &&
                 (bySource || byTarget ||
                  spec.damageBody.redirectTo == rules::ReplacementSpec::DamageBody::Remembered ||
                  // t8-627: a redirect to the Effect's card or its controller
                  spec.damageBody.redirectTo == rules::ReplacementSpec::DamageBody::Holder ||
                  spec.damageBody.redirectTo == rules::ReplacementSpec::DamageBody::Controller)) ||
                // t8-483: an Effect-held run chain the damage chain planner can run (Soul Echo's "remove an echo
                // counter instead") is planned like a permanent's, with the Effect's card as its source.
                (spec.damageBody.api == rules::ReplacementSpec::DamageBody::Chain && spec.bodySupported(*entry.face));
            // CR 614.9: a redirect to the Effect's own card has nowhere to send the damage once that permanent has
            // left the battlefield (Kjeldoran Royal Guard dies): the line is skipped and the damage is dealt normally.
            const bool holderGone = spec.damageBody.api == rules::ReplacementSpec::DamageBody::Redirect &&
                                    spec.damageBody.redirectTo == rules::ReplacementSpec::DamageBody::Holder &&
                                    (!entry.card || !entry.card->getZone() ||
                                     entry.card->getZone()->getName() != QLatin1String(ZoneNames::TABLE));
            if (spec.kind != rules::ReplacementSpec::DamageBodyLine || !inSlice || holderGone ||
                !heldSetsHold(entry, i, source, sourceControllerId, victimCard, victim) ||
                !damageLineHits(library, spec.damageBody.filter, entry.card, entry.controller->getPlayerId(), source,
                                sourceControllerId, victim, victimCard, combat, amount, game->getActivePlayer(),
                                game->getCombat(), entry.chosenColor, entry.chosenName)) {
                continue;
            }
            ++hits;
            out.holder = const_cast<Server_Card *>(entry.card);
            out.holderController = entry.controller;
            out.body = spec.damageBody;
            out.spec = spec;
            for (const Server_Card *card : entry.remembered) {
                out.rememberedCards.append(const_cast<Server_Card *>(card));
            }
            out.rememberedPlayers = entry.rememberedPlayers;
            out.effectId = entry.effectId;
            out.retiresEffect = i < entry.retiresEffect.size() && entry.retiresEffect[i];
        }
    }
    if (hits == 0) {
        return out;
    }
    const Server_Card *holder = out.holder;
    if (hits > 1) {
        refuse(nullptr, QStringLiteral("several permanents would replace this damage (%1 and another); "
                                       "the damaged player picks the order, so deal it by hand")
                            .arg(holder->getName()));
        return out;
    }
    if (out.body.prevention && damageCantBePrevented(game, library, source, sourceControllerId, combat, victimCard)) {
        if (victimCard) {
            // CR 615.12: damage that can't be prevented is dealt whatever a preventing line says. The rest of an
            // `AlwaysReplace$` run chain still happens (Weeping Angel's shuffle); another body has nothing to do.
            if (!(out.body.alwaysReplace && out.body.api == rules::ReplacementSpec::DamageBody::Chain && combat)) {
                out = {};
                return out;
            }
            // CR 616.1: another effect that changes this damage still needs the player's order, so the checks below
            // run for the chain too.
            out.dealsToo = true;
        } else {
            refuse(holder, QStringLiteral("%1 replaces this damage but it can't be prevented; deal it by hand")
                               .arg(holder->getName()));
            return out;
        }
    }
    // Other effects on the same damage are ordered by the damaged player (CR 616.1): only damage nothing else
    // would change gets the body, and then the body takes all of it.
    int stopped = 0;
    int shieldUsed = 0;
    const int shield = game->preventShieldOf(victim->getPlayerId(), victimCard ? victimCard->getId() : -1, source);
    if (effectPreventsDamage(game, library, source, sourceControllerId, victim, victimCard, amount, combat, nullptr) ||
        replacedDamageAmount(game, library, source, sourceControllerId, victim, victimCard, amount, combat, &stopped,
                             nullptr, nullptr, nullptr, shield, &shieldUsed) != amount ||
        stopped > 0 || shieldUsed > 0) {
        refuse(holder, QStringLiteral("%1 replaces this damage and another effect also changes it; "
                                      "the damaged player picks the order, so deal it by hand")
                           .arg(holder->getName()));
    }
    return out;
}
} // namespace effectsupport
