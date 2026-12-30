/** @file divided_damage_test.cpp
 *  @brief Divided damage (PROMPT-S5): DividedAsYouChoose$ asks the caster to split the damage among the targets
 *         through a DIVIDE prompt; bad splits are refused, undo is one unit. Made-up cards.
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
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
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

QString realScript(const QString &file)
{
    const QString folder = QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER");
    QFile f(folder + "/" + file);
    return !folder.isEmpty() && f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
}

const char *kRealScripts[][2] = {
    {"a/arc_lightning.txt", "arc"},
    {"h/hungry_flames.txt", "flames"},
};

const char *kScripts[][2] = {
    {"split", "Name:Test Split\nManaCost:2 R\nTypes:Instant\nA:SP$ DealDamage | ValidTgts$ Any | TargetMin$ 1 | "
              "TargetMax$ 3 | NumDmg$ 5 | DividedAsYouChoose$ 5\n"},
    {"act", "Name:Test Act\nManaCost:8 R\nTypes:Sorcery\nA:SP$ DamageAll | NumDmg$ 3 | ValidCards$ Creature\n"},
    // Rock Hydra's line, which the server can't apply.
    {"rock", "Name:Test Rock\nManaCost:2\nTypes:Creature Hydra\nPT:5/5\nR:Event$ DamageDone | ValidTarget$ Card.Self "
             "| ActiveZones$ Battlefield | ReplaceWith$ ReplaceDamage | PreventionEffect$ True | AlwaysReplace$ True "
             "| Description$ x\nSVar:ReplaceDamage:DB$ ReplaceDamage | Amount$ Z | SubAbility$ RemoveCtrsRepl\n"
             "SVar:RemoveCtrsRepl:DB$ RemoveCounter | Defined$ Self | CounterType$ P1P1 | CounterNum$ NumDmg\n"
             "SVar:NumDmg:ReplaceCount$DamageAmount\nSVar:Y:Count$CardCounters.P1P1\nSVar:Z:SVar$NumDmg/LimitMax.Y\n"},
    // Two that it can: one counter for the whole damage, and one for each damage.
    {"phantom", "Name:Test Phantom\nManaCost:1 W\nTypes:Creature Spirit\nPT:1/1\nR:Event$ DamageDone "
                "| ActiveZones$ Battlefield | ValidTarget$ Card.Self | ReplaceWith$ DBRemoveCounters "
                "| PreventionEffect$ True | AlwaysReplace$ True | Description$ x\n"
                "SVar:DBRemoveCounters:DB$ RemoveCounter | Defined$ Self | CounterType$ P1P1 | CounterNum$ 1\n"},
    {"unchained", "Name:Test Unchained\nManaCost:2 B G\nTypes:Creature Zombie Hydra\nPT:1/1\nR:Event$ DamageDone "
                  "| ActiveZones$ Battlefield | ValidTarget$ Card.Self+counters_GE1_P1P1 | ReplaceWith$ Counters "
                  "| PreventionEffect$ True | AlwaysReplace$ True | Description$ x\n"
                  "SVar:Counters:DB$ RemoveCounter | Defined$ ReplacedTarget | CounterType$ P1P1 | CounterNum$ Y\n"
                  "SVar:Y:ReplaceCount$DamageAmount\n"},
    {"badsplit", "Name:Test Bad Split\nManaCost:2 R\nTypes:Instant\nA:SP$ DealDamage | ValidTgts$ Any | TargetMax$ 2 | "
                 "NumDmg$ 2 | DividedAsYouChoose$ Z\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"golem", "Name:Test Golem\nManaCost:4\nTypes:Creature Golem\nPT:4/4\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Split", "Test Bad Split", "Arc Lightning", "Hungry Flames", "Test Act", "Test Rock",
                             "Test Phantom", "Test Unchained"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 6; ++i) {
        deck.addCard("Test Bear", "main");
        deck.addCard("Test Golem", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class DividedDamageTest : public ::testing::Test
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
        for (const auto &script : kRealScripts) {
            const QString text = realScript(QString::fromLatin1(script[0]));
            if (!text.isEmpty()) {
                server.library.addScript(script[1], text);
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

    static Response::ResponseCode divide(Server_Player *player, unsigned promptId, const QList<int> &amounts)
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

TEST_F(DividedDamageTest, SplitAmongCardsAndPlayerThenUndo)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *golem = put(players[2], "Test Golem", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Split", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    ASSERT_EQ(arrow(players[0], spell, golem), Response::RespOk);
    ASSERT_EQ(arrow(players[0], spell, players[1]), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    ASSERT_NE(game->getPendingResolve(), nullptr);
    const PromptSpec &spec = game->getPendingResolve()->spec;
    EXPECT_EQ(spec.kind, PromptSpec::Divide);
    EXPECT_EQ(spec.total, 5);
    ASSERT_EQ(spec.options.size(), 3);
    EXPECT_EQ(spec.options[0].suggested + spec.options[1].suggested + spec.options[2].suggested, 5); // even default
    EXPECT_EQ(spec.options[0].suggested, 2);
    EXPECT_EQ(spec.options[2].suggested, 1);
    const unsigned id = pendingId();
    EXPECT_EQ(divide(players[0], id, {2, 2, 1}), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Bear"), 1); // 2 damage kills a 2/2
    EXPECT_EQ(golem->getDamage(), 2);
    EXPECT_EQ(life(players[1]), 39);
    EXPECT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 1);
    EXPECT_EQ(golem->getDamage(), 0);
    EXPECT_EQ(life(players[1]), 40);
}

/// #4372: each hit is asked about on its own while the damage is planned. One creature the server can't damage leaves
/// all of it to the players, and the same creature where it isn't hit leaves none.
TEST_F(DividedDamageTest, DamageToEachCreatureIsAllOrNothing)
{
    for (const bool onBoard : {false, true}) {
        SCOPED_TRACE(onBoard);
        delete game;
        startGame();
        Server_Card *golem = put(players[2], "Test Golem", ZoneNames::TABLE);
        Server_Card *phantom = put(players[1], "Test Phantom", ZoneNames::TABLE);
        Server_Card *unchained = put(players[2], "Test Unchained", ZoneNames::TABLE);
        Server_Card *rock = put(players[1], "Test Rock", onBoard ? ZoneNames::TABLE : ZoneNames::GRAVE);
        const auto counters = [](const Server_Card *card) {
            return card->getCounter(card->counterIdForType(QStringLiteral("P1P1")));
        };
        ASSERT_TRUE(phantom->setCounterByType(QStringLiteral("P1P1"), 5));
        ASSERT_TRUE(unchained->setCounterByType(QStringLiteral("P1P1"), 5));
        Server_Card *spell = put(players[0], "Test Act", ZoneNames::STACK);
        GameEventStorage ges;
        resolve(players[0], spell, ges);
        EXPECT_EQ(refusalOf(ges).contains(QStringLiteral("Test Rock")), onBoard) << refusalOf(ges).toStdString();
        EXPECT_EQ(golem->getDamage(), onBoard ? 0 : 3);
        EXPECT_EQ(counters(phantom), onBoard ? 5 : 4);
        EXPECT_EQ(counters(unchained), onBoard ? 5 : 2);
        EXPECT_EQ(phantom->getDamage() + unchained->getDamage() + rock->getDamage(), 0);
    }
}

TEST_F(DividedDamageTest, DividedDamageIsAllOrNothing)
{
    for (const bool aimedAtRock : {false, true}) {
        SCOPED_TRACE(aimedAtRock);
        delete game;
        startGame();
        Server_Card *golem = put(players[2], "Test Golem", ZoneNames::TABLE);
        Server_Card *rock = put(players[1], "Test Rock", ZoneNames::TABLE);
        Server_Card *spell = put(players[0], "Test Split", ZoneNames::STACK);
        ASSERT_EQ(arrow(players[0], spell, golem), Response::RespOk);
        ASSERT_EQ(arrow(players[0], spell, players[1]), Response::RespOk);
        if (aimedAtRock) {
            ASSERT_EQ(arrow(players[0], spell, rock), Response::RespOk);
        }
        GameEventStorage ges;
        resolve(players[0], spell, ges);
        ASSERT_NE(game->getPendingResolve(), nullptr) << refusalOf(ges).toStdString();
        divide(players[0], pendingId(), aimedAtRock ? QList<int>{3, 1, 1} : QList<int>{3, 2});
        EXPECT_EQ(game->getPendingResolve(), nullptr);
        EXPECT_EQ(golem->getDamage(), aimedAtRock ? 0 : 3);
        EXPECT_EQ(life(players[1]), aimedAtRock ? 40 : 38);
        EXPECT_EQ(rock->getDamage(), 0);
    }
}

TEST_F(DividedDamageTest, BadSplitsChangeNothing)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Split", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    ASSERT_EQ(arrow(players[0], spell, players[2]), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    const unsigned id = pendingId();
    ASSERT_NE(id, 0u);
    EXPECT_EQ(divide(players[0], id, {3, 3}), Response::RespContextError); // sums to 6
    EXPECT_EQ(divide(players[0], id, {4, 0}), Response::RespContextError); // zero for a target
    EXPECT_EQ(divide(players[0], id, {5}), Response::RespContextError);    // wrong count
    EXPECT_EQ(divide(players[1], id, {3, 2}), Response::RespFunctionNotAllowed); // not the caster
    EXPECT_EQ(pendingId(), id);
    EXPECT_EQ(life(players[2]), 40);
    EXPECT_EQ(divide(players[0], id, {4, 1}), Response::RespOk);
    EXPECT_EQ(life(players[2]), 39);
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Bear"), 1);
}

TEST_F(DividedDamageTest, OneTargetTakesItAllWithoutAsking)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Split", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, players[1]), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(life(players[1]), 35);
}

TEST_F(DividedDamageTest, UnreadableTotalStaysManual)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Bad Split", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, players[1]), Response::RespOk);
    GameEventStorage ges;
    EXPECT_EQ(resolve(players[0], spell, ges), Response::RespContextError);
    EXPECT_EQ(life(players[1]), 40);
}

TEST_F(DividedDamageTest, SupportCheck)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse(
                  "SP$ DealDamage | ValidTgts$ Any | TargetMax$ 2 | NumDmg$ 2 | DividedAsYouChoose$ 2")),
              QStringList{});
    EXPECT_TRUE(checkAbilityLink(ScriptAbility::parse("SP$ DealDamage | Defined$ You | NumDmg$ 2 | DividedAsYouChoose$ 2"))
                    .contains("param:DealDamage.DividedAsYouChoose"));
}

} // namespace

#define NEED_SCRIPTS()                                                                                                     if (realScript("a/arc_lightning.txt").isEmpty()) {                                                                         GTEST_SKIP() << "FORGE_CARDSFOLDER not set";                                                                       }

TEST_F(DividedDamageTest, ArcLightningSplitRefusedThenAcceptedThenUndo)
{
    NEED_SCRIPTS();
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Arc Lightning", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    ASSERT_EQ(arrow(players[0], spell, players[2]), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    const unsigned id = pendingId();
    ASSERT_NE(id, 0u);
    EXPECT_EQ(game->getPendingResolve()->spec.total, 3);
    EXPECT_EQ(divide(players[0], id, {2, 2}), Response::RespContextError); // 4 is not 3
    EXPECT_EQ(divide(players[0], id, {3, 0}), Response::RespContextError); // every target takes at least 1
    EXPECT_EQ(life(players[2]), 40);
    EXPECT_EQ(divide(players[0], id, {2, 1}), Response::RespOk);
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Bear"), 1);
    EXPECT_EQ(life(players[2]), 39);
    EXPECT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 1);
    EXPECT_EQ(life(players[2]), 40);
}

TEST_F(DividedDamageTest, DamageMapChainHungryFlamesThenUndo)
{
    NEED_SCRIPTS();
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Hungry Flames", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    ASSERT_EQ(arrow(players[0], spell, players[2]), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Bear"), 1); // 3 damage to the creature
    EXPECT_EQ(life(players[2]), 38);                                 // 2 damage to the player
    EXPECT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 1);
    EXPECT_EQ(life(players[2]), 40);
}

TEST_F(DividedDamageTest, DamageMapSupportCheck)
{
    NEED_SCRIPTS();
    for (const char *name : {"Arc Lightning", "Hungry Flames"}) {
        const auto found = server.library.find(QString::fromLatin1(name));
        ASSERT_NE(found.script, nullptr);
        for (const rules::CardFace &face : found.script->faces) {
            for (const auto &ability : rules::checkSupport(face).abilities) {
                EXPECT_TRUE(ability.reasons.isEmpty()) << name << ": " << ability.reasons.join(",").toStdString();
            }
        }
    }
}
