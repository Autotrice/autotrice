/** @file server_draft_event_test.cpp
 *  @brief The Draft Commander lobby: packs, pick-and-pass waves and drafted pools.
 *  @ingroup Tests
 */

#include "game/server_abstract_participant.h"
#include "game/server_abstract_player.h"
#include "game/server_game.h"
#include "libcockatrice/protocol/pb/event_draft.pb.h"
#include "libcockatrice/protocol/pb/game_event_container.pb.h"
#include "libcockatrice/protocol/pb/response.pb.h"
#include "libcockatrice/protocol/pb/server_message.pb.h"
#include "libcockatrice/protocol/pb/serverinfo_game.pb.h"
#include "libcockatrice/server/dev/servatrice_in_memory_database_interface.h"
#include "server.h"
#include "server_draft.h"
#include "server_draft_deck_validation.h"
#include "server_draft_event.h"
#include "server_prerelease_event.h"
#include "server_prerelease_pools.h"
#include "server_protocolhandler.h"
#include "server_response_containers.h"
#include "server_room.h"

#include <QCoreApplication>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_leave_game.pb.h>
#include <libcockatrice/protocol/pb/commands.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/response_deck_validation.pb.h>
#include <libcockatrice/protocol/pb/room_commands.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/protocol/pb/session_commands.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <memory>
#include <vector>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{

class FakeServer : public Server
{
public:
    explicit FakeServer(Server_DatabaseInterface *db)
    {
        setDatabaseInterface(db);
    }
    void insertRoom(Server_Room *newRoom)
    {
        addRoom(newRoom);
    }
};

class EventHandler : public Server_ProtocolHandler
{
public:
    EventHandler(Server *_server, Server_DatabaseInterface *_db) : Server_ProtocolHandler(_server, _db)
    {
    }
    QString getAddress() const override
    {
        return {};
    }
    QString getConnectionType() const override
    {
        return {};
    }

    Response::ResponseCode lastResponseCode = Response::RespNothing;
    QList<Event_DraftStarted> started;
    QList<Event_DraftState> states;
    Response_Draft lastDraft;

protected:
    void transmitProtocolItem(const ServerMessage &item) override
    {
        if (item.message_type() == ServerMessage::RESPONSE) {
            lastResponseCode = item.response().response_code();
            if (item.response().HasExtension(Response_Draft::ext)) {
                lastDraft = item.response().GetExtension(Response_Draft::ext);
            }
        } else if (item.message_type() == ServerMessage::GAME_EVENT_CONTAINER) {
            for (const GameEvent &event : item.game_event_container().event_list()) {
                if (event.HasExtension(Event_DraftStarted::ext)) {
                    started.append(event.GetExtension(Event_DraftStarted::ext));
                }
                if (event.HasExtension(Event_DraftState::ext)) {
                    states.append(event.GetExtension(Event_DraftState::ext));
                }
            }
        }
    }
};

PrereleasePoolCard poolCard(const char *name)
{
    PrereleasePoolCard card;
    card.set_name(name);
    card.set_set("fra");
    card.set_collector_number("1");
    card.set_count(1);
    return card;
}

DraftPack pack(std::initializer_list<const char *> names)
{
    DraftPack out;
    for (const char *name : names) {
        *out.add_card() = poolCard(name);
    }
    return out;
}

QStringList namesOf(const QList<PrereleasePoolCard> &cards)
{
    QStringList out;
    for (const PrereleasePoolCard &card : cards) {
        out.append(QString::fromStdString(card.name()));
    }
    out.sort();
    return out;
}

class DraftEventTest : public ::testing::Test
{
protected:
    Servatrice_InMemoryDatabaseInterface db;
    FakeServer server{&db};
    Server_Room *room = nullptr;
    int nextCmdId = 1;
    std::vector<std::unique_ptr<EventHandler>> players; // players[0] is the host
    QHash<QString, EventHandler *> byName;

    void SetUp() override
    {
        const QStringList names{"host", "p2", "p3", "p4", "p5", "p6", "p7", "p8", "p9", "p10"};
        for (int i = 0; i < names.size(); ++i) {
            ServerInfo_User user;
            user.set_name(names.at(i).toStdString());
            user.set_user_level(ServerInfo_User::IsUser | ServerInfo_User::IsRegistered);
            user.set_id(i + 1);
            db.addUser(user);
        }
        db.setAuthenticationResult(PasswordRight);
        room = new Server_Room(1, 1000, "test room", "", "", "", false, "Welcome", QStringList(), &server);
        server.insertRoom(room);
        for (int i = 0; i < names.size(); ++i) {
            players.push_back(std::make_unique<EventHandler>(&server, &db));
            byName.insert(names.at(i), players.back().get());
            login(*players.back(), names.at(i));
        }
    }

    void TearDown() override
    {
        delete room; // drop the games while the handlers are alive
        room = nullptr;
    }

    Response::ResponseCode send(EventHandler &h, CommandContainer &cont)
    {
        cont.set_cmd_id(nextCmdId++);
        h.processCommandContainer(cont);
        return h.lastResponseCode;
    }

    void login(EventHandler &h, const QString &name)
    {
        CommandContainer cont;
        Command_Login cmd;
        cmd.set_user_name(name.toStdString());
        cmd.add_clientfeatures("commander_rules_v1");
        cont.add_session_command()->MutableExtension(Command_Login::ext)->CopyFrom(cmd);
        ASSERT_EQ(send(h, cont), Response::RespOk);
        CommandContainer joinRoom;
        Command_JoinRoom jr;
        jr.set_room_id(1);
        joinRoom.add_session_command()->MutableExtension(Command_JoinRoom::ext)->CopyFrom(jr);
        ASSERT_EQ(send(h, joinRoom), Response::RespOk);
    }

    int createDraftGame(bool regular = false)
    {
        CommandContainer cont;
        cont.set_room_id(1);
        Command_CreateGame cmd;
        cmd.set_description(regular ? "Regular draft" : "Draft Commander");
        cmd.set_max_players(8);
        cmd.set_draft_event(true);
        if (regular) {
            cmd.set_prerelease_event(true);
        } else {
            // The Draft Commander preset sends these explicitly; the server may or may not force them.
            cmd.set_commander_rules(true);
            cmd.set_starting_life_total(40);
        }
        cont.add_room_command()->MutableExtension(Command_CreateGame::ext)->CopyFrom(cmd);
        EXPECT_EQ(send(*players[0], cont), Response::RespOk);
        return room->getGames().lastKey();
    }

    Response::ResponseCode nextRound(EventHandler &h, int eventId)
    {
        CommandContainer cont;
        cont.set_room_id(1);
        Command_PrereleaseNextRound cmd;
        cmd.set_event_id(eventId);
        cont.add_room_command()->MutableExtension(Command_PrereleaseNextRound::ext)->CopyFrom(cmd);
        return send(h, cont);
    }

    Response::ResponseCode join(EventHandler &h, int gameId, bool spectator = false)
    {
        CommandContainer cont;
        cont.set_room_id(1);
        Command_JoinGame cmd;
        cmd.set_game_id(gameId);
        cmd.set_spectator(spectator);
        cont.add_room_command()->MutableExtension(Command_JoinGame::ext)->CopyFrom(cmd);
        return send(h, cont);
    }

    int seatedGame(int count = 3)
    {
        const int gameId = createDraftGame();
        for (int i = 1; i < count; ++i) {
            EXPECT_EQ(join(*players[i], gameId), Response::RespOk);
        }
        return gameId;
    }

    Response::ResponseCode start(EventHandler &h,
                                 int gameId,
                                 const char *set = "fra",
                                 int packs = 1,
                                 int pickSeconds = 90,
                                 const QList<PrereleasePoolCard> &cube = {},
                                 int packSize = 15)
    {
        CommandContainer cont;
        cont.set_room_id(1);
        Command_DraftStart cmd;
        cmd.set_game_id(gameId);
        cmd.set_set_code(set);
        cmd.set_packs(packs);
        cmd.set_pick_seconds(pickSeconds);
        cmd.set_pack_size(packSize);
        for (const PrereleasePoolCard &card : cube) {
            *cmd.add_cube() = card;
        }
        cont.add_room_command()->MutableExtension(Command_DraftStart::ext)->CopyFrom(cmd);
        return send(h, cont);
    }

    Response::ResponseCode submit(EventHandler &h, int gameId, std::initializer_list<DraftPack> packs)
    {
        CommandContainer cont;
        cont.set_room_id(1);
        Command_DraftSubmitPacks cmd;
        cmd.set_game_id(gameId);
        for (const DraftPack &p : packs) {
            *cmd.add_pack() = p;
        }
        cont.add_room_command()->MutableExtension(Command_DraftSubmitPacks::ext)->CopyFrom(cmd);
        return send(h, cont);
    }

    Response::ResponseCode pick(EventHandler &h, int gameId, int index, const QString &player = {})
    {
        CommandContainer cont;
        cont.set_room_id(1);
        Command_DraftPick cmd;
        cmd.set_game_id(gameId);
        cmd.set_card_index(index);
        if (!player.isEmpty()) {
            cmd.set_player_name(player.toStdString());
        }
        cont.add_room_command()->MutableExtension(Command_DraftPick::ext)->CopyFrom(cmd);
        return send(h, cont);
    }

    /** The seats the draft was started with, in pod order. */
    QStringList seatsOf(const EventHandler &h) const
    {
        QStringList out;
        for (int i = 0; i < h.started.last().seat_size(); ++i) {
            out.append(QString::fromStdString(h.started.last().seat(i)));
        }
        return out;
    }

    /**
     * Takes @p name out of the lobby as a player, as a disconnect would. @p drain runs the queued playerLeft
     * that picks for the absent seat; a test can keep it pending to act in the window before it runs.
     */
    void leaveGame(int gameId, const QString &name, bool drain = true)
    {
        Server_Game *game = room->getGames().value(gameId);
        ASSERT_NE(game, nullptr);
        Server_AbstractPlayer *player = nullptr;
        for (Server_AbstractPlayer *candidate : game->getPlayers()) {
            if (QString::fromStdString(candidate->getUserInfo()->name()) == name) {
                player = candidate;
            }
        }
        ASSERT_NE(player, nullptr);
        GameCommand leave;
        leave.MutableExtension(Command_LeaveGame::ext);
        ResponseContainer rc(1);
        GameEventStorage ges;
        ASSERT_EQ(player->processGameCommand(leave, rc, ges), Response::RespOk);
        if (drain) {
            QCoreApplication::processEvents(); // the queued playerLeft picks for the absent seat
        }
    }
};

TEST_F(DraftEventTest, TheHostStartsAndThePacksAreDealtAndPassed)
{
    const int gameId = seatedGame();
    EXPECT_EQ(start(*players[1], gameId), Response::RespFunctionNotAllowed);
    EXPECT_EQ(start(*players[0], gameId), Response::RespOk);
    ASSERT_EQ(players[0]->started.size(), 1);
    EXPECT_EQ(players[0]->started.first().set_code(), "fra");
    EXPECT_EQ(players[0]->started.first().seat_size(), 3);
    EXPECT_EQ(start(*players[0], gameId), Response::RespContextError); // once

    EXPECT_EQ(submit(*players[0], gameId, {pack({"h1", "h2"})}), Response::RespOk);
    EXPECT_EQ(submit(*players[1], gameId, {pack({"b1", "b2"})}), Response::RespOk);
    EXPECT_EQ(submit(*players[2], gameId, {pack({"c1", "c2"})}), Response::RespOk);
    ASSERT_FALSE(players[0]->states.isEmpty());
    EXPECT_EQ(namesOf(QList<PrereleasePoolCard>(players[0]->states.last().pack().begin(),
                                                players[0]->states.last().pack().end())),
              QStringList({"h1", "h2"}));
    EXPECT_EQ(players[0]->states.last().pick_number(), 1);

    // Wave 1: everyone picks from their own pack, then packs pass left.
    EXPECT_EQ(pick(*players[0], gameId, 0), Response::RespOk);
    EXPECT_EQ(pick(*players[1], gameId, 0), Response::RespOk);
    EXPECT_EQ(pick(*players[2], gameId, 0), Response::RespOk);
    EXPECT_EQ(namesOf(QList<PrereleasePoolCard>(players[0]->states.last().pack().begin(),
                                                players[0]->states.last().pack().end())),
              QStringList({"c2"}));
    EXPECT_EQ(players[0]->states.last().pick_number(), 2);

    // Wave 2: the last picks complete the draft and fill the pools.
    EXPECT_EQ(pick(*players[0], gameId, 0), Response::RespOk);
    EXPECT_EQ(pick(*players[1], gameId, 0), Response::RespOk);
    EXPECT_EQ(pick(*players[2], gameId, 0), Response::RespOk);
    EXPECT_TRUE(players[0]->states.last().complete());
    EXPECT_TRUE(players[2]->lastDraft.complete());

    Server_Game *game = room->getGames().value(gameId);
    ASSERT_TRUE(game);
    EXPECT_TRUE(game->isDraftComplete());

    Server_PrereleasePools &pools = server.getPrereleasePools();
    QList<PrereleasePoolCard> hostPool;
    ASSERT_EQ(pools.fetch(gameId, "host", "host", hostPool), Server_PrereleasePools::Status::Ok);
    EXPECT_EQ(namesOf(hostPool), QStringList({"c2", "h1"}));
    QList<PrereleasePoolCard> p3Pool;
    ASSERT_EQ(pools.fetch(gameId, "p3", "p3", p3Pool), Server_PrereleasePools::Status::Ok);
    EXPECT_EQ(namesOf(p3Pool), QStringList({"b2", "c1"}));
}

TEST_F(DraftEventTest, RefusalsLeaveTheDraftUnchanged)
{
    const int gameId = seatedGame(2);
    EXPECT_EQ(submit(*players[0], gameId, {pack({"h1"})}), Response::RespContextError); // not started
    EXPECT_EQ(pick(*players[0], gameId, 0), Response::RespContextError);
    ASSERT_EQ(start(*players[0], gameId), Response::RespOk);
    EXPECT_EQ(pick(*players[0], gameId, 0), Response::RespContextError); // no pack yet
    EXPECT_EQ(submit(*players[0], gameId, {pack({"h1", "h2"})}), Response::RespOk);
    EXPECT_EQ(submit(*players[0], gameId, {pack({"h3", "h4"})}), Response::RespContextError); // once
    EXPECT_EQ(submit(*players[1], gameId, {pack({"p1"})}), Response::RespContextError);       // a different size
    EXPECT_EQ(submit(*players[1], gameId, {pack({"p1", "p2"})}), Response::RespOk);
    EXPECT_EQ(pick(*players[0], gameId, 5), Response::RespContextError); // no such card
    EXPECT_EQ(pick(*players[0], gameId, 0), Response::RespOk);
    EXPECT_EQ(pick(*players[0], gameId, 0), Response::RespContextError); // already picked
    EXPECT_FALSE(players[0]->states.last().complete());
}

TEST_F(DraftEventTest, TheHostMayPickForAnAbsentPlayer)
{
    const int gameId = seatedGame(2);
    ASSERT_EQ(start(*players[0], gameId), Response::RespOk);
    ASSERT_EQ(submit(*players[0], gameId, {pack({"h1", "h2"})}), Response::RespOk);
    ASSERT_EQ(submit(*players[1], gameId, {pack({"p1", "p2"})}), Response::RespOk);
    EXPECT_EQ(pick(*players[1], gameId, 0, "host"), Response::RespFunctionNotAllowed);
    EXPECT_EQ(pick(*players[0], gameId, 0), Response::RespOk);
    EXPECT_EQ(pick(*players[0], gameId, 0, "p2"), Response::RespOk);
}

TEST_F(DraftEventTest, ASeatedGameAdvertisesItselfAndNeedsTwoPlayers)
{
    const int gameId = createDraftGame();
    Server_Game *game = room->getGames().value(gameId);
    ASSERT_TRUE(game);
    ServerInfo_Game info;
    game->getInfo(info);
    EXPECT_TRUE(info.draft_event());
    EXPECT_TRUE(info.commander_rules());
    EXPECT_EQ(start(*players[0], gameId), Response::RespContextError); // only the host is seated
}

TEST_F(DraftEventTest, ARegularDraftEventIsAPrereleaseEventAndPairsOnlyAfterTheDraft)
{
    const int gameId = createDraftGame(true);
    for (int i = 1; i < 3; ++i) {
        ASSERT_EQ(join(*players[i], gameId), Response::RespOk);
    }
    Server_Game *game = room->getGames().value(gameId);
    ASSERT_TRUE(game);
    ServerInfo_Game info;
    game->getInfo(info);
    EXPECT_TRUE(info.draft_event());
    EXPECT_TRUE(info.prerelease_event());
    EXPECT_FALSE(info.commander_rules());
    EXPECT_EQ(game->getStartingLifeTotal(), 20);
    EXPECT_EQ(game->getMaxPlayers(), Server_PrereleaseEvent::kMaxPlayers); // several pods may draft
    EXPECT_TRUE(room->getDraftEvent(gameId));
    EXPECT_TRUE(room->getPrereleaseEvent(gameId));

    // The Swiss rounds wait for the draft.
    EXPECT_EQ(nextRound(*players[0], gameId), Response::RespContextError);
    ASSERT_EQ(start(*players[0], gameId, "fra", 1), Response::RespOk);
    ASSERT_EQ(submit(*players[0], gameId, {pack({"h1", "h2"})}), Response::RespOk);
    ASSERT_EQ(submit(*players[1], gameId, {pack({"p1", "p2"})}), Response::RespOk);
    ASSERT_EQ(submit(*players[2], gameId, {pack({"q1", "q2"})}), Response::RespOk);
    for (int wave = 0; wave < 2; ++wave) {
        for (int seat = 0; seat < 3; ++seat) {
            ASSERT_EQ(pick(*players[seat], gameId, 0), Response::RespOk);
        }
    }
    EXPECT_TRUE(room->getDraftEvent(gameId)->complete());
    QCoreApplication::processEvents(); // round 1 is paired as soon as the draft ends
    EXPECT_EQ(nextRound(*players[0], gameId), Response::RespContextError); // the round is already open

    Server_Game *match = nullptr;
    for (Server_Game *other : room->getGames()) {
        if (other->getPrereleaseEventId() == gameId) {
            match = other;
            break;
        }
    }
    ASSERT_NE(match, nullptr);
    EXPECT_FALSE(match->getCommanderRules());
    EXPECT_EQ(match->getStartingLifeTotal(), 20);
    EXPECT_NE(dynamic_cast<Server_DraftDeckValidation *>(match->getDeckValidationStrategy()), nullptr);

    // A regular draft deck: the drafted cards plus basic lands, at least 40, no commander needed.
    Server_AbstractPlayer *seated = match->getPlayers().first();
    const QString name = QString::fromStdString(seated->getUserInfo()->name());
    QList<PrereleasePoolCard> pool;
    ASSERT_EQ(server.getPrereleasePools().fetch(gameId, name, name, pool), Server_PrereleasePools::Status::Ok);
    int drafted = 0;
    for (const PrereleasePoolCard &card : pool) {
        drafted += static_cast<int>(card.count());
    }
    auto selectDeck = [&](int total, ResponseContainer &rc) {
        DeckList deck;
        for (const PrereleasePoolCard &card : pool) {
            deck.addCards(QString::fromStdString(card.name()), static_cast<int>(card.count()), DECK_ZONE_MAIN, -1,
                          {"FRA"});
        }
        deck.addCards("Plains", total - drafted, DECK_ZONE_MAIN, -1, {"FRA"});
        GameCommand command;
        command.MutableExtension(Command_DeckSelect::ext)->set_deck(deck.writeToString_Native().toStdString());
        GameEventStorage ges;
        return seated->processGameCommand(command, rc, ges);
    };
    ResponseContainer shortDeck(1);
    EXPECT_EQ(selectDeck(39, shortDeck), Response::RespContextError);
    const auto *why = dynamic_cast<Response_DeckValidation *>(shortDeck.getResponseExtension());
    ASSERT_NE(why, nullptr);
    EXPECT_NE(why->problems(0).find("at least 40"), std::string::npos) << why->problems(0);
    ResponseContainer legalDeck(2);
    EXPECT_EQ(selectDeck(40, legalDeck), Response::RespOk);
}

TEST_F(DraftEventTest, ADraftIsNotCommanderUnlessTheGameSaysSo)
{
    CommandContainer cont;
    cont.set_room_id(1);
    Command_CreateGame cmd;
    cmd.set_description("Regular draft");
    cmd.set_max_players(8);
    cmd.set_draft_event(true);
    cmd.set_commander_rules(false);
    cmd.set_starting_life_total(20);
    cont.add_room_command()->MutableExtension(Command_CreateGame::ext)->CopyFrom(cmd);
    ASSERT_EQ(send(*players[0], cont), Response::RespOk);
    Server_Game *game = room->getGames().value(room->getGames().lastKey());
    ASSERT_TRUE(game);
    ServerInfo_Game info;
    game->getInfo(info);
    EXPECT_TRUE(info.draft_event());
    EXPECT_FALSE(info.commander_rules());
}

TEST_F(DraftEventTest, TheClockAndACustomCubeAreAnnounced)
{
    const int gameId = seatedGame(2);
    ASSERT_EQ(start(*players[0], gameId, "", 1, 60, {poolCard("Cube A"), poolCard("Cube B")}, 2), Response::RespOk);
    ASSERT_EQ(players[0]->started.size(), 1);
    EXPECT_EQ(players[0]->started.first().pick_seconds(), 60);
    EXPECT_EQ(players[0]->started.first().cube_size(), 2);
    EXPECT_EQ(players[0]->started.first().pack_size(), 2);

    // A cube draft's packs are exactly pack_size cards, all of them from the cube.
    EXPECT_EQ(submit(*players[0], gameId, {pack({"c1"})}), Response::RespContextError);
    EXPECT_EQ(submit(*players[0], gameId, {pack({"Cube A", "not in the cube"})}), Response::RespContextError);
    EXPECT_EQ(submit(*players[0], gameId, {pack({"Cube A", "Cube B"})}), Response::RespOk);
    EXPECT_EQ(submit(*players[1], gameId, {pack({"Cube B", "Cube A"})}), Response::RespOk);
    ASSERT_FALSE(players[0]->states.isEmpty());
    EXPECT_LE(players[0]->states.last().seconds_left(), 60);
}

// #4682: a cube card carries no oversized text.
TEST_F(DraftEventTest, AnOversizedCubeCardIsRefused)
{
    const int gameId = seatedGame(2);
    PrereleasePoolCard huge = poolCard("Cube A");
    huge.set_name(std::string(10000, 'x'));
    EXPECT_EQ(start(*players[0], gameId, "", 1, 60, {huge}, 1), Response::RespContextError);
    EXPECT_TRUE(players[0]->started.isEmpty());
}

TEST_F(DraftEventTest, APlayerWhoLeavesIsAutoPicked)
{
    const int gameId = seatedGame(2);
    ASSERT_EQ(start(*players[0], gameId), Response::RespOk);
    ASSERT_EQ(submit(*players[0], gameId, {pack({"h1", "h2"})}), Response::RespOk);
    ASSERT_EQ(submit(*players[1], gameId, {pack({"p1", "p2"})}), Response::RespOk);
    ASSERT_EQ(pick(*players[0], gameId, 0), Response::RespOk);
    EXPECT_EQ(players[0]->states.last().pick_number(), 1); // p2 has not picked yet
    EXPECT_TRUE(players[0]->states.last().picked());

    Server_Game *game = room->getGames().value(gameId);
    ASSERT_TRUE(game);
    Server_AbstractPlayer *p2 = nullptr;
    for (Server_AbstractPlayer *player : game->getPlayers()) {
        if (QString::fromStdString(player->getUserInfo()->name()) == "p2") {
            p2 = player;
        }
    }
    ASSERT_TRUE(p2);
    GameCommand leave;
    leave.MutableExtension(Command_LeaveGame::ext);
    ResponseContainer rc(1);
    GameEventStorage ges;
    ASSERT_EQ(p2->processGameCommand(leave, rc, ges), Response::RespOk);
    QCoreApplication::processEvents(); // the queued playerLeft picks for the absent seat

    EXPECT_EQ(players[0]->states.last().pick_number(), 2);
}

TEST_F(DraftEventTest, ARunningDraftLocksItsSeats)
{
    const int gameId = createDraftGame(true);
    ASSERT_EQ(join(*players[1], gameId), Response::RespOk);
    ASSERT_EQ(join(*players[2], gameId), Response::RespOk);
    ASSERT_EQ(start(*players[0], gameId), Response::RespOk);

    EXPECT_EQ(join(*players[3], gameId), Response::RespContextError); // not a drafter
    EXPECT_EQ(join(*players[3], gameId, true), Response::RespOk);     // watching is fine

    leaveGame(gameId, "p2");
    EXPECT_EQ(join(*players[1], gameId), Response::RespOk); // a drafter may come back
}

TEST_F(DraftEventTest, MoreThanEightPlayersDraftInPods)
{
    auto sizes = [](const QList<QStringList> &pods) {
        QList<int> out;
        for (const QStringList &pod : pods) {
            out.append(pod.size());
        }
        return out;
    };
    QStringList sixteen;
    for (int i = 0; i < 16; ++i) {
        sixteen << QStringLiteral("s%1").arg(i);
    }
    EXPECT_EQ(sizes(Server_DraftEvent::splitIntoPods(sixteen.mid(0, 10))), QList<int>({5, 5}));
    EXPECT_EQ(sizes(Server_DraftEvent::splitIntoPods(sixteen.mid(0, 9))), QList<int>({5, 4}));
    EXPECT_EQ(sizes(Server_DraftEvent::splitIntoPods(sixteen.mid(0, 8))), QList<int>({8}));
    EXPECT_EQ(sizes(Server_DraftEvent::splitIntoPods(sixteen)), QList<int>({8, 8}));

    const QStringList names{"host", "p2", "p3", "p4", "p5", "p6", "p7", "p8", "p9", "p10"};
    QHash<QString, EventHandler *> byName;
    for (int i = 0; i < names.size(); ++i) {
        byName.insert(names.at(i), players[i].get());
    }

    const int gameId = createDraftGame(true);
    for (int i = 1; i < names.size(); ++i) {
        ASSERT_EQ(join(*players[i], gameId), Response::RespOk);
    }
    ASSERT_EQ(start(*players[0], gameId, "fra", 1), Response::RespOk);
    for (const QString &name : names) {
        ASSERT_EQ(submit(*byName.value(name), gameId, {pack({"a", "b"})}), Response::RespOk);
    }
    // Each pod picks on its own: two waves of one pick per seat.
    for (const QStringList &pod : Server_DraftEvent::splitIntoPods(names)) {
        for (int wave = 0; wave < 2; ++wave) {
            for (const QString &name : pod) {
                ASSERT_EQ(pick(*byName.value(name), gameId, 0), Response::RespOk);
            }
        }
    }
    EXPECT_TRUE(room->getDraftEvent(gameId)->complete());
    for (const QString &name : names) {
        QList<PrereleasePoolCard> pool;
        ASSERT_EQ(server.getPrereleasePools().fetch(gameId, name, name, pool), Server_PrereleasePools::Status::Ok);
        EXPECT_EQ(namesOf(pool), QStringList({"a", "b"}));
    }

    // The whole lobby, pods included, plays the event's Swiss rounds, paired without the host's click.
    QCoreApplication::processEvents();
    EXPECT_EQ(nextRound(*players[0], gameId), Response::RespContextError);
    int matches = 0;
    for (Server_Game *game : room->getGames()) {
        if (game->getPrereleaseEventId() == gameId) {
            ++matches;
        }
    }
    EXPECT_EQ(matches, 5);
}

TEST_F(DraftEventTest, AnExpiredPickClockPicksForEveryone)
{
    const int gameId = seatedGame(3);
    ASSERT_EQ(start(*players[0], gameId), Response::RespOk);
    ASSERT_EQ(submit(*players[0], gameId, {pack({"h1", "h2"})}), Response::RespOk);
    ASSERT_EQ(submit(*players[1], gameId, {pack({"p1", "p2"})}), Response::RespOk);
    ASSERT_EQ(submit(*players[2], gameId, {pack({"q1", "q2"})}), Response::RespOk);
    const auto event = room->getDraftEvent(gameId);
    ASSERT_TRUE(event);
    EXPECT_FALSE(event->complete());

    event->expireWave(0); // wave 1: one card for each seat, then the packs pass
    EXPECT_FALSE(event->complete());
    event->expireWave(0); // wave 2: the last cards
    EXPECT_TRUE(event->complete());
    EXPECT_TRUE(players[0]->states.last().complete());
}

TEST_F(DraftEventTest, AnExpiredPickClockPicksOnlyItsOwnWave)
{
    const int gameId = seatedGame(3);
    ASSERT_EQ(start(*players[0], gameId), Response::RespOk);
    ASSERT_EQ(submit(*players[0], gameId, {pack({"h1", "h2"})}), Response::RespOk);
    ASSERT_EQ(submit(*players[1], gameId, {pack({"p1", "p2"})}), Response::RespOk);
    ASSERT_EQ(submit(*players[2], gameId, {pack({"q1", "q2"})}), Response::RespOk);
    const auto event = room->getDraftEvent(gameId);
    ASSERT_TRUE(event);

    const QStringList seats = seatsOf(*players[0]);
    ASSERT_EQ(seats.size(), 3);
    const QString late = seats.first(); // the only seat that has not picked wave 1
    for (const QString &name : seats) {
        if (name != late) {
            ASSERT_EQ(pick(*byName.value(name), gameId, 0), Response::RespOk);
        }
    }
    event->expireWave(0); // the late seat ends wave 1; wave 2 has not started for anyone

    for (const QString &name : seats) {
        if (name == late) {
            continue;
        }
        const Event_DraftState &state = byName.value(name)->states.last();
        EXPECT_EQ(state.pick_number(), 2) << name.toStdString();
        EXPECT_FALSE(state.picked()) << name.toStdString(); // the next wave's clock has not run out
        EXPECT_EQ(state.pack_size(), 1) << name.toStdString();
    }
}

TEST_F(DraftEventTest, APickThatAdvancesAnotherPodPushesItsState)
{
    const int gameId = createDraftGame(true);
    for (int i = 1; i < 9; ++i) {
        ASSERT_EQ(join(*players[i], gameId), Response::RespOk);
    }
    ASSERT_EQ(start(*players[0], gameId, "fra", 1, 90, {}, 3), Response::RespOk);
    const QStringList seats = seatsOf(*players[0]);
    for (const QString &name : seats) {
        ASSERT_EQ(submit(*byName.value(name), gameId, {pack({"a", "b", "c"})}), Response::RespOk);
    }
    const QList<QStringList> pods = Server_DraftEvent::splitIntoPods(seats);
    ASSERT_EQ(pods.size(), 2);
    const QStringList pod = pods.at(1);
    const QString absent = pod.first();
    const QString trigger = pods.at(0).first();

    // Every present seat of the pod picks wave 1, so only the absent seat is missing from it.
    for (const QString &name : pod) {
        if (name != absent) {
            ASSERT_EQ(pick(*byName.value(name), gameId, 0), Response::RespOk);
        }
    }
    // The leave is applied but its queued playerLeft has not run: the pick in the other pod auto-picks the
    // absent seat and ends the wave, so this pod's players must still get the new wave's state.
    leaveGame(gameId, absent, false);
    ASSERT_EQ(pick(*byName.value(trigger), gameId, 0), Response::RespOk);

    for (const QString &name : pod) {
        if (name == absent) {
            continue;
        }
        const Event_DraftState &state = byName.value(name)->states.last();
        EXPECT_EQ(state.pick_number(), 2) << name.toStdString();
        EXPECT_FALSE(state.picked()) << name.toStdString();
    }
    QCoreApplication::processEvents(); // the queued playerLeft still runs, harmlessly
}

} // namespace

int main(int argc, char **argv)
{
    QCoreApplication application(argc, argv);
    ::testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}
