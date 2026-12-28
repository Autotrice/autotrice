/** @file panharmonicon_landfall_test.cpp
 *  @brief #1764: Sazh's Chocobo's landfall trigger is doubled by Traveling Chocobo and Roaming Throne (chosen type
 * Bird), and the doubled triggers are not lost when identical ones group. Mirrors the real scripts.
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
#include <libcockatrice/protocol/pb/game_commands.pb.h>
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
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    // s/sazhs_chocobo.txt: Landfall - put a +1/+1 counter on this creature.
    {"sazh",
     "Name:Test Creature Alpha\nManaCost:G\nTypes:Creature Bird\nPT:0/1\n"
     "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Land.YouCtrl | "
     "TriggerZones$ Battlefield | Execute$ TrigPutCounter | "
     "TriggerDescription$ Landfall - Whenever a land you control enters, put a +1/+1 counter on this creature.\n"
     "SVar:TrigPutCounter:DB$ PutCounter | Defined$ Self | CounterType$ P1P1 | CounterNum$ 1\n"},
    // t/traveling_chocobo.txt (the Panharmonicon static): a land or Bird entering doubles a permanent's trigger.
    {"traveling", "Name:Test Creature Bravo\nManaCost:2 G\nTypes:Creature Bird\nPT:3/2\n"
                  "S:Mode$ Panharmonicon | ValidMode$ ChangesZone,ChangesZoneAll | ValidCard$ Permanent.YouCtrl | "
                  "ValidCause$ Land.YouCtrl,Bird.YouCtrl | Destination$ Battlefield | "
                  "Description$ If a land or Bird you control entering the battlefield causes a triggered ability of "
                  "a permanent you control to trigger, that ability triggers an additional time.\n"},
    // r/roaming_throne.txt: the chosen type is set by the test instead of the enters prompt (as in
    // doubled_triggers_mutate_test).
    {"throne", "Name:Test Creature Charlie\nManaCost:4\nTypes:Artifact Creature Golem\nPT:4/4\n"
               "S:Mode$ Continuous | AffectedDefined$ Self | AddType$ ChosenType | "
               "Description$ CARDNAME is the chosen type in addition to its other types.\n"
               "S:Mode$ Panharmonicon | ValidCard$ Creature.Other+YouCtrl+ChosenType | "
               "Description$ If a triggered ability of another creature you control of the chosen type triggers, "
               "it triggers an additional time.\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Test Creature Alpha", "Test Creature Alpha", "Test Creature Bravo", "Test Creature Charlie"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class PanharmoniconLandfallTest : public ::testing::Test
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

    static Server_Card *playLand(Server_Game *game, Server_Player *player)
    {
        Server_Card *land = put(player, QStringLiteral("Forest"), ZoneNames::HAND);
        if (!land) {
            return nullptr;
        }
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(ZoneNames::HAND);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(land->getId());
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(ZoneNames::TABLE);
        cmd->set_x(0);
        cmd->set_y(0);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(player->processGameCommand(command, rc, ges), Response::RespOk);
        ges.sendToGame(game);
        return land;
    }
};

int offerCount(Server_Player *player)
{
    int count = 0;
    for (Server_Card *card : player->getZones().value(ZoneNames::STACK)->getCards()) {
        // G1a: identical offers from one event share a token; count the triggers it stands for.
        count += card->isOfferedTrigger() ? card->getOfferCount() : 0;
    }
    return count;
}

/// #1764: a land entering with Traveling Chocobo and a Bird-named Roaming Throne out offers Sazh's Chocobo's
/// landfall trigger three times: once, plus one for each Panharmonicon.
TEST_F(PanharmoniconLandfallTest, LandfallTriggerIsOfferedThreeTimesWithBothPanharmonicons)
{
    startGame();
    Server_Card *throne = put(players[0], QStringLiteral("Test Creature Charlie"));
    ASSERT_NE(throne, nullptr);
    throne->setChosenType(QStringLiteral("Bird"));
    ASSERT_NE(put(players[0], QStringLiteral("Test Creature Bravo")), nullptr);
    ASSERT_NE(put(players[0], QStringLiteral("Test Creature Alpha")), nullptr);
    ASSERT_NE(playLand(game, players[0]), nullptr);
    EXPECT_EQ(offerCount(players[0]), 3) << "base landfall trigger + Test Creature Bravo + Test Creature Charlie";
}

/// The two identical Sazh's Chocobos group into one offer token, but it must stand for all six triggers, and
/// resolving it must put three counters on each Chocobo.
TEST_F(PanharmoniconLandfallTest, GroupedOffersKeepThreeTriggersPerChocobo)
{
    startGame();
    Server_Card *throne = put(players[0], QStringLiteral("Test Creature Charlie"));
    ASSERT_NE(throne, nullptr);
    throne->setChosenType(QStringLiteral("Bird"));
    ASSERT_NE(put(players[0], QStringLiteral("Test Creature Bravo")), nullptr);
    Server_Card *first = put(players[0], QStringLiteral("Test Creature Alpha"));
    Server_Card *second = put(players[0], QStringLiteral("Test Creature Alpha"));
    ASSERT_TRUE(first && second);
    ASSERT_NE(playLand(game, players[0]), nullptr);
    ASSERT_EQ(offerCount(players[0]), 6) << "three triggers for each of the two Chocobos";

    for (int i = 0; i < 6; ++i) {
        Server_Card *offer = nullptr;
        for (Server_Card *card : zone(players[0], ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                offer = card;
                break;
            }
        }
        ASSERT_NE(offer, nullptr) << "offer " << i;
        GameEventStorage ges;
        ASSERT_EQ(resolve(players[0], offer, ges), Response::RespOk) << "resolve " << i;
    }
    EXPECT_EQ(first->getCounter(first->counterIdForType(QStringLiteral("P1P1"))), 3);
    EXPECT_EQ(second->getCounter(second->counterIdForType(QStringLiteral("P1P1"))), 3);
}

} // namespace
