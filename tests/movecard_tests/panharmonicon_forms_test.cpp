/** @file panharmonicon_forms_test.cpp
 *  @brief Panharmonicon statics: ValidMode, ValidCause, Condition and Other forms: Panharmonicon statics: ValidMode,
 * ValidCause, Condition and Other forms Uses made-up scripts only.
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
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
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
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    // Doubles a trigger a land entering causes (the Ancient Greenwarden form).
    {"land_doubler", "Name:Test Land Doubler\nManaCost:4\nTypes:Artifact\n"
                     "S:Mode$ Panharmonicon | ValidMode$ ChangesZone,ChangesZoneAll | ValidCard$ Permanent.YouCtrl | "
                     "ValidCause$ Land | Destination$ Battlefield | Description$ doubles land ETB\n"},
    {"etb_land", "Name:Test Etb Land\nManaCost:2\nTypes:Artifact\n"
                 "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Land.YouCtrl | "
                 "TriggerZones$ Battlefield | Execute$ TrigLife\nSVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"etb_creature", "Name:Test Etb Creature\nManaCost:2\nTypes:Artifact\n"
                     "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Creature.YouCtrl | "
                     "TriggerZones$ Battlefield | Execute$ TrigLife\nSVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    // Doubles every trigger of another Wolf or Battle you control (the Chief of the Wilds form).
    {"wolf_doubler", "Name:Test Wolf Doubler\nManaCost:3 G\nTypes:Creature Wolf\nPT:3/3\n"
                     "S:Mode$ Panharmonicon | ValidCard$ Wolf.Other+YouCtrl,Battle.Other+YouCtrl | "
                     "Description$ doubles other wolves\n"
                     "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | "
                     "Execute$ TrigLife\nSVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"wolf", "Name:Test Wolf\nManaCost:2 G\nTypes:Creature Wolf\nPT:2/2\n"
             "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | "
             "Execute$ TrigLife\nSVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"plain", "Name:Test Plain\nManaCost:2\nTypes:Creature Bear\nPT:2/2\n"
              "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | "
              "Execute$ TrigLife\nSVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    // Doubles a permanent's trigger only while the Storied condition provably holds (the Bifur form).
    {"story_doubler", "Name:Test Story Doubler\nManaCost:2\nTypes:Artifact\n"
                      "S:Mode$ Panharmonicon | ValidCard$ Permanent.YouCtrl | Condition$ EnduringStory | "
                      "Description$ doubles while storied\n"},
    {"story_rock", "Name:Test Story Rock\nManaCost:1\nTypes:Artifact\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Land Doubler", "Test Etb Land", "Test Etb Creature", "Test Wolf Doubler",
                             "Test Wolf", "Test Plain", "Test Bear", "Test Story Doubler", "Test Story Rock"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class PanharmoniconFormsTest : public ::testing::Test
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
                if (cards[i]->getName() == name && qstrcmp(from, to) != 0) {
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

/// A client's Command_MoveCard of @p card from hand to the battlefield; the offered triggers are then the stack's.
Response::ResponseCode castToTable(Server_Game *game, Server_Player *player, Server_Card *card)
{
    GameCommand command;
    auto *cmd = command.MutableExtension(Command_MoveCard::ext);
    cmd->set_start_player_id(player->getPlayerId());
    cmd->set_start_zone(ZoneNames::HAND);
    cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
    cmd->set_target_player_id(player->getPlayerId());
    cmd->set_target_zone(ZoneNames::TABLE);
    cmd->set_x(0);
    cmd->set_y(0);
    ResponseContainer rc(0);
    GameEventStorage ges;
    const Response::ResponseCode response = player->processGameCommand(command, rc, ges);
    ges.sendToGame(game);
    return response;
}

int offerCount(Server_Player *player)
{
    int count = 0;
    for (Server_Card *card : player->getZones().value(ZoneNames::STACK)->getCards()) {
        // G1a: identical offers from one event share a token; count the triggers it stands for.
        count += card->isOfferedTrigger() ? card->getOfferCount() : 0;
    }
    return count;
}

TEST_F(PanharmoniconFormsTest, LandCauseDoublesALandEtbTriggerButNotACreatureOne)
{
    startGame();
    put(players[0], "Test Land Doubler");
    put(players[0], "Test Etb Land");
    put(players[0], "Test Etb Creature");
    Server_Card *forest = put(players[0], "Forest", ZoneNames::HAND);
    ASSERT_EQ(castToTable(game, players[0], forest), Response::RespOk);
    EXPECT_EQ(offerCount(players[0]), 2) << "the land-entering trigger fires once more";

    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::HAND);
    const int before = offerCount(players[0]);
    ASSERT_EQ(castToTable(game, players[0], bear), Response::RespOk);
    EXPECT_EQ(offerCount(players[0]), before + 1) << "a creature is not a land: its trigger stays single";
}

TEST_F(PanharmoniconFormsTest, CommaListedOtherValidCardDoublesOtherWolvesOnly)
{
    startGame();
    put(players[0], "Test Wolf Doubler");
    Server_Card *wolf = put(players[0], "Test Wolf", ZoneNames::HAND);
    ASSERT_EQ(castToTable(game, players[0], wolf), Response::RespOk);
    EXPECT_EQ(offerCount(players[0]), 2) << "another Wolf's trigger fires twice";

    Server_Card *plain = put(players[0], "Test Plain", ZoneNames::HAND);
    const int before = offerCount(players[0]);
    ASSERT_EQ(castToTable(game, players[0], plain), Response::RespOk);
    EXPECT_EQ(offerCount(players[0]), before + 1) << "a non-Wolf is not covered";
}

TEST_F(PanharmoniconFormsTest, OtherExcludesTheDoublerItself)
{
    startGame();
    Server_Card *chief = put(players[0], "Test Wolf Doubler", ZoneNames::HAND);
    ASSERT_EQ(castToTable(game, players[0], chief), Response::RespOk);
    EXPECT_EQ(offerCount(players[0]), 1) << "Other: the doubler's own trigger is not doubled";
}

// A gate the board cannot prove (EnduringStory below three artifacts/legendaries/Sagas, the latch untracked) is
// Unknown: the doubler stays off rather than adding a trigger that may not exist.
TEST_F(PanharmoniconFormsTest, UnknownConditionGateDoesNotDouble)
{
    startGame();
    put(players[0], "Test Story Doubler");
    put(players[0], "Test Etb Land");
    Server_Card *forest = put(players[0], "Forest", ZoneNames::HAND);
    ASSERT_EQ(castToTable(game, players[0], forest), Response::RespOk);
    EXPECT_EQ(offerCount(players[0]), 1) << "two artifacts do not prove the story: no extra offer";
}

TEST_F(PanharmoniconFormsTest, ProvableConditionGateDoubles)
{
    startGame();
    put(players[0], "Test Story Doubler");
    put(players[0], "Test Etb Land");
    put(players[0], "Test Story Rock"); // a third artifact proves the story
    Server_Card *forest = put(players[0], "Forest", ZoneNames::HAND);
    ASSERT_EQ(castToTable(game, players[0], forest), Response::RespOk);
    EXPECT_EQ(offerCount(players[0]), 2) << "the land-entering trigger fires once more";
}

} // namespace
