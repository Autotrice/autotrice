/** @file train_t5a_gate_linkgate_condition_test.cpp
 *  @brief T5A-GATE-LINKGATE-CONDITION: the shared Condition* family on a chain link is measured by the resolver
 *         (rules::LinkGate + linkgate::check): a named condition, phases, a second presence, a negated presence,
 *         a life comparison and a player condition. A false condition does nothing and the rest of the chain runs.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_combat.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QCoreApplication>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_game_state_changed.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{

constexpr int kMain1 = 3;
constexpr int kBeginCombat = 4;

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

// Every gate spell gains 2 life and then draws a card, so a failed gate shows as 0 life and a chain that still ran.
const char *kScripts[][2] = {
    {"Test Named Gate",
     "Name:Test Named Gate\nManaCost:1\nTypes:Sorcery\nA:SP$ GainLife | Defined$ You | LifeAmount$ 2 "
     "| Condition$ Metalcraft | SubAbility$ DBDraw\nSVar:DBDraw:DB$ Draw | NumCards$ 1\n"},
    {"Test Phase Gate",
     "Name:Test Phase Gate\nManaCost:1\nTypes:Sorcery\nA:SP$ GainLife | Defined$ You | LifeAmount$ 2 "
     "| ConditionPhases$ Main1,Main2 | SubAbility$ DBDraw\nSVar:DBDraw:DB$ Draw | NumCards$ 1\n"},
    {"Test Turn Gate", "Name:Test Turn Gate\nManaCost:1\nTypes:Sorcery\nA:SP$ GainLife | Defined$ You | LifeAmount$ 2 "
                       "| ConditionOpponentTurn$ True | SubAbility$ DBDraw\nSVar:DBDraw:DB$ Draw | NumCards$ 1\n"},
    {"Test Count Gate",
     "Name:Test Count Gate\nManaCost:1\nTypes:Sorcery\nA:SP$ GainLife | Defined$ You | LifeAmount$ 2 "
     "| ConditionPresent$ Artifact.YouCtrl | ConditionPresent2$ Enchantment.YouCtrl | SubAbility$ "
     "DBDraw\nSVar:DBDraw:DB$ Draw | NumCards$ 1\n"},
    {"Test Empty Gate",
     "Name:Test Empty Gate\nManaCost:1\nTypes:Sorcery\nA:SP$ GainLife | Defined$ You | LifeAmount$ 2 "
     "| ConditionNotPresent$ Creature.YouCtrl | SubAbility$ DBDraw\nSVar:DBDraw:DB$ Draw | "
     "NumCards$ 1\n"},
    {"Test Life Gate", "Name:Test Life Gate\nManaCost:1\nTypes:Sorcery\nA:SP$ GainLife | Defined$ You | LifeAmount$ 2 "
                       "| ConditionLifeTotal$ You | ConditionLifeAmount$ GT30 | SubAbility$ DBDraw\nSVar:DBDraw:DB$ "
                       "Draw | NumCards$ 1\n"},
    {"Test Player Gate",
     "Name:Test Player Gate\nManaCost:1\nTypes:Sorcery\nA:SP$ GainLife | Defined$ You | LifeAmount$ "
     "2 | ConditionPlayerDefined$ You | ConditionPlayerContains$ You | SubAbility$ DBDraw\n"
     "SVar:DBDraw:DB$ Draw | NumCards$ 1\n"},
    // #1911: a Self presence count over a zone list that includes the stack: the resolving spell is skipped.
    {"Test Stack Self Gate",
     "Name:Test Stack Self Gate\nManaCost:1\nTypes:Sorcery\nA:SP$ GainLife | Defined$ You | LifeAmount$ 2 "
     "| IsPresent$ Card.Self | PresentZone$ Stack,Graveyard | SubAbility$ DBDraw\nSVar:DBDraw:DB$ Draw | "
     "NumCards$ 1\n"},
    {"Test Relic", "Name:Test Relic\nManaCost:1\nTypes:Artifact\n"},
    {"Test Idol", "Name:Test Idol\nManaCost:1\nTypes:Enchantment\n"},
    {"Test Bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Named Gate", "Test Phase Gate", "Test Turn Gate", "Test Count Gate",
                             "Test Empty Gate", "Test Life Gate", "Test Player Gate", "Test Stack Self Gate"}) {
        for (int copy = 0; copy < 4; ++copy) {
            deck.addCard(name, "main");
        }
    }
    for (const char *name : {"Test Relic", "Test Idol", "Test Bear"}) {
        for (int copy = 0; copy < 8; ++copy) {
            deck.addCard(name, "main");
        }
    }
    return deck.writeToString_Native().toStdString();
}

class LinkGateConditionResolveTest : public ::testing::Test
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

    /// Resolves @p name from @p player's hand and returns the life gained (2 when the gate held, 0 when it failed).
    int resolveGate(Server_Player *player, const char *name)
    {
        const int before = player->getLifeTotal();
        Server_Card *card = put(player, QString::fromLatin1(name), ZoneNames::STACK);
        EXPECT_NE(card, nullptr);
        GameEventStorage ges;
        EXPECT_EQ(resolve(player, card, ges), Response::RespOk) << refusalOf(ges).toStdString();
        return player->getLifeTotal() - before;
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

    static int handSize(Server_Player *player)
    {
        return player->getZones().value(ZoneNames::HAND)->getCards().size();
    }
};

} // namespace

TEST_F(LinkGateConditionResolveTest, NamedConditionRunsOnlyWhenItHolds)
{
    startGame();
    Server_Player *caster = players[0];
    EXPECT_EQ(resolveGate(caster, "Test Named Gate"), 0); // no artifacts yet
    for (int i = 0; i < 3; ++i) {
        put(caster, "Test Relic", ZoneNames::TABLE);
    }
    const int hand = handSize(caster);
    EXPECT_EQ(resolveGate(caster, "Test Named Gate"), 2); // metalcraft
    EXPECT_EQ(handSize(caster), hand + 1);
    ASSERT_EQ(undoResolve(caster), Response::RespOk);
    EXPECT_EQ(caster->getLifeTotal(), 40);
    EXPECT_EQ(handSize(caster), hand);
}

TEST_F(LinkGateConditionResolveTest, ConditionPhasesHoldsOnlyInTheNamedPhases)
{
    startGame();
    Server_Player *caster = players[0];
    game->setActivePhase(kBeginCombat);
    EXPECT_EQ(resolveGate(caster, "Test Phase Gate"), 0);
    game->setActivePhase(kMain1);
    EXPECT_EQ(resolveGate(caster, "Test Phase Gate"), 2);
}

TEST_F(LinkGateConditionResolveTest, OpponentTurnIsTheOtherPlayersTurn)
{
    startGame();
    Server_Player *caster = players[0];
    game->setActivePlayer(caster->getPlayerId());
    EXPECT_EQ(resolveGate(caster, "Test Turn Gate"), 0);
    game->setActivePlayer(players[1]->getPlayerId());
    EXPECT_EQ(resolveGate(caster, "Test Turn Gate"), 2);
}

TEST_F(LinkGateConditionResolveTest, SecondPresenceIsCounted)
{
    startGame();
    Server_Player *caster = players[0];
    EXPECT_EQ(resolveGate(caster, "Test Count Gate"), 0);
    put(caster, "Test Relic", ZoneNames::TABLE);
    EXPECT_EQ(resolveGate(caster, "Test Count Gate"), 0); // artifact but no enchantment
    put(caster, "Test Idol", ZoneNames::TABLE);
    EXPECT_EQ(resolveGate(caster, "Test Count Gate"), 2);
}

TEST_F(LinkGateConditionResolveTest, NotPresentIsAZeroCount)
{
    startGame();
    Server_Player *caster = players[0];
    const int hand = handSize(caster);
    EXPECT_EQ(resolveGate(caster, "Test Empty Gate"), 2);
    put(caster, "Test Bear", ZoneNames::TABLE);
    EXPECT_EQ(resolveGate(caster, "Test Empty Gate"), 0);
    EXPECT_EQ(handSize(caster), hand + 2); // both drew, whichever way the gate went
}

TEST_F(LinkGateConditionResolveTest, LifeAndPlayerConditions)
{
    startGame();
    Server_Player *caster = players[0];
    EXPECT_EQ(resolveGate(caster, "Test Life Gate"), 2);   // 40 > 30
    EXPECT_EQ(resolveGate(caster, "Test Player Gate"), 2); // you are in the set you name
}

// #1911: the stack loop skips the resolving spell, so a Self count over a zone list that includes the stack can't
// be measured: the link stays manual instead of silently skipping.
TEST_F(LinkGateConditionResolveTest, SelfPresenceOverAZoneListContainingStackStaysManual)
{
    const auto found = server.library.find(QStringLiteral("Test Stack Self Gate"));
    ASSERT_NE(found.script, nullptr);
    QStringList reasons;
    for (const rules::CardFace &face : found.script->faces) {
        for (const auto &ability : rules::checkSupport(face).abilities) {
            reasons += ability.reasons;
        }
    }
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(' ').toStdString();

    startGame();
    Server_Player *caster = players[0];
    Server_Card *card = put(caster, "Test Stack Self Gate", ZoneNames::STACK);
    ASSERT_NE(card, nullptr);
    const int hand = handSize(caster);
    GameEventStorage ges;
    EXPECT_NE(resolve(caster, card, ges), Response::RespOk);
    EXPECT_FALSE(refusalOf(ges).isEmpty());
    EXPECT_EQ(caster->getLifeTotal(), 40);
    EXPECT_EQ(handSize(caster), hand);
}
