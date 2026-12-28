/** @file targets_many_test.cpp
 *  @brief Tests for TARGETS-MANY: TargetMin$/TargetMax$ that are amounts worked out when the spell resolves
 *         (Count$Kicked, Count$TimesKicked, X), including a link that works out to no targets. The spells are real Forge
 *         scripts (FORGE_CARDSFOLDER; skipped when unset); the permanents are made up.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QFile>
#include <QProcessEnvironment>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>


// RNG_Abstract *rng is provided by movecard_rng.cpp (this test is in grouped-tests.cmake).

namespace
{

class LowestRng : public RNG_Abstract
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

QString realScript(const QString &file)
{
    const QString folder = QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER");
    QFile f(folder + "/" + file);
    return !folder.isEmpty() && f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
}

const char *kRealScripts[][2] = {
    {"t/tear_asunder.txt", "tear"},
    {"c/comet_storm.txt", "comet"},
    {"i/into_the_flood_maw.txt", "maw"},
    {"m/magus_of_the_candelabra.txt", "magus"},
};

const char *kScripts[][2] = {
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"golem", "Name:Test Golem\nManaCost:4\nTypes:Creature Golem\nPT:4/4\n"},
    {"relic", "Name:Test Relic\nManaCost:2\nTypes:Artifact\n"},
    {"aura", "Name:Test Wall\nManaCost:2 W\nTypes:Enchantment\n"},
    {"zero", "Name:Test Zero\nManaCost:X U\nTypes:Instant\nA:SP$ Destroy | ValidTgts$ Creature | TargetMin$ X | "
             "TargetMax$ X\nSVar:X:Count$xPaid\n"},
    {"forest", "Name:Test Forest\nTypes:Basic Land Forest\n"},
    {"dump",
     "Name:Test Dump\nManaCost:1 B\nTypes:Sorcery\nA:SP$ Discard | ValidTgts$ Player | TargetMin$ 0 | TargetMax$ 2 | "
     "Mode$ Hand\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Tear Asunder", "Comet Storm", "Into the Flood Maw", "Test Zero", "Test Zero", "Test Dump"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 6; ++i) {
        for (const char *name : {"Test Bear", "Test Golem", "Test Relic", "Test Wall", "Test Forest"}) {
            deck.addCard(name, "main");
        }
    }
    return deck.writeToString_Native().toStdString();
}

class TargetsManyTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
        }
        for (const auto &[file, key] : kRealScripts) {
            const QString text = realScript(file);
            if (!text.isEmpty()) {
                server.library.addScript(key, text);
            }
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

    void startGame()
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
            cmd.set_deck(makeDeck());
            GameEventStorage ges;
            ASSERT_EQ(players[i]->cmdDeckSelect(cmd, rc, ges), Response::RespOk);
            players[i]->setReadyStart(true);
        }
        QMetaObject::invokeMethod(game, "doStartGameIfReady", Qt::DirectConnection, Q_ARG(bool, false));
        ASSERT_TRUE(game->getGameStarted());
        keepAllOpeningHands(game);
    }

    /// Moves the first card called @p name from the library to @p zone.
    static Server_Card *put(Server_Player *player, const QString &name, const char *zone)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *to = player->getZones().value(zone);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, to, 0, 0), Response::RespOk);
                return to->getCards().last();
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static int life(Server_Player *player)
    {
        return player->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount();
    }

    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *spell, Server_ArrowTarget *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(spell->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        if (const auto *card = dynamic_cast<Server_Card *>(target)) {
            cmd.set_target_player_id(card->getZone()->getPlayer()->getPlayerId());
            cmd.set_target_zone(card->getZone()->getName().toStdString());
            cmd.set_target_card_id(card->getId());
        } else {
            cmd.set_target_player_id(dynamic_cast<Server_Player *>(target)->getPlayerId());
        }
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    static int count(Server_Player *player, const char *zone, const QString &name)
    {
        int n = 0;
        for (const Server_Card *card : player->getZones().value(zone)->getCards()) {
            n += card->getName() == name ? 1 : 0;
        }
        return n;
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static QString refusalOf(const GameEventStorage &ges)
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

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }
};

#define NEED_SCRIPTS()                                                                                                 \
    if (realScript("t/tear_asunder.txt").isEmpty()) {                                                                  \
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";                                                                   \
    }

QStringList reasonsOf(const rules::CardScriptLibrary &library, const char *name)
{
    QStringList all;
    const auto found = library.find(QString::fromLatin1(name));
    for (const rules::CardFace &face : found.script->faces) {
        for (const auto &ability : rules::checkSupport(face).abilities) {
            all += ability.reasons;
        }
    }
    return all;
}

TEST_F(TargetsManyTest, TheRealScriptsNoLongerReportTargetsMany)
{
    NEED_SCRIPTS();
    for (const char *name : {"Tear Asunder", "Comet Storm", "Into the Flood Maw", "Magus of the Candelabra"}) {
        EXPECT_FALSE(reasonsOf(server.library, name).contains("targets:many")) << name;
    }
    EXPECT_TRUE(reasonsOf(server.library, "Tear Asunder").isEmpty());
    EXPECT_TRUE(reasonsOf(server.library, "Comet Storm").isEmpty());
    // The gift is modelled, so the count that picks the targets is now an expression the server evaluates.
    EXPECT_FALSE(reasonsOf(server.library, "Into the Flood Maw").contains("expr:ChangeZone.TargetMin"));
}

TEST_F(TargetsManyTest, UnkickedTearAsunderTakesOneArtifactOrEnchantment)
{
    NEED_SCRIPTS();
    startGame();
    Server_Card *relic = put(players[1], "Test Relic", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Tear Asunder", ZoneNames::STACK);
    spell->setKickerPaid(0, false);
    ASSERT_EQ(arrow(players[0], spell, relic), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[1], ZoneNames::EXILE, "Test Relic"), 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Relic"), 1);
}

// Unkicked, a creature is not a legal target, so the spell fizzles (rule 608.2b) and the creature stays.
TEST_F(TargetsManyTest, UnkickedTearAsunderFizzlesOnACreature)
{
    NEED_SCRIPTS();
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Tear Asunder", ZoneNames::STACK);
    spell->setKickerPaid(0, false);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    EXPECT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 1);
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, "Tear Asunder"), 1);
}

TEST_F(TargetsManyTest, KickedTearAsunderTakesAnyNonlandPermanentAndUndoes)
{
    NEED_SCRIPTS();
    startGame();
    Server_Card *golem = put(players[1], "Test Golem", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Tear Asunder", ZoneNames::STACK);
    spell->setKickerPaid(1, false);
    ASSERT_EQ(arrow(players[0], spell, golem), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[1], ZoneNames::EXILE, "Test Golem"), 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Golem"), 1);
    EXPECT_EQ(count(players[1], ZoneNames::EXILE, "Test Golem"), 0);
}

TEST_F(TargetsManyTest, KickedTearAsunderRefusesALand)
{
    NEED_SCRIPTS();
    startGame();
    Server_Card *forest = put(players[1], "Test Forest", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Tear Asunder", ZoneNames::STACK);
    spell->setKickerPaid(1, false);
    ASSERT_EQ(arrow(players[0], spell, forest), Response::RespOk);
    GameEventStorage ges;
    EXPECT_EQ(resolve(players[0], spell, ges), Response::RespContextError);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Forest"), 1);
}

TEST_F(TargetsManyTest, AnUnknownKickLeavesTearAsunderManual)
{
    NEED_SCRIPTS();
    startGame();
    Server_Card *relic = put(players[1], "Test Relic", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Tear Asunder", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, relic), Response::RespOk);
    GameEventStorage ges;
    EXPECT_EQ(resolve(players[0], spell, ges), Response::RespContextError);
    EXPECT_TRUE(refusalOf(ges).contains("isn't known")) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Relic"), 1);
}

TEST_F(TargetsManyTest, CometStormTakesOneTargetPlusOnePerKick)
{
    NEED_SCRIPTS();
    startGame();
    Server_Card *golem = put(players[1], "Test Golem", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Comet Storm", ZoneNames::STACK);
    spell->setXPaid(3);
    spell->setKickerPaid(2, false); // three targets
    ASSERT_EQ(arrow(players[0], spell, golem), Response::RespOk);
    ASSERT_EQ(arrow(players[0], spell, players[1]), Response::RespOk);
    GameEventStorage tooFew;
    EXPECT_EQ(resolve(players[0], spell, tooFew), Response::RespContextError);
    EXPECT_TRUE(refusalOf(tooFew).contains("needs 3 targets")) << refusalOf(tooFew).toStdString();
    ASSERT_EQ(arrow(players[0], spell, players[2]), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(golem->getDamage(), 3);
    EXPECT_EQ(life(players[1]), 37);
    EXPECT_EQ(life(players[2]), 37);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(golem->getDamage(), 0);
    EXPECT_EQ(life(players[1]), 40);
    EXPECT_EQ(life(players[2]), 40);
}

TEST_F(TargetsManyTest, UnkickedCometStormTakesExactlyOneTarget)
{
    NEED_SCRIPTS();
    startGame();
    Server_Card *spell = put(players[0], "Comet Storm", ZoneNames::STACK);
    spell->setXPaid(2);
    spell->setKickerPaid(0, false);
    ASSERT_EQ(arrow(players[0], spell, players[1]), Response::RespOk);
    ASSERT_EQ(arrow(players[0], spell, players[2]), Response::RespOk);
    GameEventStorage ges;
    EXPECT_EQ(resolve(players[0], spell, ges), Response::RespContextError);
    EXPECT_EQ(life(players[1]), 40);
}

TEST_F(TargetsManyTest, AnAmountThatWorksOutToZeroTargetsDoesNothingAndIsNotAFizzle)
{
    startGame();
    EXPECT_EQ(reasonsOf(server.library, "Test Zero"), QStringList{});
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Zero", ZoneNames::STACK);
    spell->setXPaid(0);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 1);
    // The same spell with X = 1 wants one arrow.
    Server_Card *second = put(players[0], "Test Zero", ZoneNames::STACK);
    second->setXPaid(1);
    GameEventStorage refused;
    EXPECT_EQ(resolve(players[0], second, refused), Response::RespContextError);
    ASSERT_EQ(arrow(players[0], second, bear), Response::RespOk);
    GameEventStorage ok;
    ASSERT_EQ(resolve(players[0], second, ok), Response::RespOk) << refusalOf(ok).toStdString();
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Bear"), 1);
}

// L6b: "up to two target players each discard their hand": one arrow per player, one undo.
TEST_F(TargetsManyTest, DiscardTakesSeveralTargetPlayersAndUndoes)
{
    startGame();
    EXPECT_EQ(reasonsOf(server.library, "Test Dump"), QStringList{});
    const auto handSize = [](Server_Player *p) { return p->getZones().value(ZoneNames::HAND)->getCards().size(); };
    put(players[1], "Test Bear", ZoneNames::HAND);
    put(players[2], "Test Golem", ZoneNames::HAND);
    const int before1 = handSize(players[1]);
    const int before2 = handSize(players[2]);
    ASSERT_GT(before1, 0);
    ASSERT_GT(before2, 0);
    Server_Card *spell = put(players[0], "Test Dump", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, players[1]), Response::RespOk);
    ASSERT_EQ(arrow(players[0], spell, players[2]), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(handSize(players[1]), 0);
    EXPECT_EQ(handSize(players[2]), 0);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(handSize(players[1]), before1);
    EXPECT_EQ(handSize(players[2]), before2);
}

TEST_F(TargetsManyTest, DiscardWithOneTargetPlayerLeavesTheOtherHandAlone)
{
    startGame();
    const auto handSize = [](Server_Player *p) { return p->getZones().value(ZoneNames::HAND)->getCards().size(); };
    put(players[2], "Test Golem", ZoneNames::HAND);
    const int other = handSize(players[2]);
    Server_Card *spell = put(players[0], "Test Dump", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, players[1]), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(handSize(players[1]), 0);
    EXPECT_EQ(handSize(players[2]), other);
}

TEST_F(TargetsManyTest, DiscardTargetingACardStaysRefused)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Dump", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    EXPECT_EQ(resolve(players[0], spell, ges), Response::RespContextError);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 1);
}

} // namespace
