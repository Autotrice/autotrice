/** @file amass_protect_test.cpp
 *  @brief Tests for Amass and Protection: the support checks, the token or the chosen Army getting counters and the
 *         type, and undo. Scripts are made-up cards.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <iostream>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_create_counter.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is defined by the linked server library; this test only assigns it.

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
    {"prolif", "Name:Test Zombiemass\nManaCost:2 U\nTypes:Sorcery\nA:SP$ Amass | Type$ Zombie | Num$ 2\n"},
    {"amassorc", "Name:Test Orcmass\nManaCost:2 U\nTypes:Sorcery\nA:SP$ Amass | Type$ Orc | Num$ 1\n"},
    {"amassgob", "Name:Test Gobmass\nManaCost:2 U\nTypes:Sorcery\nA:SP$ Amass | Type$ Goblin | Num$ 1\n"},
    {"amassx", "Name:Test Amass X\nManaCost:2 U\nTypes:Sorcery\nA:SP$ Amass | Type$ Zombie | Num$ X\nSVar:X:Number$3\n"},
    {"amasszero", "Name:Test Amass Zero\nManaCost:2 U\nTypes:Sorcery\nA:SP$ Amass | Type$ Zombie | Num$ X\nSVar:X:Number$2/Minus.2\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    deck.addCard("Test Zombiemass", "main");
    deck.addCard("Test Orcmass", "main");
    deck.addCard("Test Gobmass", "main");
    deck.addCard("Test Amass X", "main");
    deck.addCard("Test Amass Zero", "main");
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class AmassProtectTest : public ::testing::Test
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
        server.library.addTokenScript("b_0_0_zombie_army", "Name:Zombie Army Token\nManaCost:no cost\nColors:black\nTypes:Creature Zombie Army\nPT:0/0\nOracle:\n");
        server.library.addTokenScript("b_0_0_orc_army", "Name:Orc Army Token\nManaCost:no cost\nColors:black\nTypes:Creature Orc Army\nPT:0/0\nOracle:\n");
        server.library.addTokenScript("b_0_0_army", "Name:Army Token\nManaCost:no cost\nColors:black\nTypes:Creature Army\nPT:0/0\nOracle:\n");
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

    static void counters(Server_Card *card, const QString &type, int value)
    {
        EXPECT_TRUE(card->setCounterByType(type, value));
    }

    static Server_Counter *makeCounter(Server_Player *player, const char *name, int value)
    {
        Command_CreateCounter cmd;
        cmd.set_counter_name(name);
        cmd.set_value(value);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(player->cmdCreateCounter(cmd, rc, ges), Response::RespOk);
        return player->getCounters().last();
    }

    static Response::ResponseCode answer(Server_Player *player, unsigned promptId, std::initializer_list<unsigned> options,
                                         GameEventStorage &ges)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(promptId);
        for (unsigned o : options) {
            cmd.add_option(o);
        }
        ResponseContainer rc(0);
        return player->cmdPromptResponse(cmd, rc, ges);
    }

    static Event_PromptRequest requestOf(const GameEventStorage &ges, bool toOthers = false)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_PromptRequest::ext) &&
                item->getRecipients().testFlag(GameEventStorageItem::SendToOthers) == toOthers) {
                return event.GetExtension(Event_PromptRequest::ext);
            }
        }
        return {};
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }
};



int plus(Server_Card *c)
{
    return c->getCounter(c->counterIdForType("+1/+1"));
}

QList<Server_Card *> tokensOf(Server_Player *p)
{
    QList<Server_Card *> out;
    for (Server_Card *c : p->getZones().value(ZoneNames::TABLE)->getCards()) {
        if (!c->getTokenScript().isEmpty()) {
            out.append(c);
        }
    }
    return out;
}

TEST_F(AmassProtectTest, SupportChecks)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ Amass | Type$ Orc | Num$ 3")), QStringList{});
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("DB$ Amass | Num$ 3")).isEmpty());
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("DB$ Amass | Type$ Orc | Num$ X")).isEmpty());
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse(
                  "SP$ Protection | ValidTgts$ Creature.YouCtrl | Gains$ Choice | Choices$ AnyColor")),
              QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("AB$ Protection | Defined$ Self | Gains$ red")), QStringList{});
    // #2236 reads a card type as a fixed quality (`Protection:Card.Artifact`); a creature type is still not read.
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("AB$ Protection | Defined$ Self | Gains$ Artifact")),
              QStringList{});
    EXPECT_EQ(
        checkAbilityLink(ScriptAbility::parse("AB$ Protection | Defined$ Self | Gains$ red | Duration$ Permanent")),
        QStringList{});
    EXPECT_FALSE(
        checkAbilityLink(ScriptAbility::parse("AB$ Protection | Defined$ Self | Gains$ red | Duration$ UntilNextTurn"))
            .isEmpty());
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("AB$ Protection | Defined$ Self | Gains$ Dragon")).isEmpty());
    EXPECT_NE(EffectHandlerRegistry::instance().find(QStringLiteral("Amass")), nullptr);
    EXPECT_NE(EffectHandlerRegistry::instance().find(QStringLiteral("Protection")), nullptr);
}

TEST_F(AmassProtectTest, MakesTypedArmyWhenNoneAndUndoes)
{
    startGame();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Zombiemass", ZoneNames::STACK), ges), Response::RespOk);
    ASSERT_EQ(requestOf(ges).prompt().options_size(), 0); // nothing to choose
    const QList<Server_Card *> made = tokensOf(players[0]);
    ASSERT_EQ(made.size(), 1);
    EXPECT_EQ(made[0]->getTokenScript(), QStringLiteral("b_0_0_zombie_army"));
    EXPECT_EQ(plus(made[0]), 2);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(tokensOf(players[0]).isEmpty());
}

TEST_F(AmassProtectTest, GenericArmyGetsTheTypeAndExistingArmyGetsCounters)
{
    startGame();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Gobmass", ZoneNames::STACK), ges), Response::RespOk);
    QList<Server_Card *> made = tokensOf(players[0]);
    ASSERT_EQ(made.size(), 1);
    EXPECT_EQ(made[0]->getTokenScript(), QStringLiteral("b_0_0_army"));
    EXPECT_EQ(plus(made[0]), 1);
    ASSERT_EQ(game->getEotBuffs().size(), 1);
    EXPECT_EQ(game->getEotBuffs()[0].addTypes, QStringList{"Goblin"});
    EXPECT_EQ(game->getEotBuffs()[0].duration.kind, serverrules::Duration::Kind::Permanent);

    // Now an Army exists: no new token, the counter goes on it, and an Orc amass adds the type.
    GameEventStorage ges2;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Orcmass", ZoneNames::STACK), ges2), Response::RespOk);
    made = tokensOf(players[0]);
    ASSERT_EQ(made.size(), 1);
    EXPECT_EQ(plus(made[0]), 2);
    EXPECT_EQ(game->getEotBuffs().size(), 2);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(plus(tokensOf(players[0])[0]), 1);
    EXPECT_EQ(game->getEotBuffs().size(), 1);
}

TEST_F(AmassProtectTest, AsksWhichArmyWhenSeveral)
{
    startGame();
    // Two Armies: made by resolving the typed token plan via two separate controllers' tokens is not possible, so
    // put a second token by hand through the Zombie amass on a board that already holds an Orc Army.
    GameEventStorage g1;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Orcmass", ZoneNames::STACK), g1), Response::RespOk);
    Server_CardZone *table = players[0]->getZones().value(ZoneNames::TABLE);
    GameEventStorage g2;
    Server_Card *second = players[0]->createTokenCard(table, {"Orc Army Token", QString()}, qMax(0, table->getFreeGridColumn(-1, 2, "Orc Army Token", false)), 2, QString(), true, g2,
                                                      false, "b", "0/0");
    second->setTokenScript("b_0_0_orc_army");
    ASSERT_EQ(tokensOf(players[0]).size(), 2);
    GameEventStorage g3;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Zombiemass", ZoneNames::STACK), g3), Response::RespOk);
    const Event_PromptRequest req = requestOf(g3);
    ASSERT_EQ(req.prompt().options_size(), 2);
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], req.prompt().prompt_id(), {1}, done), Response::RespOk);
    EXPECT_EQ(plus(second), 2);
}

} // namespace

TEST_F(AmassProtectTest, AComputedAmountGivesThatManyCounters)
{
    startGame();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Amass X", ZoneNames::STACK), ges), Response::RespOk);
    const QList<Server_Card *> made = tokensOf(players[0]);
    ASSERT_EQ(made.size(), 1);
    EXPECT_EQ(plus(made[0]), 3);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(tokensOf(players[0]).isEmpty());
}

TEST_F(AmassProtectTest, AComputedAmountOfZeroStillMakesTheArmyWithoutCounters)
{
    startGame();
    GameEventStorage zero;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Amass Zero", ZoneNames::STACK), zero), Response::RespOk);
    const QList<Server_Card *> made = tokensOf(players[0]);
    ASSERT_EQ(made.size(), 1);
    EXPECT_EQ(made[0]->getTokenScript(), QStringLiteral("b_0_0_zombie_army"));
    EXPECT_EQ(plus(made[0]), 0);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(tokensOf(players[0]).isEmpty());
}

TEST_F(AmassProtectTest, AComputedAmountOfZeroTypesAnExistingArmyAndAddsNoCounters)
{
    startGame();
    GameEventStorage g1;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Gobmass", ZoneNames::STACK), g1), Response::RespOk);
    ASSERT_EQ(tokensOf(players[0]).size(), 1);
    EXPECT_EQ(plus(tokensOf(players[0])[0]), 1);
    GameEventStorage g2;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Amass Zero", ZoneNames::STACK), g2), Response::RespOk);
    ASSERT_EQ(tokensOf(players[0]).size(), 1);
    EXPECT_EQ(plus(tokensOf(players[0])[0]), 1);
    EXPECT_EQ(game->getEotBuffs().size(), 2); // Goblin from the first, Zombie from the zero amass
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(game->getEotBuffs().size(), 1);
}
