/** @file t8_610_repeat_loops_reading_the_previous_iteration_test.cpp
 *  @brief T8-610: a later RepeatEach that counts the cards each player revealed in an earlier one. Real scripts.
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
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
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
    {"plains", "Name:Test Plains\nTypes:Basic Land Plains\n"},
    {"ox", "Name:Test Ox\nManaCost:2 G\nTypes:Creature Ox\nPT:2/4\n"},
};

QString read(const QString &path)
{
    QFile f(path);
    EXPECT_TRUE(f.open(QIODevice::ReadOnly)) << path.toStdString();
    return QString::fromUtf8(f.readAll());
}

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Test Plains", "main");
    }
    for (int i = 0; i < 6; ++i) {
        deck.addCard("Test Ox", "main");
    }
    for (const char *name : {"Kamahl's Summons", "March of Souls"}) {
        deck.addCard(name, "main");
    }
    return deck.writeToString_Native().toStdString();
}

class T8610Test : public ::testing::Test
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
        const QString folder = QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER");
        if (folder.isEmpty()) {
            GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
        }
        for (const char *file : {"k/kamahls_summons.txt", "m/march_of_souls.txt"}) {
            server.library.addScript(file, read(folder + "/" + file));
        }
        for (const char *token : {"g_2_2_bear", "w_1_1_spirit_flying"}) {
            server.library.addTokenScript(token, read(folder + "/../tokenscripts/" + token + ".txt"));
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

    /// Answers each player's reveal with the first `picks[seat]` offered cards.
    void answerReveals(const int (&picks)[3])
    {
        for (int guard = 0; guard < 6 && game->getPendingResolve(); ++guard) {
            const PendingResolve *pending = game->getPendingResolve();
            int seat = -1;
            for (int i = 0; i < 3; ++i) {
                if (players[i]->getPlayerId() == pending->responderId) {
                    seat = i;
                }
            }
            ASSERT_GE(seat, 0);
            Command_PromptResponse cmd;
            cmd.set_prompt_id(pending->promptId);
            for (int i = 0; i < picks[seat]; ++i) {
                cmd.add_option(i);
            }
            GameEventStorage ges;
            ResponseContainer rc(0);
            ASSERT_EQ(players[seat]->cmdPromptResponse(cmd, rc, ges), Response::RespOk);
            ges.sendToGame(game);
        }
        ASSERT_EQ(game->getPendingResolve(), nullptr);
    }

    /// Puts every Ox of the player's hand and library back where the test wants them: `count` in hand.
    static void oxenInHand(Server_Player *player, int count)
    {
        int held = 0;
        for (const Server_Card *card : zone(player, ZoneNames::HAND)->getCards()) {
            held += card->getName() == QStringLiteral("Test Ox");
        }
        ASSERT_LE(held, count) << "the opening hand already holds more";
        for (; held < count; ++held) {
            put(player, "Test Ox", ZoneNames::HAND);
        }
    }

    static int tokens(Server_Player *player, const QString &name)
    {
        int n = 0;
        for (const Server_Card *card : zone(player, ZoneNames::TABLE)->getCards()) {
            n += card->getName() == name;
        }
        return n;
    }
};

TEST_F(T8610Test, KamahlsSummonsMakesABearForEachCardThatPlayerRevealed)
{
    startGame();
    Server_Player *p = players[0];
    oxenInHand(players[0], 2);
    oxenInHand(players[1], 3);
    Server_Card *spell = put(p, "Kamahl's Summons", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    const int hand1 = zone(players[1], ZoneNames::HAND)->getCards().size();

    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);
    ges.sendToGame(game);
    answerReveals({2, 1, 0});

    EXPECT_EQ(tokens(players[0], "Bear Token"), 2);
    EXPECT_EQ(tokens(players[1], "Bear Token"), 1) << "only the cards revealed, not the whole hand";
    EXPECT_EQ(tokens(players[2], "Bear Token"), 0);
    EXPECT_EQ(zone(players[1], ZoneNames::HAND)->getCards().size(), hand1);

    GameEventStorage undo;
    ASSERT_EQ(undoResolve(p, undo), Response::RespOk);
    for (Server_Player *each : players) {
        EXPECT_EQ(tokens(each, "Bear Token"), 0);
    }
}

TEST_F(T8610Test, KamahlsSummonsWithNothingRevealedMakesNoBears)
{
    startGame();
    Server_Player *p = players[0];
    oxenInHand(players[0], 1);
    Server_Card *spell = put(p, "Kamahl's Summons", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);
    ges.sendToGame(game);
    answerReveals({0, 0, 0});
    for (Server_Player *each : players) {
        EXPECT_EQ(tokens(each, "Bear Token"), 0);
    }
}

TEST_F(T8610Test, MarchOfSoulsGivesEachControllerASpiritForEachCreatureDestroyed)
{
    startGame();
    Server_Player *p = players[0];
    put(players[0], "Test Ox");
    put(players[1], "Test Ox");
    put(players[1], "Test Ox");
    Server_Card *spell = put(p, "March of Souls", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);
    EXPECT_EQ(tokens(players[0], "Spirit Token"), 1);
    EXPECT_EQ(tokens(players[1], "Spirit Token"), 2);
    EXPECT_EQ(tokens(players[2], "Spirit Token"), 0);
}

} // namespace

// A link of the pass that writes a hand makes the next pass's count stale, so the loop stays manual.
TEST(T8610Support, ADiscardBeforeTheRevealedCardCountStaysManual)
{
    const auto face = rules::CardScript::parse(
                          QStringLiteral("Name:Test\nManaCost:G\nTypes:Sorcery\n"
                                         "A:SP$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ DBDiscard\n"
                                         "SVar:DBDiscard:DB$ Discard | Defined$ Player.IsRemembered | Mode$ Hand | "
                                         "SubAbility$ DBToken\n"
                                         "SVar:DBToken:DB$ Token | TokenAmount$ X | TokenScript$ g_2_2_bear | "
                                         "TokenOwner$ Player.IsRemembered\n"
                                         "SVar:X:Count$ValidHand Card.IsRemembered+RememberedPlayerCtrl\n"))
                          .faces.at(0);
    QStringList reasons;
    for (const auto &ability : rules::checkSupport(face).abilities) {
        reasons += ability.reasons;
    }
    EXPECT_TRUE(reasons.contains(QStringLiteral("repeat:Token.TokenAmount.after-iteration")))
        << reasons.join(' ').toStdString();
}
