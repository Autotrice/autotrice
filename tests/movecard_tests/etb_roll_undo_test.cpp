/** @file etb_roll_undo_test.cpp
 *  @brief The "as it enters, roll two dice" base P/T buff (Vedalken Squirrel-Whacker) gets its own undo record when
 *  the card enters through the hand-enter batch and through an answered enter prompt, and its loyalty is undone once.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "movecard_test_fixture.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QMap>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_roll_die.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (every grouped movecard test links it).

namespace
{

/// Returns the queued values in order, then the lowest (heads / 1).
class SeqRng : public RNG_Abstract
{
public:
    QList<int> queue;
    unsigned int rand(int min, int) override
    {
        return static_cast<unsigned int>(queue.isEmpty() ? min : queue.takeFirst());
    }
};

using movecard_test::QuietUserInterface;

using movecard_test::ScriptedServer;

const char *kScripts[][2] = {
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    // Vedalken Squirrel-Whacker's own script lines (no swap replacement).
    {"whacker",
     "Name:Vedalken Squirrel-Whacker\nManaCost:3 U\nTypes:Creature Vedalken Guest\nPT:*/*\n"
     "K:ETBReplacement:Other:TrigRoll\n"
     "SVar:TrigRoll:DB$ RollDice | ResultSVar$ diePwr | SubAbility$ RollTough\n"
     "SVar:RollTough:DB$ RollDice | ResultSVar$ dieTgn | SubAbility$ DBAnimate\n"
     "SVar:DBAnimate:DB$ Animate | Defined$ Self | Power$ diePwr | Toughness$ dieTgn | Duration$ Permanent\n"},
    // The same roll on a planeswalker, so the enter also puts loyalty counters on it.
    {"walker",
     "Name:Test Rolling Walker\nManaCost:3 U\nTypes:Planeswalker Test\nLoyalty:4\n"
     "K:ETBReplacement:Other:TrigRoll\n"
     "SVar:TrigRoll:DB$ RollDice | ResultSVar$ diePwr | SubAbility$ RollTough\n"
     "SVar:RollTough:DB$ RollDice | ResultSVar$ dieTgn | SubAbility$ DBAnimate\n"
     "SVar:DBAnimate:DB$ Animate | Defined$ Self | Power$ diePwr | Toughness$ dieTgn | Duration$ Permanent\n"},
    // It also asks "pay 2 life or enter tapped", so it enters through an answered prompt.
    {"askwalker",
     "Name:Test Asking Walker\nManaCost:3 U\nTypes:Planeswalker Test\nLoyalty:4\n"
     "K:ETBReplacement:Other:TrigRoll\n"
     "SVar:TrigRoll:DB$ RollDice | ResultSVar$ diePwr | SubAbility$ RollTough\n"
     "SVar:RollTough:DB$ RollDice | ResultSVar$ dieTgn | SubAbility$ DBAnimate\n"
     "SVar:DBAnimate:DB$ Animate | Defined$ Self | Power$ diePwr | Toughness$ dieTgn | Duration$ Permanent\n"
     "R:Event$ Moved | ValidCard$ Card.Self | Destination$ Battlefield | ReplacementResult$ Updated | "
     "ReplaceWith$ DBTap\n"
     "SVar:DBTap:DB$ Tap | ETB$ True | Defined$ Self | UnlessCost$ PayLife<2> | UnlessPayer$ You | "
     "StackDescription$ enters tapped.\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Vedalken Squirrel-Whacker", "Test Rolling Walker", "Test Asking Walker"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class EtbRollUndoTest : public movecard_test::MoveCardTestBase<3, SeqRng, QuietUserInterface, ScriptedServer>
{
protected:
    void SetUp() override
    {
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        MoveCardTestBase::SetUp();
    }

    void startGame(bool commander = false, bool automate = true)
    {
        startSeatedGame({.deck = makeDeck(), .commander = commander, .automate = automate});
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    static Server_Card *put(Server_Player *player, const QString &name, const char *to = ZoneNames::TABLE)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() == name) {
                    const QList<Server_Card *> before = zone(player, to)->getCards();
                    CardToMove move;
                    move.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? i : cards[i]->getId());
                    GameEventStorage ges;
                    EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, to), 0, 0),
                              Response::RespOk);
                    for (Server_Card *moved : zone(player, to)->getCards()) {
                        if (!before.contains(moved)) {
                            return moved;
                        }
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    void answerPrompt(Server_Player *player, int option)
    {
        const PendingResolve *pending = game->getPendingResolve();
        ASSERT_NE(pending, nullptr);
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_PromptResponse::ext);
        cmd->set_prompt_id(pending->promptId);
        cmd->add_option(option);
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(player->processGameCommand(command, rc, ges), Response::RespOk);
        ges.sendToGame(game);
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        const Response::ResponseCode code = player->cmdUndoResolve(cmd, rc, ges);
        player->getGame()->recomputeStatics(ges);
        return code;
    }

    /// Moves @p name from the library to the battlefield with a command, as a player does, so the enters run.
    Server_Card *play(Server_Player *player, const QString &name)
    {
        Server_Card *card = put(player, name, ZoneNames::HAND);
        if (!card) {
            return nullptr;
        }
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(ZoneNames::HAND);
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(ZoneNames::TABLE);
        cmd->set_x(0);
        cmd->set_y(0);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(player->processGameCommand(command, rc, ges), Response::RespOk);
        ges.sendToGame(game);
        return card;
    }

    /// Moves the permanent spell @p name from the stack onto the battlefield with a plain move command, as a player
    /// resolving it by hand does: the enter runs in the after-command batch and the move keeps a resolve record.
    Server_Card *putFromStack(const QString &name)
    {
        Server_Card *card = put(players[0], name, ZoneNames::STACK);
        if (!card) {
            return nullptr;
        }
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(players[0]->getPlayerId());
        cmd->set_start_zone(ZoneNames::STACK);
        cmd->set_target_player_id(players[0]->getPlayerId());
        cmd->set_target_zone(ZoneNames::TABLE);
        cmd->set_x(0);
        cmd->set_y(0);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(players[0]->processGameCommand(command, rc, ges), Response::RespOk);
        ges.sendToGame(game);
        return card;
    }

    /// How many steps of @p record put or take loyalty counters, and how many buffs of the roll it holds.
    static int loyaltySteps(const ResolveRecord &record, const Server_Card *card)
    {
        int n = 0;
        for (const ResolveUndoStep &step : record.steps) {
            n += step.kind == ResolveUndoStep::CardCounter && step.cardId == card->getId() &&
                 step.counterType == QLatin1String("loyalty");
        }
        return n;
    }

    static int loyaltyOf(const Server_Card *card)
    {
        int n = 0;
        const QMap<int, int> counters = card->getCounters();
        for (auto it = counters.cbegin(); it != counters.cend(); ++it) {
            if (card->getCounterType(it.key()) == QLatin1String("loyalty")) {
                n += it.value();
            }
        }
        return n;
    }

    static int rollBuffSteps(const ResolveRecord &record)
    {
        int n = 0;
        for (const ResolveUndoStep &step : record.steps) {
            for (const EndOfTurnBuff &buff : step.addedBuffs) {
                n += buff.setsPT && buff.setPower == 4 && buff.setToughness == 2;
            }
        }
        return n;
    }
};


TEST_F(EtbRollUndoTest, HandEnterRecordsTheRolledBuffOnce)
{
    startGame();
    testRng.queue = {4, 2};
    Server_Card *card = putFromStack("Vedalken Squirrel-Whacker");
    ASSERT_NE(card, nullptr);
    ASSERT_EQ(card->getPT(), QStringLiteral("4/2"));
    EXPECT_EQ(rollBuffSteps(game->lastResolveRecord()), 1);
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
}

TEST_F(EtbRollUndoTest, HandEnterOfAWalkerRecordsBuffAndLoyaltyOnce)
{
    startGame();
    testRng.queue = {4, 2};
    Server_Card *card = putFromStack("Test Rolling Walker");
    ASSERT_NE(card, nullptr);
    ASSERT_EQ(loyaltyOf(card), 4);
    EXPECT_EQ(rollBuffSteps(game->lastResolveRecord()), 1);
    EXPECT_EQ(loyaltySteps(game->lastResolveRecord(), card), 0); // the card's own move undoes its loyalty
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
    EXPECT_EQ(card->getZone()->getName(), QString(ZoneNames::STACK));
    EXPECT_EQ(loyaltyOf(card), 0);
}

TEST_F(EtbRollUndoTest, AnsweredEnterPromptRecordsTheRolledBuffAndLoyaltyOnce)
{
    startGame();
    testRng.queue = {4, 2};
    Server_Card *card = putFromStack("Test Asking Walker");
    ASSERT_NE(card, nullptr);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    answerPrompt(players[0], 0);
    ASSERT_EQ(game->getEotBuffs().size(), 1);
    EXPECT_EQ(card->getPT(), QStringLiteral("4/2"));
    EXPECT_EQ(rollBuffSteps(game->lastResolveRecord()), 1);
    EXPECT_EQ(loyaltySteps(game->lastResolveRecord(), card), 1);
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
    EXPECT_EQ(loyaltyOf(card), 0);
}

} // namespace
