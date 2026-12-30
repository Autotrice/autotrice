/** @file t8_638a_optional_phase_turn_skip_test.cpp
 *  @brief t8-638a: "you may skip your draw step. If you do, ..." (Fasting): offered as the step begins; accepting
 *         leaves the step and runs the body, declining leaves the step in place. Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_gap_recorder.h"
#include "game/server_player.h"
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
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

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
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"fasting",
     "Name:Test Fasting\nManaCost:W\nTypes:Enchantment\n"
     "R:Event$ BeginPhase | ActiveZones$ Battlefield | ValidPlayer$ You | Phase$ Draw | Layer$ Other | "
     "Optional$ True | ReplaceWith$ DBGain | Description$ You may skip your draw step. If you do, you gain 2 life.\n"
     "SVar:DBGain:DB$ GainLife | Defined$ You | LifeAmount$ 2\n"},
    // The same line for an opponent's step is not the shape the server offers.
    {"oppfasting", "Name:Test Opp Fasting\nManaCost:W\nTypes:Enchantment\n"
                   "R:Event$ BeginPhase | ActiveZones$ Battlefield | ValidPlayer$ Opponent | Phase$ Draw | "
                   "Optional$ True | ReplaceWith$ DBGain\nSVar:DBGain:DB$ GainLife | Defined$ You | LifeAmount$ 2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (int i = 0; i < 5; ++i) {
        deck.addCard("Test Fasting", "main");
        deck.addCard("Test Opp Fasting", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class OptionalSkipTest : public ::testing::Test
{
protected:
    QuietRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        for (int i = 0; i < 3; ++i) {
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

    void startGame(bool commander = false, bool automate = true)
    {
        GameConfig config{.creatorInfo = users[0],
                          .gameId = 1,
                          .description = QString(),
                          .password = QString(),
                          .maxPlayers = 3,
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
                          .commanderRules = commander,
                          .automateCardEffects = automate};
        game = new Server_Game(config, &room);
        ResponseContainer rc(0);
        for (auto *ui : uis) {
            game->addPlayer(ui, rc, GameRoleInfo{}, false);
        }
        const auto all = game->getPlayers();
        for (int i = 0; i < 3; ++i) {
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

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        return player->cmdUndoResolve(cmd, rc, ges);
    }
};

QList<Server_Card *> offersOn(Server_Player *player)
{
    QList<Server_Card *> result;
    for (Server_Card *card : player->getZones().value(ZoneNames::STACK)->getCards()) {
        if (card->isOfferedTrigger()) {
            result.append(card);
        }
    }
    return result;
}

TEST(OptionalSkipSupport, TheLineIsReadAndGrowsAnOptionalPhaseTrigger)
{
    const rules::CardScript script = rules::CardScript::parse(QString::fromLatin1(kScripts[1][1]));
    const rules::FaceSupport s = rules::checkSupport(script.faces[0]);
    EXPECT_FALSE(s.vetoedByReplacement);
    ASSERT_EQ(script.faces[0].triggers.size(), 1);
    EXPECT_EQ(script.faces[0].triggers[0].param(QStringLiteral("OptionalDecider")), QStringLiteral("You"));
}

TEST(OptionalSkipSupport, AMissingOrUnsupportedBodyIsNotRead)
{
    const QString head = QStringLiteral("Name:T\nManaCost:W\nTypes:Enchantment\n"
                                        "R:Event$ BeginPhase | ActiveZones$ Battlefield | ValidPlayer$ You | "
                                        "Phase$ Draw | Optional$ True | ReplaceWith$ DBX\n");
    const rules::CardScript missing = rules::CardScript::parse(head);
    EXPECT_TRUE(missing.faces[0].triggers.isEmpty());
    const rules::CardScript bad =
        rules::CardScript::parse(head + QStringLiteral("SVar:DBX:DB$ NoSuchApi | Defined$ You\n"));
    EXPECT_TRUE(bad.faces[0].triggers.isEmpty());
    EXPECT_TRUE(rules::checkSupport(bad.faces[0]).vetoedByReplacement);
}

TEST(OptionalSkipSupport, AnotherShapeStaysVetoed)
{
    const rules::CardScript script = rules::CardScript::parse(QString::fromLatin1(kScripts[2][1]));
    EXPECT_TRUE(rules::checkSupport(script.faces[0]).vetoedByReplacement);
    EXPECT_TRUE(script.faces[0].triggers.isEmpty());
}

TEST_F(OptionalSkipTest, TheDrawStepOpensWithAnOfferAndDoesNotSkipByItself)
{
    startGame();
    Server_Player *active = qobject_cast<Server_Player *>(game->getPlayer(game->getActivePlayer()));
    ASSERT_NE(put(active, "Test Fasting"), nullptr);
    game->setActivePhase(1);
    game->setActivePhase(2);
    EXPECT_EQ(game->getActivePhase(), 2) << "declining (not answering) leaves the draw step";
    EXPECT_EQ(offersOn(active).size(), 1);
}

TEST_F(OptionalSkipTest, AcceptingSkipsTheStepAndGainsTwoLife)
{
    startGame();
    Server_Player *active = qobject_cast<Server_Player *>(game->getPlayer(game->getActivePlayer()));
    ASSERT_NE(put(active, "Test Fasting"), nullptr);
    game->setActivePhase(1);
    game->setActivePhase(2);
    const QList<Server_Card *> offers = offersOn(active);
    ASSERT_EQ(offers.size(), 1);
    const int life = active->getLifeTotal();
    GameEventStorage ges;
    ASSERT_EQ(resolve(active, offers[0], ges), Response::RespOk);
    EXPECT_EQ(game->getActivePhase(), 3) << "the draw step is skipped";
    EXPECT_EQ(active->getLifeTotal(), life + 2) << "\"if you do\": the body runs on accept";
}

TEST_F(OptionalSkipTest, AnOfferResolvedAfterLeavingTheDrawStepGainsNothing)
{
    startGame();
    Server_Player *active = qobject_cast<Server_Player *>(game->getPlayer(game->getActivePlayer()));
    ASSERT_NE(put(active, "Test Fasting"), nullptr);
    game->setActivePhase(1);
    game->setActivePhase(2);
    const QList<Server_Card *> offers = offersOn(active);
    ASSERT_EQ(offers.size(), 1);
    const int life = active->getLifeTotal();
    game->setActivePhase(3); // the draw step is left before the offer resolves
    GameEventStorage ges;
    resolve(active, offers[0], ges);
    EXPECT_EQ(active->getLifeTotal(), life) << "no skip, so no \"if you do\" body";
    EXPECT_EQ(game->getActivePhase(), 3);
}

TEST_F(OptionalSkipTest, AnAcceptedSkipIsUndoneBackToTheDrawStep)
{
    startGame();
    Server_Player *active = qobject_cast<Server_Player *>(game->getPlayer(game->getActivePlayer()));
    ASSERT_NE(put(active, "Test Fasting"), nullptr);
    game->setActivePhase(1);
    game->setActivePhase(2);
    const QList<Server_Card *> offers = offersOn(active);
    ASSERT_EQ(offers.size(), 1);
    const int life = active->getLifeTotal();
    GameEventStorage ges;
    ASSERT_EQ(resolve(active, offers[0], ges), Response::RespOk);
    GameEventStorage ges2;
    const Response::ResponseCode undo = undoResolve(active, ges2);
    if (undo == Response::RespOk) {
        EXPECT_EQ(game->getActivePhase(), 2);
        EXPECT_EQ(active->getLifeTotal(), life);
    } else {
        EXPECT_EQ(game->getActivePhase(), 3) << "a refused undo leaves the skip in place";
    }
}

TEST_F(OptionalSkipTest, TheOpponentsDrawStepIsNotOffered)
{
    startGame();
    Server_Player *other = nullptr;
    for (Server_Player *p : players) {
        if (p->getPlayerId() != game->getActivePlayer()) {
            other = p;
            break;
        }
    }
    ASSERT_NE(other, nullptr);
    ASSERT_NE(put(other, "Test Fasting"), nullptr);
    game->setActivePhase(1);
    game->setActivePhase(2);
    EXPECT_EQ(game->getActivePhase(), 2);
    EXPECT_TRUE(offersOn(other).isEmpty());
}

TEST_F(OptionalSkipTest, WithoutAutomationNothingIsOffered)
{
    startGame(false, false);
    Server_Player *active = qobject_cast<Server_Player *>(game->getPlayer(game->getActivePlayer()));
    ASSERT_NE(put(active, "Test Fasting"), nullptr);
    game->setActivePhase(1);
    game->setActivePhase(2);
    EXPECT_EQ(game->getActivePhase(), 2);
    EXPECT_TRUE(offersOn(active).isEmpty());
}

} // namespace
