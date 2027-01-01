/** @file animate_remove_keywords_test.cpp
 *  @brief Animate RemoveKeywords for non-combat keywords: Animate RemoveKeywords for non-combat keywords
 *         Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_combat.h"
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
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (every grouped movecard test links it).

namespace
{

using movecard_test::QuietRng;

using movecard_test::QuietUserInterface;

using movecard_test::ScriptedServer;

const char *kScripts[][2] = {
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\nK:Hexproof\nK:Indestructible\n"},
    {"strip", "Name:Strip Test\nManaCost:1 U\nTypes:Instant\n"
              "A:SP$ Animate | ValidTgts$ Creature | RemoveKeywords$ Hexproof & Indestructible\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 30; ++i) {
        deck.addCard(i % 2 ? "Test Bear" : "Strip Test", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class AnimateRemoveKeywordsTest
    : public movecard_test::MoveCardTestBase<3, QuietRng, QuietUserInterface, ScriptedServer>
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
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *spell, Server_Card *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(player->getPlayerId());
        cmd.set_start_zone(spell->getZone()->getName().toStdString());
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(target->getZone()->getName().toStdString());
        cmd.set_target_card_id(target->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }
};

TEST_F(AnimateRemoveKeywordsTest, RemovesHexproofAndIndestructibleAndUndoRestoresThem)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *spell = put(players[0], "Strip Test", ZoneNames::STACK);
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(spell, nullptr);
    EXPECT_TRUE(combatKeywordsOf(server.library, bear).contains("Hexproof"));
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    ASSERT_EQ(game->buffs().getEotBuffs().size(), 1);
    EXPECT_EQ(game->buffs().getEotBuffs().first().removeKeywords, (QStringList{"Hexproof", "Indestructible"}));
    const QStringList after = combatKeywordsOf(server.library, bear);
    EXPECT_FALSE(after.contains("Hexproof"));
    EXPECT_FALSE(after.contains("Indestructible"));
    GameEventStorage ges2;
    ASSERT_EQ(undoResolve(players[0], ges2), Response::RespOk);
    EXPECT_TRUE(game->buffs().getEotBuffs().isEmpty());
    const QStringList restored = combatKeywordsOf(server.library, bear);
    EXPECT_TRUE(restored.contains("Hexproof"));
    EXPECT_TRUE(restored.contains("Indestructible"));
}

TEST_F(AnimateRemoveKeywordsTest, AutomationOffLeavesKeywordsAlone)
{
    startGame(false, false);
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *spell = put(players[0], "Strip Test", ZoneNames::STACK);
    arrow(players[0], spell, bear);
    GameEventStorage ges;
    resolve(players[0], spell, ges);
    EXPECT_TRUE(game->buffs().getEotBuffs().isEmpty());
    EXPECT_TRUE(combatKeywordsOf(server.library, bear).contains("Hexproof"));
}

} // namespace
