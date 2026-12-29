/**
 * @file pump_zero_amount_test.cpp
 * @brief #4493: Pump and PumpAll whose amount works out to 0 resolve as a no-op instead of "not automated yet ()".
 *        Scripted forms plus the real Forge scripts of the cards from the issue (skipped when FORGE_CARDSFOLDER is
 *        unset).
 * @ingroup Tests
 */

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
#include <QList>
#include <QProcessEnvironment>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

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
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"mote", "Name:Test Mote\nManaCost:0\nTypes:Artifact Creature Mote\nPT:0/1\n"},
    {"pumpx", "Name:Test Pump X\nManaCost:G\nTypes:Instant\n"
              "A:SP$ Pump | ValidTgts$ Creature | NumAtt$ +X | NumDef$ +X\n"
              "SVar:X:Count$Valid Creature.attacking\n"},
    {"pumpnegx", "Name:Test Pump Neg X\nManaCost:B\nTypes:Instant\n"
                 "A:SP$ Pump | ValidTgts$ Creature | NumAtt$ -X\n"
                 "SVar:X:Count$Valid Creature.attacking\n"},
    {"pumpallx", "Name:Test PumpAll X\nManaCost:1 G\nTypes:Sorcery\n"
                 "A:SP$ PumpAll | ValidCards$ Creature | NumAtt$ +X | NumDef$ +X\n"
                 "SVar:X:Count$Valid Creature.attacking\n"},
    {"pumpallnegx", "Name:Test PumpAll Neg X\nManaCost:1 B\nTypes:Sorcery\n"
                    "A:SP$ PumpAll | ValidCards$ Creature | NumAtt$ -X | NumDef$ -X\n"
                    "SVar:X:Count$Valid Creature.attacking\n"},
    {"pumpbad", "Name:Test Pump Bad Amount\nManaCost:U\nTypes:Instant\n"
                "A:SP$ Pump | ValidTgts$ Creature | NumAtt$ +X\n"
                "SVar:X:Sacrificed$CardPower\n"},
    {"pumpeot", "Name:Test Pump EOT Zero\nManaCost:G\nTypes:Instant\n"
                "A:SP$ Pump | ValidTgts$ Creature | NumAtt$ +X | AtEOT$ Sacrifice\n"
                "SVar:X:Count$Valid Creature.attacking\n"},
};

const char *kRealScripts[][2] = {
    {"j/jazal_goldmane.txt", "jazal"},
    {"c/call_for_blood.txt", "call"},
    {"i/ichor_explosion.txt", "ichor"},
    {"o/oboro_envoy.txt", "oboro"},
    {"t/the_wandering_minstrel.txt", "minstrel"},
};

QString realScript(const QString &file)
{
    const QString folder = QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER");
    QFile f(folder + "/" + file);
    return !folder.isEmpty() && f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
}

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Pump X", "Test Pump Neg X", "Test PumpAll X", "Test PumpAll Neg X",
                             "Test Pump Bad Amount", "Test Pump EOT Zero", "Jazal Goldmane", "Call for Blood",
                             "Ichor Explosion", "Oboro Envoy", "The Wandering Minstrel"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 4; ++i) {
        deck.addCard("Test Bear", "main");
        deck.addCard("Test Mote", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class PumpZeroAmountTest : public ::testing::Test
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
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        for (const auto &[file, key] : kRealScripts) {
            if (const QString text = realScript(file); !text.isEmpty()) {
                server.library.addScript(key, text);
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
        game->setActivePhase(3); // first main phase
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from hand or library to @p to and returns it.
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

    static void emptyHand(Server_Player *player)
    {
        Server_CardZone *hand = zone(player, ZoneNames::HAND);
        Server_CardZone *grave = zone(player, ZoneNames::GRAVE);
        while (!hand->getCards().isEmpty()) {
            Server_Card *card = hand->getCards().last();
            CardToMove move;
            move.set_card_id(card->getId());
            GameEventStorage ges;
            ASSERT_EQ(player->moveCard(ges, hand, {&move}, grave, 0, 0), Response::RespOk);
        }
    }

    static Server_Counter *counter(Server_Player *player, const QString &name)
    {
        for (Server_Counter *c : player->getCounters()) {
            if (c->getName() == name) {
                return c;
            }
        }
        return nullptr;
    }

    static void setPool(Server_Player *player, const QString &name, int value)
    {
        Server_Counter *c = counter(player, name);
        ASSERT_NE(c, nullptr);
        ASSERT_TRUE(c->setCount(value) || c->getCount() == value);
    }

    static Response::ResponseCode arrowToCard(Server_Player *player, const Server_Card *spell, Server_Card *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(spell->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(target->getZone()->getName().toStdString());
        cmd.set_target_card_id(target->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode pay(Server_Player *player, const Server_Card *spell, GameEventStorage &ges)
    {
        Command_PayCost cmd;
        cmd.set_card_id(spell->getId());
        ResponseContainer rc(0);
        return player->cmdPayCost(cmd, rc, ges);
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

    static Server_Card *activate(Server_Player *player, const Server_Card *source, bool payCost, GameEventStorage &ges)
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(source->getId());
        cmd.set_ability_index(0);
        cmd.set_pay_cost(payCost);
        ResponseContainer rc(0);
        EXPECT_EQ(player->cmdActivateAbility(cmd, rc, ges), Response::RespOk) << refusalOf(ges).toStdString();
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext) &&
                event.GetExtension(Event_GameLogNotice::ext).notice_type() == Event_GameLogNotice::ABILITY_ACTIVATED) {
                return zone(player, ZoneNames::STACK)->getCard(event.GetExtension(Event_GameLogNotice::ext).card_id());
            }
        }
        return nullptr;
    }
};

#define NEED_REAL_SCRIPT(file)                                                                                         \
    if (realScript(file).isEmpty()) {                                                                                  \
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";                                                                   \
    }

TEST_F(PumpZeroAmountTest, ScriptedPumpWithComputedZeroResolvesAsNoOp)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *bear = put(p, "Test Bear");
    Server_Card *spell = put(p, "Test Pump X", ZoneNames::STACK);
    ASSERT_TRUE(bear && spell);
    ASSERT_EQ(arrowToCard(p, spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_TRUE(refusalOf(ges).isEmpty());
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
    game->recomputeStatics(ges);
    EXPECT_EQ(bear->getPT(), QStringLiteral("2/2"));
}

TEST_F(PumpZeroAmountTest, ScriptedZeroPumpWithEndStepDutyRefusesWithReason)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *bear = put(p, "Test Bear");
    Server_Card *spell = put(p, "Test Pump EOT Zero", ZoneNames::STACK);
    ASSERT_TRUE(bear && spell);
    ASSERT_EQ(arrowToCard(p, spell, bear), Response::RespOk);
    GameEventStorage ges;
    EXPECT_EQ(resolve(p, spell, ges), Response::RespContextError);
    EXPECT_TRUE(refusalOf(ges).contains(QStringLiteral("end-step action"))) << refusalOf(ges).toStdString();
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
    EXPECT_TRUE(game->getEndStepDuties().isEmpty());
    game->recomputeStatics(ges);
    EXPECT_EQ(bear->getPT(), QStringLiteral("2/2"));
}

TEST_F(PumpZeroAmountTest, ScriptedPumpWithNegativeZeroResolvesAsNoOp)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *bear = put(p, "Test Bear");
    Server_Card *spell = put(p, "Test Pump Neg X", ZoneNames::STACK);
    ASSERT_TRUE(bear && spell);
    ASSERT_EQ(arrowToCard(p, spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_TRUE(refusalOf(ges).isEmpty());
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
    game->recomputeStatics(ges);
    EXPECT_EQ(bear->getPT(), QStringLiteral("2/2"));
}

TEST_F(PumpZeroAmountTest, ScriptedPumpAllWithComputedZeroResolvesAsNoOp)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *bear = put(p, "Test Bear");
    Server_Card *spell = put(p, "Test PumpAll X", ZoneNames::STACK);
    ASSERT_TRUE(bear && spell);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_TRUE(refusalOf(ges).isEmpty());
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
    game->recomputeStatics(ges);
    EXPECT_EQ(bear->getPT(), QStringLiteral("2/2"));
}

TEST_F(PumpZeroAmountTest, ScriptedPumpAllWithNegativeZeroResolvesAsNoOp)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *bear = put(p, "Test Bear");
    Server_Card *spell = put(p, "Test PumpAll Neg X", ZoneNames::STACK);
    ASSERT_TRUE(bear && spell);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_TRUE(refusalOf(ges).isEmpty());
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
    game->recomputeStatics(ges);
    EXPECT_EQ(bear->getPT(), QStringLiteral("2/2"));
}

TEST_F(PumpZeroAmountTest, ScriptedPumpWithUnreadableAmountStillRefusesWithAReason)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *bear = put(p, "Test Bear");
    Server_Card *spell = put(p, "Test Pump Bad Amount", ZoneNames::STACK);
    ASSERT_TRUE(bear && spell);
    ASSERT_EQ(arrowToCard(p, spell, bear), Response::RespOk);
    GameEventStorage ges;
    EXPECT_NE(resolve(p, spell, ges), Response::RespOk);
    const QString reason = refusalOf(ges);
    EXPECT_FALSE(reason.isEmpty());
    EXPECT_NE(reason, QStringLiteral("not automated yet ()"));
    EXPECT_FALSE(reason.contains(QStringLiteral("not automated yet ()")));
    EXPECT_TRUE(reason.contains(QStringLiteral("power or toughness amount"))) << reason.toStdString();
}

TEST_F(PumpZeroAmountTest, JazalGoldmaneWithNoAttackersResolves)
{
    NEED_REAL_SCRIPT("j/jazal_goldmane.txt");
    startGame();
    Server_Player *p = players[0];
    Server_Card *jazal = put(p, "Jazal Goldmane");
    ASSERT_NE(jazal, nullptr);
    jazal->setSummoningSick(false);
    setPool(p, "w", 2);
    setPool(p, "x", 3);
    GameEventStorage activated;
    Server_Card *ability = activate(p, jazal, true, activated);
    ASSERT_NE(ability, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, ability, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_TRUE(refusalOf(ges).isEmpty());
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
    game->recomputeStatics(ges);
    EXPECT_EQ(jazal->getPT(), QStringLiteral("4/4"));
}

TEST_F(PumpZeroAmountTest, CallForBloodWithZeroPowerSacrificedResolves)
{
    NEED_REAL_SCRIPT("c/call_for_blood.txt");
    startGame();
    Server_Player *p = players[0];
    Server_Card *mote = put(p, "Test Mote");
    Server_Card *victim = put(players[1], "Test Bear");
    Server_Card *spell = put(p, "Call for Blood", ZoneNames::STACK);
    ASSERT_TRUE(mote && victim && spell);
    ASSERT_EQ(arrowToCard(p, spell, victim), Response::RespOk);
    setPool(p, "b", 1);
    setPool(p, "x", 4);
    GameEventStorage payEvents;
    ASSERT_EQ(pay(p, spell, payEvents), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    GameEventStorage answerEvents;
    ASSERT_EQ(p->answerAltCostPay(*game->getPendingResolve(), {QStringLiteral("c%1").arg(mote->getId())}, answerEvents),
              Response::RespOk);
    ASSERT_TRUE(spell->getPaidSacrificed().has_value());
    ASSERT_EQ(spell->getPaidSacrificed()->first().power, 0);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_TRUE(refusalOf(ges).isEmpty());
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
    game->recomputeStatics(ges);
    EXPECT_EQ(victim->getPT(), QStringLiteral("2/2"));
}

TEST_F(PumpZeroAmountTest, IchorExplosionWithZeroPowerSacrificedResolves)
{
    NEED_REAL_SCRIPT("i/ichor_explosion.txt");
    startGame();
    Server_Player *p = players[0];
    Server_Card *mote = put(p, "Test Mote");
    Server_Card *bear = put(p, "Test Bear");
    Server_Card *spell = put(p, "Ichor Explosion", ZoneNames::STACK);
    ASSERT_TRUE(mote && bear && spell);
    setPool(p, "b", 2);
    setPool(p, "x", 5);
    GameEventStorage payEvents;
    ASSERT_EQ(pay(p, spell, payEvents), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    GameEventStorage answerEvents;
    ASSERT_EQ(p->answerAltCostPay(*game->getPendingResolve(), {QStringLiteral("c%1").arg(mote->getId())}, answerEvents),
              Response::RespOk);
    ASSERT_TRUE(spell->getPaidSacrificed().has_value());
    ASSERT_EQ(spell->getPaidSacrificed()->first().power, 0);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_TRUE(refusalOf(ges).isEmpty());
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
    game->recomputeStatics(ges);
    EXPECT_EQ(bear->getPT(), QStringLiteral("2/2"));
}

TEST_F(PumpZeroAmountTest, OboroEnvoyWithEmptyHandResolves)
{
    NEED_REAL_SCRIPT("o/oboro_envoy.txt");
    startGame();
    Server_Player *p = players[0];
    Server_Card *orobo = put(p, "Oboro Envoy");
    Server_Card *bear = put(p, "Test Bear");
    ASSERT_TRUE(orobo && bear);
    emptyHand(p);
    GameEventStorage activated;
    Server_Card *ability = activate(p, orobo, false, activated);
    ASSERT_NE(ability, nullptr);
    ASSERT_EQ(arrowToCard(p, ability, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, ability, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_TRUE(refusalOf(ges).isEmpty());
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
    game->recomputeStatics(ges);
    EXPECT_EQ(bear->getPT(), QStringLiteral("2/2"));
}

TEST_F(PumpZeroAmountTest, WanderingMinstrelWithNoTownsResolves)
{
    NEED_REAL_SCRIPT("t/the_wandering_minstrel.txt");
    startGame();
    Server_Player *p = players[0];
    Server_Card *minstrel = put(p, "The Wandering Minstrel");
    Server_Card *bear = put(p, "Test Bear");
    ASSERT_TRUE(minstrel && bear);
    setPool(p, "w", 1);
    setPool(p, "u", 1);
    setPool(p, "b", 1);
    setPool(p, "r", 1);
    setPool(p, "g", 1);
    setPool(p, "x", 3);
    GameEventStorage activated;
    Server_Card *ability = activate(p, minstrel, true, activated);
    ASSERT_NE(ability, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, ability, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_TRUE(refusalOf(ges).isEmpty());
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
    game->recomputeStatics(ges);
    EXPECT_EQ(bear->getPT(), QStringLiteral("2/2"));
}

} // namespace
