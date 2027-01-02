/** @file train_t8_659_gain_control_and_attacking_entry_test.cpp
 *  @brief A Dig that puts the picked creature onto the battlefield attacking the defending player of the
 *         attack trigger it runs for (`Attacking$ DefendingPlayer & Valid Planeswalker.ControlledBy
 *         DefendingPlayer`). Scripts are made-up cards in Forge syntax.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_combat.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_turn_service.h"
#include "movecard_test_fixture.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (every grouped movecard test links it).

namespace
{
const char *kForm = "DefendingPlayer & Valid Planeswalker.ControlledBy DefendingPlayer";

bool triggerSupported(const QString &trigger, const QString &dig)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Creature Scout\nPT:1/4\n") + trigger +
                         QStringLiteral("\nSVar:Dig:") + dig + QLatin1Char('\n');
    const rules::FaceSupport s = rules::checkSupport(rules::CardScript::parse(text).faces[0]);
    for (const rules::AbilitySupport &a : s.abilities) {
        if (a.source.startsWith("T:")) {
            return a.supported;
        }
    }
    return false;
}

QString digLine(const QString &attacking, const QString &destination = QStringLiteral("Battlefield"))
{
    return QStringLiteral("DB$ Dig | DigNum$ 1 | ChangeNum$ All | ChangeValid$ Creature | DestinationZone$ ") +
           destination + QStringLiteral(" | DestinationZone2$ Hand | Tapped$ True | Attacking$ ") + attacking;
}
} // namespace

TEST(GainControlAndAttackingEntry, DigEntersAttackingTheDefendingPlayerInAnAttackTrigger)
{
    const QString attacks = QStringLiteral("T:Mode$ Attacks | ValidCard$ Card.Self | Execute$ Dig");
    EXPECT_TRUE(triggerSupported(attacks, digLine(QString::fromLatin1(kForm))));
    EXPECT_TRUE(triggerSupported(attacks, digLine(QStringLiteral("True"))));
}

TEST(GainControlAndAttackingEntry, DigDefendingPlayerFormNeedsAnAttackTriggerAndTheBattlefield)
{
    const QString upkeep = QStringLiteral("T:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | Execute$ Dig");
    EXPECT_FALSE(triggerSupported(upkeep, digLine(QString::fromLatin1(kForm))));
    const QString attacks = QStringLiteral("T:Mode$ Attacks | ValidCard$ Card.Self | Execute$ Dig");
    EXPECT_FALSE(triggerSupported(attacks, digLine(QString::fromLatin1(kForm), QStringLiteral("Hand"))));
    EXPECT_FALSE(triggerSupported(attacks, digLine(QStringLiteral("SomeoneElse"))));
}

namespace
{
using movecard_test::LowestRng;

using movecard_test::QuietUserInterface;

using movecard_test::ScriptedServer;

const char *kScripts[][2] = {
    {"plains", "Name:Test Plains\nTypes:Basic Land Plains\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"walker", "Name:Test Walker\nManaCost:2 U\nTypes:Legendary Planeswalker Test\nLoyalty:3\n"},
    {"hans", "Name:Test Hans\nManaCost:2 B\nTypes:Creature Scout\nPT:1/4\n"
             "T:Mode$ Attacks | ValidCard$ Card.Self | TriggerZones$ Battlefield | Execute$ TrigDig\n"
             "SVar:TrigDig:DB$ Dig | DigNum$ 1 | ChangeNum$ All | ChangeValid$ Creature | DestinationZone$ "
             "Battlefield | DestinationZone2$ Hand | Tapped$ True | Attacking$ DefendingPlayer & Valid "
             "Planeswalker.ControlledBy DefendingPlayer\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Test Plains", "main");
    }
    for (int i = 0; i < 4; ++i) {
        deck.addCard("Test Bear", "main");
    }
    deck.addCard("Test Walker", "main");
    deck.addCard("Test Hans", "main");
    return deck.writeToString_Native().toStdString();
}

class DigDefenderTest : public movecard_test::MoveCardTestBase<3, LowestRng, QuietUserInterface, ScriptedServer>
{
protected:
    void SetUp() override
    {
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        MoveCardTestBase::SetUp();
    }

    void startGame(int playerCount)
    {
        startSeatedGame({.deck = makeDeck(), .seats = playerCount});
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from hand or library to @p to (library: at @p x, 0 is the top).
    static Server_Card *put(Server_Player *player, const QString &name, const char *to)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            Server_CardZone *source = zone(player, from);
            Server_CardZone *dest = zone(player, to);
            const QList<Server_Card *> cards = source->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() == name) {
                    const QList<Server_Card *> before = dest->getCards();
                    CardToMove move;
                    move.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? i : cards[i]->getId());
                    GameEventStorage ges;
                    EXPECT_EQ(player->moveCard(ges, source, {&move}, dest, 0, 0), Response::RespOk);
                    if (source == dest) {
                        return dest->getCards().value(0);
                    }
                    for (Server_Card *moved : dest->getCards()) {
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

    void makeCombatActive(Server_Player *attacker, Server_Card *attackerCard, int defenderId)
    {
        ASSERT_NE(attackerCard, nullptr);
        game->turn().setActivePhase(5); // DECLARE_ATTACKERS
        Command_DeclareAttacker decl;
        decl.set_card_id(attackerCard->getId());
        decl.set_defender_player_id(defenderId);
        decl.set_defender_card_id(-1);
        decl.set_force(true);
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(attacker->cmdDeclareAttacker(decl, rc, ges), Response::RespOk);
        Command_ConfirmCombat confirm;
        confirm.set_step(Command_ConfirmCombat::ATTACKERS);
        confirm.set_force(true);
        ASSERT_EQ(attacker->cmdConfirmCombat(confirm, rc, ges), Response::RespOk);
        ASSERT_TRUE(game->getCombat().isActive());
    }

    static Server_Card *offerOf(Server_Player *player)
    {
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                return card;
            }
        }
        return nullptr;
    }

    static bool onTable(Server_Player *player, Server_Card *card)
    {
        return zone(player, ZoneNames::TABLE)->getCards().contains(card);
    }

    /// Hans attacks players[1] in a three-player game with a bear on top of players[0]'s library; resolves the
    /// trigger and returns the response, leaving the bear in @p bear.
    Response::ResponseCode attackAndResolve(Server_Card *&bear)
    {
        Server_Card *hans = put(players[0], "Test Hans", ZoneNames::TABLE);
        bear = put(players[0], "Test Bear", ZoneNames::DECK);
        makeCombatActive(players[0], hans, players[1]->getPlayerId());
        Server_Card *offer = offerOf(players[0]);
        if (!offer) {
            ADD_FAILURE() << "no attack trigger offered";
            return Response::RespInternalError;
        }
        Command_ResolveCard cmd;
        cmd.set_card_id(offer->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return players[0]->cmdResolveCard(cmd, rc, ges);
    }
};
} // namespace

TEST_F(DigDefenderTest, EntersAttackingTheDefendedPlayerNotAnotherOpponent)
{
    startGame(3);
    Server_Card *bear = nullptr;
    ASSERT_EQ(attackAndResolve(bear), Response::RespOk);
    ASSERT_TRUE(onTable(players[0], bear));
    EXPECT_TRUE(bear->getAttacking());
    const CombatAttack *attack = game->getCombat().findAttack(players[0]->getPlayerId(), bear->getId());
    ASSERT_NE(attack, nullptr);
    EXPECT_EQ(attack->defenderPlayerId, players[1]->getPlayerId());
    EXPECT_EQ(attack->defenderCardId, -1);
}

TEST_F(DigDefenderTest, DefenderWithAPlaneswalkerLeavesTheChoiceToTheController)
{
    startGame(3);
    ASSERT_NE(put(players[1], "Test Walker", ZoneNames::TABLE), nullptr);
    Server_Card *bear = nullptr;
    const Response::ResponseCode code = attackAndResolve(bear);
    ASSERT_NE(bear, nullptr);
    EXPECT_FALSE(onTable(players[0], bear)) << "the step is refused, not run";
    EXPECT_FALSE(bear->getAttacking());
    EXPECT_EQ(game->getCombat().findAttack(players[0]->getPlayerId(), bear->getId()), nullptr);
    (void)code;
}
