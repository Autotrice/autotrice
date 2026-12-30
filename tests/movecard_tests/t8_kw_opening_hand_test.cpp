/** @file t8_kw_opening_hand_test.cpp
 *  @brief MayEffectFromOpeningHand (Leyline form): the offer before turn one.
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
    {"axe", "Name:Test Axe\nManaCost:4\nTypes:Artifact Equipment\nK:MayEffectFromOpeningHand:FromHand\n"
            "SVar:FromHand:DB$ ChangeZone | Defined$ Self | Origin$ Hand | Destination$ Battlefield | "
            "SpellDescription$ Begin the game with it on the battlefield.\n"},
    {"gemstone", "Name:Test Gemstone\nManaCost:\nTypes:Land\nK:MayEffectFromOpeningHand:FromHand:!PlayFirst\n"
                 "SVar:FromHand:DB$ ChangeZone | Defined$ Self | Origin$ Hand | Destination$ Battlefield | "
                 "SubAbility$ DBCounter\nSVar:DBCounter:DB$ PutCounter | Defined$ Self | CounterType$ LUCK | "
                 "CounterNum$ 3\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

std::string makeDeck()
{
    DeckList deck;
    deck.addCard("Test Leyline", "main");
    deck.addCard("Test Axe", "main");
    deck.addCard("Test Bear", "main");
    deck.addCard("Test Gemstone", "main");
    for (int i = 0; i < 20; ++i) {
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

    void expectNobodyElseReadANameOf(int asked)
    {
        for (int i = 0; i < 4; ++i) {
            if (i != asked) {
                EXPECT_FALSE(uis[i]->saw("Test Leyline")) << "user " << i;
                EXPECT_FALSE(uis[i]->saw("Test Axe")) << "user " << i;
            }
        }
    }
};

TEST_F(OpeningHandTest, AcceptingTheOfferPutsTheLeylineIntoPlay)
{
    startGame();
    Server_Card *leyline = toHand(players[1], "Test Leyline");
    ASSERT_NE(leyline, nullptr);
    ASSERT_EQ(game->getPendingResolve(), nullptr);
    ASSERT_EQ(beginTurnOne(), Response::RespOk);
    const PendingResolve *open = game->getPendingResolve();
    ASSERT_NE(open, nullptr);
    EXPECT_TRUE(open->openingHand);
    EXPECT_EQ(open->responderId, players[1]->getPlayerId());
    ASSERT_EQ(answer(players[1], {0}), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(zone(players[1], ZoneNames::TABLE)->getCards().size(), 1);
    EXPECT_EQ(zone(players[1], ZoneNames::TABLE)->getCards().first()->getName(), QString("Test Leyline"));
    EXPECT_EQ(zone(players[1], ZoneNames::HAND)->getCards().size(), 0);
}

TEST_F(OpeningHandTest, DecliningLeavesItInTheHandAndTheOfferIsMadeOnce)
{
    startGame();
    toHand(players[0], "Test Leyline");
    ASSERT_EQ(beginTurnOne(), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(answer(players[0], {}), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().size(), 0);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), 1);
    ASSERT_EQ(beginTurnOne(), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
}

TEST_F(OpeningHandTest, AConditionedOrChainedFormStaysManual)
{
    startGame();
    toHand(players[0], "Test Gemstone");
    ASSERT_EQ(beginTurnOne(), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().size(), 0);
}

TEST_F(OpeningHandTest, OffersGoInTurnOrderFromTheStartingPlayer)
{
    startGame();
    toHand(players[0], "Test Leyline");
    toHand(players[1], "Test Leyline");
    const int first = game->getActivePlayer();
    ASSERT_EQ(beginTurnOne(), Response::RespOk);
    const PendingResolve *open = game->getPendingResolve();
    ASSERT_NE(open, nullptr);
    EXPECT_EQ(open->responderId, first);
    ASSERT_EQ(answer(players[first], {}), Response::RespOk);
    open = game->getPendingResolve();
    ASSERT_NE(open, nullptr);
    EXPECT_EQ(open->responderId, players[1 - first]->getPlayerId());
}

TEST_F(OpeningHandTest, NothingIsOfferedWithoutTheKeyword)
{
    startGame();
    toHand(players[0], "Test Bear");
    ASSERT_EQ(beginTurnOne(), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
}

TEST_F(OpeningHandTest, OnlyTheOwnerLearnsWhichCardTheQuestionIsAbout)
{
    startGame();
    Server_Card *leyline = toHand(players[0], "Test Leyline");
    ASSERT_NE(leyline, nullptr);
    forgetWhatWasSent();
    ASSERT_EQ(beginTurnOne(), Response::RespOk);

    ASSERT_EQ(uis[0]->prompts.size(), 1);
    const ServerInfo_Prompt &own = uis[0]->prompts.first();
    ASSERT_EQ(own.options_size(), 1);
    EXPECT_EQ(own.options(0).label(), "Test Leyline");
    EXPECT_EQ(own.options(0).card_id(), leyline->getId());
    for (int i : {1, 2}) {
        ASSERT_EQ(uis[i]->prompts.size(), 1) << "user " << i;
        expectNeutral(uis[i]->prompts.first(), players[0]->getPlayerId());
    }

    // A spectator who joins now gets the open question with the game state.
    ResponseContainer lateRc(1);
    game->addPlayer(uis[3], lateRc, GameRoleInfo{.isJudge = false, .isSpectator = true}, false);
    int states = 0;
    for (const auto &item : lateRc.getPostResponseQueue()) {
        if (item.first != ServerMessage::GAME_EVENT_CONTAINER) {
            continue;
        }
        for (const GameEvent &event : static_cast<const GameEventContainer *>(item.second)->event_list()) {
            EXPECT_EQ(event.SerializeAsString().find("Test Leyline"), std::string::npos);
            if (event.HasExtension(Event_GameStateChanged::ext)) {
                const Event_GameStateChanged &state = event.GetExtension(Event_GameStateChanged::ext);
                ASSERT_TRUE(state.has_pending_prompt());
                expectNeutral(state.pending_prompt(), players[0]->getPlayerId());
                ++states;
            }
        }
    }
    EXPECT_GE(states, 1);

    // Keeping it tells nobody what it was.
    ASSERT_EQ(answer(players[0], {}), Response::RespOk);
    expectNobodyElseReadANameOf(0);
}

TEST_F(OpeningHandTest, CancellingTheQuestionTellsNobodyTheCard)
{
    startGame();
    toHand(players[0], "Test Leyline");
    forgetWhatWasSent();
    ASSERT_EQ(beginTurnOne(), Response::RespOk);
    const PendingResolve *open = game->getPendingResolve();
    ASSERT_NE(open, nullptr);
    GameCommand command;
    auto *cancel = command.MutableExtension(Command_PromptResponse::ext);
    cancel->set_prompt_id(open->promptId);
    cancel->set_cancel(true);
    ASSERT_EQ(send(players[0], command), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), 1);
    expectNobodyElseReadANameOf(0);
}

TEST_F(OpeningHandTest, SeveralCardsAreOneQuestionAndOnlyTheChosenOneIsShown)
{
    startGame();
    toHand(players[0], "Test Leyline");
    toHand(players[0], "Test Axe");
    forgetWhatWasSent();
    ASSERT_EQ(beginTurnOne(), Response::RespOk);
    ASSERT_EQ(uis[0]->prompts.size(), 1);
    const ServerInfo_Prompt own = uis[0]->prompts.first();
    ASSERT_EQ(own.options_size(), 2);
    for (int i : {1, 2}) {
        ASSERT_EQ(uis[i]->prompts.size(), 1) << "user " << i;
        expectNeutral(uis[i]->prompts.first(), players[0]->getPlayerId());
    }
    expectNobodyElseReadANameOf(0);

    const quint32 leyline = own.options(0).label() == "Test Leyline" ? 0 : 1;
    ASSERT_EQ(answer(players[0], {leyline}), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    ASSERT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().size(), 1);
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().first()->getName(), QString("Test Leyline"));
    for (int i : {1, 2}) {
        EXPECT_EQ(uis[i]->prompts.size(), 1) << "user " << i;
        EXPECT_TRUE(uis[i]->saw("Test Leyline")) << "user " << i;
        EXPECT_FALSE(uis[i]->saw("Test Axe")) << "user " << i;
    }
}

TEST_F(OpeningHandTest, AllChosenCardsBeginOnTheBattlefield)
{
    startGame();
    toHand(players[0], "Test Leyline");
    toHand(players[0], "Test Axe");
    ASSERT_EQ(beginTurnOne(), Response::RespOk);
    ASSERT_EQ(answer(players[0], {0, 1}), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().size(), 2);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), 0);
}

} // namespace
