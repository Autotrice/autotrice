/** @file commander_party_test.cpp
 *  @brief Tests for the Commander Party game mode: party card picks, the play aid and its counters.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_commander_party.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_commander_party.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/room_event.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/protocol/pb/session_event.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/utility/card_ref.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>
#include <limits>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{

class LowestRng : public RNG_Abstract
{
public:
    unsigned int rand(int min, int) override
    {
        return static_cast<unsigned int>(min);
    }
};

class FakeUserInterface : public Server_AbstractUserInterface
{
public:
    FakeUserInterface(Server *_server, const ServerInfo_User &_userInfo) : Server_AbstractUserInterface(_server)
    {
        setUserInfo(_userInfo);
    }
    int getLastCommandTime() const override
    {
        return 0;
    }
    bool addSaidMessageSize(int) override
    {
        return true;
    }
    void sendProtocolItem(const Response &) override
    {
    }
    void sendProtocolItem(const SessionEvent &) override
    {
    }
    void sendProtocolItem(const GameEventContainer &) override
    {
    }
    void sendProtocolItem(const RoomEvent &) override
    {
    }
};

std::string makeDeck(const QString &commander)
{
    DeckList deck;
    deck.setBannerCard(CardRef{commander});
    deck.addCard(commander, "main");
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class CommanderPartyTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    FakeServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User userA;
    ServerInfo_User userB;
    FakeUserInterface *uiA = nullptr;
    FakeUserInterface *uiB = nullptr;
    Server_Game *game = nullptr;
    Server_Player *playerA = nullptr;
    Server_Player *playerB = nullptr;

    void SetUp() override
    {
        rng = &testRng;
        userA.set_name("A");
        userA.set_user_level(ServerInfo_User::IsRegistered);
        userB.set_name("B");
        userB.set_user_level(ServerInfo_User::IsRegistered);
        uiA = new FakeUserInterface(&server, userA);
        uiB = new FakeUserInterface(&server, userB);
    }

    void TearDown() override
    {
        delete game;
        delete uiA;
        delete uiB;
        rng = nullptr;
    }

    void startGame(const QString &ruleset)
    {
        GameConfig config{.creatorInfo = userA,
                          .gameId = 1,
                          .description = QString(),
                          .password = QString(),
                          .maxPlayers = 2,
                          .gameTypes = QList<int>(),
                          .onlyBuddies = false,
                          .onlyRegistered = false,
                          .spectatorsAllowed = false,
                          .spectatorsNeedPassword = false,
                          .spectatorsCanTalk = false,
                          .spectatorsSeeEverything = false,
                          .startingLifeTotal = 40,
                          .shareDecklistsOnLoad = false,
                          .shufflePlayers = false,
                          .commanderRules = true,
                          .automateCardEffects = false,
                          .commanderPartyRuleset = ruleset};
        game = new Server_Game(config, &room);
        ResponseContainer rc(0);
        game->addPlayer(uiA, rc, GameRoleInfo{}, false);
        game->addPlayer(uiB, rc, GameRoleInfo{}, false);

        const auto players = game->getPlayers();
        playerA = qobject_cast<Server_Player *>(players.value(0));
        playerB = qobject_cast<Server_Player *>(players.value(1));
        ASSERT_NE(playerA, nullptr);
        ASSERT_NE(playerB, nullptr);

        selectDeck(playerA, "Atraxa, Praetors' Voice");
        selectDeck(playerB, "Kenrith, the Returned King");
        playerA->setReadyStart(true);
        playerB->setReadyStart(true);
        // doStartGameIfReady is a private slot reached through a queued signal; call it directly.
        QMetaObject::invokeMethod(game, "doStartGameIfReady", Qt::DirectConnection, Q_ARG(bool, false));
        ASSERT_TRUE(game->getGameStarted());
        keepAllOpeningHands(game);
    }

    static void selectDeck(Server_Player *player, const QString &commander)
    {
        Command_DeckSelect cmd;
        cmd.set_deck(makeDeck(commander));
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(player->cmdDeckSelect(cmd, rc, ges), Response::RespOk);
    }

    static Response::ResponseCode send(Server_Player *player, Command_CommanderParty cmd)
    {
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCommanderParty(cmd, rc, ges);
    }
};

TEST_F(CommanderPartyTest, StartsWithTheRulesetsBoard)
{
    startGame(QStringLiteral("blb"));
    Server_CommanderParty &party = game->getCommanderParty();
    ASSERT_TRUE(party.active());
    ASSERT_EQ(party.getRuleset()->id, QStringLiteral("blb"));
    // The Season Token starts on Pyreswipe Hawk, the first space.
    EXPECT_EQ(party.getPosition(), party.getRuleset()->startIndex);
    EXPECT_FALSE(party.getRuleset()->cards.isEmpty());
}

TEST_F(CommanderPartyTest, PlayerChoosesAPartyCardOnce)
{
    startGame(QStringLiteral("blb"));
    Server_CommanderParty &party = game->getCommanderParty();
    const QString cardId = party.getRuleset()->cards.first().id;

    Command_CommanderParty choose;
    choose.set_action(Command_CommanderParty::CHOOSE_CARD);
    choose.set_card_id(cardId.toStdString());
    EXPECT_EQ(send(playerA, choose), Response::RespOk);
    EXPECT_EQ(party.getPlayerCard(0), cardId);

    // A second pick, or one from the other player taking the same card, still works for them (duplicates
    // are allowed), but this player can't change theirs.
    choose.set_card_id(party.getRuleset()->cards.last().id.toStdString());
    EXPECT_EQ(send(playerA, choose), Response::RespContextError);
    EXPECT_EQ(party.getPlayerCard(0), cardId);

    // The pick shows up as a token in the command zone.
    Server_CardZone *command = playerA->getZones().value(ZoneNames::COMMAND);
    ASSERT_NE(command, nullptr);
    bool found = false;
    for (Server_Card *card : command->getCards()) {
        found = found || (card->getName() == party.getRuleset()->cards.first().name);
    }
    EXPECT_TRUE(found);
}

TEST_F(CommanderPartyTest, UnknownCardOrActionIsRefused)
{
    startGame(QStringLiteral("blb"));
    Command_CommanderParty choose;
    choose.set_action(Command_CommanderParty::CHOOSE_CARD);
    choose.set_card_id("no-such-card");
    EXPECT_EQ(send(playerA, choose), Response::RespContextError);

    Command_CommanderParty emptyPick;
    emptyPick.set_action(Command_CommanderParty::CHOOSE_CARD);
    EXPECT_EQ(send(playerA, emptyPick), Response::RespContextError);

    Command_CommanderParty badCounter;
    badCounter.set_action(Command_CommanderParty::SET_COUNTER);
    badCounter.set_counter_key("no-such-counter");
    badCounter.set_amount(1);
    EXPECT_EQ(send(playerA, badCounter), Response::RespContextError);
}

TEST_F(CommanderPartyTest, SeasonWheelMovesAndWraps)
{
    startGame(QStringLiteral("blb"));
    Server_CommanderParty &party = game->getCommanderParty();
    const int count = int(party.getRuleset()->spaces.size());

    Command_CommanderParty move;
    move.set_action(Command_CommanderParty::ADVANCE_POSITION);
    move.set_amount(1);
    EXPECT_EQ(send(playerA, move), Response::RespOk);
    EXPECT_EQ(party.getPosition(), (party.getRuleset()->startIndex + 1) % count);

    move.set_amount(-1);
    EXPECT_EQ(send(playerA, move), Response::RespOk);
    EXPECT_EQ(party.getPosition(), party.getRuleset()->startIndex);

    // The wheel wraps: one step back from the start is the last space, and forward returns.
    move.set_amount(-1);
    EXPECT_EQ(send(playerA, move), Response::RespOk);
    EXPECT_EQ(party.getPosition(), count - 1);
    move.set_amount(1);
    EXPECT_EQ(send(playerA, move), Response::RespOk);
    EXPECT_EQ(party.getPosition(), party.getRuleset()->startIndex);
}

TEST_F(CommanderPartyTest, SharedCountersClampAndMoveToAPlayer)
{
    startGame(QStringLiteral("otj"));
    Server_CommanderParty &party = game->getCommanderParty();

    Command_CommanderParty add;
    add.set_action(Command_CommanderParty::SET_COUNTER);
    add.set_counter_key("bank");
    add.set_amount(2);
    EXPECT_EQ(send(playerA, add), Response::RespOk);
    EXPECT_EQ(party.getCounter(QStringLiteral("bank")), 2);

    // Taking the vault moves every counter into the player's bounty pool.
    Command_CommanderParty rob;
    rob.set_action(Command_CommanderParty::MOVE_COUNTERS);
    rob.set_counter_key("bank");
    rob.set_target_counter_key("bounty");
    rob.set_player_id(0);
    rob.set_amount(-1);
    EXPECT_EQ(send(playerA, rob), Response::RespOk);
    EXPECT_EQ(party.getCounter(QStringLiteral("bank")), 0);
    EXPECT_EQ(party.getPlayerCounter(0, QStringLiteral("bounty")), 2);

    // A counter can't go below its minimum.
    add.set_amount(-1);
    EXPECT_EQ(send(playerA, add), Response::RespContextError);
    EXPECT_EQ(party.getCounter(QStringLiteral("bank")), 0);
}

TEST_F(CommanderPartyTest, StatusesAreSetByTheirPlayerOrAJudge)
{
    startGame(QStringLiteral("otj"));
    Server_CommanderParty &party = game->getCommanderParty();

    Command_CommanderParty status;
    status.set_action(Command_CommanderParty::SET_STATUS);
    status.set_player_id(0);
    status.set_status_id("onTheRun");
    EXPECT_EQ(send(playerA, status), Response::RespOk);
    EXPECT_EQ(party.getPlayerStatus(0), QStringLiteral("onTheRun"));

    // Someone else's status needs the judge role.
    status.set_player_id(1);
    EXPECT_EQ(send(playerA, status), Response::RespFunctionNotAllowed);
    EXPECT_TRUE(party.getPlayerStatus(1).isEmpty());

    status.set_status_id("no-such-status");
    status.set_player_id(0);
    EXPECT_EQ(send(playerA, status), Response::RespContextError);
}

TEST_F(CommanderPartyTest, PerPlayerBoardsMoveEachMarker)
{
    startGame(QStringLiteral("dsk"));
    Server_CommanderParty &party = game->getCommanderParty();
    ASSERT_TRUE(party.getRuleset()->positionPerPlayer);
    const int start = party.getRuleset()->startIndex;
    EXPECT_EQ(party.getPlayerPosition(0), start);
    EXPECT_EQ(party.getPlayerPosition(1), start);

    Command_CommanderParty move;
    move.set_action(Command_CommanderParty::ADVANCE_POSITION);
    move.set_amount(2);
    move.set_player_id(0);
    EXPECT_EQ(send(playerA, move), Response::RespOk);
    EXPECT_EQ(party.getPlayerPosition(0), start + 2);
    EXPECT_EQ(party.getPlayerPosition(1), start);

    // Another player's marker needs the judge role.
    move.set_player_id(1);
    EXPECT_EQ(send(playerA, move), Response::RespFunctionNotAllowed);

    // The board is a track, not a ring: it stops at the last space.
    move.set_player_id(0);
    move.set_amount(1000);
    EXPECT_EQ(send(playerA, move), Response::RespOk);
    EXPECT_EQ(party.getPlayerPosition(0), int(party.getRuleset()->spaces.size()) - 1);
}

TEST_F(CommanderPartyTest, BoardWithoutAMarkerCannotMove)
{
    // A board with spaces but no marker (position: false) is a list of places: the token stays put.
    startGame(QStringLiteral("otj"));
    Server_CommanderParty &party = game->getCommanderParty();
    ASSERT_FALSE(party.getRuleset()->positionEnabled);
    ASSERT_FALSE(party.getRuleset()->spaces.isEmpty());

    Command_CommanderParty move;
    move.set_action(Command_CommanderParty::ADVANCE_POSITION);
    move.set_amount(1);
    EXPECT_EQ(send(playerA, move), Response::RespContextError);
    EXPECT_EQ(party.getPosition(), party.getRuleset()->startIndex);

    move.set_action(Command_CommanderParty::SET_POSITION);
    move.set_amount(2);
    EXPECT_EQ(send(playerA, move), Response::RespContextError);
    EXPECT_EQ(party.getPosition(), party.getRuleset()->startIndex);
}

TEST_F(CommanderPartyTest, HugeCounterAmountsClampInsteadOfWrapping)
{
    startGame(QStringLiteral("otj"));
    Server_CommanderParty &party = game->getCommanderParty();

    Command_CommanderParty add;
    add.set_action(Command_CommanderParty::SET_COUNTER);
    add.set_counter_key("bank");
    add.set_amount(999);
    EXPECT_EQ(send(playerA, add), Response::RespOk);
    EXPECT_EQ(party.getCounter(QStringLiteral("bank")), 999);

    // Adding past the maximum clamps there; it must not wrap around to the minimum.
    add.set_amount(std::numeric_limits<int>::max());
    EXPECT_EQ(send(playerA, add), Response::RespContextError);
    EXPECT_EQ(party.getCounter(QStringLiteral("bank")), 999);

    add.set_amount(std::numeric_limits<int>::min());
    EXPECT_EQ(send(playerA, add), Response::RespOk);
    EXPECT_EQ(party.getCounter(QStringLiteral("bank")), 0);
}

TEST_F(CommanderPartyTest, HugeRingMovesWrapByTheTrueAmount)
{
    startGame(QStringLiteral("blb"));
    Server_CommanderParty &party = game->getCommanderParty();
    ASSERT_TRUE(party.getRuleset()->ring);
    const int count = int(party.getRuleset()->spaces.size());
    const int start = party.getRuleset()->startIndex;

    Command_CommanderParty move;
    move.set_action(Command_CommanderParty::ADVANCE_POSITION);
    move.set_amount(1);
    EXPECT_EQ(send(playerA, move), Response::RespOk);
    ASSERT_EQ(party.getPosition(), (start + 1) % count);

    // The sum must not overflow through int on its way to the modulo.
    move.set_amount(std::numeric_limits<int>::max());
    EXPECT_EQ(send(playerA, move), Response::RespOk);
    EXPECT_EQ(party.getPosition(), int((qint64(start) + 1 + std::numeric_limits<int>::max()) % count));
}

TEST_F(CommanderPartyTest, HugeTrackMovesStopAtTheEnd)
{
    startGame(QStringLiteral("woe"));
    Server_CommanderParty &party = game->getCommanderParty();
    ASSERT_FALSE(party.getRuleset()->ring);
    const int last = int(party.getRuleset()->spaces.size()) - 1;

    Command_CommanderParty move;
    move.set_action(Command_CommanderParty::ADVANCE_POSITION);
    move.set_amount(1);
    EXPECT_EQ(send(playerA, move), Response::RespOk);
    ASSERT_EQ(party.getPosition(), 1);

    // A huge move clamps at the last space; it must not wrap to the first.
    move.set_amount(std::numeric_limits<int>::max());
    EXPECT_EQ(send(playerA, move), Response::RespOk);
    EXPECT_EQ(party.getPosition(), last);
}

TEST_F(CommanderPartyTest, NoPartyInAPlainCommanderGame)
{
    // A Commander game without a ruleset has no party state, and the command is refused.
    GameConfig config{.creatorInfo = userA,
                      .gameId = 1,
                      .description = QString(),
                      .password = QString(),
                      .maxPlayers = 2,
                      .gameTypes = QList<int>(),
                      .onlyBuddies = false,
                      .onlyRegistered = false,
                      .spectatorsAllowed = false,
                      .spectatorsNeedPassword = false,
                      .spectatorsCanTalk = false,
                      .spectatorsSeeEverything = false,
                      .startingLifeTotal = 40,
                      .shareDecklistsOnLoad = false,
                      .shufflePlayers = false,
                      .commanderRules = true,
                      .automateCardEffects = false};
    game = new Server_Game(config, &room);
    ResponseContainer rc(0);
    game->addPlayer(uiA, rc, GameRoleInfo{}, false);
    game->addPlayer(uiB, rc, GameRoleInfo{}, false);
    playerA = qobject_cast<Server_Player *>(game->getPlayers().value(0));
    ASSERT_NE(playerA, nullptr);
    selectDeck(playerA, "Atraxa, Praetors' Voice");
    playerA->setReadyStart(true);
    playerB = qobject_cast<Server_Player *>(game->getPlayers().value(1));
    selectDeck(playerB, "Kenrith, the Returned King");
    playerB->setReadyStart(true);
    QMetaObject::invokeMethod(game, "doStartGameIfReady", Qt::DirectConnection, Q_ARG(bool, false));
    ASSERT_TRUE(game->getGameStarted());
    keepAllOpeningHands(game);

    EXPECT_FALSE(game->getCommanderParty().active());
    Command_CommanderParty move;
    move.set_action(Command_CommanderParty::ADVANCE_POSITION);
    move.set_amount(1);
    EXPECT_EQ(send(playerA, move), Response::RespFunctionNotAllowed);
}

} // namespace
