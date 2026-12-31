/** @file counter_targeting_test.cpp
 *  @brief Counter TargetValidTargeting$ (a counterspell that needs the spell to target something).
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

#include <QFile>
#include <QList>
#include <QProcessEnvironment>
#include <QString>
#include <gtest/gtest.h>
#include <iostream>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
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

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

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
    {"hinder", "Name:Test Hinder\nManaCost:W U\nTypes:Instant\n"
               "A:SP$ Counter | TargetType$ Spell | ValidTgts$ Card | "
               "TargetValidTargeting$ Permanent.YouCtrl+inRealZoneBattlefield,You\n"},
    {"fate",
     "Name:Test Fate\nManaCost:G\nTypes:Instant\n"
     "A:SP$ Counter | TargetType$ Spell | ValidTgts$ Card | TargetValidTargeting$ Creature.inRealZoneBattlefield\n"},
    {"pair", "Name:Test Pair\nManaCost:U U\nTypes:Instant\n"
             "A:SP$ Counter | TargetType$ Spell | ValidTgts$ Card | TargetMin$ 0 | TargetMax$ 2\n"},
    {"bear", "Name:Test Bear\nManaCost:1\nTypes:Creature Bear\nPT:2/2\n"},
    {"insight", "Name:Test Insight\nManaCost:2 U\nTypes:Sorcery\nA:SP$ Draw | NumCards$ 1\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

/// The Forge cardsfolder: FORGE_CARDSFOLDER is the folder itself, or the Forge checkout root.
QString cardsFolder()
{
    QString root = QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER");
    if (!root.isEmpty() && QFile::exists(root + QStringLiteral("/forge-gui/res/cardsfolder"))) {
        root += QStringLiteral("/forge-gui/res/cardsfolder");
    }
    return root;
}

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Hinder", "Test Fate", "Test Insight", "Test Pair", "Test Bear"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class UnlessPaysTest : public ::testing::Test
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
        for (const char *rel : std::initializer_list<const char *>{}) { // UNLESS-COSTS real cards
            QFile file(cardsFolder() + QStringLiteral("/") + QString::fromLatin1(rel));
            if (!cardsFolder().isEmpty() && file.open(QIODevice::ReadOnly)) {
                server.library.addScript(rel, QString::fromUtf8(file.readAll()));
            }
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
        resolveFromUnder(player, command, ges);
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

    /// @p player answers the pending prompt with option @p index.
    bool answer(Server_Player *player, int index)
    {
        if (!game->getPendingResolve()) {
            return false;
        }
        Command_PromptResponse response;
        response.set_prompt_id(game->getPendingResolve()->promptId);
        response.add_option(index);
        GameEventStorage ges;
        ResponseContainer rc2(0);
        return player->cmdPromptResponse(response, rc2, ges) == Response::RespOk;
    }

    Response::ResponseCode resolveCmd(Server_Player *player, Server_Card *card)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_ResolveCard::ext);
        cmd->set_card_id(card->getId());
        return send(player, command);
    }

    Response::ResponseCode
    stackArrowCmd(Server_Player *from, Server_Card *source, Server_Player *to, Server_Card *target)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_CreateArrow::ext);
        cmd->set_start_player_id(from->getPlayerId());
        cmd->set_start_zone(ZoneNames::STACK);
        cmd->set_start_card_id(source->getId());
        cmd->set_target_player_id(to->getPlayerId());
        cmd->set_target_zone(ZoneNames::STACK);
        cmd->set_target_card_id(target->getId());
        return send(from, command);
    }

    static void moveToGrave(Server_Player *player, Server_Card *card)
    {
        CardToMove move;
        move.set_card_id(card->getId());
        GameEventStorage ges;
        EXPECT_EQ(player->moveCard(ges, zone(player, ZoneNames::STACK), {&move}, zone(player, ZoneNames::GRAVE), 0, 0),
                  Response::RespOk);
    }

    static int countIn(Server_Player *player, const char *zoneName, const QString &name)
    {
        int n = 0;
        for (const Server_Card *card : zone(player, zoneName)->getCards()) {
            n += card->getName() == name ? 1 : 0;
        }
        return n;
    }

    Response::ResponseCode lifeCmd(Server_Player *player, int delta)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_IncCounter::ext);
        cmd->set_counter_id(0);
        cmd->set_delta(delta);
        return send(player, command);
    }

    Response::ResponseCode arrowCmd(Server_Player *from,
                                    Server_Card *source,
                                    Server_Player *to,
                                    Server_Card *target,
                                    const char *targetZone = ZoneNames::TABLE)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_CreateArrow::ext);
        cmd->set_start_player_id(from->getPlayerId());
        cmd->set_start_zone(ZoneNames::STACK);
        cmd->set_start_card_id(source->getId());
        cmd->set_target_player_id(to->getPlayerId());
        cmd->set_target_zone(targetZone);
        cmd->set_target_card_id(target->getId());
        return send(from, command);
    }

    Response::ResponseCode playerArrowCmd(Server_Player *from, Server_Card *source, Server_Player *to)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_CreateArrow::ext);
        cmd->set_start_player_id(from->getPlayerId());
        cmd->set_start_zone(ZoneNames::STACK);
        cmd->set_start_card_id(source->getId());
        cmd->set_target_player_id(to->getPlayerId());
        return send(from, command);
    }

    /// Answers the pending prompt as its responder: @p option for an UNLESS_PAY, else the first min options.
    void answer(int option = 0)
    {
        const PendingResolve *pending = game->getPendingResolve();
        ASSERT_NE(pending, nullptr);
        Server_Player *responder = nullptr;
        for (Server_Player *player : players) {
            responder = player->getPlayerId() == pending->responderId ? player : responder;
        }
        ASSERT_NE(responder, nullptr);
        Command_PromptResponse response;
        response.set_prompt_id(pending->promptId);
        if (pending->spec.kind == PromptSpec::UnlessPay) {
            response.add_option(option);
        } else {
            for (int i = 0; i < qMax(1, pending->spec.min); ++i) {
                response.add_option(i);
            }
        }
        GameEventStorage ges;
        ResponseContainer rc2(0);
        ASSERT_EQ(responder->cmdPromptResponse(response, rc2, ges), Response::RespOk);
        ges.sendToGame(game);
    }

    /// Answers @p option to the UNLESS_PAY, then the first choices of any picks its payment asks.
    void payOrDecline(int option)
    {
        answer(option);
        for (int guard = 0; guard < 4 && game->getPendingResolve(); ++guard) {
            answer();
        }
    }

    Response::ResponseCode undo(Server_Player *player)
    {
        Command_UndoResolve cmd;
        GameEventStorage ges;
        ResponseContainer rc2(0);
        const Response::ResponseCode code = player->cmdUndoResolve(cmd, rc2, ges);
        ges.sendToGame(game);
        return code;
    }

    // Declines every UnlessPayer$ Player prompt, returning the responder ids in the order they were asked.
    QList<int> declineAll()
    {
        QList<int> order;
        while (game->getPendingResolve() != nullptr && order.size() <= 3) {
            const int id = game->getPendingResolve()->responderId;
            order.append(id);
            Server_Player *responder = nullptr;
            for (Server_Player *candidate : players) {
                if (candidate->getPlayerId() == id) {
                    responder = candidate;
                }
            }
            if (responder == nullptr || !answer(responder, 1)) {
                break;
            }
        }
        return order;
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

TEST(CounterTargeting, SupportCheckReadsTheTargetingFilter)
{
    const auto reasons = [](const char *text) {
        return rules::checkAbilityLink(rules::ScriptAbility::parse(text), false);
    };
    EXPECT_TRUE(reasons("SP$ Counter | TargetType$ Spell | ValidTgts$ Card | "
                        "TargetValidTargeting$ Permanent.YouCtrl+inRealZoneBattlefield,You")
                    .isEmpty());
    EXPECT_TRUE(reasons("SP$ Counter | TargetType$ Spell | ValidTgts$ Instant,Aura | "
                        "TargetValidTargeting$ Creature.inRealZoneBattlefield")
                    .isEmpty());
    EXPECT_TRUE(
        reasons("SP$ Counter | TargetType$ Spell | ValidTgts$ Card | TargetValidTargeting$ *.inRealZoneBattlefield")
            .isEmpty());
    EXPECT_FALSE(
        reasons("SP$ Counter | TargetType$ Spell | ValidTgts$ Card | TargetValidTargeting$ Bogus.fooBar").isEmpty());
}

TEST_F(UnlessPaysTest, CounterNeedsTheSpellToTargetYourPermanent)
{
    startGame();
    Server_Card *bear = place(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *hinder = place(players[0], "Test Hinder", ZoneNames::STACK);
    Server_Card *insight = place(players[1], "Test Insight", ZoneNames::STACK);
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(hinder, nullptr);
    ASSERT_NE(insight, nullptr);
    ASSERT_EQ(stackArrowCmd(players[0], hinder, players[1], insight), Response::RespOk);
    // No arrow on the spell: it doesn't target anything, so it isn't a legal target.
    resolveCmd(players[0], hinder);
    EXPECT_EQ(countIn(players[1], ZoneNames::STACK, "Test Insight"), 1);
    EXPECT_EQ(countIn(players[1], ZoneNames::GRAVE, "Test Insight"), 0);
}

TEST_F(UnlessPaysTest, CounterResolvesWhenTheSpellTargetsYourPermanent)
{
    startGame();
    Server_Card *bear = place(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *hinder = place(players[0], "Test Hinder", ZoneNames::STACK);
    Server_Card *insight = place(players[1], "Test Insight", ZoneNames::STACK);
    ASSERT_NE(bear, nullptr);
    ASSERT_EQ(arrowCmd(players[1], insight, players[0], bear), Response::RespOk);
    ASSERT_EQ(stackArrowCmd(players[0], hinder, players[1], insight), Response::RespOk);
    resolveCmd(players[0], hinder);
    EXPECT_EQ(countIn(players[1], ZoneNames::GRAVE, "Test Insight"), 1);
}

TEST_F(UnlessPaysTest, CounterRefusesASpellTargetingAnotherPlayersPermanent)
{
    startGame();
    Server_Card *theirBear = place(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *hinder = place(players[0], "Test Hinder", ZoneNames::STACK);
    Server_Card *insight = place(players[1], "Test Insight", ZoneNames::STACK);
    ASSERT_NE(theirBear, nullptr);
    ASSERT_EQ(arrowCmd(players[1], insight, players[1], theirBear), Response::RespOk);
    ASSERT_EQ(stackArrowCmd(players[0], hinder, players[1], insight), Response::RespOk);
    resolveCmd(players[0], hinder);
    EXPECT_EQ(countIn(players[1], ZoneNames::STACK, "Test Insight"), 1) << "Permanent.YouCtrl: not yours";
    EXPECT_EQ(countIn(players[1], ZoneNames::GRAVE, "Test Insight"), 0);
}

TEST_F(UnlessPaysTest, CounterCreatureFilterAcceptsAnyPlayersCreature)
{
    startGame();
    Server_Card *theirBear = place(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *fate = place(players[0], "Test Fate", ZoneNames::STACK);
    Server_Card *insight = place(players[1], "Test Insight", ZoneNames::STACK);
    ASSERT_NE(theirBear, nullptr);
    ASSERT_EQ(arrowCmd(players[1], insight, players[1], theirBear), Response::RespOk);
    ASSERT_EQ(stackArrowCmd(players[0], fate, players[1], insight), Response::RespOk);
    resolveCmd(players[0], fate);
    EXPECT_EQ(countIn(players[1], ZoneNames::GRAVE, "Test Insight"), 1);
}

TEST_F(UnlessPaysTest, CounterYouAlternativeMatchesPlayerArrowToCasterOnly)
{
    startGame();
    Server_Card *hinder = place(players[0], "Test Hinder", ZoneNames::STACK);
    Server_Card *insight = place(players[1], "Test Insight", ZoneNames::STACK);
    ASSERT_NE(hinder, nullptr);
    ASSERT_NE(insight, nullptr);
    ASSERT_EQ(playerArrowCmd(players[1], insight, players[1]), Response::RespOk);
    ASSERT_EQ(stackArrowCmd(players[0], hinder, players[1], insight), Response::RespOk);
    resolveCmd(players[0], hinder);
    EXPECT_EQ(countIn(players[1], ZoneNames::STACK, "Test Insight"), 1) << "arrow points at opponent, not You";

    ASSERT_EQ(playerArrowCmd(players[1], insight, players[0]), Response::RespOk);
    resolveCmd(players[0], hinder);
    EXPECT_EQ(countIn(players[1], ZoneNames::GRAVE, "Test Insight"), 1);
}

TEST_F(UnlessPaysTest, CounterRejectsOffBattlefieldTargetWithInRealZoneBattlefield)
{
    startGame();
    Server_Card *deadBear = place(players[1], "Test Bear", ZoneNames::GRAVE);
    Server_Card *fate = place(players[0], "Test Fate", ZoneNames::STACK);
    Server_Card *insight = place(players[1], "Test Insight", ZoneNames::STACK);
    ASSERT_NE(deadBear, nullptr);
    ASSERT_EQ(arrowCmd(players[1], insight, players[1], deadBear, ZoneNames::GRAVE), Response::RespOk);
    ASSERT_EQ(stackArrowCmd(players[0], fate, players[1], insight), Response::RespOk);
    resolveCmd(players[0], fate);
    EXPECT_EQ(countIn(players[1], ZoneNames::STACK, "Test Insight"), 1)
        << "creature in graveyard is not on battlefield";
}

TEST_F(UnlessPaysTest, CounterRejectsPhasedOutPermanentTarget)
{
    startGame();
    Server_Card *bear = place(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *hinder = place(players[0], "Test Hinder", ZoneNames::STACK);
    Server_Card *insight = place(players[1], "Test Insight", ZoneNames::STACK);
    ASSERT_NE(bear, nullptr);
    bear->setPhasedOut(true, false);
    ASSERT_EQ(arrowCmd(players[1], insight, players[0], bear), Response::RespOk);
    ASSERT_EQ(stackArrowCmd(players[0], hinder, players[1], insight), Response::RespOk);
    resolveCmd(players[0], hinder);
    EXPECT_EQ(countIn(players[1], ZoneNames::STACK, "Test Insight"), 1) << "phased-out permanent shouldn't count";
}

TEST_F(UnlessPaysTest, CounterTakesEveryArrowedSpellAndUndoesAsOne)
{
    startGame();
    Server_Card *pair = place(players[0], "Test Pair", ZoneNames::STACK);
    Server_Card *mine = place(players[0], "Test Insight", ZoneNames::STACK);
    Server_Card *theirs = place(players[1], "Test Insight", ZoneNames::STACK);
    ASSERT_NE(pair, nullptr);
    ASSERT_EQ(stackArrowCmd(players[0], pair, players[0], mine), Response::RespOk);
    ASSERT_EQ(stackArrowCmd(players[0], pair, players[1], theirs), Response::RespOk);
    resolveCmd(players[0], pair);
    EXPECT_EQ(countIn(players[0], ZoneNames::GRAVE, "Test Insight"), 1);
    EXPECT_EQ(countIn(players[1], ZoneNames::GRAVE, "Test Insight"), 1);
    EXPECT_EQ(countIn(players[0], ZoneNames::STACK, "Test Insight"), 0);
    ASSERT_EQ(undo(players[0]), Response::RespOk);
    EXPECT_EQ(countIn(players[0], ZoneNames::STACK, "Test Insight"), 1);
    EXPECT_EQ(countIn(players[1], ZoneNames::STACK, "Test Insight"), 1);
    EXPECT_EQ(countIn(players[1], ZoneNames::GRAVE, "Test Insight"), 0);
}

TEST_F(UnlessPaysTest, CounterDropsAnArrowedSpellThatLeftTheStack)
{
    startGame();
    Server_Card *pair = place(players[0], "Test Pair", ZoneNames::STACK);
    Server_Card *mine = place(players[0], "Test Insight", ZoneNames::STACK);
    Server_Card *theirs = place(players[1], "Test Insight", ZoneNames::STACK);
    ASSERT_EQ(stackArrowCmd(players[0], pair, players[0], mine), Response::RespOk);
    ASSERT_EQ(stackArrowCmd(players[0], pair, players[1], theirs), Response::RespOk);
    // One target becomes illegal (CR 608.2b); the other is still countered.
    moveToGrave(players[1], theirs);
    resolveCmd(players[0], pair);
    EXPECT_EQ(countIn(players[0], ZoneNames::GRAVE, "Test Insight"), 1);
    EXPECT_EQ(countIn(players[0], ZoneNames::GRAVE, "Test Pair"), 1);
}

} // namespace
