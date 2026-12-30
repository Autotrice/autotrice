/** @file t8_112_replacement_bodies_createtoken_test.cpp
 *  @brief t8-112 (Replacement bodies: CreateToken): a token-doubling replacement line held by an Effect (not a
 *         permanent) applies to the tokens its controller creates (Kaya, Geist Hunter's -2). The Effect's line is
 *         kept by EffectStaticSpec and read by the server's token count and token plan. Made-up scripts, plus a
 *         check of the real Kaya script when FORGE_CARDSFOLDER is set.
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
    // Kaya, Geist Hunter's -2: an Effect holding the token-doubling replacement.
    {"kayaEffect", "Name:Test Kaya Effect\nManaCost:1 U\nTypes:Instant\nA:SP$ Effect | ReplacementEffects$ "
                   "TokenReplace | Duration$ EOT\n"
                   "SVar:TokenReplace:Event$ CreateToken | ActiveZones$ Battlefield | ValidToken$ Card.YouCtrl | "
                   "ReplaceWith$ DoubleToken | Description$ If one or more tokens would be created under your "
                   "control, twice that many of those tokens are created instead.\n"
                   "SVar:DoubleToken:DB$ ReplaceToken | Type$ Amount\n"},
    // The same line on an Effect controlled by another player.
    {"kayaEffectOtherPlayer", "Name:Test Other Kaya Effect\nManaCost:1 U\nTypes:Instant\nA:SP$ Effect | "
                              "ReplacementEffects$ TokenReplace | Duration$ EOT\n"
                              "SVar:TokenReplace:Event$ CreateToken | ActiveZones$ Battlefield | ValidToken$ "
                              "Card.YouCtrl | ReplaceWith$ DoubleToken | Description$ Doubling.\n"
                              "SVar:DoubleToken:DB$ ReplaceToken | Type$ Amount\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    deck.addCard("Test Two Clues", "main");
    deck.addCard("Test Two Clues", "main");
    deck.addCard("Test Kaya Effect", "main");
    deck.addCard("Test Kaya Effect", "main");
    deck.addCard("Test Other Kaya Effect", "main");
    return deck.writeToString_Native().toStdString();
}

class T8112ReplacementBodiesCreatetokenTest : public ::testing::Test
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

    /// Resolves the made-up Effect spell that holds Kaya's doubling line.
    void resolveDoubler(Server_Player *player, const QString &name = "Test Kaya Effect")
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

/// Kaya's real replacement line is a permanent-less (`Effect`-held) doubling: EffectStaticSpec keeps it.
TEST_F(T8112ReplacementBodiesCreatetokenTest, KayasRealDoublingLineIsKeptByTheEffectStaticSpec)
{
    if (!loadReal("k/kaya_geist_hunter.txt")) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    const rules::CardScriptLibrary::Lookup found = server.library.find(QStringLiteral("Kaya, Geist Hunter"));
    ASSERT_TRUE(found);
    const rules::CardFace &face = found.script->faces[0];
    ASSERT_TRUE(face.svars.contains(QStringLiteral("TokenReplace")));
    const rules::EffectStaticSpec spec = rules::EffectStaticSpec::parse(
        rules::ScriptAbility::parse(QStringLiteral("SP$ Effect | ReplacementEffects$ TokenReplace")), face.svars);
    EXPECT_TRUE(spec.supported()) << spec.reasons.join(",").toStdString().c_str();
    EXPECT_EQ(spec.replacements, QStringList{QStringLiteral("TokenReplace")});
}

/// A token line held by a permanent is not the only shape: the same line on an Effect is applied too.
TEST_F(T8112ReplacementBodiesCreatetokenTest, AnEffectsDoublingLineDoublesTheTokensAndUndoRemovesThem)
{
    startGame();
    resolveDoubler(players[0]);
    GameEventStorage tokenGes;
    EXPECT_EQ(resolve(players[0], put(players[0], "Test Two Clues", ZoneNames::STACK), tokenGes), Response::RespOk)
        << noticeText(tokenGes).toStdString();
    EXPECT_EQ(tokenCount(players[0]), 4);
    ASSERT_EQ(undoResolve(players[0], tokenGes), Response::RespOk);
    EXPECT_EQ(tokenCount(players[0]), 0);
}

/// ValidToken$ Card.YouCtrl is read from the Effect's controller: another player's Effect does not double mine.
TEST_F(T8112ReplacementBodiesCreatetokenTest, AnOpponentsEffectDoesNotDoubleMyTokens)
{
    startGame();
    resolveDoubler(players[1], "Test Other Kaya Effect");
    GameEventStorage tokenGes;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Two Clues", ZoneNames::STACK), tokenGes), Response::RespOk);
    EXPECT_EQ(tokenCount(players[0]), 2);
}

} // namespace
