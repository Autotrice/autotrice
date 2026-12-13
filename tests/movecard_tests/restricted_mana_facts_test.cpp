/** @file restricted_mana_facts_test.cpp
 *  @brief MANA-FACTS: restricted mana learns the kick, the X, and the zone a spell was cast from. A sure "No" refuses a
 *         chosen payment (and is forced and undone like any other); anything doubtful stays Unknown and pays.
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
    {"gem", "Name:Test Gem\nManaCost:G\nTypes:Artifact\nK:Flash\n"},
    {"xspell", "Name:Test Xspell\nManaCost:X G\nTypes:Instant\nA:SP$ Draw | NumCards$ X\nSVar:X:Count$xPaid\n"},
    {"kspell", "Name:Test Kspell\nManaCost:G\nTypes:Instant\nK:Kicker:1\nA:SP$ DealDamage | NumDmg$ 1\n"},
    {"pump", "Name:Test Pump\nManaCost:2\nTypes:Artifact\nA:AB$ GainLife | Cost$ 1 | LifeAmount$ 1\n"},
    {"kicklot", "Name:Test Kicklot\nManaCost:2\nTypes:Artifact\n"
                "A:AB$ Mana | Cost$ T | Produced$ G | RestrictValid$ Spell.Kicked\n"},
    {"xlot", "Name:Test Xlot\nManaCost:2\nTypes:Artifact\n"
             "A:AB$ Mana | Cost$ T | Produced$ G | RestrictValid$ Spell.hasXCost\n"},
    {"handlot", "Name:Test Handlot\nManaCost:2\nTypes:Artifact\n"
                "A:AB$ Mana | Cost$ T | Produced$ G | RestrictValid$ CantCastSpellFromHand\n"},
    {"gravelot", "Name:Test Gravelot\nManaCost:2\nTypes:Artifact\n"
                 "A:AB$ Mana | Cost$ T | Produced$ G | RestrictValid$ Spell.wasCastFromYourGraveyard\n"},
    {"artlot", "Name:Test Artlot\nManaCost:2\nTypes:Artifact\n"
               "A:AB$ Mana | Cost$ T | Produced$ G | RestrictValid$ CantCastNonArtifactSpells\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Bear", "Test Bolt", "Test Gem", "Test Xspell", "Test Kspell", "Test Pump",
                             "Test Kicklot", "Test Xlot", "Test Handlot", "Test Gravelot", "Test Artlot"}) {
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

class FactsTest : public ::testing::Test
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
        int kicks = -1;                   ///< >= 0: the kicks the payer chose
        int x = -1;                       ///< >= 0: the X the payer chose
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
        if (how.kicks >= 0) {
            cmd.set_kicks(how.kicks);
        }
        if (how.x >= 0) {
            cmd.set_x(how.x);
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

    static QString firstIssue(const Paid &paid)
    {
        return paid.response.issues_size() > 0 ? QString::fromStdString(paid.response.issues(0)) : QString();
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

    /// Floats one G as a lot from @p name.
    void floatLot(const QString &name)
    {
        ASSERT_EQ(tapFor(players[0], put(players[0], name)), Response::RespOk);
    }

    /// Casts the first card called @p name from @p from (hand or graveyard) onto the stack.
    Server_Card *cast(const QString &name, const char *from)
    {
        Server_Card *card = put(players[0], name, from);
        if (!card) {
            return nullptr;
        }
        CardToMove move;
        move.set_card_id(card->getId());
        GameEventStorage ges;
        EXPECT_EQ(players[0]->moveCard(ges, zone(players[0], from), {&move}, zone(players[0], ZoneNames::STACK), 0, 0),
                  Response::RespOk);
        return card;
    }
};
} // namespace

TEST_F(FactsTest, KickedOnlyManaNeedsTheKickInThisPayment)
{
    startGame();
    floatLot(QStringLiteral("Test Kicklot"));
    Server_Card *spell = cast(QStringLiteral("Test Kspell"), ZoneNames::HAND);
    GameEventStorage ges;
    const Paid unkicked = pay(players[0], spell, ges, {.green = 1, .kicks = 0});
    EXPECT_FALSE(unkicked.response.paid());
    ASSERT_EQ(unkicked.response.restriction_refusals_size(), 1);
    EXPECT_TRUE(refusalText(unkicked).contains(QStringLiteral("kicked")));
    EXPECT_EQ(lotted(players[0]), 1);
    handInc(players[0], 1); // one more free G, so a kicked cost of {G}{1} can be met
    GameEventStorage kickedGes;
    const Paid kicked = pay(players[0], spell, kickedGes, {.green = 2, .kicks = 1});
    EXPECT_TRUE(kicked.response.paid());
    EXPECT_EQ(kicked.response.restriction_refusals_size(), 0);
    EXPECT_EQ(lotted(players[0]), 0);
    EXPECT_EQ(green(players[0]), 0);
}

TEST_F(FactsTest, KickedOnlyManaIsSpentAutomaticallyOnlyWhenKicked)
{
    startGame();
    floatLot(QStringLiteral("Test Kicklot"));
    Server_Card *spell = cast(QStringLiteral("Test Kspell"), ZoneNames::HAND);
    GameEventStorage ges;
    EXPECT_FALSE(pay(players[0], spell, ges, {.kicks = 0}).response.paid()) << "unkicked: the lot is not sure mana";
    EXPECT_EQ(lotted(players[0]), 1);
    handInc(players[0], 1);
    GameEventStorage kickedGes;
    EXPECT_TRUE(pay(players[0], spell, kickedGes, {.kicks = 1}).response.paid());
    EXPECT_EQ(lotted(players[0]), 0) << "kicked: the lot is spent first";
    EXPECT_EQ(green(players[0]), 0);
}

TEST_F(FactsTest, KickNotSaidOnAKickerSpellIsNotRefused)
{
    startGame();
    floatLot(QStringLiteral("Test Kicklot"));
    Server_Card *spell = cast(QStringLiteral("Test Kspell"), ZoneNames::HAND);
    GameEventStorage ges;
    const Paid paid = pay(players[0], spell, ges, {.green = 1});
    EXPECT_TRUE(paid.response.paid()) << "the payer may still kick: not a sure No";
    EXPECT_EQ(paid.response.restriction_refusals_size(), 0);
}

TEST_F(FactsTest, XOnlyManaNeedsAnXCost)
{
    startGame();
    floatLot(QStringLiteral("Test Xlot"));
    Server_Card *bolt = cast(QStringLiteral("Test Bolt"), ZoneNames::HAND);
    GameEventStorage ges;
    const Paid refused = pay(players[0], bolt, ges, {.green = 1});
    EXPECT_FALSE(refused.response.paid());
    EXPECT_EQ(refused.response.restriction_refusals_size(), 1);
    Server_Card *xspell = cast(QStringLiteral("Test Xspell"), ZoneNames::HAND);
    GameEventStorage xGes;
    const Paid paid = pay(players[0], xspell, xGes, {.green = 1, .x = 0});
    EXPECT_TRUE(paid.response.paid()) << "X = 0 still has an X cost; code " << int(paid.code) << ", refusals "
                                      << paid.response.restriction_refusals_size() << ", issues "
                                      << paid.response.issues_size() << ": " << firstIssue(paid).toStdString();
    EXPECT_EQ(lotted(players[0]), 0);
}

TEST_F(FactsTest, NotFromHandManaRejectsAHandCast)
{
    startGame();
    floatLot(QStringLiteral("Test Handlot"));
    Server_Card *fromHand = cast(QStringLiteral("Test Bolt"), ZoneNames::HAND);
    GameEventStorage ges;
    const Paid refused = pay(players[0], fromHand, ges, {.green = 1});
    EXPECT_FALSE(refused.response.paid());
    EXPECT_EQ(refused.response.restriction_refusals_size(), 1);
    Server_Card *fromGrave = cast(QStringLiteral("Test Bear"), ZoneNames::GRAVE);
    GameEventStorage graveGes;
    EXPECT_TRUE(pay(players[0], fromGrave, graveGes, {.green = 1}).response.paid());
    EXPECT_EQ(lotted(players[0]), 0);
}

TEST_F(FactsTest, GraveyardManaPaysAGraveyardCast)
{
    startGame();
    floatLot(QStringLiteral("Test Gravelot"));
    Server_Card *fromHand = cast(QStringLiteral("Test Bolt"), ZoneNames::HAND);
    GameEventStorage ges;
    EXPECT_FALSE(pay(players[0], fromHand, ges, {.green = 1}).response.paid());
    Server_Card *fromGrave = cast(QStringLiteral("Test Bear"), ZoneNames::GRAVE);
    GameEventStorage graveGes;
    EXPECT_TRUE(pay(players[0], fromGrave, graveGes, {}).response.paid()) << "auto-pay: a sure Yes is spent";
    EXPECT_EQ(lotted(players[0]), 0);
    EXPECT_EQ(green(players[0]), 0);
}

TEST_F(FactsTest, NonArtifactSpellManaStillPaysAbilities)
{
    startGame();
    floatLot(QStringLiteral("Test Artlot"));
    Server_Card *bear = cast(QStringLiteral("Test Bear"), ZoneNames::HAND);
    GameEventStorage ges;
    EXPECT_FALSE(pay(players[0], bear, ges, {.green = 1}).response.paid());
    // An ability: the same lot pays it, with no warning.
    Server_Card *pump = put(players[0], QStringLiteral("Test Pump"));
    Command_ActivateAbility act;
    act.set_card_id(pump->getId());
    act.set_ability_index(0);
    ResponseContainer rc(0);
    GameEventStorage actGes;
    ASSERT_EQ(players[0]->cmdActivateAbility(act, rc, actGes), Response::RespOk);
    Server_Card *token = zone(players[0], ZoneNames::STACK)->getCards().last();
    ASSERT_TRUE(token->isOfferedAbility());
    GameEventStorage payGes;
    const Paid paid = pay(players[0], token, payGes, {});
    EXPECT_TRUE(paid.response.paid());
    EXPECT_FALSE(hasIssue(paid, QStringLiteral("pays only")));
    EXPECT_EQ(lotted(players[0]), 0);
}

TEST_F(FactsTest, NonArtifactSpellManaPaysAnArtifactSpell)
{
    startGame();
    floatLot(QStringLiteral("Test Artlot"));
    Server_Card *gem = cast(QStringLiteral("Test Gem"), ZoneNames::HAND);
    GameEventStorage ges;
    const Paid paid = pay(players[0], gem, ges, {});
    EXPECT_TRUE(paid.response.paid()) << "an artifact spell: a sure Yes, spent by auto-pay";
    EXPECT_EQ(lotted(players[0]), 0);
}

TEST_F(FactsTest, AMismatchCanStillBeForcedAndUndone)
{
    startGame(3);
    floatLot(QStringLiteral("Test Kicklot"));
    Server_Card *spell = cast(QStringLiteral("Test Kspell"), ZoneNames::HAND);
    GameEventStorage ges;
    const Paid forced = pay(players[0], spell, ges, {.green = 1, .force = true, .kicks = 0});
    EXPECT_TRUE(forced.response.paid());
    EXPECT_EQ(lotted(players[0]), 0);
    GameEventStorage undo;
    EXPECT_EQ(undoMana(players[0], undo), Response::RespOk);
    EXPECT_EQ(green(players[0]), 1);
    EXPECT_EQ(lotted(players[0]), 1) << "the mana is back with its restriction";
}

TEST_F(FactsTest, AnUnknownOriginIsNotRefused)
{
    startGame();
    floatLot(QStringLiteral("Test Handlot"));
    Server_Card *bolt = put(players[0], QStringLiteral("Test Bolt"), ZoneNames::STACK);
    bolt->setCastInfo(QString(), 0); // the server never saw where it came from
    GameEventStorage ges;
    const Paid paid = pay(players[0], bolt, ges, {.green = 1});
    EXPECT_TRUE(paid.response.paid());
    EXPECT_EQ(paid.response.restriction_refusals_size(), 0);
}

TEST_F(FactsTest, FaceDownSpellNamesNoFace)
{
    startGame(3);
    floatLot(QStringLiteral("Test Kicklot")); // kicked spells only; a face-down spell has no kicker
    Server_Card *face = cast(QStringLiteral("Test Kspell"), ZoneNames::HAND);
    face->setFaceDown(true);
    GameEventStorage ges;
    const Paid refused = pay(players[0], face, ges, {.green = 1});
    EXPECT_FALSE(refused.response.paid());
    ASSERT_EQ(refused.response.restriction_refusals_size(), 1);
    EXPECT_FALSE(everythingSaid(refused, ges).contains(QStringLiteral("Test Kspell")));
    EXPECT_FALSE(everythingSaid(refused, ges).contains(QStringLiteral("Kspell")));
}

