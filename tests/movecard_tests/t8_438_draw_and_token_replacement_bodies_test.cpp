/** @file t8_438_draw_and_token_replacement_bodies_test.cpp
 *  @brief t8-438: "you may instead" token replacement lines (Flitwing, Jinnie Fay) ask the creating player, and an
 *         `IsPresent$ Card.Self+IsSolved` added-token line (Case of the Pilfered Proof) applies once solved. Real
 *         Forge scripts; skipped without FORGE_CARDSFOLDER.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_combat.h"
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
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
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
    {"clues2", "Name:Test Two Clues\nManaCost:2 U\nTypes:Sorcery\nA:SP$ Token | TokenScript$ c_a_clue_draw | "
               "TokenAmount$ 2\n"},
    {"cats2", "Name:Test Two Cats\nManaCost:2 G\nTypes:Sorcery\nA:SP$ Token | TokenScript$ g_2_2_cat_haste | "
              "TokenAmount$ 2\n"},
    {"atkcats2", "Name:Test Attacking Cats\nManaCost:2 G\nTypes:Sorcery\nA:SP$ Token | TokenScript$ g_2_2_cat_haste | "
                 "TokenAmount$ 2 | TokenTapped$ True | TokenAttacking$ True\n"},
};

std::string makeDeck(const QString &extra)
{
    DeckList deck;
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (int i = 0; i < 3; ++i) {
        deck.addCard("Test Two Clues", "main");
        deck.addCard("Test Two Cats", "main");
        deck.addCard("Test Attacking Cats", "main");
    }
    deck.addCard(extra, "main");
    return deck.writeToString_Native().toStdString();
}

class T8438DrawAndTokenReplacementBodiesTest : public ::testing::Test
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
        server.library.addTokenScript("g_2_2_cat_haste", "Name:Cat Token\nManaCost:no cost\nTypes:Creature Cat\n"
                                                         "Colors:green\nPT:2/2\nK:Haste\nOracle:Haste\n");
        server.library.addTokenScript("g_3_1_dog_vigilance", "Name:Dog Token\nManaCost:no cost\n"
                                                             "Types:Creature Dog\nColors:green\nPT:3/1\n"
                                                             "K:Vigilance\nOracle:Vigilance\n");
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

    void startGame(const QString &extra)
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
            cmd.set_deck(makeDeck(extra));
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

    static int tokenCount(Server_Player *player, const char *script)
    {
        int n = 0;
        for (const Server_Card *card : zone(player, ZoneNames::TABLE)->getCards()) {
            n += card->getTokenScript() == QLatin1String(script) ? 1 : 0;
        }
        return n;
    }

    static int clues(Server_Player *player)
    {
        return tokenCount(player, "c_a_clue_draw");
    }

    static Event_PromptRequest promptOf(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_PromptRequest::ext) &&
                !item->getRecipients().testFlag(GameEventStorageItem::SendToOthers)) {
                return event.GetExtension(Event_PromptRequest::ext);
            }
        }
        return {};
    }

    static Response::ResponseCode
    answer(Server_Player *player, const Event_PromptRequest &request, unsigned option, GameEventStorage &ges)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(request.prompt().prompt_id());
        cmd.add_option(option);
        ResponseContainer rc(0);
        return player->cmdPromptResponse(cmd, rc, ges);
    }

    /// The real script of a card under @p folder, registered under its file name.
    void loadReal(const char *file)
    {
        QFile f(QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER") + "/" + file);
        ASSERT_TRUE(f.open(QIODevice::ReadOnly)) << file;
        server.library.addScript(file, QString::fromUtf8(f.readAll()));
    }

    /// Starts a game with the real card @p name (from @p file) on the battlefield of player A.
    Server_Card *startWith(const char *file, const QString &name)
    {
        loadReal(file);
        startGame(name);
        return put(players[0], name);
    }

    /// Resolves the two-Clue sorcery for player A and returns the question it asks.
    Event_PromptRequest askForClues(GameEventStorage &ges)
    {
        EXPECT_EQ(resolve(players[0], put(players[0], "Test Two Clues", ZoneNames::STACK), ges), Response::RespOk)
            << noticeText(ges).toStdString();
        return promptOf(ges);
    }
};

#define REQUIRE_CARDS()                                                                                                \
    if (QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER").isEmpty()) {                               \
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";                                                                   \
    }

/// The three cards' replacement lines are read, so none of them leaves a manual reason.
TEST_F(T8438DrawAndTokenReplacementBodiesTest, TheRealTokenReplacementLinesAreSupported)
{
    REQUIRE_CARDS();
    const QString folder = QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER");
    for (const char *file :
         {"c/case_of_the_pilfered_proof", "f/flitwing_lyev_detective", "j/jinnie_fay_jetmirs_second"}) {
        QFile f(folder + "/" + file + ".txt");
        ASSERT_TRUE(f.open(QIODevice::ReadOnly)) << file;
        const auto script = rules::CardScript::parse(QString::fromUtf8(f.readAll()));
        const auto support = rules::checkSupport(script.faces[0]);
        QStringList all = support.vetoReasons;
        for (const auto &ability : support.abilities) {
            all += ability.reasons;
        }
        EXPECT_TRUE(all.isEmpty()) << file << ": " << all.join(",").toStdString();
    }
}

TEST_F(T8438DrawAndTokenReplacementBodiesTest, FlitwingAcceptedMakesCluesInsteadAndUndoRemovesThem)
{
    REQUIRE_CARDS();
    startWith("f/flitwing_lyev_detective.txt", "Flitwing, Lyev Detective");
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Two Cats", ZoneNames::STACK), ges), Response::RespOk);
    const Event_PromptRequest request = promptOf(ges);
    ASSERT_TRUE(request.has_prompt()) << noticeText(ges).toStdString();
    EXPECT_EQ(request.prompt().kind(), ServerInfo_Prompt::CONFIRM);
    EXPECT_EQ(clues(players[0]), 0);
    GameEventStorage answered;
    ASSERT_EQ(answer(players[0], request, 0, answered), Response::RespOk);
    EXPECT_EQ(clues(players[0]), 2);
    EXPECT_EQ(tokenCount(players[0], "g_2_2_cat_haste"), 0);
    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_EQ(clues(players[0]), 0);
}

TEST_F(T8438DrawAndTokenReplacementBodiesTest, FlitwingDeclinedMakesTheOriginalTokens)
{
    REQUIRE_CARDS();
    startWith("f/flitwing_lyev_detective.txt", "Flitwing, Lyev Detective");
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Two Cats", ZoneNames::STACK), ges), Response::RespOk);
    const Event_PromptRequest request = promptOf(ges);
    ASSERT_TRUE(request.has_prompt()) << noticeText(ges).toStdString();
    GameEventStorage answered;
    ASSERT_EQ(answer(players[0], request, 1, answered), Response::RespOk);
    EXPECT_EQ(tokenCount(players[0], "g_2_2_cat_haste"), 2);
    EXPECT_EQ(clues(players[0]), 0);
}

TEST_F(T8438DrawAndTokenReplacementBodiesTest, JinnieFayOffersCatsOrDogs)
{
    REQUIRE_CARDS();
    startWith("j/jinnie_fay_jetmirs_second.txt", "Jinnie Fay, Jetmir's Second");
    GameEventStorage ges;
    const Event_PromptRequest request = askForClues(ges);
    ASSERT_TRUE(request.has_prompt()) << noticeText(ges).toStdString();
    ASSERT_EQ(request.prompt().options_size(), 3);
    GameEventStorage answered;
    ASSERT_EQ(answer(players[0], request, 2, answered), Response::RespOk);
    EXPECT_EQ(tokenCount(players[0], "g_3_1_dog_vigilance"), 2);
    EXPECT_EQ(clues(players[0]), 0);
    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_EQ(tokenCount(players[0], "g_3_1_dog_vigilance"), 0);
}

TEST_F(T8438DrawAndTokenReplacementBodiesTest, JinnieFayDoesNotAskForAnOpponentsTokens)
{
    REQUIRE_CARDS();
    startWith("j/jinnie_fay_jetmirs_second.txt", "Jinnie Fay, Jetmir's Second");
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[1], put(players[1], "Test Two Clues", ZoneNames::STACK), ges), Response::RespOk);
    EXPECT_FALSE(promptOf(ges).has_prompt());
    EXPECT_EQ(clues(players[1]), 2);
}

TEST_F(T8438DrawAndTokenReplacementBodiesTest, TheCaseAddsAClueOnlyOnceSolved)
{
    REQUIRE_CARDS();
    Server_Card *holder = startWith("c/case_of_the_pilfered_proof.txt", "Case of the Pilfered Proof");
    GameEventStorage unsolved;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Two Cats", ZoneNames::STACK), unsolved), Response::RespOk)
        << noticeText(unsolved).toStdString();
    EXPECT_EQ(clues(players[0]), 0);
    EXPECT_EQ(tokenCount(players[0], "g_2_2_cat_haste"), 2);
    holder->setSolved(true);
    GameEventStorage solved;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Two Cats", ZoneNames::STACK), solved), Response::RespOk)
        << noticeText(solved).toStdString();
    EXPECT_EQ(clues(players[0]), 1);
    EXPECT_EQ(tokenCount(players[0], "g_2_2_cat_haste"), 4);
    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_EQ(clues(players[0]), 0);
    EXPECT_EQ(tokenCount(players[0], "g_2_2_cat_haste"), 2);
}

/// Puts a Test Bear into the combat of player A's declare attackers step, attacking player B.
void declareBear(Server_Game *game, Server_Player *attacker, Server_Card *bear, int defender)
{
    game->setActivePhase(5); // declare attackers
    Command_DeclareAttacker declare;
    declare.set_card_id(bear->getId());
    declare.set_defender_player_id(defender);
    declare.set_defender_card_id(-1);
    ResponseContainer rc(0);
    GameEventStorage declareGes;
    ASSERT_EQ(attacker->cmdDeclareAttacker(declare, rc, declareGes), Response::RespOk);
    Command_ConfirmCombat confirm;
    confirm.set_step(Command_ConfirmCombat::ATTACKERS);
    confirm.set_unconfirm(false);
    GameEventStorage confirmGes;
    ASSERT_EQ(attacker->cmdConfirmCombat(confirm, rc, confirmGes), Response::RespOk);
}

/// MTG 506.3a: only creatures can attack. Tokens that would enter tapped and attacking and become Clues under
/// Flitwing's replacement are created, but not attacking; the declined path still attacks with the Cats.
TEST_F(T8438DrawAndTokenReplacementBodiesTest, FlitwingCluesFromAttackingTokensDoNotAttackAndUndoRestoresCombat)
{
    REQUIRE_CARDS();
    startWith("f/flitwing_lyev_detective.txt", "Flitwing, Lyev Detective");
    Server_Card *bear = put(players[0], "Test Bear");
    declareBear(game, players[0], bear, players[1]->getPlayerId());
    ASSERT_EQ(game->getCombat().getAttacks().size(), 1);

    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Attacking Cats", ZoneNames::STACK), ges), Response::RespOk);
    Event_PromptRequest request = promptOf(ges);
    ASSERT_TRUE(request.has_prompt()) << noticeText(ges).toStdString();
    GameEventStorage answered;
    ASSERT_EQ(answer(players[0], request, 0, answered), Response::RespOk);
    request = promptOf(answered);
    if (request.has_prompt()) { // the Clues are made after the player says whom the tokens would have attacked
        GameEventStorage chosen;
        ASSERT_EQ(answer(players[0], request, 0, chosen), Response::RespOk);
    }
    ASSERT_EQ(clues(players[0]), 2);
    EXPECT_EQ(tokenCount(players[0], "g_2_2_cat_haste"), 0);
    for (const Server_Card *card : zone(players[0], ZoneNames::TABLE)->getCards()) {
        if (card->getTokenScript() == QLatin1String("c_a_clue_draw")) {
            EXPECT_FALSE(card->getAttacking()) << "a Clue can't attack (506.3a)";
            EXPECT_TRUE(card->getTapped()) << "the tapped part of the instruction still applies";
        }
    }
    EXPECT_EQ(game->getCombat().getAttacks().size(), 1) << "only the declared Bear is in combat";

    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_EQ(clues(players[0]), 0);
    EXPECT_EQ(game->getCombat().getAttacks().size(), 1);
    EXPECT_TRUE(bear->getAttacking());
}

TEST_F(T8438DrawAndTokenReplacementBodiesTest, FlitwingDeclinedStillLetsCreatureTokensAttack)
{
    REQUIRE_CARDS();
    startWith("f/flitwing_lyev_detective.txt", "Flitwing, Lyev Detective");
    Server_Card *bear = put(players[0], "Test Bear");
    declareBear(game, players[0], bear, players[1]->getPlayerId());

    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Attacking Cats", ZoneNames::STACK), ges), Response::RespOk);
    Event_PromptRequest request = promptOf(ges);
    ASSERT_TRUE(request.has_prompt()) << noticeText(ges).toStdString();
    GameEventStorage answered;
    ASSERT_EQ(answer(players[0], request, 1, answered), Response::RespOk);
    request = promptOf(answered);
    if (request.has_prompt()) {
        GameEventStorage chosen;
        ASSERT_EQ(answer(players[0], request, 0, chosen), Response::RespOk);
    }
    EXPECT_EQ(clues(players[0]), 0);
    ASSERT_EQ(tokenCount(players[0], "g_2_2_cat_haste"), 2);
    int attacking = 0;
    for (const Server_Card *card : zone(players[0], ZoneNames::TABLE)->getCards()) {
        if (card->getTokenScript() == QLatin1String("g_2_2_cat_haste")) {
            attacking += card->getAttacking() ? 1 : 0;
        }
    }
    EXPECT_EQ(attacking, 2);
    EXPECT_EQ(game->getCombat().getAttacks().size(), 3);
    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_EQ(tokenCount(players[0], "g_2_2_cat_haste"), 0);
    EXPECT_EQ(game->getCombat().getAttacks().size(), 1);
}

} // namespace
