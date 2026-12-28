/** @file t8_621_player_readers_and_player_counts_test.cpp
 *  @brief T8-621: player targets the readers refused: radiation as `RAD`, a single `ExistingCounter` pick on a
 *         permanent or player, and a card-or-player prevention Effect with `ForgetOnMoved$`. Made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_create_counter.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{

class QuietRng : public RNG_Abstract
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

const char *kRadCure = "SP$ RemoveCounter | ValidTgts$ Player | CounterType$ RAD | CounterNum$ All";
const char *kModule = "SP$ PutCounter | ValidTgts$ Permanent,Player | CounterType$ ExistingCounter | CounterNum$ 1";
const char *kGrace =
    "Name:Test Grace\nManaCost:W\nTypes:Instant\n"
    "A:SP$ ChooseSource | Choices$ Card,Emblem | SubAbility$ DBEffect\n"
    "SVar:DBEffect:DB$ Effect | ValidTgts$ Any | ReplacementEffects$ GraceDamage | ForgetOnMoved$ Battlefield | "
    "RememberObjects$ Targeted | SubAbility$ DBGainLife\n"
    "SVar:GraceDamage:Event$ DamageDone | ValidTarget$ Card.IsRemembered,Player.IsRemembered | "
    "ValidSource$ Card.ChosenCardStrict,Emblem.ChosenCard | ReplaceWith$ GraceDmg | PreventionEffect$ True | "
    "Description$ Prevent the next 3 damage.\n"
    "SVar:GraceDmg:DB$ ReplaceDamage | Amount$ ShieldAmount\n"
    "SVar:DBGainLife:DB$ GainLife | LifeAmount$ 3\n"
    "SVar:ShieldAmount:Number$3\n";
const char *kKit = "Name:Test Kit\nManaCost:1\nTypes:Artifact\n"
                   "A:AB$ Charm | Cost$ 1 T | Choices$ DBDraw,DBCure | ChoiceRestriction$ ThisGame\n"
                   "SVar:DBDraw:DB$ Draw\n"
                   "SVar:DBCure:DB$ RemoveCounter | ValidTgts$ Player | CounterType$ RAD | CounterNum$ All | "
                   "SubAbility$ DBSacSelf\n"
                   "SVar:DBSacSelf:DB$ Sacrifice\n";

const std::pair<const char *, std::string> kScripts[] = {
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"bolt", "Name:Test Bolt\nManaCost:R\nTypes:Instant\nA:SP$ DealDamage | ValidTgts$ Any | NumDmg$ 3\n"},
    {"radcure", std::string("Name:Test Rad Cure\nManaCost:B\nTypes:Sorcery\nA:") + kRadCure + "\n"},
    {"module", std::string("Name:Test Module\nManaCost:G\nTypes:Sorcery\nA:") + kModule + "\n"},
    {"grace", kGrace},
};

QStringList reasonsOf(const char *text)
{
    const rules::CardScript script = rules::CardScript::parse(QString::fromUtf8(text));
    const rules::FaceSupport support = rules::checkSupport(script.faces.first());
    QStringList reasons = support.vetoReasons;
    for (const rules::AbilitySupport &ability : support.abilities) {
        reasons.append(ability.reasons);
    }
    return reasons;
}

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 12; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (const char *name : {"Test Rad Cure", "Test Module", "Test Grace", "Test Bolt"}) {
        for (int i = 0; i < 3; ++i) {
            deck.addCard(name, "main");
        }
    }
    return deck.writeToString_Native().toStdString();
}

class T8621PlayerReadersTest : public ::testing::Test
{
protected:
    QuietRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text.c_str());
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

    void startGame(bool commander = false, bool automate = true)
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
                          .commanderRules = commander,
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

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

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

    static void setCounter(Server_Player *controller, Server_Card *card, const char *type, int value)
    {
        Command_SetCardCounter cmd;
        cmd.set_zone(ZoneNames::TABLE);
        cmd.set_card_id(card->getId());
        cmd.set_counter_type(type);
        cmd.set_counter_value(value);
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(controller->cmdSetCardCounter(cmd, rc, ges), Response::RespOk);
    }

    static int countOf(const Server_Card *card, const char *type)
    {
        return card->getCounter(card->counterIdForType(QString::fromLatin1(type)));
    }

    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *from, const Server_Card *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(from->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(from->getId());
        cmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(target->getZone()->getName().toStdString());
        cmd.set_target_card_id(target->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    static QString refusalOf(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                const Event_GameLogNotice notice = event.GetExtension(Event_GameLogNotice::ext);
                if (notice.notice_type() == Event_GameLogNotice::RESOLVE_REFUSED) {
                    return QString::fromStdString(notice.reason());
                }
            }
        }
        return {};
    }
};

Response::ResponseCode arrowToPlayer(Server_Player *player, const Server_Card *spell, Server_Player *target)
{
    Command_CreateArrow cmd;
    cmd.set_start_player_id(spell->getZone()->getPlayer()->getPlayerId());
    cmd.set_start_zone(ZoneNames::STACK);
    cmd.set_start_card_id(spell->getId());
    cmd.set_target_player_id(target->getPlayerId());
    ResponseContainer rc(0);
    GameEventStorage ges;
    return player->cmdCreateArrow(cmd, rc, ges);
}

void setPlayerCounter(Server_Player *p, const QString &name, int value)
{
    Command_CreateCounter create;
    create.set_counter_name(name.toStdString());
    create.mutable_counter_color()->set_r(1);
    create.mutable_counter_color()->set_g(1);
    create.mutable_counter_color()->set_b(1);
    create.set_radius(20);
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(p->cmdCreateCounter(create, rc, ges), Response::RespOk);
    for (const Server_Counter *counter : p->getCounters()) {
        if (counter->getName() == name) {
            p->changeCounter(counter->getId(), value, ges);
        }
    }
}

int playerCounterValue(const Server_Player *p, const QString &name)
{
    for (const Server_Counter *counter : p->getCounters()) {
        if (counter->getName() == name) {
            return counter->getCount();
        }
    }
    return -1;
}

Response::ResponseCode pickKey(Server_Game *game, Server_Player *chooser, const QString &key)
{
    GameEventStorage ges;
    Command_PromptResponse cmd;
    cmd.set_prompt_id(game->getPendingResolve()->promptId);
    const auto &options = game->getPendingResolve()->spec.options;
    for (int i = 0; i < options.size(); ++i) {
        if (options[i].key == key) {
            cmd.add_option(unsigned(i));
        }
    }
    ResponseContainer rc(0);
    return chooser->cmdPromptResponse(cmd, rc, ges);
}

Response::ResponseCode pickCard(Server_Game *game, Server_Player *chooser, const Server_Card *card)
{
    Command_PromptResponse cmd;
    cmd.set_prompt_id(game->getPendingResolve()->promptId);
    const auto &options = game->getPendingResolve()->spec.options;
    for (int i = 0; i < options.size(); ++i) {
        if (options[i].cardId == card->getId() && options[i].playerId == card->getZone()->getPlayer()->getPlayerId()) {
            cmd.add_option(unsigned(i));
        }
    }
    ResponseContainer rc(0);
    GameEventStorage ges;
    return chooser->cmdPromptResponse(cmd, rc, ges);
}

int life(Server_Player *player)
{
    return player->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount();
}

TEST(T8621PlayerReadersSupport, RadCountersAreAPlayerCounterKind)
{
    EXPECT_EQ(reasonsOf(kKit), QStringList{});
}

TEST(T8621PlayerReadersSupport, ExistingCounterPickOnPermanentOrPlayerIsSupported)
{
    EXPECT_EQ(rules::checkAbilityLink(rules::ScriptAbility::parse(QString::fromLatin1(kModule))), QStringList{});
}

TEST(T8621PlayerReadersSupport, ExistingCounterPickStillRefusesSeveralTargets)
{
    EXPECT_NE(rules::checkAbilityLink(
                  rules::ScriptAbility::parse(QString::fromLatin1(kModule) + QStringLiteral(" | TargetMax$ 2"))),
              QStringList{});
}

TEST(T8621PlayerReadersSupport, CardOrPlayerShieldWithForgetOnMovedIsSupported)
{
    EXPECT_EQ(reasonsOf(kGrace), QStringList{});
}

TEST_F(T8621PlayerReadersTest, TargetedPlayerLosesAllRadCountersAndUndoes)
{
    startGame();
    setPlayerCounter(players[1], QStringLiteral("radiation"), 3);
    setPlayerCounter(players[1], QStringLiteral("energy"), 2);
    Server_Card *spell = put(players[0], "Test Rad Cure", ZoneNames::STACK);
    ASSERT_EQ(arrowToPlayer(players[0], spell, players[1]), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(playerCounterValue(players[1], QStringLiteral("radiation")), 0);
    EXPECT_EQ(playerCounterValue(players[1], QStringLiteral("energy")), 2);
    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_EQ(playerCounterValue(players[1], QStringLiteral("radiation")), 3);
}

TEST_F(T8621PlayerReadersTest, PermanentWithOneKindGetsAnotherWithoutAsking)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    setCounter(players[0], bear, "+1/+1", 2);
    Server_Card *spell = put(players[0], "Test Module", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(countOf(bear, "+1/+1"), 3);
    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_EQ(countOf(bear, "+1/+1"), 2);
}

TEST_F(T8621PlayerReadersTest, PermanentWithTwoKindsAsksWhichOne)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    setCounter(players[0], bear, "+1/+1", 2);
    setCounter(players[0], bear, "charge", 1);
    Server_Card *spell = put(players[0], "Test Module", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(pickKey(game, players[0], QStringLiteral("charge")), Response::RespOk);
    EXPECT_EQ(countOf(bear, "charge"), 2);
    EXPECT_EQ(countOf(bear, "+1/+1"), 2);
    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_EQ(countOf(bear, "charge"), 1);
}

TEST_F(T8621PlayerReadersTest, PlayerWithTwoKindsAsksWhichOne)
{
    startGame();
    setPlayerCounter(players[1], QStringLiteral("energy"), 2);
    setPlayerCounter(players[1], QStringLiteral("poison"), 1);
    Server_Card *spell = put(players[0], "Test Module", ZoneNames::STACK);
    ASSERT_EQ(arrowToPlayer(players[0], spell, players[1]), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(pickKey(game, players[0], QStringLiteral("poison")), Response::RespOk);
    EXPECT_EQ(playerCounterValue(players[1], QStringLiteral("poison")), 2);
    EXPECT_EQ(playerCounterValue(players[1], QStringLiteral("energy")), 2);
    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_EQ(playerCounterValue(players[1], QStringLiteral("poison")), 1);
}

TEST_F(T8621PlayerReadersTest, PlayerWithOneKindGetsAnotherWithoutAsking)
{
    startGame();
    setPlayerCounter(players[1], QStringLiteral("experience"), 1);
    Server_Card *spell = put(players[0], "Test Module", ZoneNames::STACK);
    ASSERT_EQ(arrowToPlayer(players[0], spell, players[1]), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(playerCounterValue(players[1], QStringLiteral("experience")), 2);
}

TEST_F(T8621PlayerReadersTest, ShieldOnAPlayerPreventsTheChosenSourceAndUndoes)
{
    startGame();
    Server_Card *bolt = put(players[1], "Test Bolt", ZoneNames::STACK);
    Server_Card *grace = put(players[0], "Test Grace", ZoneNames::STACK);
    ASSERT_EQ(arrowToPlayer(players[0], grace, players[0]), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], grace, ges), Response::RespOk) << refusalOf(ges).toStdString();
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(pickCard(game, players[0], bolt), Response::RespOk);
    EXPECT_EQ(life(players[0]), 43);
    ASSERT_EQ(game->preventShieldOf(players[0]->getPlayerId(), -1, bolt), 3) << game->getEotBuffs().size();
    ASSERT_EQ(arrowToPlayer(players[1], bolt, players[0]), Response::RespOk);
    GameEventStorage hit;
    ASSERT_EQ(resolve(players[1], bolt, hit), Response::RespOk) << refusalOf(hit).toStdString();
    EXPECT_EQ(life(players[0]), 43);
    EXPECT_EQ(game->preventShieldOf(players[0]->getPlayerId(), -1, bolt), 0); // used up, not "3 off each hit"
    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[1], undone), Response::RespOk);
    EXPECT_EQ(game->preventShieldOf(players[0]->getPlayerId(), -1, bolt), 3);
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_EQ(life(players[0]), 40);
    EXPECT_EQ(game->preventShieldOf(0, -1, bolt), 0);
}

TEST_F(T8621PlayerReadersTest, ShieldOnACreaturePreventsTheChosenSource)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *bolt = put(players[1], "Test Bolt", ZoneNames::STACK);
    Server_Card *grace = put(players[0], "Test Grace", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], grace, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], grace, ges), Response::RespOk) << refusalOf(ges).toStdString();
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(pickCard(game, players[0], bolt), Response::RespOk);
    ASSERT_EQ(arrow(players[1], bolt, bear), Response::RespOk);
    GameEventStorage hit;
    ASSERT_EQ(resolve(players[1], bolt, hit), Response::RespOk) << refusalOf(hit).toStdString();
    EXPECT_TRUE(T8621PlayerReadersTest::zone(players[0], ZoneNames::TABLE)->getCards().contains(bear));
}
} // namespace
