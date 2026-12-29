/** @file effect_remember_valid_test.cpp
 *  @brief Effect RememberObjects$ Valid <selector> with a Continuous grant over IsRemembered: Effect RememberObjects$
 * Valid <selector> with a Continuous grant over IsRemembered Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_effect_statics.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <algorithm>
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
#include <libcockatrice/rules/effects/effect_static.h>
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
    {"taunt", "Name:Test Taunt\nManaCost:1 R\nTypes:Sorcery\n"
              "A:SP$ Effect | RememberObjects$ Valid Creature.OppCtrl | StaticAbilities$ Cant | "
              "Duration$ UntilYourNextTurn\n"
              "SVar:Cant:Mode$ Continuous | Affected$ Card.IsRemembered | AddHiddenKeyword$ CARDNAME can't block.\n"},
    {"mire", "Name:Test Mire\nManaCost:1 B\nTypes:Sorcery\n"
             "A:SP$ Effect | RememberObjects$ Valid Creature.OppCtrl | StaticAbilities$ Cant | "
             "ForgetOnMoved$ Battlefield | ForgetCounter$ MIRE | Duration$ Permanent\n"
             "SVar:Cant:Mode$ Continuous | Affected$ Card.IsRemembered | AddHiddenKeyword$ CARDNAME can't block.\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 30; ++i) {
        deck.addCard(i < 25 ? "Test Bear" : (i < 28 ? "Test Taunt" : "Test Mire"), "main");
    }
    return deck.writeToString_Native().toStdString();
}

class EffectRememberValidTest : public ::testing::Test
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

    static QString noticeText(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                return QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason());
            }
        }
        return {};
    }
};

TEST_F(EffectRememberValidTest, RemembersTheMatchingPermanentsAndUndoDropsThem)
{
    startGame();
    put(players[0], "Test Bear"); // mine: not remembered
    Server_Card *theirs1 = put(players[1], "Test Bear");
    Server_Card *theirs2 = put(players[2], "Test Bear");
    Server_Card *spell = put(players[0], "Test Taunt", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << noticeText(ges).toStdString();
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    const EffectStatic &entry = game->getEffectStatics().first();
    EXPECT_TRUE(entry.remembers);
    QList<int> ids;
    for (const RememberedObject &object : entry.remembered) {
        ids.append(object.cardId);
    }
    std::sort(ids.begin(), ids.end());
    QList<int> expected{theirs1->getId(), theirs2->getId()};
    std::sort(expected.begin(), expected.end());
    EXPECT_EQ(ids.size(), 2);
    EXPECT_EQ(ids, expected);

    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
}

TEST_F(EffectRememberValidTest, ForgetCounterDropsACardThatLosesItsCounter)
{
    startGame();
    Server_Card *kept = put(players[1], "Test Bear");
    Server_Card *lost = put(players[2], "Test Bear");
    ASSERT_NE(kept, nullptr);
    ASSERT_NE(lost, nullptr);
    ASSERT_TRUE(kept->setCounterByType("MIRE", 1));
    ASSERT_TRUE(lost->setCounterByType("MIRE", 1));
    Server_Card *spell = put(players[0], "Test Mire", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << noticeText(ges).toStdString();
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    EXPECT_EQ(game->getEffectStatics().first().remembered.size(), 2);
    EXPECT_EQ(game->getEffectStatics().first().forgetCounter, QStringLiteral("MIRE"));

    ASSERT_TRUE(lost->setCounterByType("MIRE", 0));
    game->pruneEffectStatics(ges);
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    ASSERT_EQ(game->getEffectStatics().first().remembered.size(), 1);
    EXPECT_EQ(game->getEffectStatics().first().remembered.first().cardId, kept->getId());
}

TEST(EffectRememberValidSpec, ForgetCounterNeedsRememberedCards)
{
    const QMap<QString, QString> svars{{"S", "Mode$ Continuous | Affected$ Card.IsRemembered | AddKeyword$ Flying"}};
    auto parse = [&](const QString &line) {
        return rules::EffectStaticSpec::parse(rules::ScriptAbility::parse(line), svars);
    };
    EXPECT_TRUE(parse("DB$ Effect | RememberObjects$ Remembered | StaticAbilities$ S | ForgetOnMoved$ Battlefield | "
                      "ForgetCounter$ MIRE | Duration$ Permanent")
                    .reasons.isEmpty());
    EXPECT_TRUE(parse("DB$ Effect | StaticAbilities$ S | ForgetCounter$ MIRE | Duration$ Permanent")
                    .reasons.contains("param:Effect.ForgetCounter"));
}

TEST_F(EffectRememberValidTest, AutomationOffAddsNoEffect)
{
    startGame(false, false);
    put(players[1], "Test Bear");
    Server_Card *spell = put(players[0], "Test Taunt", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    resolve(players[0], spell, ges);
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
}

} // namespace
