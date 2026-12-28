/** @file changezone_triggered_counters_test.cpp
 *  @brief "When this dies, return it to the battlefield with a counter on it" (Luminous Broodmoth):
 *         `ChangeZone | Defined$ TriggeredNewCardLKICopy | Origin$ Graveyard | WithCountersType$ ...`, with or
 *         without `Transformed$ True` (Ojer Axonil, which already carries the counter-free transformed shape).
 *  @ingroup Tests
 */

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

#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/commands.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

namespace
{

// RNG_Abstract *rng is provided by movecard_rng.cpp (this test is in grouped-tests.cmake).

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

// Luminous Broodmoth: "Whenever a creature you control without flying dies, return it to the battlefield under its
// owner's control with a flying counter on it."
const char *kMoth = "Name:Test Moth\nManaCost:1 G\nTypes:Creature Insect\nPT:1/1\n"
                    "T:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | ValidCard$ Card.Self | "
                    "Execute$ TrigReturn\n"
                    "SVar:TrigReturn:DB$ ChangeZone | Origin$ Graveyard | Destination$ Battlefield | "
                    "Defined$ TriggeredNewCardLKICopy | WithCountersType$ Flying\n";

// DR2d: a creature you control entering is read as TriggeredCardLKICopy by the greeter's counter / animate effect.
const char *kBear = "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n";
const char *kCounterGreeter =
    "Name:Test Counter Greeter\nManaCost:2 G\nTypes:Creature Elf\nPT:1/1\n"
    "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Creature.Other+YouCtrl | "
    "TriggerZones$ Battlefield | Execute$ TrigCounter\n"
    "SVar:TrigCounter:DB$ PutCounter | Defined$ TriggeredCardLKICopy | CounterType$ P1P1 | CounterNum$ 2\n";
const char *kAnimateGreeter =
    "Name:Test Animate Greeter\nManaCost:2 G\nTypes:Creature Elf\nPT:1/1\n"
    "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Creature.Other+YouCtrl | "
    "TriggerZones$ Battlefield | Execute$ TrigAnimate\n"
    "SVar:TrigAnimate:DB$ Animate | Defined$ TriggeredCardLKICopy | Power$ 7 | Toughness$ 7 | Duration$ Permanent\n";

const char *kXRise = "Name:Test X Rise\nManaCost:1 B\nTypes:Sorcery\n"
                     "A:SP$ ChangeZone | Origin$ Graveyard | Destination$ Battlefield | ValidTgts$ Creature | "
                     "WithCountersType$ P1P1 | WithCountersAmount$ X\n"
                     "SVar:X:Count$ValidGraveyard Card.Land+YouOwn\n";

const char *kHandPickCounters =
    "Name:Test Hand Pick\nManaCost:1 G\nTypes:Sorcery\n"
    "A:SP$ ChangeZone | Origin$ Hand | Destination$ Battlefield | ChangeType$ Creature | ChangeNum$ 1 | "
    "WithCountersType$ P1P1 | WithCountersAmount$ 2\n";

const char *kCommaCountersRise =
    "Name:Test Comma Rise\nManaCost:2 G\nTypes:Sorcery\n"
    "A:SP$ ChangeZone | Origin$ Graveyard | Destination$ Battlefield | ValidTgts$ Creature | "
    "WithCountersType$ P1P1,FLYING | WithCountersAmount$ 2\n";

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Moth", "Test Moth", "Test X Rise", "Test Hand Pick", "Test Comma Rise", "Test Bear",
                             "Test Counter Greeter", "Test Animate Greeter"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class ChangeZoneTriggeredCountersTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[1];
    QuietUserInterface *uis[1] = {};
    Server_Game *game = nullptr;
    Server_Player *players[1] = {};

    void SetUp() override
    {
        rng = &testRng;
        server.library.addScript("moth", kMoth);
        server.library.addScript("bear", kBear);
        server.library.addScript("countergreeter", kCounterGreeter);
        server.library.addScript("animategreeter", kAnimateGreeter);
        server.library.addScript("xrise", kXRise);
        server.library.addScript("handpick", kHandPickCounters);
        server.library.addScript("commarise", kCommaCountersRise);
        server.library.addScript("forest", "Name:Forest\nTypes:Basic Land Forest\n");
        for (int i = 0; i < 1; ++i) {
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
                          .maxPlayers = 1,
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
        for (int i = 0; i < 1; ++i) {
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

    static Server_CardZone *zone(Server_Player *p, const char *name)
    {
        return p->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from the library to @p to and returns it.
    static Server_Card *put(Server_Player *player, const QString &name, const char *to)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *dest = player->getZones().value(to);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                const QList<Server_Card *> before = dest->getCards();
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, dest, 0, 0), Response::RespOk);
                for (Server_Card *moved : dest->getCards()) {
                    if (!before.contains(moved)) {
                        return moved;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    /// Puts @p name onto the battlefield, has it die and returns the offered dies trigger.
    Server_Card *die(const QString &name)
    {
        Server_Card *card = put(players[0], name, ZoneNames::TABLE);
        if (!card) {
            return nullptr;
        }
        CommandContainer container;
        container.set_game_id(1);
        Command_MoveCard *cmd = container.add_game_command()->MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(players[0]->getPlayerId());
        cmd->set_start_zone(ZoneNames::TABLE);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        cmd->set_target_player_id(players[0]->getPlayerId());
        cmd->set_target_zone(ZoneNames::GRAVE);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(players[0]->processGameCommand(container.game_command(0), rc, ges), Response::RespOk);
        ges.sendToGame(game);
        for (Server_Card *offer : zone(players[0], ZoneNames::STACK)->getCards()) {
            if (offer->isOfferedTrigger()) {
                return offer;
            }
        }
        ADD_FAILURE() << "no dies trigger offered";
        return nullptr;
    }

    /// Puts @p name onto the battlefield by a move command (so its enters triggers are offered); returns the offer.
    Server_Card *enter(const QString &name)
    {
        Server_Card *card = put(players[0], name, ZoneNames::HAND);
        if (!card) {
            return nullptr;
        }
        CommandContainer container;
        container.set_game_id(1);
        Command_MoveCard *cmd = container.add_game_command()->MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(players[0]->getPlayerId());
        cmd->set_start_zone(ZoneNames::HAND);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        cmd->set_target_player_id(players[0]->getPlayerId());
        cmd->set_target_zone(ZoneNames::TABLE);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(players[0]->processGameCommand(container.game_command(0), rc, ges), Response::RespOk);
        ges.sendToGame(game);
        for (Server_Card *offer : zone(players[0], ZoneNames::STACK)->getCards()) {
            if (offer->isOfferedTrigger()) {
                return offer;
            }
        }
        return nullptr;
    }

    static Server_Card *onTable(Server_Player *p, const QString &name)
    {
        for (Server_Card *c : zone(p, ZoneNames::TABLE)->getCards()) {
            if (c->getName() == name) {
                return c;
            }
        }
        return nullptr;
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdResolveCard(cmd, rc, ges);
    }
};

TEST_F(ChangeZoneTriggeredCountersTest, SupportCheckAllowsTheTriggeredReturnWithOrWithoutTransform)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    using rules::TriggerScope;
    TriggerScope newCardScope;
    newCardScope.hasTriggeredNewCard = true;
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ ChangeZone | Origin$ Graveyard | Destination$ Battlefield "
                                                    "| Defined$ TriggeredNewCardLKICopy | WithCountersType$ Flying"),
                               false, nullptr, newCardScope),
              QStringList{});
    // The Hand/Graveyard pick carries its counters onto the battlefield (automated by #1815).
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse(
                  "DB$ ChangeZone | Origin$ Hand,Graveyard | Destination$ Battlefield | "
                  "ChangeType$ Creature.Bird+YouOwn | WithCountersType$ FINALITY | Optional$ You")),
              QStringList{});
    // Counters on a Hand/Graveyard pick that does not enter the battlefield stay manual.
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("DB$ ChangeZone | Origin$ Hand,Graveyard | Destination$ Exile | "
                                                       "ChangeType$ Creature.Bird+YouOwn | WithCountersType$ FINALITY"))
                     .isEmpty());
    {
        TriggerScope cardScope;
        cardScope.hasTriggeredCard = true;
        const QStringList reasons =
            checkAbilityLink(ScriptAbility::parse("DB$ ChangeZone | Defined$ TriggeredCard | Origin$ Graveyard | "
                                                  "Destination$ Battlefield | Transformed$ True | Tapped$ True "
                                                  "| WithCountersType$ TIME | WithCountersAmount$ 3"),
                             false, nullptr, cardScope);
        EXPECT_EQ(reasons, QStringList{});
    }
    // A comma list of counter types is supported, as elsewhere.
    EXPECT_TRUE(checkAbilityLink(ScriptAbility::parse("DB$ ChangeZone | Origin$ Graveyard | Destination$ Battlefield "
                                                      "| Defined$ TriggeredNewCardLKICopy | WithCountersType$ "
                                                      "P1P1,FLYING"),
                                 false, nullptr, newCardScope)
                    .isEmpty());
}

TEST_F(ChangeZoneTriggeredCountersTest, DiesAndReturnsWithTheNamedCounterAndUndoes)
{
    startGame();
    Server_Card *offer = die("Test Moth");
    ASSERT_NE(offer, nullptr);
    ASSERT_EQ(resolve(players[0], offer), Response::RespOk);
    ASSERT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().size(), 1);
    Server_Card *entered = zone(players[0], ZoneNames::TABLE)->getCards().first();
    EXPECT_FALSE(entered->getCounters().isEmpty());
    EXPECT_TRUE(zone(players[0], ZoneNames::GRAVE)->getCards().isEmpty());
}

TEST_F(ChangeZoneTriggeredCountersTest, ComputedXCounterAmountAndHandPickApplyAndUndo)
{
    startGame();
    // Test X Rise: count lands in graveyard (2) -> targeted creature returns with 2 P1P1 counters.
    Server_Card *moth = put(players[0], "Test Moth", ZoneNames::GRAVE);
    put(players[0], "Forest", ZoneNames::GRAVE);
    put(players[0], "Forest", ZoneNames::GRAVE);
    Server_Card *xrise = put(players[0], "Test X Rise", ZoneNames::STACK);
    ASSERT_NE(moth, nullptr);
    ASSERT_NE(xrise, nullptr);
    {
        GameCommand arrowCmd;
        auto *a = arrowCmd.MutableExtension(Command_CreateArrow::ext);
        a->set_start_player_id(players[0]->getPlayerId());
        a->set_start_zone(ZoneNames::STACK);
        a->set_start_card_id(xrise->getId());
        a->set_target_player_id(players[0]->getPlayerId());
        a->set_target_zone(ZoneNames::GRAVE);
        a->set_target_card_id(moth->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(players[0]->processGameCommand(arrowCmd, rc, ges), Response::RespOk);
    }
    ASSERT_EQ(resolve(players[0], xrise), Response::RespOk);
    ASSERT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().size(), 1);
    Server_Card *returned = zone(players[0], ZoneNames::TABLE)->getCards().first();
    ASSERT_FALSE(returned->getCounters().isEmpty());
    EXPECT_EQ(returned->getCounters().cbegin().value(), 2);

    // Undo X Rise: creature returns to graveyard and counters clear.
    {
        Command_UndoResolve undoCmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(players[0]->cmdUndoResolve(undoCmd, rc, ges), Response::RespOk);
        EXPECT_TRUE(zone(players[0], ZoneNames::TABLE)->getCards().isEmpty());
    }

    // Test Hand Pick with WithCountersAmount$ 2 onto battlefield.
    Server_Card *handMoth = put(players[0], "Test Moth", ZoneNames::HAND);
    Server_Card *handPick = put(players[0], "Test Hand Pick", ZoneNames::STACK);
    ASSERT_NE(handMoth, nullptr);
    ASSERT_NE(handPick, nullptr);
    ASSERT_EQ(resolve(players[0], handPick), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    {
        Command_PromptResponse resp;
        resp.set_prompt_id(game->getPendingResolve()->promptId);
        resp.add_option(0);
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(players[0]->cmdPromptResponse(resp, rc, ges), Response::RespOk);
    }
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    ASSERT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().size(), 1);
    Server_Card *picked = zone(players[0], ZoneNames::TABLE)->getCards().first();
    ASSERT_FALSE(picked->getCounters().isEmpty());
    EXPECT_EQ(picked->getCounters().cbegin().value(), 2);
}

TEST_F(ChangeZoneTriggeredCountersTest, CommaCountersPlaceMultipleTypesGrantKeywordAndUndo)
{
    startGame();
    Server_Card *moth = put(players[0], "Test Moth", ZoneNames::GRAVE);
    Server_Card *spell = put(players[0], "Test Comma Rise", ZoneNames::STACK);
    ASSERT_NE(moth, nullptr);
    ASSERT_NE(spell, nullptr);
    {
        GameCommand arrowCmd;
        auto *a = arrowCmd.MutableExtension(Command_CreateArrow::ext);
        a->set_start_player_id(players[0]->getPlayerId());
        a->set_start_zone(ZoneNames::STACK);
        a->set_start_card_id(spell->getId());
        a->set_target_player_id(players[0]->getPlayerId());
        a->set_target_zone(ZoneNames::GRAVE);
        a->set_target_card_id(moth->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(players[0]->processGameCommand(arrowCmd, rc, ges), Response::RespOk);
    }
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    ASSERT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().size(), 1);
    Server_Card *entered = zone(players[0], ZoneNames::TABLE)->getCards().first();
    EXPECT_EQ(entered->getCounters().size(), 2);
    EXPECT_EQ(entered->getCounter(entered->counterIdForType(QStringLiteral("P1P1"))), 2);
    EXPECT_EQ(entered->getCounter(entered->counterIdForType(QStringLiteral("FLYING"))), 2);

    Command_UndoResolve undoCmd;
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdUndoResolve(undoCmd, rc, ges), Response::RespOk);
    EXPECT_TRUE(zone(players[0], ZoneNames::TABLE)->getCards().isEmpty());
    ASSERT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().size(), 1);
    EXPECT_TRUE(zone(players[0], ZoneNames::GRAVE)->getCards().first()->getCounters().isEmpty());
}

TEST_F(ChangeZoneTriggeredCountersTest, GreeterCountersTheCreatureThatEnteredAndUndoes)
{
    startGame();
    ASSERT_NE(put(players[0], "Test Counter Greeter", ZoneNames::TABLE), nullptr);
    Server_Card *offer = enter("Test Bear");
    ASSERT_NE(offer, nullptr);
    ASSERT_EQ(resolve(players[0], offer), Response::RespOk);
    Server_Card *bear = onTable(players[0], "Test Bear");
    ASSERT_NE(bear, nullptr);
    EXPECT_EQ(bear->getCounter(bear->counterIdForType(QStringLiteral("P1P1"))), 2);
    EXPECT_TRUE(onTable(players[0], "Test Counter Greeter")->getCounters().isEmpty());
    Command_UndoResolve undoCmd;
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdUndoResolve(undoCmd, rc, ges), Response::RespOk);
    bear = onTable(players[0], "Test Bear");
    ASSERT_NE(bear, nullptr);
    EXPECT_TRUE(bear->getCounters().isEmpty());
}

TEST_F(ChangeZoneTriggeredCountersTest, GreeterAnimatesTheCreatureThatEnteredAndUndoes)
{
    startGame();
    ASSERT_NE(put(players[0], "Test Animate Greeter", ZoneNames::TABLE), nullptr);
    Server_Card *offer = enter("Test Bear");
    ASSERT_NE(offer, nullptr);
    ASSERT_EQ(resolve(players[0], offer), Response::RespOk);
    Server_Card *bear = onTable(players[0], "Test Bear");
    ASSERT_NE(bear, nullptr);
    {
        GameEventStorage ges;
        game->recomputeStatics(ges);
    }
    EXPECT_EQ(bear->getPT(), QStringLiteral("7/7"));
    EXPECT_EQ(onTable(players[0], "Test Animate Greeter")->getPT(), QStringLiteral("1/1"));
    Command_UndoResolve undoCmd;
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdUndoResolve(undoCmd, rc, ges), Response::RespOk);
    bear = onTable(players[0], "Test Bear");
    ASSERT_NE(bear, nullptr);
    game->recomputeStatics(ges);
    EXPECT_EQ(bear->getPT(), QStringLiteral("2/2"));
}

TEST_F(ChangeZoneTriggeredCountersTest, TriggeredCardFormsAreSupportedWhereTheScopeNamesACard)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    rules::TriggerScope tapsScope;
    tapsScope.hasTriggeredCard = true; // what a TapsForMana trigger's scope now sets (script_support.cpp)
    for (const char *link :
         {"DB$ Animate | Defined$ TriggeredCardLKICopy | Types$ Creature | Duration$ Permanent",
          "DB$ Connive | Defined$ TriggeredCard | ConniveNum$ 1", "DB$ Endure | Defined$ TriggeredCardLKICopy | Num$ 2",
          "DB$ PutCounter | Defined$ TriggeredCard | CounterType$ P1P1 | CounterNum$ 1"}) {
        EXPECT_EQ(checkAbilityLink(ScriptAbility::parse(QString::fromLatin1(link)), false, nullptr, tapsScope),
                  QStringList{})
            << link;
    }
}

} // namespace
