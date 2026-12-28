/** @file discard_any_number_test.cpp
 *  @brief Discard with AnyNumber$ (the player picks none up to all cards). Made-up Forge scripts.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_mana.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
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
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_active_phase.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/command_set_phase_stops.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_delete_arrow.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/event_reveal_cards.pb.h>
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
#include <libcockatrice/rules/unless_spec.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (this test is in grouped-tests.cmake).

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
            if (event.HasExtension(Event_RevealCards::ext)) {
                const auto &reveal = event.GetExtension(Event_RevealCards::ext);
                reveals.append({event.player_id(), reveal.cards_size()});
            }
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                notices.append(event.GetExtension(Event_GameLogNotice::ext).notice_type());
            }
        }
    }
    QList<int> notices;
    QList<std::pair<int, int>> reveals; ///< (whose hand, how many cards this user was shown)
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
    {"purge", "Name:Test Purge\nManaCost:U\nTypes:Sorcery\nA:SP$ Discard | Defined$ You | "
              "Mode$ TgtChoose | AnyNumber$ True | DiscardValid$ Card.nonLand\n"},
    {"purge2", "Name:Test Purge Optional\nManaCost:U\nTypes:Sorcery\nA:SP$ Discard | Defined$ You | "
               "Mode$ TgtChoose | AnyNumber$ True | Optional$ True\n"},
    {"wheel", "Name:Test Wheel\nManaCost:U\nTypes:Sorcery\n"
              "A:SP$ Discard | Mode$ Hand | Defined$ Player | Optional$ True | RememberDiscardingPlayers$ True | "
              "SubAbility$ DBDraw\n"
              "SVar:DBDraw:DB$ Draw | Defined$ Remembered | NumCards$ 2 | SubAbility$ DBCleanup\n"
              "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

std::string makeDeck()
{
    DeckList deck;
    deck.addCard("Test Purge", "main");
    deck.addCard("Test Purge Optional", "main");
    deck.addCard("Test Wheel", "main");
    for (int i = 0; i < 6; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class DiscardAnyNumberTest : public ::testing::Test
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

    /// The pending question's responder picks the options at @p picks.
    Response::ResponseCode answer(const QList<int> &picks)
    {
        const PendingResolve *pending = game->getPendingResolve();
        Command_PromptResponse response;
        response.set_prompt_id(pending->promptId);
        for (int pick : picks) {
            response.add_option(pick);
        }
        auto *responder = qobject_cast<Server_Player *>(game->getPlayers().value(pending->responderId));
        GameEventStorage ges;
        ResponseContainer rc2(0);
        const Response::ResponseCode code = responder->cmdPromptResponse(response, rc2, ges);
        ges.sendToGame(game);
        return code;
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

int handSize(Server_Player *p)
{
    return p->getZones().value(ZoneNames::HAND)->getCards().size();
}

int count(Server_Player *p, const char *zoneName, const QString &name)
{
    int n = 0;
    for (const Server_Card *c : p->getZones().value(zoneName)->getCards()) {
        n += c->getName() == name ? 1 : 0;
    }
    return n;
}

TEST(DiscardAnyNumberSupportTest, AnyNumberIsSupportedOnlyAsAPlayerPickWithoutAFixedAmount)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse(
                  QStringLiteral("DB$ Discard | AnyNumber$ True | Optional$ True | Mode$ TgtChoose"))),
              QStringList());
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse(
                  QStringLiteral("DB$ Discard | AnyNumber$ True | Mode$ TgtChoose | DiscardValid$ Land"))),
              QStringList());
    const QStringList manual{QStringLiteral("param:Discard.AnyNumber")};
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse(QStringLiteral("DB$ Discard | AnyNumber$ True | Mode$ Random"))),
              manual);
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse(
                  QStringLiteral("DB$ Discard | AnyNumber$ True | NumCards$ 2 | Mode$ TgtChoose"))),
              manual);
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse(QStringLiteral("DB$ Discard | AnyNumber$ False | Mode$ TgtChoose"))),
              manual);
}

TEST(DiscardAnyNumberSupportTest, EachPlayerMayDiscardTheirHandIsRead)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse(QStringLiteral(
                  "DB$ Discard | Mode$ Hand | Defined$ Player | Optional$ True | RememberDiscardingPlayers$ True"))),
              QStringList());
    // Other modes still send the "may" to the caster, so they stay manual.
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse(
                  QStringLiteral("DB$ Discard | Mode$ Random | Defined$ Player | Optional$ True"))),
              QStringList{QStringLiteral("param:Discard.Optional")});
}

TEST_F(DiscardAnyNumberTest, EachPlayerMayDiscardTheirHandOnlyYesAnswersWheel)
{
    startGame();
    Server_Card *spell = place(players[0], "Test Wheel", ZoneNames::STACK);
    for (Server_Player *p : players) {
        place(p, "Test Bear", ZoneNames::HAND);
        place(p, "Test Bear", ZoneNames::HAND);
    }
    const int before[3] = {handSize(players[0]), handSize(players[1]), handSize(players[2])};
    const int graveBefore[3] = {int(zone(players[0], ZoneNames::GRAVE)->getCards().size()),
                                int(zone(players[1], ZoneNames::GRAVE)->getCards().size()),
                                int(zone(players[2], ZoneNames::GRAVE)->getCards().size())};
    ASSERT_EQ(resolveCmd(players[0], spell), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->responderId, players[0]->getPlayerId());
    ASSERT_EQ(answer({0}), Response::RespOk); // the caster: yes
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->responderId, players[1]->getPlayerId());
    ASSERT_EQ(answer({1}), Response::RespOk); // the next player: no
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->responderId, players[2]->getPlayerId());
    ASSERT_EQ(answer({0}), Response::RespOk); // the last player: yes
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(handSize(players[0]), 2);
    EXPECT_EQ(handSize(players[1]), before[1]);
    EXPECT_EQ(handSize(players[2]), 2);
    EXPECT_EQ(int(zone(players[0], ZoneNames::GRAVE)->getCards().size()),
              graveBefore[0] + before[0] + 1); // the hand and the spell
    EXPECT_EQ(int(zone(players[1], ZoneNames::GRAVE)->getCards().size()), graveBefore[1]);
    EXPECT_EQ(int(zone(players[2], ZoneNames::GRAVE)->getCards().size()), graveBefore[2] + before[2]);

    GameCommand undo;
    undo.MutableExtension(Command_UndoResolve::ext);
    ASSERT_EQ(send(players[0], undo), Response::RespOk);
    EXPECT_EQ(handSize(players[0]), before[0]);
    EXPECT_EQ(handSize(players[1]), before[1]);
    EXPECT_EQ(handSize(players[2]), before[2]);
    EXPECT_EQ(int(zone(players[0], ZoneNames::GRAVE)->getCards().size()), graveBefore[0]);
    EXPECT_EQ(int(zone(players[2], ZoneNames::GRAVE)->getCards().size()), graveBefore[2]);
}

TEST_F(DiscardAnyNumberTest, EachPlayerMayDiscardTheirHandEveryoneNoDoesNothing)
{
    startGame();
    Server_Card *spell = place(players[0], "Test Wheel", ZoneNames::STACK);
    const int before[3] = {handSize(players[0]), handSize(players[1]), handSize(players[2])};
    ASSERT_EQ(resolveCmd(players[0], spell), Response::RespOk);
    for (int i = 0; i < 3; ++i) {
        ASSERT_NE(game->getPendingResolve(), nullptr);
        ASSERT_EQ(answer({1}), Response::RespOk);
    }
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    for (int i = 0; i < 3; ++i) {
        EXPECT_EQ(handSize(players[i]), before[i]);
    }
}

TEST_F(DiscardAnyNumberTest, EachPlayerMayDiscardTheirHandEmptyHandedYesStillDraws)
{
    startGame();
    Server_Card *spell = place(players[0], "Test Wheel", ZoneNames::STACK);
    // players[1] holds nothing: saying yes still makes them a discarding player (CR 701.9), so they draw.
    while (handSize(players[1]) > 0) {
        CardToMove move;
        move.set_card_id(zone(players[1], ZoneNames::HAND)->getCards().first()->getId());
        GameEventStorage ges;
        ASSERT_EQ(players[1]->moveCard(ges, zone(players[1], ZoneNames::HAND), {&move},
                                       zone(players[1], ZoneNames::DECK), 0, 0),
                  Response::RespOk);
    }
    ASSERT_EQ(handSize(players[1]), 0);
    ASSERT_EQ(resolveCmd(players[0], spell), Response::RespOk);
    ASSERT_EQ(answer({1}), Response::RespOk); // the caster: no
    ASSERT_EQ(answer({0}), Response::RespOk); // the empty-handed player: yes
    ASSERT_EQ(answer({1}), Response::RespOk); // the last player: no
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(handSize(players[1]), 2);

    GameCommand undo;
    undo.MutableExtension(Command_UndoResolve::ext);
    ASSERT_EQ(send(players[0], undo), Response::RespOk);
    EXPECT_EQ(handSize(players[1]), 0);
}

TEST_F(DiscardAnyNumberTest, ThePlayerPicksSomeOfTheMatchingCards)
{
    startGame();
    Server_Card *spell = place(players[0], "Test Purge", ZoneNames::STACK);
    place(players[0], "Test Bear", ZoneNames::HAND);
    place(players[0], "Test Bear", ZoneNames::HAND);
    place(players[0], "Test Bear", ZoneNames::HAND);
    place(players[0], "Forest", ZoneNames::HAND);
    ASSERT_EQ(resolveCmd(players[0], spell), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(answer({0, 2}), Response::RespOk); // the Forest is not a valid card
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(handSize(players[0]), 2);
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, "Test Bear"), 2);
    EXPECT_EQ(count(players[0], ZoneNames::HAND, "Forest"), 1);

    GameCommand undo;
    undo.MutableExtension(Command_UndoResolve::ext);
    ASSERT_EQ(send(players[0], undo), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, "Test Bear"), 0);
    EXPECT_EQ(count(players[0], ZoneNames::HAND, "Test Bear"), 3);
}

TEST_F(DiscardAnyNumberTest, OptionalIsAskedAsAYesNoBeforeThePick)
{
    startGame();
    Server_Card *spell = place(players[0], "Test Purge Optional", ZoneNames::STACK);
    place(players[0], "Test Bear", ZoneNames::HAND);
    place(players[0], "Forest", ZoneNames::HAND);
    ASSERT_EQ(resolveCmd(players[0], spell), Response::RespOk);
    ASSERT_EQ(answer({0}), Response::RespOk); // yes, discard
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(answer({0, 1}), Response::RespOk);
    EXPECT_EQ(handSize(players[0]), 0);
}

TEST_F(DiscardAnyNumberTest, PickingNoneDiscardsNothing)
{
    startGame();
    Server_Card *spell = place(players[0], "Test Purge", ZoneNames::STACK);
    place(players[0], "Test Bear", ZoneNames::HAND);
    place(players[0], "Test Bear", ZoneNames::HAND);
    ASSERT_EQ(resolveCmd(players[0], spell), Response::RespOk);
    ASSERT_EQ(answer({}), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(handSize(players[0]), 2);
}

TEST_F(DiscardAnyNumberTest, PickingEveryMatchingCardDiscardsThemAll)
{
    startGame();
    Server_Card *spell = place(players[0], "Test Purge", ZoneNames::STACK);
    place(players[0], "Test Bear", ZoneNames::HAND);
    place(players[0], "Test Bear", ZoneNames::HAND);
    ASSERT_EQ(resolveCmd(players[0], spell), Response::RespOk);
    ASSERT_EQ(answer({0, 1}), Response::RespOk);
    EXPECT_EQ(handSize(players[0]), 0);
}

TEST_F(DiscardAnyNumberTest, NoMatchingCardAsksNothing)
{
    startGame();
    Server_Card *spell = place(players[0], "Test Purge", ZoneNames::STACK);
    place(players[0], "Forest", ZoneNames::HAND);
    ASSERT_EQ(resolveCmd(players[0], spell), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(handSize(players[0]), 1);
}

} // namespace
