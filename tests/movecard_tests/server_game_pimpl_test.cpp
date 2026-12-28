/** @file server_game_pimpl_test.cpp
 *  @brief Tests that Server_Game hides internal rules-engine headers/state behind RulesState PIMPL while preserving
 *         all public/accessor API behavior and undo symmetry.
 *  @ingroup Tests
 */

#include "game/server_game.h"

#if defined(SERVER_SBA_H) || defined(SERVER_TURN_HOOKS_H) || defined(SERVER_ENTER_COPY_H) ||                           \
    defined(SERVER_GAP_RECORDER_H)
constexpr bool kServerGameExposedInternalHeaders = true;
#else
constexpr bool kServerGameExposedInternalHeaders = false;
#endif

#include "game/game_config.h"
#include "game/server_card_effects.h"
#include "game/server_combat.h"
#include "game/server_enter_copy.h"
#include "game/server_gap_recorder.h"
#include "game/server_player.h"
#include "game/server_prompt.h"
#include "game/server_sba.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_set_designation.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_closed.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/utility/game_role_info.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{

class QuietRng : public RNG_Abstract
{
public:
    unsigned int rand(int min, int) override
    {
        return static_cast<unsigned int>(min);
    }
};

class QuietUserInterface : public Server_AbstractUserInterface
{
public:
    QuietUserInterface(Server *_server, const ServerInfo_User &_userInfo) : Server_AbstractUserInterface(_server)
    {
        setUserInfo(_userInfo);
    }
    int getLastCommandTime() const override
    {
        return 0;
    }
    bool addSaidMessageSize(int) override
    {
        return true;
    }
    void sendProtocolItem(const Response &) override
    {
    }
    void sendProtocolItem(const SessionEvent &) override
    {
    }
    void sendProtocolItem(const GameEventContainer &) override
    {
    }
    void sendProtocolItem(const RoomEvent &) override
    {
    }
};

class ServerGamePimplTest : public ::testing::Test
{
protected:
    QuietRng testRng;
    FakeServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[2];
    QuietUserInterface *uis[2] = {};
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};

    void SetUp() override
    {
        rng = &testRng;
        for (int i = 0; i < 2; ++i) {
            users[i].set_name(std::string(1, char('A' + i)));
            users[i].set_user_level(ServerInfo_User::IsRegistered);
            uis[i] = new QuietUserInterface(&server, users[i]);
        }
    }

    void TearDown() override
    {
        delete game;
        for (auto *ui : uis) {
            delete ui;
        }
        rng = nullptr;
    }

    void startGame()
    {
        GameConfig config{.creatorInfo = users[0],
                          .gameId = 1,
                          .description = QString(),
                          .password = QString(),
                          .maxPlayers = 2,
                          .gameTypes = QList<int>(),
                          .onlyBuddies = false,
                          .onlyRegistered = false,
                          .spectatorsAllowed = false,
                          .spectatorsNeedPassword = false,
                          .spectatorsCanTalk = false,
                          .spectatorsSeeEverything = false,
                          .startingLifeTotal = 40,
                          .shareDecklistsOnLoad = false,
                          .shufflePlayers = false,
                          .commanderRules = true,
                          .automateCardEffects = true};
        game = new Server_Game(config, &room);
        ResponseContainer rc(0);
        for (auto *ui : uis) {
            game->addPlayer(ui, rc, GameRoleInfo{}, false);
        }
        DeckList deck;
        for (int i = 0; i < 20; ++i) {
            deck.addCard("Forest", "main");
        }
        const std::string deckStr = deck.writeToString_Native().toStdString();
        const auto all = game->getPlayers();
        for (int i = 0; i < 2; ++i) {
            players[i] = qobject_cast<Server_Player *>(all.value(i));
            ASSERT_NE(players[i], nullptr);
            Command_DeckSelect cmd;
            cmd.set_deck(deckStr);
            GameEventStorage ges;
            ASSERT_EQ(players[i]->cmdDeckSelect(cmd, rc, ges), Response::RespOk);
            players[i]->setReadyStart(true);
        }
        QMetaObject::invokeMethod(game, "doStartGameIfReady", Qt::DirectConnection, Q_ARG(bool, false));
        ASSERT_TRUE(game->getGameStarted());
        keepAllOpeningHands(game);
    }
};

TEST_F(ServerGamePimplTest, InternalSubsystemHeadersDecoupledFromServerGameHeader)
{
    EXPECT_FALSE(kServerGameExposedInternalHeaders);
}

TEST_F(ServerGamePimplTest, ResolveHistoryDepthAndTurnHistoryUndoSymmetry)
{
    startGame();
    EXPECT_FALSE(game->hasResolveHistory());
    EXPECT_EQ(game->getResolveDepth(), 0);
    EXPECT_EQ(game->getResolvesRecorded(), 0);

    const auto snap0 = game->getTurnHistory();
    game->markCommandStart();
    EXPECT_EQ(game->getCommandResolveDepth(), 0);

    EXPECT_EQ(game->noteLandPlayed(0), 1);
    EXPECT_TRUE(game->turnHistoryChangedSince(snap0));

    ResolveRecord rec1;
    rec1.spellName = QStringLiteral("Test Spell");
    rec1.casterPlayerId = 0;
    game->pushResolveRecord(rec1);
    EXPECT_TRUE(game->hasResolveHistory());
    EXPECT_EQ(game->getResolveDepth(), 1);
    EXPECT_EQ(game->getResolvesRecorded(), 1);
    EXPECT_EQ(game->getCommandResolveDepth(), 1);
    EXPECT_EQ(game->lastResolveRecord().spellName, QStringLiteral("Test Spell"));

    game->addOffersToLastResolve({{0, 11}});
    ResolveUndoStep step;
    step.kind = ResolveUndoStep::Handler;
    game->addToResolve(1, {{0, 12}}, {step});
    EXPECT_EQ(game->lastResolveRecord().offeredTokens.size(), 2);
    EXPECT_EQ(game->lastResolveRecord().steps.size(), 1);

    game->popResolveRecord();
    EXPECT_FALSE(game->hasResolveHistory());
    EXPECT_EQ(game->getResolveDepth(), 0);
    EXPECT_EQ(game->getResolvesRecorded(), 1);
    EXPECT_EQ(game->getTurnHistory()->landPlays.value(0, 0), 0);

    game->clearResolveHistory();
    EXPECT_FALSE(game->hasResolveHistory());
}

TEST_F(ServerGamePimplTest, TurnHistoryRestoreAndEffectOffers)
{
    startGame();
    const int epoch = game->getTurnHistoryEpoch();
    const auto snap = game->getTurnHistory();
    game->notePlayerDamage(0, 3, true);
    game->noteDamagedBy({1, 0}, {2, 0});
    EXPECT_EQ(game->getTurnHistory()->damageTaken.value(0, 0), 3);
    EXPECT_EQ(game->getTurnHistory()->combatDamageTaken.value(0, 0), 3);

    // Mismatched epoch does not restore.
    game->restoreTurnHistory(snap, epoch + 1);
    EXPECT_EQ(game->getTurnHistory()->damageTaken.value(0, 0), 3);

    // Matching epoch restores snapshot.
    game->restoreTurnHistory(snap, epoch);
    EXPECT_EQ(game->getTurnHistory()->damageTaken.value(0, 0), 0);

    // #2513: an Effect's offers are counted under an epoch (the turn's, or the game-long one), and a count read
    // under another epoch is zero.
    game->addEffectOffer(QStringLiteral("eff:0"), epoch);
    EXPECT_EQ(game->effectOfferCount(QStringLiteral("eff:0"), epoch), 1);
    EXPECT_EQ(game->effectOfferCount(QStringLiteral("eff:0"), epoch + 1), 0);
    game->addEffectOffer(QStringLiteral("eff:0"), epoch);
    EXPECT_EQ(game->effectOfferCount(QStringLiteral("eff:0"), epoch), 2);
    game->removeEffectOffer(QStringLiteral("eff:0"), epoch + 1);
    EXPECT_EQ(game->effectOfferCount(QStringLiteral("eff:0"), epoch), 2) << "a removal under another epoch is ignored";
    game->removeEffectOffer(QStringLiteral("eff:0"), epoch);
    game->removeEffectOffer(QStringLiteral("eff:0"), epoch);
    EXPECT_EQ(game->effectOfferCount(QStringLiteral("eff:0"), epoch), 0);
    // A new epoch starts the count again.
    game->addEffectOffer(QStringLiteral("eff:0"), epoch + 1);
    EXPECT_EQ(game->effectOfferCount(QStringLiteral("eff:0"), epoch + 1), 1);
    EXPECT_EQ(game->effectOfferCount(QStringLiteral("eff:0"), epoch), 0);
}

TEST_F(ServerGamePimplTest, StackOrderPromptsAndSbaCombatAccessors)
{
    startGame();
    EXPECT_FALSE(game->stepsWaitOnPlayer());
    game->stackCardAdded(0, 101);
    game->stackCardAdded(1, 202);
    EXPECT_EQ(game->getStackOrder().size(), 2);
    EXPECT_EQ(game->globalStackIndexOf(0, 101), 0);
    EXPECT_EQ(game->globalStackIndexOf(1, 202), 1);
    EXPECT_TRUE(game->stepsWaitOnPlayer());

    game->setStackSlot(1, 202, 0);
    EXPECT_EQ(game->globalStackIndexOf(1, 202), 0);
    game->stackCardRemoved(1, 202);
    game->stackPurgePlayer(0);
    EXPECT_TRUE(game->getStackOrder().isEmpty());

    PendingResolve pending;
    pending.promptId = game->newPromptId();
    pending.casterId = 0;
    pending.responderId = 1;
    pending.cardId = 55;
    pending.cardName = QStringLiteral("Test Prompt");
    pending.deadline = game->promptDeadline();
    GameEventStorage ges;
    game->openPrompt(pending, ges);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->promptId, pending.promptId);
    EXPECT_TRUE(game->stepsWaitOnPlayer());
    game->cancelPromptFor(1, ges);
    EXPECT_EQ(game->getPendingResolve(), nullptr);

    EXPECT_FALSE(game->getCombat().isActive());
    game->getSbaState().ptUncertain.clear();
    (void)game->getEnterPrompts();
    (void)game->gapRecorder();
}

TEST_F(ServerGamePimplTest, ExtraTurnsPhasesSkipsAndDesignations)
{
    startGame();
    game->addExtraTurns(1, 2);
    EXPECT_EQ(game->getExtraTurnQueue(), (QList<int>{1, 1}));
    EXPECT_TRUE(game->removeExtraTurns(1, 1));
    EXPECT_EQ(game->getExtraTurnQueue(), (QList<int>{1}));
    EXPECT_FALSE(game->removeExtraTurns(1, 2));

    game->addTurnsToSkip(0, 2);
    EXPECT_EQ(game->getTurnsToSkip(0), 2);
    EXPECT_TRUE(game->removeTurnsToSkip(0, 1));
    EXPECT_EQ(game->getTurnsToSkip(0), 1);

    const int epId = game->addExtraPhase(3, 5, 8, -1, 1);
    EXPECT_EQ(game->getExtraPhaseQueueSize(), 1);
    EXPECT_FALSE(game->extraPhaseStarted(epId));
    EXPECT_TRUE(game->removeExtraPhase(epId));
    EXPECT_EQ(game->getExtraPhaseQueueSize(), 0);

    const int skipId = game->addPhaseSkip(0, 1, 1, Server_Game::PhaseSkipSpan::NextOne);
    EXPECT_EQ(game->getPhaseSkipCount(0), 1);
    EXPECT_TRUE(game->phaseSkipUnused(skipId));
    EXPECT_TRUE(game->removePhaseSkip(skipId));
    EXPECT_EQ(game->getPhaseSkipCount(0), 0);

    game->setPhaseStops(0, 0b101);
    EXPECT_EQ(game->getPhaseStops(0), 0b101u);

    GameEventStorage ges;
    game->setDesignationHolder(Command_SetDesignation::MONARCH, 0, ges);
    EXPECT_EQ(game->getDesignationHolder(Command_SetDesignation::MONARCH), 0);
    game->setCitysBlessing(1, true, ges);
    EXPECT_TRUE(game->hasCitysBlessing(1));
    EXPECT_TRUE(game->getCitysBlessingHolders().contains(1));
    game->clearAllCitysBlessing(ges);
    EXPECT_FALSE(game->hasCitysBlessing(1));
}

} // namespace
