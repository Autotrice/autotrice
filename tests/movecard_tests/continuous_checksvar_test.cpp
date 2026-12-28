/** @file continuous_checksvar_test.cpp
 *  @brief Continuous statics gated by CheckSVar/SVarCompare on a Count SVar (devotion gods). Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_combat.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_rules_support.h"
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
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"sigil", "Name:Test Sigil\nManaCost:1\nTypes:Artifact\n"},
    // EffectZone$ Command: the static applies from the command zone, gated by a count of the board.
    {"cmdsvar", "Name:Test Cmd Svar\nManaCost:0\nTypes:Enchantment\n"
                "S:Mode$ Continuous | EffectZone$ Command | Affected$ Creature.YouCtrl | AddKeyword$ Flying | "
                "CheckSVar$ X | SVarCompare$ GE2\nSVar:X:Count$Valid Artifact.YouCtrl\n"},
    {"cmdpresent", "Name:Test Cmd Present\nManaCost:0\nTypes:Enchantment\n"
                   "S:Mode$ Continuous | EffectZone$ Command | Affected$ Creature.YouCtrl | AddKeyword$ Trample | "
                   "IsPresent$ Artifact.YouCtrl | PresentCompare$ GE2\n"},
    {"cmdexile", "Name:Test Cmd Exile\nManaCost:0\nTypes:Enchantment\n"
                 "S:Mode$ Continuous | EffectZone$ Command | Affected$ Creature.YouCtrl | AddKeyword$ Menace | "
                 "IsPresent$ Card.OppOwn | PresentZone$ Exile\n"},
    // A battlefield static gated by a count of the command zones: Count$ValidCommand sees the server's board.
    {"cmdcount",
     "Name:Test Cmd Count\nManaCost:0\nTypes:Enchantment\n"
     "S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddKeyword$ Flying | CheckSVar$ X | SVarCompare$ GE1\n"
     "SVar:X:Count$ValidCommand Card.YouOwn\n"},
    // Devotion-threshold shape: a creature only while devotion to green and white is 7 or more.
    {"god", "Name:Test God\nManaCost:2 G W\nTypes:Legendary Enchantment Creature God\nPT:6/7\nK:Indestructible\n"
            "S:Mode$ Continuous | Affected$ Card.Self | RemoveType$ Creature | CheckSVar$ X | SVarCompare$ LT7\n"
            "SVar:X:Count$DevotionDual.Green.White\n"},
    // Same, with the opposite operator spelling: the static drops at 4 or more.
    {"lesser", "Name:Test Lesser\nManaCost:W\nTypes:Enchantment Creature God\nPT:2/2\n"
               "S:Mode$ Continuous | Affected$ Card.Self | RemoveType$ Creature | CheckSVar$ X | SVarCompare$ LE3\n"
               "SVar:X:Count$Devotion.White\n"},
    {"shrine", "Name:Test Shrine\nManaCost:G G W W\nTypes:Enchantment\n"},
    {"altar", "Name:Test Altar\nManaCost:2 G G\nTypes:Enchantment\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Bear", "Test God", "Test Lesser", "Test Shrine", "Test Altar", "Test Sigil",
                             "Test Cmd Svar", "Test Cmd Present", "Test Cmd Exile", "Test Cmd Count"}) {
        for (int i = 0; i < 6; ++i) {
            deck.addCard(name, "main");
        }
    }
    return deck.writeToString_Native().toStdString();
}

class ContinuousChecksvarTest : public ::testing::Test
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

    QStringList typesOf(const Server_Card *card)
    {
        return serverrules::factsOf(server.library, card, true).types;
    }
};

TEST_F(ContinuousChecksvarTest, DevotionDualGodFollowsItsDevotion)
{
    startGame();
    Server_Card *god = put(players[0], "Test God");
    ASSERT_NE(god, nullptr);
    // The god itself gives G and W: devotion 2, below 7, so it is only an enchantment. Losing the Creature type also
    // drops the creature subtype God (CR 205.1b), so "God" is absent here and present once the static stops applying.
    EXPECT_EQ(typesOf(god), (QStringList{"Legendary", "Enchantment"}));
    put(players[0], "Test Shrine"); // +4: 6
    EXPECT_FALSE(typesOf(god).contains("Creature"));
    Server_Card *altar = put(players[0], "Test Altar"); // +2 green: 8, the static drops
    EXPECT_EQ(typesOf(god), (QStringList{"Legendary", "Enchantment", "Creature", "God"}));
    // An opponent's permanents are not your devotion.
    put(players[1], "Test Shrine");
    EXPECT_TRUE(typesOf(god).contains("Creature"));
    // The count falls back below 7: the static applies again.
    GameEventStorage ges;
    CardToMove move;
    move.set_card_id(altar->getId());
    EXPECT_EQ(players[0]->moveCard(ges, zone(players[0], ZoneNames::TABLE), {&move}, zone(players[0], ZoneNames::GRAVE),
                                   0, 0),
              Response::RespOk);
    EXPECT_FALSE(typesOf(god).contains("Creature"));
}

TEST_F(ContinuousChecksvarTest, SingleColourLessOrEqualGate)
{
    startGame();
    Server_Card *lesser = put(players[0], "Test Lesser"); // W: devotion 1, LE3 holds, not a creature
    EXPECT_FALSE(typesOf(lesser).contains("Creature"));
    put(players[0], "Test Shrine"); // +2 white: 3, still LE3
    EXPECT_FALSE(typesOf(lesser).contains("Creature"));
    put(players[0], "Test Shrine"); // 5: above 3, the static drops
    EXPECT_TRUE(typesOf(lesser).contains("Creature"));
}

TEST_F(ContinuousChecksvarTest, CommandZoneSVarGateFollowsTheBoard)
{
    startGame(true); // commander rules: a card can enter the command zone (a known move bug otherwise)
    Server_Card *bear = put(players[0], "Test Bear");
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(put(players[0], "Test Cmd Svar", ZoneNames::COMMAND), nullptr);
    EXPECT_FALSE(combatKeywordsOf(server.library, bear).contains("Flying"));
    put(players[0], "Test Sigil");
    EXPECT_FALSE(combatKeywordsOf(server.library, bear).contains("Flying"));
    put(players[0], "Test Sigil"); // two artifacts: GE2 holds
    EXPECT_TRUE(combatKeywordsOf(server.library, bear).contains("Flying"));
}

TEST_F(ContinuousChecksvarTest, CommandZonePresenceGateFollowsTheBoard)
{
    startGame(true);
    Server_Card *bear = put(players[0], "Test Bear");
    ASSERT_NE(put(players[0], "Test Cmd Present", ZoneNames::COMMAND), nullptr);
    EXPECT_FALSE(combatKeywordsOf(server.library, bear).contains("Trample"));
    put(players[0], "Test Sigil");
    put(players[1], "Test Sigil"); // not yours: still one
    EXPECT_FALSE(combatKeywordsOf(server.library, bear).contains("Trample"));
    put(players[0], "Test Sigil");
    EXPECT_TRUE(combatKeywordsOf(server.library, bear).contains("Trample"));
}

TEST_F(ContinuousChecksvarTest, CommandZoneCountReadsEveryCommandZone)
{
    startGame(true);
    Server_Card *bear = put(players[0], "Test Bear");
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(put(players[0], "Test Cmd Count"), nullptr);
    EXPECT_FALSE(combatKeywordsOf(server.library, bear).contains("Flying"));
    // An opponent's command-zone card is not yours.
    ASSERT_NE(put(players[1], "Test Sigil", ZoneNames::COMMAND), nullptr);
    EXPECT_FALSE(combatKeywordsOf(server.library, bear).contains("Flying"));
    // Yours is counted, so the gate opens.
    Server_Card *mine = put(players[0], "Test Sigil", ZoneNames::COMMAND);
    ASSERT_NE(mine, nullptr);
    EXPECT_TRUE(combatKeywordsOf(server.library, bear).contains("Flying"));
    // Leaving the command zone closes it again.
    CardToMove move;
    move.set_card_id(mine->getId());
    GameEventStorage ges;
    ASSERT_EQ(players[0]->moveCard(ges, zone(players[0], ZoneNames::COMMAND), {&move},
                                   zone(players[0], ZoneNames::HAND), 0, 0),
              Response::RespOk);
    EXPECT_FALSE(combatKeywordsOf(server.library, bear).contains("Flying"));
}

TEST_F(ContinuousChecksvarTest, PresentZoneExileIsCounted)
{
    startGame(true);
    Server_Card *bear = put(players[0], "Test Bear");
    ASSERT_NE(put(players[0], "Test Cmd Exile", ZoneNames::COMMAND), nullptr);
    EXPECT_FALSE(combatKeywordsOf(server.library, bear).contains("Menace"));
    Server_Card *theirs = put(players[1], "Test Bear", ZoneNames::EXILE);
    ASSERT_NE(theirs, nullptr);
    EXPECT_TRUE(combatKeywordsOf(server.library, bear).contains("Menace"));
    // Leaving exile ends it.
    CardToMove move;
    move.set_card_id(theirs->getId());
    GameEventStorage ges;
    ASSERT_EQ(players[1]->moveCard(ges, zone(players[1], ZoneNames::EXILE), {&move}, zone(players[1], ZoneNames::GRAVE),
                                   0, 0),
              Response::RespOk);
    EXPECT_FALSE(combatKeywordsOf(server.library, bear).contains("Menace"));
}

} // namespace
