/** @file target_keywords_test.cpp
 *  @brief Targeting reads Shroud, Hexproof and Ward (TARGET-KW).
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

#include <QList>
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
#include <libcockatrice/protocol/pb/command_inc_counter.pb.h>
#include <libcockatrice/protocol/pb/command_flip_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/rules/unless_spec.h>
#include "game/server_mana.h"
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

const char *kScripts[][2] = {
    {"warden", "Name:Test Warden\nManaCost:2\nTypes:Creature Bear\nPT:2/2\nK:Ward:2\n"},
    {"shroud", "Name:Test Shrouded\nManaCost:2\nTypes:Creature Bear\nPT:2/2\nK:Shroud\n"},
    {"hex", "Name:Test Hexed\nManaCost:2\nTypes:Creature Bear\nPT:2/2\nK:Hexproof\n"},
    {"plain", "Name:Test Plain\nManaCost:2\nTypes:Creature Bear\nPT:2/2\n"},
    {"bolt", "Name:Test Bolt\nManaCost:R\nTypes:Instant\nA:SP$ Destroy | ValidTgts$ Creature | TgtPrompt$ Choose a creature\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Warden", "Test Shrouded", "Test Hexed", "Test Plain", "Test Bolt", "Test Bolt", "Test Bolt"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class TargetKeywordsTest : public ::testing::Test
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

    Response::ResponseCode drawCmd(Server_Player *player, int number)
    {
        GameCommand command;
        command.MutableExtension(Command_DrawCards::ext)->set_number(number);
        return send(player, command);
    }

    Response::ResponseCode tapCmd(Server_Player *player, Server_Card *card, bool tapped)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_SetCardAttr::ext);
        cmd->set_zone(ZoneNames::TABLE);
        cmd->set_card_id(card->getId());
        cmd->set_attribute(AttrTapped);
        cmd->set_attr_value(tapped ? "1" : "0");
        return send(player, command);
    }

    /// A client's Command_MoveCard of @p cards in one command, from @p from to the same player's @p to.
    Response::ResponseCode moveCmd(Server_Player *player, const QList<Server_Card *> &cards, const char *from,
                                   const char *to)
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

    Response::ResponseCode lifeCmd(Server_Player *player, int delta)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_IncCounter::ext);
        cmd->set_counter_id(0);
        cmd->set_delta(delta);
        return send(player, command);
    }

    Response::ResponseCode arrowCmd(Server_Player *from, Server_Card *source, Server_Player *to, Server_Card *target)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_CreateArrow::ext);
        cmd->set_start_player_id(from->getPlayerId());
        cmd->set_start_zone(ZoneNames::STACK);
        cmd->set_start_card_id(source->getId());
        cmd->set_target_player_id(to->getPlayerId());
        cmd->set_target_zone(ZoneNames::TABLE);
        cmd->set_target_card_id(target->getId());
        return send(from, command);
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
};

/// Puts a Bolt of @p caster on its stack, points it at @p target and resolves it.
#define CAST_AT(caster, target, out)                                                              Server_Card *out = place(caster, "Test Bolt", ZoneNames::STACK);                              ASSERT_NE(out, nullptr);                                                                      ASSERT_EQ(arrowCmd(caster, out, players[1], target), Response::RespOk)

TEST_F(TargetKeywordsTest, ShroudAndHexproofRefuseOpponentsWithAReason)
{
    startGame();
    Server_Card *shrouded = place(players[1], "Test Shrouded", ZoneNames::TABLE);
    Server_Card *hexed = place(players[1], "Test Hexed", ZoneNames::TABLE);
    Server_Card *plain = place(players[1], "Test Plain", ZoneNames::TABLE);
    {
        CAST_AT(players[0], shrouded, bolt);
        EXPECT_NE(resolveCmd(players[0], bolt), Response::RespOk) << "Shroud: nobody may target it";
    }
    {
        CAST_AT(players[0], hexed, bolt);
        EXPECT_NE(resolveCmd(players[0], bolt), Response::RespOk) << "Hexproof: not an opponent";
    }
    {
        CAST_AT(players[0], plain, bolt);
        EXPECT_EQ(resolveCmd(players[0], bolt), Response::RespOk);
        EXPECT_EQ(plain->getZone()->getName(), QString(ZoneNames::GRAVE));
    }
}

TEST_F(TargetKeywordsTest, WardOffersAnUnlessPayCounter)
{
    startGame();
    Server_Card *warden = place(players[1], "Test Warden", ZoneNames::TABLE);
    CAST_AT(players[0], warden, bolt);
    ASSERT_EQ(offers(players[1]).size(), 1) << "the Ward trigger is offered to the permanent's controller";
    Server_Card *offer = offers(players[1])[0];
    ASSERT_EQ(resolveCmd(players[1], offer), Response::RespOk);
    const PendingResolve *pending = game->getPendingResolve();
    ASSERT_NE(pending, nullptr);
    EXPECT_EQ(pending->spec.kind, PromptSpec::UnlessPay);
    EXPECT_EQ(pending->responderId, players[0]->getPlayerId()) << "the targeting spell's controller pays";
    Command_PromptResponse decline;
    decline.set_prompt_id(pending->promptId);
    decline.add_option(1);
    GameEventStorage ges;
    ResponseContainer rc2(0);
    ASSERT_EQ(players[0]->cmdPromptResponse(decline, rc2, ges), Response::RespOk);
    EXPECT_EQ(bolt->getZone()->getName(), QString(ZoneNames::GRAVE)) << "declined: countered";
    Command_UndoResolve undo;
    GameEventStorage undoGes;
    EXPECT_EQ(players[1]->cmdUndoResolve(undo, rc2, undoGes), Response::RespOk);
}

TEST_F(TargetKeywordsTest, PayingWardKeepsTheSpell)
{
    startGame();
    Server_Card *warden = place(players[1], "Test Warden", ZoneNames::TABLE);
    CAST_AT(players[0], warden, bolt);
    const int colorless = ManaTapper::counterIdFor(players[0], QLatin1Char('C'));
    ASSERT_GE(colorless, 0);
    EXPECT_TRUE(players[0]->getCounters().value(colorless)->setCount(2));
    ASSERT_EQ(resolveCmd(players[1], offers(players[1])[0]), Response::RespOk);
    Command_PromptResponse pay;
    pay.set_prompt_id(game->getPendingResolve()->promptId);
    pay.add_option(0);
    GameEventStorage ges;
    ResponseContainer rc2(0);
    ASSERT_EQ(players[0]->cmdPromptResponse(pay, rc2, ges), Response::RespOk);
    EXPECT_EQ(bolt->getZone()->getName(), QString(ZoneNames::STACK));
    EXPECT_EQ(players[0]->getCounters().value(colorless)->getCount(), 0);
}

TEST_F(TargetKeywordsTest, AutomationOffOffersNothing)
{
    startGame(false);
    Server_Card *warden = place(players[1], "Test Warden", ZoneNames::TABLE);
    CAST_AT(players[0], warden, bolt);
    EXPECT_TRUE(offers(players[1]).isEmpty());
}

} // namespace
