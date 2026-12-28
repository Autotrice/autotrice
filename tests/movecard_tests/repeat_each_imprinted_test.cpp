/** @file repeat_each_imprinted_test.cpp
 *  @brief Q4: RepeatEach over RepeatCards with UseImprinted$ True. The card each pass is on stands in for Imprinted,
 *         so ImprintedController is that card's controller, and a link's condition can read it (IsImprinted,
 *         SharesCMCWith Imprinted). Forms that read the source's own imprinted cards stay manual. Uses made-up scripts
 *         only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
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
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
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
    {"hurt",
     "Name:Test Hurt\nManaCost:B\nTypes:Sorcery\nA:SP$ RepeatEach | RepeatCards$ Creature | UseImprinted$ True | "
     "RepeatSubAbility$ DBHurt\nSVar:DBHurt:DB$ LoseLife | Defined$ ImprintedController | LifeAmount$ 2\n"},
    {"cards",
     "Name:Test Cards\nManaCost:B\nTypes:Sorcery\nA:SP$ RepeatEach | RepeatCards$ Creature | UseImprinted$ True | "
     "RepeatSubAbility$ DBDraw\nSVar:DBDraw:DB$ Draw | Defined$ Imprinted | NumCards$ 1\n"},
    {"copy",
     "Name:Test Copy\nManaCost:B\nTypes:Sorcery\nA:SP$ RepeatEach | RepeatCards$ Creature | UseImprinted$ True | "
     "RepeatSubAbility$ DBCopy\nSVar:DBCopy:DB$ CopyPermanent | Defined$ Imprinted\n"},
    // Reveal nonland cards from hand; one Treasure for each that shares its mana value with another of them.
    {"gambit", "Name:Test Gambit\nManaCost:R\nTypes:Artifact\n"
               "A:AB$ Reveal | Cost$ T | NumCards$ 5 | RevealValid$ Card.nonLand+YouOwn | "
               "RememberRevealed$ True | SubAbility$ DBRepeat\n"
               "SVar:DBRepeat:DB$ RepeatEach | Zone$ Hand | UseImprinted$ True | RepeatCards$ Card.nonLand+YouOwn | "
               "RepeatSubAbility$ DBTally | SubAbility$ DBTreasure\n"
               "SVar:DBTally:DB$ StoreSVar | ConditionDefined$ Remembered | "
               "ConditionPresent$ Card.!IsImprinted+SharesCMCWith Imprinted | ConditionZone$ Hand | "
               "SVar$ TreasureNum | Type$ CountSVar | Expression$ TreasureNum/Plus.1\n"
               "SVar:DBTreasure:DB$ Token | TokenAmount$ TreasureNum | TokenScript$ c_a_treasure_sac | "
               "SubAbility$ DBReset\n"
               "SVar:DBReset:DB$ StoreSVar | SVar$ TreasureNum | Type$ Number | Expression$ 0 | "
               "SubAbility$ DBCleanup\n"
               "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"
               "SVar:TreasureNum:Number$0\n"},
    {"ogre", "Name:Test Ogre\nManaCost:3 R\nTypes:Creature Ogre\nPT:3/3\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 26; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (const char *name : {"Test Hurt", "Test Cards", "Test Copy"}) {
        deck.addCard(name, "main");
        deck.addCard(name, "main");
    }
    deck.addCard("Test Gambit", "main");
    deck.addCard("Test Ogre", "main");
    return deck.writeToString_Native().toStdString();
}

class RepeatEachImprintedTest : public ::testing::Test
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
        server.library.addTokenScript("c_a_treasure_sac",
                                      "Name:Treasure Token\nManaCost:no cost\nTypes:Artifact Treasure\nOracle:\n");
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

TEST_F(RepeatEachImprintedTest, EachCardsControllerLosesLifeAndUndoRestores)
{
    startGame();
    put(players[0], "Test Bear");
    put(players[1], "Test Bear");
    put(players[1], "Test Bear");
    Server_Card *spell = put(players[0], "Test Hurt", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), 38);
    EXPECT_EQ(players[1]->getLifeTotal(), 36);
    EXPECT_EQ(players[2]->getLifeTotal(), 40);
    GameEventStorage undoEvents;
    ASSERT_EQ(undoResolve(players[0], undoEvents), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
    EXPECT_EQ(players[1]->getLifeTotal(), 40);
}

TEST_F(RepeatEachImprintedTest, NoCardsMeansNoPasses)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Hurt", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    resolve(players[0], spell, ges); // whether a pass-less spell runs or is left to the caster, nobody loses life
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
    EXPECT_EQ(players[1]->getLifeTotal(), 40);
}

TEST_F(RepeatEachImprintedTest, ReadingTheIterationCardAsACardStaysManual)
{
    startGame();
    put(players[0], "Test Bear");
    Server_Card *spell = put(players[0], "Test Cards", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    EXPECT_NE(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().size(), 1) << "a refusal changes nothing";
}

TEST_F(RepeatEachImprintedTest, CopyPermanentOfTheIterationCardMakesATokenCopyAndUndoRemovesIt)
{
    startGame();
    put(players[0], "Test Bear");
    Server_Card *spell = put(players[0], "Test Copy", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().size(), 2) << "the bear and its token copy";
    GameEventStorage undoEvents;
    ASSERT_EQ(undoResolve(players[0], undoEvents), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().size(), 1);
}

class RevealGambitTest : public RepeatEachImprintedTest
{
protected:
    /// Empties player 0's hand, puts @p names in it and resolves the gambit's ability. Returns the Treasures made.
    void resolveGambit(const QStringList &names, int expectedTreasures)
    {
        startGame();
        Server_Player *p = players[0];
        for (Server_Card *card : QList<Server_Card *>(zone(p, ZoneNames::HAND)->getCards())) {
            CardToMove move;
            move.set_card_id(card->getId());
            GameEventStorage ges;
            ASSERT_EQ(p->moveCard(ges, zone(p, ZoneNames::HAND), {&move}, zone(p, ZoneNames::GRAVE), 0, 0),
                      Response::RespOk);
        }
        Server_Card *gambit = put(p, "Test Gambit");
        ASSERT_NE(gambit, nullptr);
        for (const QString &name : names) {
            ASSERT_NE(put(p, name, ZoneNames::HAND), nullptr);
        }
        Command_ActivateAbility cmd;
        cmd.set_card_id(gambit->getId());
        cmd.set_ability_index(0);
        cmd.set_pay_cost(true);
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(p->cmdActivateAbility(cmd, rc, ges), Response::RespOk);
        const QList<Server_Card *> stack = zone(p, ZoneNames::STACK)->getCards();
        ASSERT_EQ(stack.size(), 1);
        GameEventStorage resolveEvents;
        ASSERT_EQ(resolve(p, stack.first(), resolveEvents), Response::RespOk);
        ASSERT_EQ(game->getPendingResolve(), nullptr);
        EXPECT_EQ(treasures(), expectedTreasures);
        GameEventStorage undoEvents;
        ASSERT_EQ(undoResolve(p, undoEvents), Response::RespOk);
        EXPECT_EQ(treasures(), 0);
        EXPECT_TRUE(gambit->getImprintedCards().isEmpty());
    }

    int treasures()
    {
        int n = 0;
        for (const Server_Card *card : zone(players[0], ZoneNames::TABLE)->getCards()) {
            n += card->getTokenScript() == QLatin1String("c_a_treasure_sac") ? 1 : 0;
        }
        return n;
    }
};

TEST_F(RevealGambitTest, TwoCardsOfOneManaValueEachMakeATreasure)
{
    resolveGambit({"Test Bear", "Test Bear", "Test Ogre"}, 2);
}

TEST_F(RevealGambitTest, DifferentManaValuesMakeNoTreasure)
{
    resolveGambit({"Test Bear", "Test Ogre"}, 0);
}

TEST_F(RepeatEachImprintedTest, AutomationOffAutomatesNothing)
{
    startGame(false, false);
    put(players[1], "Test Bear");
    Server_Card *spell = put(players[0], "Test Hurt", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    resolve(players[0], spell, ges);
    EXPECT_EQ(players[1]->getLifeTotal(), 40);
}

} // namespace
