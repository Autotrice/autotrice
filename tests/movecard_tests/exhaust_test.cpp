/** @file exhaust_test.cpp
 *  @brief EXHAUST (CR 702.177): `Exhaust$ True` lets each object activate that ability once. Scripts are made-up cards
 *         in Forge syntax.
 *  @ingroup Tests
 */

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
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_create_token.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/event_set_counter.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_card_support.pb.h>
#include <libcockatrice/protocol/pb/response_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/response_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_card.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/mana_ability.h>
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
    bool hasLibrary = true;
    const rules::CardScriptLibrary *getCardScriptLibrary() const override
    {
        return hasLibrary ? &library : nullptr;
    }
};

const char *kScripts[][2] = {
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"looter", "Name:Test Pathfinder\nManaCost:2 G\nTypes:Creature Test\nPT:2/4\n"
               "A:AB$ Draw | Cost$ G T | NumCards$ 3 | Exhaust$ True\n"
               "A:AB$ DealDamage | Cost$ R T | Defined$ Player.Opponent | NumDmg$ 3 | Exhaust$ True\n"
               "A:AB$ GainLife | Cost$ 1 | LifeAmount$ 1\n"
               "A:AB$ GainLife | Cost$ 1 | LifeAmount$ 1 | Exhaust$ Maybe\n"},
    {"battery", "Name:Test Battery\nManaCost:2\nTypes:Artifact\n"
                "A:AB$ Mana | Cost$ T | Produced$ G | Amount$ 3 | Exhaust$ True\n"},
    {"cheerleader", "Name:Test Cheerleader\nManaCost:1 W\nTypes:Creature Test\nPT:1/1\n"
                    "T:Mode$ AbilityCast | ValidActivatingPlayer$ You | ValidSA$ Activated.Exhaust | "
                    "TriggerZones$ Battlefield | Execute$ TrigLife\n"
                    "SVar:TrigLife:DB$ GainLife | LifeAmount$ 2\n"},
    {"returner", "Name:Test Returner\nManaCost:2 G\nTypes:Creature Test\nPT:3/2\n"
                 "T:Mode$ AbilityCast | ValidActivatingPlayer$ You | ValidSA$ Activated.Exhaust | "
                 "TriggerZones$ Graveyard | Execute$ TrigReturn\n"
                 "SVar:TrigReturn:DB$ ChangeZone | Origin$ Graveyard | Destination$ Battlefield\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Pathfinder", "Test Battery", "Test Cheerleader", "Test Returner"}) {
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

class ActivateTest : public ActivateAbilityTest
{
protected:
    /// Puts the seer on the battlefield and returns it.
    Server_Card *seer()
    {
        return put(players[0], QStringLiteral("Test Seer"));
    }

    Response::ResponseCode
    activate(Server_Card *card, int index, GameEventStorage &ges, bool payCost = false, Server_Player *who = nullptr)
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        cmd.set_ability_index(index);
        cmd.set_pay_cost(payCost);
        ResponseContainer rc(0);
        return (who ? who : players[0])->cmdActivateAbility(cmd, rc, ges);
    }

    Response::ResponseCode resolve(Server_Card *token, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(token->getId());
        ResponseContainer rc(0);
        return players[0]->cmdResolveCard(cmd, rc, ges);
    }

    static int life(Server_Player *player)
    {
        return player->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount();
    }

    Server_Card *stackTop()
    {
        const QList<Server_Card *> cards = zone(players[0], ZoneNames::STACK)->getCards();
        return cards.isEmpty() ? nullptr : cards.last();
    }
};

class ExhaustTest : public ActivateTest
{
protected:
    Server_Card *pathfinder()
    {
        return put(players[0], QStringLiteral("Test Pathfinder"));
    }

    Response::ResponseCode tryActivate(Server_Card *card, int index)
    {
        GameEventStorage ges;
        return activate(card, index, ges);
    }

    void finish(Server_Card *token)
    {
        GameEventStorage ges;
        ASSERT_EQ(resolve(token, ges), Response::RespOk);
    }

    void move(Server_Card *card, const char *from, const char *to)
    {
        CardToMove what;
        what.set_card_id(card->getId());
        GameEventStorage ges;
        ASSERT_EQ(players[0]->moveCard(ges, zone(players[0], from), {&what}, zone(players[0], to), 0, 0),
                  Response::RespOk);
    }
};

TEST_F(ExhaustTest, SupportReadsExhaust)
{
    startGame();
    Response_CardSupport info;
    ASSERT_TRUE(serverrules::describeCardSupport(&server.library, QStringLiteral("Test Pathfinder"), QString(), info));
    ASSERT_EQ(info.abilities_size(), 4);
    EXPECT_TRUE(info.abilities(0).automated());
    EXPECT_TRUE(info.abilities(1).automated());
    EXPECT_FALSE(info.abilities(3).automated()); // a value that is not True stays manual
}

TEST_F(ExhaustTest, EachExhaustAbilityActivatesOncePerObjectNotPerTurn)
{
    startGame();
    Server_Card *card = pathfinder();
    ASSERT_EQ(tryActivate(card, 0), Response::RespOk);
    finish(stackTop());
    EXPECT_NE(tryActivate(card, 0), Response::RespOk);
    ASSERT_EQ(tryActivate(card, 1), Response::RespOk); // the other one has its own use
    finish(stackTop());
    EXPECT_NE(tryActivate(card, 1), Response::RespOk);
    EXPECT_EQ(tryActivate(card, 2), Response::RespOk); // no Exhaust$: unlimited
    finish(stackTop());
    card->resetOnEnterBattlefield(); // clears the per-turn counts only
    EXPECT_NE(tryActivate(card, 0), Response::RespOk);
}

TEST_F(ExhaustTest, ANewObjectMayActivateAgain)
{
    startGame();
    Server_Card *card = pathfinder();
    ASSERT_EQ(tryActivate(card, 0), Response::RespOk);
    finish(stackTop());
    move(card, ZoneNames::TABLE, ZoneNames::HAND);
    EXPECT_EQ(tryActivate(pathfinder(), 0), Response::RespOk);
}

TEST_F(ExhaustTest, TakingTheAbilityBackGivesTheUseBack)
{
    startGame();
    Server_Card *card = pathfinder();
    ASSERT_EQ(tryActivate(card, 0), Response::RespOk);
    move(stackTop(), ZoneNames::STACK, ZoneNames::GRAVE);
    EXPECT_EQ(tryActivate(card, 0), Response::RespOk);
}

TEST_F(ExhaustTest, RemovalWhileSomethingElseResolvesIsACounterAndKeepsTheUseSpent)
{
    startGame();
    Server_Card *card = pathfinder();
    ASSERT_EQ(tryActivate(card, 0), Response::RespOk);
    Server_Card *countered = stackTop();
    ASSERT_EQ(tryActivate(card, 2), Response::RespOk);
    stackTop()->setResolving(true);
    move(countered, ZoneNames::STACK, ZoneNames::GRAVE);
    EXPECT_NE(tryActivate(card, 0), Response::RespOk);
}

TEST_F(ExhaustTest, UndoingAResolveKeepsTheUseSpent)
{
    startGame();
    Server_Card *card = pathfinder();
    ASSERT_EQ(tryActivate(card, 0), Response::RespOk);
    finish(stackTop());
    Command_UndoResolve undo;
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdUndoResolve(undo, rc, ges), Response::RespOk);
    EXPECT_NE(tryActivate(card, 0), Response::RespOk);
    // The token is back on the stack; taking it back now gives the use back.
    move(stackTop(), ZoneNames::STACK, ZoneNames::GRAVE);
    EXPECT_EQ(tryActivate(card, 0), Response::RespOk);
}

TEST_F(ExhaustTest, AnExhaustManaAbilityTapsOncePerObject)
{
    startGame();
    Server_Card *battery = put(players[0], QStringLiteral("Test Battery"));
    GameEventStorage ges;
    ASSERT_EQ(tap(players[0], battery, ges).code, Response::RespOk);
    EXPECT_EQ(totalPool(players[0]), 3);
    battery->setTapped(false);
    EXPECT_NE(tap(players[0], battery, ges).code, Response::RespOk);
    EXPECT_EQ(totalPool(players[0]), 3);
    EXPECT_FALSE(battery->getTapped());
    // A new object may use it again.
    move(battery, ZoneNames::TABLE, ZoneNames::HAND);
    battery = put(players[0], QStringLiteral("Test Battery"));
    EXPECT_EQ(tap(players[0], battery, ges).code, Response::RespOk);
}

TEST_F(ExhaustTest, UndoingAnExhaustManaAbilityGivesTheUseBack)
{
    startGame();
    Server_Card *battery = put(players[0], QStringLiteral("Test Battery"));
    GameEventStorage ges;
    ASSERT_EQ(tap(players[0], battery, ges).code, Response::RespOk);
    ASSERT_EQ(undoMana(players[0], ges), Response::RespOk);
    EXPECT_EQ(totalPool(players[0]), 0);
    EXPECT_EQ(tap(players[0], battery, ges).code, Response::RespOk);
    EXPECT_EQ(totalPool(players[0]), 3);
}

class ExhaustTriggerTest : public ExhaustTest
{
protected:
    /// Sends @p inner as a client would, so the command's trigger offers are made.
    template <typename Id, typename Command> Response::ResponseCode send(const Id &id, const Command &inner)
    {
        GameCommand wrapped;
        wrapped.MutableExtension(id)->CopyFrom(inner);
        ResponseContainer rc(0);
        GameEventStorage ges;
        return players[0]->processGameCommand(wrapped, rc, ges);
    }

    Response::ResponseCode command(Server_Card *card, int index)
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(card->getId());
        cmd.set_ability_index(index);
        return send(Command_ActivateAbility::ext, cmd);
    }

    qsizetype stackSize(int player = 0)
    {
        return zone(players[player], ZoneNames::STACK)->getCards().size();
    }
};

TEST_F(ExhaustTriggerTest, ActivatingAnExhaustAbilityOffersTheTriggerAboveIt)
{
    startGame();
    Server_Card *card = pathfinder();
    put(players[0], QStringLiteral("Test Cheerleader"));
    ASSERT_EQ(command(card, 0), Response::RespOk);
    ASSERT_EQ(stackSize(), 2);
    const int before = life(players[0]);
    finish(stackTop());
    EXPECT_EQ(life(players[0]), before + 2);
}

TEST_F(ExhaustTriggerTest, AnOrdinaryAbilityOffersNothing)
{
    startGame();
    Server_Card *card = pathfinder();
    put(players[0], QStringLiteral("Test Cheerleader"));
    ASSERT_EQ(command(card, 2), Response::RespOk);
    EXPECT_EQ(stackSize(), 1);
}

TEST_F(ExhaustTriggerTest, AnotherPlayersActivationOffersNothing)
{
    startGame();
    Server_Card *card = pathfinder();
    put(players[1], QStringLiteral("Test Cheerleader"));
    ASSERT_EQ(command(card, 0), Response::RespOk);
    EXPECT_EQ(stackSize(0), 1);
    EXPECT_EQ(stackSize(1), 0);
}

TEST_F(ExhaustTriggerTest, AGraveyardWatcherReturnsItself)
{
    startGame();
    Server_Card *card = pathfinder();
    Server_Card *returner = put(players[0], QStringLiteral("Test Returner"));
    move(returner, ZoneNames::TABLE, ZoneNames::GRAVE);
    ASSERT_EQ(command(card, 0), Response::RespOk);
    ASSERT_EQ(stackSize(), 2);
    finish(stackTop());
    EXPECT_TRUE(zone(players[0], ZoneNames::GRAVE)->getCards().isEmpty());
}

TEST_F(ExhaustTriggerTest, AnExhaustManaAbilityTriggersAndUndoWithdrawsTheOffer)
{
    startGame();
    Server_Card *battery = put(players[0], QStringLiteral("Test Battery"));
    put(players[0], QStringLiteral("Test Cheerleader"));
    Command_TapForMana tapCommand;
    tapCommand.set_card_id(battery->getId());
    ASSERT_EQ(send(Command_TapForMana::ext, tapCommand), Response::RespOk);
    ASSERT_EQ(stackSize(), 1);
    ASSERT_EQ(send(Command_UndoMana::ext, Command_UndoMana()), Response::RespOk);
    EXPECT_EQ(stackSize(), 0);
}

} // namespace
