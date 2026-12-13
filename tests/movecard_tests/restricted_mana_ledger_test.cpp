/** @file restricted_mana_ledger_test.cpp
 *  @brief F4-S3: mana in the pool remembers its restriction (the ledger). A payment that breaks it is still paid, with
 *         a warning. Undo restores the pool and the ledger as one unit; hand edits of a pool counter keep the ledger
 *         in step (free mana goes first). Scripts are made-up cards in Forge syntax.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_mana.h"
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
#include <libcockatrice/protocol/pb/command_del_counter.pb.h>
#include <libcockatrice/protocol/pb/command_inc_counter.pb.h>
#include <libcockatrice/protocol/pb/command_set_counter.pb.h>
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
    {"bear", "Name:Test Bear\nManaCost:G\nTypes:Creature Bear\nPT:1/1\nK:Flash\n"},
    {"bolt", "Name:Test Bolt\nManaCost:G\nTypes:Instant\nA:SP$ DealDamage | Cost$ G | NumDmg$ 1\n"},
    {"cache", "Name:Test Cache\nManaCost:2\nTypes:Artifact\n"
              "A:AB$ Mana | Cost$ T | Produced$ G | RestrictValid$ Spell.Creature\n"},
    {"vault", "Name:Test Vault\nManaCost:2\nTypes:Artifact\n"
              "A:AB$ Mana | Cost$ T | Produced$ G | RestrictValid$ Spell.Instant\n"},
    {"engine", "Name:Test Engine\nManaCost:2\nTypes:Artifact\n"
               "A:AB$ Mana | Cost$ T | Produced$ G | RestrictValid$ Activated\n"},
    {"odd", "Name:Test Odd\nManaCost:2\nTypes:Artifact\n"
            "A:AB$ Mana | Cost$ T | Produced$ G | RestrictValid$ Spell.Creature+Mystery\n"},
    {"pump", "Name:Test Pump\nManaCost:2\nTypes:Artifact\nA:AB$ GainLife | Cost$ 1 | LifeAmount$ 1\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Bear", "Test Bolt", "Test Cache", "Test Vault", "Test Engine", "Test Odd",
                             "Test Pump"}) {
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

class LedgerTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[4];
    QuietUserInterface *uis[4] = {};
    Server_Game *game = nullptr;
    Server_Player *players[4] = {};
    int seats = 2;

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        for (int i = 0; i < 4; ++i) {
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

    void startGame(int count = 2)
    {
        seats = count;
        GameConfig config{.creatorInfo = users[0],
                          .gameId = 1,
                          .description = QString(),
                          .password = QString(),
                          .maxPlayers = count,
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
        for (int i = 0; i < count; ++i) {
            game->addPlayer(uis[i], rc, GameRoleInfo{}, false);
        }
        const auto all = game->getPlayers();
        for (int i = 0; i < count; ++i) {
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

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from hand or library to @p to and returns it.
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

    static int gId(Server_Player *player)
    {
        return ManaTapper::counterIdFor(player, QLatin1Char('G'));
    }
    /// Green mana in the pool counter.
    static int green(Server_Player *player)
    {
        return player->getCounters().value(gId(player))->getCount();
    }
    /// Green mana the ledger holds as restricted.
    static int lotted(Server_Player *player)
    {
        return player->restrictedMana().total(rules::ManaPool::indexOf(QLatin1Char('G')));
    }

    static Response::ResponseCode tapFor(Server_Player *player, const Server_Card *card)
    {
        Command_TapForMana cmd;
        cmd.set_card_id(card->getId());
        cmd.set_ability_index(0);
        cmd.add_choice("G");
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdTapForMana(cmd, rc, ges);
    }

    static Response::ResponseCode undoMana(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoMana cmd;
        ResponseContainer rc(0);
        return player->cmdUndoMana(cmd, rc, ges);
    }

    static void handSet(Server_Player *player, int value)
    {
        Command_SetCounter cmd;
        cmd.set_counter_id(gId(player));
        cmd.set_value(value);
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(player->cmdSetCounter(cmd, rc, ges), Response::RespOk);
    }

    static void handInc(Server_Player *player, int delta)
    {
        Command_IncCounter cmd;
        cmd.set_counter_id(gId(player));
        cmd.set_delta(delta);
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(player->cmdIncCounter(cmd, rc, ges), Response::RespOk);
    }

    struct Paid
    {
        Response::ResponseCode code = Response::RespOk;
        Response_PayCost response;
    };

    /// Command_PayCost for @p spell; @p greenPayment >= 0 sends an explicit payment of that much G.
    static Paid pay(Server_Player *player,
                    const Server_Card *spell,
                    GameEventStorage &ges,
                    bool preview = false,
                    int greenPayment = -1)
    {
        Command_PayCost cmd;
        cmd.set_card_id(spell->getId());
        cmd.set_preview(preview);
        if (greenPayment >= 0) {
            cmd.mutable_payment()->set_g(greenPayment);
        }
        ResponseContainer rc(0);
        Paid result;
        result.code = player->cmdPayCost(cmd, rc, ges);
        if (auto *re = dynamic_cast<Response_PayCost *>(rc.getResponseExtension())) {
            result.response = *re;
        }
        return result;
    }

    static bool hasIssue(const Paid &paid, const QString &part)
    {
        for (const std::string &issue : paid.response.issues()) {
            if (QString::fromStdString(issue).contains(part)) {
                return true;
            }
        }
        return false;
    }

    /// Floats one G as a lot (the cache) or as free mana (a Forest).
    void floatCache(const QString &name = QStringLiteral("Test Cache"))
    {
        ASSERT_EQ(tapFor(players[0], put(players[0], name)), Response::RespOk);
    }
    void floatFree()
    {
        ASSERT_EQ(tapFor(players[0], put(players[0], QStringLiteral("Forest"))), Response::RespOk);
    }
};

} // namespace

TEST_F(LedgerTest, RestrictedManaFloatsAndPaysAnAllowedSpellSilently)
{
    startGame();
    floatCache();
    EXPECT_EQ(green(players[0]), 1);
    EXPECT_EQ(lotted(players[0]), 1);
    Server_Card *bear = put(players[0], QStringLiteral("Test Bear"), ZoneNames::STACK);
    GameEventStorage ges;
    const Paid paid = pay(players[0], bear, ges);
    EXPECT_TRUE(paid.response.paid());
    EXPECT_FALSE(hasIssue(paid, QStringLiteral("pays only")));
    EXPECT_EQ(green(players[0]), 0);
    EXPECT_EQ(lotted(players[0]), 0);
}

TEST_F(LedgerTest, ExplicitMismatchIsPaidWithAWarning)
{
    startGame();
    floatCache();
    Server_Card *bolt = put(players[0], QStringLiteral("Test Bolt"), ZoneNames::STACK);
    GameEventStorage autoGes;
    const Paid refusedAuto = pay(players[0], bolt, autoGes);
    EXPECT_FALSE(refusedAuto.response.paid()) << "restricted mana is never auto-paid for a spell it forbids";
    EXPECT_EQ(green(players[0]), 1);
    EXPECT_EQ(lotted(players[0]), 1);
    GameEventStorage ges;
    const Paid paid = pay(players[0], bolt, ges, false, 1);
    EXPECT_EQ(paid.code, Response::RespOk);
    EXPECT_TRUE(paid.response.paid());
    EXPECT_TRUE(hasIssue(paid, QStringLiteral("creature spells")));
    EXPECT_EQ(green(players[0]), 0);
    EXPECT_EQ(lotted(players[0]), 0);
}

TEST_F(LedgerTest, UndoOfPaymentRestoresPoolAndLedger)
{
    startGame();
    floatCache();
    Server_Card *bolt = put(players[0], QStringLiteral("Test Bolt"), ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_TRUE(pay(players[0], bolt, ges, false, 1).response.paid());
    ASSERT_EQ(lotted(players[0]), 0);
    GameEventStorage undo;
    EXPECT_EQ(undoMana(players[0], undo), Response::RespOk);
    EXPECT_EQ(green(players[0]), 1);
    EXPECT_EQ(lotted(players[0]), 1);
    // The restored mana is still creature-only: an instant still can't auto-pay with it.
    GameEventStorage again;
    EXPECT_FALSE(pay(players[0], bolt, again).response.paid());
}

TEST_F(LedgerTest, UndoOfPaymentThatTappedItsSourceRemovesTheLotAndUntaps)
{
    startGame();
    Server_Card *cache = put(players[0], QStringLiteral("Test Cache"));
    Server_Card *bear = put(players[0], QStringLiteral("Test Bear"), ZoneNames::STACK);
    Command_PayCost cmd;
    cmd.set_card_id(bear->getId());
    auto *source = cmd.add_sources();
    source->set_card_id(cache->getId());
    source->add_choice("G");
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdPayCost(cmd, rc, ges), Response::RespOk);
    EXPECT_TRUE(cache->getTapped());
    EXPECT_EQ(lotted(players[0]), 0);
    GameEventStorage undo;
    EXPECT_EQ(undoMana(players[0], undo), Response::RespOk);
    EXPECT_FALSE(cache->getTapped());
    EXPECT_EQ(green(players[0]), 0);
    EXPECT_EQ(lotted(players[0]), 0);
}

TEST_F(LedgerTest, UndoOfProductionRemovesItsLot)
{
    startGame();
    floatCache();
    GameEventStorage undo;
    EXPECT_EQ(undoMana(players[0], undo), Response::RespOk);
    EXPECT_EQ(green(players[0]), 0);
    EXPECT_EQ(lotted(players[0]), 0);
}

TEST_F(LedgerTest, UndoOfProductionIsRefusedWhenItsLotIsGone)
{
    startGame();
    floatCache();
    handSet(players[0], 0); // drops the lot
    handSet(players[0], 1); // one free G
    ASSERT_EQ(lotted(players[0]), 0);
    GameEventStorage undo;
    EXPECT_EQ(undoMana(players[0], undo), Response::RespContextError);
    EXPECT_EQ(green(players[0]), 1) << "someone's free mana is not taken instead";
}

TEST_F(LedgerTest, LoweringByHandTakesFreeManaFirst)
{
    startGame();
    floatFree();
    floatCache();
    ASSERT_EQ(green(players[0]), 2);
    handInc(players[0], -1);
    EXPECT_EQ(green(players[0]), 1);
    EXPECT_EQ(lotted(players[0]), 1) << "the free mana went first";
    handInc(players[0], -1);
    EXPECT_EQ(lotted(players[0]), 0);
}

TEST_F(LedgerTest, RaisingByHandAddsFreeMana)
{
    startGame();
    floatCache();
    handInc(players[0], 2);
    EXPECT_EQ(green(players[0]), 3);
    EXPECT_EQ(lotted(players[0]), 1);
    Server_Card *bolt = put(players[0], QStringLiteral("Test Bolt"), ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_TRUE(pay(players[0], bolt, ges).response.paid()) << "the added mana is free";
    EXPECT_EQ(green(players[0]), 2);
    EXPECT_EQ(lotted(players[0]), 1);
}

TEST_F(LedgerTest, LedgerNeverHoldsMoreThanTheCounters)
{
    startGame();
    floatCache();
    floatCache(QStringLiteral("Test Vault"));
    ASSERT_EQ(lotted(players[0]), 2);
    handSet(players[0], 1);
    EXPECT_EQ(lotted(players[0]), 1);
    Command_DelCounter del;
    del.set_counter_id(gId(players[0]));
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdDelCounter(del, rc, ges), Response::RespOk);
    EXPECT_EQ(lotted(players[0]), 0);
}

TEST_F(LedgerTest, EmptyingThePoolClearsTheLedger)
{
    startGame();
    floatCache();
    floatCache(QStringLiteral("Test Engine"));
    floatCache(QStringLiteral("Test Vault"));
    ASSERT_EQ(lotted(players[0]), 3);
    handSet(players[0], 0);
    EXPECT_EQ(lotted(players[0]), 0);
    EXPECT_TRUE(players[0]->restrictedMana().lots().isEmpty());
}

TEST_F(LedgerTest, UnreadableRestrictionIsNeverAutoPaidAndNeverBlocked)
{
    startGame();
    floatCache(QStringLiteral("Test Odd"));
    ASSERT_EQ(lotted(players[0]), 1);
    Server_Card *bear = put(players[0], QStringLiteral("Test Bear"), ZoneNames::STACK);
    GameEventStorage preview;
    const Paid shown = pay(players[0], bear, preview, true);
    EXPECT_EQ(shown.response.pool().g(), 1) << "offered to the player";
    GameEventStorage autoGes;
    const Paid asked = pay(players[0], bear, autoGes);
    EXPECT_FALSE(asked.response.paid());
    EXPECT_EQ(asked.response.status(), Response_PayCost::NEEDS_CHOICE) << "the player confirms it";
    EXPECT_EQ(green(players[0]), 1);
    GameEventStorage ges;
    const Paid paid = pay(players[0], bear, ges, false, 1);
    EXPECT_TRUE(paid.response.paid());
    EXPECT_TRUE(hasIssue(paid, QStringLiteral("can't tell")));
    EXPECT_EQ(lotted(players[0]), 0);
}

TEST_F(LedgerTest, TwoRestrictedKindsOfTheSameColourAreKeptApart)
{
    startGame();
    floatCache();
    floatCache(QStringLiteral("Test Vault"));
    ASSERT_EQ(lotted(players[0]), 2);
    ASSERT_EQ(players[0]->restrictedMana().lots().size(), 2);
    Server_Card *bolt = put(players[0], QStringLiteral("Test Bolt"), ZoneNames::STACK);
    GameEventStorage ges;
    const Paid paid = pay(players[0], bolt, ges);
    EXPECT_TRUE(paid.response.paid());
    EXPECT_FALSE(hasIssue(paid, QStringLiteral("pays only")));
    ASSERT_EQ(players[0]->restrictedMana().lots().size(), 1);
    EXPECT_EQ(players[0]->restrictedMana().lots().first().restriction.text(), QStringLiteral("Spell.Creature"))
        << "the instant took the instant-only mana";
    GameEventStorage undo;
    ASSERT_EQ(undoMana(players[0], undo), Response::RespOk);
    EXPECT_EQ(players[0]->restrictedMana().lots().size(), 2);
}

TEST_F(LedgerTest, AnotherPlayersPoolIsUnaffectedInAThreePlayerGame)
{
    startGame(3);
    floatCache();
    ASSERT_EQ(tapFor(players[1], put(players[1], QStringLiteral("Test Engine"))), Response::RespOk);
    EXPECT_EQ(lotted(players[0]), 1);
    EXPECT_EQ(lotted(players[1]), 1);
    EXPECT_EQ(lotted(players[2]), 0);
    handSet(players[1], 0);
    EXPECT_EQ(lotted(players[0]), 1) << "a hand edit of one pool leaves the others";
    EXPECT_EQ(green(players[0]), 1);
    Server_Card *bear = put(players[0], QStringLiteral("Test Bear"), ZoneNames::STACK);
    GameEventStorage ges;
    EXPECT_TRUE(pay(players[0], bear, ges).response.paid());
    EXPECT_EQ(lotted(players[0]), 0);
    EXPECT_EQ(lotted(players[2]), 0);
}

TEST_F(LedgerTest, OfferedAbilityIsPaidFromAnAllowedSourceSilently)
{
    startGame();
    Server_Card *pump = put(players[0], QStringLiteral("Test Pump"));
    floatCache(QStringLiteral("Test Engine"));
    Command_ActivateAbility act;
    act.set_card_id(pump->getId());
    act.set_ability_index(0);
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdActivateAbility(act, rc, ges), Response::RespOk);
    const QList<Server_Card *> stack = zone(players[0], ZoneNames::STACK)->getCards();
    ASSERT_FALSE(stack.isEmpty());
    Server_Card *token = stack.last();
    ASSERT_TRUE(token->isOfferedAbility());
    GameEventStorage payGes;
    const Paid paid = pay(players[0], token, payGes);
    EXPECT_TRUE(paid.response.paid());
    EXPECT_FALSE(hasIssue(paid, QStringLiteral("pays only")));
    EXPECT_EQ(green(players[0]), 0);
    EXPECT_EQ(lotted(players[0]), 0);
}

TEST_F(LedgerTest, OfferedAbilityFromAForbiddenSourceIsPaidWithAWarning)
{
    startGame();
    Server_Card *pump = put(players[0], QStringLiteral("Test Pump"));
    floatCache(); // creature spells only
    Command_ActivateAbility act;
    act.set_card_id(pump->getId());
    act.set_ability_index(0);
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdActivateAbility(act, rc, ges), Response::RespOk);
    Server_Card *token = zone(players[0], ZoneNames::STACK)->getCards().last();
    ASSERT_TRUE(token->isOfferedAbility());
    GameEventStorage autoGes;
    EXPECT_FALSE(pay(players[0], token, autoGes).response.paid());
    EXPECT_EQ(green(players[0]), 1);
    GameEventStorage payGes;
    const Paid paid = pay(players[0], token, payGes, false, 1);
    EXPECT_TRUE(paid.response.paid());
    EXPECT_TRUE(hasIssue(paid, QStringLiteral("creature spells")));
    EXPECT_EQ(lotted(players[0]), 0);
    GameEventStorage undo;
    ASSERT_EQ(undoMana(players[0], undo), Response::RespOk);
    EXPECT_EQ(lotted(players[0]), 1);
    EXPECT_EQ(green(players[0]), 1);
}
