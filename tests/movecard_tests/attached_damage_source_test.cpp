/** @file attached_damage_source_test.cpp
 *  @brief Tests for DamageSource$ Enchanted and a link's own Targeted: the named permanent deals the damage.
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
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QFile>
#include <QProcessEnvironment>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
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
    {"golem", "Name:Test Golem\nManaCost:4\nTypes:Creature Golem\nPT:4/4\n"},
    {"wolf", "Name:Test Wolf\nManaCost:1 G\nTypes:Creature Wolf\nPT:3/3\n"},
    {"snake", "Name:Test Snake\nManaCost:1 G\nTypes:Creature Snake\nPT:1/1\nK:Deathtouch\n"},
    {"mirror", "Name:Test Mirror\nManaCost:B\nTypes:Instant\n"
               "A:SP$ DealDamage | ValidTgts$ Creature | NumDmg$ X | DamageSource$ Targeted\n"
               "SVar:X:Targeted$CardPower\n"},
    {"lash", "Name:Test Lash\nManaCost:R\nTypes:Enchantment Aura\nK:Enchant:Creature\n"
             "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Creature.YouCtrl | "
             "TriggerZones$ Battlefield | Execute$ TrigDmg\n"
             "SVar:TrigDmg:DB$ DealDamage | ValidTgts$ Creature | NumDmg$ 2 | DamageSource$ Enchanted\n"},
};

/// Real Forge scripts (FORGE_CARDSFOLDER), by file; the tests skip when it is unset.
const char *kRealCards[] = {"b/brash_taunter.txt"};
const char *kRealNames[] = {"Brash Taunter"};

QString realScript(const QString &file)
{
    const QString folder = QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER");
    QFile f(folder + "/" + file);
    return !folder.isEmpty() && f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
}

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 6; ++i) {
        for (const char *name : {"Test Golem", "Test Wolf", "Test Snake", "Test Mirror", "Test Lash"}) {
            deck.addCard(name, "main");
        }
    }
    return deck.writeToString_Native().toStdString();
}

class AttachedDamageSourceTest : public ::testing::Test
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
        for (const char *file : kRealCards) {
            if (const QString text = realScript(file); !text.isEmpty()) {
                server.library.addScript(file, text);
            }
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

    void startGame(bool automate = true)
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
                          .automateCardEffects = automate};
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

} // namespace

namespace
{
class AttachedDamageSourceFlowTest : public AttachedDamageSourceTest
{
protected:
    /// A client's move of @p card from hand to the battlefield (offers the Entered triggers).
    Response::ResponseCode enter(Server_Player *player, Server_Card *card)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(ZoneNames::HAND);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(ZoneNames::TABLE);
        cmd->set_x(0);
        cmd->set_y(0);
        ResponseContainer rc(0);
        GameEventStorage ges;
        const Response::ResponseCode code = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return code;
    }
    static Server_Card *offer(Server_Player *player)
    {
        for (Server_Card *card : player->getZones().value(ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                return card;
            }
        }
        return nullptr;
    }
    /// Casts @p name on the stack of player 0 and draws one arrow per target, in order.
    Server_Card *cast(const char *name, std::initializer_list<Server_ArrowTarget *> targets)
    {
        Server_Card *spell = put(players[0], name, ZoneNames::STACK);
        for (Server_ArrowTarget *t : targets) {
            EXPECT_EQ(arrow(players[0], spell, t), Response::RespOk);
        }
        return spell;
    }
};
} // namespace

TEST_F(AttachedDamageSourceFlowTest, SupportCheck)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    const QMap<QString, QString> svars{{"X", "Targeted$CardPower"}};
    rules::TriggerScope damaged;
    damaged.hasTriggeredTargetCard = true;
    rules::TriggerScope attacks;
    attacks.hasTriggeredAttacker = true;
    const auto link = [&](const char *text, const rules::TriggerScope &scope, bool earlierTarget = false) {
        return checkAbilityLink(ScriptAbility::parse(text), false, &svars, scope, earlierTarget);
    };
    const char *enchanted = "DB$ DealDamage | ValidTgts$ Any | NumDmg$ 2 | DamageSource$ Enchanted";
    const char *taunt = "DB$ DealDamage | ValidTgts$ Any | NumDmg$ 2 | DamageSource$ TriggeredTargetLKICopy";
    const char *attack = "DB$ DealDamage | ValidTgts$ Any | NumDmg$ 2 | DamageSource$ TriggeredAttackerLKICopy";
    const char *itself = "SP$ DealDamage | ValidTgts$ Creature | NumDmg$ X | DamageSource$ Targeted";
    EXPECT_EQ(link(enchanted, {}), QStringList{});
    EXPECT_EQ(link(taunt, damaged), QStringList{});
    EXPECT_EQ(link(attack, attacks), QStringList{});
    EXPECT_EQ(link(itself, {}), QStringList{});
    EXPECT_FALSE(link(taunt, {}).isEmpty());
    EXPECT_FALSE(link(attack, damaged).isEmpty());
    EXPECT_FALSE(link(itself, {}, true).isEmpty());
}

TEST_F(AttachedDamageSourceFlowTest, RealBrashTaunterNoLongerReportsDamageSource)
{
    if (realScript(kRealCards[0]).isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    const auto lookup = server.library.find(kRealNames[0]);
    ASSERT_TRUE(lookup);
    for (const auto &ability : rules::checkSupport(lookup.script->faces[lookup.face]).abilities) {
        for (const QString &reason : ability.reasons) {
            EXPECT_FALSE(reason.contains("DamageSource")) << reason.toStdString();
        }
    }
}

TEST_F(AttachedDamageSourceFlowTest, TargetDealsDamageToItselfAndUndoRestores)
{
    startGame();
    Server_Card *golem = put(players[1], "Test Golem", ZoneNames::TABLE);
    Server_Card *spell = cast("Test Mirror", {golem});
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_TRUE(refusalOf(ges).isEmpty()) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Golem"), 1); // 4 damage on a 4/4
}

TEST_F(AttachedDamageSourceFlowTest, DeathtouchOfTheSelfDamagingTargetIsLethal)
{
    startGame();
    Server_Card *snake = put(players[1], "Test Snake", ZoneNames::TABLE);
    Server_Card *spell = cast("Test Mirror", {snake});
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Snake"), 0); // its own 1 deathtouch damage
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Snake"), 1);
}

TEST_F(AttachedDamageSourceFlowTest, EnchantedCreatureIsTheSource)
{
    for (const char *host : {"Test Wolf", "Test Snake", ""}) {
        SCOPED_TRACE(host);
        delete game;
        startGame();
        Server_Card *aura = put(players[0], "Test Lash", ZoneNames::TABLE);
        if (*host) {
            aura->setParentCard(put(players[0], host, ZoneNames::TABLE));
        }
        Server_Card *golem = put(players[1], "Test Golem", ZoneNames::TABLE);
        Server_Card *entering = put(players[0], "Test Golem", ZoneNames::HAND);
        ASSERT_EQ(enter(players[0], entering), Response::RespOk);
        Server_Card *trigger = offer(players[0]);
        ASSERT_NE(trigger, nullptr);
        ASSERT_EQ(arrow(players[0], trigger, golem), Response::RespOk);
        GameEventStorage ges;
        resolve(players[0], trigger, ges);
        const QString refusal = refusalOf(ges);
        if (QString(host) == "Test Wolf") {
            EXPECT_TRUE(refusal.isEmpty()) << refusal.toStdString();
            EXPECT_EQ(golem->getDamage(), 2);
        } else if (QString(host) == "Test Snake") {
            EXPECT_TRUE(refusal.isEmpty()) << refusal.toStdString();
            EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Golem"), 0); // 2 deathtouch damage is lethal
            EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Golem"), 1);
        } else {
            // An unattached Aura has no source to read.
            EXPECT_TRUE(refusal.contains("not attached")) << refusal.toStdString();
            EXPECT_EQ(golem->getDamage(), 0);
        }
    }
}
