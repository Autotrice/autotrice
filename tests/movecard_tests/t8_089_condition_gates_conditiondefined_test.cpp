/** @file t8_089_condition_gates_conditiondefined_test.cpp
 *  @brief Server tests for `ImmediateTrigger` conditions: a bare `ConditionPresent$` counts the battlefield and a
 *         `ConditionDefined$` filter (`Self.Creature`) is applied to the cards it names. Made-up scripts.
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

#include <QList>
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
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/flow_spec.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (this test is in grouped-tests.cmake).

// RNG_Abstract *rng is declared by rng_abstract.h: this standalone test defines it (grouped tests share
// movecard_rng.cpp).
RNG_Abstract *rng = nullptr;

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
    {"carrier", "Name:Test Carrier\nManaCost:1\nTypes:Sorcery\n"
                "A:SP$ GainLife | LifeAmount$ 1 | SubAbility$ DBImm\n"
                "SVar:DBImm:DB$ ImmediateTrigger | Execute$ TrigDmg | RememberObjects$ Targeted\n"
                "SVar:TrigDmg:DB$ DealDamage | ValidTgts$ Any | NumDmg$ 2\n"},
    // A ConditionDefined$ Self condition on the resolving spell: no filter, then a filter that excludes it.
    {"gate_plain", "Name:Test Gate Plain\nManaCost:1\nTypes:Sorcery\n"
                   "A:SP$ GainLife | LifeAmount$ 1 | SubAbility$ DBImm\n"
                   "SVar:DBImm:DB$ ImmediateTrigger | Execute$ TrigDmg | ConditionDefined$ Self | "
                   "ConditionPresent$ Card\n"
                   "SVar:TrigDmg:DB$ DealDamage | ValidTgts$ Any | NumDmg$ 2\n"},
    {"gate_filtered", "Name:Test Gate Filtered\nManaCost:1\nTypes:Sorcery\n"
                      "A:SP$ GainLife | LifeAmount$ 1 | SubAbility$ DBImm\n"
                      "SVar:DBImm:DB$ ImmediateTrigger | Execute$ TrigDmg | ConditionDefined$ Self.Creature | "
                      "ConditionPresent$ Card\n"
                      "SVar:TrigDmg:DB$ DealDamage | ValidTgts$ Any | NumDmg$ 2\n"},
    // A bare ConditionPresent$ counts the battlefield, not the remembered cards.
    {"gate_board", "Name:Test Gate Board\nManaCost:1\nTypes:Sorcery\n"
                   "A:SP$ GainLife | LifeAmount$ 1 | SubAbility$ DBImm\n"
                   "SVar:DBImm:DB$ ImmediateTrigger | Execute$ TrigDmg | ConditionPresent$ Creature\n"
                   "SVar:TrigDmg:DB$ DealDamage | ValidTgts$ Any | NumDmg$ 2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 30; ++i) {
        deck.addCard(i % 2 == 0 ? "Test Carrier" : "Test Bear", "main");
    }
    for (const char *name : {"Test Gate Plain", "Test Gate Filtered", "Test Gate Board"}) {
        deck.addCard(name, "main");
    }
    return deck.writeToString_Native().toStdString();
}

class ImmediateConditionDefinedTest : public ::testing::Test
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
            if (event.HasExtension(Event_GameLogNotice::ext) &&
                event.GetExtension(Event_GameLogNotice::ext).notice_type() == Event_GameLogNotice::RESOLVE_REFUSED) {
                return QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason());
            }
        }
        return {};
    }
};

Server_Card *reflexiveOffer(Server_Player *player)
{
    for (Server_Card *c : player->getZones().value(ZoneNames::STACK)->getCards()) {
        if (c->isOfferedTrigger() && c->getOfferedTrigger() == rules::kImmediateTriggerOffer) {
            return c;
        }
    }
    return nullptr;
}

TEST_F(ImmediateConditionDefinedTest, SelfConditionRunsForTheResolvingSpell)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Gate Plain", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << noticeText(ges).toStdString();
    EXPECT_NE(reflexiveOffer(players[0]), nullptr);
}

TEST_F(ImmediateConditionDefinedTest, FilteredSelfConditionDoesNotRunForANoncreatureSpell)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Gate Filtered", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << noticeText(ges).toStdString();
    // Self.Creature names no card: the sorcery on the stack is not a creature, so the unfiltered set is not judged.
    EXPECT_EQ(reflexiveOffer(players[0]), nullptr);
}

TEST_F(ImmediateConditionDefinedTest, BareConditionPresentCountsTheBattlefield)
{
    startGame();
    put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Gate Board", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << noticeText(ges).toStdString();
    EXPECT_NE(reflexiveOffer(players[0]), nullptr);
}

} // namespace
