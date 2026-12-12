/** @file copy_count_test.cpp
 *  @brief Tests for `CopyPermanent | NumCopies$ <SVar>` (COPY-COUNT): the number is worked out once at resolve, 0 makes
 *         nothing, the per-resolve token cap holds, undo removes every copy, and trigger-valued or missing SVars are
 *         refused by the support check and at resolve. Made-up cards.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_rules_support.h"
#include "game/server_sba.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/valid_selector.h>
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
    const rules::CardScriptLibrary *getCardScriptLibrary() const override
    {
        return &library;
    }
};

#define TARGET_COPY "Types:Instant\nManaCost:X U\nA:SP$ CopyPermanent | ValidTgts$ Creature | NumCopies$ X\n"

const char *kScripts[][2] = {
    {"x", "Name:Test X Copy\n" TARGET_COPY "SVar:X:Count$xPaid\n"},
    {"kick", "Name:Test Kick Copy\nK:Kicker:5\n" TARGET_COPY "SVar:X:Count$Kicked.5.1\n"},
    {"board", "Name:Test Board Copy\n" TARGET_COPY "SVar:X:Count$Valid Creature\n"},
    {"damage", "Name:Test Damage Copy\n" TARGET_COPY "SVar:X:TriggerCount$DamageAmount\n"},
    {"target", "Name:Test Target Copy\n" TARGET_COPY "SVar:X:Count$Compare Y GE1.2.1\nSVar:Y:Targeted$Valid Bear\n"},
    {"cat", "Name:Test Cat\nManaCost:1 G\nTypes:Creature Cat\nPT:2/2\n"},
    {"none", "Name:Test Missing Copy\n" TARGET_COPY},
    {"named", "Name:Test Named Copy\nManaCost:X U\nTypes:Instant\n"
              "A:SP$ CopyPermanent | DefinedName$ Test Bear | NumCopies$ X\nSVar:X:Count$xPaid\n"},
    {"populate", "Name:Test Populate\nManaCost:X U\nTypes:Instant\n"
                 "A:SP$ CopyPermanent | Populate$ True | NumCopies$ X\nSVar:X:Count$xPaid\n"},
    {"doubler", "Name:Test Doubler\nManaCost:4\nTypes:Enchantment\n"
                "R:Event$ CreateToken | ActiveZones$ Battlefield | ValidToken$ Creature.YouCtrl | ReplaceWith$ Twice\n"
                "SVar:Twice:DB$ ReplaceToken | Type$ Amount | Amount$ Twice\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Test X Copy", "Test Kick Copy", "Test Board Copy", "Test Damage Copy", "Test Missing Copy",
          "Test Named Copy", "Test Populate", "Test Doubler", "Test Bear", "Test Target Copy", "Test Cat"}) {
        for (int i = 0; i < 3; ++i) {
            deck.addCard(name, "main");
        }
    }
    return deck.writeToString_Native().toStdString();
}

class CopyCountTest : public ::testing::Test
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
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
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

    void startGame()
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
                          .automateCardEffects = true};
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

    /// Moves the first card called @p name from the library to @p zone.
    static Server_Card *put(Server_Player *player, const QString &name, const char *zone)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *to = player->getZones().value(zone);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, to, 0, 0), Response::RespOk);
                return to->getCards().last();
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static int life(Server_Player *player)
    {
        return player->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount();
    }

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

    static int count(Server_Player *player, const char *zone, const QString &name)
    {
        int n = 0;
        for (const Server_Card *card : player->getZones().value(zone)->getCards()) {
            n += card->getName() == name ? 1 : 0;
        }
        return n;
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static QString refusalOf(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext) &&
                event.GetExtension(Event_GameLogNotice::ext).notice_type() == Event_GameLogNotice::RESOLVE_REFUSED) {
                return QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason());
            }
        }
        return {};
    }

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    /// Puts @p name on player 1's stack, aimed at @p target if given, with X = @p x paid.
    Server_Card *cast(const QString &name, Server_Card *target, int x = -1)
    {
        Server_Card *spell = put(players[1], name, ZoneNames::STACK);
        if (target) {
            EXPECT_EQ(arrow(players[1], spell, target), Response::RespOk);
        }
        if (x >= 0) {
            spell->setXPaid(x);
        }
        return spell;
    }

    int bears() const
    {
        return count(players[1], ZoneNames::TABLE, "Test Bear");
    }

    /// Moves @p spell off the stack, so the next cast is another card.
    void discard(Server_Card *spell)
    {
        ASSERT_EQ(spell->getZone()->getName(), QString(ZoneNames::STACK));
        CardToMove move;
        move.set_card_id(spell->getId());
        GameEventStorage ges;
        ASSERT_EQ(
            players[1]->moveCard(ges, spell->getZone(), {&move}, players[1]->getZones().value(ZoneNames::GRAVE), 0, 0),
            Response::RespOk);
    }

    /// Resolves @p spell, expects @p copies new tokens, then undoes it and expects them all gone.
    void expectCopiesAndUndo(Server_Card *spell, int copies)
    {
        const int before = bears();
        GameEventStorage ges;
        ASSERT_EQ(resolve(players[1], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
        EXPECT_EQ(bears(), before + copies);
        ASSERT_EQ(undoResolve(players[1]), Response::RespOk);
        EXPECT_EQ(bears(), before);
        discard(spell);
    }

    void expectRefused(Server_Card *spell)
    {
        const int before = bears();
        GameEventStorage ges;
        EXPECT_NE(resolve(players[1], spell, ges), Response::RespOk);
        EXPECT_FALSE(refusalOf(ges).isEmpty());
        EXPECT_EQ(bears(), before);
        discard(spell);
    }
};

TEST_F(CopyCountTest, SupportCheck)
{
    const QString tag = QStringLiteral("expr:CopyPermanent.NumCopies");
    const auto reasons = [](const char *line, const QMap<QString, QString> &svars) {
        return rules::checkAbilityLink(rules::ScriptAbility::parse(line), false, &svars);
    };
    const char *targeted = "SP$ CopyPermanent | ValidTgts$ Creature | NumCopies$ X";
    for (const char *ok : {"Count$xPaid", "Count$Kicked.5.1", "Count$Valid Creature.YouCtrl", "Targeted$CardPower"}) {
        const QStringList got = reasons(targeted, {{"X", ok}});
        EXPECT_TRUE(got.isEmpty()) << ok << ": " << got.join(",").toStdString();
    }
    EXPECT_TRUE(reasons(targeted, {}).contains(tag)) << "no such SVar";
    for (const char *bad :
         {"TriggerCount$DamageAmount", "TriggerCount$LifeAmount", "TriggerCount$Amount", "TriggeredCard$CardPower",
          "TriggeredAttacker$CardPower", "TriggerObjectsAttackers$Amount", "TriggeredPlayer$CardsInHand",
          "TriggeredDefendingPlayer$CardsInHand", "ParentTargeted$CardPower", "Count$NoSuchHead"}) {
        EXPECT_TRUE(reasons(targeted, {{"X", bad}}).contains(tag)) << bad;
    }
    // Through another SVar the trigger value is still seen.
    EXPECT_TRUE(reasons(targeted, {{"X", "SVar$Y/Plus.1"}, {"Y", "TriggerCount$DamageAmount"}}).contains(tag));
    // The server doesn't copy a targeted token.
    const QMap<QString, QString> paid{{"X", "Count$xPaid"}};
    EXPECT_EQ(reasons("SP$ CopyPermanent | ValidTgts$ Permanent.token+YouCtrl | NumCopies$ X", paid),
              QStringList("source:CopyPermanent.token"));
    EXPECT_TRUE(reasons("SP$ CopyPermanent | ValidTgts$ Creature.!token+YouCtrl | NumCopies$ X", paid).isEmpty());
    // A value of the target needs a target.
    EXPECT_TRUE(
        reasons("DB$ CopyPermanent | Defined$ Self | NumCopies$ X", {{"X", "Targeted$CardPower"}}).contains(tag));
}

TEST_F(CopyCountTest, XPaidIsTheNumberOfCopiesAndUndoRemovesThemAll)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    for (const int x : {0, 1, 3}) {
        SCOPED_TRACE(x);
        expectCopiesAndUndo(cast("Test X Copy", bear, x), x);
    }
}

TEST_F(CopyCountTest, KickedAndUnkicked)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *plain = cast("Test Kick Copy", bear);
    plain->setKickerPaid(0, false);
    expectCopiesAndUndo(plain, 1);
    Server_Card *kicked = cast("Test Kick Copy", bear);
    kicked->setKickerPaid(1, false);
    expectCopiesAndUndo(kicked, 5);
    // The server didn't charge the spell, so it doesn't know whether it was kicked.
    expectRefused(cast("Test Kick Copy", bear));
}

TEST_F(CopyCountTest, OverTheCapIsRefused)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    expectRefused(cast("Test X Copy", bear, 101));
    expectRefused(cast("Test X Copy", bear, 2147483647));
    expectCopiesAndUndo(cast("Test X Copy", bear, 100), 100);
}

TEST_F(CopyCountTest, ReplacementsApplyToTheComputedNumberAndCountForTheCap)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    put(players[1], "Test Doubler", ZoneNames::TABLE);
    expectCopiesAndUndo(cast("Test X Copy", bear, 0), 0);
    expectCopiesAndUndo(cast("Test X Copy", bear, 3), 6);
    expectRefused(cast("Test X Copy", bear, 51));
}

TEST_F(CopyCountTest, TheBoardIsCountedOnceBeforeTheTokensExist)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    put(players[1], "Test Bear", ZoneNames::TABLE);
    expectCopiesAndUndo(cast("Test Board Copy", bear), 2);
}

TEST_F(CopyCountTest, TheTargetDecidesTheNumber)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *cat = put(players[0], "Test Cat", ZoneNames::TABLE);
    expectCopiesAndUndo(cast("Test Target Copy", bear), 2);
    Server_Card *spell = cast("Test Target Copy", cat);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[1], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Cat"), 1);
}

TEST_F(CopyCountTest, NamedCopiesAndPopulateReadIt)
{
    startGame();
    expectCopiesAndUndo(cast("Test Named Copy", nullptr, 0), 0);
    expectCopiesAndUndo(cast("Test Named Copy", nullptr, 3), 3);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[1], cast("Test Named Copy", nullptr, 1), ges), Response::RespOk);
    ASSERT_EQ(bears(), 1);
    expectCopiesAndUndo(cast("Test Populate", nullptr, 0), 0);
    expectCopiesAndUndo(cast("Test Populate", nullptr, 2), 2);
}

TEST_F(CopyCountTest, TriggerValuesAndAMissingSVarAreRefusedAtResolve)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    expectRefused(cast("Test Damage Copy", bear));
    expectRefused(cast("Test Missing Copy", bear, 2));
}

} // namespace
