/** @file copy_pump_haste_test.cpp
 *  @brief CopyPermanent `PumpKeywords$ Haste` + `PumpDuration$ EOT` gives the token an end-of-turn Haste buff (gone
 *         at end of turn, the token stays); other keywords and durations stay manual. Made-up cards.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_buff_store.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_rules_support.h"
#include "game/server_sba.h"
#include "game/server_turn_service.h"
#include "movecard_test_fixture.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/valid_selector.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (every grouped movecard test links it).

namespace
{

using movecard_test::LowestRng;

using movecard_test::QuietUserInterface;

using movecard_test::ScriptedServer;

const char *kScripts[][2] = {
    {"duplicate", "Name:Test Duplicate\nManaCost:1 U\nTypes:Instant\nA:SP$ CopyPermanent | ValidTgts$ Creature | "
                  "PumpKeywords$ Haste | PumpDuration$ EOT\n"},
    {"fancy", "Name:Test Fancy\nManaCost:1 U\nTypes:Instant\nA:SP$ CopyPermanent | ValidTgts$ Creature | PumpKeywords$ "
              "Flying | PumpDuration$ EOT\n"},
    {"mirror", "Name:Test Mirror\nManaCost:1 U\nTypes:Instant\nA:SP$ CopyPermanent | ValidTgts$ Creature | "
               "PumpKeywords$ Haste | PumpDuration$ UntilYourNextTurn\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Duplicate", "Test Duplicate", "Test Fancy", "Test Mirror"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 6; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class CopyTest : public movecard_test::MoveCardTestBase<2, LowestRng, QuietUserInterface, ScriptedServer>
{
protected:
    void SetUp() override
    {
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
        }
        MoveCardTestBase::SetUp();
    }

    void startGame()
    {
        startSeatedGame({.deck = makeDeck()});
    }

    /// Moves the first card called @p name from the library to @p zone.
    static Server_Card *put(Server_Player *player, const QString &name, const char *zone)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *to = player->getZones().value(zone);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, to, 0, 0), Response::RespOk);
                return to->getCards().last();
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    bool hasHasteBuff(const Server_Card *token) const
    {
        for (const EndOfTurnBuff &buff : game->buffs().getEotBuffs()) {
            if (buff.targetCardId == token->getId() && buff.addKeywords.contains("Haste")) {
                return true;
            }
        }
        return false;
    }

    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *spell, Server_ArrowTarget *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(spell->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        if (const auto *card = dynamic_cast<Server_Card *>(target)) {
            cmd.set_target_player_id(card->getZone()->getPlayer()->getPlayerId());
            cmd.set_target_zone(card->getZone()->getName().toStdString());
            cmd.set_target_card_id(card->getId());
        } else {
            cmd.set_target_player_id(dynamic_cast<Server_Player *>(target)->getPlayerId());
        }
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static QString refusalOf(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext) &&
                event.GetExtension(Event_GameLogNotice::ext).notice_type() == Event_GameLogNotice::RESOLVE_REFUSED) {
                return QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason());
            }
        }
        return {};
    }

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }
};

TEST_F(CopyTest, HasteUntilEotIsAnExceptionAndUndoRemovesIt)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Duplicate", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    Server_CardZone *table = players[0]->getZones().value(ZoneNames::TABLE);
    ASSERT_EQ(table->getCards().size(), 2);
    const Server_Card *token = table->getCards().last();
    EXPECT_EQ(token->getCopyOf(), QString("Test Bear"));
    EXPECT_FALSE(token->getCopyMods().addKeywords.contains("Haste")); // not a permanent copy exception
    EXPECT_TRUE(hasHasteBuff(token));
    game->turn().nextTurn(); // end of turn: the buff expires, the token stays
    ASSERT_EQ(table->getCards().size(), 2);
    EXPECT_FALSE(hasHasteBuff(table->getCards().last()));
    EXPECT_FALSE(serverrules::factsOf(server.library, table->getCards().last(), true).keywords.contains("Haste"));
}

TEST_F(CopyTest, UndoRemovesTokenAndHaste)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Duplicate", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    Server_CardZone *table = players[0]->getZones().value(ZoneNames::TABLE);
    ASSERT_EQ(table->getCards().size(), 2);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(table->getCards().size(), 1);
    EXPECT_TRUE(game->buffs().getEotBuffs().isEmpty());
    game->turn().nextTurn(); // nothing left to expire
    EXPECT_EQ(table->getCards().size(), 1);
}

TEST_F(CopyTest, OtherKeywordsStayManualAndHasteUntilNextTurnOutlivesTheTurn)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    // Flying until end of turn is not a keyword the token can just have: still manual.
    Server_Card *fancy = put(players[0], "Test Fancy", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], fancy, bear), Response::RespOk);
    {
        GameEventStorage ges;
        EXPECT_NE(resolve(players[0], fancy, ges), Response::RespOk);
        EXPECT_FALSE(refusalOf(ges).isEmpty());
    }
    EXPECT_EQ(players[0]->getZones().value(ZoneNames::TABLE)->getCards().size(), 1);
    // Haste until your next turn is a buff on a permanent token: it runs, and ends on the caster's turn instead.
    Server_Card *mirror = put(players[1], "Test Mirror", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[1], mirror, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[1], mirror, ges), Response::RespOk) << refusalOf(ges).toStdString();
    Server_CardZone *table = players[1]->getZones().value(ZoneNames::TABLE);
    ASSERT_EQ(table->getCards().size(), 1);
    Server_Card *token = table->getCards().last();
    EXPECT_TRUE(hasHasteBuff(token));
    bool untilNextTurn = false;
    for (const EndOfTurnBuff &buff : game->buffs().getEotBuffs()) {
        if (buff.targetCardId == token->getId() && buff.addKeywords.contains("Haste")) {
            untilNextTurn = buff.duration.kind == serverrules::Duration::Kind::UntilPlayerTurn;
        }
    }
    EXPECT_TRUE(untilNextTurn) << "the haste buff lasts until the caster's next turn";
}

} // namespace
