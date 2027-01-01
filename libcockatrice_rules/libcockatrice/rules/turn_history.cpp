// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#include "turn_history.h"

#include <QSet>
#include <algorithm>

namespace rules
{

namespace
{
/// Whether @p keyword (`Cycling`, `Cycling:1`) is one of the words an activation records (TurnActivation::kinds).
bool isActivationKind(const QString &keyword)
{
    static const QStringList kinds = {QStringLiteral("Boast"),
                                      QStringLiteral("CountersRemovedToPayGE2"),
                                      QStringLiteral("Cycling"),
                                      QStringLiteral("Equip"),
                                      QStringLiteral("Exhaust"),
                                      QStringLiteral("Loyalty"),
                                      QStringLiteral("ManaAbility"),
                                      QStringLiteral("PowerUp"),
                                      QStringLiteral("SacrificedToPay"),
                                      QStringLiteral("TapCost"),
                                      QStringLiteral("XCost")};
    return kinds.contains(keyword.section(QLatin1Char(':'), 0, 0).section(QLatin1Char(' '), 0, 0).trimmed());
}

/// Overlays the trigger objects a resolve is about onto one stored move snapshot, so `TriggeredCard` and kin answer
/// there as they do on live facts. An unknown card identity leaves the property unanswerable rather than guessing.
void overlayTriggeredObjects(CardFacts &facts, quintptr card, const TriggeredObjectIds &objects)
{
    if (card == 0) {
        return;
    }
    if (objects.card != 0) {
        facts.triggeredCardObject.known = true;
        facts.triggeredCardObject.isObject = objects.card == card;
    }
    if (objects.attacker != 0) {
        facts.triggeredAttackerObject.known = true;
        facts.triggeredAttackerObject.isObject = objects.attacker == card;
    }
    if (objects.newCard != 0) {
        facts.triggeredNewCardObject.known = true;
        facts.triggeredNewCardObject.isObject = objects.newCard == card;
    }
    if (objects.targetKnown) {
        facts.triggeredTargetObject.known = true;
        facts.triggeredTargetObject.isObject = objects.target != 0 && objects.target == card;
    }
}
} // namespace

void TurnHistory::addMove(const TurnMove &move)
{
    if (moves.size() >= kMaxEntries) {
        movesTruncated = true;
        return;
    }
    moves.append(move);
}

void TurnHistory::addCast(const TurnCast &cast)
{
    if (casts.size() >= kMaxEntries) {
        castsTruncated = true;
    } else {
        casts.append(cast);
    }
    // Every player's "since their own last turn began" window includes this cast, whoever cast it.
    for (auto it = castsSinceLastTurn.begin(); it != castsSinceLastTurn.end(); ++it) {
        if (it->casts.size() >= kMaxEntries) {
            it->truncated = true;
        } else {
            it->casts.append(cast);
        }
    }
}

void TurnHistory::carryDamageDealers(const TurnHistory &previous)
{
    damageDoneEarlierBy = previous.damageDoneEarlierBy;
    combatDamageDoneEarlierBy = previous.combatDamageDoneEarlierBy;
    damageEarlierTruncated = previous.damageEarlierTruncated || previous.damageTruncated;
    for (auto it = previous.damageDoneBy.cbegin(); it != previous.damageDoneBy.cend(); ++it) {
        if (it.value() > 0) {
            damageDoneEarlierBy.insert(it.key());
        }
    }
    for (auto it = previous.combatDamageDoneBy.cbegin(); it != previous.combatDamageDoneBy.cend(); ++it) {
        if (it.value() > 0) {
            combatDamageDoneEarlierBy.insert(it.key());
        }
    }
}

void TurnHistory::setCastKicks(int playerId, quintptr card, int timesKicked)
{
    for (auto it = casts.rbegin(); it != casts.rend(); ++it) {
        if (it->casterId == playerId && it->card == card) {
            it->spell.card.kickedKnown = timesKicked >= 0;
            it->spell.card.kicked = timesKicked > 0;
            it->spell.card.timesKicked = std::max(0, timesKicked);
            return;
        }
    }
}

void TurnHistory::forgetLastCast(int playerId)
{
    if (casts.isEmpty() || casts.last().casterId != playerId) {
        return;
    }
    const TurnCast taken = casts.takeLast();
    // The same cast is the newest entry of every window that kept it (a truncated window dropped it).
    for (auto it = castsSinceLastTurn.begin(); it != castsSinceLastTurn.end(); ++it) {
        if (it->truncated || it->casts.isEmpty()) {
            continue;
        }
        const TurnCast &last = it->casts.last();
        if (last.casterId == taken.casterId && last.card == taken.card &&
            last.cardZoneChanges == taken.cardZoneChanges) {
            it->casts.removeLast();
        }
    }
}

void TurnHistory::addActivation(const TurnActivation &activation)
{
    if (activations.size() >= kMaxEntries) {
        activationsTruncated = true;
        return;
    }
    activations.append(activation);
}

void TurnHistory::addLandPlay(const TurnLandPlay &play)
{
    if (landPlayList.size() >= kMaxEntries) {
        landPlaysTruncated = true;
        return;
    }
    landPlayList.append(play);
}

void TurnHistory::forgetLandPlay(int playerId)
{
    for (qsizetype i = landPlayList.size() - 1; i >= 0; --i) {
        if (landPlayList.at(i).playerId == playerId) {
            landPlayList.removeAt(i);
            return;
        }
    }
}

void TurnHistory::addSacrifice(const TurnSacrifice &sac)
{
    if (sacrifices.size() >= kMaxEntries) {
        sacrificesTruncated = true;
        return;
    }
    sacrifices.append(sac);
}

namespace
{
std::optional<int> countMovesIn(const QList<TurnMove> &moves,
                                bool truncated,
                                const TriggeredObjectIds &triggeredObjects,
                                const QString &to,
                                const QString &from,
                                const ValidSelector &selector,
                                int viewerId,
                                int targetedPlayerId)
{
    int total = 0;
    bool unknown = false;
    for (const TurnMove &move : moves) {
        if ((!to.isEmpty() && move.to != to) || (!from.isEmpty() && move.from != from)) {
            continue;
        }
        CardFacts facts = move.facts;
        facts.youControl = move.controllerId == viewerId;
        // The count's source is the viewer's card (BoardView: "You" is the source's controller), so a
        // `ControlledBy CardController` filter compares against that player, not the moved card's own controller.
        facts.sourceControllerId = viewerId;
        facts.ownerKnown = move.ownerId >= 0;
        facts.youOwn = move.ownerId == viewerId;
        facts.ownedBy.targeted = targetedPlayerId;
        overlayTriggeredObjects(facts, move.card, triggeredObjects);
        const Match m = selector.matches(facts);
        if (m == Match::Unknown) {
            unknown = true;
        } else if (m == Match::Yes) {
            ++total;
        }
    }
    // A move that could not be judged may or may not have counted: only an answer that no unknown can change stands.
    if (unknown || truncated) {
        return std::nullopt;
    }
    return total;
}
} // namespace

std::optional<int> TurnHistory::countMoves(const QString &to,
                                           const QString &from,
                                           const ValidSelector &selector,
                                           int viewerId,
                                           int targetedPlayerId) const
{
    return countMovesIn(moves, movesTruncated, triggeredObjects, to, from, selector, viewerId, targetedPlayerId);
}

std::optional<int> TurnHistory::countMovesLastTurn(const QString &to,
                                                   const QString &from,
                                                   const ValidSelector &selector,
                                                   int viewerId,
                                                   int targetedPlayerId) const
{
    return countMovesIn(movesLastTurn, movesTruncatedLastTurn, triggeredObjects, to, from, selector, viewerId,
                        targetedPlayerId);
}

void TurnHistory::addAttacker(const TurnAttacker &attacker)
{
    if (attackers.size() >= kMaxEntries) {
        attackersTruncated = true;
        return;
    }
    attackers.append(attacker);
}

void TurnHistory::keepDeclarationsOf(const TurnHistory &now)
{
    attackers = now.attackers;
    attackersTruncated = now.attackersTruncated;
    attackersDeclared = now.attackersDeclared;
    attackersByCombat = now.attackersByCombat;
    blockersByCombat = now.blockersByCombat;
    blockPairsByCombat = now.blockPairsByCombat;
    blockedSinceUpkeep = now.blockedSinceUpkeep;
}

namespace
{
template <typename Records> Records entriesAddedSince(const Records &now, const Records &before)
{
    Records added;
    for (auto it = now.cbegin(); it != now.cend(); ++it) {
        auto entries = it.value();
        entries.subtract(before.value(it.key()));
        if (!entries.isEmpty()) {
            added.insert(it.key(), entries);
        }
    }
    return added;
}

template <typename Records> void removeEntries(Records &records, const Records &added)
{
    for (auto it = added.cbegin(); it != added.cend(); ++it) {
        auto found = records.find(it.key());
        if (found != records.end()) {
            found->subtract(it.value());
            if (found->isEmpty()) {
                records.erase(found);
            }
        }
    }
}
} // namespace

TurnHistory TurnHistory::blocksAddedSince(const TurnHistory &before) const
{
    TurnHistory added;
    added.blockersByCombat = entriesAddedSince(blockersByCombat, before.blockersByCombat);
    added.blockPairsByCombat = entriesAddedSince(blockPairsByCombat, before.blockPairsByCombat);
    added.blockedSinceUpkeep = entriesAddedSince(blockedSinceUpkeep, before.blockedSinceUpkeep);
    return added;
}

void TurnHistory::forgetBlocks(const TurnHistory &added)
{
    removeEntries(blockersByCombat, added.blockersByCombat);
    removeEntries(blockPairsByCombat, added.blockPairsByCombat);
    removeEntries(blockedSinceUpkeep, added.blockedSinceUpkeep);
}

std::optional<int> TurnHistory::countAttackers(const ValidSelector &selector, int viewerId) const
{
    int total = 0;
    bool unknown = attackersTruncated;
    for (const TurnAttacker &attacker : attackers) {
        CardFacts facts = attacker.facts;
        facts.youControl = attacker.controllerId == viewerId;
        facts.attacking = true;
        const Match m = selector.matches(facts);
        if (m == Match::Unknown) {
            unknown = true;
        } else if (m == Match::Yes) {
            ++total;
        }
    }
    if (unknown) {
        return std::nullopt;
    }
    return total;
}

std::optional<bool>
TurnHistory::anyMove(const QString &to, const QString &from, const ValidSelector &selector, int viewerId) const
{
    bool unknown = movesTruncated;
    for (const TurnMove &move : moves) {
        if ((!to.isEmpty() && move.to != to) || (!from.isEmpty() && move.from != from)) {
            continue;
        }
        CardFacts facts = move.facts;
        facts.youControl = move.controllerId == viewerId;
        facts.sourceControllerId = viewerId; // as in countMovesIn: the source of the count is the viewer's card
        facts.ownerKnown = move.ownerId >= 0;
        facts.youOwn = move.ownerId == viewerId;
        overlayTriggeredObjects(facts, move.card, triggeredObjects);
        const Match m = selector.matches(facts);
        if (m == Match::Yes) {
            return true;
        }
        unknown = unknown || m == Match::Unknown;
    }
    if (unknown) {
        return std::nullopt;
    }
    return false;
}

std::optional<int> TurnHistory::countCasts(const SpellFilter &filter,
                                           int viewerId,
                                           std::optional<quintptr> sourceCard,
                                           const QStringList &distinctTypes,
                                           bool greatestManaValue) const
{
    // Q1b: `CastSaSource` compares a cast entry with the resolving source. The source's mana cost is read from its
    // own cast entry (a resolving spell was cast this turn), so the `$CardManaCost` form needs no board.
    QString sourceManaCost;
    bool sourceManaCostKnown = false;
    if (sourceCard) {
        for (const TurnCast &cast : casts) {
            if (cast.card == *sourceCard) {
                sourceManaCost = cast.spell.card.manaCost;
                sourceManaCostKnown = cast.spell.card.manaCostKnown;
                break;
            }
        }
    }
    int total = 0;
    int greatest = 0;
    QSet<QString> typesSeen;
    for (const TurnCast &cast : casts) {
        SpellFacts spell = cast.spell;
        spell.card.youControl = cast.casterId == viewerId;
        if (sourceCard && cast.card) {
            const bool isSource = cast.card == *sourceCard;
            spell.card.castSaSourceKnown = true;
            spell.card.castSaSource = isSource;
            spell.card.castSaSourceManaCostKnown = true;
            spell.card.castSaSourceManaCost = isSource;
        } else if (sourceManaCostKnown && spell.card.manaCostKnown) {
            spell.card.castSaSourceManaCostKnown = true;
            spell.card.castSaSourceManaCost = spell.card.manaCost == sourceManaCost;
        }
        const Match m = filter.matches(spell);
        if (m == Match::Unknown) {
            return std::nullopt;
        }
        if (m != Match::Yes) {
            continue;
        }
        ++total;
        if (greatestManaValue) {
            // `$GreatestCardManaCost`: the largest mana value among the matching casts (0 when none match).
            if (!spell.card.cmcKnown) {
                return std::nullopt;
            }
            greatest = qMax(greatest, spell.card.cmc);
        }
        if (!distinctTypes.isEmpty()) {
            if (!spell.card.typesKnown || spell.card.typesMutable) {
                return std::nullopt; // the type line can't be trusted, so the distinct count would be a guess
            }
            for (const QString &word : distinctTypes) {
                if (spell.card.types.contains(word)) {
                    typesSeen.insert(word);
                }
            }
        }
    }
    if (castsTruncated) {
        return std::nullopt;
    }
    if (greatestManaValue) {
        return greatest;
    }
    return distinctTypes.isEmpty() ? std::optional<int>(total) : std::optional<int>(typesSeen.size());
}

std::optional<int> TurnHistory::countCastsSinceLastTurn(const SpellFilter &filter, int viewerId) const
{
    const auto window = castsSinceLastTurn.constFind(viewerId);
    if (window == castsSinceLastTurn.constEnd()) {
        return 0; // no turn began yet for this player: nothing recorded for them
    }
    int total = 0;
    for (const TurnCast &cast : window->casts) {
        SpellFacts spell = cast.spell;
        spell.card.youControl = cast.casterId == viewerId;
        const Match m = filter.matches(spell);
        if (m == Match::Unknown) {
            return std::nullopt;
        }
        if (m == Match::Yes) {
            ++total;
        }
    }
    if (window->truncated) {
        return std::nullopt;
    }
    return total;
}

std::optional<int> TurnHistory::countActivations(const ValidSelector &selector, int viewerId) const
{
    const QStringList words = selector.keywordsRead();
    const bool kindsOnly = std::all_of(words.cbegin(), words.cend(), isActivationKind);
    int total = 0;
    for (const TurnActivation &activation : activations) {
        CardFacts facts = activation.facts;
        facts.youControl = activation.playerId == viewerId;
        facts.zoneName = activation.fromZone;
        // The ability's own words (Loyalty, Cycling, ...) are read like ability words by the selector. #2846: they say
        // what was activated, so the card's own words of that sort go (a card that only has cycling was not cycled by
        // its other abilities); its other keywords stay.
        facts.keywords.removeIf(isActivationKind);
        facts.keywords += activation.kinds;
        if (kindsOnly) {
            facts.keywordsKnown = true;
            facts.keywordsIncomplete = false;
        }
        const Match m = selector.matches(facts);
        if (m == Match::Unknown) {
            return std::nullopt;
        }
        if (m == Match::Yes) {
            ++total;
        }
    }
    if (activationsTruncated) {
        return std::nullopt;
    }
    return total;
}

std::optional<int> TurnHistory::countLandPlays(const ValidSelector &selector,
                                              int viewerId,
                                              SacrificeScope scope) const
{
    int total = 0;
    for (const TurnLandPlay &play : landPlayList) {
        if ((scope == SacrificeScope::You && play.playerId != viewerId) ||
            (scope == SacrificeScope::Opponents && play.playerId == viewerId)) {
            continue;
        }
        CardFacts facts = play.facts;
        facts.youControl = play.playerId == viewerId;
        facts.ownerKnown = play.ownerId >= 0;
        facts.youOwn = play.ownerId == viewerId;
        facts.zoneName = play.fromZone;
        const Match m = selector.matches(facts);
        if (m == Match::Unknown) {
            return std::nullopt;
        }
        if (m == Match::Yes) {
            ++total;
        }
    }
    if (landPlaysTruncated) {
        return std::nullopt;
    }
    return total;
}

bool TurnHistory::noWarpCast() const
{
    if (castsTruncated) {
        return false;
    }
    for (const TurnCast &cast : casts) {
        if (!cast.spell.card.keywordsKnown) {
            return false;
        }
        for (const QString &keyword : cast.spell.card.keywords) {
            if (keyword.startsWith(QLatin1String("Warp"))) {
                return false;
            }
        }
    }
    return true;
}

std::optional<int> TurnHistory::countSacrifices(const ValidSelector &selector,
                                                int viewerId,
                                                SacrificeScope scope,
                                                std::optional<QPair<quintptr, int>> self) const
{
    int total = 0;
    bool unknown = false;
    for (const TurnSacrifice &sac : sacrifices) {
        if ((scope == SacrificeScope::You && sac.playerId != viewerId) ||
            (scope == SacrificeScope::Opponents && sac.playerId == viewerId)) {
            continue;
        }
        CardFacts facts = sac.facts;
        facts.youControl = sac.playerId == viewerId;
        facts.ownerKnown = sac.ownerId >= 0;
        facts.youOwn = sac.ownerId == viewerId;
        facts.isSource = self && sac.card == *self; // `StrictlySelf`: the same object, not only the same card
        const Match m = selector.matches(facts);
        if (m == Match::Unknown) {
            unknown = true;
        } else if (m == Match::Yes) {
            ++total;
        }
    }
    if (unknown || sacrificesTruncated) {
        return std::nullopt;
    }
    return total;
}

std::optional<int> TurnHistory::countSacrificedTypes(int viewerId) const
{
    static const QStringList coreTypes = {"Artifact", "Battle", "Creature",     "Enchantment", "Instant",
                                          "Kindred",  "Land",   "Planeswalker", "Sorcery",     "Tribal"};
    QSet<QString> seen;
    for (const TurnSacrifice &sac : sacrifices) {
        if (sac.playerId != viewerId) {
            continue;
        }
        if (!sac.facts.typesKnown) {
            return std::nullopt;
        }
        for (const QString &word : sac.facts.types) {
            if (coreTypes.contains(word)) {
                seen.insert(word);
            }
        }
    }
    if (sacrificesTruncated) {
        return std::nullopt;
    }
    return static_cast<int>(seen.size());
}

void TurnHistory::addNonCombatDamage(const TurnDamage &damage)
{
    if (nonCombatDamage.size() >= kMaxEntries) {
        damageTruncated = true;
        return;
    }
    nonCombatDamage.append(damage);
}

void TurnHistory::addDamageEvent(const TurnDamageEvent &event)
{
    if (damageEvents.size() >= kMaxEntries) {
        damageTruncated = true;
        return;
    }
    damageEvents.append(event);
}

void TurnHistory::addCounters(const TurnCounters &counters)
{
    if (countersAdded.size() >= kMaxEntries) {
        countersTruncated = true;
        return;
    }
    countersAdded.append(counters);
}

void TurnHistory::noteCountersRemoved(int playerId, const QString &kind, int change)
{
    if (playerId < 0 || change == 0 || kind.isEmpty()) {
        return;
    }
    QHash<QString, int> &byKind = countersRemoved[playerId];
    const QString key = kind.toUpper();
    const int held = qMax(0, byKind.value(key, 0) + change);
    if (held == 0) {
        byKind.remove(key);
        if (byKind.isEmpty()) {
            countersRemoved.remove(playerId);
        }
    } else {
        byKind.insert(key, held);
    }
}

int TurnHistory::countersRemovedOf(int playerId, const QString &kind) const
{
    return countersRemoved.value(playerId).value(kind.toUpper(), 0);
}

int TurnHistory::countersRemovedOfAll(const QString &kind) const
{
    const QString key = kind.toUpper();
    int total = 0;
    for (auto it = countersRemoved.cbegin(); it != countersRemoved.cend(); ++it) {
        total += it.value().value(key, 0);
    }
    return total;
}

std::optional<int> TurnHistory::countCounters(const QString &kind,
                                              bool byViewer,
                                              const ValidSelector &selector,
                                              int viewerId,
                                              const std::optional<QPair<quintptr, int>> &source) const
{
    int total = 0;
    for (const TurnCounters &entry : countersAdded) {
        if ((byViewer && entry.putterId != viewerId) || (kind != QLatin1String("Any") && entry.kind != kind)) {
            continue;
        }
        CardFacts facts = entry.facts;
        facts.youControl = entry.controllerId == viewerId;
        facts.isSource = source && entry.card == *source;
        const Match m = selector.matches(facts);
        if (m == Match::Unknown) {
            return std::nullopt;
        }
        total += m == Match::Yes ? entry.amount : 0;
    }
    if (countersTruncated) {
        return std::nullopt;
    }
    return total;
}

std::optional<int> TurnHistory::countNonCombatDamage(const ValidSelector &source, int viewerId) const
{
    int total = 0;
    bool unknown = false;
    for (const TurnDamage &damage : nonCombatDamage) {
        CardFacts facts = damage.facts;
        facts.youControl = damage.controllerId == viewerId;
        const Match m = source.matches(facts);
        if (m == Match::Unknown) {
            unknown = true;
        } else if (m == Match::Yes) {
            total += damage.amount;
        }
    }
    if (unknown || damageTruncated) {
        return std::nullopt;
    }
    return total;
}

} // namespace rules
