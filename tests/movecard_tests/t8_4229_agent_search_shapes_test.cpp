/** @file t8_4229_agent_search_shapes_test.cpp
 *  @brief #4229: Opposition Agent handles every search shape: tutors to the top of the library, searches that already
 *         exile their find, searches that give the card to another player, and searches that add counters.
 *  @ingroup Tests
 */

#include "opposition_agent_fixture.h"

// RNG_Abstract *rng is provided by movecard_rng.cpp (every grouped movecard test links it).

namespace
{

using namespace opposition_agent_test;

class AgentSearchShapesTest : public OppositionAgentTest
{
protected:
    static RecordingUserInterface *uiOf(Server_AbstractParticipant *participant)
    {
        return static_cast<RecordingUserInterface *>(participant->getUserInterface());
    }

    /// The card names @p viewer is shown in @p owner's zone right now, in order.
    static QStringList
    visibleNames(Server_AbstractParticipant *viewer, const Server_Player *owner, const char *zoneName)
    {
        ServerInfo_Zone info;
        zone(owner, zoneName)->getInfo(&info, viewer, false);
        QStringList names;
        for (const ServerInfo_Card &card : info.card_list()) {
            if (!card.name().empty()) {
                names << QString::fromStdString(card.name());
            }
        }
        return names;
    }

    /// The card names @p ownerId's @p zoneName holds in the state event @p state sent to one viewer.
    static QStringList stateZoneNames(const Event_GameStateChanged &state, int ownerId, const char *zoneName)
    {
        for (const ServerInfo_Player &player : state.player_list()) {
            if (player.properties().player_id() != ownerId) {
                continue;
            }
            for (const ServerInfo_Zone &z : player.zone_list()) {
                if (z.name() != zoneName) {
                    continue;
                }
                QStringList names;
                for (const ServerInfo_Card &card : z.card_list()) {
                    if (!card.name().empty()) {
                        names << QString::fromStdString(card.name());
                    }
                }
                return names;
            }
        }
        return {};
    }

    static bool promptHasOptionNamed(const ServerInfo_Prompt &prompt, const QString &name)
    {
        for (const ServerInfo_Prompt::Option &option : prompt.options()) {
            if (QString::fromStdString(option.label()).contains(name)) {
                return true;
            }
        }
        return false;
    }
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
    // Official Opposition Agent ruling: the cards found are exiled instead of being put where the spell or ability
    // says, and the spell's own effects can't see them in exile. Its ability does not say face down, so CR 406.3 keeps
    // the card face up and public: `ExileFaceDown$ True` on Hoarding Broodlord / Beseech the Mirror is the replaced
    // instruction, and their follow-up play/cast effects cannot find the card in exile.
    startGame(true);
    ASSERT_NE(place(a, "Opposition Agent", ZoneNames::TABLE), nullptr);
    Server_Card *bear = inLibrary(b, "Test Bear");
    ASSERT_NE(bear, nullptr);
    const int library = count(b, ZoneNames::DECK);
    ASSERT_EQ(castSpell(b, QStringLiteral("Test Face Down Seek")), a->getPlayerId()) << reasons().toStdString();
    ASSERT_EQ(answer(a, optionFor(bear)), Response::RespOk) << reasons().toStdString();
    EXPECT_EQ(game->getPendingResolve(), nullptr) << reasons().toStdString();
    EXPECT_EQ(bear->getZone(), zone(b, ZoneNames::EXILE)) << reasons().toStdString();
    EXPECT_FALSE(bear->getFaceDown()) << "the Agent exiles the found card face up (CR 406.3)";
    EXPECT_EQ(count(b, ZoneNames::DECK), library - 2);
    EXPECT_TRUE(permitted(a).contains(bear->getId())) << "the Agent's controller may play it";
    EXPECT_FALSE(permitted(b).contains(bear->getId()));
    EXPECT_FALSE(permitted(c).contains(bear->getId()));
    EXPECT_TRUE(visibleNames(a, b, ZoneNames::EXILE).contains(QStringLiteral("Test Bear")));
    EXPECT_TRUE(visibleNames(b, b, ZoneNames::EXILE).contains(QStringLiteral("Test Bear")));
    EXPECT_TRUE(visibleNames(c, b, ZoneNames::EXILE).contains(QStringLiteral("Test Bear")));
    EXPECT_TRUE(visibleNames(spectator, b, ZoneNames::EXILE).contains(QStringLiteral("Test Bear")));
    EXPECT_TRUE(reasons().contains(QStringLiteral("found Test Bear")))
        << "the public search notice names the face-up card: " << reasons().toStdString();
    EXPECT_TRUE(spectatorUi->reasons.contains(QStringLiteral("found Test Bear")))
        << "spectators also see the face-up card's public notice";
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

TEST_F(AgentSearchShapesTest, ASearchShowsTheLibraryToBothTheSearcherAndTheAgentsController)
{
    startGame(true);
    ASSERT_NE(place(a, "Opposition Agent", ZoneNames::TABLE), nullptr);
    ASSERT_NE(place(b, "Test Bear", ZoneNames::HAND), nullptr) << "a known card in the searcher's hand";
    Server_Card *bear = inLibrary(b, "Test Bear");
    ASSERT_NE(bear, nullptr);
    // A face-down exiled card of carol's that only the searcher may look at: CR 722.2 gives the controller bob's view.
    Server_Card *hidden = place(c, "Forest", ZoneNames::EXILE);
    ASSERT_NE(hidden, nullptr);
    hidden->setFaceDown(true);
    hidden->addMayLookFaceDown(b->getPlayerId());

    RecordingUserInterface *uiA = uiOf(a);
    RecordingUserInterface *uiB = uiOf(b);
    RecordingUserInterface *uiC = uiOf(c);
    const int bId = b->getPlayerId();
    const int cId = c->getPlayerId();
    const QStringList searcherHand = visibleNames(b, b, ZoneNames::HAND);
    ASSERT_FALSE(searcherHand.isEmpty());
    EXPECT_TRUE(visibleNames(a, b, ZoneNames::HAND).isEmpty());
    EXPECT_TRUE(visibleNames(c, b, ZoneNames::HAND).isEmpty());
    EXPECT_TRUE(visibleNames(spectator, b, ZoneNames::HAND).isEmpty());
    EXPECT_TRUE(visibleNames(b, c, ZoneNames::EXILE).contains(QStringLiteral("Forest")))
        << "bob may look at the face-down card all along";
    EXPECT_FALSE(visibleNames(a, c, ZoneNames::EXILE).contains(QStringLiteral("Forest")));

    ASSERT_EQ(castSpell(b, QStringLiteral("Test Seek")), a->getPlayerId()) << reasons().toStdString();
    const PendingResolve *pending = game->getPendingResolve();
    ASSERT_NE(pending, nullptr);
    EXPECT_EQ(pending->responderId, a->getPlayerId()) << "the Agent's controller answers the search";

    // The searcher sees their own library's choices and the controller sees the same prompt; the others and the
    // spectator get a stripped question.
    ASSERT_FALSE(uiB->prompts.isEmpty());
    ASSERT_FALSE(uiA->prompts.isEmpty());
    const ServerInfo_Prompt searcherPrompt = uiB->prompts.last();
    const ServerInfo_Prompt controllerPrompt = uiA->prompts.last();
    EXPECT_GT(searcherPrompt.options_size(), 0) << "the searching player still sees the cards in their library";
    EXPECT_TRUE(promptHasOptionNamed(searcherPrompt, QStringLiteral("Test Bear")));
    EXPECT_EQ(searcherPrompt.responder_player_id(), a->getPlayerId());
    EXPECT_GT(controllerPrompt.options_size(), 0);
    EXPECT_TRUE(promptHasOptionNamed(controllerPrompt, QStringLiteral("Test Bear")));
    ASSERT_FALSE(uiC->prompts.isEmpty());
    EXPECT_EQ(uiC->prompts.last().options_size(), 0) << "another player sees only the stripped prompt";
    ASSERT_FALSE(spectatorUi->prompts.isEmpty());
    EXPECT_EQ(spectatorUi->prompts.last().options_size(), 0) << "a spectator sees only the stripped prompt";

    // Seeker's hand and the face-down card bob may look at are visible to bob and to alice, not to carol/spectator.
    EXPECT_EQ(visibleNames(a, b, ZoneNames::HAND), searcherHand);
    EXPECT_EQ(visibleNames(b, b, ZoneNames::HAND), searcherHand);
    EXPECT_TRUE(visibleNames(c, b, ZoneNames::HAND).isEmpty());
    EXPECT_TRUE(visibleNames(spectator, b, ZoneNames::HAND).isEmpty());
    EXPECT_TRUE(visibleNames(a, c, ZoneNames::EXILE).contains(QStringLiteral("Forest")));
    EXPECT_TRUE(visibleNames(b, c, ZoneNames::EXILE).contains(QStringLiteral("Forest")));
    EXPECT_FALSE(visibleNames(c, c, ZoneNames::EXILE).contains(QStringLiteral("Forest")));
    EXPECT_FALSE(visibleNames(spectator, c, ZoneNames::EXILE).contains(QStringLiteral("Forest")));
    // The resynced game state carries the same view to the clients.
    ASSERT_FALSE(uiA->states.isEmpty());
    ASSERT_FALSE(uiB->states.isEmpty());
    ASSERT_FALSE(uiC->states.isEmpty());
    ASSERT_FALSE(spectatorUi->states.isEmpty());
    EXPECT_EQ(stateZoneNames(uiA->states.last(), bId, ZoneNames::HAND), searcherHand);
    EXPECT_EQ(stateZoneNames(uiB->states.last(), bId, ZoneNames::HAND), searcherHand);
    EXPECT_TRUE(stateZoneNames(uiC->states.last(), bId, ZoneNames::HAND).isEmpty());
    EXPECT_TRUE(stateZoneNames(spectatorUi->states.last(), bId, ZoneNames::HAND).isEmpty());
    EXPECT_TRUE(stateZoneNames(uiA->states.last(), cId, ZoneNames::EXILE).contains(QStringLiteral("Forest")));
    EXPECT_TRUE(stateZoneNames(uiB->states.last(), cId, ZoneNames::EXILE).contains(QStringLiteral("Forest")));
    EXPECT_FALSE(stateZoneNames(uiC->states.last(), cId, ZoneNames::EXILE).contains(QStringLiteral("Forest")));
    EXPECT_FALSE(stateZoneNames(spectatorUi->states.last(), cId, ZoneNames::EXILE).contains(QStringLiteral("Forest")));

    // The searcher is shown the choices but still makes no choice (CR 722.2): only the controller may answer.
    EXPECT_NE(answer(b, optionFor(bear)), Response::RespOk);
    ASSERT_EQ(game->getPendingResolve(), pending);
    ASSERT_EQ(answer(a, optionFor(bear)), Response::RespOk) << reasons().toStdString();
    EXPECT_EQ(game->getPendingResolve(), nullptr) << reasons().toStdString();

    // After the search the Agent's controller no longer gets the searcher's private view, while the exiled card stays
    // public and face up for every viewer.
    EXPECT_EQ(bear->getZone(), zone(b, ZoneNames::EXILE)) << reasons().toStdString();
    EXPECT_FALSE(bear->getFaceDown());
    EXPECT_TRUE(permitted(a).contains(bear->getId()));
    EXPECT_FALSE(permitted(b).contains(bear->getId()));
    EXPECT_FALSE(permitted(c).contains(bear->getId()));
    EXPECT_EQ(visibleNames(b, b, ZoneNames::HAND), searcherHand);
    EXPECT_TRUE(visibleNames(a, b, ZoneNames::HAND).isEmpty()) << "post-search visibility ends";
    EXPECT_TRUE(visibleNames(c, b, ZoneNames::HAND).isEmpty());
    EXPECT_TRUE(visibleNames(spectator, b, ZoneNames::HAND).isEmpty());
    EXPECT_FALSE(visibleNames(a, c, ZoneNames::EXILE).contains(QStringLiteral("Forest")))
        << "the face-down card bob may look at is no longer alice's to see";
    EXPECT_TRUE(visibleNames(b, c, ZoneNames::EXILE).contains(QStringLiteral("Forest")));
    EXPECT_FALSE(visibleNames(c, c, ZoneNames::EXILE).contains(QStringLiteral("Forest")));
    EXPECT_FALSE(visibleNames(spectator, c, ZoneNames::EXILE).contains(QStringLiteral("Forest")));
    for (Server_AbstractParticipant *viewer :
         {static_cast<Server_AbstractParticipant *>(a), static_cast<Server_AbstractParticipant *>(b),
          static_cast<Server_AbstractParticipant *>(c), spectator}) {
        EXPECT_TRUE(visibleNames(viewer, b, ZoneNames::EXILE).contains(QStringLiteral("Test Bear")))
            << "the face-up exiled card is public";
    }
    ASSERT_FALSE(uiA->states.isEmpty());
    EXPECT_TRUE(stateZoneNames(uiA->states.last(), bId, ZoneNames::HAND).isEmpty());
    EXPECT_EQ(stateZoneNames(uiB->states.last(), bId, ZoneNames::HAND), searcherHand);
    EXPECT_TRUE(stateZoneNames(uiC->states.last(), bId, ZoneNames::HAND).isEmpty());
    EXPECT_TRUE(stateZoneNames(spectatorUi->states.last(), bId, ZoneNames::HAND).isEmpty());
    EXPECT_FALSE(stateZoneNames(uiA->states.last(), cId, ZoneNames::EXILE).contains(QStringLiteral("Forest")));
    EXPECT_TRUE(stateZoneNames(uiB->states.last(), cId, ZoneNames::EXILE).contains(QStringLiteral("Forest")));
    EXPECT_FALSE(stateZoneNames(uiA->states.last(), bId, ZoneNames::EXILE).isEmpty())
        << "the state sent to the controller still carries the public exiled card";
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
