/** @file t8_527_enlist_test.cpp
 *  @brief KW-ENLIST (CR 702.154): as an Enlist creature attacks, its controller may tap a nonattacking creature they
 *         control without summoning sickness; the attacker then gets +X/+0 until end of turn, X being that creature's
 *         power. The tap and the pump undo as one unit. Has its own scripts and deck; scripts are made-up cards in
 *         Forge syntax.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_card_effects.h"
#include "game/server_cardzone.h"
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
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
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
    {"test_enlister", "Name:Test Enlister\nManaCost:1 R\nTypes:Creature Human Soldier\nPT:2/2\nK:Enlist\n"},
    {"test_big", "Name:Test Big\nManaCost:2 G\nTypes:Creature Beast\nPT:3/3\n"},
    {"test_small", "Name:Test Small\nManaCost:G\nTypes:Creature Elf\nPT:1/1\n"},
    {"test_hasty", "Name:Test Hasty\nManaCost:R\nTypes:Creature Goblin\nPT:1/1\nK:Haste\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Enlister", "Test Big", "Test Small", "Test Hasty"}) {
        for (int i = 0; i < 6; ++i) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 24; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class EnlistTest : public ::testing::Test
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

    void startGame()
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
                          .automateCardEffects = true};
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
                if (cards[index]->getName() != name || from == to) {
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

    /// Puts @p name on player 0's battlefield, not summoning sick.
    Server_Card *ready(const QString &name)
    {
        Server_Card *card = place(players[0], name, ZoneNames::TABLE);
        if (card) {
            card->setSummoningSick(false);
        }
        return card;
    }

    Response::ResponseCode moveCmd(Server_Player *player, Server_Card *card, const char *from, const char *to)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(from);
        CardToMove *item = cmd->mutable_cards_to_move()->add_card();
        item->set_card_id(card->getId());
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(to);
        GameEventStorage ges;
        const Response::ResponseCode response = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return response;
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

    static constexpr int kDeclareAttackers = 5;

    Response::ResponseCode declare(Server_Player *player, const Server_Card *card, int defender)
    {
        Command_DeclareAttacker cmd;
        cmd.set_card_id(card->getId());
        cmd.set_defender_player_id(defender);
        cmd.set_defender_card_id(-1);
        GameEventStorage ges;
        const Response::ResponseCode response = player->cmdDeclareAttacker(cmd, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    Response::ResponseCode confirm(Server_Player *player, bool unconfirm = false)
    {
        Command_ConfirmCombat cmd;
        cmd.set_step(Command_ConfirmCombat::ATTACKERS);
        cmd.set_unconfirm(unconfirm);
        GameEventStorage ges;
        const Response::ResponseCode response = player->cmdConfirmCombat(cmd, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    /// Declares @p card as an attacker against player 1.
    Response::ResponseCode attacker(Server_Card *card)
    {
        return declare(players[0], card, players[1]->getPlayerId());
    }

    Response::ResponseCode resolveOffer(Server_Player *player, Server_Card *offer, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(offer->getId());
        return player->cmdResolveCard(cmd, rc, ges);
    }

    Response::ResponseCode answer(Server_Player *player,
                                  const Event_PromptRequest &request,
                                  int option,
                                  GameEventStorage &ges)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(request.prompt().prompt_id());
        cmd.add_option(option);
        return player->cmdPromptResponse(cmd, rc, ges);
    }

    /// The last prompt sent to the caster: the full one with its options (the same request is also sent
    /// stripped to the other players, which comes last).
    static Event_PromptRequest lastPrompt(const GameEventStorage &ges)
    {
        Event_PromptRequest request;
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (!event.HasExtension(Event_PromptRequest::ext)) {
                continue;
            }
            const Event_PromptRequest candidate = event.GetExtension(Event_PromptRequest::ext);
            if (request.prompt().prompt_id() == 0 || candidate.prompt().options_size() > 0) {
                request = candidate;
            }
        }
        return request;
    }

    /// Why a refused resolve was refused (the RESOLVE_REFUSED notice it logged).
    static QString refusalText(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext) &&
                event.GetExtension(Event_GameLogNotice::ext).notice_type() == Event_GameLogNotice::RESOLVE_REFUSED) {
                return QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason());
            }
        }
        return QString();
    }

    static int optionOf(const Event_PromptRequest &request, const Server_Card *card)
    {
        for (int i = 0; i < request.prompt().options_size(); ++i) {
            if (request.prompt().options(i).card_id() == card->getId()) {
                return i;
            }
        }
        return -1;
    }

    bool attackerPumped(const Server_Card *attacker, int power) const
    {
        for (const EndOfTurnBuff &buff : game->getEotBuffs()) {
            if (buff.targetCardId == attacker->getId() && buff.addPower == power) {
                return true;
            }
        }
        return false;
    }
};

} // namespace

TEST_F(EnlistTest, EnlistingTapsTheChosenCreatureAndPumpsTheAttacker)
{
    startGame();
    game->setActivePhase(kDeclareAttackers);
    Server_Card *enlister = ready(QStringLiteral("Test Enlister"));
    Server_Card *big = ready(QStringLiteral("Test Big"));
    Server_Card *small = ready(QStringLiteral("Test Small"));
    ASSERT_EQ(attacker(enlister), Response::RespOk);
    ASSERT_EQ(confirm(players[0]), Response::RespOk);
    const QList<Server_Card *> mine = offers(players[0]);
    ASSERT_EQ(mine.size(), 1);
    EXPECT_EQ(mine[0]->getOfferedTriggerSource(), enlister);

    GameEventStorage ges;
    ASSERT_EQ(game->getPendingResolve(), nullptr);
    const auto resolved = resolveOffer(players[0], mine[0], ges);
    ASSERT_EQ(resolved, Response::RespOk) << refusalText(ges).toStdString();
    const Event_PromptRequest request = lastPrompt(ges);
    ASSERT_EQ(request.prompt().options_size(), 2)
        << "the two untapped, nonattacking creatures: " << request.prompt().text();
    const int bigOption = optionOf(request, big);
    ASSERT_GE(bigOption, 0);
    EXPECT_GE(optionOf(request, small), 0);

    GameEventStorage answerGes;
    ASSERT_EQ(answer(players[0], request, bigOption, answerGes), Response::RespOk);
    EXPECT_TRUE(big->getTapped());
    EXPECT_FALSE(small->getTapped());
    EXPECT_TRUE(attackerPumped(enlister, 3)) << "+X/+0 with X the tapped creature's power";

    Command_UndoResolve undo;
    GameEventStorage undoGes;
    ASSERT_EQ(players[0]->cmdUndoResolve(undo, rc, undoGes), Response::RespOk);
    EXPECT_FALSE(big->getTapped()) << "the tap is undone";
    EXPECT_FALSE(attackerPumped(enlister, 3)) << "the pump is undone with it";
    EXPECT_EQ(offers(players[0]).size(), 1) << "the offer is back on the stack";
}

TEST_F(EnlistTest, DecliningJustAttacks)
{
    startGame();
    game->setActivePhase(kDeclareAttackers);
    Server_Card *enlister = ready(QStringLiteral("Test Enlister"));
    Server_Card *big = ready(QStringLiteral("Test Big"));
    ASSERT_EQ(attacker(enlister), Response::RespOk);
    ASSERT_EQ(confirm(players[0]), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    ASSERT_EQ(moveCmd(players[0], offers(players[0]).first(), ZoneNames::STACK, ZoneNames::GRAVE), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty());
    EXPECT_FALSE(big->getTapped());
    EXPECT_FALSE(attackerPumped(enlister, 3));
    EXPECT_TRUE(enlister->getAttacking());
}

TEST_F(EnlistTest, NoCreatureToTapMeansNoOffer)
{
    startGame();
    game->setActivePhase(kDeclareAttackers);
    Server_Card *enlister = ready(QStringLiteral("Test Enlister"));
    ASSERT_EQ(attacker(enlister), Response::RespOk);
    ASSERT_EQ(confirm(players[0]), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty()) << "the attacker is the only creature, and it is attacking";
}

TEST_F(EnlistTest, SummoningSickCreaturesAreLeftOutAndHasteIsNot)
{
    startGame();
    game->setActivePhase(kDeclareAttackers);
    Server_Card *enlister = ready(QStringLiteral("Test Enlister"));
    Server_Card *sick = place(players[0], QStringLiteral("Test Big"), ZoneNames::TABLE);
    Server_Card *hasty = place(players[0], QStringLiteral("Test Hasty"), ZoneNames::TABLE);
    ASSERT_TRUE(sick->getSummoningSick());
    ASSERT_TRUE(hasty->getSummoningSick());
    ASSERT_EQ(attacker(enlister), Response::RespOk);
    ASSERT_EQ(confirm(players[0]), Response::RespOk);
    const QList<Server_Card *> mine = offers(players[0]);
    ASSERT_EQ(mine.size(), 1);

    GameEventStorage ges;
    ASSERT_EQ(game->getPendingResolve(), nullptr) << "nothing is waiting before the offer resolves";
    const auto resolved = resolveOffer(players[0], mine[0], ges);
    ASSERT_EQ(resolved, Response::RespOk) << refusalText(ges).toStdString();
    // Only the Haste creature is on offer, so nothing is asked: it is tapped at once.
    EXPECT_TRUE(lastPrompt(ges).prompt().prompt_id() == 0) << "a list of one needs no question";
    EXPECT_TRUE(hasty->getTapped());
    EXPECT_FALSE(sick->getTapped());
    EXPECT_TRUE(attackerPumped(enlister, 1));
}
