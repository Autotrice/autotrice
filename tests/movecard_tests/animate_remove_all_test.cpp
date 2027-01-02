/** @file animate_remove_all_test.cpp
 *  @brief Animate RemoveAllAbilities$ True
 *         Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_buff_store.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_combat.h"
#include "game/server_game.h"
#include "game/server_keyword_statics.h"
#include "game/server_player.h"
#include "game/server_turn_service.h"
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
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"hero", "Name:Test Hero\nManaCost:2 U\nTypes:Creature Human\nPT:2/3\nK:Flying\n"},
    {"strip", "Name:Test Strip\nManaCost:1 U\nTypes:Instant\n"
              "A:SP$ Animate | ValidTgts$ Creature | RemoveAllAbilities$ True | Power$ 1 | Toughness$ 1\n"},
    {"stripforever", "Name:Test Strip Forever\nManaCost:1 U\nTypes:Instant\n"
                     "A:SP$ Animate | ValidTgts$ Creature | RemoveAllAbilities$ True | Duration$ Permanent\n"},
    {"stripall", "Name:Test Strip All\nManaCost:2 U\nTypes:Sorcery\n"
                 "A:SP$ AnimateAll | ValidCards$ Creature.YouCtrl | RemoveAllAbilities$ True\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Test Hero", "Test Hero", "Test Strip", "Test Strip", "Test Strip Forever", "Test Strip All"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 24; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class AnimateRemoveAllTest : public movecard_test::MoveCardTestBase<3, QuietRng, QuietUserInterface, ScriptedServer>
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

    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *spell, const Server_Card *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(spell->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(target->getZone()->getName().toStdString());
        cmd.set_target_card_id(target->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    bool flies(const Server_Card *card) const
    {
        return combatKeywordsOf(server.library, card).contains(QStringLiteral("Flying"));
    }

    static QString noticeText(const GameEventStorage &ges)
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
};

TEST_F(AnimateRemoveAllTest, TargetedAnimateStripsAbilitiesUntilTurnEndAndUndoRestoresThem)
{
    startGame();
    Server_Card *hero = put(players[0], "Test Hero");
    ASSERT_TRUE(flies(hero));
    Server_Card *spell = put(players[0], "Test Strip", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, hero), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << noticeText(ges).toStdString();
    ASSERT_EQ(game->buffs().getEotBuffs().size(), 1);
    EXPECT_TRUE(game->buffs().getEotBuffs().first().removeAllAbilities);
    game->recomputeStatics(ges);
    EXPECT_FALSE(flies(hero));
    EXPECT_EQ(hero->getPT(), QString("1/1"));
    game->turn().setActivePlayer(1);
    EXPECT_TRUE(game->buffs().getEotBuffs().isEmpty());
    EXPECT_TRUE(flies(hero));

    Server_Card *spell2 = put(players[0], "Test Strip", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell2, hero), Response::RespOk);
    GameEventStorage ges2;
    ASSERT_EQ(resolve(players[0], spell2, ges2), Response::RespOk) << noticeText(ges2).toStdString();
    EXPECT_FALSE(flies(hero));
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_TRUE(game->buffs().getEotBuffs().isEmpty());
    EXPECT_TRUE(flies(hero));
}

TEST_F(AnimateRemoveAllTest, PermanentDurationSurvivesTheTurnButOnlyOnTheTarget)
{
    startGame();
    Server_Card *hero = put(players[0], "Test Hero");
    Server_Card *other = put(players[0], "Test Hero");
    Server_Card *spell = put(players[0], "Test Strip Forever", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, hero), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << noticeText(ges).toStdString();
    game->turn().setActivePlayer(1);
    EXPECT_FALSE(flies(hero));
    EXPECT_TRUE(flies(other));
}

TEST_F(AnimateRemoveAllTest, AnimateAllStripsEveryMatchingPermanent)
{
    startGame();
    Server_Card *mine = put(players[0], "Test Hero");
    Server_Card *mine2 = put(players[0], "Test Hero");
    Server_Card *theirs = put(players[1], "Test Hero");
    Server_Card *spell = put(players[0], "Test Strip All", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << noticeText(ges).toStdString();
    EXPECT_FALSE(flies(mine));
    EXPECT_FALSE(flies(mine2));
    EXPECT_TRUE(flies(theirs));
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_TRUE(flies(mine));
    EXPECT_TRUE(flies(mine2));
}

} // namespace
