/** @file prevent_damage_amount_test.cpp
 *  @brief PreventDamage with a computed Amount$: worked out once at resolve, a computed 0 makes no shield, the
 *         support check and undo. Made-up cards.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_combat.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QFile>
#include <QProcessEnvironment>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deal_combat_damage.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_declare_blocker.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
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
    {"xward", "Name:Test X Ward\nManaCost:X W\nTypes:Instant\nA:SP$ PreventDamage | ValidTgts$ Creature | Amount$ "
              "X\nSVar:X:Count$xPaid\n"},
    {"kward", "Name:Test K Ward\nManaCost:W\nTypes:Instant\nK:Kicker:1\nA:SP$ PreventDamage | ValidTgts$ Creature | "
              "Amount$ X\nSVar:X:Count$Kicked.4.2\n"},
    {"cward", "Name:Test C Ward\nManaCost:W\nTypes:Instant\nA:SP$ PreventDamage | ValidTgts$ Creature | Amount$ "
              "X\nSVar:X:Count$Valid Creature.YouCtrl\n"},
    {"allward",
     "Name:Test All Ward\nManaCost:W\nTypes:Instant\nA:SP$ PreventDamage | ValidTgts$ Creature | Amount$ All\n"},
    {"potion", "Name:Test Potion\nManaCost:X W W\nTypes:Instant\nA:SP$ Charm | Choices$ DBGainLife,DBPreventDamage\n"
               "SVar:DBGainLife:DB$ GainLife | Defined$ You | LifeAmount$ X | SpellDescription$ Gain X life.\n"
               "SVar:DBPreventDamage:DB$ PreventDamage | Defined$ You | Amount$ X | SpellDescription$ Prevent X.\n"
               "SVar:X:Count$xPaid\n"},
    {"healer", "Name:Test Healing\nManaCost:W\nTypes:Instant\nA:SP$ PreventDamage | ValidTgts$ Any | Amount$ "
               "X\nSVar:X:Targeted$Valid Creature.Green/Plus.1\n"},
    {"golem", "Name:Test Golem\nManaCost:3\nTypes:Artifact Creature Golem\nPT:3/3\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 6; ++i) {
        for (const char *name : {"Test X Ward", "Test K Ward", "Test C Ward", "Test All Ward", "Test Potion",
                                 "Test Bear", "Test Healing", "Test Golem"}) {
            deck.addCard(name, "main");
        }
    }
    return deck.writeToString_Native().toStdString();
}

class PreventDamageAmountTest : public ::testing::Test
{
public:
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

    static bool hasNotice(const GameEventStorage &ges, Event_GameLogNotice::NoticeType type)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext) &&
                event.GetExtension(Event_GameLogNotice::ext).notice_type() == type) {
                return true;
            }
        }
        return false;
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
};

Server_Card *castAt(Server_Player *caster,
                    const QString &name,
                    Server_Card *target,
                    GameEventStorage &ges,
                    int xPaid,
                    int kicks = -1)
{
    Server_Card *spell = PreventDamageAmountTest::put(caster, name, ZoneNames::STACK);
    spell->setXPaid(xPaid);
    spell->setKickerPaid(kicks, false);
    EXPECT_EQ(PreventDamageAmountTest::arrow(caster, spell, target), Response::RespOk);
    EXPECT_EQ(PreventDamageAmountTest::resolve(caster, spell, ges), Response::RespOk);
    return spell;
}

} // namespace

TEST_F(PreventDamageAmountTest, SupportCheck)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    const QMap<QString, QString> svars{
        {"X", "Count$xPaid"}, {"Bad", "Count$Bogus"}, {"T", "Targeted$CardPower"}, {"K", "Count$Kicked.4.2"}};
    auto reasons = [&](const char *amount) {
        return checkAbilityLink(
            ScriptAbility::parse(QStringLiteral("SP$ PreventDamage | ValidTgts$ Creature | Amount$ %1").arg(amount)),
            false, &svars);
    };
    EXPECT_EQ(reasons("X"), QStringList{});
    EXPECT_EQ(reasons("K"), QStringList{});
    EXPECT_EQ(reasons("All"), QStringList{});
    EXPECT_EQ(reasons("3"), QStringList{});
    EXPECT_FALSE(reasons("0").isEmpty()) << "a literal below one stays refused";
    EXPECT_FALSE(reasons("-2").isEmpty());
    EXPECT_TRUE(reasons("Bad").contains("count:Bogus")) << "an unknown head keeps its reason";
    EXPECT_EQ(reasons("T"), QStringList{}) << "the target is chosen before the amount is read";
    EXPECT_TRUE(checkAbilityLink(ScriptAbility::parse("SP$ PreventDamage | Defined$ Self | Amount$ T"), false, &svars)
                    .contains("amount:PreventDamage.target"));
    EXPECT_FALSE(reasons("Nope").isEmpty());
    // Without the face's SVars nothing computed is known.
    EXPECT_FALSE(
        checkAbilityLink(ScriptAbility::parse("SP$ PreventDamage | ValidTgts$ Creature | Amount$ X")).isEmpty());
}

TEST_F(PreventDamageAmountTest, XPaidThreeMakesAShieldOfThree)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    GameEventStorage ges;
    castAt(players[0], "Test X Ward", bear, ges, 3);
    EXPECT_EQ(refusalOf(ges), QString());
    EXPECT_EQ(game->preventShieldOf(1, bear->getId()), 3);
}

TEST_F(PreventDamageAmountTest, XPaidZeroMakesNoShieldAndIsNotRefused)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    GameEventStorage ges;
    castAt(players[0], "Test X Ward", bear, ges, 0);
    EXPECT_EQ(refusalOf(ges), QString());
    EXPECT_EQ(game->preventShieldOf(1, bear->getId()), 0);
}

TEST_F(PreventDamageAmountTest, KickedIsFourAndUnkickedIsTwo)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    GameEventStorage kicked;
    castAt(players[0], "Test K Ward", bear, kicked, -1, 1);
    EXPECT_EQ(refusalOf(kicked), QString());
    EXPECT_EQ(game->preventShieldOf(1, bear->getId()), 4);
    Server_Card *other = put(players[1], "Test Bear", ZoneNames::TABLE);
    GameEventStorage unkicked;
    castAt(players[0], "Test K Ward", other, unkicked, -1, 0);
    EXPECT_EQ(refusalOf(unkicked), QString());
    EXPECT_EQ(game->preventShieldOf(1, other->getId()), 2);
}

TEST_F(PreventDamageAmountTest, BoardCountIsFixedWhenItResolves)
{
    startGame();
    Server_Card *mine = put(players[0], "Test Bear", ZoneNames::TABLE);
    GameEventStorage ges;
    castAt(players[0], "Test C Ward", mine, ges, -1);
    EXPECT_EQ(refusalOf(ges), QString());
    EXPECT_EQ(game->preventShieldOf(0, mine->getId()), 1);
    put(players[0], "Test Bear", ZoneNames::TABLE);
    put(players[0], "Test Bear", ZoneNames::TABLE);
    EXPECT_EQ(game->preventShieldOf(0, mine->getId()), 1) << "the shield does not grow with the board";
}

TEST_F(PreventDamageAmountTest, AllIsUnchanged)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    GameEventStorage ges;
    castAt(players[0], "Test All Ward", bear, ges, -1);
    EXPECT_EQ(refusalOf(ges), QString());
    EXPECT_GE(game->preventShieldOf(1, bear->getId()), 1000);
}

TEST_F(PreventDamageAmountTest, UndoRemovesAComputedShield)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    GameEventStorage ges;
    castAt(players[0], "Test X Ward", bear, ges, 3);
    ASSERT_EQ(game->preventShieldOf(1, bear->getId()), 3);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(game->preventShieldOf(1, bear->getId()), 0);
}

TEST_F(PreventDamageAmountTest, XPaidReachesAPreventModeInsideACharm)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Potion", ZoneNames::STACK);
    spell->setXPaid(4);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    Event_PromptRequest ask;
    for (const auto *item : ges.getGameEventList()) {
        if (item->getGameEvent().HasExtension(Event_PromptRequest::ext)) {
            ask = item->getGameEvent().GetExtension(Event_PromptRequest::ext);
            break;
        }
    }
    ASSERT_EQ(ask.prompt().kind(), ServerInfo_Prompt::PICK_MODE) << refusalOf(ges).toStdString();
    Command_PromptResponse reply;
    reply.set_prompt_id(ask.prompt().prompt_id());
    reply.add_option(1);
    ResponseContainer rc(0);
    GameEventStorage ges2;
    ASSERT_EQ(players[0]->cmdPromptResponse(reply, rc, ges2), Response::RespOk);
    EXPECT_EQ(refusalOf(ges2), QString());
    EXPECT_EQ(game->preventShieldOf(0, -1), 4);
}

// Elvish Healer's amount: 2 for a green creature, 1 for any other target, a player included.
TEST_F(PreventDamageAmountTest, AmountReadFromTheTargetCoversPlayers)
{
    startGame();
    Server_Card *green = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *golem = put(players[1], "Test Golem", ZoneNames::TABLE);
    const auto cast = [this](Server_ArrowTarget *target) {
        Server_Card *spell = put(players[0], "Test Healing", ZoneNames::STACK);
        EXPECT_EQ(arrow(players[0], spell, target), Response::RespOk);
        GameEventStorage ges;
        EXPECT_EQ(resolve(players[0], spell, ges), Response::RespOk);
        EXPECT_EQ(refusalOf(ges), QString());
    };
    cast(green);
    EXPECT_EQ(game->preventShieldOf(1, green->getId()), 2);
    cast(golem);
    EXPECT_EQ(game->preventShieldOf(1, golem->getId()), 1);
    cast(players[0]);
    EXPECT_EQ(game->preventShieldOf(0, -1), 1);
}
