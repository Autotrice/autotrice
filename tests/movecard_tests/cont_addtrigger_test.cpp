/** @file phase_triggers_test.cpp
 *  @brief Phase triggers offered when the turn reaches a phase (trigger-types slice 3, TRIG-S3b).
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
#include <iostream>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_concede.pb.h>
#include <libcockatrice/protocol/pb/command_create_token.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_draw_cards.pb.h>
#include <libcockatrice/protocol/pb/command_flip_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_inc_counter.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_delete_arrow.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/command_next_turn.pb.h>
#include <libcockatrice/protocol/pb/command_set_active_phase.pb.h>
#include <libcockatrice/protocol/pb/command_set_phase_stops.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>
#include <libcockatrice/protocol/pb/serverinfo_card.pb.h>
#include <libcockatrice/rules/script_support.h>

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


std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Plague Sliver", "Energy Flux", "Retaliation", "Test Rock", "Test Banner"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class ContAddTriggerTest : public ::testing::Test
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
        const QString folder = qEnvironmentVariable("FORGE_CARDSFOLDER");
        if (folder.isEmpty()) {
            GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
        }
        for (const char *file : {"p/plague_sliver.txt", "e/energy_flux.txt", "r/retaliation.txt"}) {
            QFile f(folder + "/" + file);
            ASSERT_TRUE(f.open(QIODevice::ReadOnly)) << "FORGE_CARDSFOLDER missing " << file;
            server.library.addScript(file, QString::fromUtf8(f.readAll()));
        }
        server.library.addScript("rock", "Name:Test Rock\nManaCost:1\nTypes:Artifact\n");
        server.library.addScript("banner",
                                 "Name:Test Banner\nManaCost:2\nTypes:Enchantment\n"
                                 "S:Mode$ Continuous | Affected$ Artifact.YouCtrl | AddTrigger$ T | AddSVar$ A\n"
                                 "SVar:T:Mode$ Taps | ValidCard$ Card.Self | Execute$ A | ActivationLimit$ 1\n"
                                 "SVar:A:DB$ GainLife | Defined$ You | LifeAmount$ 1\n");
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
                EXPECT_EQ(player->moveCard(ges, zone(player, ZoneNames::DECK), {&move}, zone(player, ZoneNames::TABLE),
                                           0, 0),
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

    Response::ResponseCode setTapped(Server_Player *player, const Server_Card *card, bool tapped)
    {
        GameCommand command;
        auto *attr = command.MutableExtension(Command_SetCardAttr::ext);
        attr->set_zone(ZoneNames::TABLE);
        attr->set_card_id(card->getId());
        attr->set_attribute(AttrTapped);
        attr->set_attr_value(tapped ? "1" : "0");
        GameEventStorage ges;
        return player->processGameCommand(command, rc, ges);
    }

    int noticeCount(Event_GameLogNotice::NoticeType type) const
    {
        return int(uis[0]->notices.count(int(type)));
    }
};


static int lifeOf(Server_Player *player)
{
    for (const Server_Counter *c : player->getCounters()) {
        if (c->getName() == QLatin1String("life")) {
            return c->getCount();
        }
    }
    return -1;
}

TEST_F(ContAddTriggerTest, SilentUntilScriptsAreSupported)
{
    for (const char *name : {"Plague Sliver", "Energy Flux", "Retaliation"}) {
        const auto lookup = server.library.find(name);
        ASSERT_TRUE(lookup) << name;
        EXPECT_FALSE(rules::checkSupport(lookup.script->faces[lookup.face]).vetoed) << name;
    }
}

TEST_F(ContAddTriggerTest, GrantedUpkeepTriggerFiresResolvesAndUndoes)
{
    startGame();
    Server_Card *sliver = put(players[0], "Plague Sliver");
    ASSERT_EQ(phase(players[0], 1), Response::RespOk);
    const QList<Server_Card *> tokens = offers(players[0]);
    ASSERT_EQ(tokens.size(), 1);
    EXPECT_EQ(tokens[0]->getName(), "Plague Sliver");
    EXPECT_EQ(tokens[0]->getOfferedTriggerSource(), sliver);
    const int life = lifeOf(players[0]);
    Command_ResolveCard cmd;
    cmd.set_card_id(tokens[0]->getId());
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdResolveCard(cmd, rc, ges), Response::RespOk);
    EXPECT_EQ(lifeOf(players[0]), life - 1);
    Command_UndoResolve undo;
    GameEventStorage g2;
    ASSERT_EQ(players[0]->cmdUndoResolve(undo, rc, g2), Response::RespOk);
    EXPECT_EQ(lifeOf(players[0]), life);
}

TEST_F(ContAddTriggerTest, TheTriggerIsGoneWhenTheStaticEnds)
{
    startGame();
    Server_Card *sliver = put(players[0], "Plague Sliver");
    CardToMove move;
    move.set_card_id(sliver->getId());
    GameEventStorage ges;
    ASSERT_EQ(players[0]->moveCard(ges, zone(players[0], ZoneNames::TABLE), {&move}, zone(players[0], ZoneNames::GRAVE), 0, 0),
              Response::RespOk);
    ASSERT_EQ(phase(players[0], 1), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty());
}

TEST_F(ContAddTriggerTest, AnOpponentsStaticGrantsToTheAffectedSetOnly)
{
    startGame();
    Server_Card *rock = put(players[0], "Test Rock");
    put(players[1], "Energy Flux");
    ASSERT_EQ(phase(players[0], 1), Response::RespOk);
    const QList<Server_Card *> tokens = offers(players[0]);
    ASSERT_EQ(tokens.size(), 1);
    EXPECT_EQ(tokens[0]->getName(), "Energy Flux") << "offered in the grantor's name";
    EXPECT_EQ(tokens[0]->getOfferedTriggerSource(), rock);
    EXPECT_TRUE(offers(players[1]).isEmpty());
}

TEST_F(ContAddTriggerTest, NonMatchingPermanentsGetNothing)
{
    startGame();
    put(players[0], "Energy Flux"); // no artifact on the board
    ASSERT_EQ(phase(players[0], 1), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty());
}

TEST_F(ContAddTriggerTest, GrantedActivationLimitStopsASecondOfferThatTurn)
{
    startGame();
    Server_Card *rock = put(players[0], "Test Rock");
    put(players[0], "Test Banner");
    ASSERT_EQ(setTapped(players[0], rock, true), Response::RespOk);
    QList<Server_Card *> tokens = offers(players[0]);
    ASSERT_EQ(tokens.size(), 1);

    // Declining the offer gives the use back.
    CardToMove move;
    move.set_card_id(tokens[0]->getId());
    GameEventStorage ges;
    ASSERT_EQ(players[0]->moveCard(ges, zone(players[0], ZoneNames::STACK), {&move},
                                   zone(players[0], ZoneNames::GRAVE), 0, 0),
              Response::RespOk);
    ASSERT_EQ(setTapped(players[0], rock, false), Response::RespOk);
    ASSERT_EQ(setTapped(players[0], rock, true), Response::RespOk);
    tokens = offers(players[0]);
    ASSERT_EQ(tokens.size(), 1);

    Command_ResolveCard cmd;
    cmd.set_card_id(tokens[0]->getId());
    GameEventStorage g2;
    ASSERT_EQ(players[0]->cmdResolveCard(cmd, rc, g2), Response::RespOk);
    ASSERT_EQ(setTapped(players[0], rock, false), Response::RespOk);
    ASSERT_EQ(setTapped(players[0], rock, true), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty());
}

TEST_F(ContAddTriggerTest, AutomationOffChangesNothing)
{
    startGame(false);
    put(players[0], "Plague Sliver");
    ASSERT_EQ(phase(players[0], 1), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty());
}

} // namespace
