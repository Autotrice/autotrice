/** @file repeat_until_test.cpp
 *  @brief RP1: Repeat-until over flat passes, measured at plan time (23 cards): RP1: Repeat-until over flat passes,
 * measured at plan time (23 cards) Uses made-up scripts only.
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
    {"landa", "Name:Test Land A\nTypes:Land\n"},
    {"landb", "Name:Test Land B\nTypes:Land\n"},
    {"landc", "Name:Test Land C\nTypes:Land\n"},
    // Crusher-like: mill one a pass into the graveyard, go on while the card milled is a land.
    {"crusher", "Name:Test Crusher\nManaCost:B\nTypes:Sorcery\nA:SP$ Repeat | RepeatSubAbility$ DBClean | "
                "RepeatDefined$ Remembered | RepeatPresent$ Land | RepeatSVarCompare$ EQ1 | SubAbility$ DBGain\n"
                "SVar:DBClean:DB$ Cleanup | ClearRemembered$ True | SubAbility$ DBDig\n"
                "SVar:DBDig:DB$ Dig | Defined$ You | DigNum$ 1 | ChangeNum$ All | DestinationZone$ Graveyard | "
                "RememberChanged$ True | Reveal$ True\nSVar:DBGain:DB$ GainLife | Defined$ You | LifeAmount$ 1\n"},
    {"capped",
     "Name:Test Capped\nManaCost:B\nTypes:Sorcery\nA:SP$ Repeat | MaxRepeat$ 2 | RepeatSubAbility$ DBClean | "
     "RepeatDefined$ Remembered | RepeatPresent$ Land | RepeatSVarCompare$ EQ1\n"
     "SVar:DBClean:DB$ Cleanup | ClearRemembered$ True | SubAbility$ DBDig\nSVar:DBDig:DB$ Dig | Defined$ You | "
     "DigNum$ 1 | ChangeNum$ All | DestinationZone$ Graveyard | RememberChanged$ True | Reveal$ True\n"},
    {"hidden", "Name:Test Hidden\nManaCost:B\nTypes:Sorcery\nA:SP$ Repeat | RepeatSubAbility$ DBClean | "
               "RepeatDefined$ Remembered | RepeatPresent$ Land | RepeatSVarCompare$ EQ1\n"
               "SVar:DBClean:DB$ Cleanup | ClearRemembered$ True | SubAbility$ DBDig\n"
               "SVar:DBDig:DB$ Dig | Defined$ You | DigNum$ 1 | ChangeNum$ All | DestinationZone$ Hand | "
               "RememberChanged$ True\n"},
    // a live count no pass writes: opponents lose 1 a pass while you control a creature
    {"live",
     "Name:Test Live\nManaCost:B\nTypes:Sorcery\nA:SP$ Repeat | RepeatSubAbility$ DBLose | RepeatCheckSVar$ Z | "
     "RepeatSVarCompare$ GE1\nSVar:DBLose:DB$ LoseLife | Defined$ Player.Opponent | LifeAmount$ 1\n"
     "SVar:Z:Count$Valid Creature.YouCtrl\n"},
    {"livecap",
     "Name:Test Live Cap\nManaCost:B\nTypes:Sorcery\nA:SP$ Repeat | MaxRepeat$ 3 | RepeatSubAbility$ DBLose | "
     "RepeatCheckSVar$ Z | RepeatSVarCompare$ GE1\nSVar:DBLose:DB$ LoseLife | Defined$ Player.Opponent | "
     "LifeAmount$ 1\nSVar:Z:Count$Valid Creature.YouCtrl\n"},
    // The stop count is written by the pass's own StoreSVar: the marker reads it after each pass.
    // both checks: go on while you control a creature AND the card milled is a land
    {"both", "Name:Test Both\nManaCost:B\nTypes:Sorcery\nA:SP$ Repeat | RepeatSubAbility$ DBClean | "
             "RepeatCheckSVar$ Z | RepeatSVarCompare$ GE1 | RepeatDefined$ Remembered | RepeatPresent$ Land | "
             "RepeatCompare$ EQ1\nSVar:DBClean:DB$ Cleanup | ClearRemembered$ True | SubAbility$ DBDig\n"
             "SVar:DBDig:DB$ Dig | Defined$ You | DigNum$ 1 | ChangeNum$ All | DestinationZone$ Graveyard | "
             "RememberChanged$ True | Reveal$ True\nSVar:Z:Count$Valid Creature.YouCtrl\n"},
    // single check whose RepeatCompare$ operand reads Remembered: it must see the same view as the left side
    {"operand", "Name:Test Operand\nManaCost:B\nTypes:Sorcery\nA:SP$ Repeat | RepeatSubAbility$ DBClean | "
                "RepeatDefined$ Remembered | RepeatPresent$ Land | RepeatCompare$ GEX\n"
                "SVar:DBClean:DB$ Cleanup | ClearRemembered$ True | SubAbility$ DBDig\n"
                "SVar:DBDig:DB$ Dig | Defined$ You | DigNum$ 1 | ChangeNum$ All | DestinationZone$ Graveyard | "
                "RememberChanged$ True | Reveal$ True\nSVar:X:Remembered$Valid Creature\n"},
    {"stored",
     "Name:Test Stored\nManaCost:B\nTypes:Sorcery\nA:SP$ Repeat | RepeatSubAbility$ DBStore | RepeatCheckSVar$ Z | "
     "RepeatSVarCompare$ LT2\nSVar:DBStore:DB$ StoreSVar | SVar$ Z | Type$ CountSVar | Expression$ Z/Plus.1 | "
     "SubAbility$ DBLose\nSVar:DBLose:DB$ LoseLife | Defined$ You | LifeAmount$ 1\nSVar:Z:Number$0\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Crusher", "Test Capped", "Test Hidden", "Test Live", "Test Live Cap", "Test Stored",
                             "Test Both", "Test Operand", "Test Land A", "Test Land B", "Test Land C"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class RepeatUntilTest : public ::testing::Test
{
public:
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

/// Puts the named cards on top of @p player's library, the first name on top.
void stackLibrary(Server_Player *player, std::initializer_list<const char *> names)
{
    QList<QString> reversed;
    for (const char *name : names) {
        reversed.prepend(QString::fromLatin1(name));
    }
    for (const QString &name : reversed) {
        Server_Card *card = RepeatUntilTest::put(player, name, ZoneNames::HAND);
        ASSERT_NE(card, nullptr);
        CardToMove move;
        move.set_card_id(card->getId());
        GameEventStorage ges;
        ASSERT_EQ(player->moveCard(ges, RepeatUntilTest::zone(player, ZoneNames::HAND), {&move},
                                   RepeatUntilTest::zone(player, ZoneNames::DECK), 0, 0),
                  Response::RespOk);
    }
}

int inZone(Server_Player *player, const char *zoneName, const QString &name)
{
    int n = 0;
    for (Server_Card *card : player->getZones().value(zoneName)->getCards()) {
        n += card->getName() == name ? 1 : 0;
    }
    return n;
}

TEST_F(RepeatUntilTest, PassesRunWhileTheRememberedCardIsALandThenStop)
{
    startGame();
    Server_Player *p = players[0];
    stackLibrary(p, {"Test Land A", "Test Land B", "Test Bear"});
    Server_Card *spell = put(p, "Test Crusher", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    const int library = zone(p, ZoneNames::DECK)->getCards().size();
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);
    EXPECT_EQ(inZone(p, ZoneNames::GRAVE, "Test Land A"), 1);
    EXPECT_EQ(inZone(p, ZoneNames::GRAVE, "Test Land B"), 1);
    EXPECT_EQ(inZone(p, ZoneNames::GRAVE, "Test Bear"), 1) << "the pass that milled a non-land is the last";
    EXPECT_EQ(zone(p, ZoneNames::DECK)->getCards().size(), library - 3);
    EXPECT_EQ(p->getLifeTotal(), 41) << "the Repeat's own SubAbility runs once, after the passes";
}

TEST_F(RepeatUntilTest, TheWholeLoopUndoesAsOneUnit)
{
    startGame();
    Server_Player *p = players[0];
    stackLibrary(p, {"Test Land A", "Test Land B", "Test Bear"});
    Server_Card *spell = put(p, "Test Crusher", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    const int library = zone(p, ZoneNames::DECK)->getCards().size();
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);
    GameEventStorage undoEvents;
    ASSERT_EQ(undoResolve(p, undoEvents), Response::RespOk);
    EXPECT_EQ(zone(p, ZoneNames::DECK)->getCards().size(), library);
    EXPECT_EQ(zone(p, ZoneNames::GRAVE)->getCards().size(), 0);
    EXPECT_EQ(p->getLifeTotal(), 40);
}

TEST_F(RepeatUntilTest, FirstPassAlwaysRunsEvenWhenItsCheckFails)
{
    startGame();
    Server_Player *p = players[0];
    stackLibrary(p, {"Test Bear", "Test Land A"});
    Server_Card *spell = put(p, "Test Crusher", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);
    EXPECT_EQ(inZone(p, ZoneNames::GRAVE, "Test Bear"), 1);
    EXPECT_EQ(inZone(p, ZoneNames::GRAVE, "Test Land A"), 0) << "do-while: one pass, the bear ends it";
}

TEST_F(RepeatUntilTest, MaxRepeatIsAHardStop)
{
    startGame();
    Server_Player *p = players[0];
    stackLibrary(p, {"Test Land A", "Test Land B", "Test Land C", "Test Bear"});
    Server_Card *spell = put(p, "Test Capped", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);
    EXPECT_EQ(zone(p, ZoneNames::GRAVE)->getCards().size(), 2 + 1) << "two passes, and the spell itself";
    EXPECT_EQ(inZone(p, ZoneNames::GRAVE, "Test Land C"), 0);
}

TEST_F(RepeatUntilTest, LiveCountWithNoCreatureRunsOnePass)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *spell = put(p, "Test Live", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), 39);
    EXPECT_EQ(players[2]->getLifeTotal(), 39);
}

TEST_F(RepeatUntilTest, ARunawayLoopIsRefusedAtTheLinkCapAndChangesNothing)
{
    startGame();
    Server_Player *p = players[0];
    ASSERT_NE(put(p, "Test Bear"), nullptr);
    Server_Card *spell = put(p, "Test Live", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    EXPECT_NE(resolve(p, spell, ges), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), 40);
    EXPECT_EQ(players[2]->getLifeTotal(), 40);
}

TEST_F(RepeatUntilTest, AStopCountStoredByThePassIsReadAfterEachPass)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *spell = put(p, "Test Stored", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);
    EXPECT_EQ(p->getLifeTotal(), 38) << "pass 1 stores 1 (1 < 2: again), pass 2 stores 2 and stops";
}

TEST_F(RepeatUntilTest, BothChecksHoldingGoesOnToTheNextPass)
{
    startGame();
    Server_Player *p = players[0];
    ASSERT_NE(put(p, "Test Bear"), nullptr);
    stackLibrary(p, {"Test Land A", "Test Land B", "Test Bear"});
    Server_Card *spell = put(p, "Test Both", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);
    EXPECT_EQ(zone(p, ZoneNames::GRAVE)->getCards().size(), 4)
        << "three milled and the spell: two lands go on, the bear stops it";
}

TEST_F(RepeatUntilTest, BothChecksStopWhenThePresentCheckFails)
{
    startGame();
    Server_Player *p = players[0];
    ASSERT_NE(put(p, "Test Bear"), nullptr);
    stackLibrary(p, {"Test Bear", "Test Land A"});
    Server_Card *spell = put(p, "Test Both", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);
    EXPECT_EQ(zone(p, ZoneNames::GRAVE)->getCards().size(), 2) << "one milled and the spell";
}

TEST_F(RepeatUntilTest, BothChecksStopWhenTheSVarCheckFails)
{
    startGame();
    Server_Player *p = players[0];
    stackLibrary(p, {"Test Land A", "Test Land B", "Test Bear"});
    Server_Card *spell = put(p, "Test Both", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);
    EXPECT_EQ(zone(p, ZoneNames::GRAVE)->getCards().size(), 2) << "no creature: one milled and the spell";
}

TEST_F(RepeatUntilTest, ACompareOperandReadingRememberedSeesTheCheckedView)
{
    startGame();
    Server_Player *p = players[0];
    stackLibrary(p, {"Test Land A", "Test Land B", "Test Bear"});
    Server_Card *spell = put(p, "Test Operand", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);
    EXPECT_EQ(zone(p, ZoneNames::GRAVE)->getCards().size(), 4)
        << "the operand counts the same lands the check does: the bear ends it";
}

TEST_F(RepeatUntilTest, MaxRepeatCapsALiveCheck)
{
    startGame();
    Server_Player *p = players[0];
    ASSERT_NE(put(p, "Test Bear"), nullptr);
    Server_Card *spell = put(p, "Test Live Cap", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), 37);
}

TEST_F(RepeatUntilTest, ACheckOverCardsKeptHiddenStaysManual)
{
    startGame();
    Server_Player *p = players[0];
    stackLibrary(p, {"Test Land A", "Test Bear"});
    Server_Card *spell = put(p, "Test Hidden", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    const int hand = zone(p, ZoneNames::HAND)->getCards().size();
    GameEventStorage ges;
    EXPECT_NE(resolve(p, spell, ges), Response::RespOk);
    EXPECT_EQ(zone(p, ZoneNames::HAND)->getCards().size(), hand);
}

TEST_F(RepeatUntilTest, AutomationOffAutomatesNothing)
{
    startGame(false, false);
    Server_Player *p = players[0];
    stackLibrary(p, {"Test Land A", "Test Bear"});
    Server_Card *spell = put(p, "Test Crusher", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    resolve(p, spell, ges);
    EXPECT_EQ(zone(p, ZoneNames::GRAVE)->getCards().size(), 0);
}

} // namespace
