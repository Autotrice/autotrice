/** @file t8_455_small_statics_and_player_selectors_test.cpp
 *  @brief t8-455-small-statics-and-player-selectors: Re-bucketed leftovers: small statics and player selectors.
 *         A Goad whose target is a player ("goad each creature target player controls"): the player target
 *         names the cards through Defined$, so the parser accepts it and the handler goads that player's
 *         creatures. Made-up scripts only.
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
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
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

using movecard_test::QuietRng;

using movecard_test::QuietUserInterface;

using movecard_test::ScriptedServer;

const char *kScripts[][2] = {
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"goad_player", "Name:Test Goad Player\nManaCost:1 R\nTypes:Instant\n"
                    "A:SP$ Goad | ValidTgts$ Player | Defined$ Valid Creature.ControlledBy TargetedPlayer\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (int i = 0; i < 5; ++i) {
        deck.addCard("Test Goad Player", "main");
    }
    return deck.writeToString_Native().toStdString();
}

/// The Goad line: a player-only target is read when Defined$ names the cards through it, and only then.
TEST(T8455SmallStaticsAndPlayerSelectorsSupport, GoadPlayerTargetNeedsDefined)
{
    auto supported = [](const char *line) {
        return rules::checkAbilityLink(rules::ScriptAbility::parse(line)).isEmpty();
    };
    EXPECT_TRUE(supported("DB$ Goad | ValidTgts$ Player | Defined$ Valid Creature.ControlledBy TargetedPlayer"));
    EXPECT_TRUE(supported("DB$ Goad | ValidTgts$ Opponent | Defined$ Valid Creature.ControlledBy TargetedPlayer"));
    // The player target alone names no permanent to goad.
    EXPECT_FALSE(supported("DB$ Goad | ValidTgts$ Player"));
    // Defined$ Targeted restates a permanent arrow; a player arrow would goad the player.
    EXPECT_FALSE(supported("DB$ Goad | ValidTgts$ Player | Defined$ Targeted"));
}

class T8455SmallStaticsAndPlayerSelectorsTest
    : public movecard_test::MoveCardTestBase<3, QuietRng, QuietUserInterface, ScriptedServer>
{
protected:
    ResponseContainer rc{0};

    void SetUp() override
    {
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        MoveCardTestBase::SetUp();
    }

    void startGame()
    {
        startSeatedGame({.deck = makeDeck()}, rc);
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    static Server_Card *put(Server_Player *player, const QString &name, const char *to = ZoneNames::TABLE)
    {
        for (const char *from : {ZoneNames::DECK, ZoneNames::HAND}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() != name) {
                    continue;
                }
                const QList<Server_Card *> before = zone(player, to)->getCards();
                CardToMove move;
                move.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? i : cards[i]->getId());
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, to), 0, 0), Response::RespOk);
                for (Server_Card *moved : zone(player, to)->getCards()) {
                    if (!before.contains(moved)) {
                        return moved;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    /// Draws the spell's arrow to @p targetPlayer (no target zone: a player target).
    Response::ResponseCode aimAtPlayer(Server_Player *caster, Server_Card *spell, Server_Player *targetPlayer)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(caster->getPlayerId());
        cmd.set_start_zone(spell->getZone()->getName().toStdString());
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(targetPlayer->getPlayerId());
        GameEventStorage ges;
        return caster->cmdCreateArrow(cmd, rc, ges);
    }

    Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    Response::ResponseCode undoResolve(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoResolve cmd;
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    static QString noticeText(const GameEventStorage &ges)
    {
        for (const GameEventStorageItem *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                const Event_GameLogNotice &notice = event.GetExtension(Event_GameLogNotice::ext);
                return QString::fromStdString(notice.reason().empty() ? notice.card_name() : notice.reason());
            }
        }
        return {};
    }
};

TEST_F(T8455SmallStaticsAndPlayerSelectorsTest, GoadPlayerTargetGoadsOnlyThatPlayersCreaturesAndUndoes)
{
    startGame();
    put(players[0], "Test Bear", ZoneNames::TABLE);
    put(players[1], "Test Bear", ZoneNames::TABLE);
    put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Goad Player", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(aimAtPlayer(players[0], spell, players[1]), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << noticeText(ges).toStdString();
    ges.sendToGame(game);
    ASSERT_EQ(game->buffs().getEotBuffs().size(), 2);
    for (const EndOfTurnBuff &buff : game->buffs().getEotBuffs()) {
        EXPECT_EQ(buff.goadedBy, players[0]->getPlayerId());
        EXPECT_EQ(buff.targetPlayerId, players[1]->getPlayerId());
    }
    ASSERT_EQ(undoResolve(players[0], ges), Response::RespOk);
    ges.sendToGame(game);
    EXPECT_TRUE(game->buffs().getEotBuffs().isEmpty());
}

} // namespace
