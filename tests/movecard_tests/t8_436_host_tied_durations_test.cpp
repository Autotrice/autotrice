/** @file t8_436_host_tied_durations_test.cpp
 *  @brief TRAIN-T8-436-HOST-TIED-DURATIONS: a play permission that lasts until its host leaves play
 *         (Intet, the Dreamer's `Duration$ UntilHostLeavesPlay`). Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_play_permissions.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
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
#include <libcockatrice/rules/effects/effect_static.h>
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
    // Intet, the Dreamer's shape: exile the top card, remember it, then let it be played while the host stays.
    {"keeper", "Name:Test Keeper\nManaCost:2\nTypes:Creature Wizard\nPT:1/1\n"
               "A:AB$ ChangeZone | Cost$ 1 | Defined$ TopOfLibrary | Origin$ Library | Destination$ Exile | "
               "RememberChanged$ True | SubAbility$ DBEffect\n"
               "SVar:DBEffect:DB$ Effect | RememberObjects$ Remembered | StaticAbilities$ STPlay | "
               "Duration$ UntilHostLeavesPlay\n"
               "SVar:STPlay:Mode$ Continuous | Affected$ Card.IsRemembered | AffectedZone$ Exile | MayPlay$ True | "
               "MayPlayWithoutManaCost$ True\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 4; ++i) {
        deck.addCard("Test Keeper", "main");
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class T8436HostTiedDurationsTest : public ::testing::Test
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

    void move(Server_Player *from, Server_Card *card, const char *fromZone, Server_Player *to, const char *toZone)
    {
        CardToMove cardToMove;
        cardToMove.set_card_id(card->getId());
        GameEventStorage ges;
        ASSERT_EQ(
            from->moveCard(ges, from->getZones().value(fromZone), {&cardToMove}, to->getZones().value(toZone), 0, 0),
            Response::RespOk);
        game->recomputeStatics(ges);
    }

    /// Activates the card's first ability, leaving it on the stack.
    Server_Card *activate(Server_Player *player, Server_Card *source)
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(source->getId());
        cmd.set_ability_index(0);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(player->cmdActivateAbility(cmd, rc, ges), Response::RespOk);
        return player->getZones().value(ZoneNames::STACK)->getCards().last();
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

    QList<serverrules::PlayPermission> permissions(int playerId)
    {
        return serverrules::playPermissionsOf(game, server.library, playerId);
    }
};

// A MayPlay static tied to its host is supported only when the link is nothing but permissions.
TEST_F(T8436HostTiedDurationsTest, UntilHostLeavesPlayPermissionIsSupported)
{
    const QMap<QString, QString> svars{
        {"Play", "Mode$ Continuous | MayPlay$ True | Affected$ Card.IsRemembered | AffectedZone$ Exile"},
        {"Dodge", "Mode$ CantBlockBy | ValidAttacker$ Creature.EffectSource"}};
    const auto parse = [&svars](const char *line) {
        return rules::EffectStaticSpec::parse(rules::ScriptAbility::parse(line), svars);
    };
    const rules::EffectStaticSpec hostTied =
        parse("DB$ Effect | RememberObjects$ Remembered | StaticAbilities$ Play | Duration$ UntilHostLeavesPlay");
    EXPECT_TRUE(hostTied.supported()) << hostTied.reasons.join(",").toStdString();
    EXPECT_TRUE(hostTied.asLongAsInPlay);
    // A permission sharing the link with another static has no lapse, and an untap-tied one still has none.
    EXPECT_FALSE(parse("DB$ Effect | RememberObjects$ Remembered | StaticAbilities$ Play,Dodge | "
                       "Duration$ UntilHostLeavesPlay")
                     .supported());
    EXPECT_FALSE(
        parse("DB$ Effect | RememberObjects$ Remembered | StaticAbilities$ Play | Duration$ UntilUntaps").supported());
}

// The permission stays while the host is on the battlefield, under any controller, and ends when it leaves.
TEST_F(T8436HostTiedDurationsTest, PermissionLastsUntilTheHostLeavesPlay)
{
    startGame();
    Server_Card *keeper = put(players[0], "Test Keeper");
    ASSERT_NE(keeper, nullptr);
    Server_Card *ability = activate(players[0], keeper);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], ability, ges), Response::RespOk);
    const QList<Server_Card *> exiled = zone(players[0], ZoneNames::EXILE)->getCards();
    ASSERT_EQ(exiled.size(), 1);
    const int exiledId = exiled.first()->getId();
    const int playerId = players[0]->getPlayerId();
    ASSERT_EQ(permissions(playerId).size(), 1);
    EXPECT_EQ(permissions(playerId).first().cardId, exiledId);
    EXPECT_EQ(permissions(playerId).first().duration, serverrules::PlayDuration::WhileSource);
    // A change of controller is not a zone change: the permission stays (no controller test).
    move(players[0], keeper, ZoneNames::TABLE, players[1], ZoneNames::TABLE);
    EXPECT_EQ(permissions(playerId).size(), 1);
    // Leaving the battlefield ends it, and it stays ended.
    move(players[1], keeper, ZoneNames::TABLE, players[1], ZoneNames::GRAVE);
    EXPECT_TRUE(permissions(playerId).isEmpty());
    EXPECT_TRUE(game->getPlayBook().all().isEmpty());
}

TEST_F(T8436HostTiedDurationsTest, UndoTakesThePermissionBack)
{
    startGame();
    Server_Card *keeper = put(players[0], "Test Keeper");
    ASSERT_NE(keeper, nullptr);
    Server_Card *ability = activate(players[0], keeper);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], ability, ges), Response::RespOk);
    const int playerId = players[0]->getPlayerId();
    ASSERT_EQ(permissions(playerId).size(), 1);
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_TRUE(permissions(playerId).isEmpty());
    EXPECT_TRUE(game->getPlayBook().all().isEmpty());
}

TEST_F(T8436HostTiedDurationsTest, AutomationOffRefusesTheAutomatedEffect)
{
    startGame(false, false);
    Server_Card *keeper = put(players[0], "Test Keeper");
    ASSERT_NE(keeper, nullptr);
    Command_ActivateAbility cmd;
    cmd.set_card_id(keeper->getId());
    cmd.set_ability_index(0);
    ResponseContainer rc(0);
    GameEventStorage ges;
    EXPECT_EQ(players[0]->cmdActivateAbility(cmd, rc, ges), Response::RespFunctionNotAllowed);
    EXPECT_TRUE(permissions(players[0]->getPlayerId()).isEmpty());
}

} // namespace
