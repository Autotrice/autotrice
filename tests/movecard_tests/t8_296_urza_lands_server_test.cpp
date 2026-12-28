/** @file t8_296_urza_lands_server_test.cpp
 *  @brief t8-296: `Count$UrzaLands.A.B` reads land subtypes (CR 205.3i) from the battlefield facts, so a face-down
 *         permanent (CR 708.2) counts as typeless, a phased-out one (CR 702.26b) is not on the board, and a copy
 *         (CR 707.2) or a type-changing static is judged by what the permanent is now. `Count$Initiative.A.B` reads the
 *         designation (CR 725). Both run through the real Urza's Mine / Tower / Power Plant and Sarevok's Tome mana
 *         abilities.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_gap_recorder.h"
#include "game/server_player.h"
#include "game/server_rules_support.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QMap>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_designation.pb.h>
#include <libcockatrice/protocol/pb/command_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_event.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/count_expr.h>
#include <libcockatrice/rules/parsed_specs.h>
#include <libcockatrice/rules/pt_static.h>
#include <libcockatrice/rules/script_support.h>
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

const char *kScripts[][2] = {
    {"mine", "Name:Urza's Mine\nManaCost:no cost\nTypes:Land Urza's Mine\n"
             "A:AB$ Mana | Cost$ T | Produced$ C | Amount$ UrzaAmount\nSVar:UrzaAmount:Count$UrzaLands.2.1\n"},
    {"tower", "Name:Urza's Tower\nManaCost:no cost\nTypes:Land Urza's Tower\n"
              "A:AB$ Mana | Cost$ T | Produced$ C | Amount$ UrzaAmount\nSVar:UrzaAmount:Count$UrzaLands.3.1\n"},
    {"plant", "Name:Urza's Power Plant\nManaCost:no cost\nTypes:Land Urza's Power-Plant\n"
              "A:AB$ Mana | Cost$ T | Produced$ C | Amount$ UrzaAmount\nSVar:UrzaAmount:Count$UrzaLands.2.1\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"tome", "Name:Sarevok's Tome\nManaCost:4\nTypes:Artifact Book\n"
             "A:AB$ Mana | Cost$ T | Produced$ C | Amount$ X\nSVar:X:Count$Initiative.2.1\n"},
    {"moon", "Name:Blood Moon\nManaCost:2 R\nTypes:Enchantment\n"
             "S:Mode$ Continuous | Affected$ Land.nonBasic | AddType$ Mountain | RemoveLandTypes$ True\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Urza's Mine", "Urza's Tower", "Urza's Power Plant"}) {
        for (int i = 0; i < 4; ++i) {
            deck.addCard(name, "main");
        }
    }
    for (const char *name : {"Sarevok's Tome", "Blood Moon"}) {
        for (int i = 0; i < 4; ++i) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 36; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class T8296UrzaLandsServerTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[2];
    QuietUserInterface *uis[2] = {};
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};
    ResponseContainer rc{0};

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

    /// Moves @p card (anywhere) to @p to. A library card is addressed by position, another zone by card id.
    static Server_Card *moveTo(Server_Player *player, Server_Card *card, const char *to)
    {
        Server_CardZone *from = card->getZone();
        Server_CardZone *dest = zone(player, to);
        if (from == dest) {
            return card;
        }
        CardToMove move;
        move.set_card_id(from == zone(player, ZoneNames::DECK) ? from->getCards().indexOf(card) : card->getId());
        GameEventStorage ges;
        EXPECT_EQ(player->moveCard(ges, from, {&move}, dest, 0, 0), Response::RespOk);
        return dest->getCards().last();
    }

    /// The first card called @p name in the hand or library, moved to @p to.
    static Server_Card *put(Server_Player *player, const QString &name, const char *to)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            for (Server_Card *card : zone(player, from)->getCards()) {
                if (card->getName() == name) {
                    return moveTo(player, card, to);
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    /// Like put(), but the card is marked a commander first (the command zone only takes commanders).
    static Server_Card *putCommander(Server_Player *player, const QString &name, const char *to)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            for (Server_Card *card : zone(player, from)->getCards()) {
                if (card->getName() == name) {
                    card->setCommander(true);
                    return moveTo(player, card, to);
                }
            }
        }
        ADD_FAILURE() << "no commander " << name.toStdString();
        return nullptr;
    }

    /// Moves every card of @p player's hand back into their library.
    static void emptyHand(Server_Player *player)
    {
        Server_CardZone *hand = zone(player, ZoneNames::HAND);
        while (!hand->getCards().isEmpty()) {
            moveTo(player, hand->getCards().first(), ZoneNames::DECK);
        }
    }

    Response::ResponseCode tapResponse(Server_Card *land)
    {
        land->setTapped(false);
        Command_TapForMana cmd;
        cmd.set_card_id(land->getId());
        cmd.set_ability_index(0);
        ResponseContainer tapRc(0);
        GameEventStorage ges;
        return players[0]->cmdTapForMana(cmd, tapRc, ges);
    }

    static Server_Card *onTable(Server_Player *player, const QString &name)
    {
        for (Server_Card *card : zone(player, ZoneNames::TABLE)->getCards()) {
            if (card->getName() == name) {
                return card;
            }
        }
        return nullptr;
    }

    /// Taps @p land for its first mana ability and returns the colorless in @p players[0]'s pool afterwards.
    int tapAndPool(Server_Card *land)
    {
        for (Server_Counter *c : players[0]->getCounters()) {
            if (c->getName() == QLatin1String("x")) {
                c->setCount(0);
            }
        }
        EXPECT_EQ(tapResponse(land), Response::RespOk);
        for (Server_Counter *c : players[0]->getCounters()) {
            if (c->getName() == QLatin1String("x")) {
                return c->getCount();
            }
        }
        return -1;
    }

    void putSet()
    {
        for (const char *name : {"Urza's Mine", "Urza's Tower", "Urza's Power Plant"}) {
            ASSERT_NE(put(players[0], name, ZoneNames::TABLE), nullptr);
        }
    }
};

TEST_F(T8296UrzaLandsServerTest, EachLandAddsItsBiggerAmountOnlyWithTheFullSet)
{
    startGame();
    Server_Card *mine = put(players[0], "Urza's Mine", ZoneNames::TABLE);
    Server_Card *tower = put(players[0], "Urza's Tower", ZoneNames::TABLE);
    EXPECT_EQ(tapAndPool(mine), 1);
    EXPECT_EQ(tapAndPool(tower), 1);
    Server_Card *plant = put(players[0], "Urza's Power Plant", ZoneNames::TABLE);
    EXPECT_EQ(tapAndPool(plant), 2);
    EXPECT_EQ(tapAndPool(onTable(players[0], "Urza's Mine")), 2);
    EXPECT_EQ(tapAndPool(onTable(players[0], "Urza's Tower")), 3);
}

TEST_F(T8296UrzaLandsServerTest, AFaceDownPermanentIsTypelessAndTheTapStaysAutomatic)
{
    startGame();
    Server_Card *tower = put(players[0], "Urza's Tower", ZoneNames::TABLE);
    Server_Card *mine = put(players[0], "Urza's Mine", ZoneNames::TABLE);
    // CR 708.2: a face-down Power Plant has no land types, and does not stop the count being answered.
    Server_Card *plant = put(players[0], "Urza's Power Plant", ZoneNames::TABLE);
    plant->setFaceDown(true);
    EXPECT_EQ(tapAndPool(mine), 1);
    EXPECT_EQ(tapAndPool(tower), 1);
    plant->setFaceDown(false);
    EXPECT_EQ(tapAndPool(mine), 2);
}

TEST_F(T8296UrzaLandsServerTest, AFaceDownTowerDoesNotCompleteTheSet)
{
    startGame();
    Server_Card *mine = put(players[0], "Urza's Mine", ZoneNames::TABLE);
    put(players[0], "Urza's Power Plant", ZoneNames::TABLE);
    Server_Card *tower = put(players[0], "Urza's Tower", ZoneNames::TABLE);
    EXPECT_EQ(tapAndPool(mine), 2);
    tower->setFaceDown(true);
    EXPECT_EQ(tapAndPool(mine), 1);
}

TEST_F(T8296UrzaLandsServerTest, APhasedOutLandDoesNotCount)
{
    startGame();
    Server_Card *mine = put(players[0], "Urza's Mine", ZoneNames::TABLE);
    put(players[0], "Urza's Tower", ZoneNames::TABLE);
    Server_Card *plant = put(players[0], "Urza's Power Plant", ZoneNames::TABLE);
    EXPECT_EQ(tapAndPool(mine), 2);
    plant->setPhasedOut(true);
    EXPECT_EQ(tapAndPool(mine), 1);
}

TEST_F(T8296UrzaLandsServerTest, AnOpponentsLandDoesNotCount)
{
    startGame();
    Server_Card *mine = put(players[0], "Urza's Mine", ZoneNames::TABLE);
    put(players[0], "Urza's Tower", ZoneNames::TABLE);
    put(players[1], "Urza's Power Plant", ZoneNames::TABLE);
    EXPECT_EQ(tapAndPool(mine), 1);
}

TEST_F(T8296UrzaLandsServerTest, ACopyOfAnUrzaLandCountsByWhatItIsNow)
{
    startGame();
    Server_Card *mine = put(players[0], "Urza's Mine", ZoneNames::TABLE);
    put(players[0], "Urza's Tower", ZoneNames::TABLE);
    // CR 707.2: a Forest that is a copy of Urza's Power Plant has that land's subtypes, not Forest's.
    Server_Card *clone = put(players[0], "Forest", ZoneNames::TABLE);
    EXPECT_EQ(tapAndPool(mine), 1);
    clone->setCopyOf("Urza's Power Plant");
    EXPECT_EQ(tapAndPool(mine), 2);
}

TEST_F(T8296UrzaLandsServerTest, ATypeChangingStaticLeavesTheTapToThePlayer)
{
    startGame();
    Server_Card *mine = put(players[0], "Urza's Mine", ZoneNames::TABLE);
    put(players[0], "Urza's Tower", ZoneNames::TABLE);
    put(players[0], "Urza's Power Plant", ZoneNames::TABLE);
    EXPECT_EQ(tapAndPool(mine), 2);
    // Blood Moon (nonbasic lands are Mountains) takes the Urza's subtypes away; whether the set is still there can't
    // be told while a static may change types, so the tap is refused rather than guessed.
    put(players[1], "Blood Moon", ZoneNames::TABLE);
    EXPECT_EQ(tapAndPool(onTable(players[0], "Urza's Mine")), 0);
}

TEST_F(T8296UrzaLandsServerTest, SarevoksTomeTapsForTwoOnlyWithTheInitiative)
{
    startGame();
    Server_Card *tome = put(players[0], "Sarevok's Tome", ZoneNames::TABLE);
    EXPECT_EQ(tapAndPool(tome), 1);
    GameEventStorage ges;
    game->setDesignationHolder(Command_SetDesignation::INITIATIVE, players[1]->getPlayerId(), ges);
    EXPECT_EQ(tapAndPool(tome), 1);
    game->setDesignationHolder(Command_SetDesignation::INITIATIVE, players[0]->getPlayerId(), ges);
    EXPECT_EQ(tapAndPool(tome), 2);
}

} // namespace
