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
    {"bloom", "Name:Test Bloom\nManaCost:1 G\nTypes:Creature Test\nPT:1/1\n"
              "A:AB$ Mana | Cost$ 1 | Produced$ Any | ActivationLimit$ 1\n"},
    {"pair", "Name:Test Pair\nManaCost:1 G\nTypes:Creature Test\nPT:1/1\n"
             "A:AB$ Mana | Cost$ 1 | Produced$ Any | ActivationLimit$ 2\n"},
    {"ticker", "Name:Test Ticker\nManaCost:2\nTypes:Artifact\n"
               "A:AB$ Mana | Cost$ T | Produced$ G | ActivationLimit$ 1\n"},
    {"dual", "Name:Test Dual\nManaCost:2\nTypes:Artifact\n"
             "A:AB$ GainLife | Cost$ 1 | LifeAmount$ 1 | ActivationLimit$ 1\n"
             "A:AB$ Mana | Cost$ 1 | Produced$ Any | ActivationLimit$ 1\n"},
    {"words", "Name:Test Words\nManaCost:1 G\nTypes:Creature Test\nPT:1/1\n"
              "A:AB$ Mana | Cost$ 1 | Produced$ Any | ActivationLimit$ Many\n"
              "A:AB$ Mana | Cost$ 1 | Produced$ Any | ActivationLimit$ 1 | PlayerTurn$ True\n"
              "A:AB$ Mana | Cost$ 1 | Produced$ Any | ActivationLimit$ 1 | ActivationZone$ Graveyard\n"
              "A:AB$ Mana | Cost$ 1 | Produced$ Any | ActivationLimit$ 0\n"
              "A:AB$ Mana | Cost$ 1 | Produced$ Any | ActivationLimit$ 1 | RestrictValid$ Spell.Equipment\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Bloom", "Test Pair", "Test Ticker", "Test Dual", "Test Words"}) {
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

class LimitTest : public ::testing::Test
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
};

} // namespace

TEST_F(LimitTest, OnlyAnIntegerLimitIsRead)
{
    startGame();
    Server_Card *words = put(players[0], QStringLiteral("Test Words"));
    floatMana(1);
    // MANA-ACTIVATION-GATES: a `PlayerTurn$ True` beside the limit is read now (t8-129), so index 1 is offered
    // and taps on the active player's turn; the zone gate (index 2) still keeps the card manual.
    const char *expected[] = {"ActivationLimit", "ActivationZone", "ActivationLimit"};
    for (int i = 0; i < 3; ++i) {
        GameEventStorage ges;
        const auto result = tap(players[0], words, ges, i == 0 ? 0 : (i == 1 ? 2 : 3), {QStringLiteral("G")});
        EXPECT_NE(result.code, Response::RespOk) << i;
        ASSERT_TRUE(result.hasResponse) << i;
        EXPECT_NE(QString::fromStdString(result.response.reason()).indexOf(expected[i]), -1) << i;
    }
    GameEventStorage ges;
    EXPECT_EQ(tap(players[0], words, ges, 1, {QStringLiteral("G")}).code, Response::RespOk)
        << "MANA-ACTIVATION-GATES: the limited PlayerTurn line is offered now";
    EXPECT_EQ(totalPool(players[0]), 1); // pays {1}, adds {G}: no net change
}

TEST_F(LimitTest, LimitedAndRestrictedSourceIsSupported)
{
    startGame();
    Server_Card *words = put(players[0], QStringLiteral("Test Words"));
    floatMana(1);
    GameEventStorage ges;
    // F4-S2: the restriction is read, so a limited ability that adds restricted mana is no longer manual.
    EXPECT_EQ(tap(players[0], words, ges, 4, {QStringLiteral("G")}).code, Response::RespOk);
    GameEventStorage again;
    EXPECT_NE(tap(players[0], words, again, 4, {QStringLiteral("G")}).code, Response::RespOk);
}

TEST_F(LimitTest, ASecondActivationInTheTurnIsRefusedAndChangesNothing)
{
    startGame();
    Server_Card *bloom = put(players[0], QStringLiteral("Test Bloom"));
    floatMana(2);
    GameEventStorage ges;
    ASSERT_EQ(tapAny(bloom, ges), Response::RespOk);
    EXPECT_EQ(totalPool(players[0]), 2); // paid {1}, added one
    GameEventStorage refused;
    EXPECT_NE(tapAny(bloom, refused), Response::RespOk);
    EXPECT_NE(reasonOf(refused, Event_GameLogNotice::MANA_REFUSED).indexOf("only activate this ability 1 time"), -1);
    EXPECT_EQ(totalPool(players[0]), 2);
    EXPECT_EQ(bloom->getActivationCount(0, game->getTurnEpoch()), 1);
}

TEST_F(LimitTest, TheCountStartsOverNextTurn)
{
    startGame();
    Server_Card *bloom = put(players[0], QStringLiteral("Test Bloom"));
    floatMana(2);
    GameEventStorage ges;
    ASSERT_EQ(tapAny(bloom, ges), Response::RespOk);
    ASSERT_NE(tapAny(bloom, ges), Response::RespOk);
    game->nextTurn();
    // Whatever the pool held is gone or not, a fresh Forest tap makes sure there is mana to pay with.
    Server_Card *forest = put(players[0], QStringLiteral("Forest"));
    ASSERT_EQ(tap(players[0], forest, ges).code, Response::RespOk);
    EXPECT_EQ(tapAny(bloom, ges), Response::RespOk);
}

TEST_F(LimitTest, ALimitOfTwoAllowsTwoAndRefusesTheThird)
{
    startGame();
    Server_Card *pair = put(players[0], QStringLiteral("Test Pair"));
    floatMana(1);
    GameEventStorage ges;
    ASSERT_EQ(tapAny(pair, ges), Response::RespOk);
    ASSERT_EQ(tapAny(pair, ges), Response::RespOk);
    EXPECT_EQ(totalPool(players[0]), 1);
    EXPECT_NE(tapAny(pair, ges), Response::RespOk);
    EXPECT_EQ(totalPool(players[0]), 1);
    EXPECT_EQ(pair->getActivationCount(0, game->getTurnEpoch()), 2);
}

TEST_F(LimitTest, UndoGivesTheUseBack)
{
    startGame();
    Server_Card *pair = put(players[0], QStringLiteral("Test Pair"));
    floatMana(1);
    GameEventStorage ges;
    ASSERT_EQ(tapAny(pair, ges), Response::RespOk);
    ASSERT_EQ(tapAny(pair, ges), Response::RespOk);
    ASSERT_EQ(undoMana(players[0], ges), Response::RespOk);
    EXPECT_EQ(pair->getActivationCount(0, game->getTurnEpoch()), 1);
    ASSERT_EQ(undoMana(players[0], ges), Response::RespOk);
    EXPECT_EQ(pair->getActivationCount(0, game->getTurnEpoch()), 0);
    EXPECT_EQ(tapAny(pair, ges), Response::RespOk);
    EXPECT_EQ(tapAny(pair, ges), Response::RespOk);
    EXPECT_NE(tapAny(pair, ges), Response::RespOk);
}

TEST_F(LimitTest, ANewObjectStartsWithNoUses)
{
    startGame();
    Server_Card *bloom = put(players[0], QStringLiteral("Test Bloom"));
    floatMana(2);
    GameEventStorage ges;
    ASSERT_EQ(tapAny(bloom, ges), Response::RespOk);
    // The battlefield entry that starts a new object is made by the command path.
    move(bloom, ZoneNames::TABLE, ZoneNames::HAND);
    GameCommand command;
    auto *toTable = command.MutableExtension(Command_MoveCard::ext);
    toTable->set_start_player_id(players[0]->getPlayerId());
    toTable->set_start_zone(ZoneNames::HAND);
    toTable->set_target_player_id(players[0]->getPlayerId());
    toTable->set_target_zone(ZoneNames::TABLE);
    toTable->set_x(0);
    toTable->set_y(0);
    toTable->mutable_cards_to_move()->add_card()->set_card_id(bloom->getId());
    ResponseContainer rc(0);
    GameEventStorage moved;
    ASSERT_EQ(players[0]->processGameCommand(command, rc, moved), Response::RespOk);
    moved.sendToGame(game);
    EXPECT_EQ(bloom->getActivationCount(0, game->getTurnEpoch()), 0);
    EXPECT_EQ(tapAny(bloom, ges), Response::RespOk);
}

TEST_F(LimitTest, TheCountBelongsToTheAbilityNotTheCard)
{
    startGame();
    Server_Card *dual = put(players[0], QStringLiteral("Test Dual"));
    floatMana(3);
    GameEventStorage ges;
    // The Mana line is `A:1` (counted under 1); the GainLife line `A:0` has a limit of its own. The tap's ability
    // index counts mana abilities only, so it is 0.
    ASSERT_EQ(activate(dual, 0, ges), Response::RespOk);
    EXPECT_EQ(tapAny(dual, ges, 0), Response::RespOk);
    EXPECT_EQ(dual->getActivationCount(0, game->getTurnEpoch()), 1);
    EXPECT_EQ(dual->getActivationCount(1, game->getTurnEpoch()), 1);
    EXPECT_NE(tapAny(dual, ges, 0), Response::RespOk);
}

TEST_F(LimitTest, ATapAbilityWithALimitIsCountedAndNeverPlanned)
{
    startGame();
    Server_Card *ticker = put(players[0], QStringLiteral("Test Ticker"));
    Server_Card *forest = put(players[0], QStringLiteral("Forest"));
    const QList<ManaSource> before = ManaTapper(game, players[0], server.library).sources();
    bool sawForest = false;
    for (const ManaSource &source : before) {
        EXPECT_NE(source.cardId, ticker->getId()); // a limited use is never spent by the auto-payer
        sawForest = sawForest || source.cardId == forest->getId();
    }
    EXPECT_TRUE(sawForest);
    GameEventStorage ges;
    ASSERT_EQ(tap(players[0], ticker, ges).code, Response::RespOk);
    ASSERT_EQ(undoMana(players[0], ges), Response::RespOk);
    ASSERT_EQ(tap(players[0], ticker, ges).code, Response::RespOk);
    ticker->setTapped(false);
    EXPECT_NE(tap(players[0], ticker, ges).code, Response::RespOk);
    EXPECT_FALSE(ticker->getTapped());
}
