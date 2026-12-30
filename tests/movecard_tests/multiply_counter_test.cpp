/** @file multiply_counter_test.cpp
 *  @brief Tests for MultiplyCounter (doubling counters): the support check, targets, kinds, replacements and undo.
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

#include <QFile>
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
    {"doublespell", "Name:Test Doublespell\nManaCost:1 G\nTypes:Instant\n"
                    "A:SP$ MultiplyCounter | ValidTgts$ Permanent | Multiplier$ 2\n"},
    {"doubleplus", "Name:Test Doubleplus\nManaCost:1 G\nTypes:Instant\n"
                   "A:SP$ MultiplyCounter | ValidTgts$ Creature | CounterType$ P1P1\n"},
    {"tripler", "Name:Test Tripler\nManaCost:1 G\nTypes:Instant\n"
                "A:SP$ MultiplyCounter | ValidTgts$ Creature | Multiplier$ 3\n"},
    {"selfdoubler", "Name:Test Selfdoubler\nManaCost:2 G\nTypes:Creature Elf\nPT:2/2\n"
                    "A:AB$ MultiplyCounter | Cost$ 0 | Defined$ Self | CounterType$ P1P1\n"},
    {"doubler", "Name:Test Doubler\nManaCost:2 G\nTypes:Creature Elf\nPT:2/2\n"
                "R:Event$ AddCounter | ActiveZones$ Battlefield | ValidCard$ Creature.inZoneBattlefield | "
                "ValidCounterType$ P1P1 | ReplaceWith$ DoubleCounters | Description$ twice\n"
                "SVar:DoubleCounters:DB$ ReplaceCounter | ValidCounterType$ P1P1 | Amount$ X\n"
                "SVar:X:ReplaceCount$CounterNum/Twice\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"validdoubler",
     "Name:Test Valid Doubler\nManaCost:3 G\nTypes:Sorcery\n"
     "A:SP$ MultiplyCounter | Defined$ Valid Creature.YouCtrl | CounterType$ P1P1 | Multiplier$ 2\n"},
    {"artifact", "Name:Test Idol\nManaCost:2\nTypes:Artifact\n"},
    {"counterwatch",
     "Name:Test Counter Watch\nManaCost:2 G\nTypes:Enchantment\n"
     "T:Mode$ CounterAdded | ValidCard$ Creature.YouCtrl | CounterType$ P1P1 | TriggerZones$ Battlefield | "
     "Execute$ TrigGain\n"
     "SVar:TrigGain:DB$ GainLife | LifeAmount$ 1\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Doublespell", "Test Doubleplus", "Test Tripler", "Test Selfdoubler", "Test Doubler"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 40; ++i) {
        deck.addCard("Test Bear", "main");
    }
    deck.addCard("Test Valid Doubler", "main");
    deck.addCard("Test Idol", "main");
    deck.addCard("Test Counter Watch", "main");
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

class MultiplyCounterTest : public ::testing::Test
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
        keepAllOpeningHands(game);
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



TEST_F(MultiplyCounterTest, SupportCheck)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("SP$ MultiplyCounter | ValidTgts$ Permanent | Multiplier$ 2")), QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ MultiplyCounter | Defined$ Self | CounterType$ P1P1")), QStringList{});
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("DB$ MultiplyCounter | Defined$ You | Multiplier$ 2")).isEmpty());
    EXPECT_TRUE(checkAbilityLink(ScriptAbility::parse("DB$ MultiplyCounter | Defined$ Self | Multiplier$ X"))
                    .contains(QStringLiteral("expr:MultiplyCounter.Multiplier")));
    EXPECT_TRUE(checkAbilityLink(ScriptAbility::parse("DB$ MultiplyCounter | Defined$ Self | CounterType$ Any"))
                    .contains(QStringLiteral("counter:MultiplyCounter.type")));
}

TEST_F(MultiplyCounterTest, DefinedValidSelectorSupported)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ MultiplyCounter | Defined$ Valid Creature.YouCtrl | CounterType$ P1P1")),
              QStringList{});
}

TEST_F(MultiplyCounterTest, DoublesEveryKindAndUndoes)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    setCounter(players[1], bear, "+1/+1", 3);
    setCounter(players[1], bear, "charge", 2);
    Server_Card *spell = put(players[0], "Test Doublespell", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(countOf(bear, "+1/+1"), 6);
    EXPECT_EQ(countOf(bear, "charge"), 4);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(countOf(bear, "+1/+1"), 3);
    EXPECT_EQ(countOf(bear, "charge"), 2);
}

TEST_F(MultiplyCounterTest, CounterTypeLimitsTheKind)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    setCounter(players[1], bear, "+1/+1", 2);
    setCounter(players[1], bear, "charge", 2);
    Server_Card *spell = put(players[0], "Test Doubleplus", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(countOf(bear, "+1/+1"), 4);
    EXPECT_EQ(countOf(bear, "charge"), 2);
}

TEST_F(MultiplyCounterTest, MultiplierThreeTriples)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    setCounter(players[1], bear, "+1/+1", 2);
    Server_Card *spell = put(players[0], "Test Tripler", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(countOf(bear, "+1/+1"), 6);
}

TEST_F(MultiplyCounterTest, NoCountersDoesNothing)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Doublespell", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(countOf(bear, "+1/+1"), 0);
}

TEST_F(MultiplyCounterTest, DefinedSelfDoubles)
{
    startGame();
    Server_Card *elf = put(players[0], "Test Selfdoubler", ZoneNames::TABLE);
    setCounter(players[0], elf, "+1/+1", 4);
    Server_Card *token = activate(players[0], elf, 0);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], token, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(countOf(elf, "+1/+1"), 8);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(countOf(elf, "+1/+1"), 4);
}

TEST_F(MultiplyCounterTest, AddedCountersPassTheReplacementLayer)
{
    startGame();
    // Twice as many counters are put on: the 3 added become 6, so 3 -> 9.
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    put(players[1], "Test Doubler", ZoneNames::TABLE);
    setCounter(players[1], bear, "+1/+1", 3);
    Server_Card *spell = put(players[0], "Test Doubleplus", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(countOf(bear, "+1/+1"), 9);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(countOf(bear, "+1/+1"), 3);
}

TEST_F(MultiplyCounterTest, DefinedValidMultipliesOnlyControlledExistingCreaturesAndUndoes)
{
    startGame();
    Server_Card *bear1 = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *bear2 = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *phasedBear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *idol = put(players[0], "Test Idol", ZoneNames::TABLE);
    Server_Card *oppBear = put(players[1], "Test Bear", ZoneNames::TABLE);
    put(players[0], "Test Counter Watch", ZoneNames::TABLE);

    setCounter(players[0], bear1, "+1/+1", 3);
    setCounter(players[0], bear1, "charge", 2);
    setCounter(players[0], bear2, "+1/+1", 2);
    setCounter(players[0], phasedBear, "+1/+1", 4);
    setCounter(players[0], idol, "+1/+1", 2);
    setCounter(players[1], oppBear, "+1/+1", 5);
    phasedBear->setPhasedOut(true);

    Server_Card *spell = put(players[0], "Test Valid Doubler", ZoneNames::STACK);
    GameCommand resolveCmd;
    resolveCmd.MutableExtension(Command_ResolveCard::ext)->set_card_id(spell->getId());
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->processGameCommand(resolveCmd, rc, ges), Response::RespOk) << refusalOf(ges).toStdString();
    ges.sendToGame(game);

    auto countOfferedTriggers = [&]() {
        int offered = 0;
        for (Server_Card *card : players[0]->getZones().value(ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                offered += card->getOfferCount(); // G1a: identical offers share a token
            }
        }
        return offered;
    };

    EXPECT_EQ(countOf(bear1, "+1/+1"), 6);
    EXPECT_EQ(countOf(bear1, "charge"), 2);
    EXPECT_EQ(countOf(bear2, "+1/+1"), 4);
    EXPECT_EQ(countOf(phasedBear, "+1/+1"), 4); // phased-out permanent skipped
    EXPECT_EQ(countOf(idol, "+1/+1"), 2);       // non-creature artifact excluded
    EXPECT_EQ(countOf(oppBear, "+1/+1"), 5);    // opponent's creature excluded
    EXPECT_EQ(countOfferedTriggers(), 5);

    GameCommand undoCmd;
    undoCmd.MutableExtension(Command_UndoResolve::ext);
    GameEventStorage undoGes;
    ASSERT_EQ(players[0]->processGameCommand(undoCmd, rc, undoGes), Response::RespOk);
    undoGes.sendToGame(game);
    EXPECT_EQ(countOfferedTriggers(), 0);
    EXPECT_EQ(countOf(bear1, "+1/+1"), 3);
    EXPECT_EQ(countOf(bear1, "charge"), 2);
    EXPECT_EQ(countOf(bear2, "+1/+1"), 2);
    EXPECT_EQ(countOf(phasedBear, "+1/+1"), 4);
    EXPECT_EQ(countOf(idol, "+1/+1"), 2);
    EXPECT_EQ(countOf(oppBear, "+1/+1"), 5);
}

} // namespace
