/** @file eot_buff_helpers_test.cpp
 *  @brief effecthandlers::addEotBuffsWithUndo / addEndStepDutyWithUndo: the buff or duty is added, the step records
 *         exactly it, undoing the step takes it away again, and a permanent never gets a second duty.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/effects/resolve_arms.h"
#include "game/server_buff_store.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "movecard_test_fixture.h"
#include "server_response_containers.h"
#include "server_test_helpers.h"

#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/token_effect.h>
#include <libcockatrice/utility/zone_names.h>

namespace
{

using movecard_test::LowestRng;
using movecard_test::QuietUserInterface;
using movecard_test::ScriptedServer;

std::string makeDeck()
{
    DeckList deck;
    deck.addCard("Grizzly Test", "main");
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Island", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class EotBuffHelpersTest : public movecard_test::MoveCardTestBase<2, LowestRng, QuietUserInterface, ScriptedServer>
{
protected:
    void SetUp() override
    {
        server.library.addScript("bear", "Name:Grizzly Test\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n");
        MoveCardTestBase::SetUp();
        startSeatedGame({.deck = makeDeck(), .automate = true});
        Server_Player *player = players[0];
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *table = player->getZones().value(ZoneNames::TABLE);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == QLatin1String("Grizzly Test")) {
                CardToMove move;
                move.set_card_id(i);
                GameEventStorage ges;
                ASSERT_EQ(player->moveCard(ges, deck, {&move}, table, 0, 0), Response::RespOk);
                bear = table->getCards().last();
                return;
            }
        }
        FAIL() << "no bear";
    }

    EndOfTurnBuff powerBuff() const
    {
        EndOfTurnBuff buff;
        buff.targetPlayerId = players[0]->getPlayerId();
        buff.targetCardId = bear->getId();
        buff.targetCard = bear;
        buff.sourceName = QStringLiteral("Test");
        buff.addPower = 2;
        return buff;
    }

    EndStepDuty duty() const
    {
        EndStepDuty d;
        d.playerId = players[0]->getPlayerId();
        d.cardId = bear->getId();
        d.setCard(bear);
        d.action = static_cast<int>(rules::TokenEffect::EndStep::Sacrifice);
        d.source = QStringLiteral("Test");
        return d;
    }

    void undo(const ResolveUndoStep &step)
    {
        GameEventStorage ges;
        resolvearms::undoPumpStep(game, step, ges);
    }

    Server_Card *bear = nullptr;
};

} // namespace

TEST_F(EotBuffHelpersTest, BuffIsAddedRecordedAndUndone)
{
    QList<ResolveUndoStep> steps;
    ResolveUndoStep &step = effecthandlers::addEotBuffsWithUndo(game, {powerBuff()}, steps);
    ASSERT_EQ(game->buffs().getEotBuffs().size(), 1);
    EXPECT_EQ(game->buffs().getEotBuffs().first().addPower, 2);
    ASSERT_EQ(steps.size(), 1);
    EXPECT_EQ(step.kind, ResolveUndoStep::EotBuff);
    EXPECT_EQ(step.playerId, players[0]->getPlayerId());
    EXPECT_EQ(step.cardId, bear->getId());
    ASSERT_EQ(step.addedBuffs.size(), 1);
    undo(steps.first());
    EXPECT_TRUE(game->buffs().getEotBuffs().isEmpty());
}

TEST_F(EotBuffHelpersTest, HandlerKindKeepsItsFamily)
{
    QList<ResolveUndoStep> steps;
    effecthandlers::addBuffsWithUndo(game, {powerBuff()}, QStringLiteral("Fam"), steps);
    ASSERT_EQ(steps.size(), 1);
    EXPECT_EQ(steps.first().kind, ResolveUndoStep::Handler);
    EXPECT_EQ(steps.first().handler, QStringLiteral("Fam"));
    EXPECT_EQ(steps.first().addedBuffs.size(), 1);
}

TEST_F(EotBuffHelpersTest, DutyIsAddedOnceEvenWhenCalledTwice)
{
    QList<ResolveUndoStep> steps;
    EXPECT_TRUE(effecthandlers::addEndStepDutyWithUndo(game, duty(), steps));
    EXPECT_FALSE(effecthandlers::addEndStepDutyWithUndo(game, duty(), steps));
    EXPECT_EQ(game->getEndStepDuties().size(), 1);
    EXPECT_EQ(steps.size(), 1); // the second call records no step
    EXPECT_TRUE(effecthandlers::hasEndStepDuty(game, players[0]->getPlayerId(), bear->getId()));
    EXPECT_TRUE(effecthandlers::hasEndStepDuty(game, players[0]->getPlayerId(), bear->getId(), QStringLiteral("Test")));
    EXPECT_FALSE(
        effecthandlers::hasEndStepDuty(game, players[0]->getPlayerId(), bear->getId(), QStringLiteral("Other")));
}

TEST_F(EotBuffHelpersTest, UndoRemovesTheDuty)
{
    QList<ResolveUndoStep> steps;
    ASSERT_TRUE(effecthandlers::addEndStepDutyWithUndo(game, duty(), steps));
    ASSERT_EQ(steps.size(), 1);
    EXPECT_EQ(steps.first().kind, ResolveUndoStep::EotBuff);
    undo(steps.first());
    EXPECT_TRUE(game->getEndStepDuties().isEmpty());
}
