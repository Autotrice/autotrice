/** @file t8_830_dealdamage_keys_test.cpp
 *  @brief t8-830: DealDamage DamageSource forms that had no reader: ThisTargetedCard, a return from the graveyard
 *         (an entry), and the delayed-trigger remembered card of a reflexive trigger. Real scripts when
 *         FORGE_CARDSFOLDER is set; made-up scripts otherwise.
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

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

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
               "A:SP$ DealDamage | ValidTgts$ Creature | NumDmg$ X | DamageSource$ ThisTargetedCard\n"
               "SVar:X:Targeted$CardPower\n"},
};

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
        for (const char *name : {"Test Golem", "Test Wolf", "Test Snake", "Test Mirror"}) {
            deck.addCard(name, "main");
        }
    }
    return deck.writeToString_Native().toStdString();
}

class T8830Fixture : public ::testing::Test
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

    Server_Card *cast(const char *name, std::initializer_list<Server_ArrowTarget *> targets)
    {
        Server_Card *spell = put(players[0], name, ZoneNames::STACK);
        for (Server_ArrowTarget *t : targets) {
            EXPECT_EQ(arrow(players[0], spell, t), Response::RespOk);
        }
        return spell;
    }
};

QStringList reasonsOfText(const QString &text)
{
    const rules::CardScript script = rules::CardScript::parse(text);
    QStringList all;
    for (const auto &face : script.faces) {
        for (const rules::AbilitySupport &ability : rules::checkSupport(face).abilities) {
            all << ability.reasons;
        }
    }
    return all;
}

void expectNoReason(const char *file, const char *needle)
{
    const QString text = realScript(QString::fromLatin1(file));
    if (text.isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    for (const QString &reason : reasonsOfText(text)) {
        EXPECT_FALSE(reason.contains(QLatin1String(needle))) << file << ": " << reason.toStdString();
    }
}
} // namespace

bool refusesDamageSource(const QString &lines)
{
    for (const QString &reason :
         reasonsOfText(QStringLiteral("Name:Sample\nManaCost:1\nTypes:Creature Test\nPT:1/1\n") + lines)) {
        if (reason.contains(QLatin1String("DamageSource"))) {
            return true;
        }
    }
    return false;
}

TEST_F(T8830Fixture, ThisTargetedCardDealsDamageToItselfAndUndoRestores)
{
    startGame();
    Server_Card *golem = put(players[1], "Test Golem", ZoneNames::TABLE);
    Server_Card *spell = cast("Test Mirror", {golem});
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_TRUE(refusalOf(ges).isEmpty()) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Golem"), 1); // 4 damage on a 4/4
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Golem"), 0);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Golem"), 1);
    EXPECT_EQ(golem->getDamage(), 0);
}

TEST_F(T8830Fixture, ThisTargetedCardWithoutOwnTargetStaysManual)
{
    EXPECT_TRUE(refusesDamageSource(QStringLiteral("A:SP$ DealDamage | NumDmg$ 2 | DamageSource$ ThisTargetedCard\n")));
}

TEST_F(T8830Fixture, ReturnFromGraveyardTriggerReadsTheEnteredCard)
{
    EXPECT_FALSE(refusesDamageSource(QStringLiteral(
        "T:Mode$ ChangesZone | Origin$ Graveyard | Destination$ Battlefield | ValidCard$ Creature.YouOwn | "
        "TriggerZones$ Battlefield | Execute$ Dmg\nSVar:Dmg:DB$ DealDamage | ValidTgts$ Any | NumDmg$ 1 | "
        "DamageSource$ TriggeredCardLKICopy\n")));
    // A move to the graveyard is not an entry: the card is gone, so the source stays manual.
    EXPECT_TRUE(refusesDamageSource(QStringLiteral(
        "T:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | ValidCard$ Creature.YouOwn | "
        "TriggerZones$ Battlefield | Execute$ Dmg\nSVar:Dmg:DB$ DealDamage | ValidTgts$ Any | NumDmg$ 1 | "
        "DamageSource$ TriggeredCardLKICopy\n")));
}

TEST_F(T8830Fixture, DelayTriggerRememberedSourceReadsTheCarriedCard)
{
    EXPECT_FALSE(refusesDamageSource(QStringLiteral(
        "A:SP$ Dig | DigNum$ 3 | ChangeNum$ 1 | ChangeValid$ Creature | DestinationZone$ Battlefield | "
        "RememberChanged$ True | SubAbility$ DBTrig\n"
        "SVar:DBTrig:DB$ ImmediateTrigger | RememberObjects$ Remembered | Execute$ DBDmg | "
        "ConditionDefined$ Remembered | ConditionPresent$ Card | SubAbility$ DBCleanup\n"
        "SVar:DBDmg:DB$ DealDamage | ValidTgts$ Creature | NumDmg$ X | DamageSource$ DelayTriggerRememberedLKI\n"
        "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"
        "SVar:X:TriggerRemembered$CardPower\n")));
}

TEST(T8830, FlayerOfTheHatebound)
{
    expectNoReason("f/flayer_of_the_hatebound.txt", "DamageSource");
}
TEST(T8830, PrimitiveJustice)
{
    expectNoReason("p/primitive_justice.txt", "Announce");
}
TEST(T8830, SelfDestruct)
{
    expectNoReason("s/self_destruct.txt", "DamageSource");
}

// Still manual: a reflexive trigger's `Spawner>TriggeredCardLKICopy` and a dying creature's last-known copy (the server
// keeps no last-known information, so it could only ever refuse at resolve).
TEST(T8830, HalanaAndStalkingVengeanceStayRefused)
{
    for (const char *file : {"h/halana_kessig_ranger.txt", "s/stalking_vengeance.txt"}) {
        const QString text = realScript(QString::fromLatin1(file));
        if (text.isEmpty()) {
            GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
        }
        EXPECT_TRUE(reasonsOfText(text).join(QLatin1Char(' ')).contains(QLatin1String("DamageSource"))) << file;
    }
}
TEST(T8830, ThorinMountainKing)
{
    expectNoReason("t/thorin_mountain_king.txt", "DamageSource");
}
TEST(T8830, ViviensInvocation)
{
    expectNoReason("v/viviens_invocation.txt", "DamageSource");
}
TEST(T8830, LiquidFire)
{
    expectNoReason("l/liquid_fire.txt", "Announce");
}
