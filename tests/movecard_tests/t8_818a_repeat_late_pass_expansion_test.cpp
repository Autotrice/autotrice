/** @file t8_818a_repeat_late_pass_expansion_test.cpp
 *  @brief TRAIN-T8-818A-REPEAT-LATE-PASS-EXPANSION: Focused slice tests
 *         Uses made-up scripts only.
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
#include <deque>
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
    std::deque<int> queue; ///< the next results, front first; the low end once it runs out
    unsigned int rand(int min, int) override
    {
        if (queue.empty()) {
            return static_cast<unsigned int>(min);
        }
        const int next = queue.front();
        queue.pop_front();
        return static_cast<unsigned int>(next);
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
    // Strategy-like: a die a pass; a 6 adds 2 to the counter, every pass takes 1; go on while the counter is positive.
    {"dicer", "Name:Test Dicer\nManaCost:B\nTypes:Sorcery\nA:SP$ Repeat | RepeatSubAbility$ DBRoll | "
              "RepeatCheckSVar$ Left | RepeatSVarCompare$ GE1\nSVar:Left:Number$1\n"
              "SVar:DBRoll:DB$ RollDice | Sides$ 6 | ResultSubAbilities$ 1-5:DBLose,6:DBBonus | SubAbility$ DBDec\n"
              "SVar:DBBonus:DB$ StoreSVar | SVar$ Left | Type$ CountSVar | Expression$ Left/Plus.2\n"
              "SVar:DBLose:DB$ LoseLife | Defined$ You | LifeAmount$ 1\n"
              "SVar:DBDec:DB$ StoreSVar | SVar$ Left | Type$ CountSVar | Expression$ Left/Minus.1\n"},
    // A coin a pass: heads gains 1, tails is counted; two tails end the loop.
    {"coiner", "Name:Test Coiner\nManaCost:B\nTypes:Sorcery\nA:SP$ Repeat | RepeatSubAbility$ DBFlip | "
               "RepeatCheckSVar$ Tails | RepeatSVarCompare$ LT2\nSVar:Tails:Number$0\n"
               "SVar:DBFlip:DB$ FlipCoin | WinSubAbility$ DBHeads | LoseSubAbility$ DBTails\n"
               "SVar:DBHeads:DB$ GainLife | Defined$ You | LifeAmount$ 1\n"
               "SVar:DBTails:DB$ StoreSVar | SVar$ Tails | Type$ CountSVar | Expression$ Tails/Plus.1\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Dicer", "Test Coiner"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class T8818aRepeatLatePassExpansionTest : public ::testing::Test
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

TEST_F(T8818aRepeatLatePassExpansionTest, DicePassesExpandLateAndEachReadsItsOwnRoll)
{
    startGame();
    Server_Player *p = players[0];
    testRng.queue = {6, 1, 1};
    Server_Card *spell = put(p, "Test Dicer", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);
    // Left 1 -> 6: 3 -> 2; 1: 1; 1: 0. Three passes, the two low rolls each cost a life.
    EXPECT_TRUE(testRng.queue.empty());
    EXPECT_EQ(p->getLifeTotal(), 38);
}

TEST_F(T8818aRepeatLatePassExpansionTest, OneLowRollEndsTheLoopAfterOnePass)
{
    startGame();
    Server_Player *p = players[0];
    testRng.queue = {1, 6, 6};
    Server_Card *spell = put(p, "Test Dicer", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);
    EXPECT_EQ(testRng.queue.size(), 2u) << "only the first die was rolled";
    EXPECT_EQ(p->getLifeTotal(), 39);
}

TEST_F(T8818aRepeatLatePassExpansionTest, DiceLoopUndoesAsOneUnit)
{
    startGame();
    Server_Player *p = players[0];
    testRng.queue = {6, 1, 1};
    Server_Card *spell = put(p, "Test Dicer", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);
    GameEventStorage undoEvents;
    ASSERT_EQ(undoResolve(p, undoEvents), Response::RespOk);
    EXPECT_EQ(p->getLifeTotal(), 40);
}

TEST_F(T8818aRepeatLatePassExpansionTest, CoinPassesStopOnTheSecondTails)
{
    startGame();
    Server_Player *p = players[0];
    testRng.queue = {1, 2, 2, 1}; // heads, tails, tails: three passes; the last coin is never flipped
    Server_Card *spell = put(p, "Test Coiner", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);
    EXPECT_EQ(testRng.queue.size(), 1u);
    EXPECT_EQ(p->getLifeTotal(), 41);
}

TEST(T8818aRepeatLatePassSupport, CoinDiceAndChoicePassesRaiseNoSplicedPassReason)
{
    const auto reasons = [](const char *body) {
        const QString text =
            QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:SP$ Repeat | RepeatSubAbility$ DBP | "
                           "RepeatCheckSVar$ Z | RepeatSVarCompare$ GE1\nSVar:Z:Count$Valid Creature.YouCtrl\n") +
            QString::fromLatin1(body);
        const rules::FaceSupport s = rules::checkSupport(rules::CardScript::parse(text).faces[0]);
        return s.abilities.isEmpty() ? QStringList() : s.abilities[0].reasons;
    };
    for (const char *body :
         {"SVar:DBP:DB$ FlipCoin | WinSubAbility$ DBL\nSVar:DBL:DB$ LoseLife | Defined$ You | LifeAmount$ 1\n",
          "SVar:DBP:DB$ RollDice | Sides$ 6 | ResultSubAbilities$ 1-6:DBL\n"
          "SVar:DBL:DB$ LoseLife | Defined$ You | LifeAmount$ 1\n",
          "SVar:DBP:DB$ GenericChoice | Defined$ You | Choices$ DBL,DBL\n"
          "SVar:DBL:DB$ LoseLife | Defined$ You | LifeAmount$ 1 | ChoiceDescription$ Lose\n"}) {
        const QStringList r = reasons(body);
        EXPECT_FALSE(r.contains(QStringLiteral("repeat:until.spliced-pass"))) << r.join(',').toStdString();
    }
    // still refused: a pass link with its own targets next to a coin, and a nested Clash
    const QStringList targeted =
        reasons("SVar:DBP:DB$ FlipCoin | WinSubAbility$ DBL | SubAbility$ DBT\nSVar:DBL:DB$ LoseLife | Defined$ You | "
                "LifeAmount$ 1\nSVar:DBT:DB$ Pump | ValidTgts$ Creature | NumAtt$ 1\n");
    EXPECT_TRUE(targeted.contains(QStringLiteral("repeat:late-pass:ValidTgts"))) << targeted.join(',').toStdString();
    // a target inside a branch the coin picks is refused too: the later passes have no pick for it
    const QStringList branchTargeted =
        reasons("SVar:DBP:DB$ FlipCoin | WinSubAbility$ DBT\nSVar:DBT:DB$ Pump | ValidTgts$ Creature | NumAtt$ 1\n");
    EXPECT_TRUE(branchTargeted.contains(QStringLiteral("repeat:late-pass:ValidTgts")))
        << branchTargeted.join(',').toStdString();
    const QStringList clash = reasons("SVar:DBP:DB$ Clash | WinSubAbility$ DBL\nSVar:DBL:DB$ LoseLife | Defined$ You | "
                                      "LifeAmount$ 1\n");
    EXPECT_TRUE(clash.contains(QStringLiteral("repeat:until.spliced-pass"))) << clash.join(',').toStdString();
}

} // namespace
