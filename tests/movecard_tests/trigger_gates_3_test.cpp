/** @file trigger_gates_3_test.cpp
 *  @brief TRIGGER-GATES-3: ActivationLimit$ on a trigger (per-turn count kept on the watcher; survives undo and
 *         reconnect, given back when the offer is declined) and OptionalDecider$ TriggeredCardController.
 *         Has its own scripts and deck; scripts are made-up cards in Forge syntax.
 *  @ingroup Tests
 */

#include "game/effect_support_offer_lifecycle.h"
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

// RNG_Abstract *rng is provided by movecard_rng.cpp (this test is in grouped-tests.cmake).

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
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"once", "Name:Test Once A Turn\nManaCost:2\nTypes:Creature Bear\nPT:1/1\n"
             "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Creature.Other+YouCtrl | "
             "TriggerZones$ Battlefield | ActivationLimit$ 1 | Execute$ TrigLife\n"
             "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"twice", "Name:Test Twice A Turn\nManaCost:2\nTypes:Creature Bear\nPT:1/1\n"
              "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Creature.Other+YouCtrl | "
              "TriggerZones$ Battlefield | ActivationLimit$ 2 | Execute$ TrigLife\n"
              "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"batch", "Name:Test Batch Once\nManaCost:2\nTypes:Creature Bear\nPT:1/1\n"
              "T:Mode$ ChangesZoneAll | ValidCards$ Creature.Other+YouCtrl | Destination$ Battlefield | "
              "TriggerZones$ Battlefield | ActivationLimit$ 1 | Execute$ TrigLife\n"
              "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"decider", "Name:Test Decider\nManaCost:2\nTypes:Creature Bear\nPT:1/1\n"
                "T:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | ValidCard$ Card.Self | "
                "OptionalDecider$ TriggeredCardController | Execute$ TrigLife\n"
                "SVar:TrigLife:DB$ GainLife | LifeAmount$ 2\n"},
    {"sweet", "Name:Test Sweet Other\nManaCost:2\nTypes:Creature Bear\nPT:1/1\n"
              "T:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | ValidCard$ Creature | "
              "OptionalDecider$ TriggeredCardController | Execute$ TrigLife\n"
              "SVar:TrigLife:DB$ GainLife | LifeAmount$ 2\n"},
    {"you", "Name:Test You Decider\nManaCost:2\nTypes:Creature Bear\nPT:1/1\n"
            "T:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | ValidCard$ Creature | "
            "OptionalDecider$ You | Execute$ TrigLife\n"
            "SVar:TrigLife:DB$ GainLife | LifeAmount$ 2\n"},
    {"mine", "Name:Test Mine Decider\nManaCost:2\nTypes:Creature Bear\nPT:1/1\n"
             "T:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | ValidCard$ Creature.Other+YouCtrl | "
             "OptionalDecider$ TriggeredCardController | Execute$ TrigLife\n"
             "SVar:TrigLife:DB$ GainLife | LifeAmount$ 2\n"},
};

/// Real Forge scripts (FORGE_CARDSFOLDER), by file; the tests that use them skip when it is unset.
const char *kRealCards[] = {"m/morbid_opportunist.txt", "a/aven_fisher.txt"};

QString realScript(const QString &file)
{
    const QString folder = QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER");
    QFile f(folder + "/" + file);
    return !folder.isEmpty() && f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
}

#define NEED_FORGE()                                                                                                   \
    if (realScript(kRealCards[0]).isEmpty()) {                                                                         \
        GTEST_SKIP() << "FORGE_CARDSFOLDER is not set";                                                                \
    }

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 5; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (const char *name :
         {"Test Once A Turn", "Test Twice A Turn", "Test Batch Once", "Test Decider", "Test Sweet Other",
          "Test You Decider", "Test Mine Decider", "Morbid Opportunist", "Aven Fisher"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class TriggerGates3Test : public ::testing::Test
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

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        for (const char *file : kRealCards) {
            if (const QString text = realScript(file); !text.isEmpty()) {
                server.library.addScript(file, text);
            }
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
                          .commanderRules = false,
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
        keepAllOpeningHands(game);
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

    Response::ResponseCode send(Server_Player *player, const GameCommand &command)
    {
        GameEventStorage ges;
        const Response::ResponseCode response = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    Response::ResponseCode undoCmd(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_UndoResolve::ext);
        return send(player, command);
    }

    Response::ResponseCode
    moveCmd(Server_Player *player, const QList<Server_Card *> &cards, const char *from, const char *to)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(from);
        for (const Server_Card *card : cards) {
            cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        }
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(to);
        cmd->set_x(0);
        cmd->set_y(0);
        return send(player, command);
    }

    Response::ResponseCode resolveCmd(Server_Player *player, Server_Card *card)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_ResolveCard::ext);
        cmd->set_card_id(card->getId());
        return send(player, command);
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

    /// A Test Bear enters the battlefield from the hand by a move command; the offers made are left on the stack.
    void bearEnters()
    {
        Server_Card *bear = inHand(players[0], QStringLiteral("Test Bear"));
        ASSERT_NE(bear, nullptr);
        ASSERT_EQ(moveCmd(players[0], {bear}, ZoneNames::HAND, ZoneNames::TABLE), Response::RespOk);
    }

    int used(Server_Card *card, int trigger = 0) const
    {
        return card->getActivationCount(rules::TriggerSpec::activationKey(trigger), game->getTurnEpoch());
    }
};

TEST_F(TriggerGates3Test, OncePerTurnOffersOnceAndResetsNextTurn)
{
    startGame();
    Server_Card *once = watcher("Test Once A Turn");
    ASSERT_NE(once, nullptr);
    bearEnters();
    ASSERT_EQ(offers(players[0]).size(), 1);
    EXPECT_EQ(used(once), 1);
    bearEnters();
    EXPECT_EQ(offers(players[0]).size(), 1) << "ActivationLimit$ 1: the second creature this turn offers nothing";
    EXPECT_EQ(used(once), 1);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0]).first()), Response::RespOk);
    const int before = life(players[0]);
    bearEnters();
    EXPECT_TRUE(offers(players[0]).isEmpty()) << "resolving it does not give the use back";
    game->nextTurn();
    bearEnters();
    EXPECT_EQ(offers(players[0]).size(), 1) << "a new turn clears the count";
    EXPECT_EQ(life(players[0]), before);
}

TEST_F(TriggerGates3Test, LimitTwoOffersTwice)
{
    startGame();
    Server_Card *twice = watcher("Test Twice A Turn");
    ASSERT_NE(twice, nullptr);
    for (int i = 0; i < 3; ++i) {
        bearEnters();
    }
    EXPECT_EQ(offers(players[0]).size(), 2);
    EXPECT_EQ(used(twice), 2);
}

TEST_F(TriggerGates3Test, DecliningTheOfferKeepsTheUse)
{
    startGame();
    Server_Card *once = watcher("Test Once A Turn");
    bearEnters();
    ASSERT_EQ(offers(players[0]).size(), 1);
    ASSERT_EQ(moveCmd(players[0], {offers(players[0]).first()}, ZoneNames::STACK, ZoneNames::GRAVE), Response::RespOk);
    EXPECT_EQ(used(once), 1) << "it triggered, so the turn's use is spent";
    bearEnters();
    EXPECT_TRUE(offers(players[0]).isEmpty()) << "the declined use is not offered again";
    EXPECT_EQ(used(once), 1);
}

TEST_F(TriggerGates3Test, UndoOfTheResolveKeepsTheCount)
{
    startGame();
    Server_Card *once = watcher("Test Once A Turn");
    bearEnters();
    ASSERT_EQ(offers(players[0]).size(), 1);
    const int before = life(players[0]);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0]).first()), Response::RespOk);
    EXPECT_EQ(life(players[0]), before + 1);
    ASSERT_EQ(undoCmd(players[0]), Response::RespOk);
    EXPECT_EQ(life(players[0]), before);
    ASSERT_EQ(offers(players[0]).size(), 1) << "the trigger is back on the stack";
    EXPECT_EQ(used(once), 1) << "still one use this turn";
    bearEnters();
    EXPECT_EQ(offers(players[0]).size(), 1) << "no second offer for the same turn";
}

TEST_F(TriggerGates3Test, ACountedOfferWithdrawnByAnUndoIsGivenBack)
{
    startGame();
    Server_Card *once = watcher("Test Once A Turn");
    bearEnters();
    ASSERT_EQ(offers(players[0]).size(), 1);
    ASSERT_EQ(used(once), 1);
    // The offer leaves the stack the way an undo withdraws one: moved away without resolving.
    GameEventStorage ges;
    effectsupport::withdrawOffers(game, {{players[0]->getPlayerId(), offers(players[0]).first()->getId()}}, ges);
    EXPECT_EQ(used(once), 0);
}

TEST_F(TriggerGates3Test, BatchTriggerCountsToo)
{
    startGame();
    Server_Card *batch = watcher("Test Batch Once");
    bearEnters();
    ASSERT_EQ(offers(players[0]).size(), 1);
    EXPECT_EQ(used(batch), 1);
    bearEnters();
    EXPECT_EQ(offers(players[0]).size(), 1);
}

/// Morbid Opportunist: `ChangesZoneAll ... ActivationLimit$ 1`, one draw a turn however many creatures die.
TEST_F(TriggerGates3Test, RealMorbidOpportunistDrawsOncePerTurn)
{
    NEED_FORGE();
    startGame();
    Server_Card *opportunist = watcher("Morbid Opportunist");
    ASSERT_NE(opportunist, nullptr);
    Server_Card *first = watcher("Test Bear");
    Server_Card *second = watcher("Test Bear");
    ASSERT_NE(first, nullptr);
    ASSERT_NE(second, nullptr);
    ASSERT_EQ(moveCmd(players[0], {first}, ZoneNames::TABLE, ZoneNames::GRAVE), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    EXPECT_EQ(offers(players[0]).first()->getName(), "Morbid Opportunist");
    ASSERT_EQ(moveCmd(players[0], {second}, ZoneNames::TABLE, ZoneNames::GRAVE), Response::RespOk);
    EXPECT_EQ(offers(players[0]).size(), 1) << "triggers only once each turn";
    const int hand = zone(players[0], ZoneNames::HAND)->getCards().size();
    ASSERT_EQ(resolveCmd(players[0], offers(players[0]).first()), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), hand + 1);
}

/// Aven Fisher: `OptionalDecider$ TriggeredCardController`, its own controller may draw when it dies.
TEST_F(TriggerGates3Test, RealAvenFisherOffersTheDrawToItsController)
{
    NEED_FORGE();
    startGame();
    Server_Card *fisher = watcher("Aven Fisher");
    ASSERT_NE(fisher, nullptr);
    ASSERT_EQ(moveCmd(players[0], {fisher}, ZoneNames::TABLE, ZoneNames::GRAVE), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    const int hand = zone(players[0], ZoneNames::HAND)->getCards().size();
    ASSERT_EQ(resolveCmd(players[0], offers(players[0]).first()), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), hand + 1);
    ASSERT_EQ(undoCmd(players[0]), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), hand);
}

TEST_F(TriggerGates3Test, TheCountSurvivesAReconnect)
{
    startGame();
    Server_Card *once = watcher("Test Once A Turn");
    bearEnters();
    ASSERT_EQ(offers(players[0]).size(), 1);
    ASSERT_EQ(used(once), 1);

    players[0]->disconnectClient(uis[0]);
    QuietUserInterface returned(&server, users[0]);
    ResponseContainer resumeRc(0);
    returned.joinPersistentGames(resumeRc);
    ASSERT_EQ(players[0]->getUserInterface(), &returned);

    EXPECT_EQ(used(once), 1) << "the per-turn count is server state: reconnecting does not reset it";
    bearEnters();
    EXPECT_EQ(offers(players[0]).size(), 1) << "and the limit still holds afterwards";
    players[0]->disconnectClient(&returned);
}

TEST_F(TriggerGates3Test, TriggeredCardControllerDecidesForTheWatcherItself)
{
    startGame();
    Server_Card *decider = watcher("Test Decider");
    ASSERT_NE(decider, nullptr);
    ASSERT_EQ(moveCmd(players[0], {decider}, ZoneNames::TABLE, ZoneNames::GRAVE), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1) << "dies: offered to its controller";
    const int before = life(players[0]);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0]).first()), Response::RespOk);
    EXPECT_EQ(life(players[0]), before + 2);
}

TEST_F(TriggerGates3Test, TriggeredCardControllerOfAnyCreatureStaysManual)
{
    startGame();
    Server_Card *sweet = watcher("Test Sweet Other");
    ASSERT_NE(sweet, nullptr);
    ASSERT_EQ(moveCmd(players[0], {sweet}, ZoneNames::TABLE, ZoneNames::GRAVE), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty())
        << "'that creature's controller may': another player decides, so it is not offered";
}

TEST_F(TriggerGates3Test, TriggeredCardControllerOfYourOwnCreatureIsOffered)
{
    startGame();
    Server_Card *mine = watcher("Test Mine Decider");
    ASSERT_NE(mine, nullptr);
    Server_Card *bear = watcher("Test Bear");
    ASSERT_NE(bear, nullptr);
    ASSERT_EQ(moveCmd(players[0], {bear}, ZoneNames::TABLE, ZoneNames::GRAVE), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1) << "an all-YouCtrl filter names the watcher's own controller";
    const int before = life(players[0]);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0]).first()), Response::RespOk);
    EXPECT_EQ(life(players[0]), before + 2);
}

TEST_F(TriggerGates3Test, YouDeciderOfAnyCreatureIsStillOffered)
{
    startGame();
    Server_Card *you = watcher("Test You Decider");
    ASSERT_NE(you, nullptr);
    Server_Card *bear = watcher("Test Bear");
    ASSERT_NE(bear, nullptr);
    ASSERT_EQ(moveCmd(players[0], {bear}, ZoneNames::TABLE, ZoneNames::GRAVE), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1) << "OptionalDecider$ You still decides for the watcher";
    const int before = life(players[0]);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0]).first()), Response::RespOk);
    EXPECT_EQ(life(players[0]), before + 2);
}

} // namespace
