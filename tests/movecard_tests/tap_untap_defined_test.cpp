/** @file tap_untap_defined_test.cpp
 *  @brief Tests for Tap and Untap with Defined$ and no ValidTgts (TAP-DEFINED): the support check, real Forge scripts
 *         (untap this permanent, FORGE_CARDSFOLDER; skipped when unset), a Defined$ Targeted chain and undo.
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
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>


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

const char *kScripts[][2] = {
    {"zap", "Name:Test Zap\nManaCost:1 U\nTypes:Instant\n"
            "A:SP$ TargetOnly | ValidTgts$ Creature | SubAbility$ DBUntap\n"
            "SVar:DBUntap:DB$ Untap | Defined$ Targeted\n"},
    {"freeze", "Name:Test Freeze\nManaCost:1 U\nTypes:Instant\n"
               "A:SP$ TargetOnly | ValidTgts$ Creature | SubAbility$ DBTap\n"
               "SVar:DBTap:DB$ Tap | Defined$ Targeted\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
};

/// The real script of @p file ("d/devoted_druid.txt"), or an empty string.
QString realScript(const QString &file)
{
    const QString folder = QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER");
    QFile f(folder + "/" + file);
    return !folder.isEmpty() && f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
}

const char *kRealScripts[][2] = {
    {"d/devoted_druid.txt", "druid"},
    {"g/grim_monolith.txt", "monolith"},
    {"s/staff_of_domination.txt", "staff"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Zap", "Test Freeze", "Devoted Druid", "Grim Monolith", "Staff of Domination"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 12; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class TapUntapDefinedTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[2];
    QuietUserInterface *uis[2] = {};
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
        }
        for (const auto &[file, name] : kRealScripts) {
            const QString text = realScript(file);
            if (!text.isEmpty()) {
                server.library.addScript(name, text);
            }
        }
        for (int i = 0; i < 2; ++i) {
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
                          .maxPlayers = 2,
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
        for (int i = 0; i < 2; ++i) {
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


#define NEED_FORGE()                                                                                                   \
    if (realScript("d/devoted_druid.txt").isEmpty()) {                                                                 \
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";                                                                   \
    }

TEST_F(TapUntapDefinedTest, SupportCheck)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    // Forge reads a missing Defined$ as Self.
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("AB$ Untap | Cost$ 4")), QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("AB$ Untap | Cost$ AddCounter<1/M1M1>")), QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("AB$ Tap | Cost$ 2 | Defined$ Self")), QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ Untap | Defined$ Enchanted")), QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ Untap | Defined$ Equipped")), QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ Tap | Defined$ Remembered")), QStringList{});
    // ChosenCard is supported since CHOSEN-STATE (#232).
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ Untap | Defined$ ChosenCard")), QStringList{});
    // The old forms are unchanged.
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("AB$ Untap | Cost$ 3 T | ValidTgts$ Creature")), QStringList{});
    // Anything else keeps a reason naming the form.
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("DB$ Untap | Defined$ TriggeredCardLKICopy")).isEmpty());
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("DB$ Untap | Defined$ Self | ValidTgts$ Creature")).isEmpty());
}

TEST_F(TapUntapDefinedTest, RealScriptsAreSupported)
{
    NEED_FORGE();
    for (const char *name : {"Devoted Druid", "Grim Monolith", "Staff of Domination"}) {
        const auto lookup = server.library.find(name);
        ASSERT_TRUE(bool(lookup)) << name;
        for (const rules::ScriptAbility &ability : lookup.script->faces.first().abilities) {
            if (ability.api == QLatin1String("Untap") || ability.api == QLatin1String("Tap")) {
                EXPECT_EQ(rules::checkAbilityLink(ability), QStringList{}) << name;
            }
        }
    }
}

TEST_F(TapUntapDefinedTest, UntapSelfAbilityUntapsItsSourceAndUndo)
{
    NEED_FORGE();
    startGame();
    Server_Card *druid = put(players[0], "Devoted Druid", ZoneNames::TABLE);
    ASSERT_NE(druid, nullptr);
    druid->setTapped(true);
    Command_ActivateAbility act;
    act.set_card_id(druid->getId());
    act.set_ability_index(1);
    act.set_pay_cost(false);
    ResponseContainer rc(0);
    GameEventStorage ges0;
    ASSERT_EQ(players[0]->cmdActivateAbility(act, rc, ges0), Response::RespOk);
    Server_Card *token = players[0]->getZones().value(ZoneNames::STACK)->getCards().last();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], token, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_FALSE(druid->getTapped());
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(druid->getTapped());
}

TEST_F(TapUntapDefinedTest, UntapSelfWithManaCostAndStaffAbility)
{
    NEED_FORGE();
    startGame();
    for (const auto &[name, index] : {std::pair<const char *, int>{"Grim Monolith", 1}, {"Staff of Domination", 0}}) {
        Server_Card *artifact = put(players[0], name, ZoneNames::TABLE);
        ASSERT_NE(artifact, nullptr) << name;
        artifact->setTapped(true);
        Command_ActivateAbility act;
        act.set_card_id(artifact->getId());
        act.set_ability_index(index);
        act.set_pay_cost(false);
        ResponseContainer rc(0);
        GameEventStorage ges0;
        ASSERT_EQ(players[0]->cmdActivateAbility(act, rc, ges0), Response::RespOk) << name;
        Server_Card *token = players[0]->getZones().value(ZoneNames::STACK)->getCards().last();
        GameEventStorage ges;
        ASSERT_EQ(resolve(players[0], token, ges), Response::RespOk) << name << refusalOf(ges).toStdString();
        EXPECT_FALSE(artifact->getTapped()) << name;
    }
}

TEST_F(TapUntapDefinedTest, TargetedChainUntapsAndTapsTheTargetAndUndo)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    bear->setTapped(true);
    Server_Card *zap = put(players[0], "Test Zap", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], zap, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], zap, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_FALSE(bear->getTapped());
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(bear->getTapped());
}

TEST_F(TapUntapDefinedTest, TargetedChainTapsTheTargetAndUndo)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *freeze = put(players[0], "Test Freeze", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], freeze, bear), Response::RespOk);
    GameEventStorage ges2;
    ASSERT_EQ(resolve(players[0], freeze, ges2), Response::RespOk) << refusalOf(ges2).toStdString();
    EXPECT_TRUE(bear->getTapped());
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_FALSE(bear->getTapped());
}

} // namespace
