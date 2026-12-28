/**
 * @file trigger_rolled_die_test.cpp
 * @brief Mode$ RolledDie triggers (TRIGGER-ROLLED-DIE).
 *        Made-up cards in Forge syntax plus real-card scenarios (FORGE_CARDSFOLDER; skipped when unset).
 * @ingroup Tests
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
#include <QString>
#include <gtest/gtest.h>
#include <iostream>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_concede.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_create_token.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_draw_cards.pb.h>
#include <libcockatrice/protocol/pb/command_flip_card.pb.h>
#include <libcockatrice/protocol/pb/command_inc_counter.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_next_turn.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_active_phase.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/command_set_phase_stops.pb.h>
#include <libcockatrice/protocol/pb/command_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_delete_arrow.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_card.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng = nullptr; lives in server_test_helpers (defining it here is a duplicate symbol)

namespace
{

int gRoll = 1;

class FixedRng : public RNG_Abstract
{
public:
    unsigned int rand(int, int) override
    {
        return static_cast<unsigned int>(gRoll);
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

const char *kScripts[][2] = {
    {"any_watcher", "Name:Test Any Roll\nManaCost:2\nTypes:Artifact\n"
                    "T:Mode$ RolledDie | ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ TrigLife\n"
                    "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"six_watcher",
     "Name:Test Six Roll\nManaCost:2\nTypes:Artifact\n"
     "T:Mode$ RolledDie | ValidPlayer$ You | ValidResult$ 6 | TriggerZones$ Battlefield | Execute$ TrigLife\n"
     "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"high_watcher",
     "Name:Test High Roll\nManaCost:2\nTypes:Artifact\n"
     "T:Mode$ RolledDie | ValidPlayer$ You | ValidResult$ GE4 | TriggerZones$ Battlefield | Execute$ TrigLife\n"
     "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"low_watcher",
     "Name:Test Low Roll\nManaCost:2\nTypes:Artifact\n"
     "T:Mode$ RolledDie | ValidPlayer$ You | ValidResult$ 1,2 | TriggerZones$ Battlefield | Execute$ TrigLife\n"
     "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"opp_watcher", "Name:Test Opp Roll\nManaCost:2\nTypes:Artifact\n"
                    "T:Mode$ RolledDie | ValidPlayer$ Opponent | TriggerZones$ Battlefield | Execute$ TrigLife\n"
                    "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"once_watcher", "Name:Test Once Roll\nManaCost:2\nTypes:Artifact\n"
                     "T:Mode$ RolledDieOnce | ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ TrigLife\n"
                     "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"win_watcher",
     "Name:Test Coin Win\nManaCost:2\nTypes:Artifact\n"
     "T:Mode$ FlippedCoin | ValidPlayer$ You | ValidResult$ Win | TriggerZones$ Battlefield | Execute$ TrigLife\n"
     "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"lose_watcher",
     "Name:Test Coin Lose\nManaCost:2\nTypes:Artifact\n"
     "T:Mode$ FlippedCoin | ValidPlayer$ You | ValidResult$ Lose | TriggerZones$ Battlefield | Execute$ TrigLife\n"
     "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"any_flip_watcher", "Name:Test Coin Any\nManaCost:2\nTypes:Artifact\n"
                         "T:Mode$ FlippedCoin | TriggerZones$ Battlefield | Execute$ TrigLife\n"
                         "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"sides_watcher", "Name:Test Sides\nManaCost:2\nTypes:Artifact\n"
                      "T:Mode$ RolledDie | ValidSides$ 20 | TriggerZones$ Battlefield | Execute$ TrigLife\n"
                      "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"grave_watcher",
     "Name:Test Grave Roll\nManaCost:2\nTypes:Artifact\n"
     "T:Mode$ RolledDie | ValidPlayer$ You | ValidResult$ 6 | TriggerZones$ Graveyard | Execute$ TrigLife\n"
     "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"roll_tokens", "Name:Test Roll Tokens\nManaCost:2\nTypes:Artifact\n"
                    "T:Mode$ RolledDie | ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ TrigToken\n"
                    "SVar:TrigToken:DB$ Token | TokenAmount$ X | TokenScript$ w_1_1_herd | TokenOwner$ You\n"
                    "SVar:X:TriggerCount$Result\n"},
    {"number_watcher",
     "Name:Test Number Roll\nManaCost:2\nTypes:Artifact\n"
     "T:Mode$ RolledDie | ValidPlayer$ You | Number$ 3 | TriggerZones$ Battlefield | Execute$ TrigLife\n"
     "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"number2_watcher",
     "Name:Test Number Two Roll\nManaCost:2\nTypes:Artifact\n"
     "T:Mode$ RolledDie | ValidPlayer$ You | Number$ 2 | TriggerZones$ Battlefield | Execute$ TrigLife\n"
     "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"ignore_low", "Name:Test Roll Ignore\nManaCost:R\nTypes:Sorcery\n"
                   "A:SP$ RollDice | Amount$ 2 | Sides$ 6 | IgnoreLower$ 1\n"},
    {"once_roll_tokens", "Name:Test Once Roll Tokens\nManaCost:2\nTypes:Artifact\n"
                         "T:Mode$ RolledDieOnce | ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ TrigToken\n"
                         "SVar:TrigToken:DB$ Token | TokenAmount$ X | TokenScript$ w_1_1_herd | TokenOwner$ You\n"
                         "SVar:X:TriggerCount$Result\n"},
    {"roll3", "Name:Test Roll Three\nManaCost:R\nTypes:Sorcery\nA:SP$ RollDice | Sides$ 6 | Amount$ 3\n"},
    {"roll20", "Name:Test Roll Twenty\nManaCost:R\nTypes:Sorcery\nA:SP$ RollDice | Sides$ 20\n"},
    {"flipnc", "Name:Test Flip NoCall\nManaCost:R\nTypes:Sorcery\nA:SP$ FlipCoin | NoCall$ True\n"},
    {"roll", "Name:Test Roll\nManaCost:R\nTypes:Sorcery\nA:SP$ RollDice | Sides$ 6\n"},
    {"flip", "Name:Test Flip\nManaCost:R\nTypes:Sorcery\nA:SP$ FlipCoin\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Test Any Roll",   "Test Six Roll",    "Test High Roll",   "Test Low Roll",    "Test Opp Roll",
          "Test Roll",       "Test Flip",        "Test Once Roll",   "Test Coin Win",    "Test Coin Lose",
          "Test Coin Any",   "Test Sides",       "Test Grave Roll",  "Test Roll Tokens", "Test Once Roll Tokens",
          "Test Roll Three", "Test Roll Twenty", "Test Flip NoCall", "Test Number Roll", "Test Number Two Roll"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 4; ++i) {
        deck.addCard("Test Roll", "main"); // several plain rolls in one test
    }
    for (int i = 0; i < 2; ++i) {
        deck.addCard("Test Roll Ignore", "main");
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class RolledDieTest : public ::testing::Test
{
public:
    FixedRng testRng;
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
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        server.library.addTokenScript("w_1_1_herd",
                                      "Name:Test Herd Token\nColors:white\nTypes:Creature Sheep\nPT:1/1\nOracle:\n");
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
        keepAllOpeningHands(game);
        ASSERT_EQ(game->getActivePlayer(), players[0]->getPlayerId());
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from the library to @p to (a zone name) outside any command.
    static Server_Card *place(Server_Player *player, const QString &name, const char *to)
    {
        for (const char *from : {ZoneNames::DECK, ZoneNames::HAND}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int index = 0; index < cards.size(); ++index) {
                if (cards[index]->getName() != name || qstrcmp(from, to) == 0) {
                    continue;
                }
                const QList<Server_Card *> before = zone(player, to)->getCards();
                CardToMove move;
                move.set_card_id(index); // hidden zones address a card by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, to), 0, 0), Response::RespOk);
                for (Server_Card *card : zone(player, to)->getCards()) {
                    if (!before.contains(card)) {
                        return card;
                    }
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

    Response::ResponseCode resolveCmd(Server_Player *player, Server_Card *card)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_ResolveCard::ext);
        cmd->set_card_id(card->getId());
        GameEventStorage ges;
        const Response::ResponseCode response = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    Response::ResponseCode tapCmd(Server_Player *player, Server_Card *card)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_TapForMana::ext);
        cmd->set_card_id(card->getId());
        cmd->set_ability_index(0);
        return send(player, command);
    }

    Response::ResponseCode flipCmd(Server_Player *player, Server_Card *card, bool faceDown)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_FlipCard::ext);
        cmd->set_zone(ZoneNames::TABLE);
        cmd->set_card_id(card->getId());
        cmd->set_face_down(faceDown);
        return send(player, command);
    }

    /// A client's Command_MoveCard of @p card from hand to graveyard.
    Response::ResponseCode moveCmd(Server_Player *player, Server_Card *card, const char *from, const char *to)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(from);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(to);
        cmd->set_x(0);
        cmd->set_y(0);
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

    /// Resolves @p card on the stack and answers an open pick prompt (the scry or surveil) with nothing chosen.
    void resolveAndAnswerLook(Server_Player *player, Server_Card *card)
    {
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(card->getId());
        GameEventStorage ges;
        ASSERT_EQ(player->processGameCommand(command, rc, ges), Response::RespOk);
        Event_PromptRequest request;
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_PromptRequest::ext) &&
                !item->getRecipients().testFlag(GameEventStorageItem::SendToOthers)) {
                request = event.GetExtension(Event_PromptRequest::ext);
            }
        }
        ASSERT_NE(request.prompt().prompt_id(), 0u) << "the look asks which cards to move";
        ges.sendToGame(game);
        GameCommand answer;
        answer.MutableExtension(Command_PromptResponse::ext)->set_prompt_id(request.prompt().prompt_id());
        GameEventStorage done;
        ASSERT_EQ(player->processGameCommand(answer, rc, done), Response::RespOk);
        done.sendToGame(game);
    }

    /// Activates ability @p index of @p card and resolves the ability on the stack.
    void activateAndResolve(Server_Player *player, Server_Card *card, int index)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_ActivateAbility::ext);
        cmd->set_card_id(card->getId());
        cmd->set_ability_index(index);
        ASSERT_EQ(send(player, command), Response::RespOk);
        Server_Card *ability = zone(player, ZoneNames::STACK)->getCards().last();
        ASSERT_EQ(resolveCmd(player, ability), Response::RespOk);
    }

    Response::ResponseCode setCounterCmd(Server_Player *player, Server_Card *card, int counterId, int value)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_SetCardCounter::ext);
        cmd->set_zone(ZoneNames::TABLE);
        cmd->set_card_id(card->getId());
        cmd->set_counter_id(counterId);
        cmd->set_counter_value(value);
        return send(player, command);
    }
};

} // namespace

/// Casts "Test Roll" for @p player with the die showing @p result and returns the count of offers each player holds.
static void rollWith(RolledDieTest &t, int result)
{
    gRoll = result;
    Server_Card *spell = RolledDieTest::place(t.players[0], "Test Roll", ZoneNames::STACK);
    ASSERT_EQ(t.resolveCmd(t.players[0], spell), Response::RespOk);
}

TEST_F(RolledDieTest, AnyRollOffersToTheRoller)
{
    startGame();
    place(players[0], "Test Any Roll", ZoneNames::TABLE);
    rollWith(*this, 3);
    EXPECT_EQ(offers(players[0]).size(), 1);
}

TEST_F(RolledDieTest, ResultEqualityAndRangeFilters)
{
    startGame();
    place(players[0], "Test Six Roll", ZoneNames::TABLE);
    place(players[0], "Test High Roll", ZoneNames::TABLE);
    place(players[0], "Test Low Roll", ZoneNames::TABLE);
    rollWith(*this, 6);
    EXPECT_EQ(offers(players[0]).size(), 2) << "six and high";
}

TEST_F(RolledDieTest, LowResultListOnlyLow)
{
    startGame();
    place(players[0], "Test Six Roll", ZoneNames::TABLE);
    place(players[0], "Test High Roll", ZoneNames::TABLE);
    place(players[0], "Test Low Roll", ZoneNames::TABLE);
    rollWith(*this, 2);
    EXPECT_EQ(offers(players[0]).size(), 1) << "only the 1,2 watcher";
}

TEST_F(RolledDieTest, MiddleResultOffersNothingFiltered)
{
    startGame();
    place(players[0], "Test Six Roll", ZoneNames::TABLE);
    place(players[0], "Test Low Roll", ZoneNames::TABLE);
    rollWith(*this, 3);
    EXPECT_EQ(offers(players[0]).size(), 0);
}

TEST_F(RolledDieTest, OpponentWatcherSeesOnlyOpponentRolls)
{
    startGame();
    place(players[1], "Test Opp Roll", ZoneNames::TABLE);
    place(players[0], "Test Any Roll", ZoneNames::TABLE);
    rollWith(*this, 3);
    EXPECT_EQ(offers(players[1]).size(), 1);
    EXPECT_EQ(offers(players[0]).size(), 1);
}

TEST_F(RolledDieTest, WatcherOfAnotherPlayerIgnoresYourRoll)
{
    startGame();
    place(players[1], "Test Any Roll", ZoneNames::TABLE);
    rollWith(*this, 3);
    EXPECT_EQ(offers(players[1]).size(), 0);
}

TEST_F(RolledDieTest, CoinFlipIsNotADie)
{
    startGame();
    place(players[0], "Test Any Roll", ZoneNames::TABLE);
    gRoll = 1;
    Server_Card *spell = place(players[0], "Test Flip", ZoneNames::STACK);
    ASSERT_EQ(resolveCmd(players[0], spell), Response::RespOk);
    EXPECT_EQ(offers(players[0]).size(), 0);
}

TEST_F(RolledDieTest, AutomationOffOffersNothing)
{
    startGame(false);
    place(players[0], "Test Any Roll", ZoneNames::TABLE);
    gRoll = 3;
    Server_Card *spell = place(players[0], "Test Roll", ZoneNames::STACK);
    resolveCmd(players[0], spell); // automation off: nothing resolves, nothing is offered
    EXPECT_EQ(offers(players[0]).size(), 0);
}

TEST_F(RolledDieTest, UndoResolveDoesNotRollAgain)
{
    startGame();
    place(players[0], "Test Any Roll", ZoneNames::TABLE);
    rollWith(*this, 3);
    GameCommand command;
    command.MutableExtension(Command_UndoResolve::ext);
    EXPECT_EQ(send(players[0], command), Response::RespOk);
    EXPECT_EQ(offers(players[0]).size(), 0) << "an undo withdraws the offer and never rolls again";
}

TEST_F(RolledDieTest, OnceWatcherSeesOneEventForAThreeDieRoll)
{
    startGame();
    place(players[0], "Test Once Roll", ZoneNames::TABLE);
    place(players[0], "Test Any Roll", ZoneNames::TABLE);
    gRoll = 4;
    Server_Card *spell = place(players[0], "Test Roll Three", ZoneNames::STACK);
    ASSERT_EQ(resolveCmd(players[0], spell), Response::RespOk);
    int onceOffers = 0;
    int perDie = 0;
    for (Server_Card *card : offers(players[0])) {
        (card->getName() == QLatin1String("Test Once Roll") ? onceOffers : perDie)++;
    }
    EXPECT_EQ(onceOffers, 1) << "one offer for the whole roll";
    EXPECT_GE(perDie, 1) << "the per-die RolledDie watcher still fires";
}

TEST_F(RolledDieTest, OnceWatcherIgnoresCoinsAndOtherPlayers)
{
    startGame();
    place(players[0], "Test Once Roll", ZoneNames::TABLE);
    place(players[1], "Test Once Roll", ZoneNames::TABLE);
    gRoll = 1;
    Server_Card *flip = place(players[0], "Test Flip", ZoneNames::STACK);
    ASSERT_EQ(resolveCmd(players[0], flip), Response::RespOk);
    EXPECT_EQ(offers(players[0]).size(), 0);
    rollWith(*this, 2);
    EXPECT_EQ(offers(players[0]).size(), 1);
    EXPECT_EQ(offers(players[1]).size(), 0);
}

TEST_F(RolledDieTest, CoinWinOffersOnlyWinWatcher)
{
    startGame();
    place(players[0], "Test Coin Win", ZoneNames::TABLE);
    place(players[0], "Test Coin Lose", ZoneNames::TABLE);
    place(players[1], "Test Coin Any", ZoneNames::TABLE);
    gRoll = 1;
    Server_Card *flip = place(players[0], "Test Flip", ZoneNames::STACK);
    ASSERT_EQ(resolveCmd(players[0], flip), Response::RespOk);
    const QList<Server_Card *> mine = offers(players[0]);
    ASSERT_EQ(mine.size(), 1);
    EXPECT_EQ(mine.first()->getName(), QStringLiteral("Test Coin Win"));
    EXPECT_EQ(offers(players[1]).size(), 1) << "an any-player any-result watcher sees the flip";
}

TEST_F(RolledDieTest, CoinLossOffersOnlyLoseWatcher)
{
    startGame();
    place(players[0], "Test Coin Win", ZoneNames::TABLE);
    place(players[0], "Test Coin Lose", ZoneNames::TABLE);
    gRoll = 2;
    Server_Card *flip = place(players[0], "Test Flip", ZoneNames::STACK);
    ASSERT_EQ(resolveCmd(players[0], flip), Response::RespOk);
    const QList<Server_Card *> mine = offers(players[0]);
    ASSERT_EQ(mine.size(), 1);
    EXPECT_EQ(mine.first()->getName(), QStringLiteral("Test Coin Lose"));
}

TEST_F(RolledDieTest, UncalledFlipHasNoWinnerButIsStillAFlip)
{
    startGame();
    place(players[0], "Test Coin Win", ZoneNames::TABLE);
    place(players[0], "Test Coin Lose", ZoneNames::TABLE);
    place(players[0], "Test Coin Any", ZoneNames::TABLE);
    gRoll = 1;
    Server_Card *flip = place(players[0], "Test Flip NoCall", ZoneNames::STACK);
    ASSERT_EQ(resolveCmd(players[0], flip), Response::RespOk);
    const QList<Server_Card *> mine = offers(players[0]);
    ASSERT_EQ(mine.size(), 1);
    EXPECT_EQ(mine.first()->getName(), QStringLiteral("Test Coin Any"));
}

TEST_F(RolledDieTest, DieRollIsNotACoinFlip)
{
    startGame();
    place(players[0], "Test Coin Any", ZoneNames::TABLE);
    rollWith(*this, 1);
    EXPECT_EQ(offers(players[0]).size(), 0);
}

TEST_F(RolledDieTest, ValidSidesOnlySeesThatDie)
{
    startGame();
    place(players[0], "Test Sides", ZoneNames::TABLE);
    rollWith(*this, 3);
    EXPECT_EQ(offers(players[0]).size(), 0) << "a six-sided die is not a d20";
    gRoll = 3;
    Server_Card *d20 = place(players[0], "Test Roll Twenty", ZoneNames::STACK);
    ASSERT_EQ(resolveCmd(players[0], d20), Response::RespOk);
    EXPECT_EQ(offers(players[0]).size(), 1);
}

TEST_F(RolledDieTest, GraveyardWatcherSeesTheRoll)
{
    startGame();
    place(players[0], "Test Grave Roll", ZoneNames::GRAVE);
    rollWith(*this, 6);
    EXPECT_EQ(offers(players[0]).size(), 1);
}

TEST_F(RolledDieTest, FlipUndoDoesNotFlipAgain)
{
    startGame();
    place(players[0], "Test Coin Win", ZoneNames::TABLE);
    gRoll = 1;
    Server_Card *flip = place(players[0], "Test Flip", ZoneNames::STACK);
    ASSERT_EQ(resolveCmd(players[0], flip), Response::RespOk);
    EXPECT_EQ(offers(players[0]).size(), 1);
    GameCommand command;
    command.MutableExtension(Command_UndoResolve::ext);
    EXPECT_EQ(send(players[0], command), Response::RespOk);
    EXPECT_EQ(offers(players[0]).size(), 0);
}

static int herdTokens(Server_Player *player)
{
    int n = 0;
    for (Server_Card *c : player->getZones().value(ZoneNames::TABLE)->getCards()) {
        n += c->getName() == "Test Herd Token";
    }
    return n;
}

TEST_F(RolledDieTest, TriggerResultIsTheNumberRolledAndUndoRemovesTheTokens)
{
    startGame();
    place(players[0], "Test Roll Tokens", ZoneNames::TABLE);
    rollWith(*this, 4);
    const auto held = offers(players[0]);
    ASSERT_EQ(held.size(), 1);
    ASSERT_EQ(resolveCmd(players[0], held[0]), Response::RespOk);
    EXPECT_EQ(herdTokens(players[0]), 4) << "one token per pip rolled";
    GameCommand command;
    command.MutableExtension(Command_UndoResolve::ext);
    EXPECT_EQ(send(players[0], command), Response::RespOk);
    EXPECT_EQ(herdTokens(players[0]), 0);
}

TEST_F(RolledDieTest, OnceTriggerResultIsTheWholeRollAndUndoRemovesTheTokens)
{
    startGame();
    place(players[0], "Test Once Roll Tokens", ZoneNames::TABLE);
    gRoll = 4;
    Server_Card *spell = place(players[0], "Test Roll Three", ZoneNames::STACK);
    ASSERT_EQ(resolveCmd(players[0], spell), Response::RespOk);
    const auto held = offers(players[0]);
    ASSERT_EQ(held.size(), 1);
    ASSERT_EQ(resolveCmd(players[0], held[0]), Response::RespOk);
    EXPECT_EQ(herdTokens(players[0]), 12) << "three dice of 4: the whole roll is one event carrying their total";
    GameCommand command;
    command.MutableExtension(Command_UndoResolve::ext);
    EXPECT_EQ(send(players[0], command), Response::RespOk);
    EXPECT_EQ(herdTokens(players[0]), 0);
}

TEST_F(RolledDieTest, NumberWatcherOffersOnTheNthDieOfTheTurn)
{
    startGame();
    place(players[0], "Test Number Roll", ZoneNames::TABLE);
    rollWith(*this, 2);
    EXPECT_EQ(offers(players[0]).size(), 0) << "the first die is not the third";

    gRoll = 4;
    Server_Card *three = place(players[0], "Test Roll Three", ZoneNames::STACK);
    ASSERT_EQ(resolveCmd(players[0], three), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1) << "the third die of the turn";

    // An undo restores the count, so resolving the same roll again is the third die again.
    GameCommand undo;
    undo.MutableExtension(Command_UndoResolve::ext);
    ASSERT_EQ(send(players[0], undo), Response::RespOk);
    EXPECT_EQ(offers(players[0]).size(), 0);
    ASSERT_EQ(resolveCmd(players[0], three), Response::RespOk);
    EXPECT_EQ(offers(players[0]).size(), 1) << "the same third die after undo";
    ASSERT_EQ(offers(players[0]).size(), 1);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0]).first()), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), 41);

    // Another player's dice are that player's ordinal, not yours.
    gRoll = 5;
    Server_Card *opponent = place(players[1], "Test Roll", ZoneNames::STACK);
    ASSERT_EQ(resolveCmd(players[1], opponent), Response::RespOk);
    EXPECT_EQ(offers(players[0]).size(), 0);

    // The ordinal starts over each turn: the first die of the next turn is not the third.
    for (int i = 0; i < 3; ++i) {
        GameCommand next;
        next.MutableExtension(Command_NextTurn::ext);
        ASSERT_EQ(send(players[game->getActivePlayer()], next), Response::RespOk);
    }
    ASSERT_EQ(game->getActivePlayer(), players[0]->getPlayerId());
    rollWith(*this, 3);
    EXPECT_EQ(offers(players[0]).size(), 0) << "the new turn's first die is not the third";
}

TEST_F(RolledDieTest, NumberWatcherCountsOnlyTheDiceThatCount)
{
    startGame();
    place(players[0], "Test Number Two Roll", ZoneNames::TABLE);
    // Two dice rolled and the lowest ignored: the kept die is die one, not die two.
    gRoll = 3;
    Server_Card *first = place(players[0], "Test Roll Ignore", ZoneNames::STACK);
    ASSERT_EQ(resolveCmd(players[0], first), Response::RespOk);
    EXPECT_EQ(offers(players[0]).size(), 0) << "the ignored die is not counted";
    // Again: the kept die is die two now, not die four.
    Server_Card *second = place(players[0], "Test Roll Ignore", ZoneNames::STACK);
    ASSERT_EQ(resolveCmd(players[0], second), Response::RespOk);
    EXPECT_EQ(offers(players[0]).size(), 1) << "the second kept die";
}
