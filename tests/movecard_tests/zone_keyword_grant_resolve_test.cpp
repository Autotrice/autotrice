/** @file zone_keyword_grant_resolve_test.cpp
 *  @brief ZONE-KEYWORDS: a battlefield static that gives cards in hand Cycling is read when the card is cycled.
 *         Scripts are made-up cards.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_abilities.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_eval_cache.h"
#include "game/server_game.h"
#include "game/server_keyword_statics.h"
#include "game/server_player.h"
#include "game/server_rules_capabilities.h"
#include "game/server_trigger_offers.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/event_set_counter.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_card_support.pb.h>
#include <libcockatrice/protocol/pb/response_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/response_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/mana_ability.h>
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
    bool hasLibrary = true;
    const rules::CardScriptLibrary *getCardScriptLibrary() const override
    {
        return hasLibrary ? &library : nullptr;
    }
};

const char *kScripts[][2] = {
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"plain", "Name:Test Plain\nManaCost:1\nTypes:Artifact\n"},
    {"own", "Name:Test Own Grant\nManaCost:2\nTypes:Enchantment\nS:Mode$ Continuous | Affected$ Card.YouOwn | "
            "AffectedZone$ Hand | AddKeyword$ Cycling:2 | Description$ Cards in your hand have cycling {2}.\n"},
    {"typeg",
     "Name:Test Type Grant\nManaCost:2\nTypes:Enchantment\nS:Mode$ Continuous | Affected$ Card.YouOwn | AffectedZone$ "
     "Hand | AddKeyword$ TypeCycling:Basic:1 | Description$ Cards in your hand have basic landcycling {1}.\n"},
    {"gated", "Name:Test Gated Grant\nManaCost:2\nTypes:Enchantment\nS:Mode$ Continuous | Affected$ Card.YouOwn | "
              "AffectedZone$ Hand | AddKeyword$ Cycling:2 | Condition$ PlayerTurn | Description$ x\n"},
    {"repl", "Name:Test Replicate Grant\nManaCost:2\nTypes:Enchantment\nS:Mode$ Continuous | Affected$ Card.YouCtrl | "
             "AffectedZone$ Stack | AddKeyword$ Replicate:1 R | Description$ Spells you cast have replicate {1}{R}.\n"},
    {"spell", "Name:Test Draw Spell\nManaCost:1\nTypes:Instant\nA:SP$ Draw | NumCards$ 1\n"},
    {"cycler", "Name:Test Cycler\nManaCost:3 G\nTypes:Creature Beast\nPT:3/3\nK:Cycling:2\n"},
    {"beast", "Name:Test Beast Grant\nManaCost:2\nTypes:Creature Beast\nPT:2/2\nS:Mode$ Continuous | Affected$ "
              "Card.YouOwn | AffectedZone$ Hand | AddKeyword$ Cycling:1 | Description$ x\n"},
    {"humility", "Name:Test Humility\nManaCost:2\nTypes:Enchantment\nS:Mode$ Continuous | Affected$ Creature | "
                 "SetPower$ 1 | SetToughness$ 1 | RemoveAllAbilities$ True\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Plain", "Test Own Grant", "Test Type Grant", "Test Gated Grant", "Test Cycler",
                             "Test Replicate Grant", "Test Draw Spell", "Test Beast Grant", "Test Humility"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

QList<Event_GameLogNotice> noticesOf(const GameEventStorage &ges, Event_GameLogNotice::NoticeType type)
{
    QList<Event_GameLogNotice> result;
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_GameLogNotice::ext) &&
            event.GetExtension(Event_GameLogNotice::ext).notice_type() == type) {
            result.append(event.GetExtension(Event_GameLogNotice::ext));
        }
    }
    return result;
}

Event_PromptRequest requestOf(const GameEventStorage &ges)
{
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_PromptRequest::ext)) {
            return event.GetExtension(Event_PromptRequest::ext);
        }
    }
    return Event_PromptRequest();
}

class ActivateAbilityTest : public ::testing::Test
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

    void startGame(bool automate = true)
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
                          .automateCardEffects = automate};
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
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from hand or library to the battlefield and returns it.
    static Server_Card *put(Server_Player *player, const QString &name)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() == name) {
                    const QList<Server_Card *> before = zone(player, ZoneNames::TABLE)->getCards();
                    CardToMove move;
                    move.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? i : cards[i]->getId());
                    GameEventStorage ges;
                    EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, ZoneNames::TABLE), 0, 0),
                              Response::RespOk);
                    for (Server_Card *moved : zone(player, ZoneNames::TABLE)->getCards()) {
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

    static int pool(Server_Player *player, const QString &counterName)
    {
        for (const Server_Counter *c : player->getCounters()) {
            if (c->getName() == counterName) {
                return c->getCount();
            }
        }
        return -1;
    }

    static int totalPool(Server_Player *player)
    {
        int n = 0;
        for (const char *name : {"w", "u", "b", "r", "g", "x"}) {
            n += pool(player, QString::fromLatin1(name));
        }
        return n;
    }

    struct Tapped
    {
        Response::ResponseCode code;
        Response_TapForMana response;
        bool hasResponse = false;
    };

    static Tapped tap(Server_Player *player,
                      const Server_Card *card,
                      GameEventStorage &ges,
                      int ability = 0,
                      const QStringList &choice = {})
    {
        Command_TapForMana cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        cmd.set_ability_index(ability);
        for (const QString &c : choice) {
            cmd.add_choice(c.toStdString());
        }
        ResponseContainer rc(0);
        Tapped result;
        result.code = player->cmdTapForMana(cmd, rc, ges);
        if (auto *re = dynamic_cast<Response_TapForMana *>(rc.getResponseExtension())) {
            result.response = *re;
            result.hasResponse = true;
        }
        return result;
    }

    static Response::ResponseCode undoMana(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoMana cmd;
        ResponseContainer rc(0);
        return player->cmdUndoMana(cmd, rc, ges);
    }

    static QString reasonOf(const GameEventStorage &ges, Event_GameLogNotice::NoticeType type)
    {
        const auto notices = noticesOf(ges, type);
        return notices.isEmpty() ? QString() : QString::fromStdString(notices.first().reason());
    }
};

class CyclingTest : public ActivateAbilityTest
{
protected:
    /// Finds a card by name in a zone of player 0 (hand or deck), moving it to the hand if it is in the deck.
    Server_Card *inHand(const QString &name)
    {
        Server_CardZone *hand = zone(players[0], ZoneNames::HAND);
        for (Server_Card *c : hand->getCards()) {
            if (c->getName() == name) {
                return c;
            }
        }
        Server_CardZone *deck = zone(players[0], ZoneNames::DECK);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                CardToMove move;
                move.set_card_id(i);
                GameEventStorage ges;
                EXPECT_EQ(players[0]->moveCard(ges, deck, {&move}, hand, 0, 0), Response::RespOk);
                return hand->getCard(cards[i]->getId());
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    Response::ResponseCode cycle(Server_Card *card, GameEventStorage &ges, bool payCost, const char *zoneName = "hand")
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        cmd.set_zone(zoneName);
        cmd.set_cycle(true);
        cmd.set_pay_cost(payCost);
        ResponseContainer rc(0);
        return players[0]->cmdActivateAbility(cmd, rc, ges);
    }

    Response::ResponseCode resolve(Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        return players[0]->cmdResolveCard(cmd, rc, ges);
    }

    Response::ResponseCode answer(unsigned promptId, std::initializer_list<unsigned> options, GameEventStorage &ges)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(promptId);
        for (unsigned o : options) {
            cmd.add_option(o);
        }
        ResponseContainer rc(0);
        return players[0]->cmdPromptResponse(cmd, rc, ges);
    }

    void addPool(const char *counter, int n)
    {
        for (Server_Counter *c : players[0]->getCounters()) {
            if (c->getName() == QString::fromLatin1(counter)) {
                (void)c->setCount(c->getCount() + n);
            }
        }
    }
};

} // namespace

/// GRANTED-INFO: a granted stack Replicate is informational. The spell resolves as printed (no extra prompt, no copy)
/// and undo restores the state.
TEST_F(CyclingTest, GrantedStackReplicateIsInformationalAndUndoes)
{
    startGame();
    ASSERT_NE(put(players[0], QStringLiteral("Test Replicate Grant")), nullptr);
    Server_CardZone *deck = zone(players[0], ZoneNames::DECK);
    Server_CardZone *stack = zone(players[0], ZoneNames::STACK);
    Server_Card *spell = nullptr;
    {
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size() && !spell; ++i) {
            if (cards[i]->getName() == QStringLiteral("Test Draw Spell")) {
                CardToMove move;
                move.set_card_id(i);
                GameEventStorage ges;
                ASSERT_EQ(players[0]->moveCard(ges, deck, {&move}, stack, 0, 0), Response::RespOk);
                spell = stack->getCards().last();
            }
        }
    }
    ASSERT_NE(spell, nullptr);
    const int id = spell->getId();
    const int handBefore = zone(players[0], ZoneNames::HAND)->getCards().size();
    const int stackBefore = stack->getCards().size();
    GameEventStorage ges;
    ASSERT_EQ(resolve(spell, ges), Response::RespOk)
        << reasonOf(ges, Event_GameLogNotice::RESOLVE_REFUSED).toStdString();
    EXPECT_FALSE(requestOf(ges).has_prompt());                                       // no extra prompt
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), handBefore + 1); // drew once, no copy
    EXPECT_EQ(stack->getCards().size(), stackBefore - 1);
    EXPECT_NE(zone(players[0], ZoneNames::GRAVE)->getCard(id), nullptr);

    Command_UndoResolve undo;
    ResponseContainer rc(0);
    GameEventStorage undoGes;
    ASSERT_EQ(players[0]->cmdUndoResolve(undo, rc, undoGes), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), handBefore);
    EXPECT_EQ(stack->getCards().size(), stackBefore);
    EXPECT_NE(stack->getCard(id), nullptr);
}

TEST_F(CyclingTest, GrantedCyclingIsUsedWhileTheSourceIsOnTheBattlefield)
{
    startGame();
    Server_Card *source = put(players[0], QStringLiteral("Test Own Grant"));
    ASSERT_NE(source, nullptr);
    Server_Card *card = inHand(QStringLiteral("Test Plain"));
    ASSERT_NE(card, nullptr);
    const int id = card->getId();
    addPool("g", 2);
    const int handBefore = zone(players[0], ZoneNames::HAND)->getCards().size();
    GameEventStorage ges;
    ASSERT_EQ(cycle(card, ges, true), Response::RespOk)
        << reasonOf(ges, Event_GameLogNotice::RESOLVE_REFUSED).toStdString();
    EXPECT_EQ(noticesOf(ges, Event_GameLogNotice::CYCLED).size(), 1);
    EXPECT_EQ(totalPool(players[0]), 0); // the granted cost {2} was paid
    EXPECT_NE(zone(players[0], ZoneNames::GRAVE)->getCard(id), nullptr);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), handBefore); // discarded one, drew one
}

TEST_F(CyclingTest, GrantedCyclingEndsWhenTheSourceLeaves)
{
    startGame();
    Server_Card *source = put(players[0], QStringLiteral("Test Own Grant"));
    ASSERT_NE(source, nullptr);
    Server_Card *card = inHand(QStringLiteral("Test Plain"));
    ASSERT_NE(card, nullptr);
    CardToMove move;
    move.set_card_id(source->getId());
    GameEventStorage away;
    ASSERT_EQ(players[0]->moveCard(away, zone(players[0], ZoneNames::TABLE), {&move},
                                   zone(players[0], ZoneNames::GRAVE), 0, 0),
              Response::RespOk);
    addPool("g", 2);
    GameEventStorage ges;
    EXPECT_NE(cycle(card, ges, true), Response::RespOk);
    EXPECT_TRUE(noticesOf(ges, Event_GameLogNotice::CYCLED).isEmpty());
    EXPECT_EQ(totalPool(players[0]), 2);
    EXPECT_NE(zone(players[0], ZoneNames::HAND)->getCard(card->getId()), nullptr);
}

TEST_F(CyclingTest, OpponentsCardsAreNotGrantedCycling)
{
    startGame();
    ASSERT_NE(put(players[0], QStringLiteral("Test Own Grant")), nullptr);
    Server_Card *theirs = nullptr;
    {
        Server_CardZone *deck = zone(players[1], ZoneNames::DECK);
        Server_CardZone *hand = zone(players[1], ZoneNames::HAND);
        CardToMove move;
        move.set_card_id(0);
        GameEventStorage moved;
        ASSERT_EQ(players[1]->moveCard(moved, deck, {&move}, hand, 0, 0), Response::RespOk);
        theirs = hand->getCards().last();
    }
    ASSERT_NE(theirs, nullptr);
    EXPECT_FALSE(checkCycling(server.library, theirs).reason.isEmpty());
}

TEST_F(CyclingTest, UnreadableGrantsStayManual)
{
    startGame();
    // The TypeCycling grant is read since R2b; the gated Cycling grant is not.
    ASSERT_NE(put(players[0], QStringLiteral("Test Gated Grant")), nullptr);
    Server_Card *card = inHand(QStringLiteral("Test Plain"));
    ASSERT_NE(card, nullptr);
    addPool("g", 3);
    GameEventStorage ges;
    EXPECT_NE(cycle(card, ges, true), Response::RespOk);
    EXPECT_EQ(totalPool(players[0]), 3);
    EXPECT_NE(zone(players[0], ZoneNames::HAND)->getCard(card->getId()), nullptr);
}

TEST_F(CyclingTest, PrintedCyclingKeepsItsOwnCost)
{
    startGame();
    ASSERT_NE(put(players[0], QStringLiteral("Test Own Grant")), nullptr);
    Server_Card *card = inHand(QStringLiteral("Test Cycler"));
    ASSERT_NE(card, nullptr);
    addPool("g", 2);
    GameEventStorage ges;
    ASSERT_EQ(cycle(card, ges, true), Response::RespOk);
    EXPECT_EQ(totalPool(players[0]), 0);
}

// A cycling draw is a draw like any other: it notes the Drawn trigger events (CR 121.1).
TEST_F(CyclingTest, TheCyclingDrawNotesDrawTriggerEvents)
{
    startGame();
    Server_Card *card = inHand(QStringLiteral("Test Cycler"));
    ASSERT_NE(card, nullptr);
    addPool("g", 2);
    GameEventStorage ges;
    ASSERT_EQ(cycle(card, ges, true), Response::RespOk);
    const QList<TriggerEvent> events = game->takeTriggerEvents();
    const bool drawn = std::any_of(events.cbegin(), events.cend(), [](const TriggerEvent &event) {
        return event.kind == rules::TriggerSpec::Event::Drawn;
    });
    EXPECT_TRUE(drawn) << "the cycling draw raised no Drawn event";
}

TEST_F(CyclingTest, ShortPoolLeavesGrantedCardInHand)
{
    startGame();
    ASSERT_NE(put(players[0], QStringLiteral("Test Own Grant")), nullptr);
    Server_Card *card = inHand(QStringLiteral("Test Plain"));
    ASSERT_NE(card, nullptr);
    addPool("g", 1);
    GameEventStorage ges;
    EXPECT_EQ(cycle(card, ges, true), Response::RespContextError);
    EXPECT_EQ(totalPool(players[0]), 1);
    EXPECT_NE(zone(players[0], ZoneNames::HAND)->getCard(card->getId()), nullptr);
}

/// #3911: the grant is read from one view of the board; without the cache each line works it out again. Both give the
/// same answer: a creature that lost its abilities gives nothing, an enchantment still does.
TEST_F(CyclingTest, AGrantReadsTheSameWithAndWithoutTheBoardCache)
{
    startGame();
    Server_Card *plain = inHand(QStringLiteral("Test Plain"));
    ASSERT_NE(plain, nullptr);
    ASSERT_NE(put(players[0], QStringLiteral("Test Beast Grant")), nullptr);

    struct ResetGuard
    {
        ~ResetGuard()
        {
            serverrules::setEvalCacheEnabledForTest(true);
        }
    } guard;
    const auto expectBoth = [&](const QStringList &keywords, bool cycles) {
        for (const bool cached : {true, false}) {
            SCOPED_TRACE(cached ? "with the cache" : "without the cache");
            serverrules::setEvalCacheEnabledForTest(cached);
            const GrantedKeywords granted = grantedHandKeywordsOf(game, server.library, plain);
            EXPECT_EQ(granted.keywords, keywords);
            EXPECT_FALSE(granted.unknown);
            EXPECT_EQ(checkCycling(server.library, plain, 0).reason.isEmpty(), cycles);
        }
        serverrules::setEvalCacheEnabledForTest(true);
    };
    expectBoth({QStringLiteral("Cycling:1")}, true);
    ASSERT_NE(put(players[0], QStringLiteral("Test Humility")), nullptr);
    expectBoth({}, false);
    ASSERT_NE(put(players[0], QStringLiteral("Test Own Grant")), nullptr);
    expectBoth({QStringLiteral("Cycling:2")}, true);
}
