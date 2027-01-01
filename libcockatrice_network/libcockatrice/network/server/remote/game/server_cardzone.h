/***************************************************************************
 *   Copyright (C) 2008 by Max-Wilhelm Bruker   *
 *   brukie@laptop   *
 *                                                                         *
 *   This program is free software; you can redistribute it and/or modify  *
 *   it under the terms of the GNU General Public License as published by  *
 *   the Free Software Foundation; either version 2 of the License, or     *
 *   (at your option) any later version.                                   *
 *                                                                         *
 *   This program is distributed in the hope that it will be useful,       *
 *   but WITHOUT ANY WARRANTY; without even the implied warranty of        *
 *   MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the         *
 *   GNU General Public License for more details.                          *
 *                                                                         *
 *   You should have received a copy of the GNU General Public License     *
 *   along with this program; if not, write to the                         *
 *   Free Software Foundation, Inc.,                                       *
 *   59 Temple Place - Suite 330, Boston, MA  02111-1307, USA.             *
 ***************************************************************************/
#ifndef SERVER_CARDZONE_H
#define SERVER_CARDZONE_H

#include <QList>
#include <QMap>
#include <QSet>
#include <QString>
#include <QtGlobal>
#include <libcockatrice/protocol/pb/serverinfo_zone.pb.h>

class Server_Card;
class Server_AbstractPlayer;
class Server_AbstractParticipant;
class GameEventStorage;
namespace gamestate
{
struct Access;
}

/// y for an automated move onto the battlefield: the server picks the row from the card's types.
inline constexpr int kAutoTableRow = -2;

class Server_CardZone
{
    friend struct gamestate::Access; // game_state_snapshot.cpp: whole-state capture and restore
private:
    Server_AbstractPlayer *player;
    /// Tells the game about a card entering or leaving this zone when it is a stack (see Server_Game::stackOrder).
    void notifyStack(const Server_Card *card, bool added);
    QString name;
    bool has_coords;             // having coords means this zone has x and y coordinates
    bool exactPlacement = false; // getFreeGridColumn takes a free (x, y) as given (undo putting a card back)
    ServerInfo_Zone::ZoneType type;
    int cardsBeingLookedAt;
    QSet<int> playersWithWritePermission;
    bool alwaysRevealTopCard;
    bool alwaysLookAtTopCard;
    bool staticRevealTopCard = false; ///< MAYLOOKAT-TOPLIB: a MayLookAt$ Player static reveals the top card
    bool staticLookAtTopCard = false; ///< MAYLOOKAT-TOPLIB: a MayLookAt$ You static lets the owner look at it
    QSet<int> staticRevealedIds;      ///< hand cards a MayLookAt$ Player static has already shown to everyone
    QList<Server_Card *> cards;
    QMap<int, QMap<int, Server_Card *>> coordinateMap; // y -> (x -> card)
    QMap<int, QMultiMap<QString, int>> freePilesMap;   // y -> (cardName -> x)
    QMap<int, int> freeSpaceMap;                       // y -> x
    void invalidateStaticsIndexIfTable();
    void removeCardFromCoordMap(Server_Card *card, int oldX, int oldY);
    void insertCardIntoCoordMap(Server_Card *card, int x, int y);

public:
    Server_CardZone(Server_AbstractPlayer *_player,
                    const QString &_name,
                    bool _has_coords,
                    ServerInfo_Zone::ZoneType _type);
    ~Server_CardZone();

    [[nodiscard]] const QList<Server_Card *> &getCards() const
    {
        return cards;
    }
    int removeCard(Server_Card *card);
    int removeCard(Server_Card *card, bool &wasLookedAt);
    Server_Card *getCard(int id, int *position = nullptr, bool remove = false);

    [[nodiscard]] int getCardsBeingLookedAt() const
    {
        return cardsBeingLookedAt;
    }
    void setCardsBeingLookedAt(int _cardsBeingLookedAt)
    {
        cardsBeingLookedAt = qMax(0, _cardsBeingLookedAt);
    }
    [[nodiscard]] bool isCardAtPosLookedAt(int pos) const;
    [[nodiscard]] bool hasCoords() const
    {
        return has_coords;
    }
    [[nodiscard]] ServerInfo_Zone::ZoneType getType() const
    {
        return type;
    }
    [[nodiscard]] QString getName() const
    {
        return name;
    }
    [[nodiscard]] Server_AbstractPlayer *getPlayer() const
    {
        return player;
    }
    void getInfo(ServerInfo_Zone *info, Server_AbstractParticipant *recipient, bool omniscient);
    /// Whether @p viewer may know which card @p card is, where it lies now.
    [[nodiscard]] static bool mayKnowCard(const Server_Card *card, const Server_AbstractParticipant *viewer);

    /// While set, a card placed on a free (x, y) goes exactly there instead of the first free slot of its column.
    void setExactPlacement(bool exact)
    {
        exactPlacement = exact;
    }
    /// Sets exact placement on @p zone for the scope (an undo putting cards back where they were).
    struct ExactPlacementScope
    {
        Server_CardZone *zone;
        explicit ExactPlacementScope(Server_CardZone *z) : zone(z)
        {
            if (zone) {
                zone->setExactPlacement(true);
            }
        }
        ~ExactPlacementScope()
        {
            if (zone) {
                zone->setExactPlacement(false);
            }
        }
        ExactPlacementScope(const ExactPlacementScope &) = delete;
        ExactPlacementScope &operator=(const ExactPlacementScope &) = delete;
    };
    [[nodiscard]] const QMap<int, QMap<int, Server_Card *>> &getCoordinateMap() const
    {
        return coordinateMap;
    }
    [[nodiscard]] int getFreeGridColumn(int x, int y, const QString &cardName, bool dontStackSameName) const;
    [[nodiscard]] int getEmptyGridColumn(int y) const;
    [[nodiscard]] bool isColumnEmpty(int x, int y) const;
    [[nodiscard]] bool isColumnStacked(int x, int y) const;
    void fixFreeSpaces(GameEventStorage &ges);
    void moveCardInRow(GameEventStorage &ges, Server_Card *card, int x, int y);
    void insertCard(Server_Card *card, int x, int y);
    void updateCardCoordinates(Server_Card *card, int oldX, int oldY);
    void shuffle(int start = 0, int end = -1);
    /// Undo of a shuffle: puts the cards back in the order @p cardIds names (ids, top first). Cards no longer in the
    /// zone are skipped and cards the list does not name keep their order after the named ones.
    void restoreCardOrder(const QList<int> &cardIds);
    void clear();
    void addWritePermission(int playerId);
    [[nodiscard]] const QSet<int> &getPlayersWithWritePermission() const
    {
        return playersWithWritePermission;
    }
    /// The player's own setting OR a MayLookAt static in play (MAYLOOKAT-TOPLIB).
    [[nodiscard]] bool getAlwaysRevealTopCard() const
    {
        return alwaysRevealTopCard || staticRevealTopCard;
    }
    void setAlwaysRevealTopCard(bool _alwaysRevealTopCard)
    {
        alwaysRevealTopCard = _alwaysRevealTopCard;
    }
    /// The player's own stored setting, without the MayLookAt statics.
    [[nodiscard]] bool getOwnAlwaysRevealTopCard() const
    {
        return alwaysRevealTopCard;
    }
    [[nodiscard]] bool getOwnAlwaysLookAtTopCard() const
    {
        return alwaysLookAtTopCard;
    }
    [[nodiscard]] bool getAlwaysLookAtTopCard() const
    {
        return alwaysLookAtTopCard || staticLookAtTopCard;
    }
    void setAlwaysLookAtTopCard(bool _alwaysLookAtTopCard)
    {
        alwaysLookAtTopCard = _alwaysLookAtTopCard;
    }
    /// Hand cards a shared MayLookAt$ static has shown; derived by serverrules::applyTopCardStatics, never stored
    /// state.
    [[nodiscard]] QSet<int> &staticRevealedCardIds()
    {
        return staticRevealedIds;
    }
    /// MAYLOOKAT-TOPLIB: what the MayLookAt statics in play say, set by serverrules::applyTopCardStatics after every
    /// command. Derived from the board each time, never stored state of its own: the player's setting is kept apart.
    void setStaticTopCard(bool reveal, bool lookAt)
    {
        staticRevealTopCard = reveal;
        staticLookAtTopCard = lookAt;
    }
};

#endif
