/** @file stack_order_test.cpp
 *  @brief Tests for Command_ResolveCard: the server running a spell's Forge script
 *         (docs/forge-rules.md, steps 3 and 5). Scripts are made-up cards in Forge syntax.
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

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
#include <libcockatrice/protocol/pb/command_concede.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_create_token.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_delete_arrow.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_game_state_changed.pb.h>
#include <libcockatrice/protocol/pb/event_move_card.pb.h>
#include <libcockatrice/protocol/pb/event_resolve_history_changed.pb.h>
#include <libcockatrice/protocol/pb/event_stack_changed.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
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

/// A server with a card script library, as Servatrice has when game/forge_cardsfolder is set.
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
    {"insight", "Name:Test Insight\nManaCost:2 U\nTypes:Sorcery\nA:SP$ Draw | NumCards$ 2\n"},
    {"bargain", "Name:Test Bargain\nManaCost:1 B\nTypes:Sorcery\n"
                "A:SP$ GainLife | LifeAmount$ 3 | SubAbility$ DBDrain\n"
                "SVar:DBDrain:DB$ LoseLife | Defined$ Player.Opponent | LifeAmount$ 2\n"},
    {"purge", "Name:Test Purge\nManaCost:2 W W\nTypes:Sorcery\nA:SP$ DestroyAll | ValidCards$ Creature\n"},
    {"bolt", "Name:Test Bolt\nManaCost:R\nTypes:Instant\nA:SP$ DealDamage | ValidTgts$ Any | NumDmg$ 3\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"golem", "Name:Test Golem\nManaCost:4\nTypes:Artifact Creature Golem\nPT:3/3\nK:Indestructible\n"},
    {"sword", "Name:Test Sword\nManaCost:2\nTypes:Artifact Equipment\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"smite", "Name:Test Smite\nManaCost:1 B\nTypes:Instant\nA:SP$ Destroy | ValidTgts$ Creature\n"},
    {"banish", "Name:Test Banish\nManaCost:1 W\nTypes:Instant\n"
               "A:SP$ ChangeZone | Origin$ Battlefield | Destination$ Exile | ValidTgts$ Creature.OppCtrl\n"},
    {"recall", "Name:Test Recall\nManaCost:U\nTypes:Instant\n"
               "A:SP$ ChangeZone | Origin$ Battlefield | Destination$ Hand | ValidTgts$ Permanent\n"},
    {"bury", "Name:Test Bury\nManaCost:2 U\nTypes:Instant\n"
             "A:SP$ ChangeZone | Origin$ Battlefield | Destination$ Library | LibraryPosition$ -1 | "
             "ValidTgts$ Creature\n"},
    {"tuck", "Name:Test Tuck\nManaCost:2 U\nTypes:Instant\n"
             "A:SP$ ChangeZone | Origin$ Battlefield | Destination$ Library | ValidTgts$ Creature\n"},
    {"jab", "Name:Test Jab\nManaCost:R\nTypes:Instant\nA:SP$ DealDamage | ValidTgts$ Opponent | NumDmg$ 2\n"},
    {"wardbear", "Name:Test Ward Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\nK:Hexproof\n"},
    {"mantle",
     "Name:Test Mantle\nManaCost:2 W\nTypes:Enchantment\n"
     "R:Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ Player | Prevent$ True | PlayerTurn$ False\n"},
    {"maybe", "Name:Test Maybe\nManaCost:B\nTypes:Instant\n"
              "A:SP$ Destroy | ValidTgts$ Creature | TargetMin$ 0 | TargetMax$ 1\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Insight", "Test Bargain", "Test Purge", "Test Bolt", "Test Bear", "Test Bear",
                             "Test Golem", "Test Sword", "Mystery Card", "Test Smite", "Test Banish", "Test Recall",
                             "Test Bury", "Test Tuck", "Test Jab", "Test Ward Bear", "Test Mantle", "Test Maybe"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class StackOrderTest : public ::testing::Test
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

    void startGame(bool automate = true)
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

    static int count(Server_Player *player, const char *zoneName, const QString &cardName = {})
    {
        int n = 0;
        for (const Server_Card *card : zone(player, zoneName)->getCards()) {
            n += cardName.isEmpty() || card->getName() == cardName ? 1 : 0;
        }
        return n;
    }

    /// Moves the first card called @p name from wherever it is in hand or library to @p to.
    static Server_Card *put(Server_Player *player, const QString &name, const char *to)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                Server_Card *card = cards[i];
                if (card->getName() == name) {
                    // Leaving a hidden zone gives the card a new id, so find it by what's new.
                    const QList<Server_Card *> before = zone(player, to)->getCards();
                    CardToMove move;
                    // A hidden zone (the library) addresses cards by position.
                    move.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? i : card->getId());
                    GameEventStorage ges;
                    EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, to), 0, 0),
                              Response::RespOk);
                    for (Server_Card *moved : zone(player, to)->getCards()) {
                        if (!before.contains(moved)) {
                            return moved;
                        }
                    }
                    ADD_FAILURE() << name.toStdString() << " did not arrive";
                    return nullptr;
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static int life(Server_Player *player)
    {
        return player->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount();
    }

    /// @p player draws an arrow from @p spell on a stack to @p target, a card or a player.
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

    /// Moves @p card from @p from's battlefield to @p to's, which leaves "Owner: <from>" in its annotation.
    static void steal(Server_Player *from, Server_Card *card, Server_Player *to)
    {
        CardToMove move;
        move.set_card_id(card->getId());
        GameEventStorage ges;
        ASSERT_EQ(from->moveCard(ges, zone(from, ZoneNames::TABLE), {&move}, zone(to, ZoneNames::TABLE), 0, 0),
                  Response::RespOk);
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        ResponseContainer rc(0);
        resolveFromUnder(player, cmd.card_id(), ges);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        return player->cmdUndoResolve(cmd, rc, ges);
    }
};

// Test names for cards: "Test Insight" (draws 2, resolvable), "Test Bear", "Test Golem", "Test Sword".

static QList<std::pair<int, int>> orderOf(const Server_Game *game)
{
    QList<std::pair<int, int>> result;
    for (const StackRef &ref : game->getStackOrder()) {
        result.append({ref.playerId, ref.cardId});
    }
    return result;
}

static std::pair<int, int> ref(const Server_Player *player, const Server_Card *card)
{
    return {player->getPlayerId(), card->getId()};
}

static const Event_StackChanged *stackChangedIn(const GameEventStorage &ges)
{
    const Event_StackChanged *found = nullptr;
    static Event_StackChanged copy;
    for (const auto *item : ges.getGameEventList()) {
        if (item->getGameEvent().HasExtension(Event_StackChanged::ext)) {
            copy = item->getGameEvent().GetExtension(Event_StackChanged::ext);
            found = &copy;
        }
    }
    return found;
}

TEST_F(StackOrderTest, OrderInterleavesPlayersByArrival)
{
    startGame();
    EXPECT_TRUE(game->getStackOrder().isEmpty());
    Server_Card *a = put(players[0], "Test Insight", ZoneNames::STACK);
    Server_Card *b = put(players[1], "Test Bear", ZoneNames::STACK);
    Server_Card *c = put(players[0], "Test Golem", ZoneNames::STACK);
    Server_Card *d = put(players[2], "Test Sword", ZoneNames::STACK);
    const QList<std::pair<int, int>> expected = {ref(players[0], a), ref(players[1], b), ref(players[0], c),
                                                 ref(players[2], d)};
    EXPECT_EQ(orderOf(game), expected);
}

TEST_F(StackOrderTest, LeavingTheStackRemovesTheEntry)
{
    startGame();
    Server_Card *a = put(players[0], "Test Insight", ZoneNames::STACK);
    Server_Card *b = put(players[1], "Test Bear", ZoneNames::STACK);
    CardToMove move;
    move.set_card_id(a->getId());
    GameEventStorage ges;
    ASSERT_EQ(players[0]->moveCard(ges, zone(players[0], ZoneNames::STACK), {&move}, zone(players[0], ZoneNames::GRAVE),
                                   0, 0),
              Response::RespOk);
    const QList<std::pair<int, int>> expected = {ref(players[1], b)};
    EXPECT_EQ(orderOf(game), expected);
}

TEST_F(StackOrderTest, FlushEmitsOneFullListEventThenNothing)
{
    startGame();
    Server_Card *a = put(players[0], "Test Insight", ZoneNames::STACK);
    Server_Card *b = put(players[1], "Test Bear", ZoneNames::STACK);
    GameEventStorage ges;
    game->flushRulesState(ges);
    const Event_StackChanged *event = stackChangedIn(ges);
    ASSERT_NE(event, nullptr);
    ASSERT_EQ(event->stack_order_size(), 2);
    EXPECT_EQ(event->stack_order(0).player_id(), players[0]->getPlayerId());
    EXPECT_EQ(event->stack_order(0).card_id(), a->getId());
    EXPECT_EQ(event->stack_order(1).player_id(), players[1]->getPlayerId());
    EXPECT_EQ(event->stack_order(1).card_id(), b->getId());

    GameEventStorage again;
    game->flushRulesState(again);
    EXPECT_EQ(stackChangedIn(again), nullptr);
}

TEST_F(StackOrderTest, CommandProcessingFlushesAfterTheCommandsOwnEvents)
{
    startGame();
    Server_Card *a = put(players[0], "Test Insight", ZoneNames::HAND);
    // Put it on the stack through the command path.
    GameCommand gc;
    Command_MoveCard *cmd = gc.MutableExtension(Command_MoveCard::ext);
    cmd->set_start_player_id(players[0]->getPlayerId());
    cmd->set_start_zone(ZoneNames::HAND);
    cmd->set_target_player_id(players[0]->getPlayerId());
    cmd->set_target_zone(ZoneNames::STACK);
    cmd->set_x(0);
    cmd->set_y(0);
    cmd->mutable_cards_to_move()->add_card()->set_card_id(a->getId());
    ResponseContainer rc(0);
    GameEventStorage ges;
    resolveFromUnder(players[0], gc, ges);
    ASSERT_EQ(players[0]->processGameCommand(gc, rc, ges), Response::RespOk);
    const Event_StackChanged *event = stackChangedIn(ges);
    ASSERT_NE(event, nullptr);
    EXPECT_EQ(event->stack_order_size(), 1);
    // The stack event comes after the command's own events. #2310 publishes the command's undo history entry once
    // its undo scope finishes, so only Event_ResolveHistoryChanged may follow it.
    const auto &events = ges.getGameEventList();
    int stackAt = -1;
    for (int i = 0; i < events.size(); ++i) {
        if (events.at(i)->getGameEvent().HasExtension(Event_StackChanged::ext)) {
            stackAt = i;
        }
    }
    ASSERT_GE(stackAt, 1);
    EXPECT_TRUE(events.at(stackAt - 1)->getGameEvent().HasExtension(Event_MoveCard::ext));
    for (int i = stackAt + 1; i < events.size(); ++i) {
        EXPECT_TRUE(events.at(i)->getGameEvent().HasExtension(Event_ResolveHistoryChanged::ext)) << i;
    }
}

TEST_F(StackOrderTest, ReorderingInsideOneZoneKeepsTheGlobalSlot)
{
    startGame();
    Server_Card *a = put(players[0], "Test Insight", ZoneNames::STACK);
    Server_Card *b = put(players[1], "Test Bear", ZoneNames::STACK);
    Server_Card *c = put(players[0], "Test Golem", ZoneNames::STACK);
    const QList<std::pair<int, int>> before = {ref(players[0], a), ref(players[1], b), ref(players[0], c)};
    ASSERT_EQ(orderOf(game), before);

    CardToMove move;
    move.set_card_id(a->getId());
    GameEventStorage ges;
    ASSERT_EQ(players[0]->moveCard(ges, zone(players[0], ZoneNames::STACK), {&move}, zone(players[0], ZoneNames::STACK),
                                   1, 0),
              Response::RespOk);
    // Never jumps to the top: the moved card keeps its place among the other players' cards.
    EXPECT_EQ(game->globalStackIndexOf(players[0]->getPlayerId(), a->getId()), 0);
    EXPECT_EQ(game->getStackOrder().size(), 3);
}

TEST_F(StackOrderTest, ConcedingClearsThatPlayersEntries)
{
    startGame();
    Server_Card *a = put(players[0], "Test Insight", ZoneNames::STACK);
    put(players[1], "Test Bear", ZoneNames::STACK);
    put(players[1], "Test Golem", ZoneNames::STACK);
    GameEventStorage ges;
    ResponseContainer rc(0);
    ASSERT_EQ(players[1]->cmdConcede(Command_Concede(), rc, ges), Response::RespOk);
    const QList<std::pair<int, int>> expected = {ref(players[0], a)};
    EXPECT_EQ(orderOf(game), expected);
}

} // namespace

TEST_F(StackOrderTest, StateEventsCarryTheOrder)
{
    startGame();
    Server_Card *a = put(players[0], "Test Insight", ZoneNames::STACK);
    Server_Card *b = put(players[2], "Test Sword", ZoneNames::STACK);
    const Event_GameStateChanged event = game->createGameStateChangedEvent(players[1], false, false);
    ASSERT_EQ(event.stack_order_size(), 2);
    EXPECT_EQ(event.stack_order(0).player_id(), players[0]->getPlayerId());
    EXPECT_EQ(event.stack_order(0).card_id(), a->getId());
    EXPECT_EQ(event.stack_order(1).player_id(), players[2]->getPlayerId());
    EXPECT_EQ(event.stack_order(1).card_id(), b->getId());
}

namespace
{

TEST_F(StackOrderTest, UndoRestoresTheSpellToItsGlobalSlot)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Insight", ZoneNames::STACK);
    Server_Card *other = put(players[1], "Test Bear", ZoneNames::STACK);
    Server_Card *top = put(players[2], "Test Sword", ZoneNames::STACK);
    const int spellId = spell->getId();
    const int otherId = other->getId();
    const int topId = top->getId();
    ASSERT_EQ(game->globalStackIndexOf(players[0]->getPlayerId(), spellId), 0);

    GameEventStorage resolveGes;
    ASSERT_EQ(resolve(players[0], spell, resolveGes), Response::RespOk);
    EXPECT_EQ(game->globalStackIndexOf(players[0]->getPlayerId(), spellId), -1);
    EXPECT_EQ(game->getStackOrder().size(), 2);

    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    // Back at the bottom, not on top: the other players' cards are still above it.
    EXPECT_EQ(game->globalStackIndexOf(players[0]->getPlayerId(), spellId), 0);
    EXPECT_EQ(game->globalStackIndexOf(players[1]->getPlayerId(), otherId), 1);
    EXPECT_EQ(game->globalStackIndexOf(players[2]->getPlayerId(), topId), 2);
}

} // namespace
