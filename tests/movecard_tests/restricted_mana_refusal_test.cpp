/** @file restricted_mana_refusal_test.cpp
 *  @brief F4-S4: a client that sends understands_restriction_refusal has a chosen payment refused (paid = false, the
 *         reasons in restriction_refusals, nothing changed) when it spends restricted mana on something that mana can't
 *         pay for; `force` pays anyway, publicly, and one undo restores the lots. Scripts are made-up cards in Forge
 *         syntax.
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
    {"cache", "Name:Test Cache\nManaCost:2\nTypes:Artifact\n"
              "A:AB$ Mana | Cost$ T | Produced$ G | RestrictValid$ Spell.Creature\n"},
    {"vault", "Name:Test Vault\nManaCost:2\nTypes:Artifact\n"
              "A:AB$ Mana | Cost$ T | Produced$ G | RestrictValid$ Spell.Instant\n"},
    {"engine", "Name:Test Engine\nManaCost:2\nTypes:Artifact\n"
               "A:AB$ Mana | Cost$ T | Produced$ G | RestrictValid$ Activated\n"},
    {"odd", "Name:Test Odd\nManaCost:2\nTypes:Artifact\n"
            "A:AB$ Mana | Cost$ T | Produced$ G | RestrictValid$ Spell.Creature+Mystery\n"},
    {"gifter", "Name:Test Gifter\nManaCost:G\nTypes:Instant\nK:Gift\n"
               "SVar:GiftAbility:DB$ Draw | Defined$ Promised | NumCards$ 1\n"
               "A:SP$ DealDamage | Cost$ G | NumDmg$ 1\n"},
    {"pump", "Name:Test Pump\nManaCost:2\nTypes:Artifact\nA:AB$ GainLife | Cost$ 1 | LifeAmount$ 1\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Test Bear", "Test Bolt", "Test Cache", "Test Vault", "Test Engine", "Test Odd", "Test Pump",
          "Test Gifter"}) {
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

class RefusalTest : public ::testing::Test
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

    static bool hasIssue(const Paid &paid, const QString &part)
    {
        for (const std::string &issue : paid.response.issues()) {
            if (QString::fromStdString(issue).contains(part)) {
                return true;
            }
        }
        return false;
    }

    static QString refusalText(const Paid &paid)
    {
        QStringList lines;
        for (const std::string &line : paid.response.restriction_refusals()) {
            lines << QString::fromStdString(line);
        }
        return lines.join(QStringLiteral("\n"));
    }

    /// Every word the reply and the public log said, to check a face-down spell's name never appears.
    static QString everythingSaid(const Paid &paid, const GameEventStorage &ges)
    {
        QString text = refusalText(paid);
        for (const std::string &issue : paid.response.issues()) {
            text += QLatin1Char('\n') + QString::fromStdString(issue);
        }
        for (const auto *item : ges.getGameEventList()) {
            text += QLatin1Char('\n') + QString::fromStdString(item->getGameEvent().DebugString());
        }
        return text;
    }

    /// Floats one G as a lot from @p name (the cache pays for creature spells only, the vault for instants only).
    void floatLot(const QString &name = QStringLiteral("Test Cache"))
    {
        ASSERT_EQ(tapFor(players[0], put(players[0], name)), Response::RespOk);
    }
};

} // namespace

TEST_F(RefusalTest, ExplicitMismatchIsRefusedAndNothingChanges)
{
    startGame();
    floatLot();
    Server_Card *bolt = put(players[0], QStringLiteral("Test Bolt"), ZoneNames::STACK);
    GameEventStorage ges;
    const Paid paid = pay(players[0], bolt, ges, {.green = 1});
    EXPECT_EQ(paid.code, Response::RespOk) << "a normal reply, not a context error";
    EXPECT_FALSE(paid.response.paid());
    ASSERT_EQ(paid.response.restriction_refusals_size(), 1);
    EXPECT_EQ(paid.response.spend().g(), 1) << "echoes what was asked";
    EXPECT_EQ(green(players[0]), 1);
    EXPECT_EQ(lotted(players[0]), 1);
    EXPECT_TRUE(noticesOf(ges, Event_GameLogNotice::COST_PAID).isEmpty());
    EXPECT_TRUE(hasIssue(paid, QStringLiteral("creature spells"))) << "the reason is in the issues too";
    // Nothing was recorded: the one undo there is takes the tap away, not a payment.
    GameEventStorage undo;
    EXPECT_EQ(undoMana(players[0], undo), Response::RespOk);
    EXPECT_EQ(green(players[0]), 0);
}

TEST_F(RefusalTest, RefusalNamesTheManaAndWhy)
{
    startGame();
    floatLot();
    floatLot();
    Server_Card *bolt = put(players[0], QStringLiteral("Test Bolt"), ZoneNames::STACK);
    GameEventStorage ges;
    const Paid paid = pay(players[0], bolt, ges, {.green = 2});
    ASSERT_EQ(paid.response.restriction_refusals_size(), 1);
    EXPECT_EQ(refusalText(paid), QStringLiteral("2 G from Test Cache pay only for creature spells"));
    EXPECT_EQ(paid.response.restricted_pool().g(), 2);
    EXPECT_EQ(paid.response.pool().g(), 0) << "the pool shown leaves the restricted mana out";
    EXPECT_FALSE(refusalText(paid).contains(QStringLiteral("Test Bolt")));
}

TEST_F(RefusalTest, ForcedMismatchPaysAndOneUndoRestoresTheLots)
{
    startGame(3);
    floatLot();
    Server_Card *bolt = put(players[0], QStringLiteral("Test Bolt"), ZoneNames::STACK);
    GameEventStorage ges;
    const Paid paid = pay(players[0], bolt, ges, {.green = 1, .force = true});
    EXPECT_TRUE(paid.response.paid());
    EXPECT_EQ(paid.response.restriction_refusals_size(), 0);
    EXPECT_EQ(green(players[0]), 0);
    EXPECT_EQ(lotted(players[0]), 0);
    // 3 players: the log line is public (sent to the others too) and names the mana.
    const QList<Event_GameLogNotice> logged = noticesOf(ges, Event_GameLogNotice::COST_PAID);
    ASSERT_EQ(logged.size(), 1);
    EXPECT_NE(QString::fromStdString(logged[0].reason()).indexOf(QStringLiteral("paid anyway")), -1);
    EXPECT_NE(QString::fromStdString(logged[0].reason()).indexOf(QStringLiteral("Test Cache")), -1);
    for (const auto *item : ges.getGameEventList()) {
        EXPECT_TRUE(item->getRecipients().testFlag(GameEventStorageItem::SendToOthers));
    }
    GameEventStorage undo;
    EXPECT_EQ(undoMana(players[0], undo), Response::RespOk);
    EXPECT_EQ(green(players[0]), 1);
    EXPECT_EQ(lotted(players[0]), 1) << "the mana is back with its restriction";
    GameEventStorage again;
    const Paid refusedAgain = pay(players[0], bolt, again, {.green = 1});
    EXPECT_FALSE(refusedAgain.response.paid());
    EXPECT_EQ(refusedAgain.response.restriction_refusals_size(), 1);
}

TEST_F(RefusalTest, ForceWithoutAPaymentIsIgnored)
{
    startGame();
    floatLot();
    Server_Card *bolt = put(players[0], QStringLiteral("Test Bolt"), ZoneNames::STACK);
    GameEventStorage ges;
    const Paid paid = pay(players[0], bolt, ges, {.force = true});
    EXPECT_FALSE(paid.response.paid()) << "auto-pay never spends mana its restriction forbids";
    EXPECT_EQ(green(players[0]), 1);
    EXPECT_EQ(lotted(players[0]), 1);
}

TEST_F(RefusalTest, UnknownRestrictionIsNotRefused)
{
    startGame();
    floatLot(QStringLiteral("Test Odd"));
    Server_Card *bear = put(players[0], QStringLiteral("Test Bear"), ZoneNames::STACK);
    GameEventStorage ges;
    const Paid paid = pay(players[0], bear, ges, {.green = 1});
    EXPECT_TRUE(paid.response.paid());
    EXPECT_EQ(paid.response.restriction_refusals_size(), 0);
    EXPECT_EQ(green(players[0]), 0);
}

TEST_F(RefusalTest, OldClientMismatchStillPaysWithAWarning)
{
    startGame();
    floatLot();
    Server_Card *bolt = put(players[0], QStringLiteral("Test Bolt"), ZoneNames::STACK);
    GameEventStorage ges;
    const Paid paid = pay(players[0], bolt, ges, {.green = 1, .signal = false});
    EXPECT_TRUE(paid.response.paid());
    EXPECT_TRUE(hasIssue(paid, QStringLiteral("paid anyway")));
    EXPECT_EQ(paid.response.restriction_refusals_size(), 0);
}

TEST_F(RefusalTest, RefusalComesBeforeAnyPrompt)
{
    startGame();
    floatLot();
    Server_Card *gifter = put(players[0], QStringLiteral("Test Gifter"), ZoneNames::STACK);
    GameEventStorage ges;
    const Paid refused = pay(players[0], gifter, ges, {.green = 1});
    EXPECT_FALSE(refused.response.paid());
    EXPECT_EQ(refused.response.restriction_refusals_size(), 1);
    EXPECT_EQ(game->getPendingResolve(), nullptr) << "nobody is asked a question and then refused";
}

TEST_F(RefusalTest, ForceSurvivesThePrompt)
{
    // The gift question is asked after the check; the stored request must still carry force and the signal.
    startGame();
    floatLot();
    Server_Card *gifter = put(players[0], QStringLiteral("Test Gifter"), ZoneNames::STACK);
    GameEventStorage ges;
    const Paid asked = pay(players[0], gifter, ges, {.green = 1, .force = true});
    EXPECT_FALSE(asked.response.paid());
    const PendingResolve *prompt = game->getPendingResolve();
    ASSERT_NE(prompt, nullptr);
    ASSERT_NE(prompt->altCostRequest, nullptr);
    EXPECT_TRUE(prompt->altCostRequest->force);
    EXPECT_TRUE(prompt->altCostRequest->understandsRefusal);
    Command_PromptResponse cmd;
    cmd.set_prompt_id(prompt->promptId);
    cmd.add_option(0); // no gift
    ResponseContainer rc(0);
    GameEventStorage answer;
    EXPECT_EQ(players[0]->cmdPromptResponse(cmd, rc, answer), Response::RespOk);
    EXPECT_EQ(green(players[0]), 0);
    EXPECT_EQ(lotted(players[0]), 0);
    EXPECT_FALSE(noticesOf(answer, Event_GameLogNotice::COST_PAID).isEmpty());
}

TEST_F(RefusalTest, TapThatCannotPayIsRefusedUnlessForced)
{
    startGame();
    Server_Card *cache = put(players[0], QStringLiteral("Test Cache"));
    Server_Card *bolt = put(players[0], QStringLiteral("Test Bolt"), ZoneNames::STACK);
    GameEventStorage ges;
    const Paid refused = pay(players[0], bolt, ges, {.tap = cache});
    EXPECT_FALSE(refused.response.paid());
    EXPECT_EQ(refused.response.restriction_refusals_size(), 1);
    EXPECT_FALSE(cache->getTapped());
    EXPECT_EQ(green(players[0]), 0);
    GameEventStorage ignored;
    const Paid noPayment = pay(players[0], bolt, ignored, {.force = true, .tap = cache});
    EXPECT_FALSE(noPayment.response.paid()) << "force counts only with a payment";
    EXPECT_FALSE(cache->getTapped());
    GameEventStorage forcedGes;
    const Paid forced = pay(players[0], bolt, forcedGes, {.green = 1, .force = true, .tap = cache});
    EXPECT_TRUE(forced.response.paid());
    EXPECT_TRUE(cache->getTapped());
    EXPECT_EQ(green(players[0]), 0);
    EXPECT_EQ(lotted(players[0]), 0);
    GameEventStorage undo;
    EXPECT_EQ(undoMana(players[0], undo), Response::RespOk);
    EXPECT_FALSE(cache->getTapped());
    EXPECT_EQ(green(players[0]), 0);
    EXPECT_EQ(lotted(players[0]), 0);
}

TEST_F(RefusalTest, AutoPayShortageListsTheRestrictedPool)
{
    startGame();
    floatLot();
    Server_Card *bolt = put(players[0], QStringLiteral("Test Bolt"), ZoneNames::STACK);
    GameEventStorage ges;
    const Paid paid = pay(players[0], bolt, ges, {});
    EXPECT_FALSE(paid.response.paid());
    EXPECT_EQ(paid.response.status(), Response_PayCost::INSUFFICIENT);
    EXPECT_EQ(paid.response.restriction_refusals_size(), 1);
    EXPECT_EQ(paid.response.restricted_pool().g(), 1);
    GameEventStorage quiet;
    const Paid oldClient = pay(players[0], bolt, quiet, {.signal = false});
    EXPECT_EQ(oldClient.response.restriction_refusals_size(), 0) << "dormant without the signal";
    EXPECT_FALSE(oldClient.response.has_restricted_pool());
}

TEST_F(RefusalTest, FaceDownRefusalDoesNotNameTheFace)
{
    startGame(3);
    floatLot(QStringLiteral("Test Vault")); // instants only; a face-down spell is a creature spell
    Server_Card *face = put(players[0], QStringLiteral("Test Bear"), ZoneNames::STACK);
    face->setFaceDown(true);
    GameEventStorage ges;
    const Paid refused = pay(players[0], face, ges, {.green = 1});
    EXPECT_FALSE(refused.response.paid());
    ASSERT_EQ(refused.response.restriction_refusals_size(), 1);
    EXPECT_FALSE(everythingSaid(refused, ges).contains(QStringLiteral("Test Bear")));
    GameEventStorage forcedGes;
    const Paid forced = pay(players[0], face, forcedGes, {.green = 1, .force = true});
    EXPECT_TRUE(forced.response.paid());
    const QList<Event_GameLogNotice> logged = noticesOf(forcedGes, Event_GameLogNotice::COST_PAID);
    ASSERT_EQ(logged.size(), 1);
    EXPECT_TRUE(logged[0].card_name().empty());
    EXPECT_FALSE(everythingSaid(forced, forcedGes).contains(QStringLiteral("Test Bear")));
}

TEST_F(RefusalTest, AutomationOffIgnoresForce)
{
    startGame(2, false);
    Server_Card *bolt = put(players[0], QStringLiteral("Test Bolt"), ZoneNames::STACK);
    GameEventStorage ges;
    const Paid paid = pay(players[0], bolt, ges, {.green = 1, .force = true});
    EXPECT_EQ(paid.code, Response::RespFunctionNotAllowed);
}
