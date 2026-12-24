#ifndef GAME_CONFIG_H
#define GAME_CONFIG_H

#include <QList>
#include <QString>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>

/** Deck construction limits of a Commander limited event (the server maps them to DeckRules). */
struct CommanderLimitedConfig
{
    int deckSize = 100;
    bool singleton = true;
    bool deckSizeIsMinimum = false;
    int maxCommanders = 1;
    bool ignoreColorIdentity = false;
};

struct GameConfig
{
    ServerInfo_User creatorInfo;
    int gameId = -1;
    QString description;
    QString password;
    int maxPlayers = 2;
    QList<int> gameTypes;
    bool onlyBuddies = false;
    bool onlyRegistered = false;
    bool spectatorsAllowed = false;
    bool spectatorsNeedPassword = false;
    bool spectatorsCanTalk = true;
    bool spectatorsSeeEverything = true;
    int startingLifeTotal = 20;
    bool shareDecklistsOnLoad = true;
    bool shufflePlayers = false;
    bool commanderRules = false;
    bool automateCardEffects = false;
    /// A prerelease event lobby (cockatrice-commander#720): never starts, the host pairs match games from it.
    bool prereleaseEvent = false;
    /// A Draft Commander game: the seated players draft in the lobby, then play one Commander pod.
    bool draftEvent = false;
    /// The event is a sealed Commander event: Commander decks and 40-life Commander pods.
    bool sealedCommander = false;
    /// A prerelease event's rounds and, for sealed Commander, players per pod.
    int prereleaseRounds = 3;
    int prereleasePodSize = 4;
    /// Minutes per event round, for the clock shown in the lobby (not enforced).
    int prereleaseRoundMinutes = 50;
    /// The event's resume code (empty outside events).
    QString prereleaseCode;
    /// The Commander limited rules of the event (sealed Commander).
    CommanderLimitedConfig commanderLimited;
    QString commanderPartyRuleset; ///< a ruleset id from libcockatrice_rules/commander_party.h; empty is off
};

#endif
