/** @file t8_809c_pending_restart_epilogue_test.cpp
 *  @brief A restart asked for during a command runs only in the epilogue, whatever is left on the stack or asked; it
 *         clears the undo history and runs once.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_card_effects.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_play_permissions.h"
#include "game/server_player.h"
#include "game/server_prompt.h"
#include "game/server_restart.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_closed.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{

class LowestRng : public RNG_Abstract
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
    void sendProtocolItem(const GameEventContainer &container) override
    {
        for (const GameEvent &event : container.event_list()) {
            if (event.HasExtension(Event_PromptClosed::ext)) {
                closedPrompts.append(static_cast<int>(event.GetExtension(Event_PromptClosed::ext).prompt_id()));
            }
        }
    }
    QList<int> closedPrompts;
    void sendProtocolItem(const RoomEvent &) override
    {
    }
};

class ScriptedServer : public FakeServer
{
public:
    rules::CardScriptLibrary library;
    const rules::CardScriptLibrary *getCardScriptLibrary() const override
    {
        return &library;
    }
};

constexpr int kPlayers = 4;

std::string makeDeck(int relics, bool commander = false)
{
    DeckList deck;
    if (commander) {
        deck.addCard("Chief", "side");
    }
    for (int i = 0; i < 30 - relics; ++i) {
        deck.addCard("Forest", "main");
    }
    for (int i = 0; i < relics; ++i) {
        deck.addCard("Relic", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class PendingRestartTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[4];
    QuietUserInterface *uis[4] = {};
    Server_Game *game = nullptr;
    Server_Player *players[4] = {};

    void SetUp() override
    {
        rng = &testRng;
        server.library.addScript("forest", "Name:Forest\nTypes:Basic Land Forest\n");
        server.library.addScript("relic", "Name:Relic\nManaCost:2\nTypes:Artifact\n"
                                          "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | "
                                          "ValidCard$ Card.Self | Execute$ TrigDraw | TriggerDescription$ Draw.\n"
                                          "SVar:TrigDraw:DB$ Draw | NumCards$ 1\n");
        for (int i = 0; i < kPlayers; ++i) {
            users[i].set_name(std::string(1, char('A' + i)));
            users[i].set_user_level(ServerInfo_User::IsRegistered);
            uis[i] = new QuietUserInterface(&server, users[i]);
        }
        GameConfig config{.creatorInfo = users[0],
                          .gameId = 1,
                          .description = QString(),
                          .password = QString(),
                          .maxPlayers = 4,
                          .gameTypes = QList<int>(),
                          .onlyBuddies = false,
                          .onlyRegistered = false,
                          .spectatorsAllowed = false,
                          .spectatorsNeedPassword = false,
                          .spectatorsCanTalk = false,
                          .spectatorsSeeEverything = false,
                          .startingLifeTotal = 20,
                          .shareDecklistsOnLoad = false,
                          .shufflePlayers = true,
                          .commanderRules = true,
                          .automateCardEffects = true};
        game = new Server_Game(config, &room);
        ResponseContainer rc(0);
        for (auto *ui : uis) {
            game->addPlayer(ui, rc, GameRoleInfo{}, false);
        }
        const auto all = game->getPlayers();
        for (int i = 0; i < kPlayers; ++i) {
            players[i] = qobject_cast<Server_Player *>(all.value(i));
            ASSERT_NE(players[i], nullptr);
            Command_DeckSelect cmd;
            cmd.set_deck(makeDeck(i == 1 ? 2 : 0, i == 3));
            GameEventStorage ges;
            ASSERT_EQ(players[i]->cmdDeckSelect(cmd, rc, ges), Response::RespOk);
            players[i]->setReadyStart(true);
        }
        QMetaObject::invokeMethod(game, "doStartGameIfReady", Qt::DirectConnection, Q_ARG(bool, false));
        ASSERT_TRUE(game->getGameStarted());
        keepAllOpeningHands(game);
    }

    void TearDown() override
    {
        delete game;
        for (auto *ui : uis) {
            delete ui;
        }
        rng = nullptr;
    }

    int count(Server_Player *player, const char *zoneName, const QString &name) const
    {
        int n = 0;
        Server_CardZone *z = player->getZones().value(zoneName, nullptr);
        for (const Server_Card *c : z ? z->getCards() : QList<Server_Card *>()) {
            n += c->getName() == name;
        }
        return n;
    }

    int cardsIn(Server_Player *player, const char *zoneName) const
    {
        Server_CardZone *z = player->getZones().value(zoneName, nullptr);
        return z ? z->getCards().size() : -1;
    }

    void putOnStack(Server_Player *player)
    {
        Server_CardZone *stack = player->getZones().value(ZoneNames::STACK);
        auto *card = new Server_Card(CardRef{QStringLiteral("Forest"), QString()}, 9999, 0, 0, stack);
        stack->insertCard(card, 0, 0);
    }

    void epilogue()
    {
        GameEventStorage ges;
        game->applyAdvisorySbas(ges);
        game->runPendingRestart(ges);
    }

    static void pushRecord(Server_Game *game)
    {
        ResolveRecord record;
        record.noSpell = true;
        record.spellName = QStringLiteral("Something");
        game->pushResolveRecord(record);
    }

    RestartRequest request(int activator) const
    {
        RestartRequest r;
        r.activatorId = activator;
        return r;
    }
};
} // namespace

TEST_F(PendingRestartTest, NothingHappensWithoutARequest)
{
    pushRecord(game);
    epilogue();
    EXPECT_TRUE(game->hasResolveHistory());
}

// CR 727.1: the game restarts right away; what is left on the stack never resolves.
TEST_F(PendingRestartTest, AnObjectLeftOnTheStackGoesWithTheOldGame)
{
    pushRecord(game);
    putOnStack(players[1]);
    game->requestRestart(request(2));

    epilogue();

    EXPECT_FALSE(game->hasPendingRestart());
    EXPECT_EQ(cardsIn(players[1], "stack"), 0);
    EXPECT_FALSE(game->hasResolveHistory());
    EXPECT_EQ(game->getActivePlayer(), 2);
    EXPECT_EQ(game->getTurnNumber(), 1);
}

// An open question neither holds the restart up nor is still there in the new game; the clients are told it is closed.
TEST_F(PendingRestartTest, AnOpenQuestionGoesWithTheOldGame)
{
    PendingResolve question;
    question.promptId = game->newPromptId();
    question.casterId = players[1]->getPlayerId();
    question.responderId = players[1]->getPlayerId();
    question.cardId = 55;
    question.cardName = QStringLiteral("Relic");
    question.deadline = game->promptDeadline();
    GameEventStorage ges;
    game->openPrompt(question, ges);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    game->requestRestart(request(2));

    epilogue();

    EXPECT_FALSE(game->hasPendingRestart());
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getActivePlayer(), 2);
    for (const auto *ui : uis) {
        EXPECT_EQ(ui->closedPrompts, QList<int>{question.promptId});
    }
}

// The same for a splice offer, which only its caster was told of.
TEST_F(PendingRestartTest, AnOpenSpliceOfferGoesWithTheOldGame)
{
    const int caster = players[1]->getPlayerId();
    PendingResolve offer;
    offer.casterId = caster;
    offer.responderId = caster;
    offer.cardId = 55;
    offer.cardName = QStringLiteral("Relic");
    offer.deadline = game->promptDeadline();
    GameEventStorage ges;
    game->openSpliceOffer(offer, ges);
    const PendingResolve *open = game->spliceOfferFor(caster, 55);
    ASSERT_NE(open, nullptr);
    const int offerId = open->promptId;
    game->requestRestart(request(2));

    epilogue();

    EXPECT_FALSE(game->hasPendingRestart());
    EXPECT_EQ(game->spliceOfferById(offerId), nullptr);
    EXPECT_EQ(uis[1]->closedPrompts, QList<int>{offerId});
    EXPECT_TRUE(uis[0]->closedPrompts.isEmpty());
}

TEST_F(PendingRestartTest, RestartRunsOnceAndRebuildsTheBoard)
{
    Server_Counter *life = players[1]->getCounters().value(0);
    ASSERT_NE(life, nullptr);
    const int startingLife = life->getCount();
    (void)life->setCount(3);
    game->requestRestart(request(0));

    epilogue();

    ASSERT_NE(players[1]->getCounters().value(0), nullptr);
    EXPECT_EQ(players[1]->getCounters().value(0)->getCount(), startingLife);
    EXPECT_EQ(game->getActivePlayer(), 0);

    (void)players[1]->getCounters().value(0)->setCount(3);
    epilogue();
    EXPECT_EQ(players[1]->getCounters().value(0)->getCount(), 3) << "a consumed request must not restart again";
}

TEST_F(PendingRestartTest, RestartClearsStackUndoAndLingeringState)
{
    pushRecord(game);
    ASSERT_TRUE(game->hasResolveHistory());
    game->requestRestart(request(3));

    epilogue();

    EXPECT_FALSE(game->hasResolveHistory());
    EXPECT_EQ(game->getStackOrder().size(), 0);
    for (auto *p : players) {
        EXPECT_EQ(cardsIn(p, "stack"), 0);
    }
    EXPECT_EQ(game->getActivePlayer(), 3);
}

TEST_F(PendingRestartTest, RequestKeepsItsKeptCardsUntilTheEpilogueRuns)
{
    RestartRequest r = request(0);
    r.keep.append(RestartKeep{1, CardRef{QStringLiteral("Relic"), QString()}});
    game->requestRestart(r);
    EXPECT_EQ(count(players[0], "table", "Relic"), 0);

    epilogue();

    EXPECT_EQ(count(players[0], "table", "Relic"), 1);
}

TEST_F(PendingRestartTest, AdvisorySbasNeverRestartInsideACommand)
{
    pushRecord(game);
    game->requestRestart(request(2));

    GameEventStorage ges;
    game->applyAdvisorySbas(ges);

    EXPECT_TRUE(game->hasPendingRestart()) << "the restart ran under the command's open undo scope";
    EXPECT_TRUE(game->hasResolveHistory());

    EXPECT_TRUE(game->runPendingRestart(ges));
    EXPECT_FALSE(game->hasPendingRestart());
    EXPECT_FALSE(game->hasResolveHistory());
    EXPECT_FALSE(game->runPendingRestart(ges)) << "a consumed request must not restart again";
}
