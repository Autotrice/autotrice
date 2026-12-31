/** @file opponent_resolves_offer_test.cpp
 *  @brief OPPONENT-RESOLVES: the one opponent a trigger offer is about may resolve it as well as its controller; who
 *         that is, what clients are told, and what stays the controller's. Scripts are made-up cards.
 *  @ingroup Tests
 */

#include "game/effect_support.h"
#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_card_effects.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "movecard_test_fixture.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_concede.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_draw_cards.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_game_state_changed.pb.h>
#include <libcockatrice/protocol/pb/event_resolve_history_changed.pb.h>
#include <libcockatrice/protocol/pb/event_stack_changed.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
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

using movecard_test::QuietRng;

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
    void sendProtocolItem(const GameEventContainer &item) override
    {
        for (const GameEvent &event : item.event_list()) {
            sent.append(event);
        }
    }
    QList<GameEvent> sent; ///< every game event this client received
    void sendProtocolItem(const RoomEvent &) override
    {
    }
};

using movecard_test::ScriptedServer;

/// An upkeep trigger of Test @p name for every player's upkeep; @p more goes on the trigger line, @p effect is its
/// link.
QString upkeep(const char *name, const char *more, const char *effect)
{
    return QStringLiteral("Name:Test %1\nManaCost:1\nTypes:Enchantment\n"
                          "T:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ Player | TriggerZones$ Battlefield | %2"
                          "Execute$ Trig | TriggerDescription$ At the beginning of each player's upkeep, do it.\n"
                          "SVar:Trig:%3\n")
        .arg(QLatin1String(name), QLatin1String(more), QLatin1String(effect));
}

const char *kWatchers[] = {"Test Minion", "Test Study", "Test Choice", "Test Aim",
                           "Test Sip",    "Test Toll",  "Test Lesson"};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 60; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (const char *name : kWatchers) {
        deck.addCard(name, "main");
        deck.addCard(name, "main");
    }
    return deck.writeToString_Native().toStdString();
}

class OpponentResolvesTest : public ::testing::Test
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
        server.library.addScript("bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n");
        server.library.addScript(
            "minion",
            upkeep("Minion", "", "DB$ Sacrifice | SacValid$ Creature,Artifact,Land | Defined$ TriggeredPlayer"));
        server.library.addScript("study", upkeep("Study", "", "DB$ Draw | Defined$ You | NumCards$ 1"));
        server.library.addScript("choice", upkeep("Choice", "OptionalDecider$ You | ",
                                                  "DB$ LoseLife | Defined$ TriggeredPlayer | LifeAmount$ 1"));
        server.library.addScript("aim", upkeep("Aim", "",
                                               "DB$ LoseLife | Defined$ TriggeredPlayer | LifeAmount$ 1 | SubAbility$ "
                                               "DBTap\nSVar:DBTap:DB$ Tap | ValidTgts$ Creature"));
        server.library.addScript("sip", "Name:Test Sip\nManaCost:1\nTypes:Enchantment\n"
                                        "T:Mode$ Drawn | ValidCard$ Card.OppOwn | TriggerZones$ Battlefield | Execute$ "
                                        "Trig | TriggerDescription$ Whenever an opponent draws, they lose 1 life.\n"
                                        "SVar:Trig:DB$ LoseLife | Defined$ TriggeredPlayer | LifeAmount$ 1\n");
        server.library.addScript("toll", upkeep("Toll", "",
                                                "DB$ Draw | Defined$ You | NumCards$ 1 | UnlessCost$ 2 | UnlessPayer$ "
                                                "TriggeredPlayer"));
        server.library.addTokenScript(
            "g_1_1_snake_test", "Name:Snake Token\nManaCost:no cost\nTypes:Creature Snake\nPT:1/1\nColors:green\n");
        server.library.addScript(
            "lesson", upkeep("Lesson", "",
                             "DB$ LoseLife | Defined$ TriggeredPlayer | LifeAmount$ 1 | SubAbility$ DBMake\n"
                             "SVar:DBMake:DB$ Token | TokenAmount$ 1 | TokenScript$ g_1_1_snake_test | TokenOwner$ "
                             "TriggeredPlayer | SubAbility$ DBPick\n"
                             "SVar:DBPick:DB$ Sacrifice | Defined$ TriggeredPlayer | SacValid$ Creature | Amount$ 1"));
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

    /// Moves the first card called @p name from the library to @p zone.
    static Server_Card *put(Server_Player *player, const QString &name, const char *zone)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *to = player->getZones().value(zone);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                const QList<Server_Card *> before = to->getCards();
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, to, 0, 0), Response::RespOk);
                for (Server_Card *card : to->getCards()) {
                    if (!before.contains(card)) {
                        return card;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    /// Every command goes through processGameCommand, as a client's does.
    static Response::ResponseCode run(Server_Player *player, const GameCommand &command)
    {
        ResponseContainer rc(0);
        GameEventStorage ges;
        const Response::ResponseCode response = player->processGameCommand(command, rc, ges);
        ges.sendToGame(player->getGame());
        return response;
    }

    static GameCommand resolveCommand(const Server_Player *controller, const Server_Card *card)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_ResolveCard::ext);
        cmd->set_card_id(card->getId());
        cmd->set_player_id(controller->getPlayerId());
        return command;
    }

    static Response::ResponseCode undo(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_UndoResolve::ext);
        return run(player, command);
    }

    static Server_Card *offer(Server_Player *player)
    {
        for (Server_Card *card : player->getZones().value(ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                return card;
            }
        }
        return nullptr;
    }

    static int bears(Server_Player *player)
    {
        int n = 0;
        for (const Server_Card *card : player->getZones().value(ZoneNames::TABLE)->getCards()) {
            n += card->getName() == QLatin1String("Test Bear") ? 1 : 0;
        }
        return n;
    }

    static int life(Server_Player *player)
    {
        for (const Server_Counter *counter : player->getCounters()) {
            if (counter->getName() == QLatin1String("life")) {
                return counter->getCount();
            }
        }
        return -1;
    }

    /// Player 0's @p name triggers in the upkeep of player @p turn (0 to 2); returns its offer.
    Server_Card *upkeepOffer(const char *name, int turn, const char *alsoPut = nullptr)
    {
        const int before = players[(turn + 2) % 3]->getPlayerId();
        for (int i = 0; i < 3 && game->getActivePlayer() != before; ++i) {
            game->nextTurn(); // before the watcher is there, so no other upkeep makes an offer
        }
        game->setActivePhase(10); // a turn passed before its upkeep would still offer that upkeep's triggers
        EXPECT_NE(put(players[0], name, ZoneNames::TABLE), nullptr);
        if (alsoPut) {
            EXPECT_NE(put(players[0], alsoPut, ZoneNames::TABLE), nullptr);
        }
        game->nextTurn();
        EXPECT_EQ(game->getActivePlayer(), players[turn]->getPlayerId());
        game->setActivePhase(1);
        Server_Card *made = offer(players[0]);
        EXPECT_NE(made, nullptr) << name;
        return made;
    }

    /// The resolver the newest stack event told @p viewer for @p card on player 0's stack; -2 when it isn't listed.
    int toldResolver(int viewer, const Server_Card *card) const
    {
        int told = -2;
        for (const GameEvent &event : uis[viewer]->sent) {
            if (!event.HasExtension(Event_StackChanged::ext)) {
                continue;
            }
            told = -2;
            for (const StackEntry &entry : event.GetExtension(Event_StackChanged::ext).stack_order()) {
                if (entry.player_id() == players[0]->getPlayerId() && entry.card_id() == card->getId()) {
                    told = entry.resolver_player_id();
                }
            }
        }
        return told;
    }

    /// What @p viewer's log says of the newest notice of @p type: {the event's player, who pressed Resolve}.
    QPair<int, int> logged(int viewer, Event_GameLogNotice::NoticeType type) const
    {
        for (auto it = uis[viewer]->sent.crbegin(); it != uis[viewer]->sent.crend(); ++it) {
            if (it->HasExtension(Event_GameLogNotice::ext) &&
                it->GetExtension(Event_GameLogNotice::ext).notice_type() == type) {
                return {it->player_id(), it->GetExtension(Event_GameLogNotice::ext).resolved_by_player_id()};
            }
        }
        return {-2, -2};
    }

    /// The same of the newest entry in the undo history @p viewer was sent.
    QPair<int, int> newestHistoryEntry(int viewer) const
    {
        for (auto it = uis[viewer]->sent.crbegin(); it != uis[viewer]->sent.crend(); ++it) {
            if (it->HasExtension(Event_ResolveHistoryChanged::ext)) {
                const auto &entries = it->GetExtension(Event_ResolveHistoryChanged::ext).entries();
                if (!entries.empty()) {
                    const auto &last = entries.Get(entries.size() - 1);
                    return {last.controller_player_id(), last.resolved_by_player_id()};
                }
            }
        }
        return {-2, -2};
    }

    /// The same from the state a reconnecting player gets.
    int snapshotResolver(const Server_Card *card) const
    {
        const int before = int(uis[2]->sent.size());
        game->sendGameStateToPlayers();
        for (int i = before; i < uis[2]->sent.size(); ++i) {
            if (!uis[2]->sent[i].HasExtension(Event_GameStateChanged::ext)) {
                continue;
            }
            for (const StackEntry &entry : uis[2]->sent[i].GetExtension(Event_GameStateChanged::ext).stack_order()) {
                if (entry.player_id() == players[0]->getPlayerId() && entry.card_id() == card->getId()) {
                    return entry.resolver_player_id();
                }
            }
        }
        return -2;
    }
};

TEST_F(OpponentResolvesTest, ThePlayerItIsAboutResolvesItAndChoosesAndTheControllersUndoTakesItBack)
{
    startGame();
    put(players[1], "Test Bear", ZoneNames::TABLE);
    put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *made = upkeepOffer("Test Minion", 1);
    ASSERT_NE(made, nullptr);
    for (int viewer = 0; viewer < 3; ++viewer) {
        EXPECT_EQ(toldResolver(viewer, made), players[1]->getPlayerId()) << viewer;
    }
    EXPECT_EQ(snapshotResolver(made), players[1]->getPlayerId());

    const GameCommand command = resolveCommand(players[0], made);
    EXPECT_EQ(run(players[2], command), Response::RespFunctionNotAllowed) << "it isn't about this opponent";
    EXPECT_EQ(game->getPendingResolve(), nullptr);

    ASSERT_EQ(run(players[1], command), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->responderId, players[1]->getPlayerId());
    EXPECT_EQ(game->getPendingResolve()->casterId, players[0]->getPlayerId());
    const int promptId = game->getPendingResolve()->promptId;
    EXPECT_EQ(run(players[1], command), Response::RespContextError) << "a double click leaves the question open";
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->promptId, promptId);

    GameCommand answer;
    answer.MutableExtension(Command_PromptResponse::ext)->set_prompt_id(promptId);
    answer.MutableExtension(Command_PromptResponse::ext)->add_option(0);
    ASSERT_EQ(run(players[1], answer), Response::RespOk);
    EXPECT_EQ(bears(players[1]), 1);
    EXPECT_EQ(offer(players[0]), nullptr);

    ASSERT_EQ(undo(players[0]), Response::RespOk) << "one step, and the controller's";
    EXPECT_EQ(bears(players[1]), 2);
    Server_Card *back = offer(players[0]);
    ASSERT_NE(back, nullptr);
    EXPECT_EQ(toldResolver(1, back), players[1]->getPlayerId());
}

TEST_F(OpponentResolvesTest, WhoeverClicksSecondResolvesNothing)
{
    startGame();
    for (const bool opponentFirst : {true, false}) {
        SCOPED_TRACE(opponentFirst);
        put(players[1], "Test Bear", ZoneNames::TABLE); // the only one: nothing to choose
        Server_Card *made = offer(players[0]);
        if (!made) {
            made = opponentFirst ? upkeepOffer("Test Minion", 1) : nullptr;
        }
        ASSERT_NE(made, nullptr);
        const GameCommand command = resolveCommand(players[0], made);
        const int before = game->getResolvesRecorded();
        ASSERT_EQ(run(players[opponentFirst ? 1 : 0], command), Response::RespOk);
        EXPECT_EQ(run(players[opponentFirst ? 0 : 1], command), Response::RespNameNotFound);
        EXPECT_EQ(game->getResolvesRecorded(), before + 1);
        EXPECT_EQ(bears(players[1]), 0);
        if (opponentFirst) {
            ASSERT_EQ(undo(players[0]), Response::RespOk); // the offer is back for the other order
            Server_Card *bear = nullptr;
            for (Server_Card *card : players[1]->getZones().value(ZoneNames::TABLE)->getCards()) {
                bear = card;
            }
            ASSERT_NE(bear, nullptr);
            CardToMove move;
            move.set_card_id(bear->getId());
            GameEventStorage ges;
            ASSERT_EQ(players[1]->moveCard(ges, players[1]->getZones().value(ZoneNames::TABLE), {&move},
                                           players[1]->getZones().value(ZoneNames::HAND), 0, 0),
                      Response::RespOk);
        }
    }
}

TEST_F(OpponentResolvesTest, WhatItsControllerDecidesOrWhatIsNotAboutAnOpponentStaysTheirs)
{
    const struct
    {
        const char *name;
        int turn;
        const char *why;
    } cases[] = {{"Test Minion", 0, "it is about the controller"},
                 {"Test Study", 1, "it does something for the controller"},
                 {"Test Choice", 1, "the controller decides whether it happens"},
                 {"Test Aim", 1, "the controller chooses a target further down the chain"}};
    for (const auto &each : cases) {
        SCOPED_TRACE(each.why);
        delete game;
        for (auto *&ui : uis) {
            const int i = int(&ui - uis);
            delete ui;
            ui = new QuietUserInterface(&server, users[i]);
        }
        startGame();
        Server_Card *made = upkeepOffer(each.name, each.turn);
        ASSERT_NE(made, nullptr);
        EXPECT_EQ(toldResolver(1, made), -1);
        EXPECT_EQ(snapshotResolver(made), -1);
        const int before = game->getResolvesRecorded();
        EXPECT_EQ(run(players[1], resolveCommand(players[0], made)), Response::RespFunctionNotAllowed);
        EXPECT_EQ(run(players[2], resolveCommand(players[0], made)), Response::RespFunctionNotAllowed);
        EXPECT_EQ(game->getResolvesRecorded(), before);
        EXPECT_EQ(game->getPendingResolve(), nullptr);
        EXPECT_EQ(offer(players[0]), made);
    }
}

TEST_F(OpponentResolvesTest, ThePlayerWhoMayPayResolvesItEvenWhenTheControllerGetsTheEffect)
{
    startGame();
    Server_Card *made = upkeepOffer("Test Toll", 2);
    ASSERT_NE(made, nullptr);
    EXPECT_EQ(toldResolver(0, made), players[2]->getPlayerId());
    EXPECT_EQ(run(players[1], resolveCommand(players[0], made)), Response::RespFunctionNotAllowed);
    EXPECT_EQ(run(players[2], resolveCommand(players[0], made)), Response::RespOk);
}

TEST_F(OpponentResolvesTest, NothingElseOnAnotherPlayersStackResolves)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Bear", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    EXPECT_EQ(run(players[1], resolveCommand(players[0], spell)), Response::RespFunctionNotAllowed);
    EXPECT_EQ(players[0]->getZones().value(ZoneNames::STACK)->getCards().size(), 1);
}

TEST_F(OpponentResolvesTest, AnOpenQuestionIsNotReplaced)
{
    startGame();
    put(players[1], "Test Bear", ZoneNames::TABLE);
    put(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(upkeepOffer("Test Minion", 1, "Test Toll"), nullptr);
    Server_Card *minion = nullptr;
    Server_Card *toll = nullptr;
    for (Server_Card *card : players[0]->getZones().value(ZoneNames::STACK)->getCards()) {
        (card->getName() == QLatin1String("Test Minion") ? minion : toll) = card;
    }
    ASSERT_TRUE(minion && toll);
    ASSERT_EQ(run(players[0], resolveCommand(players[0], minion)), Response::RespOk) << "naming yourself is allowed";
    ASSERT_NE(game->getPendingResolve(), nullptr);
    const int promptId = game->getPendingResolve()->promptId;
    EXPECT_EQ(run(players[1], resolveCommand(players[0], toll)), Response::RespContextError);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->promptId, promptId);
}

// Three draws make one offer that stands for three triggers.
TEST_F(OpponentResolvesTest, AGroupResolvesOnlyAtTheCountThePlayerSaw)
{
    startGame();
    ASSERT_NE(put(players[0], "Test Sip", ZoneNames::TABLE), nullptr);
    GameCommand draw;
    draw.MutableExtension(Command_DrawCards::ext)->set_number(3);
    ASSERT_EQ(run(players[1], draw), Response::RespOk);
    Server_Card *made = offer(players[0]);
    ASSERT_NE(made, nullptr);
    ASSERT_EQ(made->getOfferCount(), 3);
    EXPECT_EQ(toldResolver(1, made), players[1]->getPlayerId());
    const int before = life(players[1]);

    GameCommand command = resolveCommand(players[0], made);
    EXPECT_EQ(run(players[1], command), Response::RespContextError) << "the count is missing";
    command.MutableExtension(Command_ResolveCard::ext)->set_expected_offer_count(3);
    ASSERT_EQ(run(players[1], command), Response::RespOk);
    EXPECT_EQ(made->getOfferCount(), 2);
    EXPECT_EQ(run(players[0], command), Response::RespContextError) << "the controller's click came second";
    EXPECT_EQ(run(players[1], command), Response::RespContextError);
    EXPECT_EQ(made->getOfferCount(), 2);
    EXPECT_EQ(life(players[1]), before - 1);

    command.MutableExtension(Command_ResolveCard::ext)->set_expected_offer_count(2);
    command.MutableExtension(Command_ResolveCard::ext)->set_count(0);
    ASSERT_EQ(run(players[1], command), Response::RespOk);
    EXPECT_EQ(offer(players[0]), nullptr);
    EXPECT_EQ(life(players[1]), before - 3);
    ASSERT_EQ(undo(players[0]), Response::RespOk) << "all of them are one step";
    EXPECT_EQ(life(players[1]), before - 1);
}

// Copies of one trigger about different players can be merged by their controller; then nobody else resolves the lot.
TEST_F(OpponentResolvesTest, AMergedGroupAboutTwoPlayersIsItsControllersAndOpponentsDoNotMerge)
{
    startGame();
    ASSERT_NE(put(players[0], "Test Sip", ZoneNames::TABLE), nullptr);
    GameCommand draw;
    draw.MutableExtension(Command_DrawCards::ext)->set_number(1);
    ASSERT_EQ(run(players[1], draw), Response::RespOk);
    Server_Card *made = offer(players[0]);
    ASSERT_NE(made, nullptr);
    EXPECT_EQ(toldResolver(1, made), players[1]->getPlayerId());
    ASSERT_EQ(run(players[2], draw), Response::RespOk);
    EXPECT_EQ(toldResolver(1, made), -1) << "the other player's trigger is on top of it";
    GameCommand merge = resolveCommand(players[0], made);
    merge.MutableExtension(Command_ResolveCard::ext)->set_merge(true);
    EXPECT_EQ(run(players[1], merge), Response::RespFunctionNotAllowed);
    ASSERT_EQ(run(players[0], merge), Response::RespOk);
    ASSERT_EQ(made->getOfferCount(), 2);
    EXPECT_EQ(toldResolver(1, made), -1);
    GameCommand command = resolveCommand(players[0], made);
    command.MutableExtension(Command_ResolveCard::ext)->set_expected_offer_count(2);
    EXPECT_EQ(run(players[1], command), Response::RespFunctionNotAllowed);
    // Once the member about player 1 has resolved, the one left is about player 2: clients are told without the order
    // of the stack having changed.
    command.MutableExtension(Command_ResolveCard::ext)->clear_expected_offer_count();
    ASSERT_EQ(run(players[0], command), Response::RespOk);
    EXPECT_EQ(toldResolver(1, made), players[2]->getPlayerId());
}

TEST_F(OpponentResolvesTest, TheLogAndTheUndoHistoryNameWhoPressedResolve)
{
    startGame();
    put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *made = upkeepOffer("Test Minion", 1);
    ASSERT_NE(made, nullptr);
    const int controller = players[0]->getPlayerId();
    const int opponent = players[1]->getPlayerId();
    ASSERT_EQ(run(players[1], resolveCommand(players[0], made)), Response::RespOk);
    for (int viewer = 0; viewer < 3; ++viewer) {
        EXPECT_EQ(logged(viewer, Event_GameLogNotice::CARD_RESOLVED), qMakePair(controller, opponent)) << viewer;
        EXPECT_EQ(newestHistoryEntry(viewer), qMakePair(controller, opponent)) << viewer;
    }

    ASSERT_EQ(undo(players[0]), Response::RespOk);
    EXPECT_EQ(logged(2, Event_GameLogNotice::RESOLVE_UNDONE), qMakePair(controller, -1)) << "the undo is their own";
    made = offer(players[0]);
    ASSERT_NE(made, nullptr);
    ASSERT_EQ(run(players[0], resolveCommand(players[0], made)), Response::RespOk);
    for (int viewer = 0; viewer < 3; ++viewer) {
        EXPECT_EQ(logged(viewer, Event_GameLogNotice::CARD_RESOLVED), qMakePair(controller, -1)) << viewer;
        EXPECT_EQ(newestHistoryEntry(viewer), qMakePair(controller, -1)) << viewer;
    }
}

// The question is answered in a later command: whoever answers, the log still names who pressed Resolve.
TEST_F(OpponentResolvesTest, AnAnsweredOrCancelledQuestionStillNamesWhoPressedResolve)
{
    startGame();
    put(players[1], "Test Bear", ZoneNames::TABLE);
    put(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(upkeepOffer("Test Minion", 1), nullptr);
    const int controller = players[0]->getPlayerId();
    const int opponent = players[1]->getPlayerId();
    for (const bool byOpponent : {true, false}) {
        SCOPED_TRACE(byOpponent);
        const int pressedBy = byOpponent ? opponent : -1;
        Server_Card *made = offer(players[0]);
        ASSERT_NE(made, nullptr);
        Server_Player *presser = players[byOpponent ? 1 : 0];
        ASSERT_EQ(run(presser, resolveCommand(players[0], made)), Response::RespOk);
        ASSERT_NE(game->getPendingResolve(), nullptr);
        GameCommand cancel;
        cancel.MutableExtension(Command_PromptResponse::ext)->set_prompt_id(game->getPendingResolve()->promptId);
        cancel.MutableExtension(Command_PromptResponse::ext)->set_cancel(true);
        ASSERT_EQ(run(players[1], cancel), Response::RespOk);
        EXPECT_EQ(logged(2, Event_GameLogNotice::RESOLVE_REFUSED), qMakePair(controller, pressedBy));

        made = offer(players[0]);
        ASSERT_NE(made, nullptr);
        ASSERT_EQ(run(presser, resolveCommand(players[0], made)), Response::RespOk);
        ASSERT_NE(game->getPendingResolve(), nullptr);
        GameCommand answer;
        answer.MutableExtension(Command_PromptResponse::ext)->set_prompt_id(game->getPendingResolve()->promptId);
        answer.MutableExtension(Command_PromptResponse::ext)->add_option(0);
        ASSERT_EQ(run(players[1], answer), Response::RespOk);
        EXPECT_EQ(logged(2, Event_GameLogNotice::CARD_RESOLVED), qMakePair(controller, pressedBy));
        EXPECT_EQ(newestHistoryEntry(2), qMakePair(controller, pressedBy));
        ASSERT_EQ(undo(players[0]), Response::RespOk);
    }
}

// A resolve that has run its first part keeps the name through the pause.
TEST_F(OpponentResolvesTest, AResolveThatPausedHalfwayStillNamesWhoPressedResolve)
{
    startGame();
    put(players[1], "Test Bear", ZoneNames::TABLE);
    put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *made = upkeepOffer("Test Lesson", 1);
    ASSERT_NE(made, nullptr);
    ASSERT_EQ(run(players[1], resolveCommand(players[0], made)), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_NE(game->getPendingResolve()->paused, nullptr) << "the token is there, the sacrifice is asked";
    GameCommand answer;
    answer.MutableExtension(Command_PromptResponse::ext)->set_prompt_id(game->getPendingResolve()->promptId);
    answer.MutableExtension(Command_PromptResponse::ext)->add_option(0);
    ASSERT_EQ(run(players[1], answer), Response::RespOk);
    const QPair<int, int> expected(players[0]->getPlayerId(), players[1]->getPlayerId());
    EXPECT_EQ(logged(2, Event_GameLogNotice::CARD_RESOLVED), expected);
    EXPECT_EQ(newestHistoryEntry(2), expected);
}

// A spell cast in response has to resolve first, so the opponent can't resolve the trigger from under it (#4449).
TEST_F(OpponentResolvesTest, NobodyResolvesATriggerThatHasAResponseOnTop)
{
    for (const int responder : {0, 1}) {
        SCOPED_TRACE(responder);
        delete game;
        for (int i = 0; i < 3; ++i) {
            delete uis[i];
            uis[i] = new QuietUserInterface(&server, users[i]);
        }
        startGame();
        put(players[1], "Test Bear", ZoneNames::TABLE);
        Server_Card *made = upkeepOffer("Test Minion", 1);
        ASSERT_NE(made, nullptr);
        const int opponent = players[1]->getPlayerId();
        ASSERT_EQ(toldResolver(1, made), opponent);
        const GameCommand command = resolveCommand(players[0], made);

        Server_Card *response = put(players[responder], "Test Bear", ZoneNames::STACK);
        ASSERT_NE(response, nullptr);
        game->flushRulesState();
        const auto expectNotTheirs = [&](const char *when) {
            SCOPED_TRACE(when);
            for (int viewer = 0; viewer < 3; ++viewer) {
                EXPECT_EQ(toldResolver(viewer, made), -1) << viewer;
            }
            EXPECT_EQ(snapshotResolver(made), -1);
            const int before = game->getResolvesRecorded();
            EXPECT_EQ(run(players[1], command), Response::RespFunctionNotAllowed);
            EXPECT_EQ(game->getResolvesRecorded(), before);
            EXPECT_EQ(offer(players[0]), made);
        };
        expectNotTheirs("a response on top");

        ASSERT_EQ(run(players[responder], resolveCommand(players[responder], response)), Response::RespOk);
        for (int viewer = 0; viewer < 3; ++viewer) {
            EXPECT_EQ(toldResolver(viewer, made), opponent) << "the response is gone, " << viewer;
        }
        EXPECT_EQ(snapshotResolver(made), opponent);

        ASSERT_EQ(undo(players[responder]), Response::RespOk);
        expectNotTheirs("an undo put the response back");

        EXPECT_EQ(run(players[0], command), Response::RespContextError) << "nor may its controller (CR 608.1)";
        EXPECT_EQ(offer(players[0]), made);
    }
}

TEST_F(OpponentResolvesTest, OfTwoTriggersOnlyTheTopOneIsTheirsUntilItResolved)
{
    startGame();
    put(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(upkeepOffer("Test Minion", 1, "Test Sip"), nullptr);
    GameCommand draw;
    draw.MutableExtension(Command_DrawCards::ext)->set_number(1);
    ASSERT_EQ(run(players[1], draw), Response::RespOk);
    ASSERT_EQ(game->getStackOrder().size(), 2);
    Server_CardZone *stack = players[0]->getZones().value(ZoneNames::STACK);
    Server_Card *below = stack->getCard(game->getStackOrder().at(0).cardId);
    Server_Card *top = stack->getCard(game->getStackOrder().at(1).cardId);
    ASSERT_TRUE(below && top);
    EXPECT_EQ(toldResolver(1, top), players[1]->getPlayerId());
    EXPECT_EQ(toldResolver(1, below), -1);
    EXPECT_EQ(run(players[1], resolveCommand(players[0], below)), Response::RespFunctionNotAllowed);
    ASSERT_EQ(run(players[0], resolveCommand(players[0], top)), Response::RespOk);
    ASSERT_EQ(game->getStackOrder().size(), 1);
    EXPECT_EQ(toldResolver(1, below), players[1]->getPlayerId());
}

// CR 603.3b: a player orders their own triggers that go on the stack together (#4680). A guard: any order worked
// before the check existed.
TEST_F(OpponentResolvesTest, AControllerResolvesTheirOwnTriggersInEitherOrder)
{
    startGame();
    ASSERT_NE(upkeepOffer("Test Study", 1, "Test Choice"), nullptr);
    ASSERT_EQ(game->getStackOrder().size(), 2);
    Server_CardZone *stack = players[0]->getZones().value(ZoneNames::STACK);
    Server_Card *below = stack->getCard(game->getStackOrder().at(0).cardId);
    ASSERT_NE(below, nullptr);
    EXPECT_EQ(run(players[0], resolveCommand(players[0], below)), Response::RespOk);
}

// CR 405.5, #4680: a trigger that came later resolves first, also when both are the same player's.
TEST_F(OpponentResolvesTest, AnEarlierOwnTriggerIsNotResolvedFromUnderALaterOne)
{
    startGame();
    put(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(upkeepOffer("Test Minion", 1, "Test Sip"), nullptr);
    GameCommand draw;
    draw.MutableExtension(Command_DrawCards::ext)->set_number(1);
    ASSERT_EQ(run(players[1], draw), Response::RespOk);
    ASSERT_EQ(game->getStackOrder().size(), 2);
    Server_CardZone *stack = players[0]->getZones().value(ZoneNames::STACK);
    Server_Card *below = stack->getCard(game->getStackOrder().at(0).cardId);
    ASSERT_NE(below, nullptr);
    EXPECT_EQ(run(players[0], resolveCommand(players[0], below)), Response::RespContextError);
    EXPECT_EQ(game->getStackOrder().size(), 2);
}

} // namespace
