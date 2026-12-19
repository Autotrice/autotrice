#ifndef SERVER_COMMANDER_PARTY_H
#define SERVER_COMMANDER_PARTY_H

#include <QHash>
#include <QString>
#include <libcockatrice/rules/commander_party.h>

class Server_Game;
class Server_Player;
class GameEventStorage;
class Event_GameStateChanged;

/**
 * Commander Party: a WPN event rules layer on top of a Commander game.
 *
 * Server-owned state only: the party card each player picked, the shared play
 * aid's position token, the table's counters and each player's counters and
 * status. The ruleset definition (cards, spaces, counter names and their text)
 * comes from rules::party in libcockatrice_rules and is sent to every client
 * with the state, so no client keeps its own copy.
 */
class Server_CommanderParty
{
public:
    /// Binds the game and the ruleset. The ruleset pointer is a catalog entry and outlives the game.
    void init(Server_Game *game, const rules::party::PartyRulesetDef *ruleset);

    bool active() const
    {
        return game != nullptr && ruleset != nullptr;
    }
    const rules::party::PartyRulesetDef *getRuleset() const
    {
        return ruleset;
    }

    int getPosition() const
    {
        return position;
    }
    /// A player's marker on a per-player board (their start space until moved).
    int getPlayerPosition(int playerId) const;
    int getCounter(const QString &key) const;
    int getPlayerCounter(int playerId, const QString &key) const;
    QString getPlayerCard(int playerId) const;
    QString getPlayerStatus(int playerId) const;

    /// Copies the ruleset and the table's state into a game state event.
    void fillState(Event_GameStateChanged &event) const;

    // Actions. Each returns false and changes nothing when it is refused; a
    // successful one sends its own events through @p ges.
    bool chooseCard(Server_Player *player, const QString &cardId, GameEventStorage &ges);
    /// Moves the shared token, or @p playerId's marker on a per-player board (playerId -1 is the shared token).
    bool setPosition(int value, int playerId, GameEventStorage &ges);
    bool advancePosition(int delta, int playerId, GameEventStorage &ges);
    bool changeCounter(const QString &key, int delta, GameEventStorage &ges);
    bool changePlayerCounter(int playerId, const QString &key, int delta, GameEventStorage &ges);
    bool setStatus(int playerId, const QString &statusId, GameEventStorage &ges);
    bool moveCounters(const QString &fromKey, const QString &toKey, int playerId, int amount, GameEventStorage &ges);

private:
    const rules::party::PartyCardDef *findCard(const QString &cardId) const;
    const rules::party::PartySpaceDef *findSpace(const QString &spaceId) const;
    const rules::party::PartyCounterDef *findCounterDef(const QString &key, bool perPlayer) const;
    const rules::party::PartyStatusDef *findStatus(const QString &statusId) const;
    /// Makes or removes the automated effects that follow from the state (party card choice, play aid position).
    void refreshEffects(GameEventStorage &ges);
    void clearEffects();

    Server_Game *game = nullptr;
    const rules::party::PartyRulesetDef *ruleset = nullptr;
    int position = 0;
    QHash<int, int> playerPositions; ///< per-player boards only
    QHash<QString, int> counters;
    QHash<int, QString> cards;    ///< player id -> party card id
    QHash<int, QString> statuses; ///< player id -> status id
    QHash<int, QHash<QString, int>> playerCounters;
    QHash<int, int> cardTokens;  ///< player id -> command-zone token card id
    QHash<int, int> cardEffects; ///< player id -> EffectStatic id
    int spaceEffect = -1;        ///< EffectStatic id of the current space, if automated
    int boardToken = -1;         ///< command-zone token card id holding the space effect's script
};

#endif
