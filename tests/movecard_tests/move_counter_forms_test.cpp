/** @file move_counter_forms_test.cpp
 *  @brief MoveCounter forms (W23-4): all counters of one kind or every kind, the earlier link's target as the giver,
 *         the triggering permanent as the receiver, and TargetsWithSameController$ on the two-target form. Counter
 *         replacements apply on the receiver; one undo reverses a whole move. Scripts are made-up cards.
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

#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_closed.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/commands.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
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
    {"gatherall", "Name:Test Gather All\nManaCost:U\nTypes:Sorcery\n"
                  "A:SP$ MoveCounter | ValidTgts$ Creature | TargetMin$ 2 | TargetMax$ 2 | CounterType$ All | CounterNum$ All\n"},
    {"gatherplus", "Name:Test Gather Plus\nManaCost:U\nTypes:Sorcery\n"
                   "A:SP$ MoveCounter | ValidTgts$ Creature | TargetMin$ 2 | TargetMax$ 2 | CounterType$ P1P1 | CounterNum$ All\n"},
    {"gatherone", "Name:Test Gather One\nManaCost:U\nTypes:Sorcery\n"
                  "A:SP$ MoveCounter | ValidTgts$ Creature | TargetMin$ 2 | TargetMax$ 2 | CounterType$ P1P1 | CounterNum$ 1\n"},
    {"gathersame", "Name:Test Gather Same\nManaCost:U\nTypes:Sorcery\n"
                   "A:SP$ MoveCounter | ValidTgts$ Creature | TargetMin$ 2 | TargetMax$ 2 | TargetsWithSameController$ True | "
                   "CounterType$ P1P1 | CounterNum$ All\n"},
    {"giver", "Name:Test Giver\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"
              "A:AB$ MoveCounter | Cost$ 0 | Source$ Self | ValidTgts$ Creature.Other | CounterType$ All | CounterNum$ All\n"},
    {"selfish", "Name:Test Selfish\nManaCost:G\nTypes:Creature Cat\nPT:2/2\n"
                "A:AB$ MoveCounter | Cost$ 0 | Source$ Self | ValidTgts$ Creature | CounterType$ P1P1 | CounterNum$ All\n"},
    {"wisp", "Name:Test Wisp\nManaCost:G\nTypes:Creature Spirit\nPT:0/1\n"
             "A:AB$ MoveCounter | Cost$ 0 | Source$ Self | ValidTgts$ Creature.Other | CounterType$ P1P1 | CounterNum$ All\n"},
    {"spread",
     "Name:Test Spreader\nManaCost:G\nTypes:Creature Spirit\nPT:0/1\n"
     "A:AB$ MoveCounter | Cost$ 0 | Source$ Self | ValidDefined$ Creature.Other+YouCtrl | CounterType$ P1P1 | "
     "CounterNum$ Any\n"},
    {"chain", "Name:Test Chain\nManaCost:U\nTypes:Sorcery\n"
              "A:SP$ Untap | ValidTgts$ Creature | SubAbility$ DBMove\n"
              "SVar:DBMove:DB$ MoveCounter | Source$ ParentTarget | ValidTgts$ Creature | CounterType$ P1P1 | CounterNum$ All\n"},
    {"chainone", "Name:Test Chain One\nManaCost:U\nTypes:Sorcery\n"
                 "A:SP$ Untap | ValidTgts$ Creature | SubAbility$ DBMove\n"
                 "SVar:DBMove:DB$ MoveCounter | Source$ ParentTarget | ValidTgts$ Creature | CounterType$ Any | CounterNum$ 1\n"},
    {"doubler", "Name:Test Counter Doubler\nManaCost:2 G\nTypes:Enchantment\n"
                "R:Event$ AddCounter | ActiveZones$ Battlefield | ValidCard$ Creature.inZoneBattlefield | "
                "ValidCounterType$ P1P1 | ReplaceWith$ DoubleCounters | Description$ twice\n"
                "SVar:DoubleCounters:DB$ ReplaceCounter | ValidCounterType$ P1P1 | Amount$ X\n"
                "SVar:X:ReplaceCount$CounterNum/Twice\n"},
    {"damper", "Name:Test Counter Damper\nManaCost:2 G\nTypes:Enchantment\n"
               "R:Event$ AddCounter | ActiveZones$ Battlefield | ValidCard$ Creature.inZoneBattlefield | "
               "ValidCounterType$ P1P1 | ReplaceWith$ LessCounters | Description$ one fewer\n"
               "SVar:LessCounters:DB$ ReplaceCounter | ValidCounterType$ P1P1 | Amount$ X\n"
               "SVar:X:ReplaceCount$CounterNum/Minus.1\n"},
    {"weird", "Name:Test Weird Counters\nManaCost:2 G\nTypes:Enchantment\n"
              "R:Event$ AddCounter | ActiveZones$ Battlefield | ValidCard$ Creature.inZoneBattlefield | "
              "ReplaceWith$ Odd | Description$ odd\n"
              "SVar:Odd:DB$ Draw | Defined$ You\n"},
    {"weirdzombie", "Name:Test Weird Zombie Counters\nManaCost:2 G\nTypes:Enchantment\n"
                    "R:Event$ AddCounter | ActiveZones$ Battlefield | ValidCard$ Creature.Zombie | "
                    "ReplaceWith$ Odd | Description$ odd\n"
                    "SVar:Odd:DB$ Draw | Defined$ You\n"},
    {"zombie", "Name:Test Zombie\nManaCost:1 B\nTypes:Creature Zombie\nPT:2/2\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const auto &script : kScripts) {
        const QString name = QString(script[1]).section('\n', 0, 0).mid(5);
        if (name != "Test Bear") {
            deck.addCard(name, "main");
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 40; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString()
        ;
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

Event_PromptRequest requestOf(const GameEventStorage &ges, bool toOthers = false)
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

class MoveCounterFormsTest : public ::testing::Test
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

    /// Moves the first card called @p name from the library to the stack, so only bears are left near the top.
    static Server_Card *cast(Server_Player *player, const QString &name)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *stack = player->getZones().value(ZoneNames::STACK);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, stack, 0, 0), Response::RespOk);
                return stack->getCards().last();
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static QList<int> ids(const Server_CardZone *zone)
    {
        QList<int> result;
        for (const Server_Card *card : zone->getCards()) {
            result.append(card->getId());
        }
        return result;
    }

    static QList<int> library(Server_Player *player)
    {
        return ids(player->getZones().value(ZoneNames::DECK));
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode answer(Server_Player *player,
                                         unsigned promptId,
                                         std::initializer_list<unsigned> options,
                                         GameEventStorage &ges)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(promptId);
        for (unsigned o : options) {
            cmd.add_option(o);
        }
        ResponseContainer rc(0);
        return player->cmdPromptResponse(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name);
    }

    /// Moves the first card called @p name from hand or library to @p to and returns it.
    static Server_Card *put(Server_Player *player, const QString &name, const char *to)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() != name) {
                    continue;
                }
                const QList<Server_Card *> before = zone(player, to)->getCards();
                CardToMove move;
                move.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? i : cards[i]->getId());
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, to), 0, 0), Response::RespOk);
                for (Server_Card *moved : zone(player, to)->getCards()) {
                    if (!before.contains(moved)) {
                        return moved;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static void setCounter(Server_Player *controller, Server_Card *card, const char *type, int value)
    {
        Command_SetCardCounter cmd;
        cmd.set_zone(ZoneNames::TABLE);
        cmd.set_card_id(card->getId());
        cmd.set_counter_type(type);
        cmd.set_counter_value(value);
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(controller->cmdSetCardCounter(cmd, rc, ges), Response::RespOk);
    }

    static int countOf(const Server_Card *card, const char *type)
    {
        return card->getCounter(card->counterIdForType(QString::fromLatin1(type)));
    }

    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *from, const Server_Card *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(from->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(from->getId());
        cmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(target->getZone()->getName().toStdString());
        cmd.set_target_card_id(target->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    static QString refusalOf(const GameEventStorage &ges)
    {
        const QList<Event_GameLogNotice> refused = noticesOf(ges, Event_GameLogNotice::RESOLVE_REFUSED);
        return refused.isEmpty() ? QString() : QString::fromStdString(refused.first().reason());
    }

    /// Activates ability @p index of @p card; the ability token is the new top of the caster's stack.
    static Server_Card *activate(Server_Player *player, Server_Card *card, int index)
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(card->getId());
        cmd.set_ability_index(index);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(player->cmdActivateAbility(cmd, rc, ges), Response::RespOk);
        return zone(player, ZoneNames::STACK)->getCards().last();
    }

    static Response::ResponseCode answerAmounts(Server_Player *player,
                                                unsigned promptId,
                                                std::initializer_list<int> amounts,
                                                GameEventStorage &ges)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(promptId);
        for (int amount : amounts) {
            cmd.add_amount(amount);
        }
        ResponseContainer rc(0);
        return player->cmdPromptResponse(cmd, rc, ges);
    }

    unsigned pendingId() const
    {
        return game->getPendingResolve() ? game->getPendingResolve()->promptId : 0;
    }
};

#define CAST_TWO(spellVar, name, giverCard, getterCard)                                                              \
    Server_Card *spellVar = put(players[0], name, ZoneNames::STACK);                                                 \
    ASSERT_NE(spellVar, nullptr);                                                                                    \
    ASSERT_EQ(arrow(players[0], spellVar, giverCard), Response::RespOk);                                             \
    ASSERT_EQ(arrow(players[0], spellVar, getterCard), Response::RespOk)

TEST_F(MoveCounterFormsTest, MovesEveryKindAtOnceAndOneUndoReversesBothEnds)
{
    startGame();
    Server_Card *giver = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *getter = put(players[1], "Test Bear", ZoneNames::TABLE);
    setCounter(players[1], giver, "+1/+1", 3);
    setCounter(players[1], giver, "oil", 2);
    setCounter(players[1], getter, "oil", 1);
    CAST_TWO(spell, "Test Gather All", giver, getter);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(requestOf(ges).prompt().prompt_id(), 0u);
    EXPECT_EQ(countOf(giver, "+1/+1"), 0);
    EXPECT_EQ(countOf(giver, "oil"), 0);
    EXPECT_EQ(countOf(getter, "+1/+1"), 3);
    EXPECT_EQ(countOf(getter, "oil"), 3);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(countOf(giver, "+1/+1"), 3);
    EXPECT_EQ(countOf(giver, "oil"), 2);
    EXPECT_EQ(countOf(getter, "+1/+1"), 0);
    EXPECT_EQ(countOf(getter, "oil"), 1);
}

TEST_F(MoveCounterFormsTest, AllOfOneKindLeavesTheOtherKinds)
{
    startGame();
    Server_Card *giver = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *getter = put(players[1], "Test Bear", ZoneNames::TABLE);
    setCounter(players[1], giver, "+1/+1", 3);
    setCounter(players[1], giver, "oil", 2);
    CAST_TWO(spell, "Test Gather Plus", giver, getter);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(countOf(giver, "+1/+1"), 0);
    EXPECT_EQ(countOf(giver, "oil"), 2);
    EXPECT_EQ(countOf(getter, "+1/+1"), 3);
    EXPECT_EQ(countOf(getter, "oil"), 0);
}

TEST_F(MoveCounterFormsTest, LoyaltyAndDefenseCountersMove)
{
    startGame();
    Server_Card *giver = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *getter = put(players[2], "Test Bear", ZoneNames::TABLE);
    setCounter(players[1], giver, "loyalty", 4);
    setCounter(players[1], giver, "defense", 2);
    CAST_TWO(spell, "Test Gather All", giver, getter);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(countOf(giver, "loyalty"), 0);
    EXPECT_EQ(countOf(giver, "defense"), 0);
    EXPECT_EQ(countOf(getter, "loyalty"), 4);
    EXPECT_EQ(countOf(getter, "defense"), 2);
}

TEST_F(MoveCounterFormsTest, GiverWithNoCountersMovesNothing)
{
    startGame();
    Server_Card *giver = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *getter = put(players[1], "Test Bear", ZoneNames::TABLE);
    setCounter(players[1], getter, "oil", 1);
    CAST_TWO(spell, "Test Gather All", giver, getter);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(countOf(getter, "oil"), 1);
    EXPECT_EQ(countOf(getter, "+1/+1"), 0);
    EXPECT_EQ(countOf(giver, "oil"), 0);
}

TEST_F(MoveCounterFormsTest, TheSameObjectAtBothEndsMovesNothing)
{
    startGame();
    Server_Card *self = put(players[0], "Test Selfish", ZoneNames::TABLE);
    setCounter(players[0], self, "+1/+1", 2);
    Server_Card *ability = activate(players[0], self, 0);
    ASSERT_EQ(arrow(players[0], ability, self), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], ability, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(countOf(self, "+1/+1"), 2);
}

TEST_F(MoveCounterFormsTest, AReceiverThatLeftBeforeResolutionGetsNothingAndTheGiverKeepsItsCounters)
{
    startGame();
    Server_Card *giver = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *getter = put(players[1], "Test Bear", ZoneNames::TABLE);
    setCounter(players[1], giver, "+1/+1", 2);
    CAST_TWO(spell, "Test Gather All", giver, getter);
    // The receiver dies before the spell resolves.
    CommandContainer container;
    container.set_game_id(1);
    Command_MoveCard *cmd = container.add_game_command()->MutableExtension(Command_MoveCard::ext);
    cmd->set_start_player_id(players[1]->getPlayerId());
    cmd->set_start_zone(ZoneNames::TABLE);
    cmd->mutable_cards_to_move()->add_card()->set_card_id(getter->getId());
    cmd->set_target_player_id(players[1]->getPlayerId());
    cmd->set_target_zone(ZoneNames::GRAVE);
    ResponseContainer rc(0);
    GameEventStorage moveGes;
    ASSERT_EQ(players[1]->processGameCommand(container.game_command(0), rc, moveGes), Response::RespOk);
    GameEventStorage ges;
    // The arrow to the dead receiver is gone: the spell is refused (needs 2 targets) and nothing moves.
    EXPECT_NE(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(countOf(giver, "+1/+1"), 2);
}

TEST_F(MoveCounterFormsTest, ADoublingReplacementOnTheReceiverAppliesAndUndoes)
{
    startGame();
    Server_Card *giver = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *getter = put(players[2], "Test Bear", ZoneNames::TABLE);
    put(players[2], "Test Counter Doubler", ZoneNames::TABLE);
    setCounter(players[1], giver, "+1/+1", 2);
    CAST_TWO(spell, "Test Gather Plus", giver, getter);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(countOf(giver, "+1/+1"), 0);
    EXPECT_EQ(countOf(getter, "+1/+1"), 4);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(countOf(giver, "+1/+1"), 2);
    EXPECT_EQ(countOf(getter, "+1/+1"), 0);
}

TEST_F(MoveCounterFormsTest, AReceiverThatCannotHaveTheCounterKeepsItOnTheGiver)
{
    startGame();
    Server_Card *giver = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *getter = put(players[2], "Test Bear", ZoneNames::TABLE);
    put(players[2], "Test Counter Damper", ZoneNames::TABLE);
    setCounter(players[1], giver, "+1/+1", 1);
    setCounter(players[1], giver, "oil", 1);
    CAST_TWO(spell, "Test Gather All", giver, getter);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    // One fewer than one is none: the +1/+1 counter is not removed. Oil is not covered by the line.
    EXPECT_EQ(countOf(giver, "+1/+1"), 1);
    EXPECT_EQ(countOf(getter, "+1/+1"), 0);
    EXPECT_EQ(countOf(giver, "oil"), 0);
    EXPECT_EQ(countOf(getter, "oil"), 1);
}

TEST_F(MoveCounterFormsTest, AReplacementTheServerCannotReadRefusesAndChangesNothing)
{
    startGame();
    Server_Card *giver = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *getter = put(players[2], "Test Bear", ZoneNames::TABLE);
    put(players[2], "Test Weird Counters", ZoneNames::TABLE);
    setCounter(players[1], giver, "+1/+1", 2);
    CAST_TWO(spell, "Test Gather Plus", giver, getter);
    GameEventStorage ges;
    resolve(players[0], spell, ges);
    EXPECT_FALSE(refusalOf(ges).isEmpty());
    EXPECT_EQ(countOf(giver, "+1/+1"), 2);
    EXPECT_EQ(countOf(getter, "+1/+1"), 0);
}

TEST_F(MoveCounterFormsTest, ASameControllerPairMovesAndADifferentOneDoesNot)
{
    startGame();
    Server_Card *a = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *b = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *c = put(players[2], "Test Bear", ZoneNames::TABLE);
    setCounter(players[1], a, "+1/+1", 2);
    CAST_TWO(spellSame, "Test Gather Same", a, b);
    GameEventStorage gesSame;
    ASSERT_EQ(resolve(players[0], spellSame, gesSame), Response::RespOk) << refusalOf(gesSame).toStdString();
    EXPECT_EQ(countOf(a, "+1/+1"), 0);
    EXPECT_EQ(countOf(b, "+1/+1"), 2);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(countOf(a, "+1/+1"), 2);
    // Different controllers: the second target is illegal, nothing moves.
    Server_Card *spellOther = put(players[0], "Test Gather Same", ZoneNames::STACK);
    ASSERT_NE(spellOther, nullptr);
    ASSERT_EQ(arrow(players[0], spellOther, a), Response::RespOk);
    ASSERT_EQ(arrow(players[0], spellOther, c), Response::RespOk);
    GameEventStorage gesOther;
    resolve(players[0], spellOther, gesOther);
    EXPECT_EQ(countOf(a, "+1/+1"), 2);
    EXPECT_EQ(countOf(c, "+1/+1"), 0);
}

TEST_F(MoveCounterFormsTest, ThePreviousTargetGivesToThisLinksTargetInAThreePlayerGame)
{
    startGame();
    Server_Card *giver = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *getter = put(players[2], "Test Bear", ZoneNames::TABLE);
    setCounter(players[1], giver, "+1/+1", 3);
    CAST_TWO(spell, "Test Chain", giver, getter);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(countOf(giver, "+1/+1"), 0);
    EXPECT_EQ(countOf(getter, "+1/+1"), 3);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(countOf(giver, "+1/+1"), 3);
    EXPECT_EQ(countOf(getter, "+1/+1"), 0);
}

TEST_F(MoveCounterFormsTest, ThePreviousTargetFormMovesOneCounterOfAnyKindAndHonoursADoubler)
{
    startGame();
    Server_Card *giver = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *getter = put(players[1], "Test Bear", ZoneNames::TABLE);
    put(players[1], "Test Counter Doubler", ZoneNames::TABLE);
    setCounter(players[1], giver, "+1/+1", 2);
    CAST_TWO(spell, "Test Chain One", giver, getter);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(countOf(giver, "+1/+1"), 1);
    EXPECT_EQ(countOf(getter, "+1/+1"), 2);
}

TEST_F(MoveCounterFormsTest, AGiverThatLosesItsPlusCountersIsLeftWithNone)
{
    startGame();
    Server_Card *wisp = put(players[0], "Test Wisp", ZoneNames::TABLE);
    Server_Card *getter = put(players[1], "Test Bear", ZoneNames::TABLE);
    setCounter(players[0], wisp, "+1/+1", 2);
    setCounter(players[0], wisp, "-1/-1", 1);
    Server_Card *ability = activate(players[0], wisp, 0);
    ASSERT_EQ(arrow(players[0], ability, getter), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], ability, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(countOf(getter, "+1/+1"), 2);
    EXPECT_EQ(countOf(wisp, "+1/+1"), 0);
    // The giver is a 0/0 now (toughness 0 with the -1/-1 counter): the server leaves the death to the players.
    EXPECT_TRUE(wisp->getZone() && wisp->getZone()->getName() == ZoneNames::TABLE);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(countOf(wisp, "+1/+1"), 2);
    EXPECT_EQ(countOf(getter, "+1/+1"), 0);
}

// ValidDefined$: the player splits the source's counters over the named permanents with a PickAmounts prompt.
TEST_F(MoveCounterFormsTest, ValidDefinedSplitsCountersAndOneUndoReversesAll)
{
    startGame();
    Server_Card *spreader = put(players[0], "Test Spreader", ZoneNames::TABLE);
    Server_Card *a = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *b = put(players[0], "Test Bear", ZoneNames::TABLE);
    setCounter(players[0], spreader, "+1/+1", 3);
    Server_Card *ability = activate(players[0], spreader, 0);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], ability, ges), Response::RespOk) << refusalOf(ges).toStdString();
    const Event_PromptRequest request = requestOf(ges);
    EXPECT_EQ(request.prompt().options_size(), 2);
    for (const auto &option : request.prompt().options()) {
        EXPECT_EQ(option.max(), 3);
    }
    GameEventStorage ges2;
    ASSERT_EQ(answerAmounts(players[0], pendingId(), {2, 1}, ges2), Response::RespOk);
    EXPECT_EQ(countOf(spreader, "+1/+1"), 0);
    EXPECT_EQ(countOf(a, "+1/+1"), 2);
    EXPECT_EQ(countOf(b, "+1/+1"), 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(countOf(spreader, "+1/+1"), 3);
    EXPECT_EQ(countOf(a, "+1/+1"), 0);
    EXPECT_EQ(countOf(b, "+1/+1"), 0);
}

TEST_F(MoveCounterFormsTest, ValidDefinedAnswersSummingPastWhatTheSourceHoldsAreRefused)
{
    startGame();
    Server_Card *spreader = put(players[0], "Test Spreader", ZoneNames::TABLE);
    Server_Card *a = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *b = put(players[0], "Test Bear", ZoneNames::TABLE);
    setCounter(players[0], spreader, "+1/+1", 3);
    Server_Card *ability = activate(players[0], spreader, 0);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], ability, ges), Response::RespOk) << refusalOf(ges).toStdString();
    GameEventStorage ges2;
    EXPECT_EQ(answerAmounts(players[0], pendingId(), {3, 3}, ges2), Response::RespContextError);
    EXPECT_EQ(countOf(spreader, "+1/+1"), 3);
    EXPECT_EQ(countOf(a, "+1/+1"), 0);
    EXPECT_EQ(countOf(b, "+1/+1"), 0);
}

TEST_F(MoveCounterFormsTest, ValidDefinedSkipsZeroAmounts)
{
    startGame();
    Server_Card *spreader = put(players[0], "Test Spreader", ZoneNames::TABLE);
    Server_Card *a = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *b = put(players[0], "Test Bear", ZoneNames::TABLE);
    setCounter(players[0], spreader, "+1/+1", 3);
    Server_Card *ability = activate(players[0], spreader, 0);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], ability, ges), Response::RespOk) << refusalOf(ges).toStdString();
    GameEventStorage ges2;
    ASSERT_EQ(answerAmounts(players[0], pendingId(), {0, 2}, ges2), Response::RespOk);
    EXPECT_EQ(countOf(spreader, "+1/+1"), 1);
    EXPECT_EQ(countOf(a, "+1/+1"), 0);
    EXPECT_EQ(countOf(b, "+1/+1"), 2);
}

TEST_F(MoveCounterFormsTest, ValidDefinedDoublerLandsTwiceWhatLeaves)
{
    startGame();
    Server_Card *spreader = put(players[0], "Test Spreader", ZoneNames::TABLE);
    Server_Card *a = put(players[0], "Test Bear", ZoneNames::TABLE);
    put(players[0], "Test Counter Doubler", ZoneNames::TABLE);
    setCounter(players[0], spreader, "+1/+1", 2);
    Server_Card *ability = activate(players[0], spreader, 0);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], ability, ges), Response::RespOk) << refusalOf(ges).toStdString();
    GameEventStorage ges2;
    ASSERT_EQ(answerAmounts(players[0], pendingId(), {2}, ges2), Response::RespOk);
    EXPECT_EQ(countOf(spreader, "+1/+1"), 0);
    EXPECT_EQ(countOf(a, "+1/+1"), 4);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(countOf(spreader, "+1/+1"), 2);
    EXPECT_EQ(countOf(a, "+1/+1"), 0);
}

TEST_F(MoveCounterFormsTest, ValidDefinedRefusesWhenAReplacementBlocksTheReceiver)
{
    startGame();
    Server_Card *spreader = put(players[0], "Test Spreader", ZoneNames::TABLE);
    Server_Card *a = put(players[0], "Test Bear", ZoneNames::TABLE);
    put(players[0], "Test Weird Counters", ZoneNames::TABLE);
    setCounter(players[0], spreader, "+1/+1", 2);
    Server_Card *ability = activate(players[0], spreader, 0);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], ability, ges), Response::RespOk) << refusalOf(ges).toStdString();
    GameEventStorage ges2;
    EXPECT_EQ(answerAmounts(players[0], pendingId(), {2}, ges2), Response::RespContextError);
    EXPECT_FALSE(refusalOf(ges2).isEmpty());
    EXPECT_EQ(countOf(spreader, "+1/+1"), 2);
    EXPECT_EQ(countOf(a, "+1/+1"), 0);
}

// A later receiver blocked by a replacement refuses the whole split: the earlier receiver's counters stay put too.
TEST_F(MoveCounterFormsTest, ValidDefinedRefusesTheWholeSplitWhenALaterReceiverIsBlocked)
{
    startGame();
    Server_Card *spreader = put(players[0], "Test Spreader", ZoneNames::TABLE);
    Server_Card *a = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *z = put(players[0], "Test Zombie", ZoneNames::TABLE);
    put(players[0], "Test Weird Zombie Counters", ZoneNames::TABLE);
    setCounter(players[0], spreader, "+1/+1", 3);
    Server_Card *ability = activate(players[0], spreader, 0);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], ability, ges), Response::RespOk) << refusalOf(ges).toStdString();
    ASSERT_EQ(requestOf(ges).prompt().options_size(), 2);
    GameEventStorage ges2;
    EXPECT_EQ(answerAmounts(players[0], pendingId(), {1, 2}, ges2), Response::RespContextError);
    EXPECT_FALSE(refusalOf(ges2).isEmpty());
    EXPECT_EQ(countOf(spreader, "+1/+1"), 3);
    EXPECT_EQ(countOf(a, "+1/+1"), 0);
    EXPECT_EQ(countOf(z, "+1/+1"), 0);
}

} // namespace
