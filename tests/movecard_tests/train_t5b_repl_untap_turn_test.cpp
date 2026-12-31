/** @file train_t5b_repl_untap_turn_test.cpp
 *  @brief t5b-repl-untap-turn: a permanent's "doesn't untap" line holds only while its gate
 *         (`CheckSVar$`/`SVarCompare$`) holds and when the card attacked during its controller's last turn
 *         (`attackedLastTurn`). Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/effect_support_untap_face_up.h"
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
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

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
    // It doesn't untap while you control another creature (`CheckSVar$ X`).
    {"slumber", "Name:Test Gated Slumber\nManaCost:2 U\nTypes:Creature Bear\nPT:2/2\n"
                "R:Event$ Untap | ActiveZones$ Battlefield | ValidCard$ Card.Self | ValidStepTurnToController$ You | "
                "Layer$ CantHappen | CheckSVar$ X | SVarCompare$ GE1\n"
                "SVar:X:Count$Valid Creature.Other+YouCtrl\n"},
    // It doesn't untap if it attacked during its controller's last turn.
    {"sled", "Name:Test Sled\nManaCost:1 R\nTypes:Creature Goblin\nPT:3/1\n"
             "R:Event$ Untap | ActiveZones$ Battlefield | ValidCard$ Card.Self+attackedLastTurn | "
             "ValidStepTurnToController$ You | Layer$ CantHappen\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 30; ++i) {
        deck.addCard(i % 3 == 0 ? "Test Bear" : i % 3 == 1 ? "Test Gated Slumber" : "Test Sled", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class ReplUntapTurnTest : public ::testing::Test
{
protected:
    QuietRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[2];
    QuietUserInterface *uis[2] = {};
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        for (int i = 0; i < 2; ++i) {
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
                          .commanderRules = false,
                          .automateCardEffects = true};
        game = new Server_Game(config, &room);
        ResponseContainer rc(0);
        for (auto *ui : uis) {
            game->addPlayer(ui, rc, GameRoleInfo{}, false);
        }
        const auto all = game->getPlayers();
        for (int i = 0; i < 2; ++i) {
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

    QList<std::pair<int, int>> restricted()
    {
        return effectsupport::untapRestrictedCards(game, server.library, players[0]->getPlayerId());
    }
};

// The CheckSVar gate is judged at the untap step: held while another creature you control is there, released once
// it is gone.
TEST_F(ReplUntapTurnTest, CheckSVarGateHoldsOnlyWhileItHolds)
{
    startGame();
    Server_Card *slumber = put(players[0], "Test Gated Slumber");
    ASSERT_TRUE(slumber);
    slumber->setTapped(true);
    const std::pair<int, int> entry{players[0]->getPlayerId(), slumber->getId()};
    EXPECT_FALSE(restricted().contains(entry)) << "X counts 0 other creatures";

    Server_Card *bear = put(players[0], "Test Bear");
    ASSERT_TRUE(bear);
    EXPECT_TRUE(restricted().contains(entry)) << "X counts 1 other creature";
}

// attackedLastTurn reads the controller's last-turn attackers: with no attack on record nothing is held (the
// positive match is covered by the rules test's facts).
TEST_F(ReplUntapTurnTest, AttackedLastTurnHoldsNothingWithoutAnAttack)
{
    startGame();
    Server_Card *sled = put(players[0], "Test Sled");
    Server_Card *bear = put(players[0], "Test Bear");
    ASSERT_TRUE(sled && bear);
    sled->setTapped(true);
    bear->setTapped(true);
    EXPECT_TRUE(restricted().isEmpty());
}

} // namespace
