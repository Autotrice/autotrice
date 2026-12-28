/** @file t8_328_cast_and_cost_statics_remaining_forms_mayplay_p2_test.cpp
 *  @brief t8-328: price-only MayPlay statics: effect-hosted, and with MayPlayWithFlash.
 * Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/game_state_same.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_cast_restrictions.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_mana.h"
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
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effects/effect_static.h>
#include <libcockatrice/rules/play_permission_static.h>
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
    {"aluren",
     "Name:Test Aluren\nManaCost:1\nTypes:Enchantment\nS:Mode$ Continuous | Affected$ Creature.nonLand+cmcLE3 | "
     "MayPlay$ True | MayPlayPlayer$ Player | MayPlayWithoutManaCost$ True | MayPlayWithFlash$ True | "
     "MayPlayDontGrantZonePermissions$ True | AffectedZone$ Hand,Graveyard,Library,Exile,Command\n"},
    {"ambusher", "Name:Test Ambusher\nManaCost:2 G\nTypes:Creature Cat\nPT:2/2\nS:Mode$ Continuous | "
                 "MayPlay$ True | MayPlayWithoutManaCost$ True | MayPlayWithFlash$ True | "
                 "MayPlayDontGrantZonePermissions$ True\n"},
    {"gated", "Name:Test Gated\nManaCost:2 G\nTypes:Creature Cat\nPT:2/2\nS:Mode$ Continuous | "
              "MayPlay$ True | MayPlayWithoutManaCost$ True | MayPlayWithFlash$ True | "
              "MayPlayDontGrantZonePermissions$ True | CheckSVar$ Nowhere | SVarCompare$ GE1\n"},
    {"giant", "Name:Test Giant\nManaCost:R R\nTypes:Creature Giant\nPT:4/4\n"},
    {"bigger", "Name:Test Bigger\nManaCost:4 R\nTypes:Creature Giant\nPT:6/6\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Aluren", "Test Ambusher", "Test Bigger", "Test Gated"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 3; ++i) {
        deck.addCard("Test Giant", "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class MayplayP2Test : public ::testing::Test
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
};

} // namespace

// Chandra / Tamiyo: an Effect-hosted "cast from your hand without paying" is a price-only line. It stores no grant,
// so it is accepted and the price is paid by hand, like the same line on a card.
TEST(MayplayP2Parse, EffectHostedCostOnlyIsAccepted)
{
    const QMap<QString, QString> svars = {
        {"Free", "Mode$ Continuous | Affected$ Card.nonLand+YouOwn | MayPlay$ True | MayPlayWithoutManaCost$ True | "
                 "AffectedZone$ Hand"},
        {"FreeFlash",
         "Mode$ Continuous | Affected$ Card.nonLand+YouOwn | MayPlay$ True | MayPlayWithoutManaCost$ True | "
         "MayPlayWithFlash$ True | AffectedZone$ Hand"},
        {"Other", "Mode$ Continuous | Affected$ Card.nonLand | MayPlay$ True | MayPlayWithoutManaCost$ True | "
                  "AffectedZone$ Hand"},
    };
    auto link = [&](const char *name) {
        return rules::EffectStaticSpec::parse(
            rules::ScriptAbility::parse(QStringLiteral("DB$ Effect | StaticAbilities$ %1").arg(name)), svars);
    };
    EXPECT_TRUE(link("Free").supported()) << link("Free").reasons.join(",").toStdString();
    EXPECT_FALSE(link("Free").reasons.contains("static:MayPlay:effect-cost-only"));
    // A flash grant has no permission to carry it on an Effect: still manual.
    EXPECT_TRUE(link("FreeFlash").reasons.contains("static:MayPlay:effect-cost-only"));
    // A selector that can reach another player's hand is a real permission: still refused.
    EXPECT_FALSE(link("Other").supported());
}

// Aluren / Primal Prayers / Qasali Ambusher: the flash words on a price-only line are read.
TEST(MayplayP2Parse, FlashOnAPriceOnlyLineIsRead)
{
    const rules::PlayPermissionStatic aluren =
        rules::PlayPermissionStatic::parse(rules::ScriptAbility::parse(QStringLiteral(
            "Mode$ Continuous | Affected$ Creature.nonLand+cmcLE3 | MayPlay$ True | MayPlayPlayer$ Player | "
            "MayPlayWithoutManaCost$ True | MayPlayWithFlash$ True | MayPlayDontGrantZonePermissions$ True | "
            "AffectedZone$ Hand,Graveyard,Library,Exile,Command")));
    EXPECT_TRUE(aluren.reasons.isEmpty()) << aluren.reasons.join(",").toStdString();
    EXPECT_TRUE(aluren.costOnly);
    EXPECT_TRUE(aluren.withFlash);
}

// A price-only line with flash lets a matching spell be cast at instant speed from where it is, for the player the
// line names; the right ends with the host (nothing is stored, so undo has nothing to take back).
TEST_F(MayplayP2Test, PriceOnlyFlashLineGrantsFlashSpeed)
{
    startGame();
    Server_Player *me = players[1];
    game->setActivePlayer(players[0]->getPlayerId());
    game->setActivePhase(5); // an opponent's turn
    Server_Card *giant = put(me, "Test Giant", ZoneNames::HAND);
    Server_Card *bigger = put(me, "Test Bigger", ZoneNames::HAND);
    ASSERT_NE(giant, nullptr);
    ASSERT_NE(bigger, nullptr);
    const int id = me->getPlayerId();
    EXPECT_FALSE(serverrules::castTimingRefusal(game, server.library, id, giant, false, 0).isEmpty());
    Server_Card *host = put(players[0], "Test Aluren");
    ASSERT_NE(host, nullptr);
    EXPECT_EQ(serverrules::castTimingRefusal(game, server.library, id, giant, false, 0).toStdString(), "");
    // mana value 5 is outside Affected$
    EXPECT_FALSE(serverrules::castTimingRefusal(game, server.library, id, bigger, false, 0).isEmpty());
    // The host leaves: the right goes with it.
    {
        CardToMove move;
        move.set_card_id(host->getId());
        GameEventStorage ges;
        ASSERT_EQ(players[0]->moveCard(ges, zone(players[0], ZoneNames::TABLE), {&move},
                                       zone(players[0], ZoneNames::GRAVE), 0, 0),
                  Response::RespOk);
    }
    EXPECT_FALSE(serverrules::castTimingRefusal(game, server.library, id, giant, false, 0).isEmpty());
}

// A line with no Affected$ is the card itself ("you may cast CARDNAME ... as though it had flash").
TEST_F(MayplayP2Test, SelfPriceOnlyFlashLineGrantsFlashToItself)
{
    startGame();
    Server_Player *me = players[1];
    game->setActivePlayer(players[0]->getPlayerId());
    game->setActivePhase(5);
    Server_Card *cat = put(me, "Test Ambusher", ZoneNames::HAND);
    Server_Card *giant = put(me, "Test Giant", ZoneNames::HAND);
    ASSERT_NE(cat, nullptr);
    EXPECT_TRUE(serverrules::castTimingRefusal(game, server.library, me->getPlayerId(), cat, false, 0).isEmpty());
    EXPECT_FALSE(serverrules::castTimingRefusal(game, server.library, me->getPlayerId(), giant, false, 0).isEmpty());
}

// The automated pay step checks timing again once the spell sits on the stack: the self line must still grant flash.
TEST_F(MayplayP2Test, SelfPriceOnlyFlashLineStillGrantsFlashOnTheStack)
{
    startGame();
    Server_Player *me = players[1];
    game->setActivePlayer(players[0]->getPlayerId());
    game->setActivePhase(5);
    Server_Card *cat = put(me, "Test Ambusher", ZoneNames::HAND);
    ASSERT_NE(cat, nullptr);
    CardToMove move;
    move.set_card_id(cat->getId());
    GameEventStorage ges;
    ASSERT_EQ(me->moveCard(ges, zone(me, ZoneNames::HAND), {&move}, zone(me, ZoneNames::STACK), 0, 0),
              Response::RespOk);
    EXPECT_EQ(serverrules::castTimingRefusal(game, server.library, me->getPlayerId(), cat, false, 0).toStdString(), "");
}

// A gate whose count cannot be measured is Unknown, not No: it must not grant flash.
TEST_F(MayplayP2Test, UnknownGateDoesNotGrantFlash)
{
    startGame();
    Server_Player *me = players[1];
    game->setActivePlayer(players[0]->getPlayerId());
    game->setActivePhase(5);
    Server_Card *cat = put(me, "Test Gated", ZoneNames::HAND);
    ASSERT_NE(cat, nullptr);
    EXPECT_FALSE(serverrules::castTimingRefusal(game, server.library, me->getPlayerId(), cat, false, 0).isEmpty());
}
