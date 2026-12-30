/** @file t8_carry_optional_untap_prompt_test.cpp
 *  @brief OPTIONAL-UNTAP: the server asks in the untap step.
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
#include <libcockatrice/protocol/pb/event_delete_arrow.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_closed.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/response_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_card.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_play_state.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_playerproperties.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/cast_restriction.h>
#include <libcockatrice/rules/count_expr.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/play_permission_static.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// This test is standalone (not in grouped-tests.cmake), so it provides the rng the server library references.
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
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                const Event_GameLogNotice &notice = event.GetExtension(Event_GameLogNotice::ext);
                notices.append(notice.notice_type());
                noticeText.append(QString::fromStdString(notice.card_name() + " " + notice.reason()));
            }
        }
    }
    QList<int> notices;
    QStringList noticeText;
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
    {"oyster", "Name:Test Oyster\nManaCost:3 U\nTypes:Creature Beast\nPT:2/2\n"
               "K:You may choose not to untap CARDNAME during your untap step.\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Oyster", "Test Bear"}) {
        deck.addCard(name, "main");
    }
    deck.addCard("Test Oyster", "main"); // a second one, for the two-permanent case
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class OptionalUntapPromptTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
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

    void startGame(bool automate = true)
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
                          .automateCardEffects = automate};
        game = new Server_Game(config, &room);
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
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name between zones outside any command (not a play); returns the moved card.
    Server_Card *place(Server_Player *player, const QString &name, const char *fromZone, const char *toZone)
    {
        const QList<Server_Card *> cards = zone(player, fromZone)->getCards();
        for (int index = 0; index < cards.size(); ++index) {
            Server_Card *card = cards[index];
            if (card->getName() == name) {
                const QList<Server_Card *> before = zone(player, toZone)->getCards();
                CardToMove cm;
                cm.set_card_id(QString(fromZone) == ZoneNames::DECK ? index : card->getId());
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, zone(player, fromZone), {&cm}, zone(player, toZone), 0, 0),
                          Response::RespOk);
                for (Server_Card *c : zone(player, toZone)->getCards()) {
                    if (!before.contains(c)) {
                        return c;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString() << " in " << fromZone;
        return nullptr;
    }

    /// A manual Command_MoveCard through the command path, as a client sends it.
    Response::ResponseCode play(Server_Player *player,
                                const char *fromZone,
                                Server_Card *card,
                                const char *toZone = "table",
                                bool faceDown = false)
    {
        GameCommand command;
        auto *move = command.MutableExtension(Command_MoveCard::ext);
        move->set_start_player_id(player->getPlayerId());
        move->set_start_zone(fromZone);
        move->set_target_player_id(player->getPlayerId());
        move->set_target_zone(toZone);
        move->set_x(0);
        move->set_y(0);
        auto *moved = move->mutable_cards_to_move()->add_card();
        moved->set_card_id(card->getId());
        moved->set_face_down(faceDown);
        GameEventStorage ges;
        const auto response = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    Response::ResponseCode nextTurn(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_NextTurn::ext);
        GameEventStorage ges;
        const auto response = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    Response::ResponseCode send(Server_Player *player, const GameCommand &command)
    {
        GameEventStorage ges;
        const auto response = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    Server_Player *activePlayer()
    {
        return players[game->getActivePlayer()];
    }

    /// Taps the card, then passes both turns so the active player's untap step comes round again.
    void tapAndCycle(Server_Player *p, Server_Card *card)
    {
        GameCommand command;
        auto *set = command.MutableExtension(Command_SetCardAttr::ext);
        set->set_zone(ZoneNames::TABLE);
        set->set_card_id(card->getId());
        set->set_attribute(AttrTapped);
        set->set_attr_value("1");
        ASSERT_EQ(send(p, command), Response::RespOk);
        ASSERT_EQ(nextTurn(p), Response::RespOk);
        ASSERT_EQ(nextTurn(activePlayer()), Response::RespOk);
        ASSERT_EQ(activePlayer(), p);
    }

    Response::ResponseCode answer(Server_Player *p, quint32 option)
    {
        const PendingResolve *open = game->getPendingResolve();
        EXPECT_NE(open, nullptr);
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_PromptResponse::ext);
        cmd->set_prompt_id(open ? open->promptId : 0);
        cmd->add_option(option);
        return send(p, command);
    }
};

TEST_F(OptionalUntapPromptTest, TheControllerIsAskedAndKeepingItTappedHoldsItThroughTheStep)
{
    startGame();
    Server_Player *p = activePlayer();
    Server_Card *oyster = place(p, "Test Oyster", ZoneNames::DECK, ZoneNames::TABLE);
    Server_Card *bear = place(p, "Test Bear", ZoneNames::DECK, ZoneNames::TABLE);
    ASSERT_NE(oyster, nullptr);
    ASSERT_NE(bear, nullptr);
    GameCommand tapBear;
    auto *set = tapBear.MutableExtension(Command_SetCardAttr::ext);
    set->set_zone(ZoneNames::TABLE);
    set->set_card_id(bear->getId());
    set->set_attribute(AttrTapped);
    set->set_attr_value("1");
    ASSERT_EQ(send(p, tapBear), Response::RespOk);
    tapAndCycle(p, oyster);
    const PendingResolve *open = game->getPendingResolve();
    ASSERT_NE(open, nullptr);
    EXPECT_TRUE(open->optionalUntap);
    EXPECT_EQ(open->responderId, p->getPlayerId());
    EXPECT_EQ(open->cardId, oyster->getId());
    EXPECT_TRUE(oyster->getTapped());
    EXPECT_FALSE(bear->getTapped());           // the others untap as usual
    ASSERT_EQ(answer(p, 1), Response::RespOk); // keep it tapped
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_TRUE(oyster->getTapped());
}

TEST_F(OptionalUntapPromptTest, ChoosingToUntapUntapsItAndLiftsTheHold)
{
    startGame();
    Server_Player *p = activePlayer();
    Server_Card *oyster = place(p, "Test Oyster", ZoneNames::DECK, ZoneNames::TABLE);
    ASSERT_NE(oyster, nullptr);
    tapAndCycle(p, oyster);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(answer(p, 0), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_FALSE(oyster->getTapped());
    EXPECT_FALSE(oyster->getDoesntUntap());
}

TEST_F(OptionalUntapPromptTest, AnUntappedCardOrADoesntUntapHoldAsksNothing)
{
    startGame();
    Server_Player *p = activePlayer();
    Server_Card *oyster = place(p, "Test Oyster", ZoneNames::DECK, ZoneNames::TABLE);
    ASSERT_NE(oyster, nullptr);
    ASSERT_EQ(nextTurn(p), Response::RespOk);
    ASSERT_EQ(nextTurn(activePlayer()), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
}

TEST_F(OptionalUntapPromptTest, CancellingThePromptUntapsItAsUsual)
{
    startGame();
    Server_Player *p = activePlayer();
    Server_Card *oyster = place(p, "Test Oyster", ZoneNames::DECK, ZoneNames::TABLE);
    ASSERT_NE(oyster, nullptr);
    tapAndCycle(p, oyster);
    const PendingResolve *open = game->getPendingResolve();
    ASSERT_NE(open, nullptr);
    GameCommand command;
    auto *cmd = command.MutableExtension(Command_PromptResponse::ext);
    cmd->set_prompt_id(open->promptId);
    cmd->set_cancel(true);
    ASSERT_EQ(send(p, command), Response::RespOk);
    EXPECT_FALSE(oyster->getTapped());
}

TEST_F(OptionalUntapPromptTest, LeavingTheUntapStepWithThePromptOpenUntapsItAsUsual)
{
    startGame();
    Server_Player *p = activePlayer();
    Server_Card *oyster = place(p, "Test Oyster", ZoneNames::DECK, ZoneNames::TABLE);
    ASSERT_NE(oyster, nullptr);
    tapAndCycle(p, oyster);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_TRUE(oyster->getTapped());
    GameCommand command;
    command.MutableExtension(Command_SetActivePhase::ext)->set_phase(1);
    ASSERT_EQ(send(p, command), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_FALSE(oyster->getTapped());
    EXPECT_FALSE(oyster->getDoesntUntap());
}

TEST_F(OptionalUntapPromptTest, TwoPermanentsAreAskedOneAfterTheOther)
{
    startGame();
    Server_Player *p = activePlayer();
    Server_Card *first = place(p, "Test Oyster", ZoneNames::DECK, ZoneNames::TABLE);
    Server_Card *second = place(p, "Test Oyster", ZoneNames::DECK, ZoneNames::TABLE);
    ASSERT_NE(first, nullptr);
    ASSERT_NE(second, nullptr);
    GameCommand tap;
    auto *set = tap.MutableExtension(Command_SetCardAttr::ext);
    set->set_zone(ZoneNames::TABLE);
    set->set_card_id(second->getId());
    set->set_attribute(AttrTapped);
    set->set_attr_value("1");
    ASSERT_EQ(send(p, tap), Response::RespOk);
    tapAndCycle(p, first);
    const PendingResolve *open = game->getPendingResolve();
    ASSERT_NE(open, nullptr);
    const int firstAsked = open->cardId;
    ASSERT_EQ(answer(p, 1), Response::RespOk); // keep the first tapped
    open = game->getPendingResolve();
    ASSERT_NE(open, nullptr);
    EXPECT_TRUE(open->optionalUntap);
    EXPECT_NE(open->cardId, firstAsked);
    ASSERT_EQ(answer(p, 0), Response::RespOk); // untap the second
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    Server_Card *kept = firstAsked == first->getId() ? first : second;
    Server_Card *untapped = kept == first ? second : first;
    EXPECT_TRUE(kept->getTapped());
    EXPECT_FALSE(untapped->getTapped());
}

TEST_F(OptionalUntapPromptTest, AnotherQuestionReplacingAnOpenOneDoesNotDropThePermanent)
{
    startGame();
    Server_Player *p = activePlayer();
    Server_Card *oyster = place(p, "Test Oyster", ZoneNames::DECK, ZoneNames::TABLE);
    ASSERT_NE(oyster, nullptr);
    tapAndCycle(p, oyster);
    const PendingResolve *open = game->getPendingResolve();
    ASSERT_NE(open, nullptr);
    PendingResolve other;
    other.promptId = 9999;
    other.casterId = p->getPlayerId();
    other.responderId = p->getPlayerId();
    other.spec.kind = PromptSpec::PickMode;
    other.spec.responderId = p->getPlayerId();
    other.spec.min = 1;
    other.spec.max = 1;
    other.spec.options = {{QStringLiteral("a"), QStringLiteral("A")}};
    GameEventStorage ges;
    game->openPrompt(other, ges);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_FALSE(game->getPendingResolve()->optionalUntap);
    game->closePrompt(Event_PromptClosed::CANCELLED, {}, ges);
    game->openDeferredEnterPrompt(ges);
    open = game->getPendingResolve();
    ASSERT_NE(open, nullptr); // asked again
    EXPECT_TRUE(open->optionalUntap);
    EXPECT_EQ(open->cardId, oyster->getId());
}

} // namespace
