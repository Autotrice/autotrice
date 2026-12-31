/** @file ring_tempts_test.cpp
 *  @brief Tests for "the Ring tempts you" (RING-TEMPTS): the support check, the Ring emblem in the command zone and its
 *         level, choosing the Ring-bearer, the RingTemptsYou trigger, and undo. The cards are made-up scripts.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_combat.h"
#include "game/server_combat_restrictions.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_granted_abilities.h"
#include "game/server_player.h"
#include "game/server_prompt.h"
#include "game/server_rules_support.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QCoreApplication>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_create_counter.pb.h>
#include <libcockatrice/protocol/pb/command_deal_combat_damage.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_declare_blocker.pb.h>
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

// RNG_Abstract *rng is provided by movecard_rng.cpp.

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
    {"omen", "Name:Test Omen\nManaCost:2 B\nTypes:Sorcery\n"
             "A:SP$ Token | TokenScript$ b_3_3_wraith_menace | TokenOwner$ You | SubAbility$ Tempt\n"
             "SVar:Tempt:DB$ RingTemptsYou\n"},
    {"purge", "Name:Test Purge\nManaCost:2 B\nTypes:Sorcery\n"
              "A:SP$ DestroyAll | ValidCards$ Creature.Imp | SubAbility$ Tempt\n"
              "SVar:Tempt:DB$ RingTemptsYou\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"imp", "Name:Test Imp\nManaCost:1 B\nTypes:Creature Imp\nPT:1/1\n"},
    {"ogre", "Name:Test Ogre\nManaCost:3 R\nTypes:Creature Ogre\nPT:3/3\n"},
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
    deck.addCard("Test Omen", "main");
    deck.addCard("Test Purge", "main");
    deck.addCard("Test Watcher", "main");
    deck.addCard("Test Player Watcher", "main");
    for (int i = 0; i < 24; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (int i = 0; i < 4; ++i) {
        deck.addCard("Test Imp", "main");
        deck.addCard("Test Ogre", "main");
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
        server.library.addTokenScript("b_3_3_wraith_menace", "Name:Wraith Token\nManaCost:no cost\nColors:black\n"
                                                             "Types:Creature Wraith\nPT:3/3\nK:Menace\n");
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

    /// Casts a Test Ring and answers the Ring-bearer question with @p option when there is one.
    void tempt(Server_Player *player, unsigned option = 0)
    {
        GameEventStorage ges;
        ASSERT_EQ(castRing(player, ges), Response::RespOk);
        if (requestOf(ges).has_prompt()) {
            GameEventStorage chosen;
            pick(player, ges, option, chosen);
        }
    }

    /// Whether the rules see @p card as legendary (printed or granted).
    bool isLegendary(const Server_Card *card)
    {
        return serverrules::factsOf(server.library, card, true).types.contains(QStringLiteral("Legendary"));
    }

    static constexpr int kDeclareAttackers = 5;
    static constexpr int kDeclareBlockers = 6;
    static constexpr int kCombatDamage = 7;

    Response::ResponseCode declareAttacker(Server_Player *player, const Server_Card *card, int defender)
    {
        Command_DeclareAttacker cmd;
        cmd.set_card_id(card->getId());
        cmd.set_defender_player_id(defender);
        cmd.set_defender_card_id(-1);
        ResponseContainer rc(0);
        GameEventStorage ges;
        const Response::ResponseCode response = player->cmdDeclareAttacker(cmd, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    Response::ResponseCode confirmAttackers(Server_Player *player)
    {
        Command_ConfirmCombat cmd;
        cmd.set_step(Command_ConfirmCombat::ATTACKERS);
        ResponseContainer rc(0);
        GameEventStorage ges;
        const Response::ResponseCode response = player->cmdConfirmCombat(cmd, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    Response::ResponseCode
    declareBlocker(Server_Player *player, const Server_Card *blocker, const Server_Card *attacker, int attackerPlayerId)
    {
        Command_DeclareBlocker cmd;
        cmd.set_card_id(blocker->getId());
        cmd.set_attacker_player_id(attackerPlayerId);
        cmd.set_attacker_card_id(attacker->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        const Response::ResponseCode response = player->cmdDeclareBlocker(cmd, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    Response::ResponseCode confirmBlockers(Server_Player *player)
    {
        Command_ConfirmCombat cmd;
        cmd.set_step(Command_ConfirmCombat::BLOCKERS);
        ResponseContainer rc(0);
        GameEventStorage ges;
        const Response::ResponseCode response = player->cmdConfirmCombat(cmd, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    Response::ResponseCode dealCombatDamage(Server_Player *player)
    {
        Command_DealCombatDamage cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        const Response::ResponseCode response = player->cmdDealCombatDamage(cmd, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    /// Resolves every offered trigger on @p player's stack, answering each prompt with its first option.
    void drainOffers(Server_Player *player)
    {
        for (int guard = 0; guard < 8; ++guard) {
            Server_Card *offer = topOfStack(player);
            if (!offer || !offer->isOfferedTrigger()) {
                return;
            }
            GameEventStorage ges;
            ASSERT_EQ(resolve(player, offer, ges), Response::RespOk);
            for (int answers = 0; answers < 4 && requestOf(ges).has_prompt(); ++answers) {
                GameEventStorage next;
                pick(player, ges, 0, next);
                ges = next;
            }
        }
    }

    static int zoneSize(Server_Player *player, const char *zone)
    {
        return int(player->getZones().value(zone)->getCards().size());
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

// CR 708.2: a face-down permanent is a 2/2 creature, so it can be chosen as Ring-bearer.
TEST_F(RingTemptsTest, AFaceDownCreatureCanBeTheRingBearer)
{
    startGame();
    Server_Player *a = players[0];
    Server_Card *hidden = put(a, "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(hidden, nullptr);
    hidden->setFaceDown(true);
    GameEventStorage ges;
    ASSERT_EQ(castRing(a, ges), Response::RespOk);
    EXPECT_TRUE(hidden->isRingBearer()) << "the only creature, chosen without a question";
    EXPECT_EQ(bearers(a), 1);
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

// #4733 (In the Darkness Bind Them): a creature made earlier in the same resolve can be the Ring-bearer.
TEST_F(RingTemptsTest, ACreatureMadeJustBeforeBecomesTheOnlyBearer)
{
    startGame();
    Server_Player *a = players[0];
    GameEventStorage ges;
    ASSERT_EQ(resolve(a, put(a, "Test Omen", ZoneNames::STACK), ges), Response::RespOk);
    const QList<Server_Card *> table = a->getZones().value(ZoneNames::TABLE)->getCards();
    ASSERT_EQ(table.size(), 1);
    EXPECT_TRUE(table.first()->isRingBearer());
    EXPECT_EQ(levelOf(a), 1);
    EXPECT_TRUE(ringOf(a)->getAnnotation().contains(QStringLiteral("Ring-bearer: Wraith")));

    // The token and the Ring are one resolve, undone together.
    ASSERT_EQ(undoResolve(a), Response::RespOk);
    EXPECT_EQ(zoneSize(a, ZoneNames::TABLE), 0);
    EXPECT_EQ(ringOf(a), nullptr);
}

TEST_F(RingTemptsTest, ACreatureMadeJustBeforeIsOneOfTheChoices)
{
    startGame();
    Server_Player *a = players[0];
    Server_Card *bear = put(a, "Test Bear", ZoneNames::TABLE);
    GameEventStorage ges;
    ASSERT_EQ(resolve(a, put(a, "Test Omen", ZoneNames::STACK), ges), Response::RespOk);
    const PendingResolve *ask = game->getPendingResolve(); // a paused resolve has sent its question already
    ASSERT_NE(ask, nullptr) << "two creatures: the player chooses";
    ASSERT_EQ(ask->spec.options.size(), 2);
    Server_Card *wraith = nullptr;
    for (Server_Card *card : a->getZones().value(ZoneNames::TABLE)->getCards()) {
        wraith = card == bear ? wraith : card;
    }
    ASSERT_NE(wraith, nullptr);
    const unsigned option = ask->spec.options.at(0).cardId == wraith->getId() ? 0 : 1;
    GameEventStorage chosen;
    ASSERT_EQ(answer(a, ask->promptId, {option}, chosen), Response::RespOk);
    EXPECT_TRUE(wraith->isRingBearer());
    EXPECT_FALSE(bear->isRingBearer());
    EXPECT_EQ(levelOf(a), 1);
    ASSERT_EQ(undoResolve(a), Response::RespOk);
    EXPECT_EQ(zoneSize(a, ZoneNames::TABLE), 1);
    EXPECT_EQ(ringOf(a), nullptr);
}

// Closed without an answer, the notice says what is missing in the players' words, and how to get it.
TEST_F(RingTemptsTest, CancellingTheQuestionSaysHowToChooseAgain)
{
    startGame();
    Server_Player *a = players[0];
    put(a, "Test Bear", ZoneNames::TABLE);
    GameEventStorage ges;
    ASSERT_EQ(resolve(a, put(a, "Test Omen", ZoneNames::STACK), ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    Command_PromptResponse cmd;
    cmd.set_prompt_id(game->getPendingResolve()->promptId);
    cmd.set_cancel(true);
    ResponseContainer rc(0);
    GameEventStorage closed;
    ASSERT_EQ(a->cmdPromptResponse(cmd, rc, closed), Response::RespOk);
    QString reason;
    for (const auto *item : closed.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_GameLogNotice::ext)) {
            reason += QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason());
        }
    }
    EXPECT_TRUE(reason.contains(QStringLiteral("undo and resolve again to choose: the choice of a Ring-bearer was not "
                                               "made")))
        << reason.toStdString();
    EXPECT_EQ(ringOf(a), nullptr);
}

// The other way round: a creature that left earlier in the same resolve is no choice.
TEST_F(RingTemptsTest, ACreatureDestroyedJustBeforeCannotBeChosen)
{
    startGame();
    Server_Player *a = players[0];
    put(a, "Test Imp", ZoneNames::TABLE);
    Server_Card *bear = put(a, "Test Bear", ZoneNames::TABLE);
    GameEventStorage ges;
    ASSERT_EQ(resolve(a, put(a, "Test Purge", ZoneNames::STACK), ges), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr) << "one creature is left";
    EXPECT_TRUE(bear->isRingBearer());
    EXPECT_EQ(zoneSize(a, ZoneNames::TABLE), 1);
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

// Refused before anything ran: no token is left behind.
TEST_F(RingTemptsTest, NoCommandZoneRefusesTheWholeResolve)
{
    commanderRules = false;
    startGame();
    Server_Player *a = players[0];
    GameEventStorage ges;
    EXPECT_NE(resolve(a, put(a, "Test Omen", ZoneNames::STACK), ges), Response::RespOk);
    EXPECT_EQ(zoneSize(a, ZoneNames::TABLE), 0);
    EXPECT_EQ(topOfStack(a)->getName(), QStringLiteral("Test Omen"));
}

TEST_F(RingTemptsTest, LevelOneMakesTheBearerLegendaryAndEvasive)
{
    startGame();
    Server_Player *a = players[0];
    Server_Player *b = players[1];
    Server_Card *bear = put(a, "Test Bear", ZoneNames::TABLE);
    Server_Card *other = put(a, "Test Imp", ZoneNames::TABLE);
    Server_Card *ogre = put(b, "Test Ogre", ZoneNames::TABLE);
    Server_Card *small = put(b, "Test Imp", ZoneNames::TABLE);
    tempt(a, 0); // the first creature is the bear
    ASSERT_EQ(levelOf(a), 1);
    EXPECT_TRUE(bear->isRingBearer());
    EXPECT_TRUE(isLegendary(bear));
    EXPECT_FALSE(isLegendary(other));
    EXPECT_FALSE(isLegendary(ogre));

    CombatAttack attack;
    attack.attackerPlayerId = a->getPlayerId();
    attack.attackerCardId = bear->getId();
    attack.defenderPlayerId = b->getPlayerId();
    EXPECT_EQ(blockVerdict(game, server.library, attack, bear, ogre).kind, BlockVerdict::Illegal);
    EXPECT_EQ(blockVerdict(game, server.library, attack, bear, small).kind, BlockVerdict::Legal);
    // A creature that is not the Ring-bearer has no such restriction.
    CombatAttack plain;
    plain.attackerPlayerId = a->getPlayerId();
    plain.attackerCardId = other->getId();
    plain.defenderPlayerId = b->getPlayerId();
    EXPECT_EQ(blockVerdict(game, server.library, plain, other, ogre).kind, BlockVerdict::Legal);
}

TEST_F(RingTemptsTest, LevelTwoGrantsTheAttackLoot)
{
    startGame();
    Server_Player *a = players[0];
    Server_Card *bear = put(a, "Test Bear", ZoneNames::TABLE);
    tempt(a);
    tempt(a);
    ASSERT_EQ(levelOf(a), 2);
    Server_Card *other = put(a, "Test Imp", ZoneNames::TABLE);
    EXPECT_TRUE(grantedTriggersOf(game, server.library, other).lines.isEmpty());
    EXPECT_EQ(grantedTriggersOf(game, server.library, bear).lines.size(), 1);

    game->setActivePhase(kDeclareAttackers);
    ASSERT_EQ(declareAttacker(a, bear, players[1]->getPlayerId()), Response::RespOk);
    ASSERT_EQ(confirmAttackers(a), Response::RespOk);
    Server_Card *offer = topOfStack(a);
    ASSERT_NE(offer, nullptr);
    ASSERT_TRUE(offer->isOfferedTrigger());
    EXPECT_EQ(offer->getName(), QStringLiteral("The Ring"));

    const int libraryBefore = zoneSize(a, ZoneNames::DECK);
    const int graveBefore = zoneSize(a, ZoneNames::GRAVE);
    GameEventStorage ges;
    ASSERT_EQ(resolve(a, offer, ges), Response::RespOk);
    for (int i = 0; i < 4 && requestOf(ges).has_prompt(); ++i) {
        GameEventStorage next;
        pick(a, ges, 0, next);
        ges = next;
    }
    // Draw one (the library shrinks), then discard one (the graveyard grows).
    EXPECT_EQ(zoneSize(a, ZoneNames::DECK), libraryBefore - 1);
    EXPECT_EQ(zoneSize(a, ZoneNames::GRAVE), graveBefore + 1);
    // The granted trigger's resolve is one undo unit: both the draw and the discard come back.
    ASSERT_EQ(undoResolve(a), Response::RespOk);
    EXPECT_EQ(zoneSize(a, ZoneNames::DECK), libraryBefore);
    EXPECT_EQ(zoneSize(a, ZoneNames::GRAVE), graveBefore);
}

TEST_F(RingTemptsTest, LevelThreeGrantsTheBlockSacrifice)
{
    startGame();
    Server_Player *a = players[0];
    Server_Player *b = players[1];
    Server_Card *bear = put(a, "Test Bear", ZoneNames::TABLE);
    Server_Card *imp = put(b, "Test Imp", ZoneNames::TABLE);
    tempt(a);
    tempt(a);
    tempt(a);
    ASSERT_EQ(levelOf(a), 3);
    game->setActivePhase(kDeclareAttackers);
    ASSERT_EQ(declareAttacker(a, bear, b->getPlayerId()), Response::RespOk);
    ASSERT_EQ(confirmAttackers(a), Response::RespOk);
    drainOffers(a); // level 2's attack trigger
    EXPECT_EQ(grantedTriggersOf(game, server.library, bear).lines.size(), 2);
    game->setActivePhase(kDeclareBlockers);
    ASSERT_EQ(declareBlocker(b, imp, bear, a->getPlayerId()), Response::RespOk);
    ASSERT_EQ(confirmBlockers(b), Response::RespOk);
    Server_Card *blockOffer = topOfStack(a);
    ASSERT_NE(blockOffer, nullptr);
    ASSERT_TRUE(blockOffer->isOfferedTrigger());
    GameEventStorage blockGes;
    ASSERT_EQ(resolve(a, blockOffer, blockGes), Response::RespOk);
    EXPECT_EQ(imp->getZone()->getName(), ZoneNames::GRAVE);
    EXPECT_EQ(bear->getZone()->getName(), ZoneNames::TABLE);
}

TEST_F(RingTemptsTest, LevelFourGrantsTheCombatDamageDrain)
{
    startGame();
    Server_Player *a = players[0];
    Server_Player *b = players[1];
    Server_Player *c = players[2];
    Server_Card *bear = put(a, "Test Bear", ZoneNames::TABLE);
    for (int i = 0; i < 4; ++i) {
        tempt(a);
    }
    ASSERT_EQ(levelOf(a), 4);
    game->setActivePhase(kDeclareAttackers);
    ASSERT_EQ(declareAttacker(a, bear, b->getPlayerId()), Response::RespOk);
    ASSERT_EQ(confirmAttackers(a), Response::RespOk);
    drainOffers(a); // level 2's attack trigger
    game->setActivePhase(kDeclareBlockers);
    ASSERT_EQ(confirmBlockers(b), Response::RespOk);
    game->setActivePhase(kCombatDamage);
    ASSERT_EQ(dealCombatDamage(a), Response::RespOk);
    Server_Card *offer = topOfStack(a);
    ASSERT_NE(offer, nullptr);
    ASSERT_TRUE(offer->isOfferedTrigger());
    const int bLife = b->getLifeTotal();
    const int cLife = c->getLifeTotal();
    const int aLife = a->getLifeTotal();
    GameEventStorage ges;
    ASSERT_EQ(resolve(a, offer, ges), Response::RespOk);
    EXPECT_EQ(b->getLifeTotal(), bLife - 3);
    EXPECT_EQ(c->getLifeTotal(), cLife - 3);
    EXPECT_EQ(a->getLifeTotal(), aLife);
}

TEST_F(RingTemptsTest, ABearerChangeMovesTheLevelSet)
{
    startGame();
    Server_Player *a = players[0];
    Server_Card *first = put(a, "Test Bear", ZoneNames::TABLE);
    Server_Card *second = put(a, "Test Imp", ZoneNames::TABLE);
    tempt(a, 0); // the bear
    ASSERT_TRUE(first->isRingBearer());
    tempt(a, 1); // the imp is the second option
    EXPECT_FALSE(first->isRingBearer());
    ASSERT_TRUE(second->isRingBearer());
    EXPECT_FALSE(isLegendary(first));
    EXPECT_TRUE(isLegendary(second));
    EXPECT_TRUE(grantedTriggersOf(game, server.library, first).lines.isEmpty());
    EXPECT_EQ(grantedTriggersOf(game, server.library, second).lines.size(), 1);
}

TEST_F(RingTemptsTest, UndoRemovesTheLevelSet)
{
    startGame();
    Server_Player *a = players[0];
    Server_Card *bear = put(a, "Test Bear", ZoneNames::TABLE);
    tempt(a);
    ASSERT_TRUE(bear->isRingBearer());
    ASSERT_TRUE(isLegendary(bear));
    ASSERT_EQ(undoResolve(a), Response::RespOk);
    EXPECT_EQ(ringOf(a), nullptr);
    EXPECT_FALSE(bear->isRingBearer());
    EXPECT_FALSE(isLegendary(bear));
    EXPECT_TRUE(grantedTriggersOf(game, server.library, bear).lines.isEmpty());
}

} // namespace
