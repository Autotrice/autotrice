#include "server_combat.h"

#include "../server.h"
#include "../server_room.h"
#include "effect_handler.h"
#include "effect_support.h"
#include "effects/damage_counter_removal.h"
#include "effects/damage_planner.h"
#include "effects/library_ledger.h"
#include "effects/replacement_body.h"
#include "effects/resolve_arms.h"
#include "effects/token_replace.h"
#include "resolve_pause.h"
#include "server_card.h"
#include "server_card_effects.h"
#include "server_cardzone.h"
#include "server_combat_restrictions.h"
#include "server_counter.h"
#include "server_effect_statics.h"
#include "server_etb_counters.h"
#include "server_eval_cache.h"
#include "server_game.h"
#include "server_gap_recorder.h"
#include "server_granted_abilities.h"
#include "server_keyword_statics.h"
#include "server_lost_abilities.h"
#include "server_mutators.h"
#include "server_player.h"
#include "server_prompt.h"
#include "server_response_containers.h"
#include "server_rules_support.h"
#include "server_sba.h"
#include "server_trigger_offers.h"
#include "server_turn_hooks.h"
#include "undo_entries.h"

#include <QMap>
#include <QRegularExpression>
#include <algorithm>
#include <functional>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_deal_combat_damage.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_declare_blocker.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_designation.pb.h>
#include <libcockatrice/protocol/pb/event_combat_changed.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_closed.pb.h>
#include <libcockatrice/protocol/pb/response_combat_damage_plan.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_combat.pb.h>
#include <libcockatrice/rules/alt_cast_spec.h>
#include <libcockatrice/rules/block_count_grant.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/keyword_grant.h>
#include <libcockatrice/rules/link_builder.h>
#include <libcockatrice/rules/link_specs/combat_link_spec.h>
#include <libcockatrice/rules/replacement_spec.h>
#include <libcockatrice/rules/scoped_value.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/static_condition.h>
#include <libcockatrice/rules/valid_selector.h>
#include <libcockatrice/utility/counter_limits.h>
#include <libcockatrice/utility/zone_names.h>
#include <optional>

using effecthandlers::findLivePlayer;
using effecthandlers::nameOf;

namespace
{
thread_local bool keywordRemovalWalk = false;

/// Combat's own table lookup, unlike serverrules::tableCard: it skips conceded players (through findLivePlayer).
/// PHASING: it also leaves out phased-out permanents, which are treated as though they don't exist (CR 702.26b).
Server_Card *tableCard(Server_Game *game, int playerId, int cardId)
{
    Server_Player *player = findLivePlayer(game, playerId);
    Server_CardZone *table = player ? player->getZones().value(ZoneNames::TABLE) : nullptr;
    Server_Card *card = table ? table->getCard(cardId) : nullptr;
    return serverrules::onBattlefield(card) ? card : nullptr;
}

/// PHASING/UNDO: the physical card on the battlefield, even while phased out. Combat undo restores the attacking
/// flags of phased-out cards too, so these step-change checks walk tableCardsOf on purpose instead of the gate.
Server_Card *physicalTableCard(Server_Game *game, int playerId, int cardId)
{
    Server_Player *player = findLivePlayer(game, playerId);
    if (!player) {
        return nullptr;
    }
    for (Server_Card *card : serverrules::tableCardsOf(player)) {
        if (card->getId() == cardId) {
            return card;
        }
    }
    return nullptr;
}

/// CONT-REMOVE-KEYWORD: the keywords the battlefield's `Mode$ Continuous | RemoveKeyword$` statics take from @p card
/// now. A line whose selector can't be decided removes nothing, sets @p unknown and adds its keywords to @p mayRemove.
/// The selectors never read keywords (KeywordRemoval refuses those), so this walk can't loop back into
/// combatKeywordsOf.
struct RemovedKeyword
{
    QStringList keywords;
    quint64 timestamp = 0;
};

QList<RemovedKeyword> removedKeywordsOf(Server_Game *game,
                                        const rules::CardScriptLibrary &library,
                                        const Server_Card *card,
                                        bool &unknown,
                                        QStringList &mayRemove)
{
    QList<RemovedKeyword> removals;
    // factsOf may ask for this card's keywords while a selector is judged: a nested call answers nothing removed.
    if (keywordRemovalWalk || keywordWalkRead()) {
        return removals;
    }
    bool possible = hasAnyGrantedLines(game, GrantedLineKind::Statics); // 687b: an Animate buff's static can too
    // The walk below keeps nothing it reads (readingHalfway), so it only runs when some line, printed or granted, may
    // take a keyword away: with it a board of N permanents costs about N^3 (#4319).
    if (!possible) {
        if (serverrules::BoardEvalCache *cache = serverrules::activeEvalCache(game, library)) {
            serverrules::ensureStaticIndex(*cache);
            possible = cache->anyRemoveKeyword;
        } else {
            possible = serverrules::boardStaticMayCarry(game, library, QStringLiteral("RemoveKeyword"));
        }
    }
    if (!possible) {
        return removals;
    }
    const rules::ScopedValue<bool> removing(keywordRemovalWalk, true);
    ContinuousWalk walk(game, library, card);
    walk.forEach(
        [&](const ContinuousStatic &line) {
            if (!rules::CombatLinkSpec(*line.ability).hasRemoveKeyword()) {
                return;
            }
            const rules::KeywordRemoval removal = rules::KeywordRemoval::parse(*line.ability);
            if (!removal.supported()) {
                return; // a line the server can't read is manual: coverage names it
            }
            const rules::Match match = walk.affects(line, removal.affected);
            if (match == rules::Match::Unknown || (line.uncertain && match != rules::Match::No)) {
                unknown = true;
                mayRemove.append(removal.keywords);
            } else if (match == rules::Match::Yes) {
                removals.append({removal.keywords, line.timestamp});
            }
        },
        QStringLiteral("RemoveKeyword"));
    return removals;
}

/// The keywords @p buff grants now: its plain ones, plus the ones that count only on its controller's turn.
QStringList turnKeywordsOf(const Server_Game *game, const EndOfTurnBuff &buff)
{
    QStringList keywords = buff.addKeywords;
    if (game->getActivePlayer() == buff.targetPlayerId) {
        keywords.append(buff.controllerTurnKeywords);
    }
    return keywords;
}
} // namespace

bool keywordRemovalWalkActive()
{
    return keywordRemovalWalk;
}

QStringList combatKeywordsOf(const rules::CardScriptLibrary &library,
                             const Server_Card *card,
                             bool *unknown,
                             QStringList *uncertain)
{
    if (unknown) {
        *unknown = false;
    }
    if (uncertain) {
        uncertain->clear();
    }
    const Server_CardZone *zone = card->getZone();
    Server_Game *game = zone && zone->getPlayer() ? zone->getPlayer()->getGame() : nullptr;
    const bool canCache = !serverrules::readingHalfway() && !keywordWalkActive() && !abilityLossWalkActive() &&
                          !serverrules::isGrantingTypes();
    serverrules::BoardEvalCache *cache = (canCache && game) ? serverrules::activeEvalCache(game, library) : nullptr;
    const serverrules::FactsKey key = serverrules::factsKey(card);
    const serverrules::WalkReads reads;
    if (cache) {
        if (const auto *kept = cache->combatKeywords.find(key)) {
            if (unknown) {
                *unknown = kept->unknown;
            }
            if (uncertain) {
                *uncertain = kept->uncertain;
            }
            return kept->keywords;
        }
    }
    bool isUnknown = false;
    QStringList inDoubt;   // the keywords isUnknown is about
    QStringList neverHeld; // CantHaveKeyword$ of a buff: no doubt about these, whatever else depends on one
    const serverrules::KeepableRead keepable;
    auto storeAndReturn = [&](QStringList out) {
        // #4651: not keywords judged from greatestPower's board with a comparison left out
        if (cache && keepable.keep()) {
            cache->combatKeywords.insert(key, {out, isUnknown, inDoubt}, reads.bits());
        }
        if (unknown) {
            *unknown = isUnknown;
        }
        if (uncertain) {
            *uncertain = inDoubt;
        }
        return out;
    };
    const AbilityLoss loss = (game && game->getAutomateCardEffects() && zone->getName() == ZoneNames::TABLE)
                                 ? abilityLossOf(game, library, card)
                                 : AbilityLoss{};
    if (loss.kind == AbilityLossKind::Unknown) {
        isUnknown = true;
    }
    if (card->getFaceDown()) {
        if (loss.kind != AbilityLossKind::None) {
            return storeAndReturn({});
        }
        // KW-MORPH (CR 702.168a): a face-down Disguise permanent has ward {2}; nothing else of the face shows through.
        // CR 701.58a: a cloaked permanent has ward {2} too (#1986).
        if (zone && zone->getName() == ZoneNames::TABLE && card->isCloaked()) {
            return storeAndReturn({QStringLiteral("Ward:2")});
        }
        if (zone && zone->getName() == ZoneNames::TABLE) {
            if (const serverrules::FaceChoice chosen = serverrules::chooseFace(library, card); chosen.script) {
                for (const QString &line : chosen.script->faces[qMax(0, chosen.face)].keywords) {
                    if (rules::AltCastSpec::parse(line).kind == rules::AltCastSpec::Disguise) {
                        return storeAndReturn({QStringLiteral("Ward:2")});
                    }
                }
            }
        }
        return storeAndReturn({});
    }
    QStringList keywords;
    // Printed keywords are removed in layer 6 when a removal applies (or withheld as unknown).
    if (loss.kind == AbilityLossKind::None) {
        if (const rules::CardFace *swapped = serverrules::swappedTextBoxFaceOf(game, card)) {
            keywords = swapped->keywords; // EXCHANGE-TEXT-BOX: the exchanged text box's keywords
        } else if (const serverrules::FaceChoice chosen = serverrules::chooseFace(library, card); chosen.script) {
            keywords = chosen.script->faces[qMax(0, chosen.face)].keywords;
        }
    }
    if (game) {
        const int playerId = zone->getPlayer()->getPlayerId();
        // CR 613.7: the newest timestamp each granted keyword carries; a keyword absent here is printed.
        QHash<QString, quint64> grantTimestamps;
        const auto noteGrant = [&grantTimestamps](const QString &keyword, quint64 timestamp) {
            const auto it = grantTimestamps.find(keyword);
            if (it == grantTimestamps.end()) {
                grantTimestamps.insert(keyword, timestamp);
            } else if (timestamp > it.value()) {
                it.value() = timestamp;
            }
        };
        // Whether a removal stamped @p removalAt takes @p keyword. A printed keyword goes; a grant newer than the
        // removal stays; an equal or unknown (0) timestamp can't be ordered, so it goes but the answer is unknown.
        const auto removalTakes = [&grantTimestamps, &isUnknown, &inDoubt](const QString &keyword, quint64 removalAt) {
            const auto it = grantTimestamps.constFind(keyword);
            if (it == grantTimestamps.cend()) {
                return true;
            }
            const quint64 grantedAt = it.value();
            if (grantedAt == 0 || removalAt == 0 || grantedAt == removalAt) {
                isUnknown = true;
                inDoubt.append(keyword);
                return true;
            }
            return grantedAt < removalAt;
        };
        if (loss.kind == AbilityLossKind::None) {
            // Keywords granted until end of turn by Pump and PumpAll.
            for (const EndOfTurnBuff &buff : game->getEotBuffs()) {
                if ((buff.addKeywords.isEmpty() && buff.controllerTurnKeywords.isEmpty()) ||
                    buff.targetPlayerId != playerId || buff.targetCardId != card->getId()) {
                    continue;
                }
                for (const QString &granted : turnKeywordsOf(game, buff)) {
                    if (!keywords.contains(granted)) {
                        keywords.append(granted);
                    }
                    noteGrant(granted, buff.timestamp);
                }
            }
        } else {
            for (const EndOfTurnBuff &buff : game->getEotBuffs()) {
                if ((buff.addKeywords.isEmpty() && buff.controllerTurnKeywords.isEmpty()) ||
                    buff.targetPlayerId != playerId || buff.targetCardId != card->getId()) {
                    continue;
                }
                // A keyword granted by the same Animate line that removed the abilities is one effect: the removal
                // applies first, the grant after it.
                const GrantedSurvival survival = grantedSurvives(loss, buff.timestamp, buff.removeAllAbilities);
                if (survival == GrantedSurvival::Survives) {
                    for (const QString &granted : turnKeywordsOf(game, buff)) {
                        if (!keywords.contains(granted)) {
                            keywords.append(granted);
                        }
                        noteGrant(granted, buff.timestamp);
                    }
                } else if (survival == GrantedSurvival::Unknown) {
                    isUnknown = true;
                    inDoubt.append(turnKeywordsOf(game, buff));
                }
            }
        }
        // Keywords granted by continuous statics on the battlefield, read from the board on every call.
        if (game->getAutomateCardEffects() && zone->getName() == ZoneNames::TABLE) {
            const GrantedKeywords granted = grantedKeywordsOf(game, library, card);
            for (const QString &keyword : granted.keywords) {
                if (!keywords.contains(keyword)) {
                    keywords.append(keyword);
                }
                // A keyword with no Layer 6 timestamp (a copy's Layer 1 exception) acts like a printed one.
                if (const auto ts = granted.keywordTimestamps.constFind(keyword);
                    ts != granted.keywordTimestamps.cend()) {
                    noteGrant(keyword, ts.value());
                }
            }
            if (granted.unknown) {
                isUnknown = true;
                inDoubt.append(granted.uncertainKeywords);
            }
            QStringList mayRemove;
            const QList<RemovedKeyword> removals = removedKeywordsOf(game, library, card, isUnknown, mayRemove);
            for (const QString &lost : std::as_const(mayRemove)) {
                for (const QString &keyword : std::as_const(keywords)) {
                    if (rules::keywordRemovalMatches(lost, keyword)) {
                        inDoubt.append(keyword);
                    }
                }
            }
            for (const RemovedKeyword &removal : removals) {
                for (const QString &lost : removal.keywords) {
                    // CR 613.7: a newer keyword grant survives an older RemoveKeyword$ static.
                    keywords.removeIf([&](const QString &keyword) {
                        return rules::keywordRemovalMatches(lost, keyword) && removalTakes(keyword, removal.timestamp);
                    });
                }
            }
        }
        // API-SMALL-1: Debuff. Keywords lost until end of turn (or until a player's next turn) win over every grant
        // above.
        for (const EndOfTurnBuff &buff : game->getEotBuffs()) {
            if (!buff.removeKeywords.isEmpty() && buff.targetPlayerId == playerId &&
                buff.targetCardId == card->getId()) {
                for (const QString &lost : buff.removeKeywords) {
                    keywords.removeIf([&](const QString &keyword) {
                        return rules::keywordRemovalMatches(lost, keyword) && removalTakes(keyword, buff.timestamp);
                    });
                }
            }
            // CantHaveKeyword$: no grant of any age brings the keyword back.
            if (!buff.cantHaveKeywords.isEmpty() && buff.targetPlayerId == playerId &&
                buff.targetCardId == card->getId()) {
                neverHeld.append(buff.cantHaveKeywords);
                for (const QString &barred : buff.cantHaveKeywords) {
                    keywords.removeIf(
                        [&](const QString &keyword) { return rules::keywordRemovalMatches(barred, keyword); });
                }
            }
        }
    }
    // T8-848: a WitherDamage static (Everlasting Torment) makes every source deal wither damage.
    if (game && game->getAutomateCardEffects() && zone && zone->getName() == ZoneNames::TABLE &&
        !keywords.contains(QStringLiteral("Wither")) && serverrules::witherDamageActive(game, library)) {
        keywords.append(QStringLiteral("Wither"));
    }
    // ALTER-ATTRIBUTE: a suspected creature has menace (CR 701.60). Suspect carries no timestamp, so under removal
    // it is unknown rather than confident.
    if (card->isSuspected() && zone && zone->getName() == ZoneNames::TABLE) {
        if (loss.kind != AbilityLossKind::None) {
            isUnknown = true;
            inDoubt.append(QStringLiteral("Menace"));
        } else if (!keywords.contains(QStringLiteral("Menace"))) {
            keywords.append(QStringLiteral("Menace"));
        }
    }
    if (!inDoubt.isEmpty() && game && game->getAutomateCardEffects() && zone->getName() == ZoneNames::TABLE) {
        const auto clearNeverHeld = [&] {
            for (const QString &barred : std::as_const(neverHeld)) {
                inDoubt.removeIf([&](const QString &keyword) { return rules::keywordRemovalMatches(barred, keyword); });
            }
        };
        clearNeverHeld();
        // Sephara: with flying in doubt, so is the indestructible her static gives creatures with flying.
        addDependentKeywords(game, library, card, keywords, inDoubt);
        clearNeverHeld();
    }
    return storeAndReturn(std::move(keywords));
}

const CombatAttack *CombatState::findAttack(int attackerPlayerId, int attackerCardId) const
{
    for (const CombatAttack &attack : attacks) {
        if (attack.attackerPlayerId == attackerPlayerId && attack.attackerCardId == attackerCardId) {
            return &attack;
        }
    }
    return nullptr;
}

void CombatState::setAttack(const CombatAttack &attack)
{
    for (CombatAttack &existing : attacks) {
        if (existing.attackerPlayerId == attack.attackerPlayerId && existing.attackerCardId == attack.attackerCardId) {
            existing.defenderPlayerId = attack.defenderPlayerId;
            existing.defenderCardId = attack.defenderCardId;
            existing.declineBanding = attack.declineBanding;
            return;
        }
    }
    attacks.append(attack);
}

/// A band needs two members: a survivor whose bandmates are gone is no longer banded.
void CombatState::dropLoneBands()
{
    QMap<int, int> sizes;
    for (const CombatAttack &attack : attacks) {
        if (attack.bandId != 0) {
            ++sizes[attack.bandId];
        }
    }
    for (CombatAttack &attack : attacks) {
        if (attack.bandId != 0 && sizes.value(attack.bandId) < 2) {
            attack.bandId = 0;
        }
    }
}

void CombatState::setBands(const QList<int> &bandOf)
{
    for (int i = 0; i < attacks.size() && i < bandOf.size(); ++i) {
        attacks[i].bandId = bandOf[i];
    }
}

const CombatAttack *CombatState::findBlockedAttack(int blockerPlayerId, int blockerCardId) const
{
    for (const CombatAttack &attack : attacks) {
        if (attack.blockers.contains({blockerPlayerId, blockerCardId})) {
            return &attack;
        }
    }
    return nullptr;
}

int CombatState::blockedAttackCount(int blockerPlayerId, int blockerCardId) const
{
    int count = 0;
    QSet<int> bands;
    for (const CombatAttack &attack : attacks) {
        if (!attack.blockers.contains({blockerPlayerId, blockerCardId})) {
            continue;
        }
        if (attack.bandId != 0) {
            if (!bands.contains(attack.bandId)) {
                bands.insert(attack.bandId);
                ++count;
            }
        } else {
            ++count;
        }
    }
    return count;
}

int CombatState::blockedCreatureCount(int blockerPlayerId, int blockerCardId) const
{
    int count = 0;
    for (const CombatAttack &attack : attacks) {
        count += attack.blockers.contains({blockerPlayerId, blockerCardId}) ? 1 : 0;
    }
    return count;
}

bool CombatState::removeBlock(int attackerPlayerId, int attackerCardId, int blockerPlayerId, int blockerCardId)
{
    for (CombatAttack &attack : attacks) {
        if (attack.attackerPlayerId == attackerPlayerId && attack.attackerCardId == attackerCardId &&
            attack.blockers.removeAll({blockerPlayerId, blockerCardId}) > 0) {
            attack.declaredBlockers.removeAll({blockerPlayerId, blockerCardId});
            attack.blocked = !attack.blockers.isEmpty();
            forgetEffectOffers({attackerPlayerId, attackerCardId}, {blockerPlayerId, blockerCardId}, !attack.blocked);
            // BANDING (CR 702.22h): the blocker blocks the whole band, so taking the block back leaves every member.
            if (attack.bandId != 0) {
                const int band = attack.bandId;
                for (CombatAttack &mate : attacks) {
                    if (mate.bandId == band && mate.blockers.removeAll({blockerPlayerId, blockerCardId}) > 0) {
                        mate.declaredBlockers.removeAll({blockerPlayerId, blockerCardId});
                        mate.blocked = !mate.blockers.isEmpty();
                        forgetEffectOffers({mate.attackerPlayerId, mate.attackerCardId},
                                           {blockerPlayerId, blockerCardId}, !mate.blocked);
                    }
                }
            }
            return true;
        }
    }
    return false;
}

bool CombatState::setBlocker(int attackerPlayerId,
                             int attackerCardId,
                             int blockerPlayerId,
                             int blockerCardId,
                             bool keepOthers,
                             QList<BlockChange> *changes)
{
    const CombatAttack *target = findAttack(attackerPlayerId, attackerCardId);
    if (!target) {
        return false;
    }
    if (!keepOthers) {
        removeBlocker(blockerPlayerId, blockerCardId);
    }
    const QPair<int, int> blocker{blockerPlayerId, blockerCardId};
    const int bandId = target->bandId;
    for (CombatAttack &attack : attacks) {
        const bool named = attack.attackerPlayerId == attackerPlayerId && attack.attackerCardId == attackerCardId;
        // BANDING (CR 702.22h): a creature blocking a band member blocks every creature in the band.
        if (!named && (bandId == 0 || attack.bandId != bandId)) {
            continue;
        }
        if (attack.blockers.contains(blocker)) {
            continue;
        }
        const bool becomesBlocked = !attack.blocked;
        attack.blockers.append(blocker);
        if (named) {
            attack.declaredBlockers.append(blocker);
        }
        attack.blocked = true;
        if (changes) {
            changes->append(
                {attack.attackerPlayerId, attack.attackerCardId, blockerPlayerId, blockerCardId, becomesBlocked});
        }
    }
    return true;
}

bool CombatState::removeBlocker(int blockerPlayerId, int blockerCardId)
{
    bool changed = false;
    for (CombatAttack &attack : attacks) {
        if (attack.blockers.removeAll({blockerPlayerId, blockerCardId}) > 0) {
            changed = true;
            attack.declaredBlockers.removeAll({blockerPlayerId, blockerCardId});
            // A block taken back by its declaration leaves the attacker unblocked; one that left combat doesn't.
            attack.blocked = !attack.blockers.isEmpty();
            forgetEffectOffers({attack.attackerPlayerId, attack.attackerCardId}, {blockerPlayerId, blockerCardId},
                               !attack.blocked);
        }
    }
    return changed;
}

bool CombatState::removeAttack(int attackerPlayerId, int attackerCardId)
{
    for (int i = 0; i < attacks.size(); ++i) {
        if (attacks[i].attackerPlayerId == attackerPlayerId && attacks[i].attackerCardId == attackerCardId) {
            attacks.removeAt(i);
            tappedByDeclare_.remove({attackerPlayerId, attackerCardId});
            effectBlockedOffered_.remove({attackerPlayerId, attackerCardId});
            dropLoneBands();
            return true;
        }
    }
    return false;
}

bool CombatState::removeCard(int playerId, int cardId)
{
    bool changed = removeAttack(playerId, cardId);
    // An attack on a permanent that has left stays: the creature is still an attacking creature (CR 506.4c) and
    // assigns no combat damage (CR 510.1b). Its blockers stay recorded too.
    for (int i = attacks.size() - 1; i >= 0; --i) {
        CombatAttack &attack = attacks[i];
        if (attack.blockers.removeAll({playerId, cardId}) > 0) {
            changed = true;
        }
        if (attack.declaredBlockers.removeAll({playerId, cardId}) > 0) {
            changed = true;
        }
    }
    if (tappedByDeclare_.remove({playerId, cardId})) {
        changed = true;
    }
    dealtFirstStrike_.remove({playerId, cardId});
    for (int i = issues_.size() - 1; i >= 0; --i) {
        if (issues_[i].playerId == playerId && issues_[i].cardId == cardId) {
            issues_.removeAt(i);
            changed = true;
        }
    }
    return changed;
}

bool CombatState::removePlayer(int playerId)
{
    bool changed = false;
    for (int i = attacks.size() - 1; i >= 0; --i) {
        CombatAttack &attack = attacks[i];
        if (attack.attackerPlayerId == playerId || attack.defenderPlayerId == playerId) {
            attacks.removeAt(i);
            changed = true;
            continue;
        }
        for (int j = attack.blockers.size() - 1; j >= 0; --j) {
            if (attack.blockers[j].first == playerId) {
                attack.blockers.removeAt(j);
                changed = true;
            }
        }
        for (int j = attack.declaredBlockers.size() - 1; j >= 0; --j) {
            if (attack.declaredBlockers[j].first == playerId) {
                attack.declaredBlockers.removeAt(j);
                changed = true;
            }
        }
    }
    for (int i = issues_.size() - 1; i >= 0; --i) {
        if (issues_[i].playerId == playerId) {
            issues_.removeAt(i);
            changed = true;
        }
    }
    dropLoneBands();
    blockConfirmedBy_.remove(playerId);
    for (const auto &entry : QSet<QPair<int, int>>(tappedByDeclare_)) {
        if (entry.first == playerId) {
            tappedByDeclare_.remove(entry);
        }
    }
    for (const auto &entry : QSet<QPair<int, int>>(dealtFirstStrike_)) {
        if (entry.first == playerId) {
            dealtFirstStrike_.remove(entry);
        }
    }
    return changed;
}

bool CombatState::clear()
{
    const bool changed = isActive() || damageStep_ != 0 || !issues_.isEmpty();
    attacks.clear();
    attackersConfirmed_ = false;
    attackRequirementsAtConfirm_.clear();
    blockersConfirmed_ = false;
    blockConfirmedBy_.clear();
    damageStep_ = 0;
    dealtFirstStrike_.clear();
    tappedByDeclare_.clear();
    issues_.clear();
    attackOffers_.clear();
    blockOffers_.clear();
    effectBlockedOffered_.clear();
    effectBlockPairsOffered_.clear();
    putBlockingPairs_.clear();
    ninjutsuDefenders_.clear();
    return changed;
}

QSet<int> CombatState::defendingPlayers() const
{
    QSet<int> defenders;
    for (const CombatAttack &attack : attacks) {
        defenders.insert(attack.defenderPlayerId);
    }
    return defenders;
}

void CombatState::fillInfo(ServerInfo_Combat *info) const
{
    for (const CombatAttack &attack : attacks) {
        ServerInfo_Combat::Attack *out = info->add_attack();
        out->set_attacker_player_id(attack.attackerPlayerId);
        out->set_attacker_card_id(attack.attackerCardId);
        out->set_defender_player_id(attack.defenderPlayerId);
        out->set_defender_card_id(attack.defenderCardId);
        for (const auto &blocker : attack.blockers) {
            ServerInfo_Combat::Blocker *b = out->add_blocker();
            b->set_player_id(blocker.first);
            b->set_card_id(blocker.second);
        }
        out->set_blocked(attack.blocked);
    }
    for (const CombatIssue &issue : issues_) {
        ServerInfo_Combat::Issue *out = info->add_issue();
        out->set_player_id(issue.playerId);
        out->set_card_id(issue.cardId);
        out->set_reason(issue.reason.toStdString());
    }
    info->set_attackers_confirmed(attackersConfirmed_);
    info->set_blockers_confirmed(blockersConfirmed_);
    QList<int> confirmedBy = blockConfirmedBy_.values();
    std::sort(confirmedBy.begin(), confirmedBy.end());
    for (int playerId : confirmedBy) {
        info->add_blockers_confirmed_player_id(playerId);
    }
    info->set_damage_step(damageStep_);
}

namespace
{

/// Fills @p types with the card's current layer-4 type words (including copy mods, AddType$ statics, and Animate
/// buffs) and returns true, or returns false when they are unknown (a token without a script and without P/T).
bool typesOf(const rules::CardScriptLibrary &library, const Server_Card *card, QStringList &types)
{
    const rules::CardFacts facts = serverrules::factsOf(library, card, false);
    if (facts.typesKnown || !facts.types.isEmpty()) {
        types = facts.types;
        return true;
    }
    return false;
}

/// KW-COMBAT-DIVISION: the printed sentences (Butcher Orgg, Cunning Giant).
const QString kDivideAnyKeyword = QStringLiteral("You may assign CARDNAME's combat damage divided as you choose among "
                                                 "defending player and/or any number of creatures they control.");
const QString kUnblockedToCreatureKeyword = QStringLiteral("If CARDNAME is unblocked, you may have it assign its "
                                                           "combat damage to a creature defending player controls.");

/// The creatures @p player controls, in battlefield order; false when a permanent's types can't be read.
bool creaturesOf(const rules::CardScriptLibrary &library, Server_Player *player, QList<const Server_Card *> &out)
{
    for (const Server_Card *permanent : serverrules::permanentsOf(player)) {
        QStringList types;
        if (!typesOf(library, permanent, types)) {
            return false;
        }
        if (types.contains(QStringLiteral("Creature"))) {
            out.append(permanent);
        }
    }
    return true;
}

bool hasKeyword(const rules::CardScriptLibrary &library, const Server_Card *card, const QString &keyword)
{
    return combatKeywordsOf(library, card).contains(keyword);
}

/// ATTACK-VIGILANCE: whether a `Mode$ AttackVigilance` static covering @p card says attacking doesn't tap it this
/// combat ("if EFFECTSOURCE is untapped"). It does not grant vigilance: only the tap on attack is skipped.
bool attackDoesntTap(Server_Game *game, const rules::CardScriptLibrary &library, const Server_Card *card)
{
    if (!game->getAutomateCardEffects() || card->getFaceDown()) {
        return false;
    }
    bool noTap = false;
    ContinuousWalk walk(game, library, card);
    walk.forEach([&](const ContinuousStatic &line) {
        if (noTap || line.ability->api != QLatin1String("AttackVigilance")) {
            return;
        }
        const rules::ValidSelector affected =
            rules::ValidSelector::parse(rules::CombatLinkSpec(*line.ability).validCard());
        if (walk.affects(line, affected) != rules::Match::Yes) {
            return;
        }
        const rules::StaticCondition condition = rules::StaticCondition::parseParams(*line.ability);
        if (condition.conditional && walk.gate(line, condition) != rules::Match::Yes) {
            return;
        }
        noTap = true;
    });
    return noTap;
}

void setAttr(GameEventStorage &ges, Server_Player *player, int cardId, CardAttribute attribute, const char *value)
{
    player->setCardAttrHelper(ges, player->getPlayerId(), ZoneNames::TABLE, cardId, attribute, value);
}

/// Restores the bands @p before had: attacks whose old band still has at least two members in @p merged, after
/// @p mapKey maps their old keys to their current keys, get one fresh band id again. An undo that brings back one
/// member of a band therefore puts the whole band back together instead of restoring half of it.
void restoreBands(QList<CombatAttack> &merged,
                  const CombatState &before,
                  const std::function<QPair<int, int>(QPair<int, int>)> &mapKey)
{
    int maxBand = 0;
    for (const CombatAttack &attack : merged) {
        maxBand = qMax(maxBand, attack.bandId);
    }
    QMap<int, QList<int>> oldBands;
    for (const CombatAttack &old : before.getAttacks()) {
        if (old.bandId == 0) {
            continue;
        }
        const QPair<int, int> key = mapKey({old.attackerPlayerId, old.attackerCardId});
        for (int i = 0; i < merged.size(); ++i) {
            if (merged[i].attackerPlayerId == key.first && merged[i].attackerCardId == key.second) {
                QList<int> &indices = oldBands[old.bandId];
                if (!indices.contains(i)) {
                    indices.append(i);
                }
                break;
            }
        }
    }
    for (auto it = oldBands.cbegin(); it != oldBands.cend(); ++it) {
        if (it.value().size() >= 2) {
            const int id = ++maxBand;
            for (const int index : it.value()) {
                merged[index].bandId = id;
            }
        } else {
            for (const int index : it.value()) {
                if (merged[index].bandId == it.key()) {
                    merged[index].bandId = 0;
                }
            }
        }
    }
}

} // namespace

namespace combat
{

void sendChanged(Server_Game *game, GameEventStorage &ges)
{
    Event_CombatChanged event;
    game->getCombat().fillInfo(event.mutable_combat());
    ges.enqueueGameEvent(event, -1);
}

/// How many creatures @p card can block: one, plus what CanBlockAmount$ statics add; CanBlockAny$ is unlimited.
/// Not through combat keywords: two sources of "one additional creature" add up.
int blockCapacity(Server_Game *game, const rules::CardScriptLibrary &library, const Server_Card *card)
{
    int capacity = 1;
    if (!game->getAutomateCardEffects()) {
        return capacity;
    }
    const Server_CardZone *zone = card->getZone();
    Server_Player *controller = zone ? qobject_cast<Server_Player *>(zone->getPlayer()) : nullptr;
    // COMBAT-REQS: `CanBlockAny$ True` from a resolved Pump is an until-end-of-turn buff on this creature, read
    // like the static's grant above.
    const int controllerId = controller ? controller->getPlayerId() : -1;
    int buffExtra = 0;
    for (const EndOfTurnBuff &buff : game->getEotBuffs()) {
        if (buff.targetPlayerId != controllerId || buff.targetCardId != card->getId()) {
            continue;
        }
        if (buff.canBlockAny) {
            return std::numeric_limits<int>::max();
        }
        buffExtra += buff.canBlockExtra;
    }
    capacity += buffExtra;
    if (card->getFaceDown()) {
        return capacity; // a resolved effect reaches a face-down creature; its hidden lines and the statics are not
                         // read
    }
    std::optional<bool> typesMutable;
    ContinuousWalk walk(game, library, card);
    walk.forEach([&](const ContinuousStatic &line) {
        const rules::BlockCountGrant grant = rules::BlockCountGrant::parse(*line.ability, line.face->svars);
        if (!grant.supported() ||
            (grant.condition.conditional && walk.gate(line, grant.condition) != rules::Match::Yes) ||
            walk.affects(line, grant.affected) != rules::Match::Yes) {
            return;
        }
        if (grant.any) {
            capacity = std::numeric_limits<int>::max();
            return;
        }
        int extra = grant.extra;
        if (grant.extraExpr.isSupported()) {
            // `CanBlockAmount$ X`: a count of the board, read now.
            if (!controller) {
                return;
            }
            const QList<Server_Player *> players = serverrules::livePlayers(game);
            if (!typesMutable) {
                typesMutable = serverrules::anyTypeChangingStatic(players, library);
            }
            extra = grant.amount(serverrules::buildBoard(players, library, controller, line.source, *typesMutable));
            if (extra <= 0) {
                return;
            }
        }
        if (capacity <= std::numeric_limits<int>::max() - extra) {
            capacity += extra;
        }
    });
    return capacity;
}

/// Turns the attacking flag off on attackers whose attack was dropped from @p before, except those of
/// @p exceptPlayerId (who is leaving or whose card is leaving) and @p exceptCardId.
static void clearDroppedAttackers(Server_Game *game,
                                  GameEventStorage &ges,
                                  const QList<CombatAttack> &before,
                                  int exceptPlayerId,
                                  int exceptCardId)
{
    for (const CombatAttack &attack : before) {
        if (game->getCombat().findAttack(attack.attackerPlayerId, attack.attackerCardId) ||
            (attack.attackerPlayerId == exceptPlayerId &&
             (exceptCardId == -1 || attack.attackerCardId == exceptCardId))) {
            continue;
        }
        Server_Player *player = findLivePlayer(game, attack.attackerPlayerId);
        Server_CardZone *table = player ? player->getZones().value(ZoneNames::TABLE) : nullptr;
        const Server_Card *card = table ? table->getCard(attack.attackerCardId) : nullptr;
        if (card && card->getAttacking()) {
            setAttr(ges, player, attack.attackerCardId, AttrAttacking, "0");
        }
    }
}

void offerBlockTriggers(Server_Game *game,
                        const rules::CardScriptLibrary &library,
                        GameEventStorage &ges,
                        const QList<BlockChange> &changes);

/// Locks the blocks once every remaining defending player has confirmed theirs: the last unconfirmed defender
/// can drop out of combat (they left, or the attacks on them ended) without confirming.
static void lockBlocksIfAllConfirmed(Server_Game *game, GameEventStorage &ges)
{
    CombatState &state = game->getCombat();
    if (!state.getAttackersConfirmed() || state.getBlockersConfirmed() || state.getBlockConfirmedBy().isEmpty() ||
        !state.getBlockConfirmedBy().contains(state.defendingPlayers())) {
        return;
    }
    state.setBlockersConfirmed(true);
    // BLOCKED-THIS-TURN: the blocks are settled, so record them in the turn history (they outlive the combat).
    game->noteBlocksLocked(true);
    const rules::CardScriptLibrary *library = game->getRoom()->getServer()->getCardScriptLibrary();
    if (library) {
        offerBlockTriggers(game, *library, ges);
    }
}

QString enterAttacking(Server_Game *game,
                       GameEventStorage &ges,
                       Server_Player *owner,
                       Server_Card *token,
                       int defenderPlayerId,
                       int defenderCardId)
{
    Server_Player *defender = findLivePlayer(game, defenderPlayerId);
    if (!defender || defender == owner) {
        return {};
    }
    QString name = QString::fromStdString(defender->getUserInfo()->name());
    if (defenderCardId != -1) {
        Server_CardZone *defenderTable = defender->getZones().value(ZoneNames::TABLE);
        const Server_Card *target = defenderTable ? defenderTable->getCard(defenderCardId) : nullptr;
        if (!target) {
            // The chosen permanent is gone: the creature still enters, but it isn't attacking anything (CR 508.4a).
            return {};
        }
        name = target->getName();
    }
    CombatAttack attack;
    attack.attackerPlayerId = owner->getPlayerId();
    attack.attackerCardId = token->getId();
    attack.defenderPlayerId = defenderPlayerId;
    attack.defenderCardId = defenderCardId;
    attack.enteredAttacking = true;
    game->getCombat().setAttack(attack);
    if (!token->getAttacking()) {
        setAttr(ges, owner, token->getId(), AttrAttacking, "1");
    }
    sendChanged(game, ges);
    return name;
}

void cardLeft(Server_Game *game, GameEventStorage &ges, int playerId, int cardId, bool asAttackerOnly)
{
    CombatState &state = game->getCombat();
    const QList<CombatAttack> before = state.getAttacks();
    const bool changed = asAttackerOnly ? state.removeAttack(playerId, cardId) : state.removeCard(playerId, cardId);
    if (changed) {
        if (!asAttackerOnly) {
            clearDroppedAttackers(game, ges, before, playerId, cardId);
        }
        lockBlocksIfAllConfirmed(game, ges);
        sendChanged(game, ges);
    }
}

void playerLeft(Server_Game *game, GameEventStorage &ges, int playerId)
{
    const QList<CombatAttack> before = game->getCombat().getAttacks();
    if (game->getCombat().removePlayer(playerId)) {
        clearDroppedAttackers(game, ges, before, playerId, -1);
        lockBlocksIfAllConfirmed(game, ges);
        sendChanged(game, ges);
    }
}

bool removeFromCombat(Server_Game *game, GameEventStorage &ges, int playerId, int cardId, bool unblockSoleBlocked)
{
    CombatState &state = game->getCombat();
    const QList<CombatAttack> before = state.getAttacks();
    const QPair<int, int> key(playerId, cardId);
    QList<CombatAttack> after;
    bool changed = false;
    for (CombatAttack attack : before) {
        if (attack.attackerPlayerId == playerId && attack.attackerCardId == cardId) {
            changed = true;
            continue;
        }
        if (attack.blockers.contains(key)) {
            changed = true;
            const bool sole = attack.blockers.size() == 1;
            attack.blockers.removeAll(key);
            attack.declaredBlockers.removeAll(key);
            if (sole && unblockSoleBlocked) {
                attack.blocked = false;
            }
            state.forgetEffectOffers({attack.attackerPlayerId, attack.attackerCardId}, key, !attack.blocked);
        }
        after.append(attack);
    }
    QList<CombatIssue> issues;
    for (const CombatIssue &issue : state.getIssues()) {
        if (issue.playerId == playerId && issue.cardId == cardId) {
            changed = true;
        } else {
            issues.append(issue);
        }
    }
    if (!changed) {
        return false;
    }
    state.setAttacks(after);
    state.dropLoneBands();
    state.setIssues(issues);
    clearDroppedAttackers(game, ges, before, -1, -1);
    // A static that reads "attacking" no longer applies to the dropped attacker.
    game->recomputeStatics(ges);
    lockBlocksIfAllConfirmed(game, ges);
    sendChanged(game, ges);
    return true;
}

void reset(Server_Game *game, GameEventStorage &ges)
{
    CombatState &state = game->getCombat();
    // A must-attack advisory can stand with no attacker declared; it goes with the combat steps too.
    const bool active = state.isActive() || !state.getIssues().isEmpty();
    if (active) {
        state.clear();
    }
    // Every attacking flag on every battlefield goes, declared or set by hand (also in a combat played only by hand,
    // with nothing on record): a flag that outlives its combat would carry into later turns.
    for (Server_AbstractPlayer *each : game->getPlayers()) {
        auto *player = qobject_cast<Server_Player *>(each);
        if (!player || player->getConceded()) {
            continue;
        }
        // Clearing the attacking flag is protocol-ish cleanup: a phased-out permanent keeps its physical state too.
        for (const Server_Card *card : serverrules::tableCardsOf(player)) {
            if (card->getAttacking()) {
                setAttr(ges, player, card->getId(), AttrAttacking, "0");
            }
        }
    }
    // CR 506.4 / 511.3: statics that read "attacking" stop applying once combat ends.
    game->recomputeStatics(ges);
    if (active) {
        sendChanged(game, ges);
    }
}

void discard(Server_Game *game)
{
    game->getCombat().clear();
}

static void refreshIssues(Server_Game *game, const rules::CardScriptLibrary &library);

/// BANDING (CR 702.22): forms the bands among the declared attackers. Attackers of one player on one defender that
/// have Banding band together unless their controller declined to band them; a creature with
/// `Bands with other:<Quality>` that has that quality itself bands with the first other attacker of that quality,
/// without merging with a Banding band. Creatures put onto the battlefield attacking never join a band (CR 508.4).
/// Which non-banding creature joins a band is not a choice the declaration carries, so only the quality a "bands
/// with other" names brings one in.
static void formBands(Server_Game *game, const rules::CardScriptLibrary &library)
{
    // Only reads until setBands, the last statement.
    const serverrules::BoardEvalScope evalScope(game, library);
    CombatState &state = game->getCombat();
    const QList<CombatAttack> &attacks = state.getAttacks();
    const int n = attacks.size();
    QList<QStringList> keywords;
    QList<bool> eligible;
    for (const CombatAttack &attack : attacks) {
        const Server_Card *card = tableCard(game, attack.attackerPlayerId, attack.attackerCardId);
        const bool canBand = card && !attack.enteredAttacking && !attack.declineBanding;
        keywords.append(canBand ? combatKeywordsOf(library, card) : QStringList());
        eligible.append(canBand);
    }
    const auto sameGroup = [&](int a, int b) {
        return attacks[a].attackerPlayerId == attacks[b].attackerPlayerId &&
               attacks[a].defenderPlayerId == attacks[b].defenderPlayerId &&
               attacks[a].defenderCardId == attacks[b].defenderCardId;
    };
    QList<int> bandOf(n, 0);
    int nextBand = 1;
    // Banding creatures of one group band together.
    for (int i = 0; i < n; ++i) {
        if (!eligible[i] || bandOf[i] != 0 || !keywords[i].contains(QStringLiteral("Banding"))) {
            continue;
        }
        QList<int> members{i};
        for (int j = i + 1; j < n; ++j) {
            if (eligible[j] && bandOf[j] == 0 && sameGroup(i, j) && keywords[j].contains(QStringLiteral("Banding"))) {
                members.append(j);
            }
        }
        if (members.size() > 1) {
            for (const int m : members) {
                bandOf[m] = nextBand;
            }
            ++nextBand;
        }
    }
    // `Bands with other:<Selector>:<text>`: the creature must have the quality itself, and bands with the other
    // attackers of that quality (a Forge selector such as `Creature.Legendary`, or a bare type such as `Knight`).
    // A band formed this way never merges with a Banding band: already-banded attackers stay out of it.
    for (int i = 0; i < n; ++i) {
        if (!eligible[i] || bandOf[i] != 0) {
            continue;
        }
        QString quality;
        for (const QString &kw : keywords[i]) {
            if (kw.startsWith(QLatin1String("Bands with other:"))) {
                quality = kw.section(QLatin1Char(':'), 1, 1).trimmed();
            }
        }
        if (quality.isEmpty()) {
            continue;
        }
        const rules::ValidSelector selector = rules::keywordQualitySelector(quality);
        if (!selector.isSupported()) {
            continue;
        }
        const Server_Card *self = tableCard(game, attacks[i].attackerPlayerId, attacks[i].attackerCardId);
        if (!self || selector.matches(serverrules::factsOf(library, self, false)) != rules::Match::Yes) {
            continue;
        }
        QList<int> partners;
        for (int j = 0; j < n; ++j) {
            if (j == i || !eligible[j] || bandOf[j] != 0 || !sameGroup(i, j)) {
                continue;
            }
            const Server_Card *other = tableCard(game, attacks[j].attackerPlayerId, attacks[j].attackerCardId);
            if (other && selector.matches(serverrules::factsOf(library, other, false)) == rules::Match::Yes) {
                partners.append(j);
            }
        }
        if (partners.isEmpty()) {
            continue;
        }
        const int target = nextBand++;
        bandOf[i] = target;
        for (const int j : partners) {
            bandOf[j] = target;
        }
    }
    state.setBands(bandOf);
}

QString declareAttacker(Server_Game *game,
                        Server_Player *player,
                        const rules::CardScriptLibrary &library,
                        const Command_DeclareAttacker &cmd,
                        GameEventStorage &ges,
                        QString &cardName)
{
    // The checks below only read, so they share one scope. It has to end before anything changes: the attack being
    // removed or declared, the attacking flag and the attack memory (recomputeStatics opens its own).
    std::optional<serverrules::BoardEvalScope> checksScope;
    checksScope.emplace(game, library);
    CombatState &state = game->getCombat();
    const int callerId = player->getPlayerId();
    // The creature is normally the caller's; a DeclaresAttackers static lets another player declare for the active
    // player (whose card ids are the ones the command names).
    Server_Player *owner = player;
    const int activePlayer = game->getActivePlayer();
    if (callerId != activePlayer && declarationController(game, library, activePlayer, true) == callerId) {
        if (Server_Player *active = findLivePlayer(game, activePlayer)) {
            owner = active;
        }
    }
    Server_CardZone *table = owner->getZones().value(ZoneNames::TABLE);
    Server_Card *card = table ? table->getCard(cmd.card_id()) : nullptr;
    if (!serverrules::onBattlefield(card)) {
        return QStringLiteral("that creature is not on your battlefield");
    }
    const int playerId = owner->getPlayerId();
    cardName = serverrules::publicIdentityOf(card).name;
    const QString name = nameOf(card);
    if (state.getAttackersConfirmed()) {
        return QStringLiteral("the attackers are confirmed; unconfirm them to change the declaration");
    }
    if (!cmd.force() && !cmd.remove() && declarationController(game, library, playerId, true) != callerId) {
        return QStringLiteral("another player declares attackers for %1").arg(name);
    }

    if (cmd.remove()) {
        checksScope.reset();
        for (const CombatAttack &existing : state.getAttacks()) {
            if (existing.attackerPlayerId == playerId && existing.attackerCardId == card->getId()) {
                // ATTACKED-BY-SOURCE: undeclaring stands down the "already attacked" memory for this toggle.
                game->noteAttackedPlayer({card->getSerial(), card->getZoneChanges()}, existing.defenderPlayerId, false,
                                         playerId);
                break;
            }
        }
        const bool declared = state.removeAttack(playerId, card->getId());
        if (card->getAttacking()) {
            setAttr(ges, owner, card->getId(), AttrAttacking, "0");
        }
        if (declared) {
            formBands(game, library);
            game->recomputeStatics(ges);
            refreshIssues(game, library);
            sendChanged(game, ges);
        }
        return {};
    }

    if (!cmd.force()) {
        if (game->getActivePlayer() != playerId) {
            return QStringLiteral("only the active player declares attackers");
        }
        if (game->getActivePhase() != DECLARE_ATTACKERS_PHASE) {
            return QStringLiteral("attackers are declared in the declare attackers step");
        }
        if (card->getTapped()) {
            return QStringLiteral("%1 is tapped").arg(name);
        }
        QStringList types;
        if (typesOf(library, card, types) && !types.contains(QStringLiteral("Creature"))) {
            return QStringLiteral("%1 is not a creature").arg(name);
        }
        if (hasKeyword(library, card, QStringLiteral("Defender")) &&
            !combatIgnoresDefender(game, library, card, playerId,
                                   cmd.defender_card_id() < 0 ? cmd.defender_player_id() : -1)) {
            return QStringLiteral("%1 has defender").arg(name);
        }
    }

    // The state can only hold a real defender, so these hold even when forced.
    Server_Player *defender = findLivePlayer(game, cmd.defender_player_id());
    if (!defender || defender == owner) {
        return QStringLiteral("choose a player who is still in the game and isn't you to attack");
    }
    if (cmd.defender_card_id() != -1) {
        Server_CardZone *defenderTable = defender->getZones().value(ZoneNames::TABLE);
        const Server_Card *target = defenderTable ? defenderTable->getCard(cmd.defender_card_id()) : nullptr;
        if (!serverrules::onBattlefield(target)) {
            return QStringLiteral("the attacked permanent is not on that player's battlefield");
        }
        if (!cmd.force()) {
            QStringList types;
            if (!typesOf(library, target, types)) {
                return QStringLiteral("can't tell whether %1 is a planeswalker or a battle").arg(nameOf(target));
            }
            if (!types.contains(QStringLiteral("Planeswalker")) && !types.contains(QStringLiteral("Battle"))) {
                return QStringLiteral("%1 is not a planeswalker or a battle").arg(nameOf(target));
            }
        }
    }

    checksScope.reset(); // the checks are done: from here on the combat and the card change
    for (const CombatAttack &existing : state.getAttacks()) {
        // ATTACKED-BY-SOURCE: setAttack() replaces this attacker's entry, so stand down the old defender first.
        // Clicking the same defender again, or retargeting to another permanent of the same player, must not
        // count as a second attack: FirstAttack$ would then never offer for this attacker again this turn.
        if (existing.attackerPlayerId == playerId && existing.attackerCardId == card->getId()) {
            game->noteAttackedPlayer({card->getSerial(), card->getZoneChanges()}, existing.defenderPlayerId, false,
                                     playerId);
            break;
        }
    }

    CombatAttack attack;
    attack.attackerPlayerId = playerId;
    attack.attackerCardId = card->getId();
    attack.defenderPlayerId = defender->getPlayerId();
    attack.defenderCardId = cmd.defender_card_id();
    attack.declineBanding = cmd.no_band();
    state.setAttack(attack);
    // ATTACKED-BY-SOURCE: remember so a later `Target$ Player.attackedBySourceThisTurn` static can see it.
    game->noteAttackedPlayer({card->getSerial(), card->getZoneChanges()}, defender->getPlayerId(), true, playerId,
                             attack.defenderCardId < 0);
    if (!card->getAttacking()) {
        setAttr(ges, owner, card->getId(), AttrAttacking, "1");
    }
    formBands(game, library);
    // A static that reads who the creature attacks (`Creature.attacking ChosenPlayer`) follows the declaration.
    game->recomputeStatics(ges);
    refreshIssues(game, library);
    sendChanged(game, ges);
    return {};
}

static bool hasBlockers(const CombatState &state)
{
    for (const CombatAttack &attack : state.getAttacks()) {
        if (!attack.blockers.isEmpty()) {
            return true;
        }
    }
    return false;
}

/// Recomputes what combat can't check: evasion on attackers (other than flying and menace) and
/// can't-attack / can't-block statics anywhere on the battlefield. Informational only.
static void refreshIssues(Server_Game *game, const rules::CardScriptLibrary &library)
{
    // Every caller has made its changes by now, and this only reads until setIssues, the last statement.
    const serverrules::BoardEvalScope evalScope(game, library);
    static const QStringList evasion = {QStringLiteral("Shadow"),         QStringLiteral("Horsemanship"),
                                        QStringLiteral("Fear"),           QStringLiteral("Intimidate"),
                                        QStringLiteral("Skulk"),          QStringLiteral("Landwalk"),
                                        QStringLiteral("CantBeBlockedBy")};
    // Only these words are judged against forced blocks (ILLEGAL-BLOCKS); CantBeBlockedBy stays advisory.
    static const QStringList judged = {QStringLiteral("Shadow"), QStringLiteral("Landwalk"),
                                       QStringLiteral("Fear"),   QStringLiteral("Intimidate"),
                                       QStringLiteral("Skulk"),  QStringLiteral("Horsemanship")};
    CombatState &state = game->getCombat();
    QList<CombatIssue> issues;
    for (const CombatAttack &attack : state.getAttacks()) {
        Server_Player *owner = findLivePlayer(game, attack.attackerPlayerId);
        Server_CardZone *table = owner ? owner->getZones().value(ZoneNames::TABLE) : nullptr;
        const Server_Card *card = table ? table->getCard(attack.attackerCardId) : nullptr;
        if (!card) {
            continue;
        }
        bool keywordsUnknown = false;
        const QStringList keywords = combatKeywordsOf(library, card, &keywordsUnknown);
        // CR 302.6: a creature can't attack while summoning sick unless it has haste. Advisory: the client warns
        // and the one-time refusal is its own, so a rule the server can't read ("may attack as though it had haste")
        // stays playable.
        if (card->getSummoningSick() && !keywordsUnknown && !keywords.contains(QStringLiteral("Haste")) &&
            !combatAttacksAsThoughHaste(game, library, card, attack.attackerPlayerId, attack.defenderPlayerId,
                                        attack.defenderCardId)) {
            issues.append({attack.attackerPlayerId, attack.attackerCardId,
                           QStringLiteral("%1 is summoning sick and has no haste; it can't attack").arg(nameOf(card))});
        }
        for (const QString &keyword : keywords) {
            for (const QString &word : evasion) {
                if (keyword == word || keyword.startsWith(word + QLatin1Char(':')) ||
                    keyword.startsWith(word + QLatin1Char(' '))) {
                    if (word == QLatin1String("Landwalk") && landwalkIgnored(game, library, keyword)) {
                        break; // IgnoreLandWalk: blockable as though it didn't have the landwalk
                    }
                    if (judged.contains(word) && !keywordsUnknown) {
                        // ILLEGAL-BLOCKS: judged by declareBlocker; only a block that is (or may be) illegal is listed.
                        QString illegal;
                        bool uncertain = false;
                        for (const auto &[blockerPlayerId, blockerCardId] : attack.blockers) {
                            Server_Player *blockerOwner = findLivePlayer(game, blockerPlayerId);
                            Server_CardZone *blockerTable =
                                blockerOwner ? blockerOwner->getZones().value(ZoneNames::TABLE) : nullptr;
                            const Server_Card *blocker = blockerTable ? blockerTable->getCard(blockerCardId) : nullptr;
                            const BlockVerdict verdict =
                                blocker ? blockVerdict(game, library, attack, card, blocker) : BlockVerdict();
                            uncertain = uncertain || (blocker && verdict.kind == BlockVerdict::Unknown);
                            if (verdict.kind == BlockVerdict::Illegal && illegal.isEmpty()) {
                                illegal = verdict.reason;
                            }
                        }
                        if (!illegal.isEmpty()) {
                            issues.append({attack.attackerPlayerId, attack.attackerCardId,
                                           QStringLiteral("%1 has %2 and a block that can't be made was forced: %3")
                                               .arg(nameOf(card), keyword, illegal)});
                            break;
                        }
                        if (!uncertain) {
                            break;
                        }
                    }
                    issues.append({attack.attackerPlayerId, attack.attackerCardId,
                                   QStringLiteral("%1 has %2; whether it can be blocked is not checked")
                                       .arg(nameOf(card), keyword)});
                    break;
                }
            }
        }
    }
    if (!state.getAttacks().isEmpty() || game->getActivePhase() == DECLARE_ATTACKERS_PHASE) {
        // (With no attackers declared in the declare attackers step, a must-attack static can still be unmet.)
        // Restriction statics, conditional ones as manual, and the unknown-keyword flag, from the board now.
        issues.append(combatRestrictionIssues(game, library, state.getAttacks(), hasBlockers(state)));
    }
    state.setIssues(issues);
}

void attackStepBegan(Server_Game *game, GameEventStorage &ges)
{
    const rules::CardScriptLibrary *library = game->getRoom()->getServer()->getCardScriptLibrary();
    if (!game->getAutomateCardEffects() || !library) {
        return;
    }
    refreshIssues(game, *library);
    if (!game->getCombat().getIssues().isEmpty()) {
        sendChanged(game, ges);
    }
}

QString attackRequirementWarning(Server_Game *game,
                                 const rules::CardScriptLibrary &library,
                                 int fromPhase,
                                 int toPhase,
                                 bool leavingTurn)
{
    if (!game || !game->getAutomateCardEffects() || game->getActivePlayer() < 0) {
        return {};
    }
    // The declare attackers step is the one chance to satisfy these requirements (CR 508.1d): warn when it would be
    // passed (a step past it) or when the turn would end before it.
    const bool passesDeclareAttackers =
        fromPhase <= DECLARE_ATTACKERS_PHASE && (leavingTurn || toPhase > DECLARE_ATTACKERS_PHASE);
    if (!passesDeclareAttackers) {
        return {};
    }
    // A combat that this move skips (Stonehorn Dignitary and kin) asks for no attack.
    const int targetPhase = leavingTurn ? Server_Game::END_PHASE + 1 : toPhase;
    if (targetPhase > fromPhase) {
        QList<phasetrack::Skip> view;
        for (const PhaseSkipState &skip : game->phaseSkipsSnapshot()) {
            const bool applies = skip.live && skip.playerId == game->getActivePlayer();
            view.append({applies ? skip.phaseMask : 0u, skip.span});
        }
        const phasetrack::SkipMatch match = phasetrack::matchSkip(view, fromPhase, targetPhase);
        if (match.index != -1 && match.runStart <= DECLARE_ATTACKERS_PHASE && match.runEnd >= DECLARE_ATTACKERS_PHASE) {
            return {};
        }
    }
    const int activePlayer = game->getActivePlayer();
    // The command arrives outside a recompute scope; the requirement check reads the same cached board facts as a
    // recompute, so keep it in one scope instead of walking the board afresh for every fact.
    const serverrules::BoardEvalScope evalScope(game, library);
    QStringList reasons;
    for (const CombatIssue &issue : attackRequirementIssues(game, library, game->getCombat().getAttacks())) {
        if (issue.playerId == activePlayer && !issue.reason.isEmpty() && !reasons.contains(issue.reason)) {
            reasons.append(issue.reason);
        }
    }
    return reasons.join(QStringLiteral("; "));
}

void offerBlockTriggers(Server_Game *game,
                        const rules::CardScriptLibrary &library,
                        GameEventStorage &ges,
                        const QList<BlockChange> &changes,
                        QList<QPair<int, int>> *offered);
static void withdrawBlockOffers(Server_Game *game, GameEventStorage &ges);

static QString confirmBlockers(Server_Game *game,
                               Server_Player *player,
                               const rules::CardScriptLibrary &library,
                               const Command_ConfirmCombat &cmd,
                               GameEventStorage &ges)
{
    CombatState &state = game->getCombat();
    const int callerId = player->getPlayerId();
    // Normally each defender confirms their own blocks; a DeclaresBlockers static lets another player do it for them.
    QList<int> forPlayers;
    for (const CombatAttack &attack : state.getAttacks()) {
        const int defenderId = attack.defenderPlayerId;
        if (declarationController(game, library, defenderId, false) == callerId && !forPlayers.contains(defenderId)) {
            forPlayers.append(defenderId);
        }
    }
    if (forPlayers.isEmpty()) {
        return QStringLiteral("only a player who is being attacked confirms the blockers");
    }
    if (cmd.unconfirm()) {
        forPlayers.removeIf([&](int id) { return !state.getBlockConfirmedBy().contains(id); });
        if (forPlayers.isEmpty()) {
            return QStringLiteral("your blockers are not confirmed");
        }
        if (state.getDamageStep() != 0) {
            return QStringLiteral("damage was already dealt; the blockers can't be unconfirmed");
        }
        if (state.getBlockersConfirmed()) {
            // Blocks are open again, so the block triggers offered when they locked are taken back, and so is the
            // turn history's record of them (a re-lock records them again).
            withdrawBlockOffers(game, ges);
            game->noteBlocksLocked(false);
            state.setBlockersConfirmed(false);
        }
        for (const int id : forPlayers) {
            state.setBlockConfirmedBy(id, false);
        }
        sendChanged(game, ges);
        return {};
    }
    forPlayers.removeIf([&](int id) { return state.getBlockConfirmedBy().contains(id); });
    if (forPlayers.isEmpty()) {
        return QStringLiteral("your blockers are already confirmed");
    }
    if (!state.getAttackersConfirmed()) {
        return QStringLiteral("confirm the attackers first");
    }
    if (game->getActivePhase() != DECLARE_BLOCKERS_PHASE) {
        return QStringLiteral("blockers are confirmed in the declare blockers step");
    }
    if (!cmd.force()) {
        // Each defender answers for the attacks on them; the others check their own when they confirm.
        for (const CombatAttack &attack : state.getAttacks()) {
            if (!forPlayers.contains(attack.defenderPlayerId)) {
                continue;
            }
            Server_Player *owner = findLivePlayer(game, attack.attackerPlayerId);
            Server_CardZone *table = owner ? owner->getZones().value(ZoneNames::TABLE) : nullptr;
            const Server_Card *card = table ? table->getCard(attack.attackerCardId) : nullptr;
            if (!card || attack.blockers.size() != 1 || !hasKeyword(library, card, QStringLiteral("Menace"))) {
                continue;
            }
            // CR 702.22h: the blocker is judged against the member of the band it was declared on. Blocking a
            // non-menace member with one creature is legal, even though the block is copied to a menace bandmate.
            const QPair<int, int> blocker = attack.blockers.first();
            bool blockedLegalMember = false;
            if (attack.bandId != 0) {
                for (const CombatAttack &mate : state.getAttacks()) {
                    if (mate.bandId != attack.bandId || !mate.declaredBlockers.contains(blocker)) {
                        continue;
                    }
                    Server_Player *mateOwner = findLivePlayer(game, mate.attackerPlayerId);
                    Server_CardZone *mateTable = mateOwner ? mateOwner->getZones().value(ZoneNames::TABLE) : nullptr;
                    const Server_Card *mateCard = mateTable ? mateTable->getCard(mate.attackerCardId) : nullptr;
                    if (mateCard && !hasKeyword(library, mateCard, QStringLiteral("Menace"))) {
                        blockedLegalMember = true;
                        break;
                    }
                }
            }
            if (!blockedLegalMember) {
                return QStringLiteral("%1 has menace and needs at least two blockers").arg(nameOf(card));
            }
        }
    }
    for (const int id : forPlayers) {
        state.setBlockConfirmedBy(id, true);
    }
    if (state.getBlockConfirmedBy().contains(state.defendingPlayers())) {
        // The last defending player confirmed: blocks are locked for everyone.
        state.setBlockersConfirmed(true);
        // BLOCKED-THIS-TURN: the blocks are settled, so record them in the turn history.
        game->noteBlocksLocked(true);
        offerBlockTriggers(game, library, ges);
    }
    refreshIssues(game, library);
    sendChanged(game, ges);
    return {};
}

QString declareBlocker(Server_Game *game,
                       Server_Player *player,
                       const rules::CardScriptLibrary &library,
                       const Command_DeclareBlocker &cmd,
                       GameEventStorage &ges,
                       QString &cardName)
{
    // As in declareAttacker: one scope for the checks, ended before a block is removed or set.
    std::optional<serverrules::BoardEvalScope> checksScope;
    checksScope.emplace(game, library);
    CombatState &state = game->getCombat();
    const int callerId = player->getPlayerId();
    const CombatAttack *attack = state.findAttack(cmd.attacker_player_id(), cmd.attacker_card_id());
    // The blocking creature is normally the caller's; a DeclaresBlockers static lets another player declare for
    // the defending player, and the attack names whose creature it must be.
    Server_Player *owner = player;
    if (attack && attack->defenderPlayerId != callerId &&
        declarationController(game, library, attack->defenderPlayerId, false) == callerId) {
        if (Server_Player *defender = findLivePlayer(game, attack->defenderPlayerId)) {
            owner = defender;
        }
    }
    Server_CardZone *table = owner->getZones().value(ZoneNames::TABLE);
    Server_Card *card = table ? table->getCard(cmd.card_id()) : nullptr;
    if (!serverrules::onBattlefield(card)) {
        return QStringLiteral("that creature is not on your battlefield");
    }
    const int playerId = owner->getPlayerId();
    cardName = serverrules::publicIdentityOf(card).name;
    const QString name = nameOf(card);
    if (state.getBlockersConfirmed() || state.getBlockConfirmedBy().contains(playerId)) {
        return QStringLiteral("your blockers are confirmed; unconfirm them to change the declaration");
    }
    if (!cmd.force() && !cmd.remove() && declarationController(game, library, playerId, false) != callerId) {
        return QStringLiteral("another player declares blockers for %1").arg(name);
    }

    if (cmd.remove()) {
        checksScope.reset();
        // Naming one of several blocked attackers takes back that block only.
        if (state.removeBlock(cmd.attacker_player_id(), cmd.attacker_card_id(), playerId, card->getId()) ||
            state.removeBlocker(playerId, card->getId())) {
            refreshIssues(game, library);
            sendChanged(game, ges);
        }
        return {};
    }

    if (!attack) {
        return QStringLiteral("that creature is not attacking");
    }
    if (attack->attackerPlayerId == playerId) {
        return QStringLiteral("a creature can't block its controller's attacker");
    }
    if (state.getDamageStep() != 0) {
        return QStringLiteral("combat damage was already dealt");
    }

    if (!cmd.force()) {
        if (attack->defenderPlayerId != playerId) {
            return QStringLiteral("only the player being attacked can block this creature");
        }
        if (game->getActivePhase() != DECLARE_BLOCKERS_PHASE) {
            return QStringLiteral("blockers are declared in the declare blockers step");
        }
        if (!serverrules::exists(card)) {
            return QStringLiteral("%1 is phased out").arg(name);
        }
        if (card->getTapped() && !combatBlocksAsThoughUntapped(game, library, card, playerId)) {
            return QStringLiteral("%1 is tapped").arg(name);
        }
        QStringList types;
        if (typesOf(library, card, types) && !types.contains(QStringLiteral("Creature"))) {
            return QStringLiteral("%1 is not a creature").arg(name);
        }
        // PUMP-HIDDEN-KW: a Pump (`KW$ HIDDEN CARDNAME can't block.`) until end of turn.
        if (hasKeyword(library, card, QString::fromLatin1(rules::kPumpCantBlock))) {
            return QStringLiteral("%1 can't block this turn").arg(name);
        }
        // ALTER-ATTRIBUTE: a suspected creature can't block (CR 701.60).
        if (card->isSuspected()) {
            return QStringLiteral("%1 is suspected and can't block").arg(name);
        }
        Server_Player *attackerOwner = findLivePlayer(game, attack->attackerPlayerId);
        Server_CardZone *attackerTable = attackerOwner ? attackerOwner->getZones().value(ZoneNames::TABLE) : nullptr;
        const Server_Card *attacker = attackerTable ? attackerTable->getCard(attack->attackerCardId) : nullptr;
        if (attacker && protectedFrom(library, attacker, card) == rules::Match::Yes) {
            return QStringLiteral("%1 has protection from %2 and can't be blocked by it").arg(nameOf(attacker), name);
        }
        if (attacker && hasKeyword(library, attacker, QStringLiteral("Flying")) &&
            !hasKeyword(library, card, QStringLiteral("Flying")) &&
            !hasKeyword(library, card, QStringLiteral("Reach")) &&
            !combatBlocksAsThoughReach(game, library, attacker, attack->attackerPlayerId, card, playerId)) {
            return QStringLiteral("%1 has flying; %2 needs flying or reach to block it").arg(nameOf(attacker), name);
        }
        // ILLEGAL-BLOCKS: a static can't block / can't be blocked by, shadow, landwalk: refused only when certain.
        // Menace and blocker counts are judged when the blocks are confirmed.
        if (attacker) {
            const BlockVerdict verdict = blockVerdict(game, library, *attack, attacker, card);
            if (verdict.kind == BlockVerdict::Illegal) {
                return verdict.reason;
            }
        }
    }

    if (attack->blockers.contains({playerId, card->getId()})) {
        return {};
    }
    // A creature that blocks one creature moves its block; one that can block more adds to it (CR 509.1a).
    const int capacity = blockCapacity(game, library, card);
    if (capacity > 1 && !cmd.force() && state.blockedAttackCount(playerId, card->getId()) >= capacity) {
        return QStringLiteral("%1 can block only %2 creatures").arg(name).arg(capacity);
    }
    checksScope.reset(); // the block changes the combat the facts read
    state.setBlocker(cmd.attacker_player_id(), cmd.attacker_card_id(), playerId, card->getId(), capacity > 1);
    refreshIssues(game, library);
    sendChanged(game, ges);
    return {};
}

/// Removes the trigger tokens the confirmed attackers offered that are still on a stack.
static void withdrawTokens(Server_Game *game, const QList<QPair<int, int>> &offers, GameEventStorage &ges)
{
    for (const auto &offer : offers) {
        Server_Player *owner = findLivePlayer(game, offer.first);
        Server_CardZone *stack = owner ? owner->getZones().value(ZoneNames::STACK) : nullptr;
        Server_Card *card = stack ? stack->getCard(offer.second) : nullptr;
        if (!card || !card->isOfferedTrigger()) {
            continue; // resolved or declined already
        }
        CardToMove move;
        move.set_card_id(card->getId());
        mutators::moveCard(owner, ges, stack, {&move}, owner->getZones().value(ZoneNames::GRAVE), 0, 0);
    }
}

static void withdrawAttackOffers(Server_Game *game, GameEventStorage &ges)
{
    CombatState &state = game->getCombat();
    withdrawTokens(game, state.getAttackOffers(), ges);
    state.setAttackOffers({});
}

static void withdrawBlockOffers(Server_Game *game, GameEventStorage &ges)
{
    CombatState &state = game->getCombat();
    withdrawTokens(game, state.getBlockOffers(), ges);
    state.setBlockOffers({});
}

std::shared_ptr<const CombatPlace> placeOf(Server_Game *game, int playerId, const Server_Card *card)
{
    const CombatState &state = game->getCombat();
    const QPair<int, int> key(playerId, card->getId());
    bool takesPart = state.getTappedByDeclare().contains(key);
    for (const CombatAttack &attack : state.getAttacks()) {
        takesPart |= key == qMakePair(attack.attackerPlayerId, attack.attackerCardId) ||
                     key == qMakePair(attack.defenderPlayerId, attack.defenderCardId) || attack.blockers.contains(key);
    }
    for (const CombatIssue &issue : state.getIssues()) {
        takesPart |= key == qMakePair(issue.playerId, issue.cardId);
    }
    if (!takesPart) {
        return nullptr;
    }
    auto place = std::make_shared<CombatPlace>();
    place->combat = state;
    place->serial = game->getCombatSerial();
    const auto remember = [&](const QPair<int, int> &member) {
        Server_Player *holder = findLivePlayer(game, member.first);
        Server_CardZone *table = holder ? holder->getZones().value(ZoneNames::TABLE) : nullptr;
        if (Server_Card *found = table && member.second >= 0 ? table->getCard(member.second) : nullptr) {
            place->members.insert(member, {found, found->getZoneChanges()});
        }
    };
    for (const CombatAttack &attack : state.getAttacks()) {
        remember({attack.attackerPlayerId, attack.attackerCardId});
        remember({attack.defenderPlayerId, attack.defenderCardId});
        for (const auto &blocker : attack.blockers) {
            remember(blocker);
        }
    }
    return place;
}

void putBack(Server_Game *game,
             GameEventStorage &ges,
             const CombatPlace &place,
             int playerId,
             int oldCardId,
             const Server_Card *card)
{
    Server_Player *holder = findLivePlayer(game, playerId);
    if (!holder) {
        return;
    }
    CombatState &state = game->getCombat();
    const CombatState &before = place.combat;
    const QPair<int, int> oldKey(playerId, oldCardId);
    const QPair<int, int> newKey(playerId, card->getId());
    const bool sameCombat = place.serial == game->getCombatSerial() && game->getActivePhase() >= FIRST_PHASE &&
                            game->getActivePhase() <= LAST_PHASE;
    if (!sameCombat) {
        if (card->getAttacking()) {
            setAttr(ges, holder, card->getId(), AttrAttacking, "0");
        }
        return;
    }
    // Where a creature of that combat is now; a card id of -1 when it is not on that battlefield as the same object.
    const auto now = [&](const QPair<int, int> &old) -> QPair<int, int> {
        if (old == oldKey) {
            return newKey;
        }
        const auto member = place.members.constFind(old);
        Server_Player *player = findLivePlayer(game, old.first);
        Server_CardZone *table = player ? player->getZones().value(ZoneNames::TABLE) : nullptr;
        if (member == place.members.constEnd() || !table) {
            return {old.first, -1};
        }
        const auto *same = qobject_cast<const Server_Card *>(member->card.data());
        if (!same || !same->getZone()) {
            same = table->getCard(old.second); // a token an undo made again keeps its id; the old one may still exist
        }
        return {old.first,
                same && same->getZone() == table && same->getZoneChanges() == member->zoneChanges ? same->getId() : -1};
    };

    QList<CombatAttack> attacks = state.getAttacks();
    // The undo of mana does not take back what was declared since: the creature blocks another attacker by now.
    const auto blocksAnother = [&, current = attacks](const QPair<int, int> &oldBlocker,
                                                      const QPair<int, int> &blocker) {
        return std::any_of(current.cbegin(), current.cend(), [&](const CombatAttack &attack) {
            if (!attack.blockers.contains(blocker)) {
                return false;
            }
            return std::none_of(before.getAttacks().cbegin(), before.getAttacks().cend(), [&](const CombatAttack &old) {
                return old.blockers.contains(oldBlocker) &&
                       now({old.attackerPlayerId, old.attackerCardId}) ==
                           qMakePair(attack.attackerPlayerId, attack.attackerCardId);
            });
        });
    };
    QList<CombatAttack> merged;
    for (const CombatAttack &old : before.getAttacks()) {
        const QPair<int, int> oldAttacker(old.attackerPlayerId, old.attackerCardId);
        const QPair<int, int> attacker = now(oldAttacker);
        const auto current = std::find_if(attacks.begin(), attacks.end(), [&](const CombatAttack &attack) {
            return attacker == qMakePair(attack.attackerPlayerId, attack.attackerCardId);
        });
        const bool attackerIsBack = oldAttacker == oldKey;
        if (current == attacks.end() && !(attackerIsBack && findLivePlayer(game, old.defenderPlayerId))) {
            continue; // out of the combat for another reason
        }
        CombatAttack attack = old;
        attack.attackerCardId = attacker.second;
        const bool inCombat = current != attacks.end();
        bool blockerMoved = false;
        QList<QPair<int, int>> others; // blockers it has now that it did not have then
        QList<QPair<int, int>> currentDeclared;
        if (current != attacks.end()) {
            attack = *current;
            others = current->blockers;
            currentDeclared = current->declaredBlockers;
            attacks.erase(current);
        }
        attack.blocked |= old.blocked;
        if (qMakePair(old.defenderPlayerId, old.defenderCardId) == oldKey &&
            attack.defenderPlayerId == old.defenderPlayerId && attack.defenderCardId == old.defenderCardId) {
            attack.defenderCardId = newKey.second;
        } else if (attackerIsBack && old.defenderCardId >= 0) {
            const int defenderCard = now({old.defenderPlayerId, old.defenderCardId}).second;
            attack.defenderCardId = defenderCard >= 0 ? defenderCard : old.defenderCardId;
        }
        // In the order they were declared.
        attack.blockers.clear();
        for (const auto &oldBlocker : old.blockers) {
            const QPair<int, int> blocker = now(oldBlocker);
            const bool blocks = others.removeAll(blocker) > 0;
            if (blocker.second < 0 || !(blocks || attackerIsBack || oldBlocker == oldKey)) {
                continue;
            }
            if (!blocks && blocksAnother(oldBlocker, blocker)) {
                blockerMoved = true;
                continue;
            }
            attack.blockers.append(blocker);
            if (before.effectOfferedBlockPair(oldAttacker, oldBlocker)) {
                state.noteEffectOfferedBlockPair(attacker, blocker);
            }
            if (before.putOntoBattlefieldBlocking(oldAttacker, oldBlocker)) {
                state.notePutBlocking(attacker, blocker);
            }
        }
        attack.blockers.append(others);
        QList<QPair<int, int>> declared;
        for (const auto &oldDeclared : old.declaredBlockers) {
            const QPair<int, int> blocker = now(oldDeclared);
            if (attack.blockers.contains(blocker) && !declared.contains(blocker)) {
                declared.append(blocker);
            }
        }
        for (const auto &each : currentDeclared) {
            if (attack.blockers.contains(each) && !declared.contains(each)) {
                declared.append(each);
            }
        }
        attack.declaredBlockers = declared;
        if (!inCombat && blockerMoved && attack.blockers.isEmpty()) {
            attack.blocked = false; // its block was changed, not lost
        }
        if (before.effectOfferedBlocked(oldAttacker)) {
            state.noteEffectOfferedBlocked(attacker);
        }
        merged.append(attack);
    }
    QList<CombatAttack> combined = merged + attacks;
    restoreBands(combined, before, [&](QPair<int, int> old) { return now(old); });
    state.setAttacks(combined);
    if (card->getAttacking() && before.findAttack(oldKey.first, oldKey.second) &&
        !state.findAttack(newKey.first, newKey.second)) {
        setAttr(ges, holder, card->getId(), AttrAttacking, "0"); // the player it attacked has left
    }

    if (before.getTappedByDeclare().contains(oldKey)) {
        state.addTappedByDeclare(newKey.first, newKey.second);
    }
    if (before.getDealtFirstStrike().contains(oldKey)) {
        QSet<QPair<int, int>> dealt = state.getDealtFirstStrike();
        dealt.insert(newKey);
        state.setDealtFirstStrike(dealt);
    }
    // In the order they had.
    QList<CombatIssue> left = state.getIssues();
    QList<CombatIssue> issues;
    for (CombatIssue issue : before.getIssues()) {
        const QPair<int, int> oldCard(issue.playerId, issue.cardId);
        const int cardNow = now(oldCard).second;
        issue.cardId = cardNow >= 0 ? cardNow : issue.cardId;
        const auto same = std::find_if(left.begin(), left.end(), [&](const CombatIssue &each) {
            return each.playerId == issue.playerId && each.cardId == issue.cardId && each.reason == issue.reason;
        });
        if (same != left.end()) {
            left.erase(same);
        } else if (oldCard != oldKey) {
            continue; // no longer so
        }
        issues.append(issue);
    }
    issues.append(left);
    state.setIssues(issues);
    if (state.getBlockersConfirmed() && !before.getBlockersConfirmed() && state.getDamageStep() == 0 &&
        !state.getBlockConfirmedBy().contains(state.defendingPlayers())) {
        // The blocks were locked without this attack (lockBlocksIfAllConfirmed); its defender has not confirmed.
        withdrawBlockOffers(game, ges);
        game->noteBlocksLocked(false);
        state.setBlockersConfirmed(false);
    }
    sendChanged(game, ges);
}

/// Names what an attack hit on a trigger event: the player, or the planeswalker / battle card on their battlefield.
/// `Attacked$` words and AttackerUnblocked's `ValidDefender$` read the kind.
static void noteDefender(Server_Game *game,
                         const rules::CardScriptLibrary &library,
                         TriggerEvent &event,
                         const CombatAttack &attack)
{
    event.defenderPlayerId = attack.defenderPlayerId;
    event.defenderCardId = attack.defenderCardId;
    if (attack.defenderCardId == -1) {
        return;
    }
    Server_Player *defender = findLivePlayer(game, attack.defenderPlayerId);
    Server_CardZone *defenderTable = defender ? defender->getZones().value(ZoneNames::TABLE) : nullptr;
    const Server_Card *target = defenderTable ? defenderTable->getCard(attack.defenderCardId) : nullptr;
    const rules::CardFacts facts = target ? serverrules::factsOf(library, target, false) : rules::CardFacts();
    if (facts.typesKnown && facts.types.contains(QStringLiteral("Planeswalker"))) {
        event.defenderIsPlaneswalker = true;
    } else {
        event.defenderIsBattle = true;
    }
}

/// Mode$ Attacks triggers: one event per declared attacker, offered once the attackers are confirmed. Offers only;
/// attackers noted any other way (tapping by hand) are not in the combat state and offer nothing.
static void offerAttackTriggers(Server_Game *game,
                                const rules::CardScriptLibrary &library,
                                GameEventStorage &ges,
                                const QList<TriggerEvent> &tapEvents)
{
    CombatState &state = game->getCombat();
    QList<TriggerEvent> events = tapEvents; // attackers that tapped as they were declared (Mode$ Taps)
    // These taps are what declaring the attackers did: `Attacker$ True` matches them, `Attacker$ False` rejects them.
    for (TriggerEvent &tapped : events) {
        if (tapped.kind == rules::TriggerSpec::Event::Taps) {
            tapped.tappedAsAttacker = true;
        }
    }
    // Every declared attacker, for ValidAttackersAmount$ (AttackersDeclared / OneTarget).
    QList<TriggerEvent::DeclaredAttacker> declared;
    for (const CombatAttack &attack : state.getAttacks()) {
        Server_Player *attacker = attack.enteredAttacking ? nullptr : findLivePlayer(game, attack.attackerPlayerId);
        Server_CardZone *table = attacker ? attacker->getZones().value(ZoneNames::TABLE) : nullptr;
        Server_Card *card = table ? table->getCard(attack.attackerCardId) : nullptr;
        if (!card || attack.enteredAttacking) {
            continue;
        }
        TriggerEvent::DeclaredAttacker entry{card, attack.attackerPlayerId, attack.defenderPlayerId,
                                             attack.defenderCardId, serverrules::factsOf(library, card, true)};
        TriggerEvent probe; // what it attacks: a player, a planeswalker or a battle
        noteDefender(game, library, probe, attack);
        entry.defenderIsPlaneswalker = probe.defenderIsPlaneswalker;
        entry.defenderIsBattle = probe.defenderIsBattle;
        declared.append(entry);
    }
    for (const CombatAttack &attack : state.getAttacks()) {
        if (attack.enteredAttacking) {
            continue; // never declared as an attacker: no "whenever attacks" trigger
        }
        Server_Player *attacker = findLivePlayer(game, attack.attackerPlayerId);
        Server_CardZone *table = attacker ? attacker->getZones().value(ZoneNames::TABLE) : nullptr;
        Server_Card *card = table ? table->getCard(attack.attackerCardId) : nullptr;
        if (!card) {
            continue;
        }
        // CR 508.3a: the trigger is judged on the declaration, not the face; a face-down card keeps its identity
        // hidden (its facts say 2/2 creature).
        TriggerEvent event;
        event.kind = rules::TriggerSpec::Event::Attacks;
        event.subject = card;
        serverrules::applyPublicIdentity(event, card);
        event.controllerId = attack.attackerPlayerId;
        noteDefender(game, library, event, attack);
        event.facts = serverrules::factsOf(library, card, true); // EVENT-CARD-AMOUNTS: the attacker as declared
        int declaredAttackers = 0;
        for (const CombatAttack &other : state.getAttacks()) {
            declaredAttackers += other.enteredAttacking ? 0 : 1;
        }
        event.attackAlone = declaredAttackers == 1;
        // The whole declaration: the batch triggers read it, and so does a Mode$ Attacks trigger's
        // TriggeredPlayersDefenders$Amount (the players attacked themselves).
        event.declared = declared;
        events.append(event);
        event.kind = rules::TriggerSpec::Event::AttackersDeclared; // the batch trigger offers once per watcher
        events.append(event);
        event.kind = rules::TriggerSpec::Event::AttackersDeclaredOneTarget; // once per attacked player or planeswalker
        events.append(event);
        // `ValidAttackers$ ...EnchantedBy Aura.YouCtrl`: both batch events again for each controller of an Aura on
        // this attacker, as the event's source.
        QList<int> auraControllers;
        for (const Server_Card *aura : card->getAttachedCards()) {
            const Server_CardZone *zone = aura->getZone();
            const rules::CardFace *face = aura->getFaceDown() ? nullptr : serverrules::printedFaceOf(library, aura);
            if (!face || !zone || !zone->getPlayer() ||
                !face->types.split(QLatin1Char(' '), Qt::SkipEmptyParts).contains(QStringLiteral("Aura"))) {
                continue;
            }
            const int auraController = zone->getPlayer()->getPlayerId();
            if (!auraControllers.contains(auraController)) {
                auraControllers.append(auraController);
            }
        }
        for (const int auraController : auraControllers) {
            event.sourceControllerId = auraController;
            event.kind = rules::TriggerSpec::Event::AttackersDeclared;
            events.append(event);
            event.kind = rules::TriggerSpec::Event::AttackersDeclaredOneTarget;
            events.append(event);
        }
    }
    // Before the offers: a trigger may ask how many creatures attacked this turn. A creature put onto the battlefield
    // attacking has no Attacks event, so it isn't counted (CR 508.4).
    for (const TriggerEvent &event : std::as_const(events)) {
        if (event.kind == rules::TriggerSpec::Event::Attacks) {
            game->noteAttackDeclared(event);
        }
    }
    QList<QPair<int, int>> created;
    offerTriggers(game, events, ges, &created);
    offerAttackCosts(game, events, ges,
                     &created); // OPT-ATTACK-COST: the optional exert, offered with the attack triggers
    state.setAttackOffers(created);
}

/// Mode$ AttackerBlocked / AttackerBlockedByCreature / AttackerUnblocked / Blocks triggers: the whole combat when
/// the blockers are confirmed (@p changes empty), or the events an effect's @p changes made.
void offerBlockTriggers(Server_Game *game,
                        const rules::CardScriptLibrary &library,
                        GameEventStorage &ges,
                        const QList<BlockChange> &changes,
                        QList<QPair<int, int>> *offered)
{
    CombatState &state = game->getCombat();
    QList<TriggerEvent> events;
    QSet<QPair<int, int>> blockedOffered; // AttackerBlocked once per attacker, however many blockers it gained
    // #2069: an effect's block events raised before the blockers are confirmed are noted, so the confirmation (which
    // offers the whole combat) does not offer them a second time.
    const bool early = !changes.isEmpty() && !state.getBlockersConfirmed();
    for (const CombatAttack &attack : state.getAttacks()) {
        QList<BlockChange> mine;
        for (const BlockChange &change : changes) {
            if (change.attackerPlayerId == attack.attackerPlayerId && change.attackerCardId == attack.attackerCardId) {
                mine.append(change);
            }
        }
        if (!changes.isEmpty() && mine.isEmpty()) {
            continue;
        }
        Server_Player *attacker = findLivePlayer(game, attack.attackerPlayerId);
        Server_CardZone *table = attacker ? attacker->getZones().value(ZoneNames::TABLE) : nullptr;
        Server_Card *card = table ? table->getCard(attack.attackerCardId) : nullptr;
        if (!card) {
            continue;
        }
        // CR 509.3a: judged on the declaration, not the face; a face-down card keeps its identity hidden.
        TriggerEvent event;
        event.subject = card;
        serverrules::applyPublicIdentity(event, card);
        event.controllerId = attack.attackerPlayerId;
        // noteDefender sets defenderPlayerId, defenderCardId and defenderIsPlaneswalker/defenderIsBattle, as the
        // Attacks path does.
        noteDefender(game, library, event, attack);
        event.facts = serverrules::factsOf(library, card, true); // EVENT-CARD-AMOUNTS: the attacker as it was blocked
        // Every live blocker of the attacker, for ValidBlockerAmount$: the offers below are one per (attacker,
        // blocker).
        QList<TriggerEvent::BlockerRecord> blockers;
        for (const auto &entry : attack.blockers) {
            Server_Player *owner = findLivePlayer(game, entry.first);
            Server_CardZone *ownerTable = owner ? owner->getZones().value(ZoneNames::TABLE) : nullptr;
            Server_Card *blocker = ownerTable ? ownerTable->getCard(entry.second) : nullptr;
            if (!blocker) {
                continue;
            }
            TriggerEvent::BlockerRecord record;
            record.card = blocker;
            record.controllerId = entry.first;
            record.facts = serverrules::factsOf(library, blocker, true);
            record.facts.blockingKnown = true;
            record.facts.blocking = true;
            blockers.append(record);
        }
        event.blockers = blockers;
        const QPair<int, int> attackerKey{attack.attackerPlayerId, attack.attackerCardId};
        // AttackerBlockedByCreature and Blocks for one blocker of the attacker.
        auto offerBlocker = [&](const TriggerEvent::BlockerRecord &record) {
            Server_Card *blocker = qobject_cast<Server_Card *>(record.card.data());
            if (!blocker) {
                return;
            }
            const QPair<int, int> blockerKey{record.controllerId, blocker->getId()};
            if (changes.isEmpty() && state.effectOfferedBlockPair(attackerKey, blockerKey)) {
                return; // an effect already offered this pair's events before the blockers were confirmed
            }
            if (early) {
                state.noteEffectOfferedBlockPair(attackerKey, blockerKey);
            }
            event.blockerCard = blocker;
            event.blockerControllerId = record.controllerId;
            event.blockerFacts = record.facts;
            event.kind = rules::TriggerSpec::Event::AttackerBlockedByCreature;
            events.append(event);
            if (state.putOntoBattlefieldBlocking(attackerKey, blockerKey)) {
                return; // it never blocked as a declaration does: the attacker's events only
            }
            // Mode$ Blocks: the blocker is the subject and the attacker it blocks is the other party.
            TriggerEvent blocks;
            blocks.kind = rules::TriggerSpec::Event::Blocks;
            blocks.subject = blocker;
            serverrules::applyPublicIdentity(blocks, blocker);
            blocks.controllerId = record.controllerId;
            blocks.blockerCard = card;
            blocks.blockerControllerId = attack.attackerPlayerId;
            blocks.facts = serverrules::factsOf(library, blocker, true); // EVENT-CARD-AMOUNTS: the blocker
            blocks.blockerFacts = serverrules::factsOf(library, card, true);
            blocks.blockerFacts.attacking = true;
            events.append(blocks);
        };
        if (changes.isEmpty()) {
            if (!attack.blocked && attack.blockers.isEmpty()) {
                event.kind = rules::TriggerSpec::Event::AttackerUnblocked;
                events.append(event);
                continue;
            }
            // An effect that made it blocked before the confirmation already offered "becomes blocked" (CR 509.3c:
            // it triggers only if the attacker was unblocked at that time).
            const bool blockedOfferedEarly = state.effectOfferedBlocked(attackerKey);
            if (attack.blocked && blockers.isEmpty() && !blockedOfferedEarly) {
                // Blocked with no blocker (an effect made it blocked): still a "becomes blocked" event.
                event.kind = rules::TriggerSpec::Event::AttackerBlocked;
                events.append(event);
            }
            for (const TriggerEvent::BlockerRecord &record : blockers) {
                if (!blockedOfferedEarly) {
                    event.blockerCard = record.card;
                    event.blockerControllerId = record.controllerId;
                    event.blockerFacts = record.facts;
                    event.kind = rules::TriggerSpec::Event::AttackerBlocked;
                    events.append(event);
                }
                offerBlocker(record);
            }
            continue;
        }
        for (const BlockChange &change : mine) {
            const TriggerEvent::BlockerRecord *record = nullptr;
            for (const TriggerEvent::BlockerRecord &candidate : blockers) {
                const auto *blocker = qobject_cast<const Server_Card *>(candidate.card.data());
                if (candidate.controllerId == change.blockerPlayerId && blocker &&
                    blocker->getId() == change.blockerCardId) {
                    record = &candidate;
                    break;
                }
            }
            if (change.becomesBlocked && !blockedOffered.contains({attack.attackerPlayerId, attack.attackerCardId})) {
                if (record) {
                    event.blockerCard = record->card;
                    event.blockerControllerId = record->controllerId;
                    event.blockerFacts = record->facts;
                } else {
                    // "Becomes blocked" with no creature blocking (Dazzling Beauty).
                    event.blockerCard.clear();
                    event.blockerControllerId = -1;
                    event.blockerFacts = rules::CardFacts();
                }
                event.kind = rules::TriggerSpec::Event::AttackerBlocked;
                events.append(event);
                blockedOffered.insert({attack.attackerPlayerId, attack.attackerCardId});
                if (early) {
                    state.noteEffectOfferedBlocked(attackerKey);
                }
            }
            if (record) {
                offerBlocker(*record);
            }
        }
    }
    QList<QPair<int, int>> created;
    offerTriggers(game, events, ges, &created);
    if (offered) {
        offered->append(created);
    }
    if (changes.isEmpty()) {
        state.setBlockOffers(created);
    } else if (!early) {
        // Offers made after the confirmation stay withdrawable: keep their tokens with the new ones. An early
        // effect's offers are left out, since confirming again skips their events and withdrawing would lose them.
        QList<QPair<int, int>> offers = state.getBlockOffers();
        offers.append(created);
        state.setBlockOffers(offers);
    }
}

QString confirmCombat(Server_Game *game,
                      Server_Player *player,
                      const rules::CardScriptLibrary &library,
                      const Command_ConfirmCombat &cmd,
                      GameEventStorage &ges)
{
    CombatState &state = game->getCombat();
    const int playerId = player->getPlayerId();
    if (cmd.step() == Command_ConfirmCombat::BLOCKERS) {
        return confirmBlockers(game, player, library, cmd, ges);
    }
    if (game->getActivePlayer() != playerId) {
        return QStringLiteral("only the active player confirms the attackers");
    }
    Server_CardZone *table = player->getZones().value(ZoneNames::TABLE);

    if (cmd.unconfirm()) {
        if (!state.getAttackersConfirmed()) {
            return QStringLiteral("the attackers are not confirmed");
        }
        if (state.getBlockersConfirmed() || !state.getBlockConfirmedBy().isEmpty() || state.getDamageStep() != 0) {
            return QStringLiteral("blocks or damage already followed; the attackers can't be unconfirmed");
        }
        for (const auto &entry : state.getTappedByDeclare()) {
            Server_Player *owner = findLivePlayer(game, entry.first);
            Server_CardZone *ownerTable = owner ? owner->getZones().value(ZoneNames::TABLE) : nullptr;
            const Server_Card *card = ownerTable ? ownerTable->getCard(entry.second) : nullptr;
            if (card && card->getTapped()) {
                mutators::setCardTapped(owner, ges, entry.second, false, false);
            }
        }
        state.clearTappedByDeclare();
        withdrawAttackOffers(game, ges);
        // ATTACKED-THIS-COMBAT: the offers are withdrawn, so a re-confirm counts the attackers once, not twice.
        game->forgetDeclaredAttackers();
        state.setAttackersConfirmed(false);
        state.setAttackRequirementsAtConfirm({});
        sendChanged(game, ges);
        return {};
    }

    if (state.getAttackersConfirmed()) {
        return QStringLiteral("the attackers are already confirmed");
    }
    if (game->getActivePhase() != DECLARE_ATTACKERS_PHASE) {
        return QStringLiteral("attackers are confirmed in the declare attackers step");
    }
    // ATTACK-REQ (#4306): remember the requirements already unmet by this declaration before the attackers tap and
    // confirmation ends the chance to change it. A creature that only becomes able or required later is not held to it,
    // but a creature that stayed home while required keeps the step stopped.
    if (game->getAutomateCardEffects()) {
        const serverrules::BoardEvalScope evalScope(game, library);
        QSet<QPair<int, int>> unmet;
        for (const CombatIssue &issue : attackRequirementIssues(game, library, state.getAttacks())) {
            if (issue.playerId == playerId && issue.cardId >= 0) {
                unmet.insert({issue.playerId, issue.cardId});
            }
        }
        state.setAttackRequirementsAtConfirm(unmet);
    }
    // Attackers tap as they are declared, except those with vigilance (and those already tapped).
    game->clearTriggerEvents();
    // They tap together (CR 508.1f), and a tap can change what the next read says ("as long as this is untapped"), so
    // all are judged first, on the board before any tap, in one scope that ends before the first one.
    QList<Server_Card *> tapping;
    {
        const serverrules::BoardEvalScope evalScope(game, library);
        for (const CombatAttack &attack : state.getAttacks()) {
            Server_Card *card = table ? table->getCard(attack.attackerCardId) : nullptr;
            // CR 508.1f: only the creatures chosen as attackers tap. One put onto the battlefield attacking was never
            // declared, so it doesn't.
            if (!card || attack.enteredAttacking || card->getTapped() ||
                hasKeyword(library, card, QStringLiteral("Vigilance")) || attackDoesntTap(game, library, card)) {
                continue;
            }
            tapping.append(card);
        }
    }
    for (Server_Card *card : std::as_const(tapping)) {
        state.addTappedByDeclare(playerId, card->getId());
        // It became tapped: "whenever ~ becomes tapped".
        mutators::setCardTapped(player, ges, card, true, true);
    }
    state.setAttackersConfirmed(true);
    offerAttackTriggers(game, library, ges, game->takeTriggerEvents());
    // ATTACKED-THIS-COMBAT: the confirmed attackers are the combat's count. Set, not added: a re-confirm after an
    // unconfirm replaces the count instead of counting the same attackers twice.
    int declaredAttackers = 0;
    for (const CombatAttack &attack : state.getAttacks()) {
        declaredAttackers += attack.enteredAttacking ? 0 : 1;
    }
    game->noteAttackersConfirmed(declaredAttackers);
    refreshIssues(game, library);
    sendChanged(game, ges);
    return {};
}

} // namespace combat

namespace
{

using Plan = Response_CombatDamagePlan;

/// The combat damage the creature assigns, from its displayed P/T ("3/4"): its power, or its toughness under a
/// CombatDamageToughness static (rule 510.1a). False when the number it needs can't be read ("*/2", empty).
bool combatDamageOf(Server_Game *game,
                    const rules::CardScriptLibrary &library,
                    const Server_Card *card,
                    int playerId,
                    int &amount)
{
    static const QRegularExpression pt(QStringLiteral("^\\s*(-?\\d+|\\*)\\s*/\\s*(-?\\d+|\\*)\\s*$"));
    const QRegularExpressionMatch m = pt.match(card->getPT());
    if (!m.hasMatch()) {
        return false;
    }
    if (combatAssignsNone(game, library, card, playerId)) {
        amount = 0; // AssignNoCombatDamage
        return true;
    }
    bool ok = false;
    amount = m.captured(combatAssignsToughness(game, library, card, playerId) ? 2 : 1).toInt(&ok);
    if (ok && amount < 0 && combatAssignsNegativePowerAsPositive(game, library, card, playerId)) {
        amount = -amount; // CombatDamageNegatePower
    }
    return ok;
}

/// KW-RENOWN (CR 702.111): the number after `Renown:` among @p keywords, 0 when it has none.
int renownOf(const QStringList &keywords)
{
    for (const QString &keyword : keywords) {
        if (!keyword.startsWith(QLatin1String("Renown:"))) {
            continue;
        }
        bool ok = false;
        const int amount = keyword.mid(7).toInt(&ok);
        if (ok && amount > 0) {
            return amount;
        }
    }
    return 0;
}

void addIssue(Plan &plan, Plan::Issue::Severity severity, int playerId, int cardId, const QString &reason)
{
    Plan::Issue *issue = plan.add_issue();
    issue->set_severity(severity);
    issue->set_player_id(playerId);
    issue->set_card_id(cardId);
    issue->set_reason(reason.toStdString());
}

/// Whether the creature deals damage in the step: step 1 is the first-strike step, 2 the regular one.
bool dealsInStep(const QStringList &keywords,
                 int step,
                 int damageStepBefore,
                 const QSet<QPair<int, int>> &dealt,
                 QPair<int, int> key)
{
    const bool firstStrike = keywords.contains(QStringLiteral("First Strike"));
    const bool doubleStrike = keywords.contains(QStringLiteral("Double Strike"));
    if (step == 1) {
        return firstStrike || doubleStrike;
    }
    return damageStepBefore != 1 || !dealt.contains(key) || doubleStrike;
}

/// What the combat step a deal would cover, found from the state and the keywords.
struct StepInfo
{
    int step = 2;
    QSet<QPair<int, int>> firstStrikers; ///< participants that deal their damage in step 1
};

StepInfo stepOf(Server_Game *game, const rules::CardScriptLibrary &library)
{
    StepInfo info;
    const CombatState &state = game->getCombat();
    bool involved = false;
    auto consider = [&](int pid, int cid) {
        const Server_Card *card = tableCard(game, pid, cid);
        if (!card) {
            return;
        }
        const QStringList keywords = combatKeywordsOf(library, card);
        if (keywords.contains(QStringLiteral("First Strike")) || keywords.contains(QStringLiteral("Double Strike"))) {
            involved = true;
            info.firstStrikers.insert({pid, cid});
        }
    };
    for (const CombatAttack &attack : state.getAttacks()) {
        consider(attack.attackerPlayerId, attack.attackerCardId);
        for (const auto &blocker : attack.blockers) {
            consider(blocker.first, blocker.second);
        }
    }
    info.step = (state.getDamageStep() == 0 && involved) ? 1 : 2;
    return info;
}

/// TOXIC (CR 702.164): the poison counters the damaged player also gets, summed over every Toxic instance. False when
/// an instance has no plain number (a bare `Toxic`), which leaves the damage manual.
bool toxicOf(const QStringList &keywords, int &total)
{
    total = 0;
    for (const QString &keyword : keywords) {
        if (keyword == QLatin1String("Toxic") || keyword.startsWith(QLatin1String("Toxic "))) {
            return false;
        }
        if (keyword.startsWith(QLatin1String("Toxic:"))) {
            bool ok = false;
            const int n = keyword.mid(6).toInt(&ok);
            if (!ok || n <= 0) {
                return false;
            }
            total += n;
        }
    }
    return true;
}

/// The players' totals of @p plan. @p dealt is what each assignment really deals (dealtAmounts()); an assignment past
/// its end deals its own amount.
void fillTotals(Plan &plan, const QMap<int, int> &toxicOwed = {}, const QList<int> &dealt = {})
{
    struct Total
    {
        int life = 0;
        int poison = 0;
        QList<Plan::CommanderDamage> commander;
    };
    QMap<int, Total> totals;
    for (int i = 0; i < plan.assignment_size(); ++i) {
        const CombatAssignment &a = plan.assignment(i);
        const int amount = dealt.value(i, a.amount());
        if (a.lifelink()) {
            totals[a.source_player_id()].life += amount;
        }
        if (a.target_card_id() != -1) {
            continue; // damage to a creature: no player total changes
        }
        Total &victim = totals[a.target_player_id()];
        if (a.poison()) {
            victim.poison += amount;
        } else {
            victim.life -= amount;
        }
        if (a.commander()) {
            Plan::CommanderDamage damage;
            damage.set_source_player_id(a.source_player_id());
            damage.set_source_card_id(a.source_card_id());
            damage.set_amount(amount);
            victim.commander.append(damage);
        }
    }
    for (auto it = toxicOwed.cbegin(); it != toxicOwed.cend(); ++it) {
        totals[it.key()].poison += it.value();
    }
    for (auto it = totals.cbegin(); it != totals.cend(); ++it) {
        Plan::PlayerTotal *out = plan.add_total();
        out->set_player_id(it.key());
        out->set_life_delta(it.value().life);
        out->set_poison_delta(it.value().poison);
        for (const Plan::CommanderDamage &damage : it.value().commander) {
            out->add_commander_damage()->CopyFrom(damage);
        }
    }
}

/// Why combat damage that would put @p placement is sent by hand: a counter line about it that the server can't apply.
QString combatCounterRefusal(const rules::CardScriptLibrary &library,
                             const QList<Server_Player *> &players,
                             const effectsupport::CounterPlacement &placement)
{
    const Server_Card *replacer = effectsupport::counterBlocker(library, players, placement);
    return replacer ? QStringLiteral("%1 changes how counters are put; send the damage by hand").arg(nameOf(replacer))
                    : QString();
}

/// The name of what an assignment damages.
QString victimNameOf(Server_Game *game, const CombatAssignment &a)
{
    if (a.target_card_id() != -1) {
        const Server_Card *card = tableCard(game, a.target_player_id(), a.target_card_id());
        return card ? nameOf(card) : QStringLiteral("a creature");
    }
    auto *victim = qobject_cast<Server_Player *>(game->getPlayers().value(a.target_player_id(), nullptr));
    return victim ? victim->getPlayerName() : QStringLiteral("a player");
}

QString describe(Server_Game *game, const Plan &plan)
{
    QStringList parts;
    for (const CombatAssignment &a : plan.assignment()) {
        if (a.amount() <= 0) {
            continue;
        }
        const Server_Card *source = tableCard(game, a.source_player_id(), a.source_card_id());
        const QString target = victimNameOf(game, a);
        parts.append(QStringLiteral("%1 deals %2%3 to %4")
                         .arg(source ? nameOf(source) : QStringLiteral("a creature"))
                         .arg(a.amount())
                         .arg(a.poison() ? QStringLiteral(" poison") : QString(), target));
    }
    return parts.isEmpty() ? QStringLiteral("no damage") : parts.join(QStringLiteral("; "));
}

/// BANDING (CR 702.22): `Banding` among the keywords.
bool hasBandingKeyword(const QStringList &keywords)
{
    return keywords.contains(QStringLiteral("Banding"));
}

/// BANDING (CR 702.22j/k): whether a group of creatures (the blockers of an attacker, or the attackers a blocker
/// blocks) moves the damage assignment of the creature on the other side. That happens when one of them has Banding, or
/// when one has `Bands with other:<quality>` and another creature of the group is of that quality. A "bands with
/// other" creature alone changes nothing.
bool groupHandsOverDamage(const rules::CardScriptLibrary &library, const QList<const Server_Card *> &group)
{
    QList<QStringList> keywords;
    for (const Server_Card *card : group) {
        keywords.append(combatKeywordsOf(library, card));
        if (hasBandingKeyword(keywords.last())) {
            return true;
        }
    }
    for (int i = 0; i < group.size(); ++i) {
        for (const QString &kw : keywords[i]) {
            if (!kw.startsWith(QLatin1String("Bands with other:"))) {
                continue;
            }
            const rules::ValidSelector selector =
                rules::keywordQualitySelector(kw.section(QLatin1Char(':'), 1, 1).trimmed());
            if (!selector.isSupported() ||
                selector.matches(serverrules::factsOf(library, group.at(i), false)) != rules::Match::Yes) {
                continue;
            }
            for (int j = 0; j < group.size(); ++j) {
                if (j != i && selector.matches(serverrules::factsOf(library, group[j], false)) == rules::Match::Yes) {
                    return true;
                }
            }
        }
    }
    return false;
}

/// The cards of a combat side (player id, card id) that are still on the battlefield.
QList<const Server_Card *> bandingGroupCards(Server_Game *game, const QList<QPair<int, int>> &ids)
{
    QList<const Server_Card *> cards;
    for (const auto &id : ids) {
        if (const Server_Card *card = tableCard(game, id.first, id.second)) {
            cards.append(card);
        }
    }
    return cards;
}

/// Whether the card is an attacker or a blocker in the combat.
bool inCombat(const CombatState &state, int playerId, int cardId)
{
    return state.findAttack(playerId, cardId) != nullptr || state.findBlockedAttack(playerId, cardId) != nullptr;
}

/// Whether some attacker in the combat attacks this planeswalker or battle.
bool attackedPermanent(const CombatState &state, int playerId, int cardId)
{
    for (const CombatAttack &attack : state.getAttacks()) {
        if (attack.defenderPlayerId == playerId && attack.defenderCardId == cardId) {
            return true;
        }
    }
    return false;
}

bool stoppedOutright(Server_Game *game,
                     const rules::CardScriptLibrary &library,
                     const Server_Card *source,
                     int sourceControllerId,
                     Server_Player *victim,
                     Server_Card *victimCard,
                     int amount);

/// A `CombatDamage$ True` prevention shield counts only while combat damage is dealt (and while the question that
/// precedes the deal is re-checked, or the preview works out what a deal would do). Puts back what it found.
struct CombatStepGuard
{
    Server_Game *g;
    bool before;
    explicit CombatStepGuard(Server_Game *_g) : g(_g), before(_g->inCombatDamageStep())
    {
        g->setCombatDamageStep(true);
    }
    ~CombatStepGuard()
    {
        g->setCombatDamageStep(before);
    }
};

/// What each assignment of @p plan deals once the permanents' damage lines (Gisela, Furnace of Rath), Effects and
/// shields have changed it, in the order deal() applies them. For the preview only: nothing is used up, and the
/// assignments keep their own amounts because they are what a deal is sent. A redirect or a replaced body is not worked
/// out here.
QList<int> dealtAmounts(Server_Game *game, const rules::CardScriptLibrary &library, const Plan &plan)
{
    const gaplog::QuietProbe quiet;
    const CombatStepGuard combatStepGuard(game); // shields that stop only combat damage count too
    QList<int> out;
    QMap<QPair<int, int>, int> shieldTaken; // (player id, card id or -1) -> shield earlier assignments took
    for (const CombatAssignment &a : plan.assignment()) {
        out.append(a.amount());
        Server_Player *victim = findLivePlayer(game, a.target_player_id());
        const Server_Card *source = tableCard(game, a.source_player_id(), a.source_card_id());
        Server_Card *victimCard =
            a.target_card_id() != -1 ? tableCard(game, a.target_player_id(), a.target_card_id()) : nullptr;
        if (a.amount() <= 0 || !victim || !source || (a.target_card_id() != -1 && !victimCard)) {
            continue;
        }
        if (stoppedOutright(game, library, source, a.source_player_id(), victim, victimCard, a.amount())) {
            out.last() = 0;
            continue;
        }
        int &taken = shieldTaken[{a.target_player_id(), a.target_card_id()}];
        const int shield = qMax(0, game->preventShieldOf(victim->getPlayerId(), a.target_card_id(), source) - taken);
        int used = 0;
        int counters = 0;
        out.last() =
            effectsupport::replacedDamageAmount(game, library, source, a.source_player_id(), victim, victimCard,
                                                a.amount(), true, nullptr, nullptr, &counters, nullptr, shield, &used);
        taken += used;
    }
    return out;
}

} // namespace

void CombatResolver::plan(const Command_DealCombatDamage &cmd, Response_CombatDamagePlan &out) const
{
    // #4724: planning only reads, so every source, target and pair is judged from one reading of the board. A preview
    // has no other scope around it.
    const serverrules::BoardEvalScope evalScope(game, library);
    const CombatState &state = game->getCombat();
    QMap<int, int> toxicOwed; // victim player id -> poison counters from Toxic, shown in the totals
    auto refuse = [&](const QString &reason, int pid = -1, int cid = -1) {
        addIssue(out, Plan::Issue::REFUSED, pid, cid, reason);
    };
    auto finish = [&]() {
        // CANT-PREVENT: "prevent that damage and make tokens / put counters" against damage that can't be prevented.
        for (const CombatAssignment &a : QList<CombatAssignment>(out.assignment().begin(), out.assignment().end())) {
            const Server_Player *victim = findLivePlayer(game, a.target_player_id());
            const Server_Card *source = tableCard(game, a.source_player_id(), a.source_card_id());
            const Server_Card *target =
                a.target_card_id() != -1 ? tableCard(game, a.target_player_id(), a.target_card_id()) : nullptr;
            if (!victim || !source || (a.target_card_id() != -1 && !target)) {
                continue;
            }
            if (const Server_Card *line = effectsupport::unreadPreventionExtra(
                    game, library, source, a.source_player_id(), victim, target, a.amount())) {
                refuse(QStringLiteral("%1 does something more when it prevents damage, but the damage from %2 can't be "
                                      "prevented; send the damage by hand")
                           .arg(nameOf(line), nameOf(source)),
                       a.source_player_id(), source->getId());
            }
        }
        bool refused = false;
        for (const Plan::Issue &issue : out.issue()) {
            refused |= issue.severity() == Plan::Issue::REFUSED;
        }
        out.set_can_deal(!refused);
        QList<int> dealt;
        if (cmd.preview()) {
            // The totals say what will happen, so they count what other cards do to the damage (#4188, #4189).
            dealt = dealtAmounts(game, library, out);
            for (int i = 0; i < dealt.size(); ++i) {
                const CombatAssignment &a = out.assignment(i);
                if (dealt[i] != a.amount()) {
                    addIssue(out, Plan::Issue::INFO, a.source_player_id(), a.source_card_id(),
                             QStringLiteral("other effects change %1's %2 damage to %3 to %4")
                                 .arg(nameOf(tableCard(game, a.source_player_id(), a.source_card_id())))
                                 .arg(a.amount())
                                 .arg(victimNameOf(game, a))
                                 .arg(dealt[i]));
                }
            }
        }
        fillTotals(out, toxicOwed, dealt);
    };

    if (state.getDamageStep() >= 2) {
        refuse(QStringLiteral("combat damage was already dealt"));
    }
    if (!state.getAttackersConfirmed()) {
        refuse(QStringLiteral("confirm the attackers first"));
    } else if (!state.getBlockersConfirmed()) {
        refuse(QStringLiteral("confirm the blockers first"));
    }
    if (game->getActivePhase() != combat::DECLARE_BLOCKERS_PHASE &&
        game->getActivePhase() != combat::DECLARE_BLOCKERS_PHASE + 1) {
        refuse(QStringLiteral("combat damage is dealt in the declare blockers or combat damage step"));
    }
    if (state.getAttacks().isEmpty()) {
        refuse(QStringLiteral("there are no attackers"));
    }
    if (out.issue_size() > 0) {
        finish();
        return;
    }

    const StepInfo info = stepOf(game, library);
    out.set_step(info.step);
    const int damageStepBefore = state.getDamageStep();
    const bool commanderRules = game->getCommanderRules();

    // A replacement or prevention effect the server can't apply may change any of this damage. One that only
    // concerns its own card matters when that card is in the combat.
    if (cmd.assignments_size() == 0) {
        // Who is dealt the damage is decided later, so the lines are asked about each creature that may deal it.
        QList<effectsupport::DamageParties> hits;
        const auto deals = [&](int playerId, int cardId) {
            hits.append({serverrules::tableCard(game, playerId, cardId), playerId, nullptr, nullptr, true});
        };
        for (const CombatAttack &attack : state.getAttacks()) {
            deals(attack.attackerPlayerId, attack.attackerCardId);
            for (const auto &blocker : attack.blockers) {
                deals(blocker.first, blocker.second);
            }
        }
        for (Server_AbstractPlayer *each : game->getPlayers()) {
            auto *owner = qobject_cast<Server_Player *>(each);
            if (!owner || owner->getConceded()) {
                continue;
            }
            for (const Server_Card *permanent : serverrules::permanentsOf(owner)) {
                const rules::CardFace *face =
                    permanent->getFaceDown() ? nullptr : serverrules::faceOf(library, permanent);
                const bool participant = inCombat(state, owner->getPlayerId(), permanent->getId());
                for (const rules::ScriptAbility &r : face ? face->replacements : QList<rules::ScriptAbility>()) {
                    const rules::ReplacementSpec spec = rules::ReplacementSpec::parse(*face, r);
                    if (spec.kind != rules::ReplacementSpec::Unsupported ||
                        !(spec.events & rules::ReplacementSpec::DamageEvent)) {
                        continue;
                    }
                    const bool concerned =
                        spec.selfOnly ? participant : std::any_of(hits.cbegin(), hits.cend(), [&](const auto &hit) {
                            return !effectsupport::damageLineRuledOut(library, spec, owner, permanent,
                                                                      QStringLiteral("Battlefield"), hit);
                        });
                    if (concerned) {
                        refuse(QStringLiteral("%1 has a damage replacement effect; send the damage by hand")
                                   .arg(nameOf(permanent)),
                               owner->getPlayerId(), permanent->getId());
                        break;
                    }
                }
            }
        }
    }

    // Describes how one creature's damage to a player is applied.
    auto describeDamage = [&](const Server_Card *card, Server_Player *victim, int amount, bool infect, bool lifelink) {
        CombatAssignment *a = out.add_assignment();
        a->set_source_card_id(card->getId());
        a->set_target_player_id(victim->getPlayerId());
        a->set_target_card_id(-1);
        a->set_amount(amount);
        a->set_poison(infect);
        a->set_lifelink(lifelink);
        // Infect damage from a commander is still commander damage (CR 903.10a); it just doesn't cost life.
        a->set_commander(commanderRules && card->isCommander() && victim->getCommanderDamageCounterId(card) != -1);
        return a;
    };
    // Describes one creature's damage to another creature, marking it lethal when it is.
    // t8-542: Infect/Wither damage to a creature is dealt as -1/-1 counters (CR 120.3d), so the counters, not
    // marked damage, decide lethality: the displayed toughness already counts the counters on it.
    auto describeCreatureDamage = [&](int sourcePid, const Server_Card *source, int targetPid,
                                      const Server_Card *target, int amount, bool deathtouch, bool lifelink,
                                      bool asCounters) {
        CombatAssignment *a = out.add_assignment();
        a->set_source_player_id(sourcePid);
        a->set_source_card_id(source->getId());
        a->set_target_player_id(targetPid);
        a->set_target_card_id(target->getId());
        a->set_amount(amount);
        a->set_deathtouch(deathtouch);
        a->set_lifelink(lifelink);
        int toughness = 0;
        const bool toughnessKnown = creaturedamage::toughnessOf(library, target, toughness);
        a->set_lethal(amount > 0 && (toughnessKnown || deathtouch) &&
                      creaturedamage::lethalVerdict(library, target, target->getDamage() + amount, toughness, amount,
                                                    deathtouch,
                                                    target->getDamage()) == creaturedamage::LethalVerdict::Lethal);
        return a;
    };
    // Whether the server can apply @p source's damage to the creature @p target; refuses and names the card if not.
    auto creatureDamageOk = [&](int sourcePid, const Server_Card *source,
                                const effectsupport::KeywordDamage &sourceKind, int targetPid,
                                const Server_Card *target) {
        // t8-542: Infect and Wither damage to a creature lands as -1/-1 counters; a counter replacement the
        // server can't apply is refused before anything changes, as a fight does.
        if (sourceKind.minusCounters) {
            const QString blocked = combatCounterRefusal(
                library, serverrules::livePlayers(game),
                effectsupport::CounterPlacement::onCard(target, findLivePlayer(game, targetPid), QStringLiteral("M1M1"),
                                                        findLivePlayer(game, sourcePid)));
            if (!blocked.isEmpty()) {
                refuse(blocked, targetPid, target->getId());
                return false;
            }
        }
        // KW-PROTECTION: damage from a source the creature has protection from is prevented when it is applied; a
        // protection quality the server can't decide is left to the players.
        if (protectedFrom(library, target, source) == rules::Match::Unknown &&
            !effectsupport::damageCantBePrevented(game, library, source, sourcePid, true, target)) {
            refuse(QStringLiteral("%1 has protection that isn't checked; send the damage to it by hand")
                       .arg(nameOf(target)),
                   targetPid, target->getId());
            return false;
        }
        return true;
    };

    if (cmd.assignments_size() > 0) {
        // Numbers sent by hand are held to CR 510.1: each creature assigns damage equal to its power, among what it
        // attacks or blocks. What the damage does (lifelink, infect, deathtouch) is read from the server's cards;
        // the flags the client sent are ignored.
        using Creature = QPair<int, int>;
        struct Source
        {
            const Server_Card *card = nullptr;
            const CombatAttack *attack = nullptr; ///< its own attack; null for a blocker
            QList<Creature> mayDamage;            ///< creatures and attacked permanents it may assign to
            bool mayDamagePlayer = false;
            int playerId = -1; ///< the defending player, when mayDamagePlayer
            bool deals = false;
            bool powerKnown = false;
            int power = 0;
            bool mayAssignNothing = false;
            qint64 total = 0;
            qint64 toDefender = 0;
            int targets = 0;
            bool toOtherCreature = false; ///< a creature only a "to a creature" keyword lets it damage
        };
        QMap<Creature, Source> sources;
        const auto addSource = [&](Creature key, const CombatAttack *attack) {
            const Server_Card *card = tableCard(game, key.first, key.second);
            if (!card || sources.contains(key)) {
                return;
            }
            Source &source = sources[key];
            source.card = card;
            source.attack = attack;
            source.deals = dealsInStep(combatKeywordsOf(library, card), info.step, damageStepBefore,
                                       state.getDealtFirstStrike(), key);
            source.powerKnown = combatDamageOf(game, library, card, key.first, source.power);
            source.power = qMax(0, source.power);
        };
        for (const CombatAttack &attack : state.getAttacks()) {
            addSource({attack.attackerPlayerId, attack.attackerCardId}, &attack);
            for (const auto &blocker : attack.blockers) {
                addSource(blocker, nullptr);
            }
        }
        for (const CombatAttack &attack : state.getAttacks()) {
            const Creature attacker{attack.attackerPlayerId, attack.attackerCardId};
            for (const auto &blocker : attack.blockers) {
                if (sources.contains(attacker) && sources.contains(blocker)) {
                    sources[blocker].mayDamage.append(attacker);
                }
            }
        }
        for (auto it = sources.begin(); it != sources.end(); ++it) {
            Source &source = it.value();
            if (!source.attack) {
                continue;
            }
            const CombatAttack &attack = *source.attack;
            const QStringList keywords = combatKeywordsOf(library, source.card);
            const bool divideAny = attack.defenderCardId == -1 && keywords.contains(kDivideAnyKeyword);
            const bool toCreature =
                attack.defenderCardId == -1 && !attack.blocked && keywords.contains(kUnblockedToCreatureKeyword);
            bool optional = false;
            const bool asUnblocked =
                attack.blocked && combatAssignsAsUnblocked(game, library, source.card, it.key().first, &optional);
            const bool mustPassBlockers = asUnblocked && !optional;
            int blockersLeft = 0;
            for (const auto &blocker : attack.blockers) {
                if (!tableCard(game, blocker.first, blocker.second)) {
                    continue;
                }
                ++blockersLeft;
                if (!mustPassBlockers) {
                    source.mayDamage.append(blocker);
                }
            }
            Server_Player *defender = findLivePlayer(game, attack.defenderPlayerId);
            const bool defenderThere = attack.defenderCardId == -1
                                           ? defender != nullptr
                                           : tableCard(game, attack.defenderPlayerId, attack.defenderCardId) != nullptr;
            const bool reachesDefender =
                !attack.blocked || asUnblocked || divideAny || keywords.contains(QStringLiteral("Trample"));
            if (reachesDefender && defenderThere) {
                if (attack.defenderCardId == -1) {
                    source.mayDamagePlayer = true;
                    source.playerId = attack.defenderPlayerId;
                } else {
                    source.mayDamage.append({attack.defenderPlayerId, attack.defenderCardId});
                }
            }
            // A blocked attacker whose blockers are gone deals nothing unless it takes an optional way around them.
            source.mayAssignNothing = attack.blocked && blockersLeft == 0 && asUnblocked && optional;
            QList<const Server_Card *> creatures;
            if ((divideAny || toCreature) && defender && creaturesOf(library, defender, creatures)) {
                for (const Server_Card *creature : creatures) {
                    const Server_CardZone *zone = creature->getZone();
                    const Creature key{zone && zone->getPlayer() ? zone->getPlayer()->getPlayerId()
                                                                 : attack.defenderPlayerId,
                                       creature->getId()};
                    if (!source.mayDamage.contains(key)) {
                        source.mayDamage.append(key);
                    }
                }
            }
        }

        QSet<QPair<Creature, Creature>> pairs;
        QMap<Creature, qint64> assignedTo;
        QSet<Creature> deathtouched;
        for (const CombatAssignment &given : cmd.assignments()) {
            const Creature key{given.source_player_id(), given.source_card_id()};
            const int pid = key.first;
            const int cid = key.second;
            const auto found = sources.find(key);
            if (found == sources.end()) {
                refuse(QStringLiteral("a source of damage is not in this combat"), pid, cid);
                continue;
            }
            Source &source = found.value();
            const Server_Card *card = source.card;
            const int amount = given.amount();
            if (amount < 0) {
                refuse(QStringLiteral("%1 can't deal negative damage").arg(nameOf(card)), pid, cid);
                continue;
            }
            if (amount > MAX_COUNTER_VALUE && (!source.powerKnown || amount > source.power)) {
                refuse(QStringLiteral("%1 can't deal that much damage").arg(nameOf(card)), pid, cid);
                continue;
            }
            if (amount > 0 && !source.deals) {
                refuse(QStringLiteral("%1 deals no damage in this combat damage step").arg(nameOf(card)), pid, cid);
                continue;
            }
            const bool toPlayer = given.target_card_id() == -1;
            const Creature target{given.target_player_id(), given.target_card_id()};
            Server_Player *victim = findLivePlayer(game, given.target_player_id());
            if (toPlayer && !victim) {
                refuse(QStringLiteral("%1 deals damage to a player who is not in the game").arg(nameOf(card)), pid,
                       cid);
                continue;
            }
            const bool legal = toPlayer ? source.mayDamagePlayer && source.playerId == target.first
                                        : source.mayDamage.contains(target);
            const Server_Card *targetCard = toPlayer ? nullptr : tableCard(game, target.first, target.second);
            if (!legal || (!toPlayer && !targetCard)) {
                refuse(QStringLiteral("%1 can't assign combat damage there: it isn't attacking or blocking it")
                           .arg(nameOf(card)),
                       pid, cid);
                continue;
            }
            if (pairs.contains({key, target})) {
                refuse(QStringLiteral("%1 assigns damage to the same target twice").arg(nameOf(card)), pid, cid);
                continue;
            }
            pairs.insert({key, target});
            source.total += amount;
            const effectsupport::KeywordDamage kind = effectsupport::keywordDamageOf(combatKeywordsOf(library, card));
            if (amount > 0) {
                ++source.targets;
                if (!toPlayer) {
                    assignedTo[target] += amount;
                    if (kind.deathtouch) {
                        deathtouched.insert(target);
                    }
                    source.toOtherCreature |= source.attack && !inCombat(state, target.first, target.second) &&
                                              !attackedPermanent(state, target.first, target.second);
                }
                if (source.attack &&
                    (toPlayer || target == Creature{source.attack->defenderPlayerId, source.attack->defenderCardId})) {
                    source.toDefender += amount;
                }
            }
            if (!toPlayer) {
                bool kindKnown = false;
                serverrules::damageCounterKind(library, targetCard, kindKnown);
                if (!kindKnown) {
                    gaplog::noteResolveGap(game, QStringLiteral("refused:combat-damage"), nameOf(targetCard), {}, {},
                                           QStringLiteral("attacked permanent type unreadable"),
                                           QStringLiteral("combat"));
                    refuse(QStringLiteral("can't tell how damage to %1 is applied; send the damage by hand")
                               .arg(nameOf(targetCard)),
                           target.first, target.second);
                    continue;
                }
                describeCreatureDamage(pid, card, target.first, targetCard, amount, kind.deathtouch, kind.lifelink,
                                       kind.minusCounters);
                continue;
            }
            if (kind.poison && victim->getPoisonCounterId() == -1) {
                refuse(QStringLiteral("%1 has no poison counter").arg(victim->getPlayerName()), pid, cid);
                continue;
            }
            CombatAssignment *a = describeDamage(card, victim, amount, kind.poison, kind.lifelink);
            a->set_source_player_id(pid);
            a->set_trample_over(source.attack && source.attack->blocked &&
                                combatKeywordsOf(library, card).contains(QStringLiteral("Trample")));
            // CR 702.164c: toxic adds poison to combat damage dealt to a player, however it was assigned.
            int toxic = 0;
            const bool toxicRead = toxicOf(combatKeywordsOf(library, card), toxic);
            if (amount > 0 && !toxicRead) {
                addIssue(out, Plan::Issue::INFO, pid, cid,
                         QStringLiteral("%1 has toxic with an amount the server can't read: add the poison by hand")
                             .arg(nameOf(card)));
            } else if (amount > 0 && toxic > 0) {
                if (victim->getPoisonCounterId() == -1) {
                    refuse(QStringLiteral("%1 has no poison counter").arg(victim->getPlayerName()), pid, cid);
                    continue;
                }
                toxicOwed[victim->getPlayerId()] += toxic;
                addIssue(out, Plan::Issue::INFO, pid, cid,
                         QStringLiteral("%1 has toxic: %2 gets %3 poison counter(s) if it takes the damage")
                             .arg(nameOf(card), victim->getPlayerName())
                             .arg(toxic));
            }
        }

        for (auto it = sources.cbegin(); it != sources.cend(); ++it) {
            const Source &source = it.value();
            const int pid = it.key().first;
            const int cid = it.key().second;
            const bool hasRecipient = source.mayDamagePlayer || !source.mayDamage.isEmpty();
            const int owed = source.deals && hasRecipient ? source.power : 0;
            if (source.powerKnown && source.total != owed && !(source.mayAssignNothing && source.total == 0)) {
                refuse(QStringLiteral("%1 assigns %2 combat damage, not %3")
                           .arg(nameOf(source.card))
                           .arg(source.total)
                           .arg(owed),
                       pid, cid);
            } else if (source.total > qMax(source.power, MAX_COUNTER_VALUE)) {
                refuse(QStringLiteral("%1 can't deal that much damage").arg(nameOf(source.card)), pid, cid);
            }
            if (!source.attack) {
                continue;
            }
            const QStringList keywords = combatKeywordsOf(library, source.card);
            if (source.toOtherCreature && source.targets > 1 && !keywords.contains(kDivideAnyKeyword)) {
                refuse(
                    QStringLiteral("%1 assigns all its damage to that creature or none of it").arg(nameOf(source.card)),
                    pid, cid);
            }
            if (!source.attack->blocked || source.toDefender == 0 || keywords.contains(kDivideAnyKeyword)) {
                continue;
            }
            // "As though it weren't blocked" is all or nothing (CR 609.4): a choice not taken for all of the damage is
            // not taken, so what gets past the blockers has to trample over them.
            bool optional = false;
            const bool asUnblocked = combatAssignsAsUnblocked(game, library, source.card, pid, &optional);
            if (asUnblocked && (!optional || source.toDefender == source.total)) {
                continue;
            }
            if (!keywords.contains(QStringLiteral("Trample"))) {
                refuse(QStringLiteral("%1 assigns all its damage as though it weren't blocked, or none of it")
                           .arg(nameOf(source.card)),
                       pid, cid);
                continue;
            }
            // CR 702.19b: a trampler reaches past its blockers only once each has been assigned lethal damage. A
            // banded block hands the division to the defending player, who owes none (CR 702.22j).
            if (groupHandsOverDamage(library, bandingGroupCards(game, source.attack->blockers))) {
                continue;
            }
            const bool deathtouch = effectsupport::keywordDamageOf(keywords).deathtouch;
            for (const auto &blocker : source.attack->blockers) {
                const Server_Card *blockerCard = tableCard(game, blocker.first, blocker.second);
                int toughness = 0;
                if (!blockerCard || deathtouched.contains(blocker) ||
                    !creaturedamage::toughnessOf(library, blockerCard, toughness)) {
                    continue;
                }
                int need = qMax(0, toughness - blockerCard->getDamage());
                if (deathtouch) {
                    need = qMin(need, 1);
                }
                if (assignedTo.value(blocker) < need) {
                    refuse(QStringLiteral("%1 must assign %2 lethal damage before any tramples over")
                               .arg(nameOf(source.card), nameOf(blockerCard)),
                           pid, cid);
                    break;
                }
            }
        }
        finish();
        return;
    }

    for (const CombatAttack &attack : state.getAttacks()) {
        const int pid = attack.attackerPlayerId;
        const int cid = attack.attackerCardId;
        const Server_Card *card = tableCard(game, pid, cid);
        if (!card) {
            continue;
        }
        const QStringList keywords = combatKeywordsOf(library, card);

        // BANDING (CR 702.22j): the defending player divides the damage of an attacker blocked by a creature with
        // banding (or by a "bands with other" pair) among its blockers (askDivision asks them). Such an attacker with
        // trample is the one shape left by hand.
        if (attack.blocked && keywords.contains(QStringLiteral("Trample")) &&
            groupHandsOverDamage(library, bandingGroupCards(game, attack.blockers))) {
            gaplog::noteResolveGap(game, QStringLiteral("refused:combat-damage"), nameOf(card), {}, {},
                                   QStringLiteral("attacker blocked by banding with trample"),
                                   QStringLiteral("combat"));
            refuse(QStringLiteral("%1 is blocked by banding and tramples, so the defending player assigns its "
                                  "damage; send the damage by hand")
                       .arg(nameOf(card)),
                   pid, cid);
            continue;
        }

        // Each blocker that deals damage in this step deals all of it to the attacker it blocks.
        QList<QPair<int, const Server_Card *>> blockers; // (player id, card) still on the battlefield
        for (const auto &blocker : attack.blockers) {
            const Server_Card *blockerCard = tableCard(game, blocker.first, blocker.second);
            if (!blockerCard) {
                continue;
            }
            blockers.append({blocker.first, blockerCard});
            if (state.blockedCreatureCount(blocker.first, blocker.second) > 1) {
                continue; // its damage is divided once, after the attackers
            }
            const QStringList blockerKeywords = combatKeywordsOf(library, blockerCard);
            if (!dealsInStep(blockerKeywords, info.step, damageStepBefore, state.getDealtFirstStrike(), blocker)) {
                continue;
            }
            int blockerPower = 0;
            if (!combatDamageOf(game, library, blockerCard, blocker.first, blockerPower)) {
                refuse(QStringLiteral("%1 has no usable power (P/T \"%2\"); send the damage by hand")
                           .arg(nameOf(blockerCard), blockerCard->getPT()),
                       blocker.first, blocker.second);
                continue;
            }
            const effectsupport::KeywordDamage blockerKind = effectsupport::keywordDamageOf(blockerKeywords);
            if (blockerPower <= 0 || !creatureDamageOk(blocker.first, blockerCard, blockerKind, pid, card)) {
                continue;
            }
            describeCreatureDamage(blocker.first, blockerCard, pid, card, blockerPower, blockerKind.deathtouch,
                                   blockerKind.lifelink, blockerKind.minusCounters);
        }

        if (!dealsInStep(keywords, info.step, damageStepBefore, state.getDealtFirstStrike(), {pid, cid})) {
            continue;
        }
        int power = 0;
        if (!combatDamageOf(game, library, card, pid, power)) {
            refuse(QStringLiteral("%1 has no usable power (P/T \"%2\"); send the damage by hand")
                       .arg(nameOf(card), card->getPT()),
                   pid, cid);
            continue;
        }
        const bool trample = keywords.contains(QStringLiteral("Trample"));
        const effectsupport::KeywordDamage keywordDamage = effectsupport::keywordDamageOf(keywords);
        const bool deathtouch = keywordDamage.deathtouch;
        const bool lifelink = keywordDamage.lifelink;
        const bool asCounters = keywordDamage.minusCounters;

        // A blocked attacker divides its damage among its blockers (rule 510.1c): by default lethal damage to
        // each in the order they blocked and the rest to the last one, or with trample to the player.
        int toDefender = qMax(0, power);
        // AssignCombatDamageAsUnblocked: a supported mandatory static sends all of the attacker's combat damage to the
        // defender (while blockers still deal their combat damage to the attacker). An `Optional$ True` one applies
        // when its controller chose it (askUnblocked).
        // KW-COMBAT-DIVISION: the controller's own division among the defending player and creatures replaces the
        // default; the blockers still deal their damage to the attacker (above).
        const QList<int> kwAmounts = keywordDivision.value({pid, cid});
        const QList<QPair<int, int>> kwTargets = keywordDivisionTargets.value({pid, cid});
        const bool kwDivided = power > 0 && !kwAmounts.isEmpty() && attack.defenderCardId == -1;
        const bool asUnblocked =
            attack.blocked && power > 0 &&
            (combatAssignsAsUnblocked(game, library, card, pid) ||
             unblockedChosen.contains(QPair<int, int>(pid, cid)) || kwDivided ||
             // Blockers all gone: a "divided as you choose" attacker may still hit the player.
             (blockers.isEmpty() && attack.defenderCardId == -1 && keywords.contains(kDivideAnyKeyword)));
        if (kwDivided) {
            int total = 0;
            for (int n : kwAmounts) {
                total += n;
            }
            bool fits = kwAmounts.size() == kwTargets.size() + 1 && total == power;
            for (int i = 0; fits && i < kwTargets.size(); ++i) {
                fits = tableCard(game, kwTargets[i].first, kwTargets[i].second) != nullptr;
            }
            if (!fits) {
                refuse(QStringLiteral("the chosen division for %1 no longer fits; send the damage by hand")
                           .arg(nameOf(card)),
                       pid, cid);
                continue;
            }
            bool damageOk = true;
            for (int i = 0; i < kwTargets.size(); ++i) {
                if (kwAmounts[i + 1] > 0) {
                    damageOk &= creatureDamageOk(pid, card, keywordDamage, kwTargets[i].first,
                                                 tableCard(game, kwTargets[i].first, kwTargets[i].second));
                }
            }
            if (!damageOk) {
                continue;
            }
            for (int i = 0; i < kwTargets.size(); ++i) {
                if (kwAmounts[i + 1] > 0) {
                    describeCreatureDamage(pid, card, kwTargets[i].first,
                                           tableCard(game, kwTargets[i].first, kwTargets[i].second), kwAmounts[i + 1],
                                           deathtouch, lifelink, asCounters);
                }
            }
            toDefender = kwAmounts[0];
            if (toDefender <= 0) {
                continue;
            }
        } else if (attack.blocked && !asUnblocked) {
            toDefender = 0;
            if (blockers.isEmpty()) {
                if (!trample) {
                    if (power > 0) {
                        addIssue(out, Plan::Issue::INFO, pid, cid,
                                 QStringLiteral("%1 was blocked and its blockers are gone; it deals no damage")
                                     .arg(nameOf(card)));
                    }
                    continue;
                }
                toDefender = qMax(0, power);
            } else if (power > 0) {
                bool ok = true;
                for (const auto &blocker : blockers) {
                    ok &= creatureDamageOk(pid, card, keywordDamage, blocker.first, blocker.second);
                }
                if (!ok) {
                    continue;
                }
                QList<int> amounts;
                const QList<int> chosen = divisionChosen.value({pid, cid});
                if (!chosen.isEmpty()) {
                    amounts = chosen;
                    int total = 0;
                    for (int n : amounts) {
                        total += n;
                    }
                    if (amounts.size() != blockers.size() || total > power) {
                        refuse(QStringLiteral("the chosen division for %1 no longer fits; send the damage by hand")
                                   .arg(nameOf(card)),
                               pid, cid);
                        continue;
                    }
                    if (!trample && total < power) {
                        amounts.last() += power - total; // the rest goes to the last blocker
                    }
                    toDefender = trample ? qMax(0, power - total) : 0;
                } else if (blockers.size() == 1 && !trample) {
                    amounts.append(power);
                } else {
                    QList<int> lethal;
                    for (const auto &blocker : blockers) {
                        int toughness = 0;
                        if (!creaturedamage::toughnessOf(library, blocker.second, toughness)) {
                            refuse(QStringLiteral("%1's toughness is not known; divide %2's damage by hand")
                                       .arg(nameOf(blocker.second), nameOf(card)),
                                   pid, cid);
                            ok = false;
                            break;
                        }
                        int need = qMax(0, toughness - blocker.second->getDamage());
                        if (deathtouch) {
                            need = qMin(need, 1);
                        }
                        lethal.append(need);
                    }
                    if (!ok) {
                        continue;
                    }
                    int remaining = power;
                    for (int need : lethal) {
                        const int amount = qMin(remaining, need);
                        amounts.append(amount);
                        remaining -= amount;
                    }
                    if (remaining > 0) {
                        if (trample) {
                            toDefender = remaining;
                        } else {
                            amounts.last() += remaining;
                        }
                    }
                    if (blockers.size() > 1) {
                        addIssue(out, Plan::Issue::INFO, pid, cid,
                                 QStringLiteral("%1's damage is divided by default: lethal damage to each blocker in "
                                                "the order they blocked, the rest to %2; send assignments to divide "
                                                "it differently")
                                     .arg(nameOf(card),
                                          trample ? QStringLiteral("the defender") : nameOf(blockers.last().second)));
                    }
                }
                for (int i = 0; i < blockers.size(); ++i) {
                    if (amounts.at(i) > 0) {
                        describeCreatureDamage(pid, card, blockers.at(i).first, blockers.at(i).second, amounts.at(i),
                                               deathtouch, lifelink, asCounters);
                    }
                }
            }
            if (toDefender <= 0) {
                continue;
            }
        }

        if (attack.defenderCardId != -1) {
            const Server_Card *target = tableCard(game, attack.defenderPlayerId, attack.defenderCardId);
            if (!target) {
                addIssue(
                    out, Plan::Issue::INFO, pid, cid,
                    QStringLiteral("%1's attacked permanent is gone; it deals no combat damage").arg(nameOf(card)));
                continue;
            }
            bool kindKnown = false;
            const QString counterKind = serverrules::damageCounterKind(library, target, kindKnown);
            if (!kindKnown || counterKind.isEmpty()) {
                gaplog::noteResolveGap(game, QStringLiteral("refused:combat-damage"), nameOf(target), {}, {},
                                       QStringLiteral("attacked permanent is not a plain planeswalker or battle"),
                                       QStringLiteral("combat"));
                refuse(QStringLiteral("can't tell how damage to %1 is applied; send the damage by hand")
                           .arg(nameOf(target)),
                       attack.defenderPlayerId, attack.defenderCardId);
                continue;
            }
            // Infect and wither only remove counters here (CR 120.3c, 120.3h); damage to a permanent is never commander
            // damage, and lifelink still gains life.
            CombatAssignment *a = out.add_assignment();
            a->set_source_player_id(pid);
            a->set_source_card_id(cid);
            a->set_target_player_id(attack.defenderPlayerId);
            a->set_target_card_id(attack.defenderCardId);
            a->set_amount(toDefender);
            a->set_lifelink(lifelink);
            a->set_deathtouch(deathtouch);
            continue;
        }
        Server_Player *victim = findLivePlayer(game, attack.defenderPlayerId);
        if (!victim) {
            continue;
        }
        int toxic = 0;
        if (!toxicOf(keywords, toxic)) {
            gaplog::noteResolveGap(game, QStringLiteral("refused:combat-damage"), nameOf(card), {}, {},
                                   QStringLiteral("toxic amount is not a plain number"), QStringLiteral("combat"));
            refuse(QStringLiteral("%1 has toxic with an amount the server can't read; send the damage by hand")
                       .arg(nameOf(card)),
                   pid, cid);
            continue;
        }
        const bool infect = keywordDamage.poison;
        if (toxic > 0 && victim->getPoisonCounterId() == -1) {
            refuse(QStringLiteral("%1 has no poison counter").arg(victim->getPlayerName()), pid, cid);
            continue;
        }
        if (infect && victim->getPoisonCounterId() == -1) {
            refuse(QStringLiteral("%1 has no poison counter").arg(victim->getPlayerName()), pid, cid);
            continue;
        }
        if (toDefender <= 0) {
            continue;
        }
        // #2992: a counter line the server can't apply to the poison counters keeps the damage by hand.
        if (infect || toxic > 0) {
            const QString blocked = combatCounterRefusal(
                library, serverrules::livePlayers(game),
                effectsupport::CounterPlacement::onPlayer(victim, QStringLiteral("poison"), findLivePlayer(game, pid)));
            if (!blocked.isEmpty()) {
                refuse(blocked, pid, cid);
                continue;
            }
        }
        CombatAssignment *a = describeDamage(card, victim, toDefender, infect, lifelink);
        a->set_source_player_id(pid);
        a->set_trample_over(attack.blocked && !asUnblocked);
        if (toxic > 0) {
            toxicOwed[victim->getPlayerId()] += toxic;
            addIssue(out, Plan::Issue::INFO, pid, cid,
                     QStringLiteral("%1 has toxic: %2 gets %3 poison counter(s) if it takes the damage")
                         .arg(nameOf(card), victim->getPlayerName())
                         .arg(toxic));
        }
        if (commanderRules && card->isCommander() && !a->commander()) {
            addIssue(out, Plan::Issue::INFO, pid, cid,
                     QStringLiteral("%1 has no commander damage counter against %2; the damage is plain life loss")
                         .arg(nameOf(card), victim->getPlayerName()));
        }
    }

    // A creature blocking several attackers divides its damage among them (rule 510.1d): by default lethal damage
    // to each in attack order and the rest to the last one.
    QSet<QPair<int, int>> divided;
    for (const CombatAttack &first : state.getAttacks()) {
        for (const auto &key : first.blockers) {
            if (divided.contains(key) || state.blockedCreatureCount(key.first, key.second) < 2) {
                continue;
            }
            divided.insert(key);
            const Server_Card *blocker = tableCard(game, key.first, key.second);
            if (!blocker) {
                continue;
            }
            const QStringList keywords = combatKeywordsOf(library, blocker);
            if (!dealsInStep(keywords, info.step, damageStepBefore, state.getDealtFirstStrike(), key)) {
                continue;
            }
            int power = 0;
            if (!combatDamageOf(game, library, blocker, key.first, power)) {
                refuse(QStringLiteral("%1 has no usable power (P/T \"%2\"); send the damage by hand")
                           .arg(nameOf(blocker), blocker->getPT()),
                       key.first, key.second);
                continue;
            }
            if (power <= 0) {
                continue;
            }
            const effectsupport::KeywordDamage keywordDamage = effectsupport::keywordDamageOf(keywords);
            const bool deathtouch = keywordDamage.deathtouch;
            const bool asCounters = keywordDamage.minusCounters;
            QList<QPair<int, const Server_Card *>> blocked; // (player id, attacker) still on the battlefield
            bool ok = true;
            for (const CombatAttack &attack : state.getAttacks()) {
                const Server_Card *attacker = attack.blockers.contains(key)
                                                  ? tableCard(game, attack.attackerPlayerId, attack.attackerCardId)
                                                  : nullptr;
                if (attacker) {
                    ok &= creatureDamageOk(key.first, blocker, keywordDamage, attack.attackerPlayerId, attacker);
                    blocked.append({attack.attackerPlayerId, attacker});
                }
            }
            if (!ok || blocked.isEmpty()) {
                continue;
            }
            QList<int> amounts;
            int remaining = power;
            const QList<int> bandChosen = blockerDivisionChosen.value(key);
            if (!bandChosen.isEmpty()) {
                int total = 0;
                for (int n : bandChosen) {
                    total += n;
                }
                if (bandChosen.size() != blocked.size() || total != power) {
                    refuse(QStringLiteral("the chosen division for %1 no longer fits; send the damage by hand")
                               .arg(nameOf(blocker)),
                           key.first, key.second);
                    continue;
                }
                amounts = bandChosen;
                remaining = 0;
            }
            const bool divisionKnown = !amounts.isEmpty();
            for (int i = 0; !divisionKnown && i < blocked.size(); ++i) {
                int need = remaining;
                if (i + 1 < blocked.size()) {
                    int toughness = 0;
                    if (!creaturedamage::toughnessOf(library, blocked.at(i).second, toughness)) {
                        refuse(QStringLiteral("%1's toughness is not known; divide %2's damage by hand")
                                   .arg(nameOf(blocked.at(i).second), nameOf(blocker)),
                               key.first, key.second);
                        ok = false;
                        break;
                    }
                    need = qMax(0, toughness - blocked.at(i).second->getDamage());
                    if (deathtouch) {
                        need = qMin(need, 1);
                    }
                }
                amounts.append(qMin(remaining, need));
                remaining -= amounts.last();
            }
            if (!ok) {
                continue;
            }
            if (blocked.size() > 1) {
                addIssue(out, Plan::Issue::INFO, key.first, key.second,
                         QStringLiteral("%1's damage is divided by default: lethal damage to each creature it blocks, "
                                        "the rest to the last; send assignments to divide it differently")
                             .arg(nameOf(blocker)));
            }
            for (int i = 0; i < blocked.size(); ++i) {
                if (amounts.at(i) > 0) {
                    describeCreatureDamage(key.first, blocker, blocked.at(i).first, blocked.at(i).second, amounts.at(i),
                                           deathtouch, keywordDamage.lifelink, asCounters);
                }
            }
        }
    }
    finish();
}

namespace
{
/// PREVENT-TOKEN: @p amount tokens of @p script for @p owner, as one CreateTokens undo step of the deal.
void makeOwedTokens(Server_Game *game,
                    const rules::CardScriptLibrary &library,
                    Server_Player *owner,
                    const QString &script,
                    int amount,
                    ResolveRecord &record,
                    GameEventStorage &ges,
                    QString &summary)
{
    Server_CardZone *table = owner ? owner->getZones().value(ZoneNames::TABLE) : nullptr;
    if (!table) {
        return;
    }
    QList<Server_Player *> players;
    for (Server_AbstractPlayer *each : game->getPlayers()) {
        if (auto *player = qobject_cast<Server_Player *>(each); player && !player->getConceded()) {
            players.append(player);
        }
    }
    effectsupport::TokenPlan plan;
    QString reason = effectsupport::planTokens(
        library, rules::LinkBuilder::db("Token").param("TokenScript", script).param("TokenAmount", amount).build(),
        plan);
    if (reason.isEmpty()) {
        reason = effectsupport::applyTokenReplacements(library, players, owner, plan);
    }
    if (!reason.isEmpty()) {
        summary += QStringLiteral("; %1").arg(reason); // the damage stays prevented
        return;
    }
    // B7: the tokens are made by the shared helper; the deal records them as one CreateTokens step.
    ResolveUndoStep step;
    step.kind = ResolveUndoStep::CreateTokens;
    step.playerId = owner->getPlayerId();
    for (const auto &[name, count] : plan.tokens) {
        const rules::TokenAppearance look = rules::tokenAppearance(library.findToken(name)->faces[0]);
        QList<ResolveUndoStep> made;
        for (Server_Card *token : effecthandlers::createTokens(ges, owner, table, look, name, count, &made)) {
            game->noteEntered(token);
        }
        for (const ResolveUndoStep &each : made) {
            step.createdTokenIds.append(each.createdTokenIds);
        }
    }
    record.steps.append(step);
}

/// Why @p plan can't be dealt, or an empty string.
QString refusalOf(const Plan &plan)
{
    if (plan.can_deal()) {
        return {};
    }
    for (const Plan::Issue &issue : plan.issue()) {
        if (issue.severity() == Plan::Issue::REFUSED) {
            return QString::fromStdString(issue.reason());
        }
    }
    return QStringLiteral("combat damage can't be dealt");
}

/// F2-7: true when something ahead of the permanents' lines stops all of this damage, as deal() applies it: an Effect
/// that makes tokens instead, Fog, or an Effect that prevents it.
bool stoppedOutright(Server_Game *game,
                     const rules::CardScriptLibrary &library,
                     const Server_Card *source,
                     int sourceControllerId,
                     Server_Player *victim,
                     Server_Card *victimCard,
                     int amount)
{
    if (effectsupport::effectTokenPrevention(game, library, source, sourceControllerId, victim, victimCard, amount)
            .controller) {
        return true;
    }
    const QList<EndOfTurnBuff> &buffs = game->getEotBuffs();
    const bool fogged =
        std::any_of(buffs.begin(), buffs.end(), [](const EndOfTurnBuff &buff) { return buff.combatFog; });
    if (fogged && !effectsupport::damageCantBePrevented(game, library, source, sourceControllerId, true, victimCard)) {
        return true;
    }
    QString byEffect;
    return effectsupport::effectPreventsDamage(game, library, source, sourceControllerId, victim, victimCard, amount,
                                               true, &byEffect);
}

using Removals = QMap<QPair<int, int>, damagecounters::Outcome>;

/// F2-7: what "prevent that damage and remove a +1/+1 counter" lines do to this deal, one outcome per creature: all the
/// damage of the step is one event (CR 510.2), so each line applies once to all of it. Choices go through @p cursor,
/// the active player's first (CR 101.4). Changes nothing. Returns why the damage can't be dealt, or an empty string;
/// with cursor.needed.valid there is a question to ask first.
QString planRemovals(Server_Game *game,
                     const rules::CardScriptLibrary &library,
                     const Plan &plan,
                     PromptCursor &cursor,
                     Removals &removals)
{
    QList<QPair<int, int>> order;
    QMap<QPair<int, int>, QList<damagecounters::Hit>> hits;
    for (const CombatAssignment &a : plan.assignment()) {
        Server_Player *victim = findLivePlayer(game, a.target_player_id());
        Server_Player *controller = findLivePlayer(game, a.source_player_id());
        const Server_Card *source = tableCard(game, a.source_player_id(), a.source_card_id());
        Server_Card *card =
            a.target_card_id() != -1 ? tableCard(game, a.target_player_id(), a.target_card_id()) : nullptr;
        if (a.amount() <= 0 || !victim || !controller || !source || !damagecounters::lineActive(library, card) ||
            stoppedOutright(game, library, source, controller->getPlayerId(), victim, card, a.amount())) {
            continue;
        }
        const QPair<int, int> key(victim->getPlayerId(), card->getId());
        if (!hits.contains(key)) {
            order.append(key);
        }
        hits[key].append({source, controller->getPlayerId(), static_cast<int>(a.amount())});
    }
    for (Server_Player *victim : effectsupport::inTurnOrderFrom(game, serverrules::livePlayers(game),
                                                                findLivePlayer(game, game->getActivePlayer()), false)) {
        for (const auto &key : order) {
            if (key.first != victim->getPlayerId()) {
                continue;
            }
            const QList<damagecounters::Hit> dealtTo = hits.value(key);
            // Each shield with the hits it can stop: one tied to a source stops only that source's damage.
            QList<damagecounters::Shield> spentShields;
            QList<damagecounters::Shield> shields;
            for (const EndOfTurnBuff &buff : game->getEotBuffs()) {
                if (buff.preventAmount <= 0 ||
                    (!buff.preventAnyVictim && (buff.targetPlayerId != key.first || buff.targetCardId != key.second))) {
                    continue;
                }
                damagecounters::Shield shield;
                shield.left = buff.preventAmount;
                shield.wholeEvent = buff.preventOnce && buff.preventAnyVictim;
                shield.once = buff.preventOnce;
                for (int i = 0; i < dealtTo.size(); ++i) {
                    if (Server_Game::preventShieldFrom(buff, dealtTo.at(i).source)) {
                        shield.covers.insert(i);
                    }
                }
                if (!shield.covers.isEmpty()) {
                    (buff.preventSpent ? spentShields : shields).append(shield);
                }
            }
            const damagecounters::Outcome outcome = damagecounters::decide(
                game, library, victim, tableCard(game, key.first, key.second), dealtTo, true, 0, 0,
                [&cursor](const PromptSpec &spec, QStringList &keys) { return cursor.ask(spec, keys); },
                spentShields + shields);
            if (!outcome.refusal.isEmpty()) {
                return outcome.refusal;
            }
            if (outcome.asking) {
                return cursor.refusal;
            }
            if (outcome.applies) {
                removals.insert(key, outcome);
            }
        }
    }
    return cursor.wouldAsk() ? QString() : QStringLiteral("an earlier answer no longer fits the board");
}

/// Whether @p amounts assign @p power in order: no damage to a later blocker before an earlier one has lethal
/// (rule 510.1c), and with trample the remainder may go to the defender only when every blocker has lethal damage
/// (rule 702.19b).
bool divisionLegal(const QList<int> &amounts, const QList<int> &lethal, int power, bool trample)
{
    if (amounts.size() != lethal.size()) {
        return false;
    }
    int total = 0;
    bool allLethal = true;
    for (int i = 0; i < amounts.size(); ++i) {
        if (amounts[i] < 0) {
            return false;
        }
        total += amounts[i];
        if (amounts[i] < lethal[i]) {
            allLethal = false;
            for (int j = i + 1; j < amounts.size(); ++j) {
                if (amounts[j] > 0) {
                    return false;
                }
            }
        }
    }
    if (total > power) {
        return false;
    }
    return total == power || (trample && allLethal);
}

/// The legal divisions of @p power among blockers with @p lethal (rule 510.1c), at most 25; with @p trample the
/// rest goes to the defender. Empty when there are more.
QList<QList<int>> legalDivisions(int power, const QList<int> &lethal, bool trample)
{
    QList<QList<int>> out;
    QList<int> current;
    const int blockers = lethal.size();
    // Only assign in order and stop as soon as a blocker gets less than lethal: nothing may go to a later one,
    // and the trample remainder needs every blocker at lethal, so no power may be left over either. Pruning
    // here keeps the walk proportional to what it emits instead of trying every composition of power.
    std::function<void(int, int)> go = [&](int index, int left) {
        if (out.size() > 24) {
            return;
        }
        if (index == blockers) {
            // Every blocker got lethal damage on the way here, so the rest may go to the defender.
            if (left == 0 || trample) {
                out.append(current);
            }
            return;
        }
        for (int amount = 0; amount <= left; ++amount) {
            current.append(amount);
            if (amount < lethal[index]) {
                if (amount == left) {
                    QList<int> completed = current;
                    for (int j = index + 1; j < blockers; ++j) {
                        completed.append(0);
                    }
                    out.append(completed);
                }
            } else {
                go(index + 1, left - amount);
            }
            current.removeLast();
            if (out.size() > 24) {
                return;
            }
        }
    };
    go(0, power);
    return out;
}

/// Asks @p responderId to divide exactly @p power damage among @p recipients: one amount per recipient, each at
/// least 0, together @p power. The answer is checked by PromptCursor (and when it is submitted); the amounts land
/// in @p chosen. Returns a refusal, or an empty string when answered or when cursor.needed holds the question.
QString askDividePrompt(int responderId,
                        int power,
                        const QString &question,
                        const QList<PromptOption> &recipients,
                        QList<int> &chosen,
                        PromptCursor &cursor)
{
    chosen.clear();
    PromptSpec spec;
    spec.kind = PromptSpec::Divide;
    spec.responderId = responderId;
    spec.min = 0;
    spec.max = power;
    spec.total = power;
    spec.text = question;
    spec.options = recipients;
    const int count = int(spec.options.size());
    for (int i = 0; i < count; ++i) {
        spec.options[i].suggested = power / count + (i < power % count ? 1 : 0);
    }
    QStringList amountsText;
    if (!cursor.ask(spec, amountsText)) {
        return cursor.needed.valid ? QString() : cursor.refusal;
    }
    QList<int> amounts;
    for (const QString &text : amountsText) {
        amounts.append(text.toInt());
    }
    if (amounts.size() != count) {
        return QStringLiteral("that division is not one of the choices");
    }
    chosen = amounts;
    return {};
}
} // namespace

QString CombatResolver::askUnblocked(const Command_DealCombatDamage &cmd, PromptCursor &cursor)
{
    unblockedChosen.clear();
    if (cmd.assignments_size() > 0) {
        return {}; // the dealer sent the numbers
    }
    const CombatState &state = game->getCombat();
    const StepInfo info = stepOf(game, library);
    for (const CombatAttack &attack : state.getAttacks()) {
        const int pid = attack.attackerPlayerId;
        const Server_Card *card = tableCard(game, pid, attack.attackerCardId);
        bool optional = false;
        int power = 0;
        if (!card || !attack.blocked || !combatAssignsAsUnblocked(game, library, card, pid, &optional) || !optional ||
            !dealsInStep(combatKeywordsOf(library, card), info.step, state.getDamageStep(), state.getDealtFirstStrike(),
                         {pid, attack.attackerCardId}) ||
            !combatDamageOf(game, library, card, pid, power) || power <= 0) {
            continue;
        }
        const QString id = QStringLiteral(":%1:%2").arg(pid).arg(card->getId());
        PromptSpec spec =
            twoOptionPrompt(PromptSpec::PickMode, pid,
                            QStringLiteral("Assign %1's combat damage as though it weren't blocked?").arg(nameOf(card)),
                            QStringLiteral("unblocked") + id, QStringLiteral("blocked") + id,
                            QStringLiteral("Assign it as though %1 weren't blocked").arg(nameOf(card)),
                            QStringLiteral("Assign it among its blockers as usual"));
        spec.min = 1;
        spec.max = 1;
        for (PromptOption &option : spec.options) {
            option.playerId = pid;
            option.zoneName = ZoneNames::TABLE;
            option.cardId = card->getId();
        }
        QStringList keys;
        if (!cursor.ask(spec, keys)) {
            return cursor.needed.valid ? QString() : cursor.refusal;
        }
        if (keys.value(0) == spec.options.first().key) {
            unblockedChosen.insert({pid, card->getId()});
        }
    }
    return {};
}

QString CombatResolver::askKeywordDivision(const Command_DealCombatDamage &cmd, PromptCursor &cursor)
{
    keywordDivision.clear();
    keywordDivisionTargets.clear();
    if (cmd.assignments_size() > 0) {
        return {}; // the dealer sent the numbers
    }
    // The reads below share the caller's planning scope when there is one; a direct call still reads each defender
    // creature once instead of building a board index per creature.
    const serverrules::BoardEvalScope evalScope(game, library);
    const CombatState &state = game->getCombat();
    const StepInfo info = stepOf(game, library);
    for (const CombatAttack &attack : state.getAttacks()) {
        const int pid = attack.attackerPlayerId;
        const Server_Card *card = tableCard(game, pid, attack.attackerCardId);
        if (!card) {
            continue;
        }
        const QStringList keywords = combatKeywordsOf(library, card);
        const bool any = keywords.contains(kDivideAnyKeyword);
        const bool toCreature = !any && !attack.blocked && keywords.contains(kUnblockedToCreatureKeyword);
        int power = 0;
        if ((!any && !toCreature) || attack.defenderCardId != -1 ||
            !dealsInStep(keywords, info.step, state.getDamageStep(), state.getDealtFirstStrike(),
                         {pid, attack.attackerCardId}) ||
            !combatDamageOf(game, library, card, pid, power) || power <= 0) {
            continue;
        }
        Server_Player *defender = findLivePlayer(game, attack.defenderPlayerId);
        QList<const Server_Card *> creatures;
        if (!defender || !creaturesOf(library, defender, creatures)) {
            gaplog::noteResolveGap(game, QStringLiteral("refused:combat-damage"), nameOf(card), {}, {},
                                   QStringLiteral("division keyword with unreadable defender creatures"),
                                   QStringLiteral("combat"));
            return QStringLiteral("%1 may divide its damage, but the defender's creatures can't be read; send the "
                                  "damage by hand")
                .arg(nameOf(card));
        }
        if (creatures.isEmpty()) {
            continue; // only the player can take it: nothing to choose
        }
        // Index 0 is the defending player, then the creatures in battlefield order.
        if (any) {
            QList<PromptOption> recipients;
            PromptOption defenderOption;
            defenderOption.key = QStringLiteral("p%1").arg(attack.defenderPlayerId);
            defenderOption.label = defender->getPlayerName();
            defenderOption.playerId = attack.defenderPlayerId;
            recipients.append(defenderOption);
            for (const Server_Card *creature : creatures) {
                PromptOption option;
                option.key = effectsupport::cardOptionKey(creature);
                option.label = nameOf(creature);
                const Server_CardZone *zone = creature->getZone();
                option.playerId =
                    zone && zone->getPlayer() ? zone->getPlayer()->getPlayerId() : attack.defenderPlayerId;
                option.zoneName = ZoneNames::TABLE;
                option.cardId = creature->getId();
                recipients.append(option);
            }
            QList<int> amounts;
            const QString problem = askDividePrompt(
                pid, power,
                QStringLiteral("Divide %1's %2 combat damage among the defending player and their creatures")
                    .arg(nameOf(card))
                    .arg(power),
                recipients, amounts, cursor);
            if (!problem.isEmpty()) {
                return problem;
            }
            if (cursor.needed.valid) {
                return {};
            }
            QList<QPair<int, int>> targets;
            for (const Server_Card *creature : creatures) {
                targets.append({attack.defenderPlayerId, creature->getId()});
            }
            keywordDivision.insert({pid, card->getId()}, amounts);
            keywordDivisionTargets.insert({pid, card->getId()}, targets);
            continue;
        }
        // The unblocked-to-creature sentence offers the usual assignment (all to the player) or all to one creature.
        const QString prefix = QStringLiteral("kd:%1:%2:").arg(pid).arg(card->getId());
        const int recipients = int(creatures.size()) + 1;
        PromptSpec spec;
        spec.kind = PromptSpec::PickMode;
        spec.responderId = pid;
        spec.min = 1;
        spec.max = 1;
        spec.text = QStringLiteral("Assign %1's %2 combat damage to a creature instead?").arg(nameOf(card)).arg(power);
        for (int i = 0; i < recipients; ++i) {
            QList<int> split(recipients, 0);
            split[i] = power;
            QStringList parts;
            QStringList numbers;
            for (int j = 0; j < split.size(); ++j) {
                numbers.append(QString::number(split[j]));
                if (split[j] > 0) {
                    parts.append(QStringLiteral("%1 to %2")
                                     .arg(split[j])
                                     .arg(j == 0 ? QStringLiteral("the defending player") : nameOf(creatures[j - 1])));
                }
            }
            PromptOption option;
            option.key = prefix + numbers.join(QLatin1Char(','));
            option.label = parts.join(QStringLiteral(", "));
            option.playerId = pid;
            option.zoneName = ZoneNames::TABLE;
            option.cardId = card->getId();
            spec.options.append(option);
        }
        QStringList keys;
        if (!cursor.ask(spec, keys)) {
            return cursor.needed.valid ? QString() : cursor.refusal;
        }
        const QString key = keys.value(0);
        QList<int> amounts;
        int total = 0;
        if (key.startsWith(prefix)) {
            for (const QString &text : key.mid(prefix.size()).split(QLatin1Char(','))) {
                amounts.append(text.toInt());
                total += amounts.last();
            }
        }
        if (amounts.size() != recipients || total != power || amounts.contains(-1)) {
            return QStringLiteral("that division is not one of the choices");
        }
        QList<QPair<int, int>> targets;
        for (const Server_Card *creature : creatures) {
            targets.append({attack.defenderPlayerId, creature->getId()});
        }
        keywordDivision.insert({pid, card->getId()}, amounts);
        keywordDivisionTargets.insert({pid, card->getId()}, targets);
    }
    return {};
}

QString CombatResolver::askDivision(const Command_DealCombatDamage &cmd, PromptCursor &cursor)
{
    divisionChosen.clear();
    blockerDivisionChosen.clear();
    if (cmd.assignments_size() > 0) {
        return {}; // the dealer sent the numbers
    }
    const CombatState &state = game->getCombat();
    const StepInfo info = stepOf(game, library);
    for (const CombatAttack &attack : state.getAttacks()) {
        const int pid = attack.attackerPlayerId;
        Server_Card *card = tableCard(game, pid, attack.attackerCardId);
        const bool banded = card && attack.blocked && attack.blockers.size() >= 2 &&
                            !combatKeywordsOf(library, card).contains(kDivideAnyKeyword) &&
                            groupHandsOverDamage(library, bandingGroupCards(game, attack.blockers));
        if (banded) {
            // BANDING (CR 702.22j): the attacker is blocked by a creature with banding, so the defending player
            // divides its damage, owing no lethal to anyone first.
            if (const QString problem = askBandedDivision(attack, card, cursor);
                !problem.isEmpty() || cursor.needed.valid) {
                return problem;
            }
            continue;
        }
        if (!card || !attack.blocked || attack.blockers.size() < 2 ||
            combatKeywordsOf(library, card).contains(kDivideAnyKeyword) ||
            !dealsInStep(combatKeywordsOf(library, card), info.step, state.getDamageStep(), state.getDealtFirstStrike(),
                         {pid, attack.attackerCardId})) {
            continue;
        }
        int power = 0;
        if (!combatDamageOf(game, library, card, pid, power) || power <= 0) {
            continue;
        }
        const QStringList keywords = combatKeywordsOf(library, card);
        const bool trample = keywords.contains(QStringLiteral("Trample"));
        const bool deathtouch = effectsupport::keywordDamageOf(keywords).deathtouch;
        QList<Server_Card *> blockerCards;
        bool known = true;
        for (const auto &entry : attack.blockers) {
            Server_Player *owner = findLivePlayer(game, entry.first);
            Server_CardZone *ownerTable = owner ? owner->getZones().value(ZoneNames::TABLE) : nullptr;
            Server_Card *blocker = ownerTable ? ownerTable->getCard(entry.second) : nullptr;
            if (!blocker) {
                known = false;
                break;
            }
            blockerCards.append(blocker);
        }
        QList<int> lethal;
        for (Server_Card *blocker : blockerCards) {
            int toughness = 0;
            if (!creaturedamage::toughnessOf(library, blocker, toughness)) {
                known = false;
                break;
            }
            int need = qMax(0, toughness - blocker->getDamage());
            if (deathtouch) {
                need = qMin(need, 1);
            }
            lethal.append(need);
        }
        if (!known) {
            continue; // the plan keeps its default and says so
        }
        const QList<QList<int>> divisions = legalDivisions(power, lethal, trample);
        if (divisions.size() < 2 || divisions.size() > 24) {
            continue; // nothing to choose, or too many to list: the default stands
        }
        const QString prefix = QStringLiteral("d:%1:%2:").arg(pid).arg(card->getId());
        PromptSpec spec;
        spec.kind = PromptSpec::PickMode;
        spec.responderId = pid;
        spec.min = 1;
        spec.max = 1;
        spec.text = QStringLiteral("Divide %1's %2 combat damage among its blockers").arg(nameOf(card)).arg(power);
        for (const QList<int> &amounts : divisions) {
            QStringList parts;
            QStringList numbers;
            int total = 0;
            for (int i = 0; i < amounts.size(); ++i) {
                parts.append(QStringLiteral("%1 to %2").arg(amounts[i]).arg(nameOf(blockerCards[i])));
                numbers.append(QString::number(amounts[i]));
                total += amounts[i];
            }
            if (trample && power - total > 0) {
                parts.append(QStringLiteral("%1 to the defender").arg(power - total));
            }
            PromptOption option;
            option.key = prefix + numbers.join(QLatin1Char(','));
            option.label = parts.join(QStringLiteral(", "));
            option.playerId = pid;
            option.zoneName = ZoneNames::TABLE;
            option.cardId = card->getId();
            spec.options.append(option);
        }
        QStringList keys;
        if (!cursor.ask(spec, keys)) {
            return cursor.needed.valid ? QString() : cursor.refusal;
        }
        const QString key = keys.value(0);
        QList<int> amounts;
        if (key.startsWith(prefix)) {
            for (const QString &text : key.mid(prefix.size()).split(QLatin1Char(','))) {
                amounts.append(text.toInt());
            }
        }
        if (!divisionLegal(amounts, lethal, power, trample)) {
            return QStringLiteral("that division is not one of the choices");
        }
        divisionChosen.insert({pid, card->getId()}, amounts);
    }
    // BANDING (CR 702.22k): the attacking player divides the damage of a banding blocker that blocks several attackers.
    QSet<QPair<int, int>> seen;
    for (const CombatAttack &first : state.getAttacks()) {
        for (const auto &key : first.blockers) {
            if (seen.contains(key) || state.blockedCreatureCount(key.first, key.second) < 2) {
                continue;
            }
            seen.insert(key);
            const Server_Card *blocker = tableCard(game, key.first, key.second);
            if (!blocker) {
                continue;
            }
            const QStringList keywords = combatKeywordsOf(library, blocker);
            int power = 0;
            if (!dealsInStep(keywords, info.step, state.getDamageStep(), state.getDealtFirstStrike(), key) ||
                !combatDamageOf(game, library, blocker, key.first, power) || power <= 0) {
                continue;
            }
            QList<const Server_Card *> attackers;
            for (const CombatAttack &attack : state.getAttacks()) {
                const Server_Card *attacker = attack.blockers.contains(key)
                                                  ? tableCard(game, attack.attackerPlayerId, attack.attackerCardId)
                                                  : nullptr;
                if (attacker) {
                    attackers.append(attacker);
                }
            }
            // BANDING (CR 702.22k): only a blocker that blocks a creature with banding (or a "bands with other"
            // pair) is divided by the attacking player.
            if (attackers.size() < 2 || !groupHandsOverDamage(library, attackers)) {
                continue;
            }
            const QString problem =
                askFreeDivision(first.attackerPlayerId, blocker, power, attackers,
                                QStringLiteral("attackers it blocks"), blockerDivisionChosen[key], cursor);
            if (!problem.isEmpty() || cursor.needed.valid) {
                return problem;
            }
        }
    }
    return {};
}

QString CombatResolver::askBandedDivision(const CombatAttack &attack, Server_Card *card, PromptCursor &cursor)
{
    const StepInfo info = stepOf(game, library);
    const CombatState &state = game->getCombat();
    int power = 0;
    if (!dealsInStep(combatKeywordsOf(library, card), info.step, state.getDamageStep(), state.getDealtFirstStrike(),
                     {attack.attackerPlayerId, attack.attackerCardId}) ||
        !combatDamageOf(game, library, card, attack.attackerPlayerId, power) || power <= 0) {
        return {};
    }
    QList<const Server_Card *> blockerCards;
    for (const auto &entry : attack.blockers) {
        if (const Server_Card *blocker = tableCard(game, entry.first, entry.second)) {
            blockerCards.append(blocker);
        }
    }
    if (blockerCards.size() < 2) {
        return {};
    }
    return askFreeDivision(attack.blockers.first().first, card, power, blockerCards, QStringLiteral("blockers"),
                           divisionChosen[{attack.attackerPlayerId, attack.attackerCardId}], cursor);
}

QString CombatResolver::askFreeDivision(int responderId,
                                        const Server_Card *source,
                                        int power,
                                        const QList<const Server_Card *> &recipients,
                                        const QString &what,
                                        QList<int> &chosen,
                                        PromptCursor &cursor)
{
    // The choice is the banding player's, not bound to lethal-first order.
    chosen.clear();
    if (recipients.size() < 2) {
        return {};
    }
    QList<PromptOption> options;
    for (const Server_Card *recipient : recipients) {
        PromptOption option;
        option.key = effectsupport::cardOptionKey(recipient);
        option.label = nameOf(recipient);
        const Server_CardZone *zone = recipient->getZone();
        option.playerId = zone && zone->getPlayer() ? zone->getPlayer()->getPlayerId() : -1;
        option.zoneName = ZoneNames::TABLE;
        option.cardId = recipient->getId();
        options.append(option);
    }
    const QString question =
        QStringLiteral("Divide %1's %2 combat damage among its %3 (banding)").arg(nameOf(source)).arg(power).arg(what);
    return askDividePrompt(responderId, power, question, options, chosen, cursor);
}

QString CombatResolver::deal(Server_Player *dealer,
                             const Command_DealCombatDamage &cmd,
                             GameEventStorage &ges,
                             QString &summary,
                             const QList<QStringList> &answers)
{
    if (const PendingResolve *open = game->getPendingResolve(); open && open->paused && open->paused->combatDeal) {
        const Server_Player *chooser = findLivePlayer(game, open->responderId);
        return QStringLiteral("the combat damage waits for %1's choice")
            .arg(chooser ? chooser->getPlayerName() : QStringLiteral("a player"));
    }
    CombatStepGuard combatStepGuard(game);
    // The planning half only reads the board; the scope ends before the first change (a prompt or damage).
    std::optional<serverrules::BoardEvalScope> planScope;
    planScope.emplace(game, library);
    Plan plan;
    this->plan(cmd, plan);
    if (const QString problem = refusalOf(plan); !problem.isEmpty()) {
        return problem;
    }
    // F2-7: every choice is made before the first change.
    PromptCursor cursor(answers);
    Removals removals;
    QString problem = askUnblocked(cmd, cursor);
    if (problem.isEmpty()) {
        problem = askDivision(cmd, cursor); // the attacking player divides a multi-blocker attacker's damage
    }
    if (problem.isEmpty() && !cursor.needed.valid) {
        problem = askKeywordDivision(cmd, cursor);
    }
    if (problem.isEmpty() && !cursor.needed.valid) {
        if (!unblockedChosen.isEmpty() || !divisionChosen.isEmpty() || !blockerDivisionChosen.isEmpty() ||
            !keywordDivision.isEmpty()) {
            plan.Clear();
            this->plan(cmd, plan);
            problem = refusalOf(plan);
        }
        if (problem.isEmpty()) {
            problem = planRemovals(game, library, plan, cursor, removals);
        }
    }
    if (!problem.isEmpty()) {
        return gaplog::refuseResolve(game, QStringLiteral("Combat damage"), {}, problem,
                                     QStringLiteral("refused:combat-damage"), QStringLiteral("combat"));
    }
    if (cursor.needed.valid) {
        planScope.reset();
        if (game->getPendingResolve()) {
            return QStringLiteral(
                "a player has to choose how the combat damage is dealt, and another question is open");
        }
        PendingResolve pending;
        pending.promptId = game->newPromptId();
        pending.casterId = dealer->getPlayerId();
        pending.cardName = QStringLiteral("Combat damage");
        pending.responderId = cursor.needed.responderId;
        pending.answers = answers;
        pending.spec = cursor.needed;
        pending.deadline = game->promptDeadline();
        pending.paused = std::make_shared<resolvepause::PausedResolve>();
        pending.paused->combatDeal = std::make_shared<const Command_DealCombatDamage>(cmd);
        pending.paused->held = true; // no resolve is running that should hand over what it triggered
        pending.paused->record.kind = ResolveRecord::CombatDamage;
        pending.paused->record.casterPlayerId = game->getActivePlayer();
        pending.paused->record.spellName = pending.cardName;
        game->openPrompt(pending, ges);
        const Server_Player *chooser = findLivePlayer(game, pending.responderId);
        return QStringLiteral("the combat damage waits for %1's choice")
            .arg(chooser ? chooser->getPlayerName() : QStringLiteral("a player"));
    }

    // C3a: assignments whose damage a permanent redirects to itself, found before anything changes (19a: the checks
    // live in the DamagePlanner).
    QMap<int, effectsupport::DamageRedirect> redirects;
    {
        QList<damageplanner::CombatHit> hits;
        for (int i = 0; i < plan.assignment_size(); ++i) {
            const CombatAssignment &a = plan.assignment(i);
            Server_Player *victim = findLivePlayer(game, a.target_player_id());
            Server_Player *controller = findLivePlayer(game, a.source_player_id());
            const Server_Card *source = tableCard(game, a.source_player_id(), a.source_card_id());
            Server_Card *victimCard =
                a.target_card_id() != -1 ? tableCard(game, a.target_player_id(), a.target_card_id()) : nullptr;
            if (a.amount() <= 0 || !victim || !controller || !source || (a.target_card_id() != -1 && !victimCard)) {
                continue;
            }
            hits.append({i, source, controller, victim, victimCard, a.amount()});
        }
        const QString refused = damageplanner::planCombatRedirects(
            game, library, hits,
            [&](const Server_Player *victim, const Server_Card *victimCard) {
                return removals.contains({victim->getPlayerId(), victimCard->getId()});
            },
            [&](const damageplanner::CombatHit &hit, const effectsupport::DamageRedirect &redirect) -> QString {
                // #2992: plan() judged the damage where it was aimed. The counters it puts where it lands (-1/-1 on a
                // creature, poison from infect or toxic on a player) need the same check, hand-sent damage too.
                const CombatAssignment &a = plan.assignment(hit.index);
                const QStringList keywords = combatKeywordsOf(library, hit.source);
                const effectsupport::KeywordDamage keywordDamage = effectsupport::keywordDamageOf(keywords);
                bool putsCounters = false;
                if (redirect.holder) {
                    bool kindKnown = false;
                    const bool loses = !serverrules::damageCounterKind(library, redirect.holder, kindKnown).isEmpty();
                    putsCounters = !loses && keywordDamage.minusCounters;
                } else {
                    const bool infect = a.poison() || keywordDamage.poison;
                    if (infect && redirect.player->getPoisonCounterId() == -1) {
                        return QStringLiteral("%1 has no poison counter").arg(redirect.player->getPlayerName());
                    }
                    int toxic = 0;
                    putsCounters = infect || !toxicOf(keywords, toxic) || toxic > 0;
                }
                if (!putsCounters) {
                    return {};
                }
                return combatCounterRefusal(
                    library, serverrules::livePlayers(game),
                    redirect.holder
                        ? effectsupport::CounterPlacement::onCard(redirect.holder, redirect.holderController,
                                                                  QStringLiteral("M1M1"), hit.controller)
                        : effectsupport::CounterPlacement::onPlayer(redirect.player, QStringLiteral("poison"),
                                                                    hit.controller));
            },
            redirects);
        if (!refused.isEmpty()) {
            return refused;
        }
    }

    // #2837: "put counters instead" lines whose result depends on the order a player picks: refused before anything
    // changes. Read on the card that takes the damage, as the deal below does.
    {
        QList<damageplanner::CombatHit> hits;
        for (int i = 0; i < plan.assignment_size(); ++i) {
            const CombatAssignment &a = plan.assignment(i);
            const auto redirect = redirects.constFind(i);
            const bool redirected = redirect != redirects.cend();
            Server_Player *victim =
                redirected ? redirect->holderController : findLivePlayer(game, a.target_player_id());
            Server_Card *victimCard = redirected ? redirect->holder
                                      : a.target_card_id() != -1
                                          ? tableCard(game, a.target_player_id(), a.target_card_id())
                                          : nullptr;
            Server_Player *controller = findLivePlayer(game, a.source_player_id());
            const Server_Card *source = tableCard(game, a.source_player_id(), a.source_card_id());
            if (a.amount() <= 0 || !victim || !victimCard || !controller || !source ||
                removals.contains({victim->getPlayerId(), victimCard->getId()}) ||
                stoppedOutright(game, library, source, controller->getPlayerId(), victim, victimCard, a.amount())) {
                continue;
            }
            hits.append({i, source, controller, victim, victimCard, a.amount()});
        }
        const QString refused = damageplanner::planCombatCountersInstead(game, library, hits);
        if (!refused.isEmpty()) {
            return refused;
        }
    }

    // RX1: a once-only Effect line is used up by the damage it prevents. All the damage of the step is one event, so a
    // line that two assignments would both hit, or one that competes with another prevention, is the player's to
    // order: refused before anything changes.
    {
        QList<damageplanner::CombatHit> hits;
        for (int i = 0; i < plan.assignment_size(); ++i) {
            const CombatAssignment &a = plan.assignment(i);
            Server_Player *victim = findLivePlayer(game, a.target_player_id());
            Server_Player *controller = findLivePlayer(game, a.source_player_id());
            const Server_Card *source = tableCard(game, a.source_player_id(), a.source_card_id());
            Server_Card *victimCard =
                a.target_card_id() != -1 ? tableCard(game, a.target_player_id(), a.target_card_id()) : nullptr;
            if (a.amount() <= 0 || !victim || !controller || !source || (a.target_card_id() != -1 && !victimCard) ||
                redirects.contains(i)) {
                continue;
            }
            hits.append({i, source, controller, victim, victimCard, a.amount()});
        }
        const QString refused = damageplanner::planCombatOnceOnly(game, library, hits);
        if (!refused.isEmpty()) {
            return refused;
        }
    }

    // C3b: assignments whose damage a `ReplaceWith$ Mill/GainLife` line replaces ("that many cards"), planned
    // before anything changes: the players the body works on are fixed here and any cards it would mill must go
    // to the graveyard unhindered.
    struct BodyPlan
    {
        effectsupport::DamageBodyHit hit;
        QList<Server_Player *> targets;
        int amount = 0;
        /// S5b: a redirect body's planned effects: the damage is sent elsewhere instead of being dealt here.
        QList<std::shared_ptr<PlannedEffect>> effects;
        bool redirect = false;
        /// t5b: a run-chain body's planned effects (the damage is replaced, not dealt).
        bool chain = false;
        /// C3a/redirect: where a Redirect body sends the hit, for the shared damage event.
        Server_Player *redirectPlayer = nullptr;
        Server_Card *redirectCard = nullptr;
        bool unpreventable = false;
    };
    QMap<int, BodyPlan> bodies;
    {
        LibraryLedger libraryLedger;              // R6: what the bodies planned so far mill from each library
        effecthandlers::ChainLibraryUse chainUse; // #4432: what the run-chain bodies planned so far draw and mill
        QSet<const Server_Card *> chainHolders;   // permanents with counters whose chain body is already planned
        bool fogged = false;
        for (const EndOfTurnBuff &buff : game->getEotBuffs()) {
            fogged = fogged || buff.combatFog;
        }
        const QList<Server_Player *> players = serverrules::livePlayers(game);
        for (int i = 0; i < plan.assignment_size(); ++i) {
            const CombatAssignment &a = plan.assignment(i);
            Server_Player *victim = findLivePlayer(game, a.target_player_id());
            Server_Player *controller = findLivePlayer(game, a.source_player_id());
            const Server_Card *source = tableCard(game, a.source_player_id(), a.source_card_id());
            Server_Card *victimCard =
                a.target_card_id() != -1 ? tableCard(game, a.target_player_id(), a.target_card_id()) : nullptr;
            if (a.amount() <= 0 || !victim || !controller || !source || (a.target_card_id() != -1 && !victimCard)) {
                continue;
            }
            effectsupport::DamageBodyHit hit = effectsupport::damageBody(
                game, library, source, controller->getPlayerId(), victim, victimCard, a.amount(), true);
            if (!hit.refusal.isEmpty()) {
                return hit.refusal;
            }
            if (!hit.holder) {
                continue;
            }
            const auto refuse = [&](const QString &reason) {
                return gaplog::refuseResolve(game, hit.holder->getName(), QStringLiteral("DamageDone"), reason,
                                             QStringLiteral("refused:combat-damage"), QStringLiteral("combat"));
            };
            using Body = rules::ReplacementSpec::DamageBody;
            if (hit.body.api == Body::Redirect || hit.body.api == Body::Chain) {
                const bool chain = hit.body.api == Body::Chain;
                // Each body is planned on the board as it stands, so a second one would count the counters the first
                // takes off again (Underdark Beholder).
                if (chain && !hit.holder->getCounters().isEmpty()) {
                    if (chainHolders.contains(hit.holder)) {
                        return refuse(QStringLiteral("%1 replaces damage from several sources and its counters change "
                                                     "in between; send the damage by hand")
                                          .arg(hit.holder->getName()));
                    }
                    chainHolders.insert(hit.holder);
                }
                // S5b: a redirect sends the damage elsewhere: its body is planned as ordinary effects. A split
                // redirect also deals the rest here, which this path doesn't plan.
                if (!chain && hit.body.split > 0) {
                    return refuse(QStringLiteral("%1 would send only part of this damage; send the damage by hand")
                                      .arg(hit.holder->getName()));
                }
                if (redirects.contains(i) || a.poison() || a.commander() || fogged) {
                    return refuse(QStringLiteral("%1 replaces this damage and another effect also changes it; "
                                                 "send the damage by hand")
                                      .arg(hit.holder->getName()));
                }
                EffectPlanContext outer =
                    effectsupport::makePlanContext(game, library, nullptr, nullptr, nullptr, nullptr, players);
                outer.ask = [&cursor](const PromptSpec &spec, QStringList &keys) { return cursor.ask(spec, keys); };
                outer.libraryPlan = &libraryLedger;
                outer.chainUse = &chainUse;
                const bool unpreventable = effectsupport::damageCantBePrevented(
                    game, library, source, controller->getPlayerId(), true, victimCard);
                effecthandlers::DamageRedirectBodyPlan planned = effecthandlers::planDamageRedirectBody(
                    game, library, players, outer, hit.holder, controller->getPlayerId(), victim, victimCard,
                    a.amount(), true, source, {}, unpreventable, !chain);
                if (!planned.refusal.isEmpty()) {
                    return planned.refusal;
                }
                if (!planned.applied) {
                    return refuse(chain ? QStringLiteral("%1 replaces this damage but its body can't be run; "
                                                         "send the damage by hand")
                                              .arg(hit.holder->getName())
                                        : QStringLiteral("%1 replaces this damage but the server can't tell where it "
                                                         "sends it; send the damage by hand")
                                              .arg(hit.holder->getName()));
                }
                if (!chain && !planned.redirectPlayer && !planned.redirectCard) {
                    return refuse(QStringLiteral("%1 replaces this damage but the server can't tell where it "
                                                 "sends it; send the damage by hand")
                                      .arg(hit.holder->getName()));
                }
                if (cursor.needed.valid) {
                    return refuse(QStringLiteral("%1 asks a question this path can't ask; send the damage by hand")
                                      .arg(hit.holder->getName()));
                }
                BodyPlan body;
                body.hit = hit;
                body.redirect = !chain;
                body.chain = chain;
                body.effects = planned.effects;
                body.redirectPlayer = planned.redirectPlayer;
                body.redirectCard = planned.redirectCard;
                body.unpreventable = unpreventable;
                bodies.insert(i, body);
                continue;
            }
            if (hit.body.api != Body::Mill && hit.body.api != Body::GainLife && hit.body.api != Body::PutCounter) {
                return refuse(
                    QStringLiteral("%1 replaces this damage; send the damage by hand").arg(hit.holder->getName()));
            }
            if (redirects.contains(i) || a.poison() || a.commander()) {
                return refuse(QStringLiteral("%1 replaces this damage and another effect also changes it; "
                                             "send the damage by hand")
                                  .arg(hit.holder->getName()));
            }
            if (fogged) {
                return refuse(QStringLiteral("%1 replaces this damage and it is also prevented; "
                                             "send the damage by hand")
                                  .arg(hit.holder->getName()));
            }
            BodyPlan body;
            body.amount = hit.body.fixedCount > 0 ? hit.body.fixedCount : a.amount() * hit.body.multiplier;
            using Who = rules::ReplacementSpec::DamageBody;
            if (hit.body.who == Who::Victim) {
                body.targets.append(victim);
            } else if (hit.body.who == Who::You) {
                body.targets.append(hit.holderController);
            } else {
                for (Server_Player *p : players) {
                    if (p != hit.holderController) {
                        body.targets.append(p);
                    }
                }
            }
            for (Server_Player *p : body.targets) {
                if (hit.body.api == rules::ReplacementSpec::DamageBody::PutCounter) {
                    const QString blocked = combatCounterRefusal(
                        library, players,
                        effectsupport::CounterPlacement::onCard(hit.holder, hit.holderController, hit.body.counterType,
                                                                hit.holderController));
                    if (!blocked.isEmpty()) {
                        return refuse(blocked);
                    }
                    continue; // the holder gets the counters
                }
                if (hit.body.api == rules::ReplacementSpec::DamageBody::GainLife) {
                    if (!p->hasLifeCounter()) {
                        return refuse(QStringLiteral("%1 has no life counter").arg(p->getPlayerName()));
                    }
                    const QString blocked = effectsupport::replacementRefusal(
                        library, players, rules::ReplacementSpec::LifeGainEvent, p,
                        QStringLiteral("how life is gained"), QStringLiteral("send the damage by hand"));
                    if (!blocked.isEmpty()) {
                        return refuse(blocked);
                    }
                    continue;
                }
                if (const Server_Card *replacer = libraryLedger.millBlocker(library, players, p, body.amount, true)) {
                    return refuse(QStringLiteral("%1 stops milled cards from moving; send the damage by hand")
                                      .arg(nameOf(replacer)));
                }
            }
            body.hit = hit;
            bodies.insert(i, body);
        }
    }

    CombatState &state = game->getCombat();
    const StepInfo info = stepOf(game, library);
    // Said before anything moves, so creatures that die are still named.
    summary = describe(game, plan);
    ResolveRecord record;
    record.kind = ResolveRecord::CombatDamage;
    record.beforeCapture = undoentries::recordBeforeForCapture(game);
    record.casterPlayerId = game->getActivePlayer();
    record.spellName = QStringLiteral("Combat damage");
    record.combatStepBefore = state.getDamageStep();
    record.combatStepAfter = info.step;
    record.tableSlots = undoslots::capture(game);
    record.dealtFirstStrikeBefore = state.getDealtFirstStrike();
    record.combatBefore = std::make_shared<const CombatState>(state);
    const Server_Game::UndoStepsScope undoScope(game, &record.steps);
    // All damage of the step is dealt at once (CR 510.2): note loss reasons as life/counters cross and run the loss
    // point once per player after every assignment has been applied (CR 704.3, 704.5a). The scope ends the batch on
    // every exit, including a refused damage event.
    Server_Game::LossBatchScope lossBatch(game, &ges);

    // #3563: an effect that ends with a creature this damage kills or moves comes back with it.
    const std::shared_ptr<EffectsBeforeDeaths> effectsBefore = game->effectsBeforeDeaths();
    // All damage of the step is dealt at once (rule 510.2); deaths are checked after it (state-based actions).
    QList<TriggerEvent> damageEvents; // Mode$ DamageDone triggers: facts are captured before anything dies
    QList<creaturedamage::Damaged> damaged;
    QList<QPair<Server_Player *, Server_Card *>> noCountersLeft; // planeswalkers and battles damaged down to 0
    QMap<QPair<int, int>, QString> damagedNames;
    // A replacement body's effect that marks damage on a creature (Comeuppance sends it back to the attacker) puts
    // that creature in the lethal-damage pass below.
    const auto runBodyEffect = [&](const std::shared_ptr<PlannedEffect> &effect) {
        const int stepsBefore = int(record.steps.size());
        effect->execute(ges, record.steps);
        for (int i = stepsBefore; i < int(record.steps.size()); ++i) {
            const ResolveUndoStep &marked = record.steps.at(i);
            if (marked.kind != ResolveUndoStep::Damage || marked.cardId < 0 || marked.delta <= 0) {
                continue;
            }
            auto *holder = qobject_cast<Server_Player *>(game->getPlayers().value(marked.playerId));
            Server_CardZone *table = holder ? holder->getZones().value(ZoneNames::TABLE) : nullptr;
            Server_Card *card = table ? table->getCard(marked.cardId) : nullptr;
            if (!card) {
                continue;
            }
            const auto known = std::find_if(damaged.begin(), damaged.end(),
                                            [card](const creaturedamage::Damaged &each) { return each.card == card; });
            if (known != damaged.end()) {
                known->dealt += marked.delta;
            } else {
                damaged.append({card, holder, marked.delta, false});
                damagedNames.insert({holder->getPlayerId(), card->getId()}, nameOf(card));
            }
        }
    };
    QSet<int> hitInitiativeHolder;
    QSet<int> hitMonarch;
    int preventedTotal = 0;
    // PREVENT-TOKEN: tokens owed for prevented damage, per (player, script); made once all the damage is dealt.
    QMap<QPair<int, QString>, int> tokensOwed;
    // t8-487: the Effects whose token line retires after it prevented: used up once, after the whole event.
    QSet<int> tokenEffectsUsed;
    // The bodies of preventing lines whose damage can't be prevented: run after all the damage, before the deaths.
    QList<std::shared_ptr<PlannedEffect>> unpreventedBodies;
    // CR 510.2: all combat damage is dealt at once. A replacement body of one assignment can move a creature that
    // another assignment deals damage from (or to), so every assignment's source and victim card is looked up
    // before any body runs; a later assignment then still deals its damage instead of finding an empty slot.
    QHash<int, Server_Card *> sourceCards;
    QHash<int, Server_Card *> victimCards;
    for (int i = 0; i < plan.assignment_size(); ++i) {
        const CombatAssignment &a = plan.assignment(i);
        sourceCards.insert(i, tableCard(game, a.source_player_id(), a.source_card_id()));
        if (a.target_card_id() != -1) {
            victimCards.insert(i, tableCard(game, a.target_player_id(), a.target_card_id()));
        }
    }
    planScope.reset(); // planning is done: from here on damage, counters and replacement bodies change the board
    auto runReplacementBody = [&](const BodyPlan &body, Server_Player *victim, Server_Player *controller,
                                  const Server_Card *source, const CombatAssignment &a) {
        Q_UNUSED(controller);
        Q_UNUSED(source);
        Q_UNUSED(a);
        const QStringList told = effecthandlers::runDamageReplacementBody(game, library, body.hit, body.targets,
                                                                          body.amount, ges, record.steps);
        summary += QStringLiteral("; %1 replaces %2's %3 damage: %4")
                       .arg(body.hit.holder->getName(), victim->getPlayerName())
                       .arg(a.amount())
                       .arg(told.join(QStringLiteral(", ")));
    };

    QList<damageplanner::DamageEventHit> eventHits;
    QList<std::function<void()>> beforeEventActions;
    QList<std::function<void()>> afterEventActions;
    for (int assignmentIndex = 0; assignmentIndex < plan.assignment_size(); ++assignmentIndex) {
        const CombatAssignment &a = plan.assignment(assignmentIndex);
        if (a.amount() <= 0) {
            continue;
        }
        const auto redirect = redirects.constFind(assignmentIndex);
        const bool toCard = redirect != redirects.cend() && redirect->holder;
        const int targetPlayerId = redirect == redirects.cend() ? a.target_player_id()
                                   : toCard                     ? redirect->holderController->getPlayerId()
                                                                : redirect->player->getPlayerId();
        const int targetCardId = toCard                         ? redirect->holder->getId()
                                 : redirect != redirects.cend() ? -1
                                                                : a.target_card_id();
        Server_Player *victim = findLivePlayer(game, targetPlayerId);
        Server_Player *controller = findLivePlayer(game, a.source_player_id());
        const Server_Card *source = sourceCards.value(assignmentIndex);
        if (!victim || !controller || !source) {
            continue;
        }
        Server_Player *finalVictim = victim;
        Server_Card *finalCard = toCard               ? redirect->holder
                                 : targetCardId != -1 ? victimCards.value(assignmentIndex)
                                                      : nullptr;
        int finalAmount = a.amount();
        bool redirectedHit = redirect != redirects.cend();
        const auto bodyIt = bodies.constFind(assignmentIndex);
        if (bodyIt != bodies.cend()) {
            const BodyPlan &body = *bodyIt;
            if (body.redirect || body.chain) {
                if (body.hit.dealsToo) {
                    unpreventedBodies.append(body.effects);
                } else if (body.redirect && !body.chain) {
                    afterEventActions.append([&runBodyEffect, &body]() {
                        for (const std::shared_ptr<PlannedEffect> &effect : body.effects) {
                            runBodyEffect(effect);
                        }
                    });
                } else {
                    beforeEventActions.append([&runBodyEffect, &body]() {
                        for (const std::shared_ptr<PlannedEffect> &effect : body.effects) {
                            runBodyEffect(effect);
                        }
                    });
                }
                if (body.hit.retiresEffect && body.hit.effectId >= 0) {
                    tokenEffectsUsed.insert(body.hit.effectId);
                }
                if (body.redirect && !body.chain) {
                    summary += QStringLiteral("; %1 redirects %2's %3 damage")
                                   .arg(body.hit.holder->getName(), victim->getPlayerName())
                                   .arg(a.amount());
                    if (body.redirectCard) {
                        Server_CardZone *zone = body.redirectCard->getZone();
                        auto *holder = zone ? qobject_cast<Server_Player *>(zone->getPlayer()) : nullptr;
                        if (!holder || zone->getName() != QLatin1String(ZoneNames::TABLE)) {
                            continue;
                        }
                        finalVictim = holder;
                        finalCard = body.redirectCard;
                    } else if (body.redirectPlayer) {
                        finalVictim = body.redirectPlayer;
                        finalCard = nullptr;
                    } else {
                        continue;
                    }
                    redirectedHit = true;
                } else {
                    summary += body.chain ? QStringLiteral("; %1 replaces %2's %3 damage")
                                                .arg(body.hit.holder->getName(), victim->getPlayerName())
                                                .arg(a.amount())
                                          : QStringLiteral("; %1 redirects %2's %3 damage")
                                                .arg(body.hit.holder->getName(), victim->getPlayerName())
                                                .arg(a.amount());
                    if (!body.hit.dealsToo && !(body.chain && body.hit.body.updated)) {
                        continue;
                    }
                }
            } else {
                beforeEventActions.append([&runReplacementBody, &body, victim, controller, source, &a]() {
                    runReplacementBody(body, victim, controller, source, a);
                });
                continue;
            }
        }
        damageplanner::DamageEventHit hit;
        hit.source = source;
        hit.sourceController = controller;
        hit.sourceControllerId = controller->getPlayerId();
        hit.victim = finalVictim;
        hit.victimCard = finalCard;
        hit.amount = finalAmount;
        hit.combat = true;
        hit.sourceAttacking = state.findAttack(controller->getPlayerId(), source->getId()) != nullptr;
        hit.poison = a.poison();
        hit.deathtouch = a.deathtouch();
        hit.lifelink = a.lifelink();
        hit.commander = a.commander();
        hit.redirected = redirectedHit;
        if (bodyIt != bodies.cend() && bodyIt->redirect) {
            hit.unpreventable = bodyIt->unpreventable;
        }
        if (redirect != redirects.cend() && redirect->effectId >= 0) {
            hit.retireEffectId = redirect->effectId;
        }
        eventHits.append(hit);
    }

    damageplanner::DamageEventOptions eventOptions;
    eventOptions.ges = &ges;
    eventOptions.record = &record;
    eventOptions.damageEvents = &damageEvents;
    eventOptions.summary = &summary;
    eventOptions.combat = true;
    eventOptions.noticePlayerId = game->getActivePlayer();
    eventOptions.addDamageUndo = false; // the lethal pass records the surviving creatures' damage
    eventOptions.retireSpentShields = false;
    eventOptions.preventedTotal = &preventedTotal;
    eventOptions.effectsToRetire = &tokenEffectsUsed;
    eventOptions.removal = [&removals](int playerId, int cardId, bool &applies, bool &useShield) {
        const auto found = removals.constFind({playerId, cardId});
        applies = found != removals.cend() && found->applies;
        useShield = found != removals.cend() && found->useShield;
    };
    eventOptions.addTokensOwed = [&tokensOwed](Server_Player *owner, const QString &script, int amount) {
        tokensOwed[{owner->getPlayerId(), script}] += amount;
    };
    eventOptions.damaged = &damaged;
    eventOptions.damagedNames = &damagedNames;
    eventOptions.noCountersLeft = &noCountersLeft;
    QString eventRefusal = damageplanner::checkDamageEvent(game, library, eventHits, eventOptions);
    if (!eventRefusal.isEmpty()) {
        return gaplog::refuseResolve(game, QStringLiteral("Combat damage"), {}, eventRefusal,
                                     QStringLiteral("refused:combat-damage"), QStringLiteral("combat"));
    }
    for (const std::function<void()> &action : beforeEventActions) {
        action();
    }
    QList<damageplanner::DamageEventResult> eventResults;
    eventRefusal = damageplanner::applyDamageEvent(game, library, eventHits, eventOptions, &eventResults);
    if (!eventRefusal.isEmpty()) {
        return gaplog::refuseResolve(game, QStringLiteral("Combat damage"), {}, eventRefusal,
                                     QStringLiteral("refused:combat-damage"), QStringLiteral("combat"));
    }
    for (const std::function<void()> &action : afterEventActions) {
        action();
    }
    const auto givePoison = [&](Server_Player *victim, Server_Player *controller, int count) {
        const int landing = effectsupport::replacedPlayerCounterCount(library, serverrules::livePlayers(game), victim,
                                                                      QStringLiteral("poison"), count, controller);
        return effectsupport::putPoisonCounters(ges, victim, landing, record.steps);
    };
    for (int hitIndex = 0; hitIndex < eventHits.size(); ++hitIndex) {
        const damageplanner::DamageEventHit &h = eventHits.at(hitIndex);
        const damageplanner::DamageEventResult &dealt = eventResults.value(hitIndex);
        if (h.amount <= 0 || dealt.dealt <= 0 || h.victimCard || !h.victim || !h.source) {
            continue;
        }
        Server_Player *victim = h.victim;
        Server_Player *controller =
            h.sourceController ? h.sourceController : findLivePlayer(game, h.sourceControllerId);
        if (!controller) {
            continue;
        }
        Server_Card *sourceCard = tableCard(game, controller->getPlayerId(), h.source->getId());
        // KW-RENOWN (CR 702.111): combat damage to a player from a creature with Renown that is not renowned
        // yet puts that many +1/+1 counters on it and makes it renowned (the trigger sees the new state).
        if (Server_Card *hero = sourceCard; hero && !hero->isRenowned()) {
            const int renown = renownOf(combatKeywordsOf(library, hero));
            Server_CardZone *heroTable = controller->getZones().value(ZoneNames::TABLE);
            if (renown > 0 && heroTable) {
                const QString kind = QStringLiteral("P1P1");
                const QList<Server_Player *> livePlayers = serverrules::livePlayers(game);
                if (const Server_Card *replacer = effectsupport::counterBlocker(
                        library, livePlayers,
                        effectsupport::CounterPlacement::onCard(hero, controller, kind, controller))) {
                    const QString why = QStringLiteral("%1 changes how counters are put; renown is left to the players")
                                            .arg(nameOf(replacer));
                    gaplog::refuseResolve(game, nameOf(replacer), QStringLiteral("Renown"), why,
                                          QStringLiteral("refused:combat-damage"), QStringLiteral("combat"));
                    summary += QStringLiteral("; ") + why;
                } else {
                    const int landing = effectsupport::replacedCounterCount(library, livePlayers, hero, controller,
                                                                            kind, renown, controller);
                    const int before = hero->getCounter(hero->counterIdForType(kind));
                    ResolveUndoStep counterStep;
                    counterStep.kind = ResolveUndoStep::CardCounter;
                    counterStep.playerId = controller->getPlayerId();
                    bool becomesRenowned = true;
                    if (landing > 0) {
                        if (mutators::setCardCounterByType(ges, controller->getPlayerId(), heroTable, hero, kind,
                                                           before + landing, &counterStep)) {
                            record.steps.append(counterStep);
                        } else {
                            becomesRenowned = false;
                        }
                    }
                    if (becomesRenowned) {
                        hero->setRenowned(true);
                        ResolveUndoStep renownStep;
                        renownStep.kind = ResolveUndoStep::Renowned;
                        renownStep.playerId = controller->getPlayerId();
                        renownStep.cardId = hero->getId();
                        record.steps.append(renownStep);
                        game->noteCardEvent(rules::TriggerSpec::Event::BecomeRenowned, hero);
                        summary += QStringLiteral("; %1 becomes renowned").arg(nameOf(hero));
                    }
                }
            }
        }
        int toxic = 0;
        const Server_Card *toxicSource = sourceCard ? sourceCard : h.source;
        if (toxicOf(combatKeywordsOf(library, toxicSource), toxic) && toxic > 0 && victim->getPoisonCounterId() != -1) {
            if (const int landed = givePoison(victim, controller, toxic); landed > 0) {
                summary += QStringLiteral("; %1 gets %2 poison counter(s) from toxic")
                               .arg(victim->getPlayerName())
                               .arg(landed);
            }
        }
        if (game->getDesignationHolder(Command_SetDesignation::INITIATIVE) == victim->getPlayerId() &&
            controller->getPlayerId() != victim->getPlayerId()) {
            hitInitiativeHolder.insert(controller->getPlayerId());
        }
        if (game->getDesignationHolder(Command_SetDesignation::MONARCH) == victim->getPlayerId() &&
            controller->getPlayerId() != victim->getPlayerId()) {
            hitMonarch.insert(controller->getPlayerId());
        }
    }
    bool countersWent = false;
    for (auto it = removals.cbegin(); it != removals.cend(); ++it) {
        Server_Player *holder = findLivePlayer(game, it.key().first);
        Server_Card *card = tableCard(game, it.key().first, it.key().second);
        if (!holder || !card) {
            continue;
        }
        if (it.value().removed > 0) {
            if (effecthandlers::removeCounters(ges, holder, holder->getZones().value(ZoneNames::TABLE), card,
                                               it.value().counterType, it.value().removed, &record.steps) > 0) {
                countersWent = true;
                summary += QStringLiteral("; %1 lost %2 %3 counter(s)")
                               .arg(nameOf(card), QString::number(it.value().removed), it.value().counterType);
                if (card->getDamage() > 0 && !damagedNames.contains(it.key())) {
                    // Damage it already has may be lethal without the counter.
                    damaged.append({card, holder, 0, false});
                    damagedNames.insert(it.key(), nameOf(card));
                }
            }
        }
        // t8-484: the rest of the removal line's body runs after the counters come off.
        for (const std::shared_ptr<PlannedEffect> &effect : it.value().followUp) {
            effect->execute(ges, record.steps);
        }
    }
    if (preventedTotal > 0) {
        summary += QStringLiteral("; %1 damage prevented").arg(preventedTotal);
    }
    for (auto it = tokensOwed.cbegin(); it != tokensOwed.cend(); ++it) {
        makeOwedTokens(game, library, findLivePlayer(game, it.key().first), it.key().second, it.value(), record, ges,
                       summary);
    }
    // t8-487: the token line's Effect is used up after the event, once however many victims it covered.
    for (int effectId : tokenEffectsUsed) {
        ResolveUndoStep retired;
        if (effectsupport::retireEffectStatic(game, effectId, retired)) {
            record.steps.append(retired);
        }
    }
    // A once-only chosen-source shield covered every victim of this one event; it is used up now.
    effectsupport::retireSpentPreventShields(game, record);
    // DamageDone offers come before the deaths: every source is still on its battlefield for the watchers.
    record.offeredTokens = effectsupport::offerDamage(game, damageEvents, ges);
    QList<int> stealers = hitInitiativeHolder.values();
    std::sort(stealers.begin(), stealers.end());
    for (int attackerId : stealers) {
        if (Server_Player *attacker = findLivePlayer(game, attackerId)) {
            if (Server_Card *offer = effecthandlers::offerInitiativeCombatSteal(game, attacker, ges)) {
                record.offeredTokens.append({attackerId, offer->getId()});
            }
        }
    }
    QList<int> monarchStealers = hitMonarch.values();
    std::sort(monarchStealers.begin(), monarchStealers.end());
    for (int attackerId : monarchStealers) {
        if (Server_Player *attacker = findLivePlayer(game, attackerId)) {
            if (Server_Card *offer = effecthandlers::offerMonarchCombatSteal(game, attacker, ges)) {
                record.offeredTokens.append({attackerId, offer->getId()});
            }
        }
    }
    // The unpreventable-damage bodies (Weeping Angel's shuffle) run after the DamageDone offers, so a watcher of the
    // damaged creature still sees it on the battlefield.
    if (!unpreventedBodies.isEmpty()) {
        for (const std::shared_ptr<PlannedEffect> &effect : unpreventedBodies) {
            runBodyEffect(effect);
        }
        // A damaged card that such a body moved is no longer there to die.
        const auto leftTable = [](const Server_Card *card) {
            return !card || !card->getZone() || card->getZone()->getName() != QLatin1String(ZoneNames::TABLE);
        };
        damaged.removeIf([&](const creaturedamage::Damaged &each) { return leftTable(each.card); });
        noCountersLeft.removeIf([&](const auto &each) { return leftTable(each.second); });
    }
    if (countersWent) {
        game->recomputeStatics(ges); // the deaths below read the toughness without those counters
    }
    // Creatures with lethal damage die inside this unit; leaving the battlefield takes them out of the combat.
    const QList<QPair<int, int>> died =
        creaturedamage::applyLethal(game, library, damaged, record, ges, game->getActivePlayer());
    QStringList deaths;
    for (const auto &key : died) {
        deaths.append(damagedNames.value(key));
    }
    if (!deaths.isEmpty()) {
        summary += QStringLiteral("; %1 died").arg(deaths.join(QStringLiteral(", ")));
    }
    // CR 704.5i, 704.5v: with its last counter gone the permanent goes to its owner's graveyard inside the same
    // unit, so one undo takes back the counters and the permanent together.
    if (!noCountersLeft.isEmpty()) {
        const QList<creaturedamage::ZeroToughnessMove> moved =
            creaturedamage::moveZeroToughness(game, library, noCountersLeft, record, ges);
        for (const creaturedamage::ZeroToughnessMove &result : moved) {
            if (result.moved) {
                summary += QStringLiteral("; %1 was put into the graveyard").arg(result.name);
            }
        }
    }

    lossBatch.finish();
    const bool someLeft = std::any_of(record.steps.cbegin(), record.steps.cend(), [](const ResolveUndoStep &step) {
        return step.kind == ResolveUndoStep::LeaveBattlefield;
    });
    if (someLeft) {
        record.undoBlockedBy = game->endedForGoodWith(record, effectsBefore->buffs, {});
    }

    QSet<QPair<int, int>> dealt = state.getDealtFirstStrike();
    if (info.step == 1) {
        for (const auto &key : info.firstStrikers) {
            if (!died.contains(key)) {
                dealt.insert(key);
            }
        }
    }
    state.setDealtFirstStrike(dealt);
    state.setDamageStep(info.step);
    combat::sendChanged(game, ges);
    game->pushResolveRecord(record);
    if (someLeft) {
        game->watchEffectsOfDeal(effectsBefore);
    }
    if (game->getActivePhase() == combat::DECLARE_BLOCKERS_PHASE) {
        game->setActivePhase(combat::DECLARE_BLOCKERS_PHASE + 1);
    }
    return {};
}

Response::ResponseCode CombatResolver::answerDeal(Server_Game *game,
                                                  const PendingResolve &pending,
                                                  const QStringList &keys,
                                                  GameEventStorage &ges)
{
    // Copies: closing the question drops the game's own.
    const std::shared_ptr<const Command_DealCombatDamage> cmd = pending.paused->combatDeal;
    const QList<QStringList> answers = pending.answers + QList<QStringList>{keys};
    const rules::CardScriptLibrary *library = game->getRoom()->getServer()->getCardScriptLibrary();
    Server_Player *dealer = findLivePlayer(game, pending.casterId);
    QString reason;
    if (!library || !dealer || pending.paused->record.casterPlayerId != game->getActivePlayer()) {
        reason = QStringLiteral("the turn has moved on since the question was asked");
    } else {
        CombatStepGuard combatStepGuard(game);
        // The checks only read the board; the scope ends before the prompt is closed or damage is dealt.
        const serverrules::BoardEvalScope evalScope(game, *library);
        Plan plan;
        CombatResolver resolver(game, *library);
        resolver.plan(*cmd, plan);
        reason = refusalOf(plan);
        if (reason.isEmpty()) {
            PromptCursor cursor(answers);
            Removals removals;
            reason = resolver.askUnblocked(*cmd, cursor);
            if (reason.isEmpty()) {
                reason = resolver.askDivision(*cmd, cursor);
            }
            if (reason.isEmpty() && !cursor.needed.valid) {
                reason = resolver.askKeywordDivision(*cmd, cursor);
            }
            if (reason.isEmpty() && !cursor.needed.valid) {
                if (!resolver.unblockedChosen.isEmpty() || !resolver.divisionChosen.isEmpty() ||
                    !resolver.blockerDivisionChosen.isEmpty() || !resolver.keywordDivision.isEmpty()) {
                    plan.Clear();
                    resolver.plan(*cmd, plan);
                    reason = refusalOf(plan);
                }
                if (reason.isEmpty()) {
                    reason = planRemovals(game, *library, plan, cursor, removals);
                }
            }
        }
    }
    if (!reason.isEmpty()) {
        game->closePrompt(Event_PromptClosed::STALE, reason, ges); // nothing was dealt; it can be dealt again
        return Response::RespContextError;
    }
    const int dealerId = dealer->getPlayerId();
    game->closePrompt(Event_PromptClosed::ANSWERED, {}, ges);
    QString summary;
    reason = CombatResolver(game, *library).deal(dealer, *cmd, ges, summary, answers);
    if (game->getPendingResolve()) {
        return Response::RespOk; // the next creature's question
    }
    Event_GameLogNotice notice;
    if (!reason.isEmpty()) {
        notice.set_notice_type(Event_GameLogNotice::COMBAT_REFUSED);
        notice.set_reason(reason.toStdString());
        ges.enqueueGameEvent(notice, dealerId);
        return Response::RespContextError;
    }
    notice.set_notice_type(Event_GameLogNotice::COMBAT_DAMAGE_DEALT);
    notice.set_value(game->getCombat().getDamageStep());
    notice.set_reason(summary.toStdString());
    ges.enqueueGameEvent(notice, dealerId);
    return Response::RespOk;
}

namespace
{

/// Puts the attackers and blockers an undone deal brings back into the combat as it stands, in the order they
/// had. @p restored maps (controller id, card id before the deal) to the id the card has now.
QList<CombatAttack> mergeRestored(Server_Game *game,
                                  const CombatState &before,
                                  const CombatState &now,
                                  const QMap<QPair<int, int>, int> &restored)
{
    auto remap = [&](QPair<int, int> key) { return QPair<int, int>(key.first, restored.value(key, key.second)); };
    QList<CombatAttack> merged;
    QSet<QPair<int, int>> seen;
    for (const CombatAttack &old : before.getAttacks()) {
        const QPair<int, int> attacker = remap({old.attackerPlayerId, old.attackerCardId});
        const CombatAttack *current = now.findAttack(attacker.first, attacker.second);
        const bool cameBack = restored.contains({old.attackerPlayerId, old.attackerCardId});
        if (!current && !(cameBack && tableCard(game, attacker.first, attacker.second))) {
            continue; // taken out of combat since, and not by this deal
        }
        CombatAttack attack = current ? *current : old;
        attack.attackerCardId = attacker.second;
        attack.blocked = old.blocked || attack.blocked;
        QList<QPair<int, int>> blockers;
        for (const auto &oldBlocker : old.blockers) {
            const QPair<int, int> blocker = remap(oldBlocker);
            const bool stillThere = current && current->blockers.contains(blocker);
            const bool backNow = restored.contains(oldBlocker) && tableCard(game, blocker.first, blocker.second);
            if ((stillThere || backNow || (!current && tableCard(game, blocker.first, blocker.second))) &&
                !blockers.contains(blocker)) {
                blockers.append(blocker);
            }
        }
        for (const auto &blocker : current ? current->blockers : QList<QPair<int, int>>()) {
            if (!blockers.contains(blocker)) {
                blockers.append(blocker);
            }
        }
        attack.blockers = blockers;
        QList<QPair<int, int>> declared;
        for (const auto &oldDeclared : old.declaredBlockers) {
            const QPair<int, int> blocker = remap(oldDeclared);
            if (blockers.contains(blocker) && !declared.contains(blocker)) {
                declared.append(blocker);
            }
        }
        for (const auto &each : current ? current->declaredBlockers : QList<QPair<int, int>>()) {
            if (blockers.contains(each) && !declared.contains(each)) {
                declared.append(each);
            }
        }
        attack.declaredBlockers = declared;
        seen.insert(attacker);
        merged.append(attack);
    }
    for (const CombatAttack &attack : now.getAttacks()) {
        if (!seen.contains({attack.attackerPlayerId, attack.attackerCardId})) {
            merged.append(attack);
        }
    }
    restoreBands(merged, before, [&](QPair<int, int> key) { return remap(key); });
    return merged;
}

} // namespace

namespace combatadvance
{

namespace
{

struct Print
{
    QString core;  ///< everything a step change must leave alone
    QString flags; ///< attacking flags (a step change clears them)
    QString pt;    ///< derived power/toughness of battlefield cards (an expired effect changes them)
};

Print printOf(Server_Game *game)
{
    QStringList core, flags, pt;
    const QMap<int, Server_AbstractPlayer *> players = game->getPlayers();
    for (auto it = players.cbegin(); it != players.cend(); ++it) {
        auto *player = qobject_cast<Server_Player *>(it.value());
        if (!player) {
            core << QStringLiteral("x%1").arg(it.key());
            continue;
        }
        QStringList own;
        own << QString::number(it.key()) << (player->getConceded() ? QStringLiteral("c") : QStringLiteral("-"))
            << QString::number(player->getLifeTotal());
        const QMap<int, Server_Counter *> &counters = player->getCounters();
        for (auto c = counters.cbegin(); c != counters.cend(); ++c) {
            own << QStringLiteral("k%1=%2").arg(c.key()).arg(c.value()->getCount());
        }
        for (int arrowId : player->getArrows().keys()) {
            own << QStringLiteral("a%1").arg(arrowId);
        }
        QStringList zoneNames = player->getZones().keys();
        zoneNames.sort();
        for (const QString &name : zoneNames) {
            const Server_CardZone *zone = player->getZones().value(name);
            own << QStringLiteral("[%1").arg(name);
            for (const Server_Card *card : zone->getCards()) {
                QStringList marks;
                for (auto k = card->getCounters().cbegin(); k != card->getCounters().cend(); ++k) {
                    marks << QStringLiteral("%1=%2").arg(k.key()).arg(k.value());
                }
                const QStringList facts{QString::number(card->getId()),
                                        QString::number(card->getZoneChanges()),
                                        QString(card->getTapped() ? QLatin1Char('t') : QLatin1Char('-')) +
                                            (card->getFaceDown() ? QLatin1Char('f') : QLatin1Char('-')) +
                                            (card->getDoesntUntap() ? QLatin1Char('n') : QLatin1Char('-')),
                                        QString::number(card->getX()),
                                        QString::number(card->getY()),
                                        QString::number(card->getDamage()),
                                        QString::number(card->getParentCard() ? card->getParentCard()->getId() : -1),
                                        card->getAnnotation(),
                                        marks.join(QLatin1Char('+'))};
                own << facts.join(QLatin1Char(':'));
                if (name == QLatin1String(ZoneNames::TABLE)) {
                    if (card->getAttacking()) {
                        flags << QStringLiteral("%1:%2").arg(it.key()).arg(card->getId());
                    }
                    pt << QStringLiteral("%1:%2:%3").arg(it.key()).arg(card->getId()).arg(card->getPT());
                }
            }
        }
        core << own.join(QLatin1Char(','));
    }
    core << QString::number(game->getActivePlayer()) << game->stepBookkeepingDigest();
    return {core.join(QLatin1Char('\n')), flags.join(QLatin1Char(',')), pt.join(QLatin1Char(','))};
}

QMap<int, QString> effectFlagsOf(Server_Game *game)
{
    QMap<int, QString> flags;
    for (const EffectStatic &entry : game->getEffectStatics()) {
        flags.insert(entry.id, QStringLiteral("%1%2%3:%4")
                                   .arg(entry.fired ? 'f' : '-')
                                   .arg(entry.armed ? 'a' : '-')
                                   .arg(entry.delayed ? 'd' : '-')
                                   .arg(entry.remembered.size()));
    }
    return flags;
}

QString digestOf(const CombatState &state)
{
    QStringList parts;
    parts << QString::number(state.isActive()) << QString::number(state.getDamageStep())
          << QString::number(state.getAttackersConfirmed()) << QString::number(state.getBlockersConfirmed());
    for (const CombatAttack &attack : state.getAttacks()) {
        QStringList blockers;
        for (const auto &blocker : attack.blockers) {
            blockers << QStringLiteral("%1.%2").arg(blocker.first).arg(blocker.second);
        }
        parts << QStringLiteral("%1.%2>%3.%4%5[%6]")
                     .arg(attack.attackerPlayerId)
                     .arg(attack.attackerCardId)
                     .arg(attack.defenderPlayerId)
                     .arg(attack.defenderCardId)
                     .arg(attack.blocked ? 'b' : '-')
                     .arg(blockers.join(QLatin1Char('+')));
    }
    return parts.join(QLatin1Char('|'));
}

/// The game as it stands now is what an undo of the deal has to find.
void noteAfter(Server_Game *game, CombatAdvance &advance)
{
    const Print print = printOf(game);
    advance.coreAfter = print.core;
    advance.flagsAfter = print.flags;
    advance.ptAfter = print.pt;
    advance.effectFlagsAfter = effectFlagsOf(game);
    advance.combatAfter = digestOf(game->getCombat());
    advance.historyAfter = game->getTurnHistory();
}

} // namespace

std::shared_ptr<CombatAdvance> begin(Server_Game *game)
{
    if (!game->hasResolveHistory()) {
        return nullptr;
    }
    const ResolveRecord &last = game->lastResolveRecord();
    const CombatState &state = game->getCombat();
    const int phase = game->getActivePhase();
    constexpr int combatDamagePhase = combat::DECLARE_BLOCKERS_PHASE + 1;
    const bool isDamage = last.kind == ResolveRecord::CombatDamage && last.combatStepAfter >= 2 &&
                          last.turnHistoryEpoch == game->getTurnHistoryEpoch() &&
                          state.getDamageStep() == last.combatStepAfter &&
                          (phase == combatDamagePhase || phase == combat::LAST_PHASE);
    // #2967: resolving the last trigger in a combat step (e.g. an attack trigger in declare attackers) can immediately
    // advance to the next step; attach the same rewind snapshot to the resolve record so one undo restores both.
    const bool isCombatResolve = last.kind == ResolveRecord::Spell && undoentries::commandMadeResolve(game) &&
                                 last.turnHistoryEpoch == game->getTurnHistoryEpoch() && state.isActive() &&
                                 phase >= combat::FIRST_PHASE && phase <= combat::LAST_PHASE;
    if (!isDamage && !isCombatResolve) {
        return nullptr;
    }
    if (last.advance) {
        // An earlier run of hops already took this deal's snapshot: what came between (a trigger moved off the
        // stack, a held hop finished later) is not something the snapshot can cover.
        if (last.advance->blockedBy.isEmpty()) {
            last.advance->blockedBy =
                QStringLiteral("the step change was held back and finished later, after other actions");
        }
        return nullptr;
    }
    if (isDamage && phase != combatDamagePhase) {
        return nullptr; // a player moved the game on by hand first: not only the server's own step change
    }
    auto advance = std::make_shared<CombatAdvance>();
    advance->phaseBefore = phase;
    advance->momentBefore = game->nextMomentId();
    advance->activePlayer = game->getActivePlayer();
    advance->turnEpoch = game->getTurnHistoryEpoch();
    advance->offeredPhases = game->getOfferedPhasesThisTurn();
    advance->stopsNotified = game->getStopsNotifiedThisTurn();
    advance->phaseSkipsBefore = game->phaseSkipsSnapshot();
    advance->combat = state;
    for (Server_AbstractPlayer *each : game->getPlayers()) {
        auto *player = qobject_cast<Server_Player *>(each);
        if (!player || player->getConceded()) {
            continue;
        }
        // Undo snapshot: keep every physical battlefield card, phased out or not, so undo restores its flags too.
        for (const Server_Card *card : serverrules::tableCardsOf(player)) {
            if (card->getAttacking()) {
                advance->attacking.append({player->getPlayerId(), card->getId(), card->getZoneChanges()});
            }
            if (game->getSbaState().ptUncertain.contains(card)) {
                advance->keptPt.append({{player->getPlayerId(), card->getId(), card->getZoneChanges()}, card->getPT()});
            }
        }
    }
    const Print print = printOf(game);
    advance->coreBefore = print.core;
    advance->effectFlagsBefore = effectFlagsOf(game);
    advance->historyBefore = game->getTurnHistory();
    game->attachCombatAdvance(advance);
    return advance;
}

void finish(Server_Game *game, CombatAdvance &advance)
{
    advance.phaseAfter = game->getActivePhase();
    advance.momentAfter = game->nextMomentId();
    noteAfter(game, advance);
    advance.finished = true;
    if (!advance.blockedBy.isEmpty()) {
        return;
    }
    QMap<int, QString> expected = advance.effectFlagsBefore;
    for (const auto &expired : advance.statics) {
        expected.remove(expired.entry.id);
    }
    // Pending phase skips are put back by the undo itself (CombatAdvance::phaseSkipsBefore), so a hop using one up is
    // not what blocks it; the full digest comparison in check() still catches any later change to them.
    const auto withoutPhaseSkips = [](const QString &digest) {
        QStringList parts = digest.split(QLatin1Char('|'));
        parts.removeIf(
            [](const QString &part) { return part.startsWith(QLatin1Char('s')) && part.count(QLatin1Char(':')) == 3; });
        return parts.join(QLatin1Char('|'));
    };
    if (withoutPhaseSkips(advance.coreAfter) != withoutPhaseSkips(advance.coreBefore)) {
        advance.blockedBy =
            QStringLiteral("the step change offered a trigger or changed the board, so it can't be taken back exactly");
    } else if (advance.historyBefore != advance.historyAfter) {
        advance.blockedBy = QStringLiteral("the step change added to this turn's history");
    } else if (advance.effectFlagsAfter != expected) {
        advance.blockedBy = QStringLiteral("the step change used up a delayed trigger or changed an effect");
    } else {
        // Power and toughness may have changed: a bonus for attacking creatures ends with combat (CR 511.3). No player
        // acts during the step change, so the server worked that out itself, and does again once the attack is back.
        // Except on a card it could not work out during the combat: that one only kept the number it showed.
        for (const CombatAdvance::KeptPt &kept : advance.keptPt) {
            const Server_Card *card = physicalTableCard(game, kept.card.playerId, kept.card.cardId);
            if (card && card->getZoneChanges() == kept.card.zoneChanges && card->getPT() != kept.pt) {
                advance.blockedBy =
                    QStringLiteral("the step change changed a power or toughness the server can't work out again");
                break;
            }
        }
    }
}

void noteExpired(Server_Game *game,
                 CombatAdvance &advance,
                 const QList<int> &staticIds,
                 const QList<EndOfTurnBuff> &buffs)
{
    QList<EffectStatic> list = game->getEffectStatics();
    for (int id : staticIds) {
        for (int i = 0; i < list.size(); ++i) {
            if (list.at(i).id == id) {
                advance.statics.append({i, list.at(i)});
                list.removeAt(i);
                break;
            }
        }
    }
    advance.buffs.append(buffs);
}

bool canJoin(const ResolveRecord &record, const ResolveRecord &deaths)
{
    if (record.kind == ResolveRecord::Snapshot || !record.undoBlockedBy.isEmpty() || !record.advance ||
        !record.advance->finished || !record.advance->blockedBy.isEmpty() || !deaths.undoBlockedBy.isEmpty() ||
        !deaths.noSpell || !deaths.members.empty()) {
        return false;
    }
    // Only what the undo of the record takes back the same way as the undo of the state-based actions.
    const bool isDeal = record.kind == ResolveRecord::CombatDamage;
    return std::all_of(deaths.steps.cbegin(), deaths.steps.cend(), [isDeal](const ResolveUndoStep &step) {
        // A token, a stolen card or one from a library comes back under a new id, which the earlier steps of a resolve
        // don't know.
        return step.kind == ResolveUndoStep::LeaveBattlefield &&
               (isDeal || std::all_of(step.leftBattlefield.cbegin(), step.leftBattlefield.cend(),
                                      [](const ResolveSnapshotCard &snap) {
                                          return !snap.wasToken && snap.playerId == snap.ownerId &&
                                                 snap.destinationZone != QLatin1String(ZoneNames::DECK);
                                      }));
    });
}

void noteDeaths(Server_Game *game, CombatAdvance &advance, const ResolveRecord &deaths)
{
    // As with a creature the damage itself killed: the undo puts it back into the combat once the card is back.
    advance.combatWithDied = advance.combat;
    for (const ResolveUndoStep &step : deaths.steps) {
        for (const ResolveSnapshotCard &snap : step.leftBattlefield) {
            advance.combat.removeCard(snap.playerId, snap.cardId);
            for (int i = int(advance.attacking.size()) - 1; i >= 0; --i) {
                if (advance.attacking.at(i).playerId == snap.playerId &&
                    advance.attacking.at(i).cardId == snap.cardId) {
                    advance.attackingDied.append(advance.attacking.takeAt(i));
                }
            }
        }
    }
    noteAfter(game, advance);
}

QString check(Server_Game *game, const CombatAdvance &advance)
{
    if (!advance.blockedBy.isEmpty()) {
        return advance.blockedBy;
    }
    if (!advance.finished) {
        return QStringLiteral("the step change is still under way");
    }
    if (advance.turnEpoch != game->getTurnHistoryEpoch() || advance.activePlayer != game->getActivePlayer()) {
        return QStringLiteral("the turn has changed since the damage was dealt");
    }
    if (game->getActivePhase() != advance.phaseAfter) {
        return QStringLiteral("the phase was changed since the damage was dealt");
    }
    for (const CombatAttack &attack : advance.combat.getAttacks()) {
        QList<int> involved{attack.attackerPlayerId, attack.defenderPlayerId};
        for (const auto &blocker : attack.blockers) {
            involved.append(blocker.first);
        }
        for (int playerId : involved) {
            if (!findLivePlayer(game, playerId)) {
                return QStringLiteral("a player in the combat is no longer in the game");
            }
        }
    }
    if (game->turnHistoryChangedSince(advance.historyAfter)) {
        return QStringLiteral("this turn's history changed since the damage was dealt");
    }
    if (digestOf(game->getCombat()) != advance.combatAfter || effectFlagsOf(game) != advance.effectFlagsAfter) {
        return QStringLiteral("the combat or an effect changed since the damage was dealt");
    }
    const Print now = printOf(game);
    if (now.core != advance.coreAfter || now.flags != advance.flagsAfter ||
        (advance.statics.isEmpty() && advance.buffs.isEmpty() && now.pt != advance.ptAfter)) {
        return QStringLiteral("a player acted since the damage was dealt (the board is no longer as the step change "
                              "left it)");
    }
    for (const CombatAdvance::Flag &flag : advance.attacking) {
        const Server_Card *card = physicalTableCard(game, flag.playerId, flag.cardId);
        if (!card || card->getZoneChanges() != flag.zoneChanges) {
            return QStringLiteral("an attacking creature has left the battlefield since");
        }
    }
    return {};
}

void apply(Server_Game *game, const CombatAdvance &advance, GameEventStorage &ges)
{
    const bool combatChanged = digestOf(game->getCombat()) != digestOf(advance.combat);
    game->rewindStep(advance.phaseBefore, advance.offeredPhases, advance.stopsNotified, advance.phaseSkipsBefore, ges);
    game->takeMomentsBack(advance.momentBefore, advance.momentAfter);
    game->getCombat() = advance.combat;
    if (combatChanged) {
        combat::sendChanged(game, ges);
    }
    for (const CombatAdvance::Flag &flag : advance.attacking) {
        if (Server_Player *player = findLivePlayer(game, flag.playerId)) {
            setAttr(ges, player, flag.cardId, AttrAttacking, "1");
        }
    }
    for (int i = advance.statics.size() - 1; i >= 0; --i) {
        game->insertEffectStaticAt(advance.statics.at(i).index, advance.statics.at(i).entry);
    }
    for (const EndOfTurnBuff &buff : advance.buffs) {
        game->putEotBuffBack(buff);
    }
}

void putDiedBack(Server_Game *game,
                 const CombatAdvance &advance,
                 const QMap<QPair<int, int>, int> &restored,
                 GameEventStorage &ges)
{
    const CombatState &before = advance.combatWithDied;
    if (!before.isActive()) {
        return; // nothing died
    }
    CombatState &state = game->getCombat();
    state.setAttacks(mergeRestored(game, before, state, restored));
    QSet<QPair<int, int>> dealt = state.getDealtFirstStrike();
    for (const auto &key : before.getDealtFirstStrike()) {
        if (restored.contains(key)) {
            dealt.insert({key.first, restored.value(key)});
        }
    }
    state.setDealtFirstStrike(dealt);
    for (const auto &key : before.getTappedByDeclare()) {
        if (restored.contains(key)) {
            state.addTappedByDeclare(key.first, restored.value(key));
        }
    }
    for (const CombatAdvance::Flag &flag : advance.attackingDied) {
        const int cardId = restored.value({flag.playerId, flag.cardId}, flag.cardId);
        if (Server_Player *player = findLivePlayer(game, flag.playerId);
            player && physicalTableCard(game, flag.playerId, cardId)) {
            setAttr(ges, player, cardId, AttrAttacking, "1");
        }
    }
    combat::sendChanged(game, ges);
}

} // namespace combatadvance

QString CombatResolver::undo(Server_Game *game, const ResolveRecord &record, GameEventStorage &ges)
{
    if (!record.undoBlockedBy.isEmpty()) {
        return record.undoBlockedBy;
    }
    CombatState &state = game->getCombat();
    const CombatAdvance *advance = record.advance.get();
    if (advance) {
        // The server moved on by itself after the deal: the snapshot says whether that can be taken back exactly.
        if (const QString problem = combatadvance::check(game, *advance); !problem.isEmpty()) {
            return problem;
        }
        if (advance->combat.getDamageStep() != record.combatStepAfter || !advance->combat.isActive()) {
            return QStringLiteral("the combat has moved on since the damage was dealt");
        }
    } else if (state.getDamageStep() != record.combatStepAfter || !state.isActive()) {
        return QStringLiteral("the combat has moved on since the damage was dealt");
    }
    // Phase 1: check everything before changing anything.
    for (int at = 0; at < int(record.steps.size()); ++at) {
        const ResolveUndoStep &step = record.steps.at(at);
        if (step.kind == ResolveUndoStep::Counter) {
            if (const QString problem = CardEffectResolver::checkCounterStep(game, step); !problem.isEmpty()) {
                return problem;
            }
        } else if (step.kind == ResolveUndoStep::LeaveBattlefield) {
            const ResolveUndoStep checked = creaturedamage::withoutShuffledAway(record.steps, at);
            if (const QString problem = creaturedamage::checkLeaveStep(game, checked); !problem.isEmpty()) {
                return problem;
            }
        } else if (step.kind == ResolveUndoStep::Life) {
            Server_Player *p = findLivePlayer(game, step.playerId);
            if (!p) {
                return QStringLiteral("an affected player is no longer in the game");
            }
            if (!p->hasLifeCounter()) {
                return QStringLiteral("%1 has no life counter").arg(p->getPlayerName());
            }
        }
        if (step.kind == ResolveUndoStep::Mill || step.kind == ResolveUndoStep::MillExile) {
            // C3b/t5b: cards a replaced damage milled must still be where the step put them.
            Server_Player *p = findLivePlayer(game, step.playerId);
            const QString zoneName = resolvearms::milledZone(step);
            Server_CardZone *holder = p ? p->getZones().value(zoneName) : nullptr;
            if (!holder || !p->getZones().value(ZoneNames::DECK)) {
                return QStringLiteral("an affected player is no longer in the game");
            }
            for (int cardId : step.milledCardIds) {
                if (resolvearms::milledCardRef(holder, cardId) < 0) {
                    return QStringLiteral("a card milled from %1's library is no longer in their %2")
                        .arg(p->getPlayerName(), zoneName == QLatin1String(ZoneNames::EXILE)  ? QStringLiteral("exile")
                                                 : zoneName == QLatin1String(ZoneNames::HAND) ? QStringLiteral("hand")
                                                 : zoneName == QLatin1String(ZoneNames::DECK)
                                                     ? QStringLiteral("library")
                                                     : QStringLiteral("graveyard"));
                }
            }
        }
        if (step.kind == ResolveUndoStep::Draw) {
            // t5b: cards a replaced damage drew must still be in hand.
            Server_Player *p = findLivePlayer(game, step.playerId);
            Server_CardZone *hand = p ? p->getZones().value(ZoneNames::HAND) : nullptr;
            if (!hand || !p->getZones().value(ZoneNames::DECK)) {
                return QStringLiteral("an affected player is no longer in the game");
            }
            for (int cardId : step.drawnCardIds) {
                if (!hand->getCard(cardId)) {
                    return QStringLiteral("a card drawn by the replaced damage is no longer in their hand");
                }
            }
        }
        if (step.kind == ResolveUndoStep::Handler && step.handler == QLatin1String("Shuffle")) {
            // A body shuffled a card away: the old order only leads back to it while the library still holds every card
            // of it, apart from those a later step here took (undone first).
            Server_Player *p = findLivePlayer(game, step.playerId);
            const Server_CardZone *deck = p ? p->getZones().value(ZoneNames::DECK) : nullptr;
            if (!deck) {
                return QStringLiteral("an affected player is no longer in the game");
            }
            QSet<int> held;
            for (const Server_Card *card : deck->getCards()) {
                held.insert(card->getId());
            }
            for (int later = at + 1; later < int(record.steps.size()); ++later) {
                const ResolveUndoStep &laterStep = record.steps.at(later);
                if (laterStep.playerId == step.playerId) {
                    for (int cardId : laterStep.drawnCardIds + laterStep.milledCardIds) {
                        held.insert(cardId);
                    }
                }
            }
            for (const QVariant &cardId : step.data.value(QStringLiteral("order")).toList()) {
                if (!held.contains(cardId.toInt())) {
                    return QStringLiteral("%1's library has changed since the damage was dealt")
                        .arg(p->getPlayerName());
                }
            }
        }
        if (step.kind == ResolveUndoStep::CreateTokens) {
            Server_Player *p = findLivePlayer(game, step.playerId);
            Server_CardZone *table = p ? p->getZones().value(ZoneNames::TABLE) : nullptr;
            for (int cardId : step.createdTokenIds) {
                if (!table || !table->getCard(cardId)) {
                    return QStringLiteral("a token made by the combat damage has moved or is gone");
                }
            }
        }
        // Damage: damage that is gone already (turn change, card moved by hand) is skipped, not a refusal.
    }
    // Phase 2: the offers the deal made go first, then the inverse of each step, last first.
    if (advance) {
        combatadvance::apply(game, *advance, ges);
    }
    effectsupport::withdrawOffers(game, record.offeredTokens, ges);
    QMap<QPair<int, int>, int> restored;
    for (int i = record.steps.size() - 1; i >= 0; --i) {
        const ResolveUndoStep &step = record.steps.at(i);
        switch (step.kind) {
            case ResolveUndoStep::Counter:
                CardEffectResolver::undoCounterStep(game, step, ges);
                break;
            case ResolveUndoStep::LeaveBattlefield: {
                const QMap<QPair<int, int>, int> ids = creaturedamage::undoLeaveStep(game, step, ges);
                for (auto it = ids.cbegin(); it != ids.cend(); ++it) {
                    restored.insert(it.key(), it.value());
                }
                break;
            }
            case ResolveUndoStep::CreateTokens: {
                Server_Player *p = findLivePlayer(game, step.playerId);
                Server_CardZone *table = p->getZones().value(ZoneNames::TABLE);
                QList<int> removedTokenIds;
                removedTokenIds.reserve(step.createdTokenIds.size());
                for (int k = step.createdTokenIds.size() - 1; k >= 0; --k) {
                    if (Server_Card *token = table->getCard(step.createdTokenIds.at(k))) {
                        removedTokenIds.prepend(token->getId());
                        // The token is destroyed on leaving the battlefield.
                        effectsupport::moveCards(ges, p, table, {token}, p->getZones().value(ZoneNames::GRAVE), 0);
                    }
                }
                if (!removedTokenIds.isEmpty()) {
                    // The redo makes the same tokens as this deal: hand their ids back in creation order.
                    p->releaseTokenIdsInCreationOrder(removedTokenIds);
                }
                break;
            }
            case ResolveUndoStep::Damage: {
                // A creature that died as the combat ended may have come back under a new id.
                ResolveUndoStep damage = step;
                damage.cardId = restored.value({step.playerId, step.cardId}, step.cardId);
                creaturedamage::undoDamageStep(game, damage, ges);
                break;
            }
            case ResolveUndoStep::CardCounter: {
                // Damage turned into counters: take them back off (a creature that left meanwhile is skipped).
                Server_Player *p = findLivePlayer(game, step.playerId);
                Server_CardZone *table = p ? p->getZones().value(ZoneNames::TABLE) : nullptr;
                // One that died in this deal was put back above, under a new id.
                const int cardId = restored.value({step.playerId, step.cardId}, step.cardId);
                if (Server_Card *held = table ? table->getCard(cardId) : nullptr) {
                    (void)mutators::setCardCounter(ges, p->getPlayerId(), table, held, step.counterId, step.counterType,
                                                   qMax(0, held->getCounter(step.counterId) - step.delta), nullptr,
                                                   false);
                }
                break;
            }
            case ResolveUndoStep::EnterHaste: {
                Server_Player *p = findLivePlayer(game, step.playerId);
                Server_CardZone *table = p ? p->getZones().value(ZoneNames::TABLE) : nullptr;
                if (Server_Card *hasty =
                        table ? table->getCard(restored.value({step.playerId, step.cardId}, step.cardId)) : nullptr) {
                    hasty->setEnterHaste(false);
                }
                break;
            }
            case ResolveUndoStep::TributePaid: {
                Server_Player *p = findLivePlayer(game, step.playerId);
                Server_CardZone *table = p ? p->getZones().value(ZoneNames::TABLE) : nullptr;
                if (Server_Card *paid =
                        table ? table->getCard(restored.value({step.playerId, step.cardId}, step.cardId)) : nullptr) {
                    paid->setTributePaid(false);
                    paid->setTributeDeclined(false);
                }
                break;
            }
            case ResolveUndoStep::Renowned: {
                // KW-RENOWN: the creature that became renowned is no longer, if it is still there.
                Server_Player *p = findLivePlayer(game, step.playerId);
                Server_CardZone *table = p ? p->getZones().value(ZoneNames::TABLE) : nullptr;
                const int cardId = restored.value({step.playerId, step.cardId}, step.cardId);
                if (Server_Card *renowned = table ? table->getCard(cardId) : nullptr) {
                    renowned->setRenowned(false);
                }
                break;
            }
            case ResolveUndoStep::Mill:
            case ResolveUndoStep::MillExile: {
                Server_Player *p = findLivePlayer(game, step.playerId);
                Server_CardZone *holder = p ? p->getZones().value(resolvearms::milledZone(step)) : nullptr;
                Server_CardZone *deck = p ? p->getZones().value(ZoneNames::DECK) : nullptr;
                // Last milled goes back first, so the first milled card ends up on top again.
                for (int k = step.milledCardIds.size() - 1; holder && deck && k >= 0; --k) {
                    const int ref = resolvearms::milledCardRef(holder, step.milledCardIds.at(k));
                    if (ref < 0) {
                        continue;
                    }
                    CardToMove ret;
                    ret.set_card_id(ref);
                    mutators::moveCard(p, ges, holder, {&ret}, deck, 0, 0, false);
                }
                break;
            }
            case ResolveUndoStep::Life:
                if (Server_Player *p = findLivePlayer(game, step.playerId)) {
                    p->changeLife(-step.lifeDelta, ges, false, true);
                }
                break;
            case ResolveUndoStep::Draw: {
                Server_Player *p = findLivePlayer(game, step.playerId);
                Server_CardZone *hand = p ? p->getZones().value(ZoneNames::HAND) : nullptr;
                Server_CardZone *deck = p ? p->getZones().value(ZoneNames::DECK) : nullptr;
                // Last drawn goes back first, so the first drawn card ends up on top again.
                for (int k = step.drawnCardIds.size() - 1; hand && deck && k >= 0; --k) {
                    const int cardId = step.drawnCardIds.at(k);
                    CardToMove ret;
                    ret.set_card_id(cardId);
                    mutators::moveCard(p, ges, hand, {&ret}, deck, 0, 0, false);
                    p->forgetDrawnCard(cardId);
                }
                break;
            }
            case ResolveUndoStep::Handler:
                if (const EffectHandler *handler = EffectHandlerRegistry::instance().findFamily(step.handler)) {
                    handler->undo(game, step, ges);
                }
                break;
            default:
                break;
        }
    }
    game->restoreEndedEffects(record, nullptr, ges);
    // Creatures that died come back into the combat where they were.
    if (advance) {
        combatadvance::putDiedBack(game, *advance, restored, ges);
    }
    QSet<QPair<int, int>> dealtFirstStrike;
    for (const auto &key : record.dealtFirstStrikeBefore) {
        dealtFirstStrike.insert({key.first, restored.value(key, key.second)});
    }
    if (record.combatBefore && !restored.isEmpty()) {
        state.setAttacks(mergeRestored(game, *record.combatBefore, state, restored));
        for (const auto &key : record.combatBefore->getTappedByDeclare()) {
            if (restored.contains(key)) {
                state.addTappedByDeclare(key.first, restored.value(key));
            }
        }
    }
    if (record.combatBefore) {
        // The notes the combat carried (statics that could not be evaluated) are part of what the deal changed.
        QList<CombatIssue> issues = record.combatBefore->getIssues();
        for (CombatIssue &issue : issues) {
            issue.cardId = restored.value({issue.playerId, issue.cardId}, issue.cardId);
        }
        state.setIssues(issues);
    }
    state.setDamageStep(record.combatStepBefore);
    state.setDealtFirstStrike(dealtFirstStrike);
    undoslots::restore(game, record.tableSlots, ges);
    if (advance) {
        game->recomputeStatics(ges); // the effects that expired are back
    }
    combat::sendChanged(game, ges);
    return {};
}
