/** @file each_damage_players_test.cpp
 *  @brief EachDamage with player recipients: EachDamage with player recipients
 *         Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_card_effects.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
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
#include <libcockatrice/rules/card_script_library.h>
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
    {"golem", "Name:Test Golem\nManaCost:4\nTypes:Creature Golem\nPT:4/4\n"},
    {"leech", "Name:Test Leech\nManaCost:1 B\nTypes:Creature Leech\nPT:1/1\nK:Lifelink\n"},
    {"watcher", "Name:Test Life Watcher\nManaCost:1 W\nTypes:Enchantment\n"
                "T:Mode$ LifeGained | ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ TrigCounter | "
                "TriggerDescription$ Whenever you gain life, put a +1/+1 counter on CARDNAME.\n"
                "SVar:TrigCounter:DB$ PutCounter | Defined$ Self | CounterType$ P1P1 | CounterNum$ 1\n"},
    {"walker", "Name:Test Walker\nManaCost:3 U\nTypes:Legendary Planeswalker Tester\nLoyalty:3\n"},
    {"siege", "Name:Test Siege\nManaCost:2 R\nTypes:Battle Siege\nDefense:5\n"},
    {"doubler", "Name:Test Doubler\nManaCost:2 R\nTypes:Artifact\n"
                "R:Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ Permanent,Player | "
                "ReplaceWith$ DmgTwice\n"
                "SVar:DmgTwice:DB$ ReplaceEffect | VarName$ DamageAmount | VarValue$ X\n"
                "SVar:X:ReplaceCount$DamageAmount/Twice\n"},
    {"zap", "Name:Test Zap\nManaCost:1 R\nTypes:Sorcery\n"
            "A:SP$ EachDamage | ValidCards$ Creature.YouCtrl | NumDmg$ Count$CardPower | ValidTgts$ Player\n"},
    {"zapwalker", "Name:Test Zap Walker\nManaCost:1 R\nTypes:Sorcery\n"
                  "A:SP$ EachDamage | ValidCards$ Creature.YouCtrl | NumDmg$ Count$CardPower | "
                  "ValidTgts$ Planeswalker\n"},
    {"zapmixed", "Name:Test Zap Mixed\nManaCost:1 R\nTypes:Sorcery\n"
                 "A:SP$ EachDamage | ValidCards$ Creature.YouCtrl | NumDmg$ Count$CardPower | "
                 "ValidTgts$ Player,Planeswalker\n"},
    {"zapbattle", "Name:Test Zap Battle\nManaCost:1 R\nTypes:Sorcery\n"
                  "A:SP$ EachDamage | ValidCards$ Creature.YouCtrl | NumDmg$ Count$CardPower | ValidTgts$ Battle\n"},
    {"burnall", "Name:Test Burn All\nManaCost:1 R\nTypes:Sorcery\n"
                "A:SP$ EachDamage | ValidCards$ Creature.YouCtrl | NumDmg$ Count$CardPower | Defined$ Opponent\n"},
    {"selfhit", "Name:Test Self Hit\nManaCost:1 R\nTypes:Sorcery\n"
                "A:SP$ EachDamage | ValidCards$ Creature.YouCtrl | NumDmg$ 1 | Defined$ You\n"},
    {"zaptarget", "Name:Test Zap Target\nManaCost:1 R\nTypes:Sorcery\n"
                  "A:SP$ EachDamage | ValidTgts$ Creature | ValidCards$ Creature.YouCtrl | NumDmg$ 1 | "
                  "Defined$ Targeted\n"},
    {"duel", "Name:Test Duel\nManaCost:1 G\nTypes:Instant\n"
             "A:SP$ TargetOnly | ValidTgts$ Creature.YouCtrl | SubAbility$ DBEach\n"
             "SVar:DBEach:DB$ EachDamage | ValidTgts$ Creature.OppCtrl | ToEachOther$ Targeted | "
             "NumDmg$ Count$CardToughness\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Zap", "Test Zap Walker", "Test Zap Battle", "Test Burn All", "Test Self Hit",
                             "Test Duel", "Test Doubler", "Test Zap Target", "Test Zap Mixed"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 6; ++i) {
        deck.addCard("Test Bear", "main");
        deck.addCard("Test Golem", "main");
        deck.addCard("Test Leech", "main");
        deck.addCard("Test Life Watcher", "main");
        deck.addCard("Test Walker", "main");
        deck.addCard("Test Siege", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class EachDamagePlayersTest : public ::testing::Test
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

    /// A prevention shield of @p amount on @p card.
    void shield(const Server_Card *card, int amount)
    {
        EndOfTurnBuff buff;
        buff.targetPlayerId = card->getZone()->getPlayer()->getPlayerId();
        buff.targetCardId = card->getId();
        buff.preventAmount = amount;
        buff.sourceName = "Test Ward";
        game->addEotBuffs({buff});
    }
};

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

TEST_F(EachDamagePlayersTest, TargetedPlayerTakesEachCreaturesPowerAndUndoes)
{
    startGame();
    put(players[0], "Test Golem");
    put(players[0], "Test Bear");
    Server_Card *spell = put(players[0], "Test Zap", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, players[1]), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(life(players[1]), 40 - 6);
    EXPECT_EQ(life(players[2]), 40);
    EXPECT_EQ(life(players[0]), 40);
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(life(players[1]), 40);
}

TEST_F(EachDamagePlayersTest, DefinedOpponentsAllTakeTheDamage)
{
    startGame();
    put(players[0], "Test Golem");
    Server_Card *spell = put(players[0], "Test Burn All", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(life(players[1]), 36);
    EXPECT_EQ(life(players[2]), 36);
    EXPECT_EQ(life(players[0]), 40);
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(life(players[1]), 40);
    EXPECT_EQ(life(players[2]), 40);
}

TEST_F(EachDamagePlayersTest, DefinedYouTakesTheDamage)
{
    startGame();
    put(players[0], "Test Bear");
    put(players[0], "Test Golem");
    Server_Card *spell = put(players[0], "Test Self Hit", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(life(players[0]), 38);
}

TEST_F(EachDamagePlayersTest, LifelinkDamagerGainsTheDamageItDeals)
{
    startGame();
    put(players[0], "Test Leech");
    Server_Card *spell = put(players[0], "Test Zap", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, players[1]), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(life(players[1]), 39);
    EXPECT_EQ(life(players[0]), 41) << "the 1/1 Lifelink Leech gained 1 life";
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(life(players[1]), 40);
    EXPECT_EQ(life(players[0]), 40);
}

TEST_F(EachDamagePlayersTest, EachDamageLifelinkGainsLifeOnceForTheDamageEvent)
{
    startGame();
    put(players[0], "Test Life Watcher");
    put(players[0], "Test Leech");
    Server_Card *spell = put(players[0], "Test Burn All", ZoneNames::STACK);
    GameEventStorage ges;
    GameCommand command;
    command.MutableExtension(Command_ResolveCard::ext)->set_card_id(spell->getId());
    ResponseContainer rc(0);
    ASSERT_EQ(players[0]->processGameCommand(command, rc, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(life(players[0]), 42) << "the Leech dealt 1 to each of two opponents";
    int offered = 0;
    for (const Server_Card *card : zone(players[0], ZoneNames::STACK)->getCards()) {
        if (card->isOfferedTrigger()) {
            offered += card->getOfferCount();
        }
    }
    EXPECT_EQ(offered, 1) << "one lifelink event offers one LifeGained trigger";
}

TEST_F(EachDamagePlayersTest, TwoTargetedCreaturesDamageEachOtherByToughness)
{
    startGame();
    Server_Card *golem = put(players[0], "Test Golem");
    Server_Card *bear = put(players[1], "Test Bear");
    Server_Card *spell = put(players[0], "Test Duel", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, golem), Response::RespOk);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(golem->getDamage(), 2);                                    // the bear's toughness
    EXPECT_EQ(zone(players[1], ZoneNames::GRAVE)->getCards().size(), 1); // the golem's 4 killed the bear
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(golem->getDamage(), 0);
    EXPECT_EQ(zone(players[1], ZoneNames::TABLE)->getCards().size(), 1);
}

// #2454: `Defined$ Targeted` beside `ValidTgts$ Creature` restates the arrow (Case of the Gateway Express): the
// targeted creature is damaged, not refused as "a player".
TEST_F(EachDamagePlayersTest, DefinedTargetedBesideACreatureTargetDamagesThatCreatureAndUndoes)
{
    startGame();
    put(players[0], "Test Golem");
    Server_Card *bear = put(players[1], "Test Bear");
    Server_Card *spell = put(players[0], "Test Zap Target", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_TRUE(refusalOf(ges).isEmpty()) << refusalOf(ges).toStdString();
    EXPECT_EQ(bear->getDamage(), 1);
    EXPECT_EQ(life(players[1]), 40);
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(bear->getDamage(), 0);
}

static int counterOf(const Server_Card *card, const char *kind)
{
    return card->getCounter(card->counterIdForType(QString::fromLatin1(kind)));
}

TEST_F(EachDamagePlayersTest, PlaneswalkerRecipientLosesLoyaltyAndUndoes)
{
    startGame();
    put(players[0], "Test Golem"); // 4 power
    Server_Card *walker = put(players[1], "Test Walker");
    ASSERT_TRUE(walker->setCounterByType(QStringLiteral("loyalty"), 6));
    Server_Card *spell = put(players[0], "Test Zap Walker", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, walker), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(counterOf(walker, "loyalty"), 2);
    EXPECT_EQ(walker->getDamage(), 0); // loyalty counters, not marked damage
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(counterOf(walker, "loyalty"), 6);
}

// t8-844 (Sarkhan the Mad): "target player or planeswalker" takes the damage whichever of the two was chosen.
TEST_F(EachDamagePlayersTest, PlayerOrPlaneswalkerTargetTakesDamageAndUndoes)
{
    startGame();
    put(players[0], "Test Golem"); // 4 power
    Server_Card *walker = put(players[1], "Test Walker");
    ASSERT_TRUE(walker->setCounterByType(QStringLiteral("loyalty"), 6));
    Server_Card *spell = put(players[0], "Test Zap Mixed", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, walker), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(counterOf(walker, "loyalty"), 2);
    EXPECT_EQ(life(players[1]), 40);
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(counterOf(walker, "loyalty"), 6);
}

TEST_F(EachDamagePlayersTest, PlayerOrPlaneswalkerTargetPlayerLosesLifeAndUndoes)
{
    startGame();
    put(players[0], "Test Golem");
    Server_Card *walker = put(players[1], "Test Walker");
    ASSERT_TRUE(walker->setCounterByType(QStringLiteral("loyalty"), 6));
    Server_Card *spell = put(players[0], "Test Zap Mixed", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, players[1]), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(life(players[1]), 36);
    EXPECT_EQ(counterOf(walker, "loyalty"), 6);
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(life(players[1]), 40);
}

TEST_F(EachDamagePlayersTest, BattleRecipientLosesDefenseAndUndoes)
{
    startGame();
    put(players[0], "Test Golem"); // 4 power
    Server_Card *siege = put(players[1], "Test Siege");
    ASSERT_TRUE(siege->setCounterByType(QStringLiteral("defense"), 5));
    Server_Card *spell = put(players[0], "Test Zap Battle", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, siege), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(counterOf(siege, "defense"), 1);
    EXPECT_EQ(siege->getDamage(), 0);
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(counterOf(siege, "defense"), 5);
}

TEST_F(EachDamagePlayersTest, PlaneswalkerRecipientWithAPreventionShieldStaysManual)
{
    startGame();
    put(players[0], "Test Golem");
    Server_Card *walker = put(players[1], "Test Walker");
    ASSERT_TRUE(walker->setCounterByType(QStringLiteral("loyalty"), 6));
    shield(walker, 3);
    Server_Card *spell = put(players[0], "Test Zap Walker", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, walker), Response::RespOk);
    GameEventStorage ges;
    resolve(players[0], spell, ges);
    EXPECT_FALSE(refusalOf(ges).isEmpty());
    EXPECT_EQ(counterOf(walker, "loyalty"), 6);
}

TEST_F(EachDamagePlayersTest, PlaneswalkerRecipientWithADamageReplacementStaysManual)
{
    startGame();
    put(players[0], "Test Golem");
    put(players[2], "Test Doubler");
    Server_Card *walker = put(players[1], "Test Walker");
    ASSERT_TRUE(walker->setCounterByType(QStringLiteral("loyalty"), 6));
    Server_Card *spell = put(players[0], "Test Zap Walker", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, walker), Response::RespOk);
    GameEventStorage ges;
    resolve(players[0], spell, ges);
    EXPECT_FALSE(refusalOf(ges).isEmpty());
    EXPECT_EQ(counterOf(walker, "loyalty"), 6);
}

TEST_F(EachDamagePlayersTest, PlaneswalkerWithTwoCounterKindsStaysManual)
{
    startGame();
    put(players[0], "Test Golem");
    Server_Card *walker = put(players[1], "Test Walker");
    ASSERT_TRUE(walker->setCounterByType(QStringLiteral("loyalty"), 3));
    ASSERT_TRUE(walker->setCounterByType(QStringLiteral("+1/+1"), 1));
    Server_Card *spell = put(players[0], "Test Zap Walker", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, walker), Response::RespOk);
    GameEventStorage ges;
    resolve(players[0], spell, ges);
    EXPECT_FALSE(refusalOf(ges).isEmpty());
    EXPECT_EQ(counterOf(walker, "loyalty"), 3);
    EXPECT_EQ(counterOf(walker, "+1/+1"), 1);
}

} // namespace
