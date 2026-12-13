/** @file restricted_mana_effect_test.cpp
 *  @brief F4-S5: mana a resolving effect adds with RestrictValid$ becomes a lot in the receiver's ledger; undo of the
 *         resolve removes the lot with the mana, or is refused if it was spent. Scripts are made-up cards.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_mana.h"
#include "game/server_player.h"
#include "game/server_prompt.h"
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
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_set_counter.pb.h>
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
    {"rite", "Name:Test Rite\nManaCost:R\nTypes:Sorcery\n"
             "A:SP$ Mana | Produced$ G | Amount$ 2 | RestrictValid$ Spell.Creature\n"},
    {"odd", "Name:Test Odd\nManaCost:R\nTypes:Sorcery\n"
            "A:SP$ Mana | Produced$ G | RestrictValid$ Spell.Creature+Mystery\n"},
    {"gift", "Name:Test Gift\nManaCost:R\nTypes:Sorcery\n"
             "A:SP$ Mana | Produced$ G | Defined$ Opponent | RestrictValid$ Spell.Creature\n"},
    {"plain", "Name:Test Plain\nManaCost:R\nTypes:Sorcery\nA:SP$ Mana | Produced$ G\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Bear", "Test Bolt", "Test Rite", "Test Odd", "Test Gift", "Test Plain"}) {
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

class ResolveLotTest : public ::testing::Test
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

    void startGame(int count = 2, bool automate = true)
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
                          .automateCardEffects = automate};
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
    static int green(Server_Player *player)
    {
        return player->getCounters().value(gId(player))->getCount();
    }
    /// Green mana the ledger holds as restricted.
    static int lotted(Server_Player *player)
    {
        return player->restrictedMana().total(rules::ManaPool::indexOf(QLatin1Char('G')));
    }


    struct Paid
    {
        Response::ResponseCode code = Response::RespOk;
        Response_PayCost response;
    };

    struct Pay
    {
        int green = -1;          ///< >= 0: an explicit payment of that much G
        bool signal = true;      ///< understands_restriction_refusal
        bool force = false;
        bool preview = false;
        const Server_Card *tap = nullptr; ///< a permanent to tap for G first
    };

    static Paid pay(Server_Player *player, const Server_Card *spell, GameEventStorage &ges, const Pay &how)
    {
        Command_PayCost cmd;
        cmd.set_card_id(spell->getId());
        cmd.set_preview(how.preview);
        if (how.green >= 0) {
            cmd.mutable_payment()->set_g(how.green);
        }
        if (how.signal) {
            cmd.set_understands_restriction_refusal(true);
        }
        if (how.force) {
            cmd.set_force(true);
        }
        if (how.tap) {
            auto *source = cmd.add_sources();
            source->set_card_id(how.tap->getId());
            source->add_choice("G");
        }
        ResponseContainer rc(0);
        Paid result;
        result.code = player->cmdPayCost(cmd, rc, ges);
        if (auto *re = dynamic_cast<Response_PayCost *>(rc.getResponseExtension())) {
            result.response = *re;
        }
        return result;
    }

    /// Resolves @p name from the stack for @p player.
    static Response::ResponseCode cast(Server_Player *player, const QString &name, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(put(player, name, ZoneNames::STACK)->getId());
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }
};

} // namespace

TEST_F(ResolveLotTest, ResolvedRestrictedManaIsALot)
{
    startGame();
    GameEventStorage ges;
    ASSERT_EQ(cast(players[0], QStringLiteral("Test Rite"), ges), Response::RespOk);
    EXPECT_EQ(green(players[0]), 2);
    ASSERT_EQ(players[0]->restrictedMana().lots().size(), 1);
    const rules::ManaLot &lot = players[0]->restrictedMana().lots().first();
    EXPECT_EQ(lot.count, 2);
    EXPECT_EQ(lot.type, rules::ManaPool::indexOf(QLatin1Char('G')));
    EXPECT_EQ(lot.sourceName, QStringLiteral("Test Rite"));
    EXPECT_EQ(lot.restriction.text(), QStringLiteral("Spell.Creature"));
    EXPECT_TRUE(noticesOf(ges, Event_GameLogNotice::CARD_PARTIALLY_RESOLVED).isEmpty())
        << "a restriction the server enforces needs no 'spend it only' notice";
}

TEST_F(ResolveLotTest, UnrestrictedManaMakesNoLot)
{
    startGame();
    GameEventStorage ges;
    ASSERT_EQ(cast(players[0], QStringLiteral("Test Plain"), ges), Response::RespOk);
    EXPECT_EQ(green(players[0]), 1);
    EXPECT_EQ(lotted(players[0]), 0);
}

TEST_F(ResolveLotTest, UndoResolveRemovesTheLot)
{
    startGame();
    GameEventStorage ges;
    ASSERT_EQ(cast(players[0], QStringLiteral("Test Rite"), ges), Response::RespOk);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(green(players[0]), 0);
    EXPECT_EQ(lotted(players[0]), 0);
    EXPECT_TRUE(players[0]->restrictedMana().lots().isEmpty());
}

TEST_F(ResolveLotTest, UndoResolveRefusedWhenItsManaWasSpent)
{
    startGame();
    GameEventStorage ges;
    ASSERT_EQ(cast(players[0], QStringLiteral("Test Rite"), ges), Response::RespOk);
    // The mana leaves the pool by hand (as if spent), so the resolve can no longer be taken back.
    Command_SetCounter set;
    set.set_counter_id(gId(players[0]));
    set.set_value(1);
    ResponseContainer rc(0);
    GameEventStorage setGes;
    ASSERT_EQ(players[0]->cmdSetCounter(set, rc, setGes), Response::RespOk);
    EXPECT_EQ(green(players[0]), 1);
    EXPECT_EQ(lotted(players[0]), 1) << "the hand edit dropped one mana from the lot";
    EXPECT_NE(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(green(players[0]), 1) << "a refusal changes nothing";
    EXPECT_EQ(lotted(players[0]), 1);
}

TEST_F(ResolveLotTest, UnreadableRestrictionStillPostsTheNotice)
{
    startGame();
    GameEventStorage ges;
    ASSERT_EQ(cast(players[0], QStringLiteral("Test Odd"), ges), Response::RespOk);
    EXPECT_EQ(green(players[0]), 1);
    EXPECT_EQ(lotted(players[0]), 1) << "unreadable: still a lot (it answers Unknown, never auto-paid)";
    const auto notices = noticesOf(ges, Event_GameLogNotice::CARD_PARTIALLY_RESOLVED);
    ASSERT_EQ(notices.size(), 1);
    EXPECT_EQ(notices.first().card_name(), "Test Odd");
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(lotted(players[0]), 0);
}

TEST_F(ResolveLotTest, ManaForAnotherPlayerIsTheirLot)
{
    startGame(3);
    GameEventStorage ges;
    ASSERT_EQ(cast(players[0], QStringLiteral("Test Gift"), ges), Response::RespOk);
    EXPECT_EQ(green(players[0]), 0);
    EXPECT_EQ(lotted(players[0]), 0);
    for (int i : {1, 2}) {
        EXPECT_EQ(green(players[i]), 1) << i;
        EXPECT_EQ(lotted(players[i]), 1) << i;
    }
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    for (int i : {1, 2}) {
        EXPECT_EQ(green(players[i]), 0) << i;
        EXPECT_EQ(lotted(players[i]), 0) << i;
    }
}

TEST_F(ResolveLotTest, ResolvedLotIsRefusedOnSomethingItCantPayFor)
{
    startGame();
    GameEventStorage ges;
    ASSERT_EQ(cast(players[0], QStringLiteral("Test Rite"), ges), Response::RespOk);
    Server_Card *bolt = put(players[0], QStringLiteral("Test Bolt"), ZoneNames::STACK);
    GameEventStorage payGes;
    const Paid paid = pay(players[0], bolt, payGes, {.green = 1});
    EXPECT_FALSE(paid.response.paid());
    ASSERT_EQ(paid.response.restriction_refusals_size(), 1);
    EXPECT_EQ(green(players[0]), 2);
    EXPECT_EQ(lotted(players[0]), 2);
    const Paid forced = pay(players[0], bolt, payGes, {.green = 1, .force = true});
    EXPECT_TRUE(forced.response.paid()) << "force still pays";
}
