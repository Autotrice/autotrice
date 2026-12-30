/** @file t8_kw_reflect_game_test.cpp
 *  @brief Reflect at runtime: each opponent may pay the cost and then creates a token copy under their own control.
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

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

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
    void sendProtocolItem(const GameEventContainer &) override
    {
    }
    void sendProtocolItem(const RoomEvent &) override
    {
    }
};

class ScriptedServer : public FakeServer
{
public:
    rules::CardScriptLibrary library;
    const rules::CardScriptLibrary *getCardScriptLibrary() const override
    {
        return &library;
    }
};

std::string makeDeck()
{
    DeckList deck;
    deck.addCard("Test Lotus", "main");
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class ReflectGameTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};

    void SetUp() override
    {
        rng = &testRng;
        server.library.addScript("forest", "Name:Forest\nTypes:Basic Land Forest\n");
        server.library.addScript("lotus", "Name:Test Lotus\nManaCost:0\nTypes:Artifact\nK:Reflect:0\n"
                                          "A:AB$ Mana | Cost$ T Exile<1/CARDNAME> | Produced$ Any | Amount$ 3\n");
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

    void startGame()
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
                          .automateCardEffects = true};
        game = new Server_Game(config, &room);
        ResponseContainer rc(0);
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
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    static Server_Card *putLotus(Server_Player *player, const char *to)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() == QLatin1String("Test Lotus")) {
                    CardToMove move;
                    move.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? i : cards[i]->getId());
                    GameEventStorage ges;
                    EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, to), 0, 0),
                              Response::RespOk);
                    return zone(player, to)->getCards().last();
                }
            }
        }
        ADD_FAILURE() << "no lotus";
        return nullptr;
    }

    static int lotusesOf(Server_Player *p)
    {
        int n = 0;
        for (Server_Card *c : zone(p, ZoneNames::TABLE)->getCards()) {
            n += c->getName() == QLatin1String("Test Lotus");
        }
        return n;
    }

    void answerAll()
    {
        for (int i = 0; i < 8 && game->getPendingResolve(); ++i) {
            Server_Player *who = nullptr;
            for (Server_Player *p : players) {
                if (p->getPlayerId() == game->getPendingResolve()->responderId) {
                    who = p;
                }
            }
            ASSERT_NE(who, nullptr);
            Command_PromptResponse cmd;
            cmd.set_prompt_id(game->getPendingResolve()->promptId);
            cmd.add_option(0);
            ResponseContainer rc(0);
            GameEventStorage ges;
            ASSERT_EQ(who->cmdPromptResponse(cmd, rc, ges), Response::RespOk);
        }
    }
};

} // namespace

TEST_F(ReflectGameTest, EachOpponentGetsATokenCopyUnderTheirOwnControlAndUndoRemovesThem)
{
    startGame();
    Server_Card *lotus = putLotus(players[0], ZoneNames::HAND);
    ASSERT_NE(lotus, nullptr);
    GameCommand command;
    auto *move = command.MutableExtension(Command_MoveCard::ext);
    move->set_start_player_id(players[0]->getPlayerId());
    move->set_start_zone(ZoneNames::HAND);
    move->mutable_cards_to_move()->add_card()->set_card_id(lotus->getId());
    move->set_target_player_id(players[0]->getPlayerId());
    move->set_target_zone(ZoneNames::TABLE);
    move->set_x(0);
    move->set_y(0);
    ResponseContainer mrc(0);
    GameEventStorage mges;
    ASSERT_EQ(players[0]->processGameCommand(command, mrc, mges), Response::RespOk);
    Server_Card *offer = nullptr;
    for (Server_Card *card : zone(players[0], ZoneNames::STACK)->getCards()) {
        if (card->isOfferedTrigger()) {
            offer = card;
        }
    }
    ASSERT_NE(offer, nullptr);
    GameEventStorage ges;
    Command_ResolveCard cmd;
    cmd.set_card_id(offer->getId());
    ResponseContainer rc(0);
    ASSERT_EQ(players[0]->cmdResolveCard(cmd, rc, ges), Response::RespOk);
    answerAll();
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(lotusesOf(players[0]), 1) << "the caster keeps only the original";
    EXPECT_EQ(lotusesOf(players[1]), 1) << "the first opponent made their own copy";
    EXPECT_EQ(lotusesOf(players[2]), 1) << "the second opponent made theirs too";
    GameEventStorage undoEvents;
    Command_UndoResolve undo;
    ResponseContainer urc(0);
    ASSERT_EQ(players[0]->cmdUndoResolve(undo, urc, undoEvents), Response::RespOk);
    EXPECT_EQ(lotusesOf(players[1]), 0);
    EXPECT_EQ(lotusesOf(players[2]), 0);
}
