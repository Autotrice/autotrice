/** @file phase_count_test.cpp
 *  @brief PhaseCount$ on Phase triggers: the Nth time a phase begins in a turn.
 *         Has its own scripts and deck; scripts are made-up cards in Forge syntax.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QFile>
#include <QList>
#include <QProcessEnvironment>
#include <QString>
#include <gtest/gtest.h>
#include <iostream>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
#include <libcockatrice/protocol/pb/command_concede.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_create_token.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_draw_cards.pb.h>
#include <libcockatrice/protocol/pb/command_flip_card.pb.h>
#include <libcockatrice/protocol/pb/command_inc_counter.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_next_turn.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_active_phase.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/command_set_phase_stops.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_delete_arrow.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_card.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>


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

class QuietUserInterface : public Server_AbstractUserInterface
{
public:
    QuietUserInterface(Server *_server, const ServerInfo_User &_userInfo) : Server_AbstractUserInterface(_server)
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
    void sendProtocolItem(const GameEventContainer &container) override
    {
        for (const GameEvent &event : container.event_list()) {
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                notices.append(event.GetExtension(Event_GameLogNotice::ext).notice_type());
            }
        }
    }
    QList<int> notices;
    void sendProtocolItem(const RoomEvent &) override
    {
    }
};

/// A server with a card script library, as Servatrice has when game/forge_cardsfolder is set.
class ScriptedServer : public FakeServer
{
public:
    rules::CardScriptLibrary library;
    const rules::CardScriptLibrary *getCardScriptLibrary() const override
    {
        return &library;
    }
};

const char *kScripts[][2] = {
    {"first", "Name:Test First\nManaCost:2\nTypes:Artifact\n"
              "T:Mode$ Phase | Phase$ Upkeep | PhaseCount$ 1 | ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ Go\n"
              "SVar:Go:DB$ GainLife | LifeAmount$ 1\n"},
    {"second", "Name:Test Second\nManaCost:2\nTypes:Artifact\n"
               "T:Mode$ Phase | Phase$ Upkeep | PhaseCount$ 2 | ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ Go\n"
               "SVar:Go:DB$ GainLife | LifeAmount$ 1\n"},
    {"mains", "Name:Test Mains\nManaCost:2\nTypes:Artifact\n"
              "T:Mode$ Phase | Phase$ Main | PhaseCount$ 2 | ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ Go\n"
              "SVar:Go:DB$ GainLife | LifeAmount$ 1\n"},
    {"computed", "Name:Test Computed\nManaCost:2\nTypes:Artifact\n"
                 "T:Mode$ Phase | Phase$ Upkeep | PhaseCount$ X | ValidPlayer$ You | Execute$ Go\n"
                 "SVar:Go:DB$ GainLife | LifeAmount$ 1\nSVar:X:Count$xPaid\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test First", "Test Second", "Test Mains", "Test Computed"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class PhaseCountTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};
    ResponseContainer rc{0};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        for (int i = 0; i < 3; ++i) {
            users[i].set_name(std::string(1, char('A' + i)));
            users[i].set_user_level(ServerInfo_User::IsRegistered);
            uis[i] = new QuietUserInterface(&server, users[i]);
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

    void startGame(bool automate = true)
    {
        GameConfig config{.creatorInfo = users[0],
                          .gameId = 1,
                          .description = QString(),
                          .password = QString(),
                          .maxPlayers = 3,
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
                          .commanderRules = false,
                          .automateCardEffects = automate};
        game = new Server_Game(config, &room);
        for (auto *ui : uis) {
            game->addPlayer(ui, rc, GameRoleInfo{}, false);
        }
        const auto all = game->getPlayers();
        for (int i = 0; i < 3; ++i) {
            players[i] = qobject_cast<Server_Player *>(all.value(i));
            ASSERT_NE(players[i], nullptr);
            Command_DeckSelect cmd;
            cmd.set_deck(makeDeck());
            GameEventStorage ges;
            ASSERT_EQ(players[i]->cmdDeckSelect(cmd, rc, ges), Response::RespOk);
            players[i]->setReadyStart(true);
        }
        QMetaObject::invokeMethod(game, "doStartGameIfReady", Qt::DirectConnection, Q_ARG(bool, false));
        ASSERT_TRUE(game->getGameStarted());
        keepAllOpeningHands(game);
        ASSERT_EQ(game->getActivePlayer(), players[0]->getPlayerId());
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from the library to @p player's battlefield, outside any command.
    static Server_Card *put(Server_Player *player, const QString &name)
    {
        const QList<Server_Card *> deck = zone(player, ZoneNames::DECK)->getCards();
        for (int i = 0; i < deck.size(); ++i) {
            if (deck[i]->getName() == name) {
                const QList<Server_Card *> before = zone(player, ZoneNames::TABLE)->getCards();
                CardToMove move;
                move.set_card_id(i);
                GameEventStorage ges;
                EXPECT_EQ(
                    player->moveCard(ges, zone(player, ZoneNames::DECK), {&move}, zone(player, ZoneNames::TABLE), 0, 0),
                    Response::RespOk);
                for (Server_Card *card : zone(player, ZoneNames::TABLE)->getCards()) {
                    if (!before.contains(card)) {
                        return card;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    Response::ResponseCode phase(Server_Player *player, int newPhase)
    {
        GameCommand command;
        command.MutableExtension(Command_SetActivePhase::ext)->set_phase(newPhase);
        GameEventStorage ges;
        passAsJudge(command, ges);
        return player->processGameCommand(command, rc, ges);
    }

    Response::ResponseCode setStops(Server_Player *player, quint32 mask)
    {
        GameCommand command;
        command.MutableExtension(Command_SetPhaseStops::ext)->set_phase_mask(mask);
        GameEventStorage ges;
        return player->processGameCommand(command, rc, ges);
    }

    int stopCount(int who) const
    {
        return int(uis[who]->notices.count(int(Event_GameLogNotice::PHASE_STOP)));
    }

    int totalNotices() const
    {
        int total = 0;
        for (auto *ui : uis) {
            total += ui->notices.size();
        }
        return total;
    }

    Response::ResponseCode nextTurn(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_NextTurn::ext);
        GameEventStorage ges;
        passAsJudge(command, ges);
        return player->processGameCommand(command, rc, ges);
    }

    static QList<Server_Card *> offers(Server_Player *player)
    {
        QList<Server_Card *> result;
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                result.append(card);
            }
        }
        return result;
    }

    int noticeCount(Event_GameLogNotice::NoticeType type) const
    {
        return int(uis[0]->notices.count(int(type)));
    }
};


} // namespace

TEST_F(PhaseCountTest, EachExtraUpkeepCountsOneMoreAndOnlyTheNthOffers)
{
    startGame();
    put(players[0], "Test First");
    put(players[0], "Test Second");
    ASSERT_EQ(phase(players[0], 1), Response::RespOk);
    QList<Server_Card *> tokens = offers(players[0]);
    ASSERT_EQ(tokens.size(), 1);
    EXPECT_EQ(tokens[0]->getName(), "Test First");

    ASSERT_EQ(phase(players[0], 8), Response::RespOk);
    game->addExtraPhase(8, 1, 1, -1, 2);
    ASSERT_EQ(phase(players[0], 9), Response::RespOk);
    EXPECT_EQ(game->getActivePhase(), 1);
    tokens = offers(players[0]);
    ASSERT_EQ(tokens.size(), 2);
    EXPECT_EQ(tokens[1]->getName(), "Test Second");

    ASSERT_EQ(phase(players[0], 2), Response::RespOk); // a second extra upkeep: the third, nothing counts 3
    EXPECT_EQ(offers(players[0]).size(), 2);
}

TEST_F(PhaseCountTest, TheCountRestartsEachTurn)
{
    startGame();
    put(players[0], "Test First");
    ASSERT_EQ(phase(players[0], 1), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    ASSERT_EQ(nextTurn(players[0]), Response::RespOk);
    ASSERT_EQ(nextTurn(players[1]), Response::RespOk);
    ASSERT_EQ(nextTurn(players[2]), Response::RespOk);
    ASSERT_EQ(game->getActivePlayer(), players[0]->getPlayerId());
    ASSERT_EQ(phase(players[0], 1), Response::RespOk);
    EXPECT_EQ(offers(players[0]).size(), 2) << "this turn's first upkeep counts from one again";
}

TEST_F(PhaseCountTest, CombinedMainsCountTogether)
{
    startGame();
    put(players[0], "Test Mains");
    ASSERT_EQ(phase(players[0], 3), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty()) << "the first main phase is not the second";
    ASSERT_EQ(phase(players[0], 9), Response::RespOk);
    EXPECT_EQ(offers(players[0]).size(), 1);
}

TEST_F(PhaseCountTest, ComputedCountIsNotAutomated)
{
    startGame();
    put(players[0], "Test Computed");
    ASSERT_EQ(phase(players[0], 1), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty());
}
