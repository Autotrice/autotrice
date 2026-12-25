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
#include <QList>
#include <QPair>
#include <QRegularExpression>
#include <QString>
#include <QStringList>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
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

/// The seat that owns @p card sitting on @p table's battlefield: the "Owner: name" line of a card that changed hands
/// (see Server_AbstractPlayer::onCardBeingMoved), else the battlefield's own seat. -1 when the line names nobody.
inline int ownerSeat(Server_Player *const *players, int seats, const Server_Card *card, int table)
{
    static const QRegularExpression ownerRegex{QStringLiteral("Owner: ?([^\n]+)")};
    const QRegularExpressionMatch match = ownerRegex.match(card->getAnnotation());
    if (!match.hasMatch()) {
        return table;
    }
    const QString name = match.captured(1).trimmed();
    for (int i = 0; i < seats; ++i) {
        if (players[i]->getUserInfo() &&
            QString::compare(QString::fromStdString(players[i]->getUserInfo()->name()), name, Qt::CaseInsensitive) == 0) {
            return i;
        }
    }
    return -1;
}

/// The non-token cards seat @p seat owns: everything in its own zones except battlefield cards that changed hands
/// away, plus its cards on any seat's battlefield. A card in another player's hand, library, graveyard or exile still
/// counts against its zone's player, so it shows up as missing from its owner.
inline QList<QPair<Server_Card *, Server_CardZone *>> ownedCards(Server_Player *const *players, int seats, int seat)
{
    QList<QPair<Server_Card *, Server_CardZone *>> out;
    for (int t = 0; t < seats; ++t) {
        for (Server_CardZone *z : players[t]->getZones()) {
            const bool table = z->getName() == ZoneNames::TABLE;
            if (!table && t != seat) {
                continue;
            }
            for (Server_Card *card : z->getCards()) {
                if (!ephemeral(card) && (!table || ownerSeat(players, seats, card, t) == seat)) {
                    out.append({card, z});
                }
            }
        }
    }
    return out;
}

/// Non-token cards owned by seat @p seat (see ownedCards).
inline int cardCount(Server_Player *const *players, int seats, int seat)
{
    return ownedCards(players, seats, seat).size();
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
