/** @file t5_cont_gains_abilities_of_test.cpp
 *  @brief GRANTED-ABILITIES-REST: `GainsValidAbilities$` filters and `GainsAbilitiesOfDefined$ Self|ChosenCard` on
 *         `GainsAbilitiesOf$` statics: only the named abilities are offered, read from the live board.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_granted_abilities.h"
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
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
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

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Loyal Source", "Loyal Thief", "Mana Source", "NonMana Thief", "Defined Source",
                             "Defined Thief", "Chosen Fence", "Chosen Source"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class GainsAbilitiesOfTest : public ::testing::Test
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
        server.library.addScript("loyalSource", "Name:Loyal Source\nManaCost:2\nTypes:Planeswalker Test\nLoyalty:3\n"
                                                "A:AB$ Proliferate | Cost$ AddCounter<1/LOYALTY> | Planeswalker$ True\n"
                                                "A:AB$ GainLife | Cost$ 1 | LifeAmount$ 1\n");
        server.library.addScript("loyalThief",
                                 "Name:Loyal Thief\nManaCost:2\nTypes:Planeswalker Test\nLoyalty:3\n"
                                 "S:Mode$ Continuous | AffectedDefined$ Self | GainsAbilitiesOf$ Planeswalker.Other | "
                                 "GainsValidAbilities$ Activated.Loyalty\n");
        server.library.addScript("manaSource", "Name:Mana Source\nManaCost:1\nTypes:Creature Test\nPT:1/1\n"
                                               "A:AB$ Mana | Cost$ T | Produced$ G\n"
                                               "A:AB$ GainLife | Cost$ 1 | LifeAmount$ 1\n");
        server.library.addScript("nonManaThief",
                                 "Name:NonMana Thief\nManaCost:1\nTypes:Creature Test\nPT:1/1\n"
                                 "S:Mode$ Continuous | AffectedDefined$ Self | GainsAbilitiesOf$ Creature.Other | "
                                 "GainsValidAbilities$ Activated.!ManaAbility\n");
        server.library.addScript("definedSource",
                                 "Name:Defined Source\nManaCost:2\nTypes:Planeswalker Test\nLoyalty:3\n"
                                 "A:AB$ Proliferate | Cost$ AddCounter<1/LOYALTY> | Planeswalker$ True\n"
                                 "A:AB$ GainLife | Cost$ 1 | LifeAmount$ 1\n");
        server.library.addScript("definedThief",
                                 "Name:Defined Thief\nManaCost:2\nTypes:Planeswalker Test\nLoyalty:3\n"
                                 "S:Mode$ Continuous | Affected$ Planeswalker.Other+YouCtrl | GainsAbilitiesOfDefined$ "
                                 "Self\n");
        server.library.addScript("chosenFence", "Name:Chosen Fence\nManaCost:2\nTypes:Artifact\n"
                                                "S:Mode$ Continuous | AffectedDefined$ Self | "
                                                "GainsAbilitiesOfDefined$ ChosenCard\n");
        server.library.addScript("chosenSource", "Name:Chosen Source\nManaCost:1\nTypes:Creature Test\nPT:1/1\n"
                                                 "A:AB$ GainLife | Cost$ T | LifeAmount$ 1\n");
        server.library.addScript("forest", "Name:Forest\nTypes:Basic Land Forest\n");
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
};

TEST_F(GainsAbilitiesOfTest, GainsValidAbilitiesKeepsOnlyLoyalty)
{
    startGame();
    put(players[0], "Loyal Source");
    Server_Card *thief = put(players[0], "Loyal Thief");
    ASSERT_NE(thief, nullptr);
    const QList<GainedAbility> gained = gainedAbilitiesOf(game, server.library, thief);
    ASSERT_EQ(gained.size(), 1);
    EXPECT_EQ(gained[0].line.param("Planeswalker"), "True");
    EXPECT_EQ(gained[0].svar, "#0");
}

TEST_F(GainsAbilitiesOfTest, GainsValidAbilitiesKeepsNonManaAbilities)
{
    startGame();
    put(players[0], "Mana Source");
    Server_Card *thief = put(players[0], "NonMana Thief");
    ASSERT_NE(thief, nullptr);
    const QList<GainedAbility> gained = gainedAbilitiesOf(game, server.library, thief);
    ASSERT_EQ(gained.size(), 1);
    EXPECT_EQ(gained[0].line.api, "GainLife");
}

TEST_F(GainsAbilitiesOfTest, GainsAbilitiesOfDefinedSelfReadsTheStaticsSource)
{
    startGame();
    put(players[0], "Defined Source");
    Server_Card *thief = put(players[0], "Defined Thief");
    ASSERT_NE(thief, nullptr);
    const QList<GainedAbility> gained = gainedAbilitiesOf(game, server.library, thief);
    ASSERT_EQ(gained.size(), 2);
    for (const GainedAbility &ability : gained) {
        EXPECT_EQ(ability.face->name, "Defined Source");
    }
}

TEST_F(GainsAbilitiesOfTest, GainsAbilitiesOfDefinedChosenCardReadsTheChosenCardsAbilities)
{
    startGame();
    Server_Card *fence = put(players[0], "Chosen Fence");
    Server_Card *chosen = put(players[0], "Chosen Source");
    ASSERT_NE(fence, nullptr);
    ASSERT_NE(chosen, nullptr);
    EXPECT_TRUE(gainedAbilitiesOf(game, server.library, fence).isEmpty());
    fence->setChosenCards({chosen});
    const QList<GainedAbility> gained = gainedAbilitiesOf(game, server.library, fence);
    ASSERT_EQ(gained.size(), 1);
    EXPECT_EQ(gained[0].line.api, "GainLife");
    EXPECT_EQ(gained[0].face->name, "Chosen Source");
}

} // namespace
