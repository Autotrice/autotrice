/** @file t8_carry_tribute_opponent_choice_test.cpp
 *  @brief Tribute with several opponents: the controller picks which opponent decides, then that opponent answers
 *         pay-or-not. Scripts are made-up cards in Forge syntax.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_combat.h"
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
#include <libcockatrice/protocol/pb/command_concede.pb.h>
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_declare_blocker.pb.h>
#include <libcockatrice/protocol/pb/command_game_say.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/choose_spec.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/valid_selector.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>
#include <memory>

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
    void sendProtocolItem(const GameEventContainer &) override
    {
    }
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
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    // Fanatic of Xenagos shape.
    {"fanatic", "Name:Test Fanatic\nManaCost:1 R G\nTypes:Creature Centaur Warrior\nPT:3/3\nK:Tribute:1\n"
                "SVar:TrigNotTribute:DB$ Pump | Defined$ Self | NumAtt$ +1 | NumDef$ +1 | KW$ Haste | "
                "SpellDescription$ When CARDNAME enters, if tribute wasn't paid, it gets +1/+1 and gains haste "
                "until end of turn.\n"},
    {"hydra", "Name:Test Tribute Four\nManaCost:3 R\nTypes:Creature Hydra\nPT:2/2\nK:Tribute:4\n"
              "SVar:TrigNotTribute:DB$ GainLife | LifeAmount$ 4\n"},
    {"twice", "Name:Test Tribute Twice\nManaCost:3 R\nTypes:Creature Hydra\nPT:2/2\nK:Tribute:1\nK:Tribute:2\n"
              "SVar:TrigNotTribute:DB$ GainLife | LifeAmount$ 4\n"},
    {"nobody", "Name:Test Tribute Nothing\nManaCost:3 R\nTypes:Creature Hydra\nPT:2/2\nK:Tribute:1\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Fanatic", "Test Tribute Four", "Test Tribute Twice", "Test Tribute Nothing"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 45; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class TributeThreeTest : public ::testing::Test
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
        startGame();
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
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    Response::ResponseCode send(Server_Player *player, const GameCommand &command)
    {
        GameEventStorage ges;
        return player->processGameCommand(command, rc, ges);
    }

    /// Moves a card between zones with a client's Command_MoveCard, so the server recomputes afterwards.
    Server_Card *move(Server_Player *player, Server_Card *card, const char *toZone, bool faceDown = false)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(card->getZone()->getName().toStdString());
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(toZone);
        cmd->set_x(0);
        cmd->set_y(0);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        if (faceDown) {
            cmd->mutable_cards_to_move()->mutable_card(0)->set_face_down(true);
        }
        const QList<Server_Card *> before = zone(player, toZone)->getCards();
        EXPECT_EQ(send(player, command), Response::RespOk);
        for (Server_Card *moved : zone(player, toZone)->getCards()) {
            if (!before.contains(moved)) {
                return moved;
            }
        }
        return nullptr;
    }

    /// Takes the first card called @p name from hand or library to the battlefield.
    Server_Card *put(Server_Player *player, const QString &name, bool faceDown = false)
    {
        Server_Card *inHand = nullptr;
        for (Server_Card *card : zone(player, ZoneNames::HAND)->getCards()) {
            if (card->getName() == name) {
                inHand = card;
                break;
            }
        }
        if (!inHand) {
            const QList<Server_Card *> deck = zone(player, ZoneNames::DECK)->getCards();
            for (int i = 0; i < deck.size() && !inHand; ++i) {
                if (deck[i]->getName() == name) {
                    const QList<Server_Card *> before = zone(player, ZoneNames::HAND)->getCards();
                    CardToMove cardMove;
                    cardMove.set_card_id(i);
                    GameEventStorage ges;
                    EXPECT_EQ(player->moveCard(ges, zone(player, ZoneNames::DECK), {&cardMove},
                                               zone(player, ZoneNames::HAND), 0, 0),
                              Response::RespOk);
                    for (Server_Card *moved : zone(player, ZoneNames::HAND)->getCards()) {
                        if (!before.contains(moved)) {
                            inHand = moved;
                        }
                    }
                }
            }
        }
        if (!inHand) {
            ADD_FAILURE() << "no " << name.toStdString();
            return nullptr;
        }
        return move(player, inHand, ZoneNames::TABLE, faceDown);
    }

    int countNamed(Server_Player *player, const char *zoneName, const QString &name)
    {
        int count = 0;
        for (const Server_Card *card : zone(player, zoneName)->getCards()) {
            count += card->getName() == name ? 1 : 0;
        }
        return count;
    }

    /// Answers the open prompt with @p options (empty: decline).
    Response::ResponseCode answer(Server_Player *player, std::initializer_list<unsigned> options)
    {
        const PendingResolve *pending = game->getPendingResolve();
        EXPECT_NE(pending, nullptr);
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_PromptResponse::ext);
        cmd->set_prompt_id(pending ? pending->promptId : 0);
        for (unsigned o : options) {
            cmd->add_option(o);
        }
        return send(player, command);
    }

    Response::ResponseCode undo(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_UndoResolve::ext);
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

    Response::ResponseCode resolveCmd(Server_Player *player, const Server_Card *card)
    {
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(card->getId());
        return send(player, command);
    }

    bool hasHaste(const Server_Card *card)
    {
        return combatKeywordsOf(server.library, card).contains(QStringLiteral("Haste"));
    }
};

int p1p1(const Server_Card *card)
{
    return card->getCounter(const_cast<Server_Card *>(card)->counterIdForType(QStringLiteral("+1/+1")));
}

TEST_F(TributeThreeTest, TheControllerPicksWhichOpponentDecidesThenThatOpponentAnswers)
{
    Server_Card *fanatic = put(players[0], "Test Fanatic");
    ASSERT_NE(fanatic, nullptr);
    const PendingResolve *pending = game->getPendingResolve();
    ASSERT_NE(pending, nullptr);
    EXPECT_EQ(pending->responderId, players[0]->getPlayerId()) << "the controller names the opponent";
    ASSERT_EQ(pending->spec.options.size(), 2);
    EXPECT_NE(answer(players[1], {0}), Response::RespOk) << "an opponent may not answer the pick";
    ASSERT_EQ(answer(players[0], {1}), Response::RespOk);
    pending = game->getPendingResolve();
    ASSERT_NE(pending, nullptr) << "the chosen opponent is asked next";
    EXPECT_EQ(pending->responderId, players[2]->getPlayerId());
    EXPECT_NE(answer(players[1], {0}), Response::RespOk) << "the opponent not chosen may not pay";
    EXPECT_NE(answer(players[0], {0}), Response::RespOk);
    ASSERT_EQ(answer(players[2], {0}), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(p1p1(fanatic), 1);
    EXPECT_TRUE(fanatic->isTributePaid());
    EXPECT_TRUE(offers(players[0]).isEmpty());
}

TEST_F(TributeThreeTest, TheChosenOpponentDecliningRunsTheNotPaidBody)
{
    Server_Card *fanatic = put(players[0], "Test Fanatic");
    ASSERT_NE(fanatic, nullptr);
    ASSERT_EQ(answer(players[0], {0}), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->responderId, players[1]->getPlayerId());
    ASSERT_EQ(answer(players[1], {1}), Response::RespOk);
    EXPECT_EQ(p1p1(fanatic), 0);
    EXPECT_TRUE(fanatic->isTributeDeclined());
    EXPECT_EQ(offers(players[0]).size(), 1);
}

TEST_F(TributeThreeTest, ThePickedOpponentLeavingBeforeTheControllerAnswersClosesThePrompt)
{
    Server_Card *fanatic = put(players[0], "Test Fanatic");
    ASSERT_NE(fanatic, nullptr);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    GameEventStorage ges;
    ASSERT_EQ(players[2]->cmdConcede(Command_Concede(), rc, ges), Response::RespOk);
    EXPECT_NE(answer(players[0], {1}), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr) << "the stale pick is closed, not left open";
}

TEST_F(TributeThreeTest, AnUnpickedOpponentLeavingMidSpellResolveKeepsThePickedOpponentsAnswer)
{
    Server_Card *inHand = nullptr;
    for (Server_Card *card : zone(players[0], ZoneNames::HAND)->getCards()) {
        if (card->getName() == QStringLiteral("Test Fanatic")) {
            inHand = card;
        }
    }
    if (!inHand) {
        Server_Card *onTable = put(players[0], "Test Fanatic");
        ASSERT_NE(onTable, nullptr);
        answer(players[0], {0});
        answer(players[1], {0});
        inHand = move(players[0], onTable, ZoneNames::HAND);
    }
    ASSERT_NE(inHand, nullptr);
    ASSERT_EQ(game->getPendingResolve(), nullptr);
    Server_Card *spell = move(players[0], inHand, ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(resolveCmd(players[0], spell), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(answer(players[0], {0}), Response::RespOk); // opponent B
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->responderId, players[1]->getPlayerId());
    GameEventStorage ges;
    ASSERT_EQ(players[2]->cmdConcede(Command_Concede(), rc, ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(answer(players[1], {0}), Response::RespOk) << "B paid; C leaving must not stale the answer";
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(countNamed(players[0], ZoneNames::TABLE, "Test Fanatic"), 1);
}

} // namespace
