/** @file t8_129_rest_of_enforce_activation_limits_on_mana_test.cpp
 *  @brief A mana ability's `SorcerySpeed$ True` (own main phase, empty stack),
 *  `ActivationPhases$` (Mana Cache's `Upkeep->Main2`) and `PlayerTurn$ True` beside an `ActivationLimit$`
 *  (Vivi Ornitier's form) are enforced when the server taps for mana. `ActivationZone$` stays manual until
 *  the server offers a mana ability from a card outside the battlefield. Scripts are made-up cards.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_mana.h"
#include "game/server_player.h"
#include "game/server_rules_capabilities.h"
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
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/response_tap_for_mana.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/mana_ability.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (every grouped movecard test links it).

namespace
{

using movecard_test::LowestRng;

using movecard_test::QuietUserInterface;

using movecard_test::ScriptedServer;

const char *kScripts[][2] = {
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"speedy", "Name:Test Speedy\nManaCost:1 G\nTypes:Creature Test\nPT:1/1\n"
               "A:AB$ Mana | Cost$ 1 | Produced$ Any | SorcerySpeed$ True\n"},
    {"cache", "Name:Test Cache\nManaCost:2\nTypes:Artifact\n"
              "A:AB$ Mana | Cost$ T | Produced$ G | ActivationPhases$ Upkeep->Main2\n"},
    {"vivi", "Name:Test Vivi\nManaCost:1 G\nTypes:Creature Test\nPT:1/1\n"
             "A:AB$ Mana | Cost$ 1 | Produced$ Any | ActivationLimit$ 1 | PlayerTurn$ True\n"},
    {"limit", "Name:Test Limit\nManaCost:1 G\nTypes:Creature Test\nPT:1/1\n"
              "A:AB$ Mana | Cost$ 1 | Produced$ Any | ActivationLimit$ 1\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Speedy", "Test Cache", "Test Vivi", "Test Limit"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class ManaGateTest : public movecard_test::MoveCardTestBase<2, LowestRng, QuietUserInterface, ScriptedServer>
{
protected:
    void SetUp() override
    {
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        MoveCardTestBase::SetUp();
    }

    void startGame()
    {
        startSeatedGame({.deck = makeDeck()});
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from hand or library to the battlefield and returns it.
    static Server_Card *put(Server_Player *player, const QString &name)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() == name) {
                    const QList<Server_Card *> before = zone(player, ZoneNames::TABLE)->getCards();
                    CardToMove move;
                    move.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? i : cards[i]->getId());
                    GameEventStorage ges;
                    EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, ZoneNames::TABLE), 0, 0),
                              Response::RespOk);
                    for (Server_Card *moved : zone(player, ZoneNames::TABLE)->getCards()) {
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

    static Tapped tap(Server_Player *player, Server_Card *card, int ability = 0, const QStringList &choice = {})
    {
        Command_TapForMana cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        cmd.set_ability_index(ability);
        for (const QString &c : choice) {
            cmd.add_choice(c.toStdString());
        }
        ResponseContainer rc(0);
        GameEventStorage ges;
        Tapped result;
        result.code = player->cmdTapForMana(cmd, rc, ges);
        if (auto *re = dynamic_cast<Response_TapForMana *>(rc.getResponseExtension())) {
            result.response = *re;
            result.hasResponse = true;
        }
        return result;
    }

    /// Puts @p n Forests on the battlefield and taps each for G: @p n mana in the pool.
    void floatMana(int n)
    {
        for (int i = 0; i < n; ++i) {
            ASSERT_EQ(tap(players[0], put(players[0], QStringLiteral("Forest"))).code, Response::RespOk);
        }
    }

    static Response::ResponseCode undoMana(Server_Player *player)
    {
        Command_UndoMana cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoMana(cmd, rc, ges);
    }
};

} // namespace

// `SorcerySpeed$ True`: tapping works in the controller's own main phase, and is refused outside it.
TEST_F(ManaGateTest, SorcerySpeedManaAbilityIsOnlyUsableInYourMainPhase)
{
    startGame();
    Server_Card *speedy = put(players[0], QStringLiteral("Test Speedy"));
    const QStringList g{QStringLiteral("G")};
    game->turn().setActivePhase(3); // first main phase
    floatMana(1);
    EXPECT_EQ(tap(players[0], speedy, 0, g).code, Response::RespOk);
    speedy->setTapped(false);
    game->turn().setActivePhase(4); // combat
    GameEventStorage unused;
    const Tapped combat = tap(players[0], speedy, 0, g);
    EXPECT_NE(combat.code, Response::RespOk);
    ASSERT_TRUE(combat.hasResponse);
    EXPECT_NE(QString::fromStdString(combat.response.reason()).indexOf("main phase"), -1);
    speedy->setTapped(false);
    game->turn().setActivePhase(9); // second main phase
    floatMana(1);
    EXPECT_EQ(tap(players[0], speedy, 0, g).code, Response::RespOk);
}

// The same gate holds on another player's turn, whatever the phase.
TEST_F(ManaGateTest, SorcerySpeedManaAbilityNeedsYourTurn)
{
    startGame();
    Server_Card *speedy = put(players[0], QStringLiteral("Test Speedy"));
    game->turn().nextTurn(); // the opponent's turn
    game->turn().setActivePhase(3);
    floatMana(1); // tapped on the opponent's turn, so a pool of their own
    EXPECT_NE(tap(players[0], speedy, 0, {QStringLiteral("G")}).code, Response::RespOk);
    EXPECT_EQ(totalPool(players[0]), 1);
}

// `ActivationPhases$ Upkeep->Main2`: the named phases work, the ones outside do not.
TEST_F(ManaGateTest, ActivationPhasesManaAbilityIsOnlyUsableInTheNamedPhases)
{
    startGame();
    Server_Card *cache = put(players[0], QStringLiteral("Test Cache"));
    game->turn().setActivePhase(1); // upkeep
    EXPECT_EQ(tap(players[0], cache).code, Response::RespOk);
    cache->setTapped(false);
    game->turn().setActivePhase(10); // end of turn
    const Tapped end = tap(players[0], cache);
    EXPECT_NE(end.code, Response::RespOk);
    ASSERT_TRUE(end.hasResponse);
    EXPECT_NE(QString::fromStdString(end.response.reason()).indexOf("phase"), -1);
    EXPECT_FALSE(cache->getTapped());
    game->turn().setActivePhase(9); // second main phase: the end of the listed range
    EXPECT_EQ(tap(players[0], cache).code, Response::RespOk);
}

// `ActivationLimit$ 1 | PlayerTurn$ True` (Vivi Ornitier's form): the limit counts on your turn, and on the
// opponent's turn the condition gate refuses before the limit is even spent.
TEST_F(ManaGateTest, PlayerTurnGateBesideALimitIsEnforced)
{
    startGame();
    Server_Card *vivi = put(players[0], QStringLiteral("Test Vivi"));
    game->turn().setActivePhase(3);
    floatMana(2);
    const QStringList g{QStringLiteral("G")};
    EXPECT_EQ(tap(players[0], vivi, 0, g).code, Response::RespOk);
    const Tapped again = tap(players[0], vivi, 0, g);
    EXPECT_NE(again.code, Response::RespOk); // the limit counted
    ASSERT_TRUE(again.hasResponse);
    EXPECT_NE(QString::fromStdString(again.response.reason()).indexOf("1 time(s) each turn"), -1);
    EXPECT_EQ(totalPool(players[0]), 2); // paid {1} twice, added one
    EXPECT_EQ(vivi->getActivationCount(0, game->getTurnEpoch()), 1);

    game->turn().nextTurn(); // the opponent's turn: mana pools empty
    game->turn().setActivePhase(3);
    floatMana(1); // the Forest itself is ungated, so there is mana to pay with
    const Tapped theirs = tap(players[0], vivi, 0, g);
    EXPECT_NE(theirs.code, Response::RespOk);
    ASSERT_TRUE(theirs.hasResponse);
    EXPECT_NE(QString::fromStdString(theirs.response.reason()).indexOf("condition is not met"), -1);
    EXPECT_EQ(vivi->getActivationCount(0, game->getTurnEpoch()), 0); // a fresh turn counts nothing

    game->turn().nextTurn(); // the controller's turn again: a fresh count
    game->turn().setActivePhase(3);
    floatMana(1);
    EXPECT_EQ(tap(players[0], vivi, 0, g).code, Response::RespOk);
}

// The auto-payer never spends a mana ability whose timing gate is not known to hold: a sorcery-speed ability
// and a phase-limited one are never listed as sources.
TEST_F(ManaGateTest, TheAutoPayerNeverSpendsAGatedManaAbility)
{
    startGame();
    Server_Card *speedy = put(players[0], QStringLiteral("Test Speedy"));
    Server_Card *cache = put(players[0], QStringLiteral("Test Cache"));
    Server_Card *plain = put(players[0], QStringLiteral("Test Limit"));
    Server_Card *forest = put(players[0], QStringLiteral("Forest"));
    game->turn().setActivePhase(3);
    const QList<ManaSource> before = ManaTapper(game, players[0], server.library).sources();
    bool sawForest = false;
    for (const ManaSource &source : before) {
        EXPECT_NE(source.cardId, speedy->getId()); // sorcery speed: never spent by the auto-payer
        EXPECT_NE(source.cardId, cache->getId());  // phase limited: never spent by the auto-payer
        sawForest = sawForest || source.cardId == forest->getId();
    }
    EXPECT_TRUE(sawForest);
    // The plain limited one is still excluded like any limited use, so only the Forest is offered.
    EXPECT_EQ(before.size(), 1);
    Q_UNUSED(plain);
}
