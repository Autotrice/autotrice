/** @file t8_1032_goblin_welder_branch_condition_test.cpp
 *  @brief t8-1032: Goblin Welder, Branch condition SVar summing Remembered/Imprinted sharesControllerWith counts:
 * t8-1032: Goblin Welder, Branch condition SVar summing Remembered/Imprinted sharesControllerWith counts The support
 * test reads the real Forge script; the game tests use it with made-up artifacts.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_arrow.h"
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
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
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

QString welderText();

const char *kScripts[][2] = {
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"relic", "Name:Test Relic\nManaCost:1\nTypes:Artifact\n"},
    {"idol", "Name:Test Idol\nManaCost:2\nTypes:Artifact\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 6; ++i) {
        deck.addCard("Goblin Welder", "main");
        deck.addCard("Test Relic", "main");
        deck.addCard("Test Idol", "main");
        deck.addCard("Test Bear", "main");
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class T81032GoblinWelderBranchConditionTest : public ::testing::Test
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
        const QString welder = welderText();
        if (welder.isEmpty()) {
            GTEST_SKIP() << "Forge cardsfolder not found; set FORGE_CARDSFOLDER";
        }
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        server.library.addScript("goblin_welder", welder.toStdString().c_str());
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

    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *spell, const Server_Card *card)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(spell->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(card->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(card->getZone()->getName().toStdString());
        cmd.set_target_card_id(card->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    /// Activates the Welder's ability (index 1) with the two targets; returns the stack token.
    Server_Card *activateWelder(Server_Card *welder, const Server_Card *artifact, const Server_Card *yardCard)
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(welder->getId());
        cmd.set_ability_index(0);
        cmd.set_pay_cost(false);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(players[0]->cmdActivateAbility(cmd, rc, ges), Response::RespOk);
        const QList<Server_Card *> stack = zone(players[0], ZoneNames::STACK)->getCards();
        Server_Card *token = stack.isEmpty() ? nullptr : stack.last();
        if (token) {
            EXPECT_EQ(arrow(players[0], token, artifact), Response::RespOk);
            EXPECT_EQ(arrow(players[0], token, yardCard), Response::RespOk);
        }
        return token;
    }

    static bool contains(Server_Player *player, const char *zoneName, const Server_Card *card)
    {
        return zone(player, zoneName)->getCards().contains(const_cast<Server_Card *>(card));
    }
};

QString welderText()
{
    const QString dir = QProcessEnvironment::systemEnvironment().value(QStringLiteral("FORGE_CARDSFOLDER"));
    if (dir.isEmpty()) {
        return {};
    }
    QFile f(dir + QStringLiteral("/g/goblin_welder.txt"));
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text)) {
        return {};
    }
    return QString::fromUtf8(f.readAll());
}

QString refusalOf(const GameEventStorage &ges)
{
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_GameLogNotice::ext) &&
            event.GetExtension(Event_GameLogNotice::ext).notice_type() == Event_GameLogNotice::RESOLVE_REFUSED) {
            return QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason());
        }
    }
    return {};
}

QStringList reasonsOf(const QString &text)
{
    const rules::CardScript script = rules::CardScript::parse(text);
    QStringList all;
    for (const auto &ability : rules::checkSupport(script.faces.first()).abilities) {
        all << ability.reasons;
    }
    return all;
}

TEST(T81032GoblinWelderSupport, RealScriptIsSupported)
{
    const QString text = welderText();
    if (text.isEmpty()) {
        GTEST_SKIP() << "Forge cardsfolder not found; set FORGE_CARDSFOLDER";
    }
    const QStringList reasons = reasonsOf(text);
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(' ').toStdString();
}

TEST_F(T81032GoblinWelderBranchConditionTest, SacrificesTheArtifactAndReturnsTheGraveyardCard)
{
    startGame();
    Server_Card *welder = put(players[0], "Goblin Welder");
    Server_Card *relic = put(players[0], "Test Relic");
    Server_Card *idol = put(players[0], "Test Idol", ZoneNames::GRAVE);
    ASSERT_NE(welder, nullptr);
    ASSERT_NE(relic, nullptr);
    ASSERT_NE(idol, nullptr);
    Server_Card *token = activateWelder(welder, relic, idol);
    ASSERT_NE(token, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], token, ges), Response::RespOk);
    EXPECT_FALSE(contains(players[0], ZoneNames::TABLE, relic));
    EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().size(), 1);
    EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().first()->getName(), QStringLiteral("Test Relic"));
    int idols = 0;
    for (const Server_Card *c : zone(players[0], ZoneNames::TABLE)->getCards()) {
        idols += c->getName() == QStringLiteral("Test Idol") ? 1 : 0;
    }
    EXPECT_EQ(idols, 1);

    // Undo is symmetric: the relic is back on the table and the idol back in the graveyard.
    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
    int relics = 0;
    for (const Server_Card *c : zone(players[0], ZoneNames::TABLE)->getCards()) {
        relics += c->getName() == QStringLiteral("Test Relic") ? 1 : 0;
        EXPECT_NE(c->getName(), QStringLiteral("Test Idol"));
    }
    EXPECT_EQ(relics, 1);
    ASSERT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().size(), 1);
    EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().first()->getName(), QStringLiteral("Test Idol"));
}

TEST_F(T81032GoblinWelderBranchConditionTest, OpponentsArtifactWithOpponentsGraveyardCardWorks)
{
    startGame();
    Server_Card *welder = put(players[0], "Goblin Welder");
    Server_Card *relic = put(players[1], "Test Relic");
    Server_Card *idol = put(players[1], "Test Idol", ZoneNames::GRAVE);
    Server_Card *token = activateWelder(welder, relic, idol);
    ASSERT_NE(token, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], token, ges), Response::RespOk);
    EXPECT_FALSE(contains(players[1], ZoneNames::TABLE, relic));
    EXPECT_FALSE(contains(players[1], ZoneNames::GRAVE, idol));
    int idols = 0;
    for (const Server_Card *c : zone(players[1], ZoneNames::TABLE)->getCards()) {
        idols += c->getName() == QStringLiteral("Test Idol") ? 1 : 0;
    }
    EXPECT_EQ(idols, 1);
}

TEST_F(T81032GoblinWelderBranchConditionTest, SecondTargetLeavingTheGraveyardDoesNothing)
{
    startGame();
    Server_Card *welder = put(players[0], "Goblin Welder");
    Server_Card *relic = put(players[0], "Test Relic");
    Server_Card *idol = put(players[0], "Test Idol", ZoneNames::GRAVE);
    Server_Card *token = activateWelder(welder, relic, idol);
    ASSERT_NE(token, nullptr);
    // In response the graveyard card is exiled.
    {
        CardToMove move;
        move.set_card_id(idol->getId());
        GameEventStorage ges;
        ASSERT_EQ(players[0]->moveCard(ges, zone(players[0], ZoneNames::GRAVE), {&move},
                                       zone(players[0], ZoneNames::EXILE), 0, 0),
                  Response::RespOk);
    }
    GameEventStorage ges;
    // CR 608.2b and the Welder ruling: with one target gone the ability resolves and does nothing.
    EXPECT_EQ(resolve(players[0], token, ges), Response::RespOk);
    EXPECT_TRUE(contains(players[0], ZoneNames::TABLE, relic));
    EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().size(), 0);
    // Undo is symmetric: nothing moved, so nothing comes back or goes away.
    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
    EXPECT_TRUE(contains(players[0], ZoneNames::TABLE, relic));
    EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().size(), 0);
    EXPECT_TRUE(contains(players[0], ZoneNames::EXILE, idol));
}

TEST_F(T81032GoblinWelderBranchConditionTest, GraveyardCardOfAnotherControllerNeverResolves)
{
    startGame();
    Server_Card *welder = put(players[0], "Goblin Welder");
    Server_Card *relic = put(players[0], "Test Relic");
    Server_Card *idol = put(players[1], "Test Idol", ZoneNames::GRAVE);
    Command_ActivateAbility cmd;
    cmd.set_card_id(welder->getId());
    cmd.set_ability_index(0);
    cmd.set_pay_cost(false);
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdActivateAbility(cmd, rc, ges), Response::RespOk);
    Server_Card *token = zone(players[0], ZoneNames::STACK)->getCards().last();
    ASSERT_EQ(arrow(players[0], token, relic), Response::RespOk);
    // The arrow itself is accepted; the second target's controller differs from the first target's
    // (ParentTargetedController), so the resolve is the refusal and nothing moves.
    ASSERT_EQ(arrow(players[0], token, idol), Response::RespOk);
    GameEventStorage res;
    EXPECT_NE(resolve(players[0], token, res), Response::RespOk);
    EXPECT_TRUE(refusalOf(res).contains(QStringLiteral("controlled by the player the spell names")))
        << refusalOf(res).toStdString();
    EXPECT_TRUE(contains(players[0], ZoneNames::TABLE, relic));
    EXPECT_TRUE(contains(players[1], ZoneNames::GRAVE, idol));
}

TEST(T81032GoblinWelderRefusal, ASelfReferencingSumStaysRefused)
{
    // The same chain without the controller constraint keeps the old refusal for a count the reader can't take: the
    // BranchConditionSVar (a sum of two sharesControllerWith counts) is the part refused.
    const QString text = QStringLiteral(
        "Name:Test Welder\nManaCost:R\nTypes:Creature Goblin\nPT:1/1\n"
        "A:AB$ TargetOnly | Cost$ T | ValidTgts$ Artifact | RememberObjects$ ThisTargetedCard | SubAbility$ DBYard\n"
        "SVar:DBYard:DB$ TargetOnly | ValidTgts$ Artifact | TargetsWithDefinedController$ ParentTargetedController | "
        "TgtZone$ Graveyard | ImprintCards$ ThisTargetedCard | SubAbility$ DBBranch\n"
        "SVar:DBBranch:DB$ Branch | BranchConditionSVar$ Check | BranchConditionSVarCompare$ GE2 | TrueSubAbility$ "
        "DBSac | FalseSubAbility$ DBClean\n"
        "SVar:DBSac:DB$ SacrificeAll | ValidCards$ Card.IsRemembered | SubAbility$ DBClean\n"
        "SVar:DBClean:DB$ Cleanup | ClearRemembered$ True | ClearImprinted$ True\n"
        "SVar:Check:SVar$A/Plus.B\n"
        "SVar:A:Remembered$Valid Artifact.sharesControllerWith Remembered\n"
        "SVar:B:Imprinted$Valid Artifact.sharesControllerWith Remembered\n");
    const QStringList reasons = reasonsOf(text);
    EXPECT_TRUE(reasons.contains(QStringLiteral("param:Branch.BranchConditionSVar")))
        << reasons.join(' ').toStdString();
}

} // namespace
