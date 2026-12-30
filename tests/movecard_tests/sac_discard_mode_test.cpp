/** @file sac_discard_mode_test.cpp
 *  @brief Wheels (Mode$ Hand discards, the highest-discard draw) and UnlessPayer$ TriggeredActivator (WHEELS).
 *         Has its own scripts and deck; scripts are made-up cards in Forge syntax.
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
    {"rand", "Name:Test Rand\nManaCost:B\nTypes:Sorcery\nA:SP$ Discard | Defined$ Player.Opponent | NumCards$ 1 | "
             "Mode$ Random\n"},
    {"brain", "Name:Test Brain\nManaCost:B\nTypes:Sorcery\nA:SP$ Discard | Defined$ Player.Opponent | NumCards$ 1 | "
              "Mode$ RevealYouChoose | DiscardValid$ Card.Creature\n"},
    {"look", "Name:Test Look\nManaCost:B\nTypes:Sorcery\nA:SP$ Discard | Defined$ Player.Opponent | NumCards$ 1 | "
             "Mode$ LookYouChoose | DiscardValid$ Card.Creature\n"},
    {"peek", "Name:Test Peek\nManaCost:B\nTypes:Sorcery\nA:SP$ Discard | Defined$ Player.Opponent | NumCards$ 1 | "
             "Mode$ RevealYouChoose | RevealNumber$ 2\n"},
    {"purge", "Name:Test Purge\nManaCost:B\nTypes:Sorcery\nA:SP$ Discard | Defined$ Player.Opponent | "
              "Mode$ RevealDiscardAll | DiscardValid$ Card.nonLand\n"},
    {"fuse", "Name:Test Fuse\nManaCost:1\nTypes:Creature Human\nPT:1/1\nA:AB$ Sacrifice | Cost$ T\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Rand", "Test Brain", "Test Fuse", "Test Look", "Test Peek", "Test Purge"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 6; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class SacDiscardModeTest : public ::testing::Test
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

TEST(SacDiscardModeSupportTest, TheNewShapesAreSupported)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    for (const char *mode : {"Random", "RevealYouChoose", "LookYouChoose", "YouChoose", "TgtChoose", "Hand"}) {
        EXPECT_EQ(checkAbilityLink(ScriptAbility::parse(QStringLiteral("DB$ Discard | Mode$ %1 | Defined$ You").arg(mode))),
                  QStringList{})
            << mode;
    }
    EXPECT_EQ(
        checkAbilityLink(ScriptAbility::parse("DB$ Discard | Mode$ RevealYouChoose | RevealNumber$ 3 | Defined$ You")),
        QStringList{});
    EXPECT_FALSE(
        checkAbilityLink(ScriptAbility::parse("DB$ Discard | Mode$ TgtChoose | RevealNumber$ 3 | Defined$ You"))
            .isEmpty());
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse(
                  "DB$ Discard | Mode$ RevealDiscardAll | DiscardValid$ Card.nonLand | ValidTgts$ Player")),
              QStringList{});
    // #2413 made Mode$ RevealTgtChoose supported: the link's target picks from the Defined player's revealed hand.
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ Discard | Mode$ RevealTgtChoose | Defined$ You")),
              QStringList{});
    // A mode the discard arm does not know stays manual.
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("DB$ Discard | Mode$ NotRemembered | Defined$ You")).isEmpty());
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ Sacrifice")), QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ Sacrifice | Defined$ Self")), QStringList{});
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("DB$ Sacrifice | Defined$ Remembered")).isEmpty());
}

TEST_F(SacDiscardModeTest, RandomDiscardUsesTheServerRngAndUndoRestores)
{
    startGame();
    ASSERT_EQ(drawCmd(players[1], 3), Response::RespOk);
    ASSERT_EQ(drawCmd(players[2], 3), Response::RespOk);
    Server_Card *spell = place(players[0], "Test Rand", ZoneNames::HAND);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(moveCmd(players[0], {spell}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    const int hand1 = handSize(players[1]), hand2 = handSize(players[2]);
    const int id1 = zone(players[1], ZoneNames::HAND)->getCards().first()->getId(); // LowestRng picks index 0
    ASSERT_EQ(resolveCmd(players[0], spell), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr) << "nobody is asked";
    EXPECT_EQ(handSize(players[1]), hand1 - 1);
    EXPECT_EQ(handSize(players[2]), hand2 - 1);
    for (const Server_Card *c : zone(players[1], ZoneNames::HAND)->getCards()) {
        EXPECT_NE(c->getId(), id1);
    }
    GameCommand undo;
    undo.MutableExtension(Command_UndoResolve::ext);
    ASSERT_EQ(send(players[0], undo), Response::RespOk);
    EXPECT_EQ(handSize(players[1]), hand1);
    EXPECT_EQ(handSize(players[2]), hand2);
}

TEST_F(SacDiscardModeTest, TheControllerChoosesFromEachRevealedHandWithAValidFilter)
{
    startGame();
    Server_Card *spell = place(players[0], "Test Brain", ZoneNames::HAND);
    ASSERT_NE(spell, nullptr);
    for (int i : {1, 2}) {
        ASSERT_NE(place(players[i], "Test Bear", ZoneNames::HAND), nullptr);
        ASSERT_NE(place(players[i], "Test Bear", ZoneNames::HAND), nullptr);
    }
    ASSERT_EQ(moveCmd(players[0], {spell}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    const int hand1 = handSize(players[1]), hand2 = handSize(players[2]);
    ASSERT_EQ(resolveCmd(players[0], spell), Response::RespOk);
    for (int round = 0; round < 2; ++round) {
        const PendingResolve *pending = game->getPendingResolve();
        ASSERT_NE(pending, nullptr) << round;
        EXPECT_EQ(pending->spec.kind, PromptSpec::PickCards);
        EXPECT_EQ(pending->responderId, players[0]->getPlayerId()) << "the spell's controller chooses";
        EXPECT_EQ(pending->spec.options.size(), 2) << "only the creature cards are offered";
        Command_PromptResponse answer;
        answer.set_prompt_id(pending->promptId);
        answer.add_option(1);
        GameEventStorage ges;
        ResponseContainer rc2(0);
        ASSERT_EQ(players[0]->cmdPromptResponse(answer, rc2, ges), Response::RespOk);
        ges.sendToGame(game);
    }
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(handSize(players[1]), hand1 - 1);
    EXPECT_EQ(handSize(players[2]), hand2 - 1);
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Bear"), 1);
    EXPECT_EQ(count(players[2], ZoneNames::GRAVE, "Test Bear"), 1);
}

TEST_F(SacDiscardModeTest, RevealYouChooseShowsTheWholeHandToTheTableBeforeThePick)
{
    startGame();
    Server_Card *spell = place(players[0], "Test Brain", ZoneNames::HAND);
    ASSERT_NE(place(players[1], "Test Bear", ZoneNames::HAND), nullptr);
    ASSERT_NE(place(players[1], "Test Bear", ZoneNames::HAND), nullptr);
    ASSERT_NE(place(players[1], "Forest", ZoneNames::HAND), nullptr);
    ASSERT_NE(place(players[2], "Forest", ZoneNames::HAND), nullptr);
    ASSERT_EQ(moveCmd(players[0], {spell}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(resolveCmd(players[0], spell), Response::RespOk);
    const std::pair<int, int> first{players[1]->getPlayerId(), 3};
    for (const auto *ui : uis) {
        EXPECT_EQ(ui->reveals, (QList<std::pair<int, int>>{first})) << "land included, before any answer";
    }
    ASSERT_EQ(answer({0}), Response::RespOk);
    // The second opponent has nothing to pick, but the hand is revealed all the same, and only once each.
    const std::pair<int, int> second{players[2]->getPlayerId(), 1};
    for (const auto *ui : uis) {
        EXPECT_EQ(ui->reveals, (QList<std::pair<int, int>>{first, second}));
    }
}

TEST_F(SacDiscardModeTest, LookYouChooseShowsTheHandOnlyToTheController)
{
    startGame();
    Server_Card *spell = place(players[0], "Test Look", ZoneNames::HAND);
    ASSERT_NE(place(players[1], "Test Bear", ZoneNames::HAND), nullptr);
    ASSERT_NE(place(players[1], "Test Bear", ZoneNames::HAND), nullptr);
    ASSERT_NE(place(players[1], "Forest", ZoneNames::HAND), nullptr);
    ASSERT_EQ(moveCmd(players[0], {spell}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(resolveCmd(players[0], spell), Response::RespOk);
    const int owner = players[1]->getPlayerId();
    EXPECT_EQ(uis[0]->reveals, (QList<std::pair<int, int>>{{owner, 3}}));
    EXPECT_EQ(uis[1]->reveals, (QList<std::pair<int, int>>{{owner, 0}}));
    EXPECT_EQ(uis[2]->reveals, (QList<std::pair<int, int>>{{owner, 0}}));
}

TEST_F(SacDiscardModeTest, RevealNumberLetsTheOwnerPickWhatTheControllerChoosesFrom)
{
    startGame();
    Server_Card *spell = place(players[0], "Test Peek", ZoneNames::HAND);
    for (int i = 0; i < 3; ++i) {
        ASSERT_NE(place(players[1], "Forest", ZoneNames::HAND), nullptr);
    }
    ASSERT_EQ(moveCmd(players[0], {spell}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(resolveCmd(players[0], spell), Response::RespOk);
    const PendingResolve *pending = game->getPendingResolve();
    ASSERT_NE(pending, nullptr);
    EXPECT_EQ(pending->responderId, players[1]->getPlayerId());
    EXPECT_TRUE(uis[0]->reveals.isEmpty());
    ASSERT_EQ(answer({1, 2}), Response::RespOk);
    pending = game->getPendingResolve();
    ASSERT_NE(pending, nullptr);
    EXPECT_EQ(pending->responderId, players[0]->getPlayerId());
    ASSERT_EQ(pending->spec.options.size(), 2);
    EXPECT_EQ(uis[2]->reveals, (QList<std::pair<int, int>>{{players[1]->getPlayerId(), 2}}));
    const int picked = pending->spec.options.first().cardId;
    ASSERT_EQ(answer({0}), Response::RespOk);
    EXPECT_EQ(handSize(players[1]), 2);
    EXPECT_NE(zone(players[1], ZoneNames::GRAVE)->getCard(picked), nullptr);
}

TEST_F(SacDiscardModeTest, RevealDiscardAllRevealsTheHandAndDiscardsEveryMatchingCardWithUndo)
{
    startGame();
    Server_Card *spell = place(players[0], "Test Purge", ZoneNames::HAND);
    ASSERT_NE(spell, nullptr);
    for (int i : {1, 2}) {
        ASSERT_NE(place(players[i], "Test Bear", ZoneNames::HAND), nullptr);
        ASSERT_NE(place(players[i], "Test Bear", ZoneNames::HAND), nullptr);
        ASSERT_NE(place(players[i], "Forest", ZoneNames::HAND), nullptr);
    }
    ASSERT_EQ(moveCmd(players[0], {spell}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    const int hand1 = handSize(players[1]), hand2 = handSize(players[2]);
    const int forests1 = count(players[1], ZoneNames::HAND, "Forest");
    ASSERT_EQ(resolveCmd(players[0], spell), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr) << "nobody chooses";
    for (int i : {1, 2}) {
        EXPECT_EQ(count(players[i], ZoneNames::HAND, "Test Bear"), 0);
        EXPECT_GE(count(players[i], ZoneNames::GRAVE, "Test Bear"), 2);
    }
    EXPECT_EQ(count(players[1], ZoneNames::HAND, "Forest"), forests1) << "lands stay";
    for (const auto *ui : uis) {
        ASSERT_EQ(ui->reveals.size(), 2);
        EXPECT_EQ(ui->reveals.first().first, players[1]->getPlayerId());
    }
    GameCommand undo;
    undo.MutableExtension(Command_UndoResolve::ext);
    ASSERT_EQ(send(players[0], undo), Response::RespOk);
    EXPECT_EQ(handSize(players[1]), hand1);
    EXPECT_EQ(handSize(players[2]), hand2);
}

TEST_F(SacDiscardModeTest, SacrificeWithoutSacValidSacrificesTheSourceAndUndoRestoresIt)
{
    startGame();
    Server_Card *fuse = place(players[0], "Test Fuse", ZoneNames::TABLE);
    ASSERT_NE(fuse, nullptr);
    Command_ActivateAbility cmd;
    cmd.set_card_id(fuse->getId());
    cmd.set_ability_index(0);
    cmd.set_pay_cost(false);
    ResponseContainer rc2(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdActivateAbility(cmd, rc2, ges), Response::RespOk);
    ges.sendToGame(game);
    Server_Card *token = zone(players[0], ZoneNames::STACK)->getCards().last();
    ASSERT_NE(token, nullptr);
    ASSERT_EQ(resolveCmd(players[0], token), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Fuse"), 0);
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, "Test Fuse"), 1);
    GameCommand undo;
    undo.MutableExtension(Command_UndoResolve::ext);
    ASSERT_EQ(send(players[0], undo), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Fuse"), 1);
}

} // namespace
