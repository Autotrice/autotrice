/** @file train_t8_484_damage_removes_counters_then_something_happens_test.cpp
 *  @brief t8-484: the links after a "prevent that damage and remove that many counters" line run once the counters
 *         are off, reading the removed count (a remembered number) or the damage amount. Made-up cards.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/effect_support.h"
#include "game/game_config.h"
#include "game/server_arrow.h"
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
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/replacement_spec.h>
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

// The shapes of the four cards, with the card names replaced:
// - Spirit Guide is Sekki: the tail reads the DAMAGE amount, not the counters removed.
// - Rememberer is Bloatfly Swarm / Magma Pummeler: the tail reads the counters REMOVED, then a Cleanup ends it.
const char *kScripts[][2] = {
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"bolt3", "Name:Test Bolt Three\nManaCost:R\nTypes:Instant\nA:SP$ DealDamage | ValidTgts$ Any | NumDmg$ 3\n"},
    {"bolt5", "Name:Test Bolt Five\nManaCost:R\nTypes:Instant\nA:SP$ DealDamage | ValidTgts$ Any | NumDmg$ 5\n"},
    {"spiritguide",
     "Name:Test Spirit Guide\nManaCost:5 G G G\nTypes:Legendary Creature Spirit\nPT:3/5\n"
     "R:Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ Card.Self | ReplaceWith$ GuideCounters | "
     "PreventionEffect$ True | AlwaysReplace$ True | Description$ x\n"
     "SVar:GuideCounters:DB$ RemoveCounter | CounterType$ P1P1 | CounterNum$ GuideX | SubAbility$ GuideGain\n"
     "SVar:GuideGain:DB$ GainLife | Defined$ You | LifeAmount$ GuideX\n"
     "SVar:GuideX:ReplaceCount$DamageAmount\n"},
    {"rememberer",
     "Name:Test Rememberer\nManaCost:2 G\nTypes:Creature Spirit\nPT:2/4\n"
     "R:Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ Card.Self+counters_GE1_P1P1 | ReplaceWith$ "
     "RememberCounters | PreventionEffect$ True | AlwaysReplace$ True | Description$ x\n"
     "SVar:RememberCounters:DB$ RemoveCounter | Defined$ ReplacedTarget | CounterType$ P1P1 | CounterNum$ "
     "RememberX | RememberAmount$ True | SubAbility$ RememberGain\n"
     "SVar:RememberGain:DB$ GainLife | Defined$ You | LifeAmount$ RememberZ | SubAbility$ RememberCleanup\n"
     "SVar:RememberZ:Count$RememberedNumber\n"
     "SVar:RememberX:ReplaceCount$DamageAmount\n"
     "SVar:RememberCleanup:DB$ Cleanup | ClearRemembered$ True\n"},
    {"pummeler",
     "Name:Test Pummeler\nManaCost:2 R R\nTypes:Creature Elemental\nPT:2/4\n"
     "R:Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ Card.Self+counters_GE1_P1P1 | ReplaceWith$ "
     "PumCounters | PreventionEffect$ True | AlwaysReplace$ True | Description$ x\n"
     "SVar:PumCounters:DB$ RemoveCounter | Defined$ ReplacedTarget | CounterType$ P1P1 | CounterNum$ PumY | "
     "RememberRemoved$ True | SubAbility$ PumTrigger\n"
     "SVar:PumY:ReplaceCount$DamageAmount\n"
     "SVar:PumTrigger:DB$ ImmediateTrigger | Execute$ PumDamage | RememberSVarAmount$ PumZ | SubAbility$ "
     "PumCleanup | TriggerDescription$ x\n"
     "SVar:PumDamage:DB$ DealDamage | ValidTgts$ Any | NumDmg$ Count$TriggerRememberAmount\n"
     "SVar:PumZ:Count$RememberedSize\n"
     "SVar:PumCleanup:DB$ Cleanup | ClearRemembered$ True\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 6; ++i) {
        deck.addCard("Test Bear", "main");
        deck.addCard("Test Bolt Three", "main");
        deck.addCard("Test Bolt Five", "main");
        deck.addCard("Test Spirit Guide", "main");
        deck.addCard("Test Rememberer", "main");
        deck.addCard("Test Pummeler", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class DamageRemovesCountersThenSomethingTest : public ::testing::Test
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
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
        }
        server.library.addTokenScript("c_1_1_spirit", "Name:Spirit Token\nManaCost:no cost\nColors:colorless\n"
                                                      "Types:Creature Spirit\nPT:1/1\nOracle:\n");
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
    static Server_Card *put(Server_Player *player, const QString &name, const char *zone = ZoneNames::TABLE)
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

    static void setCounter(Server_Card *card, const char *type, int value)
    {
        (void)card->setCounterByType(QString::fromLatin1(type), value);
    }

    static int counters(const Server_Card *card, const char *type)
    {
        const int id = card->counterIdForType(QString::fromLatin1(type));
        return id < 0 ? 0 : card->getCounter(id);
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

    /// Bolts @p target from @p caster and returns the resolve storage.
    GameEventStorage bolt(Server_Player *caster, Server_Card *target, const char *spell = "Test Bolt Three")
    {
        Server_Card *boltCard = put(caster, QString::fromLatin1(spell), ZoneNames::STACK);
        EXPECT_EQ(arrow(caster, boltCard, target), Response::RespOk);
        GameEventStorage ges;
        EXPECT_EQ(resolve(caster, boltCard, ges), Response::RespOk) << refusalOf(ges).toStdString();
        return ges;
    }
};

// The parser keeps the tail of the removal body: without it the line is refused.
TEST_F(DamageRemovesCountersThenSomethingTest, AParsedRemovalCarriesItsTail)
{
    rules::CardFace face;
    face.replacements.append(rules::ScriptAbility::parse(
        "Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ Card.Self | ReplaceWith$ Lose | "
        "PreventionEffect$ True | AlwaysReplace$ True"));
    face.svars.insert("Lose", "DB$ RemoveCounter | CounterType$ P1P1 | CounterNum$ X | SubAbility$ Grow");
    face.svars.insert("Grow", "DB$ GainLife | Defined$ You | LifeAmount$ Y");
    face.svars.insert("X", "ReplaceCount$DamageAmount");
    face.svars.insert("Y", "Count$RememberedNumber");
    const rules::ReplacementSpec spec = rules::ReplacementSpec::parse(face, face.replacements[0]);
    ASSERT_EQ(spec.kind, rules::ReplacementSpec::DamageCounterRemovalLine);
    EXPECT_TRUE(spec.damageRemoval.tail.isValid());
    EXPECT_EQ(spec.damageRemoval.tail.api, QStringLiteral("GainLife"));
}

// Sekki: the tail reads the damage amount, not the counters removed (two counters, three damage).
TEST_F(DamageRemovesCountersThenSomethingTest, TailReadsTheDamageAmountWhenTheCardNamesIt)
{
    startGame();
    Server_Card *guide = put(players[0], "Test Spirit Guide");
    ASSERT_TRUE(guide);
    setCounter(guide, "P1P1", 2);
    const int life = players[0]->getLifeTotal();
    bolt(players[1], guide);
    EXPECT_EQ(counters(guide, "P1P1"), 0);
    EXPECT_EQ(guide->getDamage(), 0);
    EXPECT_EQ(players[0]->getLifeTotal(), life + 3);
}

// Bloatfly Swarm / Magma Pummeler: the tail reads the counters removed (damage above the counter count).
TEST_F(DamageRemovesCountersThenSomethingTest, TailReadsTheRemovedCountWhenTheCardNamesThat)
{
    startGame();
    Server_Card *rememberer = put(players[0], "Test Rememberer");
    ASSERT_TRUE(rememberer);
    setCounter(rememberer, "P1P1", 2);
    const int life = players[0]->getLifeTotal();
    bolt(players[1], rememberer, "Test Bolt Five");
    EXPECT_EQ(counters(rememberer, "P1P1"), 0);
    EXPECT_EQ(rememberer->getDamage(), 0);
    EXPECT_EQ(players[0]->getLifeTotal(), life + 2); // two counters came off, not five damage
}

// Magma Pummeler: the reflexive trigger carries the removed count as its remembered number.
TEST_F(DamageRemovesCountersThenSomethingTest, ReflexiveTailCarriesTheRemovedCount)
{
    startGame();
    Server_Card *pummeler = put(players[0], "Test Pummeler");
    ASSERT_TRUE(pummeler);
    setCounter(pummeler, "P1P1", 3);
    bolt(players[1], pummeler, "Test Bolt Five");
    EXPECT_EQ(counters(pummeler, "P1P1"), 0);
    Server_Card *offer = nullptr;
    for (Server_Card *c : players[0]->getZones().value(ZoneNames::STACK)->getCards()) {
        if (c->isOfferedTrigger()) {
            offer = c;
        }
    }
    ASSERT_NE(offer, nullptr);
    EXPECT_EQ(offer->getOfferedTriggerSvar(), QStringLiteral("PumDamage"));
    EXPECT_EQ(offer->getOfferedEventRememberedAmount(), 3);
}

TEST_F(DamageRemovesCountersThenSomethingTest, ZeroCountersLeavesTheLineInactive)
{
    startGame();
    Server_Card *rememberer = put(players[0], "Test Rememberer");
    ASSERT_TRUE(rememberer);
    const int life = players[0]->getLifeTotal();
    bolt(players[1], rememberer);
    EXPECT_EQ(rememberer->getDamage(), 3);
    EXPECT_EQ(players[0]->getLifeTotal(), life);
}

TEST_F(DamageRemovesCountersThenSomethingTest, UndoTakesBackTheCountersAndTheTail)
{
    startGame();
    Server_Card *rememberer = put(players[0], "Test Rememberer");
    ASSERT_TRUE(rememberer);
    setCounter(rememberer, "P1P1", 5);
    const int life = players[0]->getLifeTotal();
    bolt(players[1], rememberer);
    EXPECT_EQ(counters(rememberer, "P1P1"), 2);
    EXPECT_EQ(players[0]->getLifeTotal(), life + 3);
    ASSERT_EQ(undoResolve(players[1]), Response::RespOk);
    EXPECT_EQ(counters(rememberer, "P1P1"), 5);
    EXPECT_EQ(players[0]->getLifeTotal(), life);
}

} // namespace
