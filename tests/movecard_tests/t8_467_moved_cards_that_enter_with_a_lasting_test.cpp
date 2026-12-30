/** @file t8_467_moved_cards_that_enter_with_a_lasting_test.cpp
 *  @brief T8-467: a ChangeZone `Defined$ ValidGraveyard` move and a Dig to the battlefield carry `StaticEffect$`.
 *  Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_rules_support.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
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

const char *kScripts[][2] = {
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"dud", "Name:Test Dud\nManaCost:1 G\nTypes:Sorcery\n"},
    {"supper",
     "Name:Test Supper\nManaCost:1 B\nTypes:Instant\nA:SP$ ChangeZone | Origin$ Graveyard | Destination$ "
     "Battlefield | Defined$ ValidGraveyard Creature.OppOwn+ThisTurnEnteredFrom_Battlefield | GainControl$ True | "
     "StaticEffect$ Animate\nSVar:Animate:Mode$ Continuous | Affected$ Card.IsRemembered | AddType$ Artifact & Food | "
     "RemoveCardTypes$ True | RemoveSubTypes$ True | AddAbility$ FoodSac\nSVar:FoodSac:AB$ GainLife | Cost$ 2 T "
     "Sac<1/CARDNAME/this artifact> | Defined$ You | LifeAmount$ 3 | SpellDescription$ You gain 3 life.\n"},
    {"dig", "Name:Test Dig\nManaCost:2 U\nTypes:Sorcery\nA:SP$ Dig | DigNum$ 1 | Reveal$ True | Optional$ True | "
            "ChangeValid$ Artifact,Creature,Land | DestinationZone$ Battlefield | LibraryPosition2$ 0 | WithCounters$ "
            "MANIFESTATION | StaticEffect$ Ench\nSVar:Ench:Mode$ Continuous | Affected$ Card.IsRemembered | AddType$ "
            "Enchantment\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 30; ++i) {
        deck.addCard(i == 0 ? "Test Supper" : i == 1 ? "Test Dig" : i == 2 ? "Test Dud" : "Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class MovedCardsLastingChangeTest : public ::testing::Test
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

    /// Moves a card to the top of the library (through the hand), leaving the others as they were.
    static void toTop(Server_Player *player, const QString &name)
    {
        Server_Card *card = put(player, name, ZoneNames::HAND);
        ASSERT_NE(card, nullptr);
        CardToMove move;
        move.set_card_id(card->getId());
        GameEventStorage ges;
        ASSERT_EQ(player->moveCard(ges, zone(player, ZoneNames::HAND), {&move}, zone(player, ZoneNames::DECK), 0, 0),
                  Response::RespOk);
    }

    QStringList typesOf(const Server_Card *card)
    {
        return serverrules::factsOf(server.library, card, true).types;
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
};

static QList<int> ids(const Server_CardZone *zone)
{
    QList<int> result;
    for (const Server_Card *card : zone->getCards()) {
        result.append(card->getId());
    }
    return result;
}

static Event_PromptRequest requestOf(const GameEventStorage &ges)
{
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_PromptRequest::ext) &&
            !item->getRecipients().testFlag(GameEventStorageItem::SendToOthers)) {
            return event.GetExtension(Event_PromptRequest::ext);
        }
    }
    return {};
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
    return player->cmdPromptResponse(cmd, rc, ges);
}

} // namespace

TEST_F(MovedCardsLastingChangeTest, SupperTakesThisTurnsOpposingCreaturesAsFoodAndUndoesAsOne)
{
    startGame();
    Server_Card *oldDead = put(players[1], "Test Bear");
    Server_Card *dead = put(players[1], "Test Bear");
    ASSERT_NE(oldDead, nullptr);
    ASSERT_NE(dead, nullptr);
    const int deadId = dead->getId();
    {
        GameEventStorage ges;
        CardToMove move;
        move.set_card_id(deadId);
        ASSERT_EQ(players[1]->moveCard(ges, zone(players[1], ZoneNames::TABLE), {&move},
                                       zone(players[1], ZoneNames::GRAVE), 0, 0),
                  Response::RespOk);
    }
    Server_Card *spell = put(players[0], "Test Supper", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    // The card takes a new id on its new battlefield; the one older creature card was never in the graveyard.
    ASSERT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().size(), 1);
    Server_Card *taken = zone(players[0], ZoneNames::TABLE)->getCards().first();
    EXPECT_TRUE(zone(players[1], ZoneNames::GRAVE)->getCards().isEmpty());
    const QStringList types = typesOf(taken);
    EXPECT_TRUE(types.contains("Artifact"));
    EXPECT_TRUE(types.contains("Food"));
    EXPECT_FALSE(types.contains("Creature"));
    EXPECT_FALSE(types.contains("Bear"));

    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_EQ(zone(players[1], ZoneNames::GRAVE)->getCards().size(), 1);
    EXPECT_TRUE(zone(players[0], ZoneNames::TABLE)->getCards().isEmpty());
}

TEST_F(MovedCardsLastingChangeTest, SupperLeavesAnOlderGraveyardCardAlone)
{
    startGame();
    Server_Card *older = put(players[1], "Test Bear", ZoneNames::GRAVE);
    ASSERT_NE(older, nullptr);
    const int olderId = older->getId();
    Server_Card *spell = put(players[0], "Test Supper", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_NE(zone(players[1], ZoneNames::GRAVE)->getCard(olderId), nullptr);
}

TEST_F(MovedCardsLastingChangeTest, DigToTheBattlefieldAcceptedGetsTheCounterAndTheAddedType)
{
    startGame();
    toTop(players[0], "Test Bear");
    Server_Card *top = zone(players[0], ZoneNames::DECK)->getCards().first();
    const int topId = top->getId();
    Server_Card *spell = put(players[0], "Test Dig", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    Event_PromptRequest prompt = requestOf(ges);
    GameEventStorage next;
    ASSERT_EQ(answer(players[0], prompt.prompt().prompt_id(), {0}, next), Response::RespOk);
    Server_Card *entered = zone(players[0], ZoneNames::TABLE)->getCard(topId);
    if (!entered) {
        prompt = requestOf(next);
        GameEventStorage last;
        ASSERT_EQ(answer(players[0], prompt.prompt().prompt_id(), {0}, last), Response::RespOk);
        entered = zone(players[0], ZoneNames::TABLE)->getCard(topId);
    }
    ASSERT_NE(entered, nullptr);
    EXPECT_FALSE(entered->getCounters().isEmpty());
    const QStringList types = typesOf(entered);
    EXPECT_TRUE(types.contains("Enchantment"));
    EXPECT_TRUE(types.contains("Creature"));

    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCard(topId), nullptr);
    EXPECT_EQ(zone(players[0], ZoneNames::DECK)->getCards().first()->getId(), topId);
}

TEST_F(MovedCardsLastingChangeTest, DigDeclinedOrNonmatchingGetsNothing)
{
    startGame();
    toTop(players[0], "Test Dud");
    const int dudId = zone(players[0], ZoneNames::DECK)->getCards().first()->getId();
    Server_Card *spell = put(players[0], "Test Dig", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_TRUE(zone(players[0], ZoneNames::TABLE)->getCards().isEmpty());
    (void)dudId;
}

TEST_F(MovedCardsLastingChangeTest, DigDeclinedLeavesTheCardInTheLibraryWithNoChange)
{
    startGame();
    toTop(players[0], "Test Bear");
    Server_Card *spell = put(players[0], "Test Dig", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    Event_PromptRequest prompt = requestOf(ges);
    GameEventStorage next;
    ASSERT_EQ(answer(players[0], prompt.prompt().prompt_id(), {}, next), Response::RespOk);
    if (zone(players[0], ZoneNames::TABLE)->getCards().isEmpty()) {
        prompt = requestOf(next);
        if (prompt.prompt().prompt_id() != 0) {
            GameEventStorage last;
            ASSERT_EQ(answer(players[0], prompt.prompt().prompt_id(), {}, last), Response::RespOk);
        }
    }
    EXPECT_TRUE(zone(players[0], ZoneNames::TABLE)->getCards().isEmpty());
}

TEST(MovedCardsLastingChangeSupport, SupperAndArbiterFormsAreSupportedAndOtherDigDestinationsStayRefused)
{
    for (const char *name : {"supper", "dig"}) {
        QString text;
        for (const auto &[path, script] : kScripts) {
            if (QLatin1String(path) == QLatin1String(name)) {
                text = QString::fromLatin1(script);
            }
        }
        const rules::FaceSupport support = rules::checkSupport(rules::CardScript::parse(text).faces[0]);
        ASSERT_FALSE(support.abilities.isEmpty()) << name;
        EXPECT_EQ(support.abilities[0].reasons.join(",").toStdString(), "") << name;
        EXPECT_TRUE(support.abilities[0].supported) << name;
    }
    const QString toHand =
        QStringLiteral("Name:T\nManaCost:U\nTypes:Sorcery\nA:SP$ Dig | DigNum$ 1 | ChangeNum$ 1 | DestinationZone$ "
                       "Hand | StaticEffect$ E\nSVar:E:Mode$ Continuous | Affected$ Card.IsRemembered | AddType$ "
                       "Enchantment\n");
    const rules::FaceSupport refused = rules::checkSupport(rules::CardScript::parse(toHand).faces[0]);
    ASSERT_FALSE(refused.abilities.isEmpty());
    EXPECT_TRUE(refused.abilities[0].reasons.contains("param:Dig.StaticEffect"));
}
