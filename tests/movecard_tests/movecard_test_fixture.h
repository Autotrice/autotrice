/** @file movecard_test_fixture.h
 *  @brief The test doubles movecard tests share: a server with its own card scripts, clients that drop or keep
 *         what they are sent, and random numbers that are the lowest unless queued. Built once in
 *         movecard_test_fixture.
 *  @ingroup Tests
 *
 *  A test takes the ones it uses with `using movecard_test::ScriptedServer;` (and so on) inside its own unnamed
 *  namespace, or names a variant what the test calls it
 *  (`using QuietUserInterface = movecard_test::NoticeRecordingUserInterface;`). A test that needs something else
 *  keeps its own class. MoveCardTestBase is the fixture they share: the seats, their clients and the game.
 *  scripts/movecard_fixture_codemod.py moves the tests whose copy is the same as one here (#4655).
 */

#pragma once

#include "game/server_game.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <QStringList>
#include <deque>
#include <gtest/gtest.h>
#include <libcockatrice/protocol/pb/game_event.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <string>
#include <utility>

namespace movecard_test
{

/// Always draws the lowest number: shuffles keep their order and dice roll their minimum.
class LowestRng : public RNG_Abstract
{
public:
    unsigned int rand(int min, int) override;
};

/// The same as LowestRng, under the name some tests use.
class QuietRng : public RNG_Abstract
{
public:
    unsigned int rand(int min, int) override;
};

/// LowestRng that counts its draws.
class CountingRng : public RNG_Abstract
{
public:
    int calls = 0;
    unsigned int rand(int min, int) override;
};

/// Draws the queued results, front first; the lowest number once the queue runs out.
class QueuedRng : public RNG_Abstract
{
public:
    std::deque<int> queue;
    unsigned int rand(int min, int) override;
};

/// QueuedRng with a QList queue.
class ListQueuedRng : public RNG_Abstract
{
public:
    QList<unsigned int> queued;
    unsigned int rand(int min, int) override;
};

/// A logged-in client that drops whatever the server sends it.
class QuietUserInterface : public Server_AbstractUserInterface
{
public:
    QuietUserInterface(Server *_server, const ServerInfo_User &_userInfo);
    int getLastCommandTime() const override;
    bool addSaidMessageSize(int) override;
    void sendProtocolItem(const Response &) override;
    void sendProtocolItem(const SessionEvent &) override;
    void sendProtocolItem(const GameEventContainer &) override;
    void sendProtocolItem(const RoomEvent &) override;
};

/// Keeps the type of every game log notice it is sent.
class NoticeRecordingUserInterface : public QuietUserInterface
{
public:
    using QuietUserInterface::QuietUserInterface;
    using QuietUserInterface::sendProtocolItem;
    void sendProtocolItem(const GameEventContainer &container) override;
    QList<int> notices;
};

/// NoticeRecordingUserInterface that also keeps why each resolve was refused.
class RefusalRecordingUserInterface : public QuietUserInterface
{
public:
    using QuietUserInterface::QuietUserInterface;
    using QuietUserInterface::sendProtocolItem;
    void sendProtocolItem(const GameEventContainer &container) override;
    QList<int> notices;
    QStringList refusals;
};

/// NoticeRecordingUserInterface that also keeps the reveals.
class RevealRecordingUserInterface : public QuietUserInterface
{
public:
    using QuietUserInterface::QuietUserInterface;
    using QuietUserInterface::sendProtocolItem;
    void sendProtocolItem(const GameEventContainer &container) override;
    QList<int> notices;
    QList<std::pair<int, int>> reveals; ///< (whose hand, how many cards this user was shown)
};

/// Keeps every game event it is sent, in `seen`.
class SeenEventsUserInterface : public QuietUserInterface
{
public:
    using QuietUserInterface::QuietUserInterface;
    using QuietUserInterface::sendProtocolItem;
    void sendProtocolItem(const GameEventContainer &container) override;
    QList<GameEvent> seen;
};

/// Keeps every game event it is sent, in `sent`.
class SentEventsUserInterface : public QuietUserInterface
{
public:
    using QuietUserInterface::QuietUserInterface;
    using QuietUserInterface::sendProtocolItem;
    void sendProtocolItem(const GameEventContainer &container) override;
    QList<GameEvent> sent;
};

/// A server whose card scripts are the ones the test adds to `library`. Clearing `hasLibrary` makes it a server
/// with none.
class ScriptedServer : public FakeServer
{
public:
    using Server::addRoom;
    rules::CardScriptLibrary library;
    bool hasLibrary = true;
    const rules::CardScriptLibrary *getCardScriptLibrary() const override;
};

/// ScriptedServer whose prompts time out after @p Seconds.
template <int Seconds> class PromptTimeoutScriptedServer : public ScriptedServer
{
public:
    int getPromptTimeoutSeconds() const override
    {
        return Seconds;
    }
};

/// How MoveCardTestBase::startSeatedGame() sets a game up.
struct SeatedGameOptions
{
    std::string deck;       ///< every seat's deck, in the native format
    bool commander = false; ///< commander rules
    bool automate = true;   ///< card effects automation
    int life = 40;          ///< starting life total
    int seats = 0;          ///< how many of the fixture's users sit down; 0 is all of them
};

/// Creates @p game in @p room, seats the first @p seats of @p uis (all of the same deck), starts it and keeps every
/// opening hand. Fails the calling test if a step is refused.
void startSeatedGame(Server_Game *&game,
                     Server_Room *room,
                     const ServerInfo_User &creator,
                     const QList<Server_AbstractUserInterface *> &uis,
                     Server_Player **players,
                     const SeatedGameOptions &options,
                     ResponseContainer &rc);

/// The fixture the movecard tests share: @p Players logged-in users "A", "B", ... with a @p Client each on a
/// @p Table server that draws from a @p Rng. A test adds its scripts in SetUp() and calls startSeatedGame().
template <int Players, class Rng, class Client, class Table> class MoveCardTestBase : public ::testing::Test
{
public: // some fixtures are driven by free functions beside their tests
    Rng testRng;
    Table server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[Players];
    Client *uis[Players] = {};
    Server_Game *game = nullptr;
    Server_Player *players[Players] = {};

    void SetUp() override
    {
        rng = &testRng;
        for (int i = 0; i < Players; ++i) {
            users[i].set_name(std::string(1, char('A' + i)));
            users[i].set_user_level(ServerInfo_User::IsRegistered);
            uis[i] = new Client(&server, users[i]);
        }
    }

    void TearDown() override
    {
        delete game;
        for (auto *ui : uis) {
            delete ui;
        }
        rng = nullptr;
    }

    void startSeatedGame(const SeatedGameOptions &options, ResponseContainer &rc)
    {
        const int seats = options.seats > 0 ? options.seats : Players;
        QList<Server_AbstractUserInterface *> seated;
        for (int i = 0; i < seats; ++i) {
            seated.append(uis[i]);
        }
        movecard_test::startSeatedGame(game, &room, users[0], seated, players, options, rc);
    }

    void startSeatedGame(const SeatedGameOptions &options)
    {
        ResponseContainer rc(0);
        startSeatedGame(options, rc);
    }
};

} // namespace movecard_test
