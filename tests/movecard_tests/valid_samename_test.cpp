/** @file valid_samename_test.cpp
 *  @brief ValidSelector: the sameName predicate through the CantBeCast cast flow
 *         Uses made-up scripts only.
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
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_active_phase.pb.h>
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
    {"twin", "Name:Test Twin\nManaCost:no cost\nTypes:Enchantment\n"
             "S:Mode$ CantBeCast | ValidCard$ Card.sameName\n"},
    {"other", "Name:Test Other\nManaCost:no cost\nTypes:Enchantment\n"
              "S:Mode$ CantBeCast | ValidCard$ Card.!sameName\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 30; ++i) {
        deck.addCard(i % 3 == 0 ? "Test Bear" : (i % 3 == 1 ? "Test Twin" : "Test Other"), "main");
    }
    return deck.writeToString_Native().toStdString();
}

class ValidSamenameTest : public movecard_test::MoveCardTestBase<3, QuietRng, QuietUserInterface, ScriptedServer>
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

    static Response::ResponseCode castAndPay(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        GameCommand phaseCmd;
        phaseCmd.MutableExtension(Command_SetActivePhase::ext)->set_phase(3);
        ResponseContainer rc(0);
        GameEventStorage phaseGes;
        EXPECT_EQ(player->processGameCommand(phaseCmd, rc, phaseGes), Response::RespOk);

        GameCommand moveCmd;
        auto *move = moveCmd.MutableExtension(Command_MoveCard::ext);
        move->set_start_player_id(player->getPlayerId());
        move->set_start_zone(ZoneNames::HAND);
        move->set_target_player_id(player->getPlayerId());
        move->set_target_zone(ZoneNames::STACK);
        move->set_x(0);
        move->set_y(0);
        move->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        GameEventStorage moveGes;
        EXPECT_EQ(player->processGameCommand(moveCmd, rc, moveGes), Response::RespOk);

        // With automateCardEffects the harness settles the cost itself, so no lands are needed (the test passes).
        Command_PayCost pay;
        pay.set_card_id(card->getId());
        return player->cmdPayCost(pay, rc, ges);
    }
};

TEST_F(ValidSamenameTest, CantBeCastBlocksOnlyCardsNamedLikeTheHost)
{
    startGame();
    ASSERT_NE(put(players[0], QStringLiteral("Test Twin")), nullptr);
    Server_Card *twinInHand = put(players[0], QStringLiteral("Test Twin"), ZoneNames::HAND);
    Server_Card *bearInHand = put(players[0], QStringLiteral("Test Bear"), ZoneNames::HAND);
    ASSERT_TRUE(twinInHand && bearInHand);

    GameEventStorage bear;
    EXPECT_EQ(castAndPay(players[0], bearInHand, bear), Response::RespOk); // a different name is unaffected
    GameEventStorage twin;
    EXPECT_EQ(castAndPay(players[0], twinInHand, twin), Response::RespContextError); // same name as the host
}

TEST_F(ValidSamenameTest, NegatedSameNameBlocksOnlyCardsNamedDifferently)
{
    startGame();
    ASSERT_NE(put(players[0], QStringLiteral("Test Other")), nullptr);
    Server_Card *otherInHand = put(players[0], QStringLiteral("Test Other"), ZoneNames::HAND);
    Server_Card *bearInHand = put(players[0], QStringLiteral("Test Bear"), ZoneNames::HAND);
    ASSERT_TRUE(otherInHand && bearInHand);

    GameEventStorage same;
    EXPECT_EQ(castAndPay(players[0], otherInHand, same), Response::RespOk); // same name as the host passes
    GameEventStorage bear;
    EXPECT_EQ(castAndPay(players[0], bearInHand, bear), Response::RespContextError); // a different name is blocked
}

} // namespace
