/** @file t8_438a_token_replace_controller_test.cpp
 *  @brief t8-438a: an Effect's `Type$ ReplaceController | NewController$ You` token line (Crafty Cutpurse) makes the
 *         tokens an opponent would create come under the Effect controller's control; undo removes them.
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

#include <QFile>
#include <QList>
#include <QProcessEnvironment>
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
#include <libcockatrice/rules/effects/effect_static.h>
#include <libcockatrice/rules/replacement_spec.h>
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
    {"clues2", "Name:Test Two Clues\nManaCost:2 U\nTypes:Sorcery\nA:SP$ Token | TokenScript$ c_a_clue_draw | "
               "TokenAmount$ 2\n"},
    // Crafty Cutpurse's Effect: tokens that would be created under an opponent's control come under mine.
    {"cutpurse", "Name:Test Cutpurse Effect\nManaCost:1 U\nTypes:Instant\nA:SP$ Effect | ReplacementEffects$ "
                 "OppCreatEnters | Duration$ EOT\n"
                 "SVar:OppCreatEnters:Event$ CreateToken | ActiveZones$ Command | ValidToken$ Card.OppCtrl | "
                 "ReplaceWith$ ETBYourCtrl | Layer$ Control | Description$ Tokens are created under your control.\n"
                 "SVar:ETBYourCtrl:DB$ ReplaceToken | Type$ ReplaceController | NewController$ You\n"},
    // A doubling Effect held by the same player: its `YouCtrl` check reads the new controller.
    {"doubler", "Name:Test Doubler Effect\nManaCost:1 U\nTypes:Instant\nA:SP$ Effect | ReplacementEffects$ "
                "TokenReplace | Duration$ EOT\n"
                "SVar:TokenReplace:Event$ CreateToken | ActiveZones$ Battlefield | ValidToken$ Card.YouCtrl | "
                "ReplaceWith$ DoubleToken | Description$ Doubling.\n"
                "SVar:DoubleToken:DB$ ReplaceToken | Type$ Amount\n"},
    // A permanent with a token line the server can't read, held by whoever controls it: it checks YouCtrl.
    {"unread", "Name:Test Unread Permanent\nManaCost:1 U\nTypes:Creature Bear\nPT:1/1\n"
               "R:Event$ CreateToken | ActiveZones$ Battlefield | ValidToken$ Card.YouCtrl | ReplaceWith$ Odd | "
               "Description$ Odd.\n"
               "SVar:Odd:DB$ ReplaceToken | Type$ Bogus\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    deck.addCard("Test Two Clues", "main");
    deck.addCard("Test Two Clues", "main");
    deck.addCard("Test Cutpurse Effect", "main");
    deck.addCard("Test Doubler Effect", "main");
    deck.addCard("Test Unread Permanent", "main");
    return deck.writeToString_Native().toStdString();
}

class T8438aTokenReplaceControllerTest : public ::testing::Test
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
        server.library.addTokenScript("c_a_clue_draw", "Name:Clue Token\nManaCost:no cost\nTypes:Artifact Clue\n"
                                                       "Oracle:{2}, Sacrifice this artifact: Draw a card.\n");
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

    static int tokenCount(Server_Player *player, const char *script = "c_a_clue_draw")
    {
        int n = 0;
        for (const Server_Card *card : zone(player, ZoneNames::TABLE)->getCards()) {
            n += card->getTokenScript() == QLatin1String(script) ? 1 : 0;
        }
        return n;
    }

    /// The reason of the first game-log notice in @p ges (empty when there is none).
    static QString noticeText(const GameEventStorage &ges)
    {
        for (const GameEventStorageItem *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                return QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason());
            }
        }
        return {};
    }

    /// Resolves a made-up Effect spell (Crafty Cutpurse's, by default).
    void resolveEffect(Server_Player *player, const QString &name = "Test Cutpurse Effect")
    {
        GameEventStorage ges;
        ASSERT_EQ(resolve(player, put(player, name, ZoneNames::STACK), ges), Response::RespOk);
    }

    /// The real script of a card, registered under its file name (false: no FORGE_CARDSFOLDER).
    bool loadReal(const char *file)
    {
        const QString folder = QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER");
        QFile f(folder + "/" + file);
        if (folder.isEmpty() || !f.open(QIODevice::ReadOnly)) {
            return false;
        }
        server.library.addScript(file, QString::fromUtf8(f.readAll()));
        return true;
    }
};

/// The line parses: the Command-zone Effect line with a controller body is a token line that moves control.
TEST(T8438aTokenReplaceControllerParse, ReplaceControllerIsATokenLineAndStrictAboutItsKeys)
{
    using rules::ReplacementSpec;
    rules::CardFace face;
    face.svars.insert("R", "DB$ ReplaceToken | Type$ ReplaceController | NewController$ You");
    auto parse = [&](const QString &line) { return ReplacementSpec::parse(face, rules::ScriptAbility::parse(line)); };
    const ReplacementSpec spec = parse("Event$ CreateToken | ActiveZones$ Command | ValidToken$ Card.OppCtrl | "
                                       "ReplaceWith$ R | Layer$ Control");
    EXPECT_EQ(spec.kind, ReplacementSpec::TokenAmountLine);
    EXPECT_TRUE(spec.tokenAmount.controllerYou);
    // Another new controller is not understood.
    face.svars.insert("R", "DB$ ReplaceToken | Type$ ReplaceController | NewController$ Opponent");
    EXPECT_EQ(parse("Event$ CreateToken | ActiveZones$ Command | ValidToken$ Card.OppCtrl | ReplaceWith$ R | "
                    "Layer$ Control")
                  .kind,
              ReplacementSpec::Unsupported);
    // A Command-zone line that doesn't move control stays unsupported.
    face.svars.insert("R", "DB$ ReplaceToken | Type$ Amount");
    EXPECT_EQ(parse("Event$ CreateToken | ActiveZones$ Command | ReplaceWith$ R").kind, ReplacementSpec::Unsupported);
}

/// An opponent's tokens come under the Effect controller's control while the Effect stands; undo removes them.
TEST_F(T8438aTokenReplaceControllerTest, AnOpponentsTokensComeUnderMyControlAndUndoRemovesThem)
{
    startGame();
    resolveEffect(players[0]);
    GameEventStorage tokenGes;
    ASSERT_EQ(resolve(players[1], put(players[1], "Test Two Clues", ZoneNames::STACK), tokenGes), Response::RespOk)
        << noticeText(tokenGes).toStdString();
    EXPECT_EQ(tokenCount(players[0]), 2);
    EXPECT_EQ(tokenCount(players[1]), 0);
    ASSERT_EQ(undoResolve(players[1], tokenGes), Response::RespOk);
    EXPECT_EQ(tokenCount(players[0]), 0);
    EXPECT_EQ(tokenCount(players[1]), 0);
}

/// "Under an opponent's control" only: my own tokens stay mine.
TEST_F(T8438aTokenReplaceControllerTest, MyOwnTokensStayMine)
{
    startGame();
    resolveEffect(players[0]);
    GameEventStorage tokenGes;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Two Clues", ZoneNames::STACK), tokenGes), Response::RespOk);
    EXPECT_EQ(tokenCount(players[0]), 2);
    EXPECT_EQ(tokenCount(players[1]), 0);
}

/// The new controller's own doubling line applies to the tokens that moved to them (rules: the controller is known).
TEST_F(T8438aTokenReplaceControllerTest, TheNewControllersDoublingLineThenApplies)
{
    startGame();
    resolveEffect(players[0]);
    resolveEffect(players[0], "Test Doubler Effect");
    GameEventStorage tokenGes;
    ASSERT_EQ(resolve(players[1], put(players[1], "Test Two Clues", ZoneNames::STACK), tokenGes), Response::RespOk)
        << noticeText(tokenGes).toStdString();
    EXPECT_EQ(tokenCount(players[0]), 4);
    EXPECT_EQ(tokenCount(players[1]), 0);
}

/// Two players' Effects both moving the same tokens is the creating player's order choice: the effect stays manual.
TEST_F(T8438aTokenReplaceControllerTest, TwoDifferentNewControllersStayManual)
{
    startGame();
    resolveEffect(players[0]);
    resolveEffect(players[2]);
    GameEventStorage tokenGes;
    EXPECT_NE(resolve(players[1], put(players[1], "Test Two Clues", ZoneNames::STACK), tokenGes), Response::RespOk);
    EXPECT_EQ(tokenCount(players[0]) + tokenCount(players[1]) + tokenCount(players[2]), 0);
}

/// MTG 616.1: the creating player's own doubling line competes with the controller change: manual, nothing created.
TEST_F(T8438aTokenReplaceControllerTest, TheCreatingPlayersDoublingLineStaysManual)
{
    startGame();
    resolveEffect(players[0]);
    resolveEffect(players[1], "Test Doubler Effect");
    GameEventStorage tokenGes;
    EXPECT_NE(resolve(players[1], put(players[1], "Test Two Clues", ZoneNames::STACK), tokenGes), Response::RespOk);
    EXPECT_EQ(tokenCount(players[0]) + tokenCount(players[1]) + tokenCount(players[2]), 0);
}

/// An unreadable token line the new controller holds (it checks YouCtrl) is judged as their tokens: manual.
TEST_F(T8438aTokenReplaceControllerTest, TheNewControllersUnreadableLineStaysManual)
{
    startGame();
    resolveEffect(players[0]);
    put(players[0], "Test Unread Permanent");
    GameEventStorage tokenGes;
    EXPECT_NE(resolve(players[1], put(players[1], "Test Two Clues", ZoneNames::STACK), tokenGes), Response::RespOk);
    EXPECT_EQ(tokenCount(players[0]) + tokenCount(players[1]) + tokenCount(players[2]), 0);
}

} // namespace
