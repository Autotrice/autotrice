/** @file t8_985_agent_mayplay_grant_test.cpp
 *  @brief t8-985: Opposition Agent end to end. An opponent's search is answered by the Agent's controller, the found
 *         card is exiled instead, and the Agent's controller (not its owner) may play it with mana of any color for as
 *         long as it stays exiled.
 *  @ingroup Tests
 */

#include "opposition_agent_fixture.h"

#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (every grouped movecard test links it).

namespace
{

using namespace opposition_agent_test;

TEST(AgentMayPlaySupport, TheCardIsSupported)
{
    const rules::CardScript script = rules::CardScript::parse(QString::fromLatin1(kAgentScript));
    ASSERT_FALSE(script.faces.isEmpty());
    const rules::FaceSupport support = rules::checkSupport(script.faces.first());
    EXPECT_TRUE(support.vetoReasons.isEmpty()) << support.vetoReasons.join(QLatin1Char(',')).toStdString();
}

class AgentMayPlayGrantTest : public OppositionAgentTest
{
};

TEST_F(AgentMayPlayGrantTest, AFoundLandIsExiledAndTheAgentsControllerMayPlayIt)
{
    startGame();
    ASSERT_NE(place(a, "Opposition Agent", ZoneNames::TABLE), nullptr);
    ASSERT_NE(place(b, "Test Seek", ZoneNames::HAND), nullptr); // cast from the hand below
    const int hand = count(b, ZoneNames::HAND);
    const int library = count(b, ZoneNames::DECK);
    Server_Card *forest = findWithAgent(a, b, "Forest");
    ASSERT_NE(forest, nullptr);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(forest->getZone(), zone(b, ZoneNames::EXILE)) << reasons().toStdString();
    EXPECT_EQ(count(b, ZoneNames::HAND), hand - 1) << "only the spell left the hand: nothing went into it";
    EXPECT_EQ(count(b, ZoneNames::DECK), library - 1);
    EXPECT_TRUE(permitted(a).contains(forest->getId())) << "the Agent's controller may play it";
    EXPECT_FALSE(permitted(b).contains(forest->getId())) << "its owner may not";
    EXPECT_FALSE(permitted(c).contains(forest->getId()));

    ASSERT_EQ(move(a, b, ZoneNames::EXILE, forest, a, ZoneNames::TABLE), Response::RespOk);
    EXPECT_EQ(forest->getZone(), zone(a, ZoneNames::TABLE)) << "played as the Agent's controller's land";
    EXPECT_FALSE(permitted(a).contains(forest->getId()));
}

TEST_F(AgentMayPlayGrantTest, AFoundSpellIsCastWithManaOfAnotherColor)
{
    startGame();
    ASSERT_NE(place(a, "Opposition Agent", ZoneNames::TABLE), nullptr);
    Server_Card *bear = findWithAgent(a, b, "Test Bear");
    ASSERT_NE(bear, nullptr);
    ASSERT_EQ(bear->getZone(), zone(b, ZoneNames::EXILE)) << reasons().toStdString();
    ASSERT_TRUE(permitted(a).contains(bear->getId()));

    ASSERT_EQ(move(a, b, ZoneNames::EXILE, bear, a, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(bear->getZone(), zone(a, ZoneNames::STACK));
    Server_Counter *blue = counter(a, "u");
    ASSERT_NE(blue, nullptr);
    blue->setCount(1); // MayPlayIgnoreColor$: blue mana pays the bear's green
    ASSERT_EQ(pay(a, bear), Response::RespOk) << reasons().toStdString();
    EXPECT_EQ(blue->getCount(), 0) << reasons().toStdString();
}

TEST_F(AgentMayPlayGrantTest, TheOwnerCannotPlayTheExiledCard)
{
    startGame();
    ASSERT_NE(place(a, "Opposition Agent", ZoneNames::TABLE), nullptr);
    Server_Card *bear = findWithAgent(a, b, "Test Bear");
    ASSERT_NE(bear, nullptr);
    ASSERT_EQ(bear->getZone(), zone(b, ZoneNames::EXILE));
    EXPECT_FALSE(permitted(b).contains(bear->getId()));
    // A third player has no permission either: moving it onto their stack is refused.
    EXPECT_NE(move(c, b, ZoneNames::EXILE, bear, c, ZoneNames::STACK), Response::RespOk);
    EXPECT_EQ(bear->getZone(), zone(b, ZoneNames::EXILE));
}

TEST_F(AgentMayPlayGrantTest, ThePermissionEndsWhenTheCardLeavesExile)
{
    startGame();
    ASSERT_NE(place(a, "Opposition Agent", ZoneNames::TABLE), nullptr);
    Server_Card *bear = findWithAgent(a, b, "Test Bear");
    ASSERT_NE(bear, nullptr);
    ASSERT_EQ(bear->getZone(), zone(b, ZoneNames::EXILE));
    ASSERT_TRUE(permitted(a).contains(bear->getId()));
    relocate(b, bear, ZoneNames::GRAVE);
    EXPECT_FALSE(permitted(a).contains(bear->getId()));
    relocate(b, bear, ZoneNames::EXILE);
    EXPECT_FALSE(permitted(a).contains(bear->getId())) << "back in exile it is a new object (CR 400.7)";
}

} // namespace
