/** @file cast_loyalty_flash_test.cpp
 *  @brief W23-1: NumLoyaltyAct (Twice/Additional) and the CantBeCast cmcGT form. Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_cast_restrictions.h"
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
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (this test is in grouped-tests.cmake).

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
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"walker", "Name:Test Walker\nManaCost:2 U\nTypes:Legendary Planeswalker Test\nLoyalty:4\n"
               "A:AB$ GainLife | Cost$ AddCounter<1/LOYALTY> | Planeswalker$ True | LifeAmount$ 1\n"
               "A:AB$ GainLife | Cost$ AddCounter<1/LOYALTY> | Planeswalker$ True | LifeAmount$ 2\n"},
    {"twice", "Name:Test Twice\nManaCost:2\nTypes:Enchantment\n"
              "S:Mode$ NumLoyaltyAct | ValidCard$ Planeswalker.YouCtrl | Twice$ True | Description$ twice\n"},
    {"extra", "Name:Test Extra\nManaCost:2\nTypes:Enchantment\n"
              "S:Mode$ NumLoyaltyAct | ValidCard$ Planeswalker.YouCtrl | Additional$ 2 | Description$ more\n"},
    {"lock", "Name:Test Lock\nManaCost:2\nTypes:Enchantment\n"
             "S:Mode$ CantBeCast | ValidCard$ Card.nonLand | Caster$ Opponent | cmcGT$ Land | Description$ lands\n"},
    {"mud", "Name:Test Mud\nManaCost:2\nTypes:Enchantment\n"
            "S:Mode$ Continuous | Affected$ Land | AddType$ Creature\n"},
    {"bolt", "Name:Test Bolt\nManaCost:2 R\nTypes:Sorcery\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Walker", "Test Twice", "Test Extra", "Test Lock", "Test Mud", "Test Bolt"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 25; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class CastLoyaltyFlashTest : public ::testing::Test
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

    Server_Card *walker()
    {
        Server_Card *card = put(players[0], QStringLiteral("Test Walker"));
        GameEventStorage ges;
        game->applyEnterReplacements(ges);
        return card;
    }

    /// Activates loyalty ability @p index of @p card with payment, then resolves it; the code of the activation.
    Response::ResponseCode activate(Server_Card *card, int index, bool resolveIt = true)
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(card->getId());
        cmd.set_ability_index(index);
        cmd.set_pay_cost(true);
        GameEventStorage ges;
        ResponseContainer rc(0);
        const Response::ResponseCode code = players[0]->cmdActivateAbility(cmd, rc, ges);
        if (code == Response::RespOk && resolveIt) {
            const QList<Server_Card *> stack = zone(players[0], ZoneNames::STACK)->getCards();
            GameEventStorage ges2;
            if (!stack.isEmpty()) {
                resolve(players[0], stack.last(), ges2);
            }
        }
        return code;
    }

    static int loyaltyOf(const Server_Card *card)
    {
        return card->getCounters().value(card->counterIdForType(QStringLiteral("loyalty")), 0);
    }

    QString refusalFor(Server_Card *bolt, int caster = 1)
    {
        return serverrules::castRestriction(game, server.library, players[caster]->getPlayerId(), bolt,
                                            ZoneNames::HAND);
    }
};

TEST_F(CastLoyaltyFlashTest, OneLoyaltyAbilityPerTurnWithoutAStatic)
{
    startGame();
    Server_Card *card = walker();
    EXPECT_EQ(activate(card, 0), Response::RespOk);
    EXPECT_NE(activate(card, 1), Response::RespOk);
    EXPECT_EQ(loyaltyOf(card), 5);
}

TEST_F(CastLoyaltyFlashTest, TwiceLetsAPlaneswalkerActivateTwiceButNotThrice)
{
    startGame();
    put(players[0], QStringLiteral("Test Twice"));
    Server_Card *card = walker();
    EXPECT_EQ(activate(card, 0), Response::RespOk);
    EXPECT_EQ(activate(card, 1), Response::RespOk);
    EXPECT_NE(activate(card, 0), Response::RespOk);
    EXPECT_EQ(loyaltyOf(card), 6);
}

TEST_F(CastLoyaltyFlashTest, AdditionalStacksWithTwice)
{
    startGame();
    put(players[0], QStringLiteral("Test Twice"));
    put(players[0], QStringLiteral("Test Extra"));
    Server_Card *card = walker();
    EXPECT_EQ(serverrules::loyaltyActivationLimit(game, server.library, card), 4); // Twice (2) + Additional (2)
    for (int i = 0; i < 4; ++i) {
        EXPECT_EQ(activate(card, 0), Response::RespOk) << i;
    }
    EXPECT_NE(activate(card, 0), Response::RespOk);
    EXPECT_EQ(loyaltyOf(card), 8);
}

TEST_F(CastLoyaltyFlashTest, AdditionalAddsToTheLimit)
{
    startGame();
    put(players[0], QStringLiteral("Test Extra"));
    Server_Card *card = walker();
    for (int i = 0; i < 3; ++i) {
        EXPECT_EQ(activate(card, 0), Response::RespOk) << i;
    }
    EXPECT_NE(activate(card, 0), Response::RespOk);
    EXPECT_EQ(loyaltyOf(card), 7);
}

TEST_F(CastLoyaltyFlashTest, AnOpponentsStaticDoesNotApply)
{
    startGame();
    put(players[1], QStringLiteral("Test Twice")); // Planeswalker.YouCtrl: the walker's controller is players[0]
    Server_Card *card = walker();
    EXPECT_EQ(activate(card, 0), Response::RespOk);
    EXPECT_NE(activate(card, 1), Response::RespOk);
}

TEST_F(CastLoyaltyFlashTest, WithoutAutomationNothingIsLimited)
{
    startGame(false, false);
    put(players[0], QStringLiteral("Test Twice"));
    Server_Card *card = walker();
    EXPECT_EQ(serverrules::loyaltyActivationLimit(game, server.library, card), 1);
}

TEST_F(CastLoyaltyFlashTest, UndoingTheSecondActivationGivesBackOnlyThatOne)
{
    startGame();
    put(players[0], QStringLiteral("Test Twice"));
    Server_Card *card = walker();
    EXPECT_EQ(activate(card, 0), Response::RespOk);
    EXPECT_EQ(activate(card, 1, false), Response::RespOk);
    EXPECT_EQ(card->getLoyaltyActCount(game->getTurnEpoch()), 2);
    EXPECT_NE(activate(card, 0, false), Response::RespOk);

    // Undo the second payment: the first activation still counts, so only one more is allowed.
    Command_UndoMana undo;
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdUndoMana(undo, rc, ges), Response::RespOk);
    EXPECT_EQ(card->getLoyaltyActCount(game->getTurnEpoch()), 1);
    EXPECT_EQ(activate(card, 1), Response::RespOk);
    EXPECT_NE(activate(card, 0), Response::RespOk);
}

TEST_F(CastLoyaltyFlashTest, UndoingTheOnlyActivationRestoresTheTurn)
{
    startGame();
    Server_Card *card = walker();
    EXPECT_EQ(activate(card, 0, false), Response::RespOk);
    EXPECT_EQ(card->getLoyaltyActCount(game->getTurnEpoch()), 1);
    EXPECT_NE(activate(card, 1, false), Response::RespOk);

    Command_UndoMana undo;
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdUndoMana(undo, rc, ges), Response::RespOk);
    EXPECT_EQ(card->getLoyaltyActCount(game->getTurnEpoch()), 0);
    EXPECT_EQ(activate(card, 1), Response::RespOk);
}

TEST_F(CastLoyaltyFlashTest, CmcGreaterThanLandsRefusesAnOpponentsExpensiveSpell)
{
    startGame();
    put(players[0], QStringLiteral("Test Lock"));
    // No lands: a mana value 3 spell is over the limit; the lock's controller is not restricted.
    Server_Card *bolt = put(players[1], QStringLiteral("Test Bolt")); // any zone: only its script's mana value is read
    EXPECT_FALSE(refusalFor(bolt).isEmpty());
    EXPECT_TRUE(refusalFor(bolt, 0).isEmpty()); // Caster$ Opponent: the lock's controller is not restricted
    for (int i = 0; i < 3; ++i) {
        put(players[1], QStringLiteral("Forest"));
    }
    EXPECT_TRUE(refusalFor(bolt).isEmpty());
}

TEST_F(CastLoyaltyFlashTest, CmcGreaterThanLandsWithAnUnreadableBoardIsRecordedAsAGap)
{
    startGame();
    put(players[0], QStringLiteral("Test Lock"));
    put(players[1], QStringLiteral("Test Mud")); // a type-changing static: the caster's land count can't be trusted
    put(players[1], QStringLiteral("Forest"));
    Server_Card *bolt = put(players[1], QStringLiteral("Test Bolt"));
    EXPECT_TRUE(game->gapRecorder().empty());
    EXPECT_TRUE(refusalFor(bolt).isEmpty());   // fails open ...
    EXPECT_FALSE(game->gapRecorder().empty()); // ... but on record
}

} // namespace
