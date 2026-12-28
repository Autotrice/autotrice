/** @file mutators_test.cpp
 *  @brief Tests for the central mutators (tap, move, counters, damage, life): automation-off games automate
 *         nothing, and a mutator never starts an undo entry of its own.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_mutators.h"
#include "game/server_card_effects.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <memory>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_game_say.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>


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
    void sendProtocolItem(const GameEventContainer &) override
    {
    }
    void sendProtocolItem(const RoomEvent &) override
    {
    }
};

/// A server with a card script library, as Servatrice has when game/forge_cardsfolder is set.
class ScriptedServer : public FakeServer
{
public:
    rules::CardScriptLibrary library;
    const rules::CardScriptLibrary *getCardScriptLibrary() const override
    {
        return &library;
    }
};

const char *kScripts[][2] = {
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 5; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (int i = 0; i < 40; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class MutatorsTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[2];
    QuietUserInterface *uis[2] = {};
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};
    ResponseContainer rc{0};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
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

    void startGame(bool automate)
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
                          .commanderRules = false,
                          .automateCardEffects = automate};
        game = new Server_Game(config, &room);
        for (auto *ui : uis) {
            game->addPlayer(ui, rc, GameRoleInfo{}, false);
        }
        const auto all = game->getPlayers();
        for (int i = 0; i < 2; ++i) {
            players[i] = qobject_cast<Server_Player *>(all.value(i));
            ASSERT_NE(players[i], nullptr);
            Command_DeckSelect cmd;
            cmd.set_deck(makeDeck());
            GameEventStorage ges;
            ASSERT_EQ(players[i]->cmdDeckSelect(cmd, rc, ges), Response::RespOk);
            players[i]->setReadyStart(true);
        }
        QMetaObject::invokeMethod(game, "doStartGameIfReady", Qt::DirectConnection, Q_ARG(bool, false));
        ASSERT_TRUE(game->getGameStarted());
        keepAllOpeningHands(game);
    }

    Server_CardZone *zone(const char *name)
    {
        return players[0]->getZones().value(name, nullptr);
    }

    /// Puts the first card called @p name from the library onto player 0's battlefield (a plain move).
    Server_Card *putOnTable(const QString &name)
    {
        Server_CardZone *deck = zone(ZoneNames::DECK);
        for (int i = 0; i < deck->getCards().size(); ++i) {
            if (deck->getCards()[i]->getName() == name) {
                CardToMove cardMove;
                cardMove.set_card_id(i);
                GameEventStorage ges;
                const QList<Server_Card *> before = zone(ZoneNames::TABLE)->getCards();
                EXPECT_EQ(mutators::moveCard(players[0], ges, deck, {&cardMove}, zone(ZoneNames::TABLE), 0, 0),
                          Response::RespOk);
                for (Server_Card *card : zone(ZoneNames::TABLE)->getCards()) {
                    if (!before.contains(card)) {
                        return card;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static int noticeCount(const GameEventStorage &ges)
    {
        int count = 0;
        for (const auto *item : ges.getGameEventList()) {
            count += item->getGameEvent().HasExtension(Event_GameLogNotice::ext) ? 1 : 0;
        }
        return count;
    }
};

TEST_F(MutatorsTest, AutomationOffAutomatesNothing)
{
    startGame(false);
    Server_Card *bear = putOnTable(QStringLiteral("Test Bear"));
    ASSERT_NE(bear, nullptr);
    GameEventStorage ges;

    // A manual tap, untap, counter, damage, life change and move: each applies, none raises a trigger or notice.
    EXPECT_TRUE(mutators::setCardTapped(players[0], ges, bear, true, true));
    EXPECT_TRUE(bear->getTapped());
    EXPECT_TRUE(mutators::setCardTapped(players[0], ges, bear->getId(), false, true));
    EXPECT_FALSE(bear->getTapped());
    EXPECT_TRUE(mutators::setCardCounterByType(ges, players[0]->getPlayerId(), zone(ZoneNames::TABLE), bear,
                                               QStringLiteral("loyalty"), 3));
    EXPECT_EQ(mutators::setCardDamage(players[0], ges, bear->getId(), 2), Response::RespOk);
    EXPECT_EQ(bear->getDamage(), 2);
    const int life = players[0]->getLifeTotal();
    mutators::changeLife(players[0], ges, -5);
    EXPECT_EQ(players[0]->getLifeTotal(), life - 5);
    CardToMove cardMove;
    cardMove.set_card_id(bear->getId());
    EXPECT_EQ(mutators::moveCard(players[0], ges, zone(ZoneNames::TABLE), {&cardMove}, zone(ZoneNames::GRAVE), 0, 0),
              Response::RespOk);

    EXPECT_FALSE(game->stepsWaitOnPlayer()) << "no trigger event may be pending in a game with automation off";
    EXPECT_EQ(noticeCount(ges), 0);
}

TEST_F(MutatorsTest, AutomationOnRaisesTapTriggerOnlyOnRealChange)
{
    startGame(true);
    Server_Card *bear = putOnTable(QStringLiteral("Test Bear"));
    ASSERT_NE(bear, nullptr);
    game->clearTriggerEvents();
    GameEventStorage ges;

    EXPECT_TRUE(mutators::setCardTapped(players[0], ges, bear, true, false));
    EXPECT_FALSE(game->stepsWaitOnPlayer()) << "a caller that raises no trigger gets none";
    EXPECT_FALSE(mutators::setCardTapped(players[0], ges, bear, true, true)) << "already tapped: no change";
    EXPECT_FALSE(game->stepsWaitOnPlayer());
    EXPECT_TRUE(mutators::setCardTapped(players[0], ges, bear, false, true));
    EXPECT_TRUE(game->stepsWaitOnPlayer()) << "untapping raises the Untaps trigger";
}

TEST_F(MutatorsTest, MutatorsRecordIntoTheCallersStepNotTheirOwn)
{
    startGame(true);
    Server_Card *bear = putOnTable(QStringLiteral("Test Bear"));
    ASSERT_NE(bear, nullptr);
    GameEventStorage ges;
    const bool hadHistory = game->hasResolveHistory();

    QList<ResolveUndoStep> steps;
    mutators::changeLife(players[0], ges, -3, &steps);
    ASSERT_EQ(steps.size(), 1);
    EXPECT_EQ(steps.last().kind, ResolveUndoStep::Life);
    EXPECT_EQ(steps.last().lifeDelta, -3);
    EXPECT_EQ(steps.last().playerId, players[0]->getPlayerId());

    ResolveUndoStep tapStep;
    EXPECT_TRUE(mutators::setCardTapped(players[0], ges, bear, true, false, &tapStep));
    EXPECT_EQ(tapStep.cardId, bear->getId());
    EXPECT_FALSE(tapStep.tappedBefore);

    ResolveUndoStep damageStep;
    EXPECT_EQ(mutators::setCardDamage(players[0], ges, bear->getId(), 2, &damageStep), Response::RespOk);
    EXPECT_EQ(damageStep.delta, 2);

    EXPECT_EQ(game->hasResolveHistory(), hadHistory) << "a mutator never pushes an undo entry of its own";
}

} // namespace
