/** @file tap_untap_all_test.cpp
 *  @brief Tests for TapAll and UntapAll (MASS-S2): untargeted ValidCards$ tap and untap, the support check,
 *         unknown-type refusal, face-down permanents, the 200 card cap and undo. Scripts are made-up cards.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>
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
    {"tapall", "Name:Test Tap All\nManaCost:2 U\nTypes:Sorcery\nA:SP$ TapAll | ValidCards$ Creature\n"},
    {"untapall", "Name:Test Untap All\nManaCost:2 U\nTypes:Sorcery\nA:SP$ UntapAll | ValidCards$ Land.YouCtrl\n"},
    {"tapmine", "Name:Test Tap Mine\nManaCost:2 U\nTypes:Sorcery\nA:SP$ TapAll | ValidCards$ Creature.OppCtrl\n"},
    {"mire", "Name:Test Mire\nManaCost:2\nTypes:Enchantment\nR:Event$ Untap | ActiveZones$ Battlefield | ValidCard$ "
             "Land | Layer$ CantHappen\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Tap All", "Test Untap All", "Test Tap Mine", "Test Mire", "Mystery Card"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 260; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class TapUntapAllTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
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

    void startGame()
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
                          .commanderRules = false,
                          .automateCardEffects = true};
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
    }

    /// Moves the first card called @p name from the library to @p zone.
    static Server_Card *put(Server_Player *player, const QString &name, const char *zone)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *to = player->getZones().value(zone);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, to, 0, 0), Response::RespOk);
                return to->getCards().last();
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static int tappedCount(Server_Player *player)
    {
        int n = 0;
        for (const Server_Card *card : player->getZones().value(ZoneNames::TABLE)->getCards()) {
            n += card->getTapped() ? 1 : 0;
        }
        return n;
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }
};

TEST_F(TapUntapAllTest, SupportCheck)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("SP$ TapAll | ValidCards$ Creature.OppCtrl")), QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("SP$ UntapAll | ValidCards$ Land.YouCtrl")), QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("SP$ TapAll")),
              QStringList{QStringLiteral("valid:TapAll.nothing-valid")});
    // W20: "all <valid> target player controls" is supported; a card target is not.
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("SP$ TapAll | ValidCards$ Creature | ValidTgts$ Player")),
              QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ TapAll | ValidCards$ Land | ValidTgts$ Opponent")),
              QStringList{});
    EXPECT_FALSE(
        checkAbilityLink(ScriptAbility::parse("SP$ TapAll | ValidCards$ Creature | ValidTgts$ Creature.attacking"))
            .isEmpty());
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse(
                  "SP$ PumpAll | ValidTgts$ Player | ValidCards$ Creature | NumAtt$ +1 | NumDef$ +1")),
              QStringList{});
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse(
                                      "SP$ PumpAll | ValidTgts$ Creature | ValidCards$ Creature | NumAtt$ +1"))
                     .isEmpty());
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse(
                  "DB$ PutCounterAll | ValidTgts$ Player | ValidCards$ Creature | CounterType$ P1P1 | CounterNum$ 1")),
              QStringList{});
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("DB$ PutCounterAll | ValidTgts$ Creature | ValidCards$ "
                                                       "Creature | CounterType$ P1P1 | CounterNum$ 1"))
                     .isEmpty());
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("SP$ UntapAll | ValidCards$ Creature | Bogus$ 1")).isEmpty());
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("SP$ TapAll | ValidCards$ Creature.Paired")).isEmpty());
    EXPECT_NE(EffectHandlerRegistry::instance().find(QStringLiteral("TapAll")), nullptr);
    EXPECT_NE(EffectHandlerRegistry::instance().find(QStringLiteral("UntapAll")), nullptr);
}

TEST_F(TapUntapAllTest, TapAllTapsMatchingPermanentsOfEveryPlayerAndUndoes)
{
    startGame();
    put(players[0], "Test Bear", ZoneNames::TABLE);
    put(players[1], "Test Bear", ZoneNames::TABLE);
    put(players[1], "Test Bear", ZoneNames::TABLE)->setTapped(true); // already tapped: not in the undo
    put(players[2], "Forest", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Tap All", ZoneNames::STACK);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    EXPECT_EQ(tappedCount(players[0]), 1);
    EXPECT_EQ(tappedCount(players[1]), 2);
    EXPECT_EQ(tappedCount(players[2]), 0); // a land is not a creature

    // Untapping one by hand makes undo refuse: the board moved on.
    Server_Card *first = players[0]->getZones().value(ZoneNames::TABLE)->getCards().first();
    first->setTapped(false);
    EXPECT_EQ(undoResolve(players[0]), Response::RespContextError);
    first->setTapped(true);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(tappedCount(players[0]), 0);
    EXPECT_EQ(tappedCount(players[1]), 1); // the one that was tapped before stays tapped
}

TEST_F(TapUntapAllTest, SelectorRelativeToTheCaster)
{
    startGame();
    put(players[0], "Test Bear", ZoneNames::TABLE);
    put(players[1], "Test Bear", ZoneNames::TABLE);
    put(players[2], "Test Bear", ZoneNames::TABLE);
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Tap Mine", ZoneNames::STACK)), Response::RespOk);
    EXPECT_EQ(tappedCount(players[0]), 0);
    EXPECT_EQ(tappedCount(players[1]), 1);
    EXPECT_EQ(tappedCount(players[2]), 1);
}

TEST_F(TapUntapAllTest, UntapAllUntapsOnlyTheCastersLands)
{
    startGame();
    for (int i = 0; i < 3; ++i) {
        put(players[i], "Forest", ZoneNames::TABLE)->setTapped(true);
    }
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Untap All", ZoneNames::STACK)), Response::RespOk);
    EXPECT_EQ(tappedCount(players[0]), 0);
    EXPECT_EQ(tappedCount(players[1]), 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(tappedCount(players[0]), 1);
}

TEST_F(TapUntapAllTest, UntapAllLeavesPermanentsHeldByABareCantHappenLineTapped)
{
    startGame();
    put(players[1], "Test Mire", ZoneNames::TABLE);
    put(players[0], "Forest", ZoneNames::TABLE)->setTapped(true);
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Untap All", ZoneNames::STACK)), Response::RespOk);
    EXPECT_EQ(tappedCount(players[0]), 1);
}

TEST_F(TapUntapAllTest, APhasedOutHolderDoesNotBlockUntapAll)
{
    startGame();
    put(players[1], "Test Mire", ZoneNames::TABLE)->setPhasedOut(true);
    put(players[0], "Forest", ZoneNames::TABLE)->setTapped(true);
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Untap All", ZoneNames::STACK)), Response::RespOk);
    EXPECT_EQ(tappedCount(players[0]), 0);
}

TEST_F(TapUntapAllTest, FaceDownPermanentsNeverMatch)
{
    startGame();
    put(players[1], "Test Bear", ZoneNames::TABLE)->setFaceDown(true);
    put(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Tap All", ZoneNames::STACK)), Response::RespOk);
    EXPECT_EQ(tappedCount(players[1]), 1);
}

TEST_F(TapUntapAllTest, AnUnknownTypeRefusesAndChangesNothing)
{
    startGame();
    put(players[1], "Test Bear", ZoneNames::TABLE);
    put(players[2], "Mystery Card", ZoneNames::TABLE); // no script: its types are unknown
    EXPECT_EQ(resolve(players[0], put(players[0], "Test Tap All", ZoneNames::STACK)), Response::RespContextError);
    EXPECT_EQ(tappedCount(players[1]), 0);
}

TEST_F(TapUntapAllTest, CapsAtTwoHundredPermanents)
{
    startGame();
    for (int i = 0; i < 130; ++i) {
        put(players[1], "Test Bear", ZoneNames::TABLE);
    }
    for (int i = 0; i < 130; ++i) {
        put(players[2], "Test Bear", ZoneNames::TABLE);
    }
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Tap All", ZoneNames::STACK)), Response::RespOk);
    EXPECT_EQ(tappedCount(players[1]) + tappedCount(players[2]), 200);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(tappedCount(players[1]) + tappedCount(players[2]), 0);
}

} // namespace
