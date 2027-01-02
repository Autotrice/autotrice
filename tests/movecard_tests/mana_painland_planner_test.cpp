/** @file mana_painland_planner_test.cpp
 *  @brief A painland's "deals 1 damage to you" rider is one damage event dealt by the DamagePlanner (CR 605.3: it
 *         resolves at once, so what would need a prompt is left to the player). Made-up cards.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_buff_store.h"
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

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/event_set_counter.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/mana_ability.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (every grouped movecard test links it).

namespace
{

using movecard_test::LowestRng;

using movecard_test::QuietUserInterface;

using movecard_test::ScriptedServer;

const char *kScripts[][2] = {
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"pain", "Name:Test Pain\nTypes:Land\nA:AB$ Mana | Cost$ T | Produced$ C\n"
             "A:AB$ Mana | Cost$ T | Produced$ Combo W U | SubAbility$ DBPain\n"
             "SVar:DBPain:DB$ DealDamage | Defined$ You | NumDmg$ 1\n"},
    {"doubler", "Name:Test Table Doubler\nManaCost:2 R\nTypes:Creature Human\nPT:2/2\n"
                "R:Event$ DamageDone | ActiveZones$ Battlefield | ValidSource$ Card,Emblem | ValidTarget$ "
                "Permanent,Player | ReplaceWith$ TableDouble\n"
                "SVar:TableDouble:DB$ ReplaceEffect | VarName$ DamageAmount | VarValue$ TableX\n"
                "SVar:TableX:ReplaceCount$DamageAmount/Twice\n"},
    {"mantle", "Name:Test Mantle\nManaCost:2 W\nTypes:Enchantment\n"
               "R:Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ Player | Prevent$ True\n"},
    {"guard", "Name:Test Guard\nManaCost:2 W\nTypes:Creature Human\nPT:2/6\n"
              "R:Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ You | ReplaceWith$ DmgSelf | "
              "DamageTarget$ Self\n"
              "SVar:DmgSelf:DB$ ReplaceEffect | VarName$ Affected | VarValue$ Self | VarType$ Card\n"},
    {"sheen",
     "Name:Test Sheen\nManaCost:2 W\nTypes:Enchantment\n"
     "S:Mode$ Continuous | Affected$ Land.YouCtrl | AddKeyword$ Lifelink | Description$ Lands have lifelink.\n"},
    {"taint", "Name:Test Taint\nManaCost:2 B\nTypes:Enchantment\n"
              "S:Mode$ Continuous | Affected$ Land.YouCtrl | AddKeyword$ Infect | Description$ Lands have infect.\n"},
    {"torment", "Name:Test Torment\nManaCost:2 R\nTypes:Artifact\nS:Mode$ CantPreventDamage | Description$ No.\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Test Pain", "Test Table Doubler", "Test Mantle", "Test Guard", "Test Torment", "Test Sheen", "Test Taint"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class PainlandPlannerTest : public movecard_test::MoveCardTestBase<2, LowestRng, QuietUserInterface, ScriptedServer>
{
protected:
    void SetUp() override
    {
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        MoveCardTestBase::SetUp();
    }

    void startGame(bool automate = true)
    {
        startSeatedGame({.deck = makeDeck(), .automate = automate});
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from hand or library to @p to (the battlefield by default) and returns it.
    static Server_Card *put(Server_Player *player, const QString &name, const char *to = ZoneNames::TABLE)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() == name) {
                    if (qstrcmp(from, to) == 0) {
                        return cards[i];
                    }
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

    static int pool(Server_Player *player, const QString &counterName)
    {
        for (const Server_Counter *c : player->getCounters()) {
            if (c->getName() == counterName) {
                return c->getCount();
            }
        }
        return -1;
    }

    static int totalPool(Server_Player *player)
    {
        int n = 0;
        for (const char *name : {"w", "u", "b", "r", "g", "x"}) {
            n += pool(player, QString::fromLatin1(name));
        }
        return n;
    }

    struct Tapped
    {
        Response::ResponseCode code;
        Response_TapForMana response;
        bool hasResponse = false;
    };

    static Tapped tap(Server_Player *player,
                      const Server_Card *card,
                      GameEventStorage &ges,
                      int ability = 0,
                      const QStringList &choice = {})
    {
        Command_TapForMana cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        cmd.set_ability_index(ability);
        for (const QString &c : choice) {
            cmd.add_choice(c.toStdString());
        }
        ResponseContainer rc(0);
        Tapped result;
        result.code = player->cmdTapForMana(cmd, rc, ges);
        if (auto *re = dynamic_cast<Response_TapForMana *>(rc.getResponseExtension())) {
            result.response = *re;
            result.hasResponse = true;
        }
        return result;
    }

    static Response::ResponseCode undoMana(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoMana cmd;
        ResponseContainer rc(0);
        return player->cmdUndoMana(cmd, rc, ges);
    }

    /// A command through the participant's entry point, so trigger offers are made and kept with the mana action
    /// (the direct cmd... calls above skip that).
    static Response::ResponseCode send(Server_Player *player, const GameCommand &command)
    {
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->processGameCommand(command, rc, ges);
    }

    static Response::ResponseCode tapForMana(Server_Player *player, Server_Card *card, int ability = 0)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_TapForMana::ext);
        cmd->set_card_id(card ? card->getId() : 12345);
        cmd->set_ability_index(ability);
        return send(player, command);
    }

    static Response::ResponseCode undoLastMana(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_UndoMana::ext);
        return send(player, command);
    }

    static Response::ResponseCode moveToStack(Server_Player *player, Server_Card *card)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(card->getZone()->getName().toStdString());
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(ZoneNames::STACK);
        cmd->set_x(0);
        cmd->set_y(0);
        return send(player, command);
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card)
    {
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(card ? card->getId() : 12345);
        return send(player, command);
    }

    /// The first trigger offer on @p player's stack (a mana ability resolving at once leaves its triggers there).
    static Server_Card *offerOn(Server_Player *player)
    {
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                return card;
            }
        }
        return nullptr;
    }

    static int countersOn(const Server_Card *card)
    {
        int total = 0;
        for (auto it = card->getCounters().cbegin(); it != card->getCounters().cend(); ++it) {
            total += it.value();
        }
        return total;
    }
};

// CR 605.3 / 120.8: the painland's damage is a damage event, so an amount line on it (a doubler) applies.
TEST_F(PainlandPlannerTest, AnAmountLineDoublesTheRiderDamageAndUndoGivesItAllBack)
{
    startGame();
    Server_Card *pain = put(players[0], "Test Pain");
    put(players[1], "Test Table Doubler");
    const int lifeBefore = players[0]->getLifeTotal();

    GameEventStorage ges;
    ASSERT_EQ(tap(players[0], pain, ges, 1, {"W"}).code, Response::RespOk);
    EXPECT_TRUE(pain->getTapped());
    EXPECT_EQ(pool(players[0], "w"), 1);
    EXPECT_EQ(players[0]->getLifeTotal(), lifeBefore - 2) << "1 damage, doubled";

    GameEventStorage undone;
    ASSERT_EQ(undoMana(players[0], undone), Response::RespOk);
    EXPECT_FALSE(pain->getTapped());
    EXPECT_EQ(players[0]->getLifeTotal(), lifeBefore);
}

// CR 615.1: a permanent's "prevent all damage to you" line stops the painland's damage (it was refused by hand before).
TEST_F(PainlandPlannerTest, APreventionLineStopsTheRiderDamage)
{
    startGame();
    Server_Card *pain = put(players[0], "Test Pain");
    put(players[0], "Test Mantle");
    const int lifeBefore = players[0]->getLifeTotal();

    GameEventStorage ges;
    ASSERT_EQ(tap(players[0], pain, ges, 1, {"W"}).code, Response::RespOk);
    EXPECT_EQ(pool(players[0], "w"), 1);
    EXPECT_EQ(players[0]->getLifeTotal(), lifeBefore);

    GameEventStorage undone;
    ASSERT_EQ(undoMana(players[0], undone), Response::RespOk);
    EXPECT_FALSE(pain->getTapped());
    EXPECT_EQ(players[0]->getLifeTotal(), lifeBefore);
}

// CR 615.12: damage that can't be prevented ignores a prevention line too.
TEST_F(PainlandPlannerTest, UnpreventableDamageIgnoresAPreventionLine)
{
    startGame();
    Server_Card *pain = put(players[0], "Test Pain");
    put(players[0], "Test Mantle");
    put(players[0], "Test Torment");
    const int lifeBefore = players[0]->getLifeTotal();

    GameEventStorage ges;
    ASSERT_EQ(tap(players[0], pain, ges, 1, {"W"}).code, Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), lifeBefore - 1);
}

// CR 605.3 / 614.12: a redirect needs a fresh damage event the player may have to order, and a mana ability can't wait
// for that, so the painful ability is left to the player (the plain {C} still works).
TEST_F(PainlandPlannerTest, ARedirectKeepsTheRiderByHand)
{
    startGame();
    Server_Card *pain = put(players[0], "Test Pain");
    put(players[0], "Test Guard");

    GameEventStorage blocked;
    EXPECT_NE(tap(players[0], pain, blocked, 1, {"W"}).code, Response::RespOk);
    EXPECT_FALSE(pain->getTapped());
    EXPECT_EQ(pool(players[0], "w"), 0);

    GameEventStorage ok;
    EXPECT_EQ(tap(players[0], pain, ok, 0).code, Response::RespOk);
    EXPECT_EQ(pool(players[0], "x"), 1);
}

// CR 615.8 / 120.3: a once-only shield the painland's damage used up is gone when that damage event ends; undo gives
// it back.
TEST_F(PainlandPlannerTest, AUsedOnceOnlyShieldIsRetiredAtTheEndOfTheDamageEvent)
{
    startGame();
    Server_Card *pain = put(players[0], "Test Pain");
    EndOfTurnBuff shield;
    shield.targetPlayerId = players[0]->getPlayerId();
    shield.targetCardId = -1;
    shield.preventAmount = 1;
    shield.preventOnce = true;
    shield.sourceName = "Test Salve";
    effecthandlers::addBuffsRecordedByCaller(game, {shield});
    const int lifeBefore = players[0]->getLifeTotal();

    GameEventStorage ges;
    ASSERT_EQ(tap(players[0], pain, ges, 1, {"W"}).code, Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), lifeBefore);
    EXPECT_TRUE(game->buffs().getEotBuffs().isEmpty()) << "the spent shield is retired with the event";

    GameEventStorage undone;
    ASSERT_EQ(undoMana(players[0], undone), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), lifeBefore);
    ASSERT_EQ(game->buffs().getEotBuffs().size(), 1);
    EXPECT_EQ(game->buffs().getEotBuffs().first().preventAmount, 1);
}

// CR 702.15b: a painland that has lifelink gains its controller as much as it dealt, so the net is no life lost.
TEST_F(PainlandPlannerTest, ALandWithLifelinkGainsLifeForTheRiderDamage)
{
    startGame();
    Server_Card *pain = put(players[0], "Test Pain");
    put(players[0], "Test Sheen");
    const int lifeBefore = players[0]->getLifeTotal();
    GameEventStorage ges;
    ASSERT_EQ(tap(players[0], pain, ges, 1, {"W"}).code, Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), lifeBefore) << "1 damage dealt, 1 life gained";
    GameEventStorage undone;
    ASSERT_EQ(undoMana(players[0], undone), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), lifeBefore);
}

// CR 120.3b / 702.90b: a painland that has infect gives its controller poison counters instead of life loss.
TEST_F(PainlandPlannerTest, ALandWithInfectGivesPoisonInsteadOfLifeLoss)
{
    startGame();
    Server_Card *pain = put(players[0], "Test Pain");
    put(players[0], "Test Taint");
    const int lifeBefore = players[0]->getLifeTotal();
    const auto poison = [&] {
        const int id = players[0]->getPoisonCounterId();
        return id < 0 ? 0 : players[0]->getCounters().value(id)->getCount();
    };
    GameEventStorage ges;
    ASSERT_EQ(tap(players[0], pain, ges, 1, {"W"}).code, Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), lifeBefore);
    EXPECT_EQ(poison(), 1);
    GameEventStorage undone;
    ASSERT_EQ(undoMana(players[0], undone), Response::RespOk);
    EXPECT_EQ(poison(), 0);
}

} // namespace
