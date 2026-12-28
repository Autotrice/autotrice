/** @file attacks_player_test.cpp
 *  @brief W23-2: Attacks trigger Attacked$ Player.* forms: W23-2: Attacks trigger Attacked$ Player.* forms
 *         Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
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
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (this test is in grouped-tests.cmake).

namespace
{

class QuietRng : public RNG_Abstract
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

const char *kScripts[][2] = {
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"youwatch", "Name:Test You Watch\nManaCost:2\nTypes:Artifact\n"
                 "T:Mode$ Attacks | ValidCard$ Creature.OppCtrl | Attacked$ Player.You | TriggerZones$ Battlefield | "
                 "Execute$ TrigLife\nSVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"otherwatch",
     "Name:Test Other Watch\nManaCost:2\nTypes:Artifact\n"
     "T:Mode$ Attacks | ValidCard$ Creature.YouCtrl | Attacked$ Player.Other | TriggerZones$ Battlefield | "
     "Execute$ TrigLife\nSVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 28; ++i) {
        deck.addCard("Test Bear", "main");
    }
    deck.addCard("Test You Watch", "main");
    deck.addCard("Test Other Watch", "main");
    return deck.writeToString_Native().toStdString();
}

class AttacksPlayerTest : public ::testing::Test
{
protected:
    QuietRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};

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

    void startGame(bool commander = false, bool automate = true)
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
                          .commanderRules = commander,
                          .automateCardEffects = automate};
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

    static Server_Card *put(Server_Player *player, const QString &name, const char *to = ZoneNames::TABLE)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() == name) {
                    const QList<Server_Card *> before = zone(player, to)->getCards();
                    CardToMove move;
                    move.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? i : cards[i]->getId());
                    GameEventStorage ges;
                    EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, to), 0, 0),
                              Response::RespOk);
                    for (Server_Card *moved : zone(player, to)->getCards()) {
                        if (!before.contains(moved)) {
                            return moved;
                        }
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        return player->cmdUndoResolve(cmd, rc, ges);
    }
};

Response::ResponseCode attackAndConfirm(Server_Game *game, Server_Player *attacker, Server_Card *card, int defender)
{
    ResponseContainer rc(0);
    Command_DeclareAttacker declare;
    declare.set_card_id(card->getId());
    declare.set_defender_player_id(defender);
    declare.set_defender_card_id(-1);
    GameEventStorage ges;
    const Response::ResponseCode declared = attacker->cmdDeclareAttacker(declare, rc, ges);
    ges.sendToGame(game);
    if (declared != Response::RespOk) {
        return declared;
    }
    Command_ConfirmCombat confirm;
    confirm.set_step(Command_ConfirmCombat::ATTACKERS);
    GameEventStorage ges2;
    const Response::ResponseCode result = attacker->cmdConfirmCombat(confirm, rc, ges2);
    ges2.sendToGame(game);
    return result;
}

int offerCount(Server_Player *player)
{
    int n = 0;
    for (Server_Card *card : player->getZones().value(ZoneNames::STACK)->getCards()) {
        n += card->isOfferedTrigger() ? 1 : 0;
    }
    return n;
}

TEST_F(AttacksPlayerTest, PlayerYouOffersOnlyWhenTheWatcherControllerIsAttacked)
{
    startGame();
    put(players[1], "Test You Watch");
    put(players[2], "Test You Watch");
    game->setActivePhase(5);
    Server_Card *bear = put(players[0], "Test Bear");
    ASSERT_EQ(attackAndConfirm(game, players[0], bear, players[1]->getPlayerId()), Response::RespOk);
    EXPECT_EQ(offerCount(players[1]), 1) << "the attacked player's watcher fires";
    EXPECT_EQ(offerCount(players[2]), 0) << "a bystander's watcher does not";
}

TEST_F(AttacksPlayerTest, PlayerOtherOffersWhenSomeoneElseIsAttacked)
{
    startGame();
    put(players[0], "Test Other Watch");
    game->setActivePhase(5);
    Server_Card *bear = put(players[0], "Test Bear");
    ASSERT_EQ(attackAndConfirm(game, players[0], bear, players[1]->getPlayerId()), Response::RespOk);
    EXPECT_EQ(offerCount(players[0]), 1);
}

TEST_F(AttacksPlayerTest, UndoResolveOfAPlayerYouOfferRestoresTheLife)
{
    startGame();
    put(players[1], "Test You Watch");
    game->setActivePhase(5);
    Server_Card *bear = put(players[0], "Test Bear");
    ASSERT_EQ(attackAndConfirm(game, players[0], bear, players[1]->getPlayerId()), Response::RespOk);
    const int before = players[1]->getLifeTotal();
    Server_Card *offer = nullptr;
    for (Server_Card *card : zone(players[1], ZoneNames::STACK)->getCards()) {
        offer = card->isOfferedTrigger() ? card : offer;
    }
    ASSERT_NE(offer, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[1], offer, ges), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), before + 1);
    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[1], undo), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), before);
}

} // namespace
