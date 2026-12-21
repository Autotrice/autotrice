/** @file phase_present_gate_test.cpp
 *  @brief W11-TRIGGER-PHASE-ISPRESENT: Phase triggers gated by PresentDefined$, PresentPlayer$, PresentZone$ Hand and
 *         IsPresent2$. Scripts are made-up cards in Forge syntax.
 *  @ingroup Tests
 */

#include "game/effect_support.h"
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
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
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
#include <libcockatrice/protocol/pb/command_set_designation.pb.h>
#include <libcockatrice/protocol/pb/command_set_active_phase.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/command_set_phase_stops.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_delete_arrow.pb.h>
#include <libcockatrice/protocol/pb/event_game_joined.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_game_state_changed.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/server_message.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_card.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/protocol/pb/session_event.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/trigger_spec.h>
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

class ReconnectServer : public FakeServer
{
public:
    using Server::addRoom;
    rules::CardScriptLibrary library;
    int getMaxGameInactivityTime() const override
    {
        return 120;
    }
    const rules::CardScriptLibrary *getCardScriptLibrary() const override
    {
        return &library;
    }
};

const char *kScripts[][2] = {
    {"tapped", "Name:Test Tapped Gate\nManaCost:2\nTypes:Creature Bear\nPT:1/1\n"
               "T:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | TriggerZones$ Battlefield | "
               "PresentDefined$ Self | IsPresent$ Card.tapped | Execute$ TrigLife\n"
               "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"grave", "Name:Test Grave Gate\nManaCost:2\nTypes:Creature Bear\nPT:1/1\n"
              "T:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | TriggerZones$ Graveyard | "
              "IsPresent$ Card.StrictlySelf | PresentZone$ Graveyard | PresentPlayer$ You | Execute$ TrigLife\n"
              "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"hand", "Name:Test Hand Gate\nManaCost:2\nTypes:Creature Bear\nPT:1/1\n"
             "T:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | TriggerZones$ Battlefield | "
             "IsPresent$ Card.YouOwn | PresentZone$ Hand | PresentCompare$ EQ0 | Execute$ TrigLife\n"
             "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"pair", "Name:Test Pair Gate\nManaCost:2\nTypes:Creature Bear\nPT:1/1\n"
             "T:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | TriggerZones$ Battlefield | "
             "IsPresent$ Card.Self | IsPresent2$ Creature.YouCtrl+Other | Execute$ TrigLife\n"
             "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"waiting", "Name:Test Waiting Gate\nManaCost:2\nTypes:Creature Bear\nPT:1/1\n"
                "T:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | TriggerZones$ Command | "
                "IsPresent$ Card.Self | PresentZone$ Command | Execute$ TrigLife\n"
                "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"rivalcrown", "Name:Test Rival Crown Gate\nManaCost:2\nTypes:Creature Bear\nPT:1/1\n"
                   "T:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | TriggerZones$ Battlefield | "
                   "CheckDefinedPlayer$ Opponent.isMonarch | Execute$ TrigLife\n"
                   "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Tapped Gate", "Test Grave Gate", "Test Hand Gate", "Test Pair Gate",
                             "Test Waiting Gate", "Test Rival Crown Gate"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 25; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class PhasePresentGateTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ReconnectServer server;
    Server_Room *room = nullptr;
    ServerInfo_User users[2];
    QuietUserInterface *uis[2] = {};
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};
    ResponseContainer rc{0};
    bool commanderRules = false; // a player has a command zone only in a commander game

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        room = new Server_Room(0, 0, "Main", "", "", "", false, "", {}, &server);
        server.addRoom(room);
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
                          .commanderRules = commanderRules,
                          .automateCardEffects = true};
        game = new Server_Game(config, room);
        room->addGame(game);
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
        ASSERT_EQ(game->getActivePlayer(), players[0]->getPlayerId());
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// A card called @p name in @p player's hand (moved there from the library when it is not already in it).
    static Server_Card *inHand(Server_Player *player, const QString &name)
    {
        for (Server_Card *card : zone(player, ZoneNames::HAND)->getCards()) {
            if (card->getName() == name) {
                return card;
            }
        }
        const QList<Server_Card *> cards = zone(player, ZoneNames::DECK)->getCards();
        for (int index = 0; index < cards.size(); ++index) {
            if (cards[index]->getName() != name) {
                continue;
            }
            const QList<Server_Card *> before = zone(player, ZoneNames::HAND)->getCards();
            CardToMove move;
            move.set_card_id(index); // hidden zones address a card by position
            GameEventStorage ges;
            EXPECT_EQ(
                player->moveCard(ges, zone(player, ZoneNames::DECK), {&move}, zone(player, ZoneNames::HAND), 0, 0),
                Response::RespOk);
            for (Server_Card *card : zone(player, ZoneNames::HAND)->getCards()) {
                if (!before.contains(card)) {
                    return card;
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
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

    int life(Server_Player *player) const
    {
        return player->getCounters().value(0)->getCount();
    }

    /// Puts the named watcher on the battlefield without a command (so it offers nothing).
    Server_Card *watcher(const QString &name)
    {
        Server_Card *card = inHand(players[0], name);
        EXPECT_NE(card, nullptr);
        if (!card) {
            return nullptr;
        }
        CardToMove move;
        move.set_card_id(card->getId());
        GameEventStorage ges;
        EXPECT_EQ(players[0]->moveCard(ges, zone(players[0], ZoneNames::HAND), {&move},
                                       zone(players[0], ZoneNames::TABLE), 0, 0),
                  Response::RespOk);
        return card;
    }

    /// Offers made when player 0's upkeep begins. @p tapAfterTurnStarts is tapped once the turn (and its untap
    /// step) has begun, so a test can see the source tapped at the upkeep.
    int offersAtUpkeep(Server_Card *tapAfterTurnStarts = nullptr)
    {
        game->nextTurn();
        game->nextTurn();
        if (tapAfterTurnStarts) {
            tapAfterTurnStarts->setTapped(true);
        }
        const auto before = offers(players[0]).size();
        game->setActivePhase(1);
        return static_cast<int>(offers(players[0]).size() - before);
    }
};

TEST_F(PhasePresentGateTest, PresentDefinedSelfLooksOnlyAtTheSource)
{
    startGame();
    Server_Card *card = watcher("Test Tapped Gate");
    ASSERT_NE(card, nullptr);
    EXPECT_EQ(offersAtUpkeep(), 0) << "untapped";
    // The untap step untaps the source, so it is tapped after the turn has begun: PresentDefined$ Self then
    // sees only the source, and it is tapped.
    EXPECT_EQ(offersAtUpkeep(card), 1) << "tapped";
}

TEST_F(PhasePresentGateTest, StrictlySelfInYourGraveyard)
{
    startGame();
    Server_Card *card = inHand(players[0], "Test Grave Gate");
    ASSERT_NE(card, nullptr);
    CardToMove move;
    move.set_card_id(card->getId());
    GameEventStorage ges;
    ASSERT_EQ(
        players[0]->moveCard(ges, zone(players[0], ZoneNames::HAND), {&move}, zone(players[0], ZoneNames::GRAVE), 0, 0),
        Response::RespOk);
    EXPECT_EQ(offersAtUpkeep(), 1);
}

TEST_F(PhasePresentGateTest, EmptyHandIsCountedBySize)
{
    startGame();
    ASSERT_NE(watcher("Test Hand Gate"), nullptr);
    ASSERT_NE(inHand(players[0], "Forest"), nullptr);
    EXPECT_EQ(offersAtUpkeep(), 0);
    while (!zone(players[0], ZoneNames::HAND)->getCards().isEmpty()) {
        CardToMove move;
        move.set_card_id(zone(players[0], ZoneNames::HAND)->getCards().first()->getId());
        GameEventStorage ges;
        ASSERT_EQ(players[0]->moveCard(ges, zone(players[0], ZoneNames::HAND), {&move},
                                       zone(players[0], ZoneNames::GRAVE), 0, 0),
                  Response::RespOk);
    }
    EXPECT_EQ(offersAtUpkeep(), 1);
}

TEST_F(PhasePresentGateTest, SecondPresenceMustAlsoHold)
{
    startGame();
    ASSERT_NE(watcher("Test Pair Gate"), nullptr);
    EXPECT_EQ(offersAtUpkeep(), 0);
    ASSERT_NE(watcher("Test Tapped Gate"), nullptr);
    EXPECT_EQ(offersAtUpkeep(), 1);
}

TEST_F(PhasePresentGateTest, SourceWaitingInTheCommandZone)
{
    commanderRules = true;
    startGame();
    Server_Card *card = inHand(players[0], "Test Waiting Gate");
    ASSERT_NE(card, nullptr);
    EXPECT_EQ(offersAtUpkeep(), 0) << "in hand";
    CardToMove move;
    move.set_card_id(inHand(players[0], "Test Waiting Gate")->getId());
    GameEventStorage ges;
    Server_CardZone *command = zone(players[0], ZoneNames::COMMAND);
    ASSERT_NE(command, nullptr);
    ASSERT_EQ(players[0]->moveCard(ges, zone(players[0], ZoneNames::HAND), {&move}, command, 0, 0), Response::RespOk);
    EXPECT_EQ(offersAtUpkeep(), 1);
}

TEST_F(PhasePresentGateTest, OpponentIsTheMonarch)
{
    startGame();
    ASSERT_NE(watcher("Test Rival Crown Gate"), nullptr);
    EXPECT_EQ(offersAtUpkeep(), 0) << "no monarch";
    GameEventStorage ges;
    game->setDesignationHolder(Command_SetDesignation::MONARCH, players[0]->getPlayerId(), ges);
    EXPECT_EQ(offersAtUpkeep(), 0) << "you are the monarch";
    game->setDesignationHolder(Command_SetDesignation::MONARCH, players[1]->getPlayerId(), ges);
    EXPECT_EQ(offersAtUpkeep(), 1);
}

} // namespace
