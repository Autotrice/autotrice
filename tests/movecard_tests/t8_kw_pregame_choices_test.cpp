/** @file t8_kw_opening_hand_test.cpp
 *  @brief Pre-game choices that stay manual: MayEffectFromOpeningDeck, a pre-draw choice and a starting hand size are
 *  recorded as gaps, never run and never silent; the opening-hand offer is unchanged.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_cast_restrictions.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_gap_recorder.h"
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
    {"champion", "Name:Test Champion\nManaCost:W U B R G\nTypes:Legendary Creature Human\nPT:1/1\n"
                 "K:MayEffectFromOpeningDeck:DBReveal\nSVar:DBReveal:DB$ Reveal | RevealDefined$ Self | "
                 "OptionalDecider$ You\n"},
    {"ploy", "Name:Test Ploy\nManaCost:no cost\nTypes:Conspiracy\n"
             "K:Before drawing your opening hand, choose 1, 2, or 3.\n"},
    {"realm", "Name:Test Realm\nManaCost:no cost\nTypes:Conspiracy\nK:Your starting hand size is five.\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

/// @p extraMain and @p extraSide are added once each to the main deck and the sideboard.
std::string makeDeck(const QStringList &extraMain = {}, const QStringList &extraSide = {})
{
    DeckList deck;
    for (const QString &name : extraMain) {
        deck.addCard(name, "main");
    }
    for (const QString &name : extraSide) {
        deck.addCard(name, "side");
    }
    deck.addCard("Test Champion", "main");
    deck.addCard("Test Bear", "main");
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class PregameChoicesTest : public ::testing::Test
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

    QStringList deckMain; ///< extra cards for each player's main deck
    QStringList deckSide; ///< extra cards for each player's sideboard
    bool commanderRules = false;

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
                          .commanderRules = commanderRules,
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
            cmd.set_deck(makeDeck(deckMain, deckSide));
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

bool gapRecorded(Server_Game *game, const QString &code, const QString &card)
{
    for (const gaplog::GapRecord &gap : game->gapRecorder().snapshot().gaps) {
        if (gap.code == code && gap.card == card) {
            return true;
        }
    }
    return false;
}

TEST_F(PregameChoicesTest, ACardWithAnOpeningDeckEffectIsRecordedAsAGapNotRun)
{
    startGame();
    ASSERT_EQ(beginTurnOne(), Response::RespOk);
    EXPECT_TRUE(gapRecorded(game, "manual:opening-deck-effect", "Test Champion"));
    EXPECT_EQ(game->getPendingResolve(), nullptr);
}

TEST_F(PregameChoicesTest, TheGapIsRecordedOnceForTheGame)
{
    startGame();
    ASSERT_EQ(beginTurnOne(), Response::RespOk);
    const int once = game->gapRecorder().total();
    ASSERT_EQ(beginTurnOne(), Response::RespOk);
    EXPECT_EQ(game->gapRecorder().total(), once);
}

TEST_F(PregameChoicesTest, APreDrawChoiceInTheDeckIsRecordedAsAGap)
{
    deckMain = {"Test Ploy"};
    startGame();
    ASSERT_EQ(beginTurnOne(), Response::RespOk);
    EXPECT_TRUE(gapRecorded(game, "manual:pre-draw-choice", "Test Ploy"));
    EXPECT_EQ(game->getPendingResolve(), nullptr);
}

TEST_F(PregameChoicesTest, AStartingHandSizeInTheDeckIsRecordedAsAGap)
{
    deckMain = {"Test Realm"};
    startGame();
    ASSERT_EQ(beginTurnOne(), Response::RespOk);
    EXPECT_TRUE(gapRecorded(game, "manual:starting-hand-size", "Test Realm"));
}

TEST_F(PregameChoicesTest, ACardDrawnIntoTheHandIsStillRecorded)
{
    deckMain = {"Test Ploy", "Test Realm"};
    startGame();
    ASSERT_NE(toHand(players[0], "Test Ploy"), nullptr);
    ASSERT_NE(toHand(players[0], "Test Realm"), nullptr);
    ASSERT_NE(toHand(players[0], "Test Champion"), nullptr);
    ASSERT_EQ(beginTurnOne(), Response::RespOk);
    EXPECT_TRUE(gapRecorded(game, "manual:pre-draw-choice", "Test Ploy"));
    EXPECT_TRUE(gapRecorded(game, "manual:starting-hand-size", "Test Realm"));
    EXPECT_TRUE(gapRecorded(game, "manual:opening-deck-effect", "Test Champion"));
}

TEST_F(PregameChoicesTest, AConspiracyKeptInTheSideboardIsStillRecorded)
{
    deckSide = {"Test Ploy", "Test Realm"};
    startGame();
    ASSERT_NE(zone(players[0], ZoneNames::SIDEBOARD), nullptr);
    ASSERT_EQ(zone(players[0], ZoneNames::SIDEBOARD)->getCards().size(), 2);
    ASSERT_EQ(beginTurnOne(), Response::RespOk);
    EXPECT_TRUE(gapRecorded(game, "manual:pre-draw-choice", "Test Ploy"));
    EXPECT_TRUE(gapRecorded(game, "manual:starting-hand-size", "Test Realm"));
}

TEST_F(PregameChoicesTest, ACardInTheCommandZoneIsRecorded)
{
    commanderRules = true;
    startGame();
    Server_CardZone *deck = zone(players[0], ZoneNames::DECK);
    Server_CardZone *command = zone(players[0], ZoneNames::COMMAND);
    ASSERT_NE(command, nullptr);
    const QList<Server_Card *> cards = deck->getCards();
    int index = -1;
    for (int i = 0; i < cards.size(); ++i) {
        if (cards[i]->getName() == "Test Champion") {
            index = i;
        }
    }
    ASSERT_GE(index, 0);
    CardToMove cm;
    cm.set_card_id(index);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->moveCard(ges, deck, {&cm}, command, 0, 0), Response::RespOk);
    ASSERT_EQ(command->getCards().size(), 1);
    ASSERT_EQ(beginTurnOne(), Response::RespOk);
    EXPECT_TRUE(gapRecorded(game, "manual:opening-deck-effect", "Test Champion"));
}

} // namespace
