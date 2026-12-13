/** @file mana_activation_limit_test.cpp
 *  @brief MANA-ACTIVATION-LIMIT: a mana ability with an integer `ActivationLimit$ N` is activated N times a turn at
 * most by the server; the count is given back by an undo, starts over each turn and with each new object, and the
 *         auto-payer never spends it. Scripts are made-up cards in Forge syntax.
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
    {"bear", "Name:Test Bear\nManaCost:G\nTypes:Creature Bear\nPT:1/1\n"},
    {"bolt", "Name:Test Bolt\nManaCost:G\nTypes:Instant\nA:SP$ DealDamage | Cost$ G | NumDmg$ 1\n"},
    {"cache", "Name:Test Cache\nManaCost:2\nTypes:Artifact\n"
              "A:AB$ Mana | Cost$ T | Produced$ G | RestrictValid$ Spell.Creature\n"},
    {"engine", "Name:Test Engine\nManaCost:2\nTypes:Artifact\n"
               "A:AB$ Mana | Cost$ T | Produced$ G | RestrictValid$ Activated\n"},
    {"odd", "Name:Test Odd\nManaCost:2\nTypes:Artifact\n"
            "A:AB$ Mana | Cost$ T | Produced$ G | RestrictValid$ Spell.Creature+Mystery\n"},
    {"mixed", "Name:Test Mixed\nManaCost:2\nTypes:Artifact\n"
              "A:AB$ Mana | Cost$ T | Produced$ G | RestrictValid$ Spell.Creature,Spell.Instant\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Bear", "Test Bolt", "Test Cache", "Test Engine", "Test Odd", "Test Mixed"}) {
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

class SourceFilterTest : public ::testing::Test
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
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from hand or library to the battlefield and returns it.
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

    Response::ResponseCode activate(Server_Card *card, int index, GameEventStorage &ges)
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(card->getId());
        cmd.set_ability_index(index);
        ResponseContainer rc(0);
        return players[0]->cmdActivateAbility(cmd, rc, ges);
    }

    void move(Server_Card *card, const char *from, const char *to)
    {
        CardToMove what;
        what.set_card_id(card->getId());
        GameEventStorage ges;
        ASSERT_EQ(players[0]->moveCard(ges, zone(players[0], from), {&what}, zone(players[0], to), 0, 0),
                  Response::RespOk);
    }

    /// Puts @p n Forests on the battlefield and taps each for G: @p n mana in the pool.
    void floatMana(int n)
    {
        for (int i = 0; i < n; ++i) {
            GameEventStorage ges;
            ASSERT_EQ(tap(players[0], put(players[0], QStringLiteral("Forest")), ges).code, Response::RespOk);
        }
    }

    Response::ResponseCode tapAny(Server_Card *card, GameEventStorage &ges, int ability = 0)
    {
        return tap(players[0], card, ges, ability, {QStringLiteral("G")}).code;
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

    struct Paid
    {
        Response::ResponseCode code = Response::RespOk;
        Response_PayCost response;
    };

    /// Command_PayCost for @p spell; @p tapIds are requested taps (ability 0, choice G).
    static Paid pay(Server_Player *player,
                    const Server_Card *spell,
                    GameEventStorage &ges,
                    bool preview = false,
                    const QList<int> &tapIds = {})
    {
        Command_PayCost cmd;
        cmd.set_card_id(spell->getId());
        cmd.set_preview(preview);
        for (const int id : tapIds) {
            auto *source = cmd.add_sources();
            source->set_card_id(id);
            source->set_ability_index(0);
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

    /// The card ids of the sources a preview offers.
    static QList<int> offered(const Paid &paid)
    {
        QList<int> ids;
        for (const auto &source : paid.response.sources()) {
            ids.append(source.card_id());
        }
        return ids;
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
};

} // namespace

TEST_F(SourceFilterTest, CreatureOnlySourceIsNotOfferedForAnInstant)
{
    startGame();
    Server_Card *cache = put(players[0], QStringLiteral("Test Cache"));
    Server_Card *forest = put(players[0], QStringLiteral("Forest"));
    Server_Card *bolt = put(players[0], QStringLiteral("Test Bolt"), ZoneNames::STACK);
    GameEventStorage ges;
    const Paid paid = pay(players[0], bolt, ges, true);
    EXPECT_EQ(offered(paid), QList<int>{forest->getId()});
    EXPECT_FALSE(offered(paid).contains(cache->getId()));
}

TEST_F(SourceFilterTest, CreatureOnlySourceIsOfferedForACreature)
{
    startGame();
    Server_Card *cache = put(players[0], QStringLiteral("Test Cache"));
    Server_Card *forest = put(players[0], QStringLiteral("Forest"));
    Server_Card *bear = put(players[0], QStringLiteral("Test Bear"), ZoneNames::STACK);
    GameEventStorage ges;
    const Paid paid = pay(players[0], bear, ges, true);
    EXPECT_TRUE(offered(paid).contains(cache->getId()));
    EXPECT_TRUE(offered(paid).contains(forest->getId()));
}

TEST_F(SourceFilterTest, AutoPayNeverUsesASourceThatCannotPay)
{
    startGame();
    Server_Card *cache = put(players[0], QStringLiteral("Test Cache"));
    Server_Card *bolt = put(players[0], QStringLiteral("Test Bolt"), ZoneNames::STACK);
    GameEventStorage ges;
    const Paid paid = pay(players[0], bolt, ges);
    EXPECT_FALSE(paid.response.paid());
    EXPECT_FALSE(cache->getTapped());
    EXPECT_EQ(totalPool(players[0]), 0);
}

TEST_F(SourceFilterTest, AutoPayUsesASourceThatCanPay)
{
    startGame();
    Server_Card *cache = put(players[0], QStringLiteral("Test Cache"));
    Server_Card *bear = put(players[0], QStringLiteral("Test Bear"), ZoneNames::STACK);
    GameEventStorage ges;
    const Paid paid = pay(players[0], bear, ges);
    EXPECT_TRUE(paid.response.paid());
    EXPECT_TRUE(cache->getTapped());
}

TEST_F(SourceFilterTest, AbilityOnlySourceIsNotOfferedForASpell)
{
    startGame();
    Server_Card *engine = put(players[0], QStringLiteral("Test Engine"));
    Server_Card *bear = put(players[0], QStringLiteral("Test Bear"), ZoneNames::STACK);
    GameEventStorage ges;
    EXPECT_FALSE(offered(pay(players[0], bear, ges, true)).contains(engine->getId()));
}

TEST_F(SourceFilterTest, UnreadableSourceIsNotOffered)
{
    startGame();
    Server_Card *odd = put(players[0], QStringLiteral("Test Odd"));
    Server_Card *bear = put(players[0], QStringLiteral("Test Bear"), ZoneNames::STACK);
    GameEventStorage ges;
    const Paid paid = pay(players[0], bear, ges);
    EXPECT_FALSE(offered(pay(players[0], bear, ges, true)).contains(odd->getId()));
    EXPECT_FALSE(paid.response.paid());
    EXPECT_FALSE(odd->getTapped());
}

TEST_F(SourceFilterTest, AnyReadableTermLetsTheSourcePay)
{
    startGame();
    Server_Card *mixed = put(players[0], QStringLiteral("Test Mixed"));
    Server_Card *bolt = put(players[0], QStringLiteral("Test Bolt"), ZoneNames::STACK);
    Server_Card *bear = put(players[0], QStringLiteral("Test Bear"), ZoneNames::STACK);
    GameEventStorage ges;
    EXPECT_TRUE(offered(pay(players[0], bolt, ges, true)).contains(mixed->getId()));
    EXPECT_TRUE(offered(pay(players[0], bear, ges, true)).contains(mixed->getId()));
}

TEST_F(SourceFilterTest, RequestedTapThatCannotPayWarns)
{
    startGame();
    Server_Card *cache = put(players[0], QStringLiteral("Test Cache"));
    Server_Card *bolt = put(players[0], QStringLiteral("Test Bolt"), ZoneNames::STACK);
    GameEventStorage ges;
    const Paid paid = pay(players[0], bolt, ges, false, {cache->getId()});
    EXPECT_EQ(paid.code, Response::RespOk);
    EXPECT_TRUE(paid.response.paid());
    EXPECT_TRUE(cache->getTapped());
    EXPECT_TRUE(hasIssue(paid, QStringLiteral("pays only for creature spells")));
}

TEST_F(SourceFilterTest, RequestedTapThatCanPayHasNoWarning)
{
    startGame();
    Server_Card *cache = put(players[0], QStringLiteral("Test Cache"));
    Server_Card *bear = put(players[0], QStringLiteral("Test Bear"), ZoneNames::STACK);
    GameEventStorage ges;
    const Paid paid = pay(players[0], bear, ges, false, {cache->getId()});
    EXPECT_TRUE(paid.response.paid());
    EXPECT_FALSE(hasIssue(paid, QStringLiteral("pays only for")));
}
