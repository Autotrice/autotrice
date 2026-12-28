/** @file t8_4229_agent_search_shapes_test.cpp
 *  @brief #4229: Opposition Agent handles every search shape: tutors to the top of the library, searches that already
 *         exile their find, searches that give the card to another player, and searches that add counters.
 *  @ingroup Tests
 */

#include "opposition_agent_fixture.h"

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{

using namespace opposition_agent_test;

class AgentSearchShapesTest : public OppositionAgentTest
{
};

TEST_F(AgentSearchShapesTest, ATopOfLibraryTutorIsExiledAndTheAgentsControllerMayPlayIt)
{
    startGame();
    ASSERT_NE(place(a, "Opposition Agent", ZoneNames::TABLE), nullptr);
    Server_Card *bear = inLibrary(b, "Test Bear");
    ASSERT_NE(bear, nullptr);
    const int library = count(b, ZoneNames::DECK);
    ASSERT_EQ(castSpell(b, QStringLiteral("Test Top Tutor")), a->getPlayerId()) << reasons().toStdString();
    ASSERT_EQ(answer(a, optionFor(bear)), Response::RespOk) << reasons().toStdString();
    EXPECT_EQ(game->getPendingResolve(), nullptr) << reasons().toStdString();
    EXPECT_EQ(bear->getZone(), zone(b, ZoneNames::EXILE)) << reasons().toStdString();
    EXPECT_EQ(count(b, ZoneNames::DECK), library - 2) << "the spell and the found card left the library";
    EXPECT_TRUE(permitted(a).contains(bear->getId())) << "the Agent's controller may play it";
    EXPECT_FALSE(permitted(b).contains(bear->getId()));
}

TEST_F(AgentSearchShapesTest, ASearchThatAlreadyExilesGrantsTheAgentsControllerPermission)
{
    startGame();
    ASSERT_NE(place(a, "Opposition Agent", ZoneNames::TABLE), nullptr);
    Server_Card *bear = inLibrary(b, "Test Bear");
    ASSERT_NE(bear, nullptr);
    const int library = count(b, ZoneNames::DECK);
    ASSERT_EQ(castSpell(b, QStringLiteral("Test Exile Seek")), a->getPlayerId()) << reasons().toStdString();
    ASSERT_EQ(answer(a, optionFor(bear)), Response::RespOk) << reasons().toStdString();
    EXPECT_EQ(game->getPendingResolve(), nullptr) << reasons().toStdString();
    EXPECT_EQ(bear->getZone(), zone(b, ZoneNames::EXILE)) << reasons().toStdString();
    EXPECT_EQ(count(b, ZoneNames::DECK), library - 2);
    EXPECT_TRUE(permitted(a).contains(bear->getId())) << "the Agent's controller may play it";
    EXPECT_FALSE(permitted(b).contains(bear->getId()));
}

TEST_F(AgentSearchShapesTest, AFaceDownSearchIsExiledFaceUpAndPermittedToTheAgent)
{
    startGame();
    ASSERT_NE(place(a, "Opposition Agent", ZoneNames::TABLE), nullptr);
    Server_Card *bear = inLibrary(b, "Test Bear");
    ASSERT_NE(bear, nullptr);
    const int library = count(b, ZoneNames::DECK);
    ASSERT_EQ(castSpell(b, QStringLiteral("Test Face Down Seek")), a->getPlayerId()) << reasons().toStdString();
    ASSERT_EQ(answer(a, optionFor(bear)), Response::RespOk) << reasons().toStdString();
    EXPECT_EQ(game->getPendingResolve(), nullptr) << reasons().toStdString();
    EXPECT_EQ(bear->getZone(), zone(b, ZoneNames::EXILE)) << reasons().toStdString();
    EXPECT_FALSE(bear->getFaceDown()) << "the Agent exiles the found card face up";
    EXPECT_EQ(count(b, ZoneNames::DECK), library - 2);
    EXPECT_TRUE(permitted(a).contains(bear->getId())) << "the Agent's controller may play it";
    EXPECT_FALSE(permitted(b).contains(bear->getId()));
    EXPECT_TRUE(reasons().contains(QStringLiteral("found Test Bear")))
        << "the public search notice names the face-up card: " << reasons().toStdString();
}

TEST_F(AgentSearchShapesTest, ACardTakenByTheAgentIsNotRememberedByTheSearchersLaterLinks)
{
    startGame();
    ASSERT_NE(place(a, "Opposition Agent", ZoneNames::TABLE), nullptr);
    Server_Card *bear = inLibrary(b, "Test Bear");
    ASSERT_NE(bear, nullptr);
    ASSERT_EQ(castSpell(b, QStringLiteral("Test Remember Seek")), a->getPlayerId()) << reasons().toStdString();
    ASSERT_EQ(answer(a, optionFor(bear)), Response::RespOk) << reasons().toStdString();
    EXPECT_EQ(game->getPendingResolve(), nullptr) << reasons().toStdString();
    EXPECT_EQ(bear->getZone(), zone(b, ZoneNames::EXILE)) << reasons().toStdString();
    EXPECT_FALSE(bear->getFaceDown());
    EXPECT_TRUE(permitted(a).contains(bear->getId())) << "the Agent's controller may play it";
    EXPECT_FALSE(permitted(b).contains(bear->getId()))
        << "the searcher's own play permission no longer sees the card the Agent took";
}

TEST_F(AgentSearchShapesTest, ACardTakenByTheAgentIsNotReturnedByTheSearchersLaterLink)
{
    startGame();
    ASSERT_NE(place(a, "Opposition Agent", ZoneNames::TABLE), nullptr);
    Server_Card *bear = inLibrary(b, "Test Bear");
    ASSERT_NE(bear, nullptr);
    const int hand = count(b, ZoneNames::HAND);
    ASSERT_EQ(castSpell(b, QStringLiteral("Test Return Seek")), a->getPlayerId()) << reasons().toStdString();
    ASSERT_EQ(answer(a, optionFor(bear)), Response::RespOk) << reasons().toStdString();
    EXPECT_EQ(game->getPendingResolve(), nullptr) << reasons().toStdString();
    EXPECT_EQ(bear->getZone(), zone(b, ZoneNames::EXILE)) << reasons().toStdString();
    EXPECT_EQ(count(b, ZoneNames::HAND), hand) << "the searcher's later link did not put it into their hand";
    EXPECT_TRUE(permitted(a).contains(bear->getId())) << "the Agent's controller may play it";
    EXPECT_FALSE(permitted(b).contains(bear->getId()));
}

TEST_F(AgentSearchShapesTest, ACardGivenToAnotherPlayerIsExiledInItsOwnersZoneAndPermitted)
{
    startGame();
    ASSERT_NE(place(a, "Opposition Agent", ZoneNames::TABLE), nullptr);
    Server_Card *bear = inLibrary(b, "Test Bear");
    ASSERT_NE(bear, nullptr);
    Server_Card *spell = place(b, "Test Gift Seek", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(arrowToPlayer(b, spell, c), Response::RespOk) << reasons().toStdString();
    const int library = count(b, ZoneNames::DECK);
    const int otherExile = count(c, ZoneNames::EXILE);
    ASSERT_EQ(resolve(b, spell), Response::RespOk) << reasons().toStdString();
    ASSERT_NE(game->getPendingResolve(), nullptr) << reasons().toStdString();
    EXPECT_EQ(game->getPendingResolve()->responderId, a->getPlayerId());
    ASSERT_EQ(answer(a, optionFor(bear)), Response::RespOk) << reasons().toStdString();
    EXPECT_EQ(game->getPendingResolve(), nullptr) << reasons().toStdString();
    EXPECT_EQ(bear->getZone(), zone(b, ZoneNames::EXILE)) << reasons().toStdString();
    EXPECT_EQ(count(b, ZoneNames::DECK), library - 1) << "the found card left the library";
    EXPECT_EQ(count(c, ZoneNames::EXILE), otherExile) << "the other player did not receive it in exile";
    EXPECT_TRUE(permitted(a).contains(bear->getId())) << "the Agent's controller may play it";
    EXPECT_FALSE(permitted(b).contains(bear->getId()));
    EXPECT_FALSE(permitted(c).contains(bear->getId()));
}

TEST_F(AgentSearchShapesTest, ASearchWithCountersDropsThemWhenTheCardIsExiled)
{
    startGame();
    ASSERT_NE(place(a, "Opposition Agent", ZoneNames::TABLE), nullptr);
    Server_Card *bear = inLibrary(b, "Test Bear");
    ASSERT_NE(bear, nullptr);
    const int library = count(b, ZoneNames::DECK);
    ASSERT_EQ(castSpell(b, QStringLiteral("Test Counter Seek")), a->getPlayerId()) << reasons().toStdString();
    ASSERT_EQ(answer(a, optionFor(bear)), Response::RespOk) << reasons().toStdString();
    EXPECT_EQ(game->getPendingResolve(), nullptr) << reasons().toStdString();
    EXPECT_EQ(bear->getZone(), zone(b, ZoneNames::EXILE)) << reasons().toStdString();
    EXPECT_EQ(count(b, ZoneNames::DECK), library - 2) << "the spell and the found card left the library";
    EXPECT_FALSE(permitted(a).isEmpty()) << "the Agent's controller may play the exiled card";
    EXPECT_TRUE(permitted(a).contains(bear->getId()));
    EXPECT_FALSE(permitted(b).contains(bear->getId()));
}

} // namespace
