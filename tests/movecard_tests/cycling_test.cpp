/** @file cycling_test.cpp
 *  @brief Tests for cycling through Command_ActivateAbility with `cycle` (ALT-S1b): pay the Cycling cost from the
 *         pool, discard the card from hand and draw. TypeCycling stays manual. Scripts are made-up cards.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/effect_support_draw.h"
#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_rules_capabilities.h"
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
    {"cycler", "Name:Test Cycler\nManaCost:3 G\nTypes:Creature Beast\nPT:3/3\nK:Cycling:2\n"},
    {"fetcher", "Name:Test Fetcher\nManaCost:2\nTypes:Artifact\nK:TypeCycling:Basic:1\n"},
    {"plain", "Name:Test Plain\nManaCost:1\nTypes:Artifact\n"},
    {"watcher", "Name:Test Watcher\nManaCost:2\nTypes:Enchantment\nT:Mode$ Cycled | ValidCard$ Card.YouOwn | "
                "TriggerZones$ Battlefield | Execute$ TrigLife | TriggerDescription$ Whenever you cycle a card, gain 1 "
                "life.\nSVar:TrigLife:DB$ GainLife | Defined$ You | LifeAmount$ 1\n"},
    {"selfcycler", "Name:Test Self Cycler\nManaCost:2\nTypes:Artifact\nK:Cycling:1\nT:Mode$ Cycled | ValidCard$ "
                   "Card.Self | Execute$ TrigLife | TriggerDescription$ When you cycle this, gain 1 "
                   "life.\nSVar:TrigLife:DB$ GainLife | Defined$ You | LifeAmount$ 1\n"},
    {"odd", "Name:Test Odd\nManaCost:2\nTypes:Artifact\nK:Cycling:PayLife<2>\n"},
    {"heartstone", "Name:Test Heartstone\nManaCost:3\nTypes:Artifact\n"
                   "S:Mode$ ReduceCost | ValidCard$ Creature | Type$ Ability | Activator$ You | Amount$ 1 | "
                   "Description$ Activated abilities of creatures cost {1} less.\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"winrep", "Name:Test Win Rep\nManaCost:1 U\nTypes:Enchantment\n"
               "R:Event$ Draw | ActiveZones$ Battlefield | ValidPlayer$ You | ReplaceWith$ Win\n"
               "SVar:Win:DB$ WinsGame | Defined$ You\n"},
    {"causerep", "Name:Test Cause Rep\nManaCost:1 U\nTypes:Enchantment\n"
                 "R:Event$ Draw | ActiveZones$ Battlefield | ValidPlayer$ You | ValidCause$ Cycling | "
                 "ReplaceWith$ Win\nSVar:Win:DB$ WinsGame | Defined$ You\n"},
    {"digrep", "Name:Test Dig Rep\nManaCost:1 U\nTypes:Enchantment\n"
               "R:Event$ Draw | ActiveZones$ Battlefield | ValidPlayer$ You | ReplaceWith$ Body\n"
               "SVar:Body:DB$ Dig | DigNum$ 2 | ChangeNum$ All | ChangeValid$ Creature\n"},
    {"optrep", "Name:Test Opt Rep\nManaCost:1 U\nTypes:Enchantment\n"
               "R:Event$ Draw | ActiveZones$ Battlefield | ValidPlayer$ You | Optional$ True | ReplaceWith$ Win\n"
               "SVar:Win:DB$ WinsGame | Defined$ You\n"},
    {"stabilizer", "Name:Test Stabilizer\nManaCost:2\nTypes:Enchantment\n"
                   "S:Mode$ CantBeActivated | ValidSA$ Activated.Cycling | Description$ Players can't cycle cards.\n"},
    {"oddrep", "Name:Test Odd Rep\nManaCost:1 U\nTypes:Enchantment\n"
               "R:Event$ Draw | ActiveZones$ Battlefield | ValidPlayer$ You | ReplaceWith$ Body\n"
               "SVar:Body:DB$ MadeUpApi | Defined$ You\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Cycler", "Test Fetcher", "Test Plain", "Test Odd", "Test Heartstone", "Test Watcher",
                             "Test Self Cycler", "Test Bear", "Test Win Rep", "Test Cause Rep", "Test Dig Rep",
                             "Test Opt Rep", "Test Odd Rep", "Test Stabilizer"}) {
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

TEST_F(CyclingTest, PaysDiscardsAndDraws)
{
    startGame();
    Server_Card *card = inHand(QStringLiteral("Test Cycler"));
    ASSERT_NE(card, nullptr);
    const int id = card->getId();
    addPool("g", 2);
    const int handBefore = zone(players[0], ZoneNames::HAND)->getCards().size();
    const int deckBefore = zone(players[0], ZoneNames::DECK)->getCards().size();
    GameEventStorage ges;
    ASSERT_EQ(cycle(card, ges, true), Response::RespOk);
    const auto notices = noticesOf(ges, Event_GameLogNotice::CYCLED);
    ASSERT_EQ(notices.size(), 1);
    EXPECT_EQ(notices[0].value(), 1);
    EXPECT_EQ(notices[0].card_id(), id);
    EXPECT_EQ(totalPool(players[0]), 0);
    EXPECT_NE(zone(players[0], ZoneNames::GRAVE)->getCard(id), nullptr);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCard(id), nullptr);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), handBefore);
    EXPECT_EQ(zone(players[0], ZoneNames::DECK)->getCards().size(), deckBefore - 1);
}

// CR 109.2: a creature card in hand is not a creature, so a battlefield "creatures' abilities cost less" static does
// not make its Cycling cheaper.
TEST_F(CyclingTest, CreatureAbilityDiscountDoesNotReachACardInHand)
{
    startGame();
    ASSERT_NE(put(players[0], QStringLiteral("Test Heartstone")), nullptr);
    Server_Card *card = inHand(QStringLiteral("Test Cycler"));
    ASSERT_NE(card, nullptr);
    addPool("g", 2);
    GameEventStorage ges;
    ASSERT_EQ(cycle(card, ges, true), Response::RespOk);
    EXPECT_EQ(totalPool(players[0]), 0);
}

TEST_F(CyclingTest, ShortPoolChangesNothing)
{
    startGame();
    Server_Card *card = inHand(QStringLiteral("Test Cycler"));
    ASSERT_NE(card, nullptr);
    addPool("g", 1);
    GameEventStorage ges;
    EXPECT_EQ(cycle(card, ges, true), Response::RespContextError);
    EXPECT_TRUE(noticesOf(ges, Event_GameLogNotice::CYCLED).isEmpty());
    EXPECT_FALSE(reasonOf(ges, Event_GameLogNotice::RESOLVE_REFUSED).isEmpty());
    EXPECT_EQ(totalPool(players[0]), 1);
    EXPECT_NE(zone(players[0], ZoneNames::HAND)->getCard(card->getId()), nullptr);
}

TEST_F(CyclingTest, PayCostOffIsAdvisory)
{
    startGame();
    Server_Card *card = inHand(QStringLiteral("Test Cycler"));
    ASSERT_NE(card, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(cycle(card, ges, false), Response::RespOk);
    const auto notices = noticesOf(ges, Event_GameLogNotice::CYCLED);
    ASSERT_EQ(notices.size(), 1);
    EXPECT_FALSE(notices[0].reason().empty());
}

TEST_F(CyclingTest, PlainCardsStayManual)
{
    startGame();
    Server_Card *card = inHand(QStringLiteral("Test Plain"));
    ASSERT_NE(card, nullptr);
    GameEventStorage ges;
    EXPECT_NE(cycle(card, ges, false), Response::RespOk);
    EXPECT_TRUE(noticesOf(ges, Event_GameLogNotice::CYCLED).isEmpty());
    EXPECT_FALSE(reasonOf(ges, Event_GameLogNotice::RESOLVE_REFUSED).isEmpty());
    EXPECT_NE(zone(players[0], ZoneNames::HAND)->getCard(card->getId()), nullptr);
}

TEST_F(CyclingTest, TypeCyclingPutsTheSearchOnTheStackAndFindsALand)
{
    startGame();
    Server_Card *card = inHand(QStringLiteral("Test Fetcher"));
    ASSERT_NE(card, nullptr);
    const int id = card->getId();
    addPool("g", 1);
    addPool("g", 1);
    const int handBefore = zone(players[0], ZoneNames::HAND)->getCards().size();
    GameEventStorage ges;
    ASSERT_EQ(cycle(card, ges, true), Response::RespOk)
        << reasonOf(ges, Event_GameLogNotice::RESOLVE_REFUSED).toStdString();
    const auto notices = noticesOf(ges, Event_GameLogNotice::CYCLED);
    ASSERT_EQ(notices.size(), 1);
    EXPECT_EQ(notices[0].value(), 0); // nothing drawn: the search waits on the stack
    EXPECT_NE(zone(players[0], ZoneNames::GRAVE)->getCard(id), nullptr);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), handBefore - 1);
    Server_CardZone *stack = zone(players[0], ZoneNames::STACK);
    ASSERT_EQ(stack->getCards().size(), 1);
    Server_Card *token = stack->getCards().first();
    EXPECT_TRUE(token->isOfferedTrigger());

    GameEventStorage resolved;
    ASSERT_EQ(resolve(token, resolved), Response::RespOk);
    const Event_PromptRequest request = requestOf(resolved);
    EXPECT_EQ(request.prompt().kind(), ServerInfo_Prompt::PICK_CARDS);
    EXPECT_GT(request.prompt().options_size(), 0);
    GameEventStorage done;
    ASSERT_EQ(answer(request.prompt().prompt_id(), {0}, done), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), handBefore);
    EXPECT_EQ(noticesOf(done, Event_GameLogNotice::LIBRARY_SEARCHED).size(), 1);
    EXPECT_TRUE(stack->getCards().isEmpty());
}

// t8-730: `CantBeActivated | ValidSA$ Activated.Cycling` (Stabilizer) stops both keyword forms, K:Cycling and
// K:TypeCycling, from the hand at runtime.
TEST_F(CyclingTest, StabilizerRefusesCyclingAndTypeCycling)
{
    startGame();
    ASSERT_NE(put(players[1], QStringLiteral("Test Stabilizer")), nullptr);
    addPool("g", 4);
    for (const char *name : {"Test Cycler", "Test Fetcher"}) {
        Server_Card *card = inHand(QString::fromLatin1(name));
        ASSERT_NE(card, nullptr);
        const int handBefore = zone(players[0], ZoneNames::HAND)->getCards().size();
        GameEventStorage ges;
        EXPECT_EQ(cycle(card, ges, true), Response::RespContextError) << name;
        EXPECT_TRUE(noticesOf(ges, Event_GameLogNotice::CYCLED).isEmpty()) << name;
        EXPECT_NE(reasonOf(ges, Event_GameLogNotice::RESOLVE_REFUSED).indexOf(QStringLiteral("Test Stabilizer")), -1)
            << name;
        EXPECT_EQ(totalPool(players[0]), 4) << name;
        EXPECT_NE(zone(players[0], ZoneNames::HAND)->getCard(card->getId()), nullptr) << name;
        EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), handBefore) << name;
    }
}

TEST_F(CyclingTest, CycledSelfTriggerAndWatcherAreOffered)
{
    startGame();
    Server_Card *watcher = put(players[0], QStringLiteral("Test Watcher"));
    ASSERT_NE(watcher, nullptr);
    Server_Card *card = inHand(QStringLiteral("Test Self Cycler"));
    ASSERT_NE(card, nullptr);
    addPool("g", 1);
    game->clearTriggerEvents();
    GameEventStorage ges;
    ASSERT_EQ(cycle(card, ges, true), Response::RespOk);
    GameEventStorage offers;
    game->offerTriggers(offers);
    Server_CardZone *stack = zone(players[0], ZoneNames::STACK);
    QStringList names;
    for (const Server_Card *c : stack->getCards()) {
        EXPECT_TRUE(c->isOfferedTrigger());
        names << c->getName();
    }
    names.sort();
    EXPECT_EQ(names, (QStringList{QStringLiteral("Test Self Cycler"), QStringLiteral("Test Watcher")}));
}

TEST_F(CyclingTest, CycledWatcherIgnoresOpponentsCycling)
{
    startGame();
    Server_Card *watcher = put(players[1], QStringLiteral("Test Watcher"));
    ASSERT_NE(watcher, nullptr);
    Server_Card *card = inHand(QStringLiteral("Test Cycler"));
    ASSERT_NE(card, nullptr);
    addPool("g", 2);
    game->clearTriggerEvents();
    GameEventStorage ges;
    ASSERT_EQ(cycle(card, ges, true), Response::RespOk);
    GameEventStorage offers;
    game->offerTriggers(offers);
    EXPECT_TRUE(zone(players[1], ZoneNames::STACK)->getCards().isEmpty());
    EXPECT_TRUE(zone(players[0], ZoneNames::STACK)->getCards().isEmpty());
}

TEST_F(CyclingTest, LifeCostIsPaid)
{
    startGame();
    Server_Card *card = inHand(QStringLiteral("Test Odd"));
    ASSERT_NE(card, nullptr);
    const int lifeBefore = players[0]->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount();
    GameEventStorage ges;
    ASSERT_EQ(cycle(card, ges, true), Response::RespOk);
    EXPECT_EQ(players[0]->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount(), lifeBefore - 2);
    EXPECT_EQ(noticesOf(ges, Event_GameLogNotice::CYCLED).size(), 1);
}

TEST_F(CyclingTest, WrongZoneAndAutomationOff)
{
    startGame();
    Server_Card *card = inHand(QStringLiteral("Test Cycler"));
    ASSERT_NE(card, nullptr);
    GameEventStorage ges;
    EXPECT_EQ(cycle(card, ges, false, "table"), Response::RespFunctionNotAllowed);
    EXPECT_EQ(cycle(nullptr, ges, false), Response::RespNameNotFound);
    EXPECT_TRUE(noticesOf(ges, Event_GameLogNotice::CYCLED).isEmpty());
}

TEST_F(CyclingTest, AutomationOffAutomatesNothing)
{
    startGame(false);
    Server_Card *card = inHand(QStringLiteral("Test Cycler"));
    ASSERT_NE(card, nullptr);
    GameEventStorage ges;
    EXPECT_EQ(cycle(card, ges, true), Response::RespFunctionNotAllowed);
    EXPECT_NE(zone(players[0], ZoneNames::HAND)->getCard(card->getId()), nullptr);
    EXPECT_TRUE(ges.getGameEventList().isEmpty());
}

TEST_F(CyclingTest, CardSupportListsCyclingWithTheIndexActivationExpects)
{
    startGame();
    auto query = [&](const char *name, Response_CardSupport &out) {
        ASSERT_TRUE(serverrules::describeCardSupport(&server.library, QString::fromLatin1(name), QString(), out));
    };
    Response_CardSupport cycler, fetcher, odd, plain;
    query("Test Cycler", cycler);
    ASSERT_EQ(cycler.abilities_size(), 1);
    EXPECT_TRUE(cycler.abilities(0).is_cycling());
    EXPECT_EQ(cycler.abilities(0).ability_index(), 0u);
    EXPECT_EQ(cycler.abilities(0).text(), "Cycling {2}");
    EXPECT_EQ(cycler.abilities(0).cost(), "2");
    EXPECT_TRUE(cycler.abilities(0).automated());
    // The entry agrees with what the cycle command does.
    Server_Card *card = inHand(QStringLiteral("Test Cycler"));
    ASSERT_NE(card, nullptr);
    GameEventStorage ges;
    EXPECT_EQ(cycle(card, ges, false), Response::RespOk);

    query("Test Fetcher", fetcher);
    ASSERT_EQ(fetcher.abilities_size(), 1);
    EXPECT_TRUE(fetcher.abilities(0).is_cycling());
    EXPECT_EQ(fetcher.abilities(0).ability_index(), 1u);
    EXPECT_EQ(fetcher.abilities(0).text(), "Basic landcycling {1}");
    EXPECT_TRUE(fetcher.abilities(0).automated());
    EXPECT_TRUE(fetcher.abilities(0).reason().empty());

    query("Test Odd", odd);
    ASSERT_EQ(odd.abilities_size(), 1);
    EXPECT_TRUE(odd.abilities(0).automated()); // a life cost is payable
    EXPECT_EQ(odd.abilities(0).text(), "Cycling PayLife<2>");

    query("Test Plain", plain);
    EXPECT_EQ(plain.abilities_size(), 0);
}

} // namespace

// CY1: a replacement body on the draw puts the cycling draw on the stack instead of drawing at once.
class CyclingDrawOfferTest : public CyclingTest
{
protected:
    Server_Card *startCycle(GameEventStorage &ges)
    {
        startGame();
        Server_Card *card = inHand(QStringLiteral("Test Cycler"));
        EXPECT_NE(card, nullptr);
        addPool("g", 2);
        return card;
    }

    void TearDown() override
    {
        effectsupport::setDrawBodiesTrustedForTest(false);
        CyclingTest::TearDown();
    }

    Server_Card *offerOn(Server_Player *p)
    {
        Server_CardZone *stack = zone(p, ZoneNames::STACK);
        return stack->getCards().size() == 1 ? stack->getCards().first() : nullptr;
    }
};

TEST_F(CyclingDrawOfferTest, WinBodyPutsTheDrawOnTheStackAndTheResolveRunsIt)
{
    GameEventStorage none;
    Server_Card *card = startCycle(none);
    put(players[0], QStringLiteral("Test Win Rep"));
    const int handBefore = zone(players[0], ZoneNames::HAND)->getCards().size();
    const int deckBefore = zone(players[0], ZoneNames::DECK)->getCards().size();
    GameEventStorage ges;
    ASSERT_EQ(cycle(card, ges, true), Response::RespOk);
    const auto notices = noticesOf(ges, Event_GameLogNotice::CYCLED);
    ASSERT_EQ(notices.size(), 1);
    EXPECT_EQ(notices[0].value(), 0);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), handBefore - 1);
    EXPECT_EQ(zone(players[0], ZoneNames::DECK)->getCards().size(), deckBefore);
    Server_Card *offer = offerOn(players[0]);
    ASSERT_NE(offer, nullptr);
    EXPECT_TRUE(offer->isOfferedTrigger());

    // The resolve runs the WinsGame body: the opponent is asked whether to concede.
    GameEventStorage resolved;
    ASSERT_EQ(resolve(offer, resolved), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::DECK)->getCards().size(), deckBefore); // the replaced draw did not draw
}

TEST_F(CyclingDrawOfferTest, ValidCauseCyclingLineAppliesToTheOffersDraw)
{
    GameEventStorage none;
    Server_Card *card = startCycle(none);
    put(players[0], QStringLiteral("Test Cause Rep"));
    const int deckBefore = zone(players[0], ZoneNames::DECK)->getCards().size();
    GameEventStorage ges;
    ASSERT_EQ(cycle(card, ges, true), Response::RespOk);
    Server_Card *offer = offerOn(players[0]);
    ASSERT_NE(offer, nullptr);
    GameEventStorage resolved;
    ASSERT_EQ(resolve(offer, resolved), Response::RespOk);
    // The cause is Cycling when the offer resolves too, so the body replaced the draw again.
    EXPECT_EQ(zone(players[0], ZoneNames::DECK)->getCards().size(), deckBefore);
}

TEST_F(CyclingDrawOfferTest, DigBodyRunsOnResolveAndUndoRestoresTheLibrary)
{
    GameEventStorage none;
    Server_Card *card = startCycle(none);
    effectsupport::setDrawBodiesTrustedForTest(true);
    put(players[0], QStringLiteral("Test Dig Rep"));
    {
        // A creature on top of the library, so the Dig body has something to take.
        Server_CardZone *deck = zone(players[0], ZoneNames::DECK);
        for (int i = 0; i < deck->getCards().size(); ++i) {
            if (deck->getCards()[i]->getName() == QLatin1String("Test Bear")) {
                CardToMove move;
                move.set_card_id(i);
                GameEventStorage moveGes;
                ASSERT_EQ(players[0]->moveCard(moveGes, deck, {&move}, deck, 0, 0), Response::RespOk);
                break;
            }
        }
    }
    QList<int> deckBefore;
    for (const Server_Card *c : zone(players[0], ZoneNames::DECK)->getCards()) {
        deckBefore.append(c->getId());
    }
    const int handBefore = zone(players[0], ZoneNames::HAND)->getCards().size();
    GameEventStorage ges;
    ASSERT_EQ(cycle(card, ges, true), Response::RespOk);
    Server_Card *offer = offerOn(players[0]);
    ASSERT_NE(offer, nullptr);
    GameEventStorage resolved;
    const Response::ResponseCode code = resolve(offer, resolved);
    ASSERT_EQ(code, Response::RespOk);
    const Event_PromptRequest pick = requestOf(resolved);
    if (pick.has_prompt()) {
        GameEventStorage picked;
        ASSERT_EQ(answer(pick.prompt().prompt_id(), {0}, picked), Response::RespOk);
    }
    // The Dig body, not a plain draw, decided what moved: the Bear came to the hand.
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), handBefore);
    GameEventStorage undone;
    Command_UndoResolve undo;
    ResponseContainer rc(0);
    const Response::ResponseCode undoCode = players[0]->cmdUndoResolve(undo, rc, undone);
    EXPECT_EQ(int(undoCode), int(Response::RespOk)) << "prompt: " << requestOf(resolved).has_prompt();
    QList<int> deckAfter;
    for (const Server_Card *c : zone(players[0], ZoneNames::DECK)->getCards()) {
        deckAfter.append(c->getId());
    }
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), handBefore - 1);
    EXPECT_EQ(deckAfter, deckBefore);
}

TEST_F(CyclingDrawOfferTest, OptionalBodyAsksTheReplacersController)
{
    GameEventStorage none;
    Server_Card *card = startCycle(none);
    put(players[0], QStringLiteral("Test Opt Rep"));
    GameEventStorage ges;
    ASSERT_EQ(cycle(card, ges, true), Response::RespOk);
    Server_Card *offer = offerOn(players[0]);
    ASSERT_NE(offer, nullptr);
    GameEventStorage resolved;
    ASSERT_EQ(resolve(offer, resolved), Response::RespOk);
    EXPECT_TRUE(requestOf(resolved).has_prompt());
}

TEST_F(CyclingDrawOfferTest, UnsupportedBodyStaysRefused)
{
    GameEventStorage none;
    Server_Card *card = startCycle(none);
    put(players[0], QStringLiteral("Test Odd Rep"));
    const int handBefore = zone(players[0], ZoneNames::HAND)->getCards().size();
    const int deckBefore = zone(players[0], ZoneNames::DECK)->getCards().size();
    GameEventStorage ges;
    ASSERT_EQ(cycle(card, ges, true), Response::RespOk);
    const auto notices = noticesOf(ges, Event_GameLogNotice::CYCLED);
    ASSERT_EQ(notices.size(), 1);
    EXPECT_EQ(notices[0].value(), 0);
    EXPECT_FALSE(notices[0].reason().empty());
    EXPECT_TRUE(zone(players[0], ZoneNames::STACK)->getCards().isEmpty());
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), handBefore - 1);
    EXPECT_EQ(zone(players[0], ZoneNames::DECK)->getCards().size(), deckBefore);
}

// blk-30b: the shared notice builder writes exactly the fields a hand-built notice wrote.
TEST(NoticeHelper, WritesOnlyTheFieldsItIsGiven)
{
    const Event_GameLogNotice bare =
        effecthandlers::makeNotice(Event_GameLogNotice::RESOLVE_REFUSED, QStringLiteral("Card"), QStringLiteral("why"));
    EXPECT_EQ(bare.notice_type(), Event_GameLogNotice::RESOLVE_REFUSED);
    EXPECT_EQ(bare.card_name(), "Card");
    EXPECT_EQ(bare.reason(), "why");
    EXPECT_FALSE(bare.has_card_id());
    EXPECT_FALSE(bare.has_value());
    EXPECT_FALSE(bare.has_zone_name());

    const Event_GameLogNotice full = effecthandlers::makeNotice(
        Event_GameLogNotice::CARD_PARTIALLY_RESOLVED, QStringLiteral("Card"), QStringLiteral("r"), 0, -1, "table");
    EXPECT_TRUE(full.has_card_id());
    EXPECT_EQ(full.card_id(), -1);
    EXPECT_TRUE(full.has_value());
    EXPECT_EQ(full.value(), 0);
    EXPECT_EQ(full.zone_name(), "table");
}
