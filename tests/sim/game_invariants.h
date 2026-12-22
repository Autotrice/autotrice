/**
 *  @file game_invariants.h
 *  @brief Game-state invariants shared by sim_runner (checked after every command) and scenario_runner (the
 *  "invariants" expectation). Each check returns an empty string when the invariant holds, else the violation.
 *
 *  Seats are the Server_Player array of the caller, seat i is letter 'A'+i.
 */
#ifndef TESTS_SIM_GAME_INVARIANTS_H
#define TESTS_SIM_GAME_INVARIANTS_H

#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_player.h"
#include <QString>
#include <QStringList>
#include <libcockatrice/utility/zone_names.h>

namespace gameinv
{

/// Offered triggers and tokens that vanish on a zone change are not counted as cards.
inline bool ephemeral(const Server_Card *card)
{
    return card->getDestroyOnZoneChange() || card->isOfferedTrigger();
}

inline QString seatLetter(int seat)
{
    return QString(QChar('A' + seat));
}

/// Non-token cards of seat @p seat across all its zones.
inline int cardCount(Server_Player *player)
{
    int count = 0;
    for (Server_CardZone *z : player->getZones()) {
        for (Server_Card *card : z->getCards()) {
            if (!ephemeral(card)) {
                ++count;
            }
        }
    }
    return count;
}

/// Invariant 2 (pointers): every card points at the zone that lists it, and attachments agree.
/// Returns "<rule>|<text>" or empty.
inline QString pointerViolation(Server_Player *const *players, int seats)
{
    for (int i = 0; i < seats; ++i) {
        if (players[i]->getConceded()) {
            continue;
        }
        for (Server_CardZone *z : players[i]->getZones()) {
            for (Server_Card *card : z->getCards()) {
                if (card->getZone() != z) {
                    return QString("2 card conservation|%1#%2 thinks it is in another zone than %3 of %4")
                        .arg(card->getName())
                        .arg(card->getId())
                        .arg(z->getName(), seatLetter(i));
                }
                if (z->getPlayer() != players[i]) {
                    return QString("2 card conservation|zone %1 of %2 belongs to another player")
                        .arg(z->getName(), seatLetter(i));
                }
                if (Server_Card *parent = card->getParentCard()) {
                    if (!parent->getAttachedCards().contains(card) || !parent->getZone() ||
                        parent->getZone()->getName() != ZoneNames::TABLE) {
                        return QString("2 pointer integrity|%1#%2 has a dangling parent %3")
                            .arg(card->getName())
                            .arg(card->getId())
                            .arg(parent->getName());
                    }
                }
                for (Server_Card *att : card->getAttachedCards()) {
                    if (att->getParentCard() != card) {
                        return QString("2 pointer integrity|%1 lists attached %2 that points elsewhere")
                            .arg(card->getName(), att->getName());
                    }
                }
            }
        }
    }
    return {};
}

/// Invariant 3: nothing off the battlefield keeps battlefield-only state. Returns "<rule>|<text>" or empty.
inline QString lifecycleViolation(Server_Player *const *players, int seats)
{
    for (int i = 0; i < seats; ++i) {
        if (players[i]->getConceded()) {
            continue;
        }
        for (Server_CardZone *z : players[i]->getZones()) {
            if (z->getName() == ZoneNames::TABLE) {
                continue;
            }
            for (Server_Card *card : z->getCards()) {
                if (ephemeral(card)) {
                    continue;
                }
                QStringList dirty;
                if (card->getTapped())
                    dirty << "tapped";
                if (card->getAttacking())
                    dirty << "attacking";
                if (card->getSummoningSick())
                    dirty << "summoning sick";
                if (card->getDamage() > 0)
                    dirty << "damage";
                // Rebound deliberately exiles the spell with a REBOUND marker counter (CR 702.88).
                const int reboundId = z->getName() == ZoneNames::EXILE ? card->counterIdForType(QStringLiteral("REBOUND")) : -1;
                for (auto it = card->getCounters().cbegin(); it != card->getCounters().cend(); ++it) {
                    if (it.value() > 0 && it.key() != reboundId) {
                        dirty << "counters";
                        break;
                    }
                }
                if (!card->getChosenCards().isEmpty())
                    dirty << "chosen cards";
                if (!card->getImprintedCards().isEmpty())
                    dirty << "imprinted cards";
                if (!card->getCopyOf().isEmpty())
                    dirty << "copyOf";
                if (!dirty.isEmpty()) {
                    return QString("3 lifecycle hygiene|%1#%2 in %3's %4 keeps: %5")
                        .arg(card->getName())
                        .arg(card->getId())
                        .arg(seatLetter(i), z->getName(), dirty.join(", "));
                }
            }
        }
    }
    return {};
}

} // namespace gameinv

#endif
