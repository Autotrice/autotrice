/** @file t8_943_opening_hand_not_starting_player_condition_test.cpp
 *  @brief MayEffectFromOpeningHand with !PlayFirst and a counter-then-exile chain (Gemstone Caverns).
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_cast_restrictions.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_prompt.h"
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
#include <libcockatrice/protocol/pb/command_keep_hand.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_next_turn.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_active_phase.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/command_set_phase_stops.pb.h>
#include <libcockatrice/protocol/pb/command_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_draw.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_game_state_changed.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// Standalone test: provides the rng the server library references.
RNG_Abstract *rng = nullptr;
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
            seen += event.SerializeAsString();
            if (event.HasExtension(Event_PromptRequest::ext)) {
                prompts.append(event.GetExtension(Event_PromptRequest::ext).prompt());
            }
        }
    }
    void sendProtocolItem(const RoomEvent &) override
    {
    }
    [[nodiscard]] bool saw(const std::string &text) const
    {
        return seen.find(text) != std::string::npos;
    }
    std::string seen;                 ///< every game event sent to this user
    QList<ServerInfo_Prompt> prompts; ///< the questions among them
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
    {"leyline", "Name:Test Leyline\nManaCost:2 W W\nTypes:Enchantment\nK:MayEffectFromOpeningHand:FromHand\n"
                "SVar:FromHand:DB$ ChangeZone | Defined$ Self | Origin$ Hand | Destination$ Battlefield | "
                "SpellDescription$ Begin the game with it on the battlefield.\n"},
    {"gemstone",
     "Name:Test Gemstone\nManaCost:\nTypes:Land\nK:MayEffectFromOpeningHand:FromOpeningHand:!PlayFirst\n"
     "SVar:FromOpeningHand:DB$ ChangeZone | Defined$ Self | Origin$ Hand | Destination$ Battlefield | "
     "SubAbility$ LuckCounter\n"
     "SVar:LuckCounter:DB$ PutCounter | CounterType$ LUCK | CounterNum$ 1 | Defined$ Self | SubAbility$ ExileFromHand\n"
     "SVar:ExileFromHand:DB$ ChangeZone | Origin$ Hand | Destination$ Exile | ChangeType$ Card | ChangeNum$ 1 | "
     "Mandatory$ True\n"
     "A:AB$ Mana | Cost$ T | Produced$ C | ConditionCheckSVar$ CheckCounter | ConditionSVarCompare$ EQ0 | "
     "SubAbility$ DBMana\n"
     "SVar:DBMana:DB$ Mana | Produced$ Any | ConditionCheckSVar$ CheckCounter | ConditionSVarCompare$ GE1\n"
     "SVar:CheckCounter:Count$CardCounters.LUCK\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

std::string makeDeck()
{
    DeckList deck;
    deck.addCard("Test Leyline", "main");
    deck.addCard("Test Bear", "main");
    deck.addCard("Test Gemstone", "main");
    for (int i = 0; i < 24; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class OpeningHandTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[4];
    QuietUserInterface *uis[4] = {}; ///< the two players, a spectator and one who may join later
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};
    ResponseContainer rc{0};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        for (int i = 0; i < 4; ++i) {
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
                          .spectatorsAllowed = true,
                          .spectatorsNeedPassword = false,
                          .spectatorsCanTalk = false,
                          .spectatorsSeeEverything = false,
                          .startingLifeTotal = 40,
                          .shareDecklistsOnLoad = false,
                          .shufflePlayers = false,
                          .commanderRules = false,
                          .automateCardEffects = true};
        game = new Server_Game(config, &room);
        game->addPlayer(uis[0], rc, GameRoleInfo{}, false);
        game->addPlayer(uis[1], rc, GameRoleInfo{}, false);
        game->addPlayer(uis[2], rc, GameRoleInfo{.isJudge = false, .isSpectator = true}, false);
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
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from the deck to the hand outside any command (a draw).
    Server_Card *toHand(Server_Player *player, const QString &name)
    {
        const QList<Server_Card *> cards = zone(player, ZoneNames::DECK)->getCards();
        for (int index = 0; index < cards.size(); ++index) {
            if (cards[index]->getName() != name) {
                continue;
            }
            const QList<Server_Card *> before = zone(player, ZoneNames::HAND)->getCards();
            CardToMove cm;
            cm.set_card_id(index);
            GameEventStorage ges;
            EXPECT_EQ(player->moveCard(ges, zone(player, ZoneNames::DECK), {&cm}, zone(player, ZoneNames::HAND), 0, 0),
                      Response::RespOk);
            for (Server_Card *c : zone(player, ZoneNames::HAND)->getCards()) {
                if (!before.contains(c)) {
                    return c;
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    Response::ResponseCode send(Server_Player *player, const GameCommand &command)
    {
        GameEventStorage ges;
        const auto response = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    /// Both players keep their opening hands: the last keep fixes the opening hands and starting player.
    Response::ResponseCode keepHands()
    {
        for (int i = 0; i < 2; ++i) {
            GameCommand command;
            command.MutableExtension(Command_KeepHand::ext);
            if (const Response::ResponseCode response = send(players[i], command); response != Response::RespOk) {
                return response;
            }
        }
        return Response::RespOk;
    }

    /// Keeps both hands and makes the first turn's first step change.
    Response::ResponseCode beginTurnOne()
    {
        if (const Response::ResponseCode kept = keepHands(); kept != Response::RespOk) {
            return kept;
        }
        GameCommand command;
        command.MutableExtension(Command_SetActivePhase::ext)->set_phase(1);
        return send(players[game->getActivePlayer()], command);
    }

    /// Answers with the listed cards at @p options; none keeps every card in the hand.
    Response::ResponseCode answer(Server_Player *p, const QList<quint32> &options)
    {
        const PendingResolve *open = game->getPendingResolve();
        EXPECT_NE(open, nullptr);
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_PromptResponse::ext);
        cmd->set_prompt_id(open ? open->promptId : 0);
        for (const quint32 option : options) {
            cmd->add_option(option);
        }
        return send(p, command);
    }

    void forgetWhatWasSent()
    {
        for (auto *ui : uis) {
            ui->seen.clear();
            ui->prompts.clear();
        }
    }

    /// @p prompt, as sent to someone who isn't asked, says only that player @p askedId is deciding.
    void expectNeutral(const ServerInfo_Prompt &prompt, int askedId)
    {
        EXPECT_EQ(prompt.responder_player_id(), askedId);
        EXPECT_FALSE(prompt.has_source_card_id());
        EXPECT_FALSE(prompt.has_source_card_name());
        EXPECT_EQ(prompt.options_size(), 0);
        EXPECT_FALSE(prompt.has_min());
        EXPECT_FALSE(prompt.has_max());
        EXPECT_FALSE(prompt.has_total());
        EXPECT_EQ(prompt.text(), "Making a choice that depends on hidden cards");
    }
};

/// The player who is not the starting player.
#define SECOND (1 - game->getActivePlayer())

TEST_F(OpeningHandTest, TheSecondPlayerIsAskedAndTheLandComesInWithALuckCounterAndExilesACard)
{
    startGame();
    const int second = SECOND;
    toHand(players[second], "Test Gemstone");
    toHand(players[second], "Test Bear");
    ASSERT_EQ(beginTurnOne(), Response::RespOk);
    const PendingResolve *open = game->getPendingResolve();
    ASSERT_NE(open, nullptr);
    EXPECT_TRUE(open->openingHand);
    EXPECT_EQ(open->responderId, players[second]->getPlayerId());
    const int handBefore = zone(players[second], ZoneNames::HAND)->getCards().size();
    ASSERT_EQ(answer(players[second], {0}), Response::RespOk);

    // The land is in play with the counter; now the exile choice, hidden from others.
    ASSERT_EQ(zone(players[second], ZoneNames::TABLE)->getCards().size(), 1);
    Server_Card *land = zone(players[second], ZoneNames::TABLE)->getCards().first();
    EXPECT_EQ(land->getName(), QString("Test Gemstone"));
    open = game->getPendingResolve();
    ASSERT_NE(open, nullptr);
    EXPECT_TRUE(open->openingHand);
    EXPECT_EQ(open->responderId, players[second]->getPlayerId());
    EXPECT_EQ(open->spec.kind, PromptSpec::PickCards);
    EXPECT_EQ(open->spec.min, 1);
    EXPECT_EQ(open->spec.max, 1);
    EXPECT_EQ(open->spec.options.size(), handBefore - 1);
    const QString chosen = open->spec.options.last().label;
    ASSERT_EQ(answer(players[second], {uint(open->spec.options.size() - 1)}), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(zone(players[second], ZoneNames::HAND)->getCards().size(), handBefore - 2);
    ASSERT_EQ(zone(players[second], ZoneNames::EXILE)->getCards().size(), 1);
    EXPECT_EQ(zone(players[second], ZoneNames::EXILE)->getCards().first()->getName(), chosen);
    int luck = 0;
    for (const int value : land->getCounters()) {
        luck += value;
    }
    EXPECT_EQ(luck, 1);
}

TEST_F(OpeningHandTest, TheExileQuestionIsHiddenFromTheOthers)
{
    startGame();
    const int second = SECOND;
    toHand(players[second], "Test Gemstone");
    ASSERT_EQ(beginTurnOne(), Response::RespOk);
    forgetWhatWasSent();
    ASSERT_EQ(answer(players[second], {0}), Response::RespOk);
    for (int i : {0, 1, 2}) {
        if (i == second) {
            continue;
        }
        for (const ServerInfo_Prompt &prompt : uis[i]->prompts) {
            expectNeutral(prompt, players[second]->getPlayerId());
        }
    }
}

TEST_F(OpeningHandTest, TheCavernsMakeAnyColourOnceItHasTheCounter)
{
    startGame();
    const int second = SECOND;
    toHand(players[second], "Test Gemstone");
    toHand(players[second], "Test Bear");
    ASSERT_EQ(beginTurnOne(), Response::RespOk);
    ASSERT_EQ(answer(players[second], {0}), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(answer(players[second], {0}), Response::RespOk);
    Server_Card *land = zone(players[second], ZoneNames::TABLE)->getCards().first();
    Command_TapForMana cmd;
    cmd.set_card_id(land->getId());
    cmd.set_ability_index(0);
    cmd.add_choice("U");
    ResponseContainer tapRc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[second]->cmdTapForMana(cmd, tapRc, ges), Response::RespOk);
    int blue = -1;
    for (const Server_Counter *c : players[second]->getCounters()) {
        if (c->getName() == "u") {
            blue = c->getCount();
        }
    }
    EXPECT_EQ(blue, 1);
}

TEST_F(OpeningHandTest, SayingNoLeavesItInTheHand)
{
    startGame();
    const int second = SECOND;
    toHand(players[second], "Test Gemstone");
    const int handBefore = zone(players[second], ZoneNames::HAND)->getCards().size();
    ASSERT_EQ(beginTurnOne(), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(answer(players[second], {}), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(zone(players[second], ZoneNames::TABLE)->getCards().size(), 0);
    EXPECT_EQ(zone(players[second], ZoneNames::HAND)->getCards().size(), handBefore);
    EXPECT_EQ(zone(players[second], ZoneNames::EXILE)->getCards().size(), 0);
}

TEST_F(OpeningHandTest, TheStartingPlayerIsNeverAsked)
{
    startGame();
    const int first = game->getActivePlayer();
    toHand(players[first], "Test Gemstone");
    ASSERT_EQ(beginTurnOne(), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(zone(players[first], ZoneNames::TABLE)->getCards().size(), 0);
}

TEST_F(OpeningHandTest, ALeylineInTheSameHandStillWorks)
{
    startGame();
    const int second = SECOND;
    toHand(players[second], "Test Gemstone");
    toHand(players[second], "Test Leyline");
    toHand(players[second], "Test Bear");
    ASSERT_EQ(beginTurnOne(), Response::RespOk);
    const PendingResolve *open = game->getPendingResolve();
    ASSERT_NE(open, nullptr);
    ASSERT_EQ(open->spec.options.size(), 2);
    ASSERT_EQ(answer(players[second], {0, 1}), Response::RespOk);
    // Both entered; the Gemstone's exile question follows.
    EXPECT_EQ(zone(players[second], ZoneNames::TABLE)->getCards().size(), 2);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(answer(players[second], {0}), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(zone(players[second], ZoneNames::EXILE)->getCards().size(), 1);
}

TEST_F(OpeningHandTest, AnEmptyHandSkipsTheExile)
{
    startGame();
    const int second = SECOND;
    toHand(players[second], "Test Gemstone");
    // Empty the hand but for the Gemstone.
    Server_CardZone *hand = zone(players[second], ZoneNames::HAND);
    while (hand->getCards().size() > 1) {
        for (Server_Card *c : hand->getCards()) {
            if (c->getName() != QString("Test Gemstone")) {
                CardToMove cm;
                cm.set_card_id(c->getId());
                GameEventStorage ges;
                players[second]->moveCard(ges, hand, {&cm}, zone(players[second], ZoneNames::GRAVE), 0, 0);
                break;
            }
        }
    }
    ASSERT_EQ(beginTurnOne(), Response::RespOk);
    ASSERT_EQ(answer(players[second], {0}), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(zone(players[second], ZoneNames::TABLE)->getCards().size(), 1);
    EXPECT_EQ(zone(players[second], ZoneNames::EXILE)->getCards().size(), 0);
}

} // namespace
