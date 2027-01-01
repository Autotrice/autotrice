/** @file resolve_arms_handler_test.cpp
 *  @brief #4657 C1: one resolve per API that the built-in plan arms cover, with the state it leaves behind. Written
 *         against the inline arm chain and unchanged by moving the arms behind the effect handler registry.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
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
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

namespace
{

using movecard_test::LowestRng;
using movecard_test::QuietUserInterface;
using movecard_test::ScriptedServer;

struct ArmSpell
{
    const char *name;
    const char *ability;
};

const ArmSpell kSpells[] = {
    {"Arm Mill", "SP$ Mill | NumCards$ 2 | Defined$ You"},
    {"Arm Gain", "SP$ GainLife | LifeAmount$ 3"},
    {"Arm Lose", "SP$ LoseLife | Defined$ Opponent | LifeAmount$ 2"},
    {"Arm Destroy", "SP$ Destroy | ValidTgts$ Creature"},
    {"Arm Wrath", "SP$ DestroyAll | ValidCards$ Creature"},
    {"Arm Deny", "SP$ Counter | TargetType$ Spell | ValidTgts$ Card"},
    {"Arm Bolt", "SP$ DealDamage | ValidTgts$ Player,Creature | NumDmg$ 3"},
    {"Arm Sweep", "SP$ DamageAll | ValidCards$ Creature | NumDmg$ 2"},
    {"Arm Grow", "SP$ PutCounter | ValidTgts$ Creature | CounterType$ P1P1 | CounterNum$ 2"},
    {"Arm Shrink", "SP$ RemoveCounter | ValidTgts$ Creature | CounterType$ P1P1 | CounterNum$ 1"},
    {"Arm Rally", "SP$ PutCounterAll | ValidCards$ Creature.YouCtrl | CounterType$ P1P1 | CounterNum$ 1"},
    {"Arm Mint", "SP$ Token | TokenScript$ c_a_treasure_sac | TokenAmount$ 2"},
    {"Arm Dump", "SP$ Discard | Defined$ You | Mode$ Hand"},
    {"Arm Edict", "SP$ Sacrifice | Defined$ Opponent | SacValid$ Creature"},
    {"Arm Boost", "SP$ Pump | ValidTgts$ Creature | NumAtt$ +2 | NumDef$ +2"},
    {"Arm Anthem", "SP$ PumpAll | ValidCards$ Creature.YouCtrl | NumAtt$ +1 | NumDef$ +1"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const ArmSpell &spell : kSpells) {
        deck.addCard(spell.name, "main");
    }
    for (int i = 0; i < 12; ++i) {
        deck.addCard(QStringLiteral("Test Bear"), "main");
    }
    return deck.writeToString_Native().toStdString();
}

class ResolveArmsHandlerTest : public movecard_test::MoveCardTestBase<2, LowestRng, QuietUserInterface, ScriptedServer>
{
protected:
    void SetUp() override
    {
        for (const ArmSpell &spell : kSpells) {
            server.library.addScript(spell.name, QStringLiteral("Name:%1\nManaCost:0\nTypes:Sorcery\nA:%2\n")
                                                     .arg(QLatin1String(spell.name), QLatin1String(spell.ability)));
        }
        server.library.addScript("Test Bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n");
        server.library.addTokenScript("c_a_treasure_sac",
                                      "Name:Treasure Token\nManaCost:no cost\nTypes:Artifact Treasure\nOracle:\n");
        MoveCardTestBase::SetUp();
        startSeatedGame({.deck = makeDeck(), .automate = true});
    }

    static Server_Card *put(Server_Player *player, const QString &name, const char *zone)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *to = player->getZones().value(zone);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                CardToMove move;
                move.set_card_id(i);
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, to, 0, 0), Response::RespOk);
                return to->getCards().last();
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static int life(Server_Player *player)
    {
        return player->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount();
    }

    static int count(Server_Player *player, const char *zone, const QString &name)
    {
        int n = 0;
        for (const Server_Card *card : player->getZones().value(zone)->getCards()) {
            n += card->getName() == name ? 1 : 0;
        }
        return n;
    }

    static void arrow(Server_Player *player, const Server_Card *spell, Server_ArrowTarget *target)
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
        EXPECT_EQ(player->cmdCreateArrow(cmd, rc, ges), Response::RespOk);
    }

    /// Resolves the spell, with an arrow to @p target when there is one, and expects no refusal.
    void cast(const char *name, Server_ArrowTarget *target = nullptr)
    {
        Server_Card *spell = put(players[0], name, ZoneNames::STACK);
        if (target) {
            arrow(players[0], spell, target);
        }
        Command_ResolveCard cmd;
        cmd.set_card_id(spell->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        const Response::ResponseCode code = players[0]->cmdResolveCard(cmd, rc, ges);
        QString refusal;
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext) &&
                event.GetExtension(Event_GameLogNotice::ext).notice_type() == Event_GameLogNotice::RESOLVE_REFUSED) {
                refusal = QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason());
            }
        }
        EXPECT_EQ(code, Response::RespOk);
        EXPECT_EQ(refusal, QString());
        game->recomputeStatics(ges);
    }
};

TEST_F(ResolveArmsHandlerTest, Mill)
{
    const int before = players[0]->getZones().value(ZoneNames::DECK)->getCards().size();
    cast("Arm Mill");
    // The spell itself left the library before the count.
    EXPECT_EQ(players[0]->getZones().value(ZoneNames::DECK)->getCards().size(), before - 3);
}

TEST_F(ResolveArmsHandlerTest, GainLife)
{
    const int before = life(players[0]);
    cast("Arm Gain");
    EXPECT_EQ(life(players[0]), before + 3);
}

TEST_F(ResolveArmsHandlerTest, LoseLife)
{
    const int before = life(players[1]);
    cast("Arm Lose");
    EXPECT_EQ(life(players[1]), before - 2);
}

TEST_F(ResolveArmsHandlerTest, Destroy)
{
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    cast("Arm Destroy", bear);
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Bear"), 1);
}

TEST_F(ResolveArmsHandlerTest, DestroyAll)
{
    put(players[0], "Test Bear", ZoneNames::TABLE);
    put(players[1], "Test Bear", ZoneNames::TABLE);
    cast("Arm Wrath");
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, "Test Bear"), 1);
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Bear"), 1);
}

TEST_F(ResolveArmsHandlerTest, Counter)
{
    Server_Card *other = put(players[1], "Arm Gain", ZoneNames::STACK);
    cast("Arm Deny", other);
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Arm Gain"), 1);
}

TEST_F(ResolveArmsHandlerTest, DealDamage)
{
    const int before = life(players[1]);
    cast("Arm Bolt", players[1]);
    EXPECT_EQ(life(players[1]), before - 3);
}

TEST_F(ResolveArmsHandlerTest, DamageAll)
{
    put(players[1], "Test Bear", ZoneNames::TABLE);
    cast("Arm Sweep");
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Bear"), 1);
}

TEST_F(ResolveArmsHandlerTest, PutCounter)
{
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    cast("Arm Grow", bear);
    EXPECT_EQ(bear->getPT(), QStringLiteral("4/4"));
}

TEST_F(ResolveArmsHandlerTest, RemoveCounter)
{
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    cast("Arm Grow", bear);
    cast("Arm Shrink", bear);
    EXPECT_EQ(bear->getPT(), QStringLiteral("3/3"));
}

TEST_F(ResolveArmsHandlerTest, PutCounterAll)
{
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *theirs = put(players[1], "Test Bear", ZoneNames::TABLE);
    cast("Arm Rally");
    EXPECT_EQ(bear->getPT(), QStringLiteral("3/3"));
    EXPECT_EQ(theirs->getPT(), QStringLiteral("2/2"));
}

TEST_F(ResolveArmsHandlerTest, Token)
{
    cast("Arm Mint");
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Treasure Token"), 2);
}

TEST_F(ResolveArmsHandlerTest, Discard)
{
    put(players[0], "Test Bear", ZoneNames::HAND);
    put(players[0], "Test Bear", ZoneNames::HAND);
    cast("Arm Dump");
    EXPECT_TRUE(players[0]->getZones().value(ZoneNames::HAND)->getCards().isEmpty());
}

TEST_F(ResolveArmsHandlerTest, Sacrifice)
{
    put(players[1], "Test Bear", ZoneNames::TABLE);
    cast("Arm Edict");
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Bear"), 1);
}

TEST_F(ResolveArmsHandlerTest, Pump)
{
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    cast("Arm Boost", bear);
    EXPECT_EQ(bear->getPT(), QStringLiteral("4/4"));
}

TEST_F(ResolveArmsHandlerTest, PumpAll)
{
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *theirs = put(players[1], "Test Bear", ZoneNames::TABLE);
    cast("Arm Anthem");
    EXPECT_EQ(bear->getPT(), QStringLiteral("3/3"));
    EXPECT_EQ(theirs->getPT(), QStringLiteral("2/2"));
}

} // namespace
