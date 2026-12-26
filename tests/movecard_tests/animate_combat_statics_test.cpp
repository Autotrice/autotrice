/** @file animate_combat_statics_test.cpp
 *  @brief AG2: combat and regenerate statics from animations and grants (23 cards)
 *         Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_cant_actions.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_combat.h"
#include "game/server_combat_restrictions.h"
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
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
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

const char *kScripts[][2] = {
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"compel", "Name:Test Compel\nManaCost:1 R\nTypes:Instant\n"
               "A:SP$ Animate | ValidTgts$ Creature | staticAbilities$ StMust\n"
               "SVar:StMust:Mode$ MustAttack | ValidCreature$ Card.Self\n"},
    {"ward", "Name:Test Ward\nManaCost:1 U\nTypes:Instant\n"
             "A:SP$ Animate | ValidTgts$ Creature | staticAbilities$ StNoBlock\n"
             "SVar:StNoBlock:Mode$ CantBlockBy | ValidAttacker$ Card.Self | ValidBlocker$ Creature\n"},
    {"strip",
     "Name:Test Strip\nManaCost:1 U\nTypes:Instant\nA:SP$ Animate | ValidTgts$ Creature | RemoveAllAbilities$ True\n"},
    {"marshal", "Name:Test Marshal\nManaCost:1 R\nTypes:Enchantment\n"
                "S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddStaticAbility$ MarshalMust\n"
                "SVar:MarshalMust:Mode$ MustAttack | ValidCreature$ Card.Self\n"},
    {"noregen", "Name:Test Noregen\nManaCost:1 B\nTypes:Instant\n"
                "A:SP$ Animate | ValidTgts$ Creature | staticAbilities$ StNoRegen\n"
                "SVar:StNoRegen:Mode$ CantRegenerate | ValidCard$ Card.Self\n"},
    {"nosac", "Name:Test Nosac\nManaCost:1 B\nTypes:Instant\n"
              "A:SP$ Animate | ValidTgts$ Creature | staticAbilities$ StNoSac | Duration$ Permanent\n"
              "SVar:StNoSac:Mode$ CantSacrifice | ValidCard$ Card.Self\n"},
    {"heist", "Name:Test Heist\nManaCost:2 R\nTypes:Instant\n"
              "A:SP$ GainControl | ValidTgts$ Creature | LoseControl$ UntilTheEndOfYourNextTurn | SubAbility$ DBNoSac\n"
              "SVar:DBNoSac:DB$ Animate | Defined$ Targeted | staticAbilities$ StNoSac | "
              "Duration$ UntilTheEndOfYourNextTurn\n"
              "SVar:StNoSac:Mode$ CantSacrifice | ValidCard$ Card.Self\n"},
    {"guard", "Name:Test Guard\nManaCost:1 W\nTypes:Enchantment\n"
              "S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddStaticAbility$ GuardNoSac\n"
              "SVar:GuardNoSac:Mode$ CantSacrifice | ValidCard$ Card.Self | Secondary$ True\n"},
    {"spire", "Name:Test Spire\nManaCost:U R\nTypes:Instant\n"
              "A:SP$ Animate | ValidTgts$ Creature | Power$ 5 | Toughness$ 1 | Types$ Elemental | "
              "staticAbilities$ StFirst\n"
              "SVar:StFirst:Mode$ Continuous | AffectedDefined$ Self | AddKeyword$ First Strike | "
              "Condition$ PlayerTurn\n"},
    {"shield", "Name:Test Shield\nManaCost:G\nTypes:Instant\nA:SP$ Regenerate | ValidTgts$ Creature\n"},
    {"doom", "Name:Test Doom\nManaCost:1 B\nTypes:Instant\nA:SP$ Destroy | ValidTgts$ Creature\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
        for (const char *name : {"Test Compel", "Test Ward", "Test Strip", "Test Marshal", "Test Noregen", "Test Nosac",
                                 "Test Heist", "Test Guard", "Test Spire", "Test Shield", "Test Doom"}) {
            deck.addCard(name, "main");
        }
    }
    return deck.writeToString_Native().toStdString();
}

class AnimateCombatStaticsTest : public ::testing::Test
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
            server.library.addScript(path, text);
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

    static QString noticeText(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                return QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason());
            }
        }
        return {};
    }
    static Response::ResponseCode arrow(Server_Player *player, Server_Card *spell, Server_Card *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(player->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(target->getZone()->getName().toStdString());
        cmd.set_target_card_id(target->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    /// Casts @p spell from P0 on @p target and resolves it.
    Response::ResponseCode cast(const QString &spell, Server_Card *target)
    {
        Server_Card *card = put(players[0], spell, ZoneNames::STACK);
        EXPECT_EQ(arrow(players[0], card, target), Response::RespOk);
        GameEventStorage ges;
        const auto response = resolve(players[0], card, ges);
        EXPECT_EQ(response, Response::RespOk) << noticeText(ges).toStdString();
        return response;
    }

    static CombatAttack attack(const Server_Card *attacker,
                               int attackerPlayer,
                               int defender,
                               QList<QPair<int, const Server_Card *>> blockers = {})
    {
        CombatAttack result;
        result.attackerPlayerId = attackerPlayer;
        result.attackerCardId = attacker->getId();
        result.defenderPlayerId = defender;
        for (const auto &[player, card] : blockers) {
            result.blockers.append({player, card->getId()});
        }
        return result;
    }

    QList<CombatIssue> issues(const QList<CombatAttack> &attacks, bool blockersDeclared = false)
    {
        return combatRestrictionIssues(game, server.library, attacks, blockersDeclared);
    }

    int bears(Server_Player *player, const char *zoneName)
    {
        int n = 0;
        for (const Server_Card *card : zone(player, zoneName)->getCards()) {
            n += card->getName() == "Test Bear" ? 1 : 0;
        }
        return n;
    }
};

TEST_F(AnimateCombatStaticsTest, AnimatedMustAttackIsEnforcedAndUndone)
{
    startGame();
    Server_Card *home = put(players[0], "Test Bear");
    Server_Card *other = put(players[0], "Test Bear");
    EXPECT_TRUE(issues({attack(other, 0, 1)}).isEmpty()) << "nothing forces home yet";
    cast("Test Compel", home);
    ASSERT_EQ(game->getEotBuffs().size(), 1);
    EXPECT_FALSE(game->getEotBuffs()[0].addStatics.isEmpty());
    const auto result = issues({attack(other, 0, 1)});
    ASSERT_EQ(result.size(), 1);
    EXPECT_EQ(result[0].cardId, home->getId());
    EXPECT_TRUE(issues({attack(other, 0, 1), attack(home, 0, 1)}).isEmpty());
    GameEventStorage ges;
    ASSERT_EQ(undoResolve(players[0], ges), Response::RespOk);
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
    EXPECT_TRUE(issues({attack(other, 0, 1)}).isEmpty());
}

TEST_F(AnimateCombatStaticsTest, AnimatedCantBlockByEndsWithTheTurn)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *blocker = put(players[1], "Test Bear");
    EXPECT_TRUE(issues({attack(bear, 0, 1, {{1, blocker}})}, true).isEmpty());
    cast("Test Ward", bear);
    EXPECT_EQ(issues({attack(bear, 0, 1, {{1, blocker}})}, true).size(), 1);
    game->setActivePlayer(1);
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
    EXPECT_TRUE(issues({attack(bear, 0, 1, {{1, blocker}})}, true).isEmpty());
}

TEST_F(AnimateCombatStaticsTest, GrantedCantBlockByFollowsTheGrantor)
{
    startGame();
    Server_Card *home = put(players[0], "Test Bear");
    Server_Card *other = put(players[0], "Test Bear");
    Server_Card *marshal = put(players[0], "Test Marshal");
    ASSERT_NE(marshal, nullptr);
    EXPECT_EQ(issues({attack(other, 0, 1)}).size(), 1) << "the granted MustAttack names home";
    GameEventStorage ges;
    CardToMove move;
    move.set_card_id(marshal->getId());
    EXPECT_EQ(players[0]->moveCard(ges, zone(players[0], ZoneNames::TABLE), {&move}, zone(players[0], ZoneNames::GRAVE),
                                   0, 0),
              Response::RespOk);
    EXPECT_TRUE(issues({attack(other, 0, 1)}).isEmpty()) << "the grant left with its grantor";
    (void)home;
}

TEST_F(AnimateCombatStaticsTest, LaterLoseAllAbilitiesDropsTheLine)
{
    startGame();
    Server_Card *home = put(players[0], "Test Bear");
    Server_Card *other = put(players[0], "Test Bear");
    cast("Test Compel", home);
    ASSERT_EQ(issues({attack(other, 0, 1)}).size(), 1);
    cast("Test Strip", home);
    EXPECT_TRUE(issues({attack(other, 0, 1)}).isEmpty());
}

TEST_F(AnimateCombatStaticsTest, SelfMeansTheReceiver)
{
    startGame();
    Server_Card *home = put(players[0], "Test Bear");
    Server_Card *other = put(players[0], "Test Bear");
    Server_Card *theirs = put(players[1], "Test Bear");
    cast("Test Compel", home);
    const auto result = issues({attack(other, 0, 1)});
    ASSERT_EQ(result.size(), 1);
    EXPECT_EQ(result[0].cardId, home->getId()) << "not the card the spell was cast from";
    for (const CombatIssue &issue : issues({attack(other, 0, 1), attack(theirs, 1, 0)})) {
        EXPECT_FALSE(issue.playerId == 1 && issue.cardId == theirs->getId())
            << "the other player's bear is not compelled";
    }
}

TEST_F(AnimateCombatStaticsTest, AutomationOffGrantsNothing)
{
    startGame(false, false);
    Server_Card *home = put(players[0], "Test Bear");
    Server_Card *other = put(players[0], "Test Bear");
    Server_Card *card = put(players[0], "Test Compel", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], card, home), Response::RespOk);
    GameEventStorage ges;
    resolve(players[0], card, ges);
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
    EXPECT_TRUE(issues({attack(other, 0, 1)}).isEmpty());
}

TEST_F(AnimateCombatStaticsTest, GrantedCantRegenerateStopsTheShield)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear");
    auto shieldThenDestroy = [&] {
        Server_Card *shield = put(players[0], "Test Shield", ZoneNames::STACK);
        ASSERT_EQ(arrow(players[0], shield, bear), Response::RespOk);
        GameEventStorage ges;
        ASSERT_EQ(resolve(players[0], shield, ges), Response::RespOk);
        Server_Card *doom = put(players[0], "Test Doom", ZoneNames::STACK);
        ASSERT_EQ(arrow(players[0], doom, bear), Response::RespOk);
        GameEventStorage ges2;
        ASSERT_EQ(resolve(players[0], doom, ges2), Response::RespOk);
    };
    cast("Test Noregen", bear);
    shieldThenDestroy();
    EXPECT_EQ(bears(players[1], ZoneNames::TABLE), 0);
    EXPECT_EQ(bears(players[1], ZoneNames::GRAVE), 1);
}

TEST_F(AnimateCombatStaticsTest, GrantedCantSacrificeProtectsTheReceiverAndUndoes)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *other = put(players[0], "Test Bear");
    EXPECT_TRUE(serverrules::canSacrifice(bear, false));
    cast("Test Nosac", bear);
    EXPECT_FALSE(serverrules::canSacrifice(bear, false));
    EXPECT_FALSE(serverrules::canSacrifice(bear, true));
    EXPECT_TRUE(serverrules::canSacrifice(other, false)) << "Self is the receiver only";
    GameEventStorage ges;
    ASSERT_EQ(undoResolve(players[0], ges), Response::RespOk);
    EXPECT_TRUE(serverrules::canSacrifice(bear, false));
}

TEST_F(AnimateCombatStaticsTest, ContinuousGrantedCantSacrificeProtectsEachAffectedCreature)
{
    startGame();
    Server_Card *mine = put(players[0], "Test Bear");
    Server_Card *theirs = put(players[1], "Test Bear");
    EXPECT_TRUE(serverrules::canSacrifice(mine, false));
    Server_Card *guard = put(players[0], "Test Guard");
    EXPECT_FALSE(serverrules::canSacrifice(mine, false));
    EXPECT_TRUE(serverrules::canSacrifice(theirs, false)) << "Affected is Creature.YouCtrl";
    EXPECT_TRUE(serverrules::canSacrifice(guard, false)) << "the enchantment is no creature";
}

TEST_F(AnimateCombatStaticsTest, GrantedCantSacrificeFollowsAGainControlInTheSameChainInTheSameChain)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear");
    cast("Test Heist", bear);
    ASSERT_EQ(bear->getZone()->getPlayer(), players[0]);
    EXPECT_FALSE(serverrules::canSacrifice(bear, false));
    bear->setFaceDown(true);
    EXPECT_FALSE(serverrules::canSacrifice(bear, false)) << "a face-down permanent keeps the granted line";
    bear->setFaceDown(false);
    GameEventStorage ges;
    ASSERT_EQ(undoResolve(players[0], ges), Response::RespOk);
    ASSERT_EQ(bear->getZone()->getPlayer(), players[1]);
    EXPECT_TRUE(serverrules::canSacrifice(bear, false));
}

} // namespace

TEST_F(AnimateCombatStaticsTest, PlayerTurnKeywordParsesAndOtherConditionsStayRefused)
{
    const QMap<QString, QString> good = {
        {"StFirst", "Mode$ Continuous | AffectedDefined$ Self | AddKeyword$ First Strike | Condition$ PlayerTurn"}};
    const auto parsed =
        rules::AnimateSpec::parse(rules::ScriptAbility::parse("AB$ Animate | Defined$ Self | Power$ 2 | Toughness$ 1 | "
                                                              "staticAbilities$ StFirst | Types$ Creature,Elemental"),
                                  good);
    EXPECT_TRUE(parsed.isSupported());
    const QMap<QString, QString> bad = {
        {"StFirst", "Mode$ Continuous | AffectedDefined$ Self | AddKeyword$ First Strike | Condition$ Hellbent"}};
    EXPECT_FALSE(rules::AnimateSpec::parse(rules::ScriptAbility::parse("AB$ Animate | Defined$ Self | "
                                                                       "staticAbilities$ StFirst"),
                                           bad)
                     .isSupported());
}

TEST_F(AnimateCombatStaticsTest, PlayerTurnKeywordOnlyOnTheControllersTurnAndUndoes)
{
    startGame();
    const int active = game->getActivePlayer();
    ASSERT_GE(active, 0);
    const int other = (active + 1) % 3;
    Server_Card *mine = put(players[active], "Test Bear");
    Server_Card *theirs = put(players[other], "Test Bear");
    int power = 0, toughness = 0;
    for (Server_Card *target : {mine, theirs}) {
        Server_Card *card = put(players[0], "Test Spire", ZoneNames::STACK);
        ASSERT_EQ(arrow(players[0], card, target), Response::RespOk);
        GameEventStorage ges;
        ASSERT_EQ(resolve(players[0], card, ges), Response::RespOk) << noticeText(ges).toStdString();
    }
    EXPECT_TRUE(game->eotKeywordsOf(active, mine->getId()).contains("First Strike")) << "its controller's turn";
    EXPECT_FALSE(game->eotKeywordsOf(other, theirs->getId()).contains("First Strike")) << "the opponent's turn";
    for (auto [pid, card] : {std::pair<int, Server_Card *>{active, mine}, {other, theirs}}) {
        ASSERT_TRUE(game->eotSetPtOf(pid, card->getId(), power, toughness)) << "the base P/T holds on both turns";
        EXPECT_EQ(power, 5);
        EXPECT_EQ(toughness, 1);
    }
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_FALSE(game->eotSetPtOf(other, theirs->getId(), power, toughness));
    EXPECT_TRUE(game->eotKeywordsOf(active, mine->getId()).contains("First Strike")) << "the first animation stays";
}

TEST_F(AnimateCombatStaticsTest, PlayerTurnKeywordReachesCombatKeywordsOnlyOnTheControllersTurn)
{
    startGame();
    const int active = game->getActivePlayer();
    ASSERT_GE(active, 0);
    const int other = (active + 1) % 3;
    Server_Card *mine = put(players[active], "Test Bear");
    Server_Card *theirs = put(players[other], "Test Bear");
    for (Server_Card *target : {mine, theirs}) {
        Server_Card *card = put(players[0], "Test Spire", ZoneNames::STACK);
        ASSERT_EQ(arrow(players[0], card, target), Response::RespOk);
        GameEventStorage ges;
        ASSERT_EQ(resolve(players[0], card, ges), Response::RespOk) << noticeText(ges).toStdString();
    }
    EXPECT_TRUE(combatKeywordsOf(server.library, mine).contains("First Strike"));
    EXPECT_FALSE(combatKeywordsOf(server.library, theirs).contains("First Strike"));
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_FALSE(combatKeywordsOf(server.library, theirs).contains("First Strike"));
    EXPECT_TRUE(combatKeywordsOf(server.library, mine).contains("First Strike"));
}
