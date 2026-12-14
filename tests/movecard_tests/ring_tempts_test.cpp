/** @file ring_tempts_test.cpp
 *  @brief Tests for "the Ring tempts you" (RING-TEMPTS): the support check, the Ring emblem in the command zone and its
 *         level, choosing the Ring-bearer, the RingTemptsYou trigger, and undo. The cards are made-up scripts.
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

#include <QCoreApplication>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_counter.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>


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
    {"ring",
     "Name:Test Ring\nManaCost:1 W\nTypes:Sorcery\nA:SP$ RingTemptsYou | SpellDescription$ The Ring tempts you.\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"watcher", "Name:Test Watcher\nManaCost:1 W\nTypes:Enchantment\n"
                "T:Mode$ RingTemptsYou | ValidCard$ Creature.YouCtrl | TriggerZones$ Battlefield | Execute$ TrigLife | "
                "TriggerDescription$ Whenever you choose a creature as your Ring-bearer, gain 1 life.\n"
                "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"playerwatcher", "Name:Test Player Watcher\nManaCost:1 W\nTypes:Enchantment\n"
                      "T:Mode$ RingTemptsYou | ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ TrigLife | "
                      "TriggerDescription$ Whenever the Ring tempts you, gain 1 life.\n"
                      "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 6; ++i) {
        deck.addCard("Test Ring", "main");
    }
    deck.addCard("Test Watcher", "main");
    deck.addCard("Test Player Watcher", "main");
    for (int i = 0; i < 28; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class RingTemptsTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};
    bool commanderRules = true;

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
                          .commanderRules = commanderRules,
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

    static Response::ResponseCode
    answer(Server_Player *player, unsigned promptId, std::initializer_list<unsigned> options, GameEventStorage &ges)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(promptId);
        for (unsigned o : options) {
            cmd.add_option(o);
        }
        ResponseContainer rc(0);
        GameCommand command; // through the command pipeline, which is what offers triggers after the effects ran
        *command.MutableExtension(Command_PromptResponse::ext) = cmd;
        return player->processGameCommand(command, rc, ges);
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
        GameCommand command;
        *command.MutableExtension(Command_ResolveCard::ext) = cmd;
        return player->processGameCommand(command, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }
    static Server_Card *ringOf(Server_Player *player)
    {
        for (Server_Card *card : player->getZones().value(ZoneNames::COMMAND)->getCards()) {
            if (card->getName() == QStringLiteral("The Ring")) {
                return card;
            }
        }
        return nullptr;
    }

    static int levelOf(Server_Player *player)
    {
        Server_Card *ring = ringOf(player);
        const int id = ring ? ring->counterIdForType(QStringLiteral("level")) : -1;
        return id >= 0 ? ring->getCounter(id) : 0;
    }

    static int bearers(Server_Player *player)
    {
        int n = 0;
        for (Server_Card *card : player->getZones().value(ZoneNames::TABLE)->getCards()) {
            n += card->isRingBearer() ? 1 : 0;
        }
        return n;
    }

    static int offers(Server_Player *player)
    {
        int n = 0;
        for (Server_Card *card : player->getZones().value(ZoneNames::STACK)->getCards()) {
            n += card->isOfferedTrigger() ? 1 : 0;
        }
        return n;
    }

    static Server_Card *topOfStack(Server_Player *player)
    {
        const QList<Server_Card *> cards = player->getZones().value(ZoneNames::STACK)->getCards();
        return cards.isEmpty() ? nullptr : cards.last();
    }

    /// Resolves a new Test Ring of @p player; @p ges receives its events (a prompt, or a trigger offer).
    Response::ResponseCode castRing(Server_Player *player, GameEventStorage &ges)
    {
        while (Server_Card *top = topOfStack(player)) {
            if (!top->isOfferedTrigger()) {
                break;
            }
            GameEventStorage cleared;
            EXPECT_EQ(resolve(player, top, cleared), Response::RespOk);
        }
        return resolve(player, put(player, "Test Ring", ZoneNames::STACK), ges);
    }

    /// Answers the prompt in @p asked with option @p option.
    static void pick(Server_Player *player, const GameEventStorage &asked, unsigned option, GameEventStorage &next)
    {
        const Event_PromptRequest ask = requestOf(asked);
        ASSERT_TRUE(ask.has_prompt());
        ASSERT_EQ(answer(player, ask.prompt().prompt_id(), {option}, next), Response::RespOk);
    }
};

TEST_F(RingTemptsTest, SupportCheck)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ RingTemptsYou")), QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("SP$ RingTemptsYou | SpellDescription$ x")), QStringList{});
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("DB$ RingTemptsYou | Defined$ Opponent")).isEmpty());
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("DB$ RingTemptsYou | Bogus$ 1")).isEmpty());
    EXPECT_NE(EffectHandlerRegistry::instance().find(QStringLiteral("RingTemptsYou")), nullptr);
}

TEST_F(RingTemptsTest, TriggerLinesParseAsSupported)
{
    using rules::ScriptAbility;
    using rules::TriggerSpec;
    for (const char *line :
         {"Mode$ RingTemptsYou | ValidCard$ Creature.YouCtrl | TriggerZones$ Battlefield | Execute$ T",
          "Mode$ RingTemptsYou | ValidCard$ Creature.YouCtrl+Other | Execute$ T"}) {
        const TriggerSpec spec = TriggerSpec::parse(ScriptAbility::parse(line));
        EXPECT_TRUE(spec.matches(TriggerSpec::Event::RingTempts))
            << line << " " << spec.unsupported.join(",").toStdString();
        EXPECT_FALSE(spec.matches(TriggerSpec::Event::RingTemptsPlayer)) << line;
    }
    // "Whenever the Ring tempts you" names no card: it listens for the player event, which fires with no bearer.
    const TriggerSpec player = TriggerSpec::parse(
        ScriptAbility::parse("Mode$ RingTemptsYou | ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ T"));
    EXPECT_TRUE(player.matches(TriggerSpec::Event::RingTemptsPlayer)) << player.unsupported.join(",").toStdString();
    EXPECT_FALSE(player.matches(TriggerSpec::Event::RingTempts));
}

TEST_F(RingTemptsTest, ChoosingABearerMakesTheRingAndMarksIt)
{
    startGame();
    Server_Player *a = players[0];
    Server_Card *first = put(a, "Test Bear", ZoneNames::TABLE);
    Server_Card *second = put(a, "Test Bear", ZoneNames::TABLE);
    put(a, "Test Watcher", ZoneNames::TABLE);
    GameEventStorage ges;
    ASSERT_EQ(castRing(a, ges), Response::RespOk);
    const Event_PromptRequest ask = requestOf(ges);
    ASSERT_TRUE(ask.has_prompt());
    ASSERT_EQ(ask.prompt().options_size(), 2);
    EXPECT_EQ(ringOf(a), nullptr);
    GameEventStorage chosen;
    pick(a, ges, 1, chosen);
    ASSERT_NE(ringOf(a), nullptr);
    EXPECT_EQ(levelOf(a), 1);
    EXPECT_TRUE(second->isRingBearer());
    EXPECT_FALSE(first->isRingBearer());
    EXPECT_TRUE(ringOf(a)->getAnnotation().contains(QStringLiteral("Ring level 1")));
    EXPECT_FALSE(ringOf(a)->getAnnotation().contains(QStringLiteral("draw a card")));
    // "Whenever you choose a creature as your Ring-bearer" is offered.
    Server_Card *offer = topOfStack(a);
    ASSERT_NE(offer, nullptr);
    EXPECT_TRUE(offer->isOfferedTrigger());
    EXPECT_EQ(offer->getName(), QStringLiteral("Test Watcher"));
    // Other players see no Ring of their own.
    EXPECT_EQ(ringOf(players[1]), nullptr);
}

TEST_F(RingTemptsTest, PlayerTriggerFiresForTheTemptedPlayerOnly)
{
    startGame();
    Server_Player *a = players[0];
    Server_Player *b = players[1];
    put(a, "Test Bear", ZoneNames::TABLE);
    put(a, "Test Player Watcher", ZoneNames::TABLE);
    put(b, "Test Bear", ZoneNames::TABLE);
    put(b, "Test Player Watcher", ZoneNames::TABLE);
    GameEventStorage ges;
    ASSERT_EQ(castRing(a, ges), Response::RespOk); // one creature: chosen without a question
    EXPECT_EQ(levelOf(a), 1);
    EXPECT_EQ(levelOf(b), 0);
    ASSERT_NE(topOfStack(a), nullptr);
    EXPECT_TRUE(topOfStack(a)->isOfferedTrigger());
    EXPECT_EQ(offers(a), 1); // once, though a bearer was chosen too
    EXPECT_EQ(topOfStack(b), nullptr);
}

TEST_F(RingTemptsTest, LevelRisesToFourAndTheBearerMoves)
{
    startGame();
    Server_Player *a = players[0];
    Server_Card *first = put(a, "Test Bear", ZoneNames::TABLE);
    Server_Card *second = put(a, "Test Bear", ZoneNames::TABLE);
    for (int i = 0; i < 5; ++i) {
        GameEventStorage ges;
        ASSERT_EQ(castRing(a, ges), Response::RespOk);
        GameEventStorage chosen;
        pick(a, ges, i % 2, chosen);
        EXPECT_EQ(levelOf(a), qMin(i + 1, 4));
        EXPECT_EQ(bearers(a), 1);
        EXPECT_TRUE((i % 2 == 0 ? first : second)->isRingBearer());
    }
    EXPECT_EQ(a->getZones().value(ZoneNames::COMMAND)->getCards().size(), 1);
    const QString text = ringOf(a)->getAnnotation();
    EXPECT_TRUE(text.contains(QStringLiteral("Ring level 4")));
    EXPECT_TRUE(text.contains(QStringLiteral("loses 3 life")));
}

TEST_F(RingTemptsTest, UndoRestoresLevelAndOldBearer)
{
    startGame();
    Server_Player *a = players[0];
    Server_Card *first = put(a, "Test Bear", ZoneNames::TABLE);
    Server_Card *second = put(a, "Test Bear", ZoneNames::TABLE);
    GameEventStorage g1;
    ASSERT_EQ(castRing(a, g1), Response::RespOk);
    GameEventStorage c1;
    pick(a, g1, 0, c1);
    const QString before = ringOf(a)->getAnnotation();
    GameEventStorage g2;
    ASSERT_EQ(castRing(a, g2), Response::RespOk);
    GameEventStorage c2;
    pick(a, g2, 1, c2);
    ASSERT_EQ(levelOf(a), 2);
    EXPECT_TRUE(second->isRingBearer());

    ASSERT_EQ(undoResolve(a), Response::RespOk);
    EXPECT_EQ(levelOf(a), 1);
    EXPECT_TRUE(first->isRingBearer());
    EXPECT_FALSE(second->isRingBearer());
    EXPECT_EQ(ringOf(a)->getAnnotation(), before);

    ASSERT_EQ(undoResolve(a), Response::RespOk);
    EXPECT_EQ(ringOf(a), nullptr);
    EXPECT_EQ(bearers(a), 0);
}

TEST_F(RingTemptsTest, BearerLeavingEndsItsBearing)
{
    startGame();
    Server_Player *a = players[0];
    Server_Card *bear = put(a, "Test Bear", ZoneNames::TABLE);
    GameEventStorage ges;
    ASSERT_EQ(castRing(a, ges), Response::RespOk);
    ASSERT_TRUE(bear->isRingBearer());
    Server_CardZone *table = a->getZones().value(ZoneNames::TABLE);
    CardToMove move;
    move.set_card_id(bear->getId());
    GameEventStorage moved;
    ASSERT_EQ(a->moveCard(moved, table, {&move}, a->getZones().value(ZoneNames::GRAVE), 0, 0), Response::RespOk);
    EXPECT_EQ(bearers(a), 0);
    for (Server_Card *card : a->getZones().value(ZoneNames::GRAVE)->getCards()) {
        EXPECT_FALSE(card->isRingBearer());
    }
    EXPECT_EQ(levelOf(a), 1); // the Ring and its level stay
}

TEST_F(RingTemptsTest, NoCreatureStillTemptsButChoosesNoBearer)
{
    startGame();
    Server_Player *a = players[0];
    put(a, "Test Watcher", ZoneNames::TABLE);
    put(a, "Test Player Watcher", ZoneNames::TABLE);
    GameEventStorage ges;
    ASSERT_EQ(castRing(a, ges), Response::RespOk);
    EXPECT_EQ(levelOf(a), 1);
    EXPECT_EQ(bearers(a), 0);
    // CR 701.54: "whenever the Ring tempts you" still triggers; "whenever you choose a Ring-bearer" does not.
    ASSERT_NE(topOfStack(a), nullptr);
    EXPECT_EQ(topOfStack(a)->getName(), QStringLiteral("Test Player Watcher"));
    EXPECT_EQ(offers(a), 1);
}

TEST_F(RingTemptsTest, GainingControlOfTheBearerEndsItsBearing)
{
    startGame();
    Server_Player *a = players[0];
    Server_Player *b = players[1];
    Server_Card *bear = put(a, "Test Bear", ZoneNames::TABLE);
    GameEventStorage ges;
    ASSERT_EQ(castRing(a, ges), Response::RespOk);
    ASSERT_TRUE(bear->isRingBearer());
    CardToMove move;
    move.set_card_id(bear->getId());
    GameEventStorage moved;
    ASSERT_EQ(
        a->moveCard(moved, a->getZones().value(ZoneNames::TABLE), {&move}, b->getZones().value(ZoneNames::TABLE), 0, 0),
        Response::RespOk);
    EXPECT_EQ(bearers(a), 0);
    ASSERT_EQ(b->getZones().value(ZoneNames::TABLE)->getCards().size(), 1);
    EXPECT_FALSE(b->getZones().value(ZoneNames::TABLE)->getCards().first()->isRingBearer()); // CR 701.54c
}

TEST_F(RingTemptsTest, NoCommandZoneIsRefused)
{
    commanderRules = false;
    startGame();
    Server_Player *a = players[0];
    put(a, "Test Bear", ZoneNames::TABLE);
    GameEventStorage ges;
    EXPECT_NE(castRing(a, ges), Response::RespOk);
    EXPECT_EQ(topOfStack(a)->getName(), QStringLiteral("Test Ring"));
}

} // namespace
