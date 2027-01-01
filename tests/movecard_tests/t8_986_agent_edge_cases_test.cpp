/** @file t8_986_agent_edge_cases_test.cpp
 *  @brief t8-986: Opposition Agent edge cases: two Agents, the Agent leaving while its controller's search prompt is
 *         open, the searcher conceding, undoing the search, and the moves the Agent leaves alone.
 *  @ingroup Tests
 */

#include "opposition_agent_fixture.h"

// RNG_Abstract *rng is provided by movecard_rng.cpp (every grouped movecard test links it).

namespace
{

using namespace opposition_agent_test;

class AgentEdgeCasesTest : public OppositionAgentTest
{
protected:
    QString nameOf(const Server_Player *player) const
    {
        return QString::fromStdString(player->getUserInfo()->name());
    }
};

TEST_F(AgentEdgeCasesTest, WithTwoAgentsTheLatestControlsTheSearchAndItsControllerPicksWhichLineApplies)
{
    startGame();
    ASSERT_NE(place(a, "Opposition Agent", ZoneNames::TABLE), nullptr);
    ASSERT_NE(place(c, "Opposition Agent", ZoneNames::TABLE), nullptr); // entered later
    ASSERT_NE(place(b, "Test Bear", ZoneNames::HAND), nullptr) << "a known card in the searcher's hand";
    Server_Card *bear = inLibrary(b, "Test Bear");
    ASSERT_NE(bear, nullptr);
    ASSERT_EQ(castSeek(b), c->getPlayerId()) << "the latest Agent's controller makes the searcher's choices";
    EXPECT_NE(answer(a, optionFor(bear)), Response::RespOk) << "the earlier Agent's controller is not asked";
    ASSERT_EQ(answer(c, optionFor(bear)), Response::RespOk) << reasons().toStdString();
    // Both Agents' lines apply, with different players getting the card: the player making the choices picks one.
    const PendingResolve *choice = game->getPendingResolve();
    ASSERT_NE(choice, nullptr) << reasons().toStdString();
    EXPECT_EQ(choice->responderId, c->getPlayerId());
    ASSERT_EQ(choice->spec.options.size(), 2);
    EXPECT_TRUE(game->controlsSearchOf(c, b->getPlayerId())) << "the two-Agent question keeps the search control";
    EXPECT_EQ(game->searchControlledBy(c), b->getPlayerId());
    EXPECT_FALSE(game->controlsSearchOf(a, b->getPlayerId()));
    const auto lastPromptOptions = [](const Server_Player *player) {
        const auto *ui = static_cast<const RecordingUserInterface *>(player->getUserInterface());
        return !ui || ui->prompts.isEmpty() ? -1 : ui->prompts.last().options_size();
    };
    EXPECT_EQ(lastPromptOptions(c), 2) << "the chooser sees both replacement choices";
    EXPECT_EQ(lastPromptOptions(b), 2) << "the searcher still sees the choices while the two-Agent question is open";
    EXPECT_EQ(lastPromptOptions(a), 0) << "the other Agent's controller gets the stripped question";
    ServerInfo_Zone searcherHand;
    zone(b, ZoneNames::HAND)->getInfo(&searcherHand, c, false);
    EXPECT_EQ(searcherHand.card_list_size(), 1) << "the chooser keeps the searcher's view during the move choice";
    ASSERT_EQ(answer(c, optionFor(nullptr, nameOf(c))), Response::RespOk) << reasons().toStdString();
    EXPECT_EQ(bear->getZone(), zone(b, ZoneNames::EXILE)) << reasons().toStdString();
    EXPECT_TRUE(permitted(c).contains(bear->getId()));
    EXPECT_FALSE(permitted(a).contains(bear->getId())) << "only the line that applied grants the card";
}

TEST_F(AgentEdgeCasesTest, TwoAgentsOfOnePlayerGiveOneResultAndNoQuestion)
{
    startGame();
    ASSERT_NE(place(a, "Opposition Agent", ZoneNames::TABLE), nullptr);
    ASSERT_NE(place(a, "Opposition Agent", ZoneNames::TABLE), nullptr);
    Server_Card *bear = findWithAgent(a, b, "Test Bear");
    ASSERT_NE(bear, nullptr);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(bear->getZone(), zone(b, ZoneNames::EXILE)) << reasons().toStdString();
    EXPECT_TRUE(permitted(a).contains(bear->getId()));
}

TEST_F(AgentEdgeCasesTest, AnAgentLeavingWhileItsControllersPromptIsOpenKeepsTheAnswererButNoLongerExiles)
{
    startGame();
    Server_Card *agent = place(a, "Opposition Agent", ZoneNames::TABLE);
    ASSERT_NE(agent, nullptr);
    Server_Card *bear = inLibrary(b, "Test Bear");
    ASSERT_NE(bear, nullptr);
    const int hand = count(b, ZoneNames::HAND);
    ASSERT_EQ(castSeek(b), a->getPlayerId());
    relocate(a, agent, ZoneNames::GRAVE); // the Agent leaves before the pick is made
    ASSERT_NE(game->getPendingResolve(), nullptr) << reasons().toStdString();
    EXPECT_EQ(game->getPendingResolve()->responderId, a->getPlayerId()) << "the open prompt keeps its answerer";
    EXPECT_NE(answer(b, optionFor(bear)), Response::RespOk);
    ASSERT_EQ(answer(a, optionFor(bear)), Response::RespOk) << reasons().toStdString();
    EXPECT_EQ(game->getPendingResolve(), nullptr) << reasons().toStdString();
    EXPECT_EQ(bear->getZone(), zone(b, ZoneNames::HAND)) << "the line is gone at the move: the card goes to hand";
    EXPECT_EQ(count(b, ZoneNames::HAND), hand + 1);
    EXPECT_FALSE(permitted(a).contains(bear->getId()));
}

TEST_F(AgentEdgeCasesTest, ASearcherWhoConcedesDuringThePromptLosesNothingToExile)
{
    startGame();
    ASSERT_NE(place(a, "Opposition Agent", ZoneNames::TABLE), nullptr);
    Server_Card *bear = inLibrary(b, "Test Bear");
    ASSERT_NE(bear, nullptr);
    ASSERT_EQ(castSeek(b), a->getPlayerId());
    const int exile = count(b, ZoneNames::EXILE);
    GameCommand concede;
    concede.MutableExtension(Command_Concede::ext);
    ASSERT_EQ(send(b, concede), Response::RespOk);
    // A conceded player's search ends (CR 800.4a): nothing is left to answer, and nothing of theirs is exiled.
    if (game->getPendingResolve()) {
        EXPECT_NE(answer(a, optionFor(bear)), Response::RespOk);
    }
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    if (zone(b, ZoneNames::EXILE)) { // a conceded player's zones may be gone
        EXPECT_EQ(count(b, ZoneNames::EXILE), exile);
    }
    EXPECT_TRUE(permitted(a).isEmpty());
}

TEST_F(AgentEdgeCasesTest, UndoingTheSearchRestoresTheLibraryTheExileAndThePermission)
{
    startGame();
    ASSERT_NE(place(a, "Opposition Agent", ZoneNames::TABLE), nullptr);
    ASSERT_NE(place(b, "Test Seek", ZoneNames::HAND), nullptr); // cast from the hand, so the library is only searched
    QList<int> libraryBefore;
    for (const Server_Card *card : zone(b, ZoneNames::DECK)->getCards()) {
        libraryBefore.append(card->getId());
    }
    const int exile = count(b, ZoneNames::EXILE);
    Server_Card *bear = inLibrary(b, "Test Bear");
    ASSERT_NE(bear, nullptr);
    const int bearId = bear->getId();
    ASSERT_EQ(castSeek(b), a->getPlayerId());
    ASSERT_EQ(answer(a, optionFor(bear)), Response::RespOk) << reasons().toStdString();
    ASSERT_EQ(bear->getZone(), zone(b, ZoneNames::EXILE));
    ASSERT_TRUE(permitted(a).contains(bear->getId()));

    GameCommand undo;
    undo.MutableExtension(Command_UndoResolve::ext);
    ASSERT_EQ(send(b, undo), Response::RespOk) << reasons().toStdString();
    EXPECT_EQ(count(b, ZoneNames::EXILE), exile);
    QList<int> libraryAfter;
    for (const Server_Card *card : zone(b, ZoneNames::DECK)->getCards()) {
        libraryAfter.append(card->getId());
    }
    EXPECT_EQ(libraryAfter, libraryBefore) << "the library is back in its order";
    EXPECT_FALSE(permitted(a).contains(bearId));
    EXPECT_TRUE(permitted(a).isEmpty());
}

TEST_F(AgentEdgeCasesTest, TheAgentControllersOwnSearchAndNonSearchLibraryMovesAreLeftAlone)
{
    startGame();
    ASSERT_NE(place(a, "Opposition Agent", ZoneNames::TABLE), nullptr);
    // The Agent's controller searching their own library: their own prompt, the card goes to their hand.
    Server_Card *own = inLibrary(a, "Test Bear");
    ASSERT_NE(own, nullptr);
    ASSERT_EQ(castSeek(a), a->getPlayerId());
    ASSERT_EQ(answer(a, optionFor(own)), Response::RespOk) << reasons().toStdString();
    EXPECT_EQ(own->getZone(), zone(a, ZoneNames::HAND));

    // An opponent drawing and milling: neither is a search, so nothing is exiled.
    const int exile = count(b, ZoneNames::EXILE);
    const int hand = count(b, ZoneNames::HAND);
    GameCommand draw;
    draw.MutableExtension(Command_DrawCards::ext)->set_number(1);
    ASSERT_EQ(send(b, draw), Response::RespOk);
    EXPECT_EQ(count(b, ZoneNames::HAND), hand + 1);
    const int grave = count(b, ZoneNames::GRAVE);
    Server_Card *mill = place(b, "Test Mill", ZoneNames::STACK);
    ASSERT_NE(mill, nullptr);
    ASSERT_EQ(resolve(b, mill), Response::RespOk) << reasons().toStdString();
    EXPECT_EQ(count(b, ZoneNames::GRAVE), grave + 3) << "two milled cards and the spell" << reasons().toStdString();
    EXPECT_EQ(count(b, ZoneNames::EXILE), exile);
    EXPECT_TRUE(permitted(a).isEmpty());
}

} // namespace
