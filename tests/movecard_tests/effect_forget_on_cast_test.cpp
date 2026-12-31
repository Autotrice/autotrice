/** @file effect_forget_on_cast_test.cpp
 *  @brief CS6: ForgetOnCast effects (27 cards): CS6: ForgetOnCast effects (27 cards)
 *         Uses made-up scripts only.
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
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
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
    {"gem", "Name:Test Gem\nManaCost:2\nTypes:Artifact\n"},
    {"bolt", "Name:Test Bolt\nManaCost:R\nTypes:Instant\n"},
    {"prep", "Name:Test Prep\nManaCost:U\nTypes:Instant\n"
             "A:SP$ Effect | StaticAbilities$ Cheaper | ForgetOnCast$ Card.YouCtrl\n"
             "SVar:Cheaper:Mode$ ReduceCost | ValidCard$ Card | Activator$ You | Type$ Spell | Amount$ 1\n"},
    {"ramp", "Name:Test Ramp\nManaCost:U\nTypes:Instant\n"
             "A:SP$ Effect | StaticAbilities$ Cheaper | ForgetOnCast$ Card.nonCreature+YouCtrl\n"
             "SVar:Cheaper:Mode$ ReduceCost | ValidCard$ Card | Activator$ You | Type$ Spell | Amount$ 1\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Bear", "Test Gem", "Test Bolt", "Test Prep", "Test Ramp"}) {
        for (int i = 0; i < 6; ++i) {
            deck.addCard(name, "main");
        }
    }
    return deck.writeToString_Native().toStdString();
}

class EffectForgetOnCastTest : public ::testing::Test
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
        resolveFromUnder(player, cmd.card_id(), ges);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode resolveSpell(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        return resolve(player, card, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        return player->cmdUndoResolve(cmd, rc, ges);
    }
};

std::string priced(Server_Player *player, const Server_Card *spell)
{
    GameEventStorage ges;
    ResponseContainer rc(0);
    Command_PayCost cmd;
    cmd.set_card_id(spell->getId());
    cmd.set_preview(true);
    EXPECT_EQ(player->cmdPayCost(cmd, rc, ges), Response::RespOk);
    auto *response = dynamic_cast<Response_PayCost *>(rc.getResponseExtension());
    return response ? response->cost() : "<none>";
}

// Casts and resolves the prep spell so its ForgetOnCast effect is running.
void runPrep(Server_Player *player, Server_Card *prep)
{
    GameEventStorage ges;
    Command_ResolveCard cmd;
    cmd.set_card_id(prep->getId());
    ResponseContainer rc(0);
    resolveFromUnder(player, cmd.card_id(), ges);
    ASSERT_EQ(player->cmdResolveCard(cmd, rc, ges), Response::RespOk);
}

TEST_F(EffectForgetOnCastTest, TheEffectPricesOnlyTheNextSpellAndEndsWhenItResolves)
{
    startGame();
    Server_Player *p = players[0];
    runPrep(p, put(p, "Test Prep", ZoneNames::STACK));
    Server_Card *first = put(p, "Test Gem", ZoneNames::STACK);
    Server_Card *second = put(p, "Test Gem", ZoneNames::STACK);
    EXPECT_EQ(priced(p, first), "1");
    EXPECT_EQ(priced(p, second), "2");

    GameEventStorage ges;
    ASSERT_EQ(resolveSpell(p, first, ges), Response::RespOk);
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
    EXPECT_EQ(priced(p, second), "2");
}

TEST_F(EffectForgetOnCastTest, UndoResolveBringsTheEffectBackBound)
{
    startGame();
    Server_Player *p = players[0];
    runPrep(p, put(p, "Test Prep", ZoneNames::STACK));
    Server_Card *first = put(p, "Test Gem", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolveSpell(p, first, ges), Response::RespOk);
    ASSERT_TRUE(game->getEffectStatics().isEmpty());

    GameEventStorage undo;
    ASSERT_EQ(undoResolve(p, undo), Response::RespOk);
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    EXPECT_EQ(priced(p, first), "1");
}

TEST_F(EffectForgetOnCastTest, ASpellThatDoesNotMatchTheSelectorLeavesTheEffectWaiting)
{
    startGame();
    Server_Player *p = players[0];
    runPrep(p, put(p, "Test Ramp", ZoneNames::STACK));
    Server_Card *bear = put(p, "Test Bear", ZoneNames::STACK);
    EXPECT_EQ(priced(p, bear), "1 G");
    GameEventStorage ges;
    ASSERT_EQ(resolveSpell(p, bear, ges), Response::RespOk);
    EXPECT_EQ(game->getEffectStatics().size(), 1); // still running, unbound
    EXPECT_EQ(priced(p, put(p, "Test Gem", ZoneNames::STACK)), "1");
}

TEST_F(EffectForgetOnCastTest, AnOpponentsSpellNeverBindsTheEffect)
{
    startGame();
    runPrep(players[0], put(players[0], "Test Prep", ZoneNames::STACK));
    EXPECT_EQ(priced(players[1], put(players[1], "Test Gem", ZoneNames::STACK)), "2");
    EXPECT_EQ(priced(players[0], put(players[0], "Test Gem", ZoneNames::STACK)), "1");
}

TEST_F(EffectForgetOnCastTest, MovingTheBoundSpellOffTheStackByHandEndsTheEffect)
{
    startGame();
    Server_Player *p = players[0];
    runPrep(p, put(p, "Test Prep", ZoneNames::STACK));
    Server_Card *first = put(p, "Test Gem", ZoneNames::STACK);
    ASSERT_EQ(game->getEffectStatics().size(), 1);

    Command_MoveCard cmd;
    cmd.set_start_player_id(p->getPlayerId());
    cmd.set_start_zone(ZoneNames::STACK);
    cmd.set_target_player_id(p->getPlayerId());
    cmd.set_target_zone(ZoneNames::HAND);
    cmd.mutable_cards_to_move()->add_card()->set_card_id(first->getId());
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(p->cmdMoveCard(cmd, rc, ges), Response::RespOk);
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
}

} // namespace
