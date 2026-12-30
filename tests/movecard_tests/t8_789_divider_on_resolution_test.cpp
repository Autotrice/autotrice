/** @file t8_789_divider_on_resolution_test.cpp
 *  @brief T8-789 S2: DividerOnResolution$ + OptionalDecider$ (Master of the Wild Hunt): the target's controller may
 *         divide the target's power among the remembered Wolves through a DIVIDE prompt, or decline.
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
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>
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

QString realScript(const QString &file)
{
    const QString folder = QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER");
    QFile f(folder + "/" + file);
    return !folder.isEmpty() && f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
}

const char *kScripts[][2] = {
    {"hunt", "Name:Test Hunt\nManaCost:2 G\nTypes:Sorcery\n"
             "A:SP$ DealDamage | ValidTgts$ Creature | NumDmg$ 0 | SubAbility$ DBTapAll\n"
             "SVar:DBTapAll:DB$ TapAll | ValidCards$ Creature.Wolf+YouCtrl+untapped | RememberTapped$ True | "
             "SubAbility$ DBRepeat\n"
             "SVar:DBRepeat:DB$ RepeatEach | UseImprinted$ True | RepeatCards$ Creature.IsRemembered | "
             "RepeatSubAbility$ WolfStrike | DamageMap$ True | SubAbility$ DBHunted\n"
             "SVar:WolfStrike:DB$ DealDamage | DamageSource$ Imprinted | NumDmg$ X | Defined$ ParentTarget | "
             "DamageMap$ True\n"
             "SVar:DBHunted:DB$ DealDamage | DamageSource$ ParentTarget | OptionalDecider$ ParentTargetedController | "
             "NumDmg$ Y | DividerOnResolution$ ParentTargetedController | Defined$ Remembered | "
             "SubAbility$ DBResolve\n"
             "SVar:DBResolve:DB$ DamageResolve | SubAbility$ DBCleanup\n"
             "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"
             "SVar:X:Imprinted$CardPower\nSVar:Y:Targeted$CardPower\n"},
    {"wolfa", "Name:Test Wolf A\nManaCost:1 G\nTypes:Creature Wolf\nPT:2/2\n"},
    {"wolfl", "Name:Test Wolf L\nManaCost:1 G\nTypes:Creature Wolf\nPT:2/2\nK:Lifelink\n"},
    {"wolfb", "Name:Test Wolf B\nManaCost:2 G\nTypes:Creature Wolf\nPT:3/3\n"},
    {"golem", "Name:Test Golem\nManaCost:6\nTypes:Creature Golem\nPT:3/9\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    deck.addCard("Test Hunt", "main");
    for (int i = 0; i < 3; ++i) {
        deck.addCard("Test Wolf A", "main");
        deck.addCard("Test Wolf B", "main");
        deck.addCard("Test Wolf L", "main");
        deck.addCard("Test Golem", "main");
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class DividerOnResolutionTest : public ::testing::Test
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

    static Response::ResponseCode divide(Server_Player *player, unsigned promptId, std::initializer_list<int> amounts)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(promptId);
        for (int a : amounts) {
            cmd.add_amount(a);
        }
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdPromptResponse(cmd, rc, ges);
    }

    Response::ResponseCode confirm(Server_Player *player, int option)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(pendingId());
        cmd.add_option(option);
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdPromptResponse(cmd, rc, ges);
    }

    unsigned pendingId() const
    {
        return game->getPendingResolve() ? game->getPendingResolve()->promptId : 0;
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

QStringList cardReasons(const char *file)
{
    QStringList reasons;
    const auto script = rules::CardScript::parse(realScript(QString::fromLatin1(file)));
    for (const auto &face : script.faces) {
        const auto support = rules::checkSupport(face);
        reasons += support.vetoReasons;
        for (const auto &ability : support.abilities) {
            reasons += ability.reasons;
        }
    }
    return reasons;
}

} // namespace

TEST_F(DividerOnResolutionTest, TargetsControllerDividesItsPowerAmongTheWolvesThenUndo)
{
    startGame();
    Server_Card *wolfA = put(players[0], "Test Wolf A", ZoneNames::TABLE);
    Server_Card *wolfB = put(players[0], "Test Wolf B", ZoneNames::TABLE);
    Server_Card *golem = put(players[1], "Test Golem", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Hunt", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, golem), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->spec.kind, PromptSpec::Confirm); // the "may", the golem's controller's
    EXPECT_EQ(game->getPendingResolve()->spec.responderId, players[1]->getPlayerId());
    ASSERT_EQ(confirm(players[1], 0), Response::RespOk); // yes
    ASSERT_NE(game->getPendingResolve(), nullptr);
    const PromptSpec &spec = game->getPendingResolve()->spec;
    EXPECT_EQ(spec.kind, PromptSpec::Divide);
    EXPECT_EQ(spec.responderId, players[1]->getPlayerId()); // the golem's controller, not the caster
    EXPECT_EQ(spec.total, 3);
    ASSERT_EQ(spec.options.size(), 2);
    EXPECT_EQ(spec.options[0].suggested + spec.options[1].suggested, 3);
    if (spec.options.size() == 2 && spec.options[0].cardId != wolfA->getId()) {
        ADD_FAILURE() << "wolves are offered in play order";
    }
    ASSERT_EQ(divide(players[1], pendingId(), {1, 2}), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(wolfA->getDamage(), 1);
    EXPECT_EQ(wolfB->getDamage(), 2);
    EXPECT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(wolfA->getDamage(), 0);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Wolf B"), 1);
    EXPECT_FALSE(wolfA->getTapped());
    EXPECT_FALSE(wolfB->getTapped());
    EXPECT_EQ(golem->getDamage(), 0);
}

TEST_F(DividerOnResolutionTest, TheDeciderMayDeclineTheDamage)
{
    startGame();
    Server_Card *wolfA = put(players[0], "Test Wolf A", ZoneNames::TABLE);
    Server_Card *golem = put(players[1], "Test Golem", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Hunt", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, golem), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->spec.responderId, players[1]->getPlayerId());
    EXPECT_EQ(game->getPendingResolve()->spec.kind, PromptSpec::Confirm);
    ASSERT_EQ(confirm(players[1], 1), Response::RespOk); // no
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(wolfA->getDamage(), 0);
    EXPECT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_FALSE(wolfA->getTapped());
}

TEST_F(DividerOnResolutionTest, NoWolvesAsksNothing)
{
    startGame();
    Server_Card *golem = put(players[1], "Test Golem", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Hunt", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, golem), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(golem->getDamage(), 0);
}

TEST_F(DividerOnResolutionTest, MasterOfTheWildHuntPassesTheSupportCheck)
{
    if (realScript("m/master_of_the_wild_hunt.txt").isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    EXPECT_EQ(cardReasons("m/master_of_the_wild_hunt.txt"), QStringList{});
}

TEST_F(DividerOnResolutionTest, OtherFormsStayRefused)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    // No earlier target whose controller could divide it.
    EXPECT_TRUE(checkAbilityLink(ScriptAbility::parse("DB$ DealDamage | NumDmg$ 3 | Defined$ Remembered | "
                                                      "OptionalDecider$ ParentTargetedController | "
                                                      "DividerOnResolution$ ParentTargetedController"))
                    .contains("param:DealDamage.DividerOnResolution"));
    // Another divider is not read.
    EXPECT_TRUE(checkAbilityLink(ScriptAbility::parse("DB$ DealDamage | NumDmg$ 3 | Defined$ Remembered | "
                                                      "DividerOnResolution$ You"))
                    .contains("param:DealDamage.DividerOnResolution"));
}
