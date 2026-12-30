/** @file train_t8_580_creatures_that_need_companions_to_attack_or_test.cpp
 *  @brief t8-580: creatures that need companions to attack or block (can't attack alone, unless N other creatures,
 *         greater power, a color) and MustBeBlockedByAll:<valid>. Made-up cards.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_combat_restrictions.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QFile>
#include <QList>
#include <QProcessEnvironment>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_concede.pb.h>
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_create_token.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_declare_blocker.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/command_set_designation.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_combat_changed.pb.h>
#include <libcockatrice/protocol/pb/event_delete_arrow.pb.h>
#include <libcockatrice/protocol/pb/event_game_joined.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_game_state_changed.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/combat_restriction.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/untap_other_static.h>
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
    void sendProtocolItem(const GameEventContainer &container) override
    {
        for (const GameEvent &event : container.event_list()) {
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                notices.append(event.GetExtension(Event_GameLogNotice::ext).notice_type());
            }
        }
    }
    QList<int> notices;
    void sendProtocolItem(const RoomEvent &) override
    {
    }
};

/// A server with a card script library, as Servatrice has when game/forge_cardsfolder is set.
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
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"shade", "Name:Test Shade\nManaCost:1 B\nTypes:Creature Shade\nPT:1/1\n"},
    {"imp", "Name:Test Imp\nManaCost:1 R\nTypes:Creature Imp\nPT:1/1\n"},
    {"giant", "Name:Test Giant\nManaCost:3 G\nTypes:Creature Giant\nPT:4/4\n"},
    {"wall", "Name:Test Wall\nManaCost:1 W\nTypes:Creature Wall\nPT:0/4\n"},
    {"flunkies",
     "Name:Test Flunkies\nManaCost:2 R\nTypes:Creature Goblin\nPT:3/3\nK:CARDNAME can't attack or block alone.\n"},
    {"attackalone",
     "Name:Test Attack Alone\nManaCost:2 R\nTypes:Creature Goblin\nPT:3/3\nK:CARDNAME can't attack alone.\n"},
    {"blockalone",
     "Name:Test Block Alone\nManaCost:2 R\nTypes:Creature Goblin\nPT:3/3\nK:CARDNAME can't block alone.\n"},
    {"conscripts", "Name:Test Conscripts\nManaCost:2 R\nTypes:Creature Orc\nPT:3/1\n"
                   "K:CARDNAME can't attack unless at least two other creatures attack.\n"
                   "K:CARDNAME can't block unless at least two other creatures block.\n"},
    {"okk", "Name:Test Okk\nManaCost:3 R\nTypes:Creature Goblin\nPT:3/3\n"
            "K:CARDNAME can't attack unless a creature with greater power also attacks.\n"
            "K:CARDNAME can't block unless a creature with greater power also blocks.\n"},
    {"puma", "Name:Test Puma\nManaCost:1 G\nTypes:Creature Cat\nPT:2/2\nK:CARDNAME can't attack unless a black or "
             "green creature also attacks.\n"},
    {"priest", "Name:Test Priest\nManaCost:1 W\nTypes:Creature Human\nPT:1/1\nK:MustBeBlockedByAll:Creature.Wall:All "
               "Walls able to block CARDNAME do so.\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Bear", "Test Bear", "Test Bear", "Test Shade", "Test Imp", "Test Giant", "Test Wall",
                             "Test Flunkies", "Test Attack Alone", "Test Block Alone", "Test Conscripts", "Test Okk",
                             "Test Puma", "Test Priest", "Test Priest"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class RestrictionTest : public ::testing::Test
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

    void startGame(bool automate = true, bool commanderRules = false)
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
                          .commanderRules = commanderRules,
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
        ASSERT_EQ(game->getActivePlayer(), 0);
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from hand or library to the battlefield.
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
                            // A permanent a test puts onto the battlefield counts as having been there since the
                            // turn began (CR 302.6); the summoning-sickness issue has its own test.
                            moved->setSummoningSick(false);
                            return moved;
                        }
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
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
};

} // namespace

namespace
{
bool anyIssueContains(const QList<CombatIssue> &list, const QString &text)
{
    for (const CombatIssue &issue : list) {
        if (issue.reason.contains(text)) {
            return true;
        }
    }
    return false;
}

rules::CardFace faceNamed(const rules::CardScriptLibrary &library, const char *name)
{
    const auto found = library.find(QString::fromLatin1(name));
    return found && !found.script->faces.isEmpty() ? found.script->faces.first() : rules::CardFace();
}
} // namespace

TEST_F(RestrictionTest, FlunkiesCantAttackAloneButMayWithAnotherAttacker)
{
    startGame();
    Server_Card *flunkies = put(players[0], "Test Flunkies");
    Server_Card *bear = put(players[0], "Test Bear");
    const auto alone = issues({attack(flunkies, 0, 1)});
    EXPECT_TRUE(anyIssueContains(alone, "can't attack")) << alone.size();
    EXPECT_TRUE(issues({attack(flunkies, 0, 1), attack(bear, 0, 1)}).isEmpty());
}

TEST_F(RestrictionTest, FlunkiesCantBlockAloneButMayWithAnotherBlocker)
{
    startGame();
    Server_Card *flunkies = put(players[0], "Test Flunkies");
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *theirs = put(players[1], "Test Bear");
    const auto alone = issues({attack(theirs, 1, 0, {{0, flunkies}})});
    ASSERT_EQ(alone.size(), 1);
    EXPECT_EQ(alone[0].cardId, flunkies->getId());
    EXPECT_TRUE(alone[0].reason.contains("can't block"));
    EXPECT_TRUE(issues({attack(theirs, 1, 0, {{0, flunkies}, {0, bear}})}).isEmpty());
}

TEST_F(RestrictionTest, AttackOnlyAndBlockOnlyVariantsRestrictOneSide)
{
    startGame();
    Server_Card *attackAlone = put(players[0], "Test Attack Alone");
    Server_Card *blockAlone = put(players[0], "Test Block Alone");
    Server_Card *theirs = put(players[1], "Test Bear");
    EXPECT_TRUE(anyIssueContains(issues({attack(attackAlone, 0, 1)}), "can't attack"));
    EXPECT_TRUE(issues({attack(theirs, 1, 0, {{0, attackAlone}})}).isEmpty());
    EXPECT_TRUE(anyIssueContains(issues({attack(theirs, 1, 0, {{0, blockAlone}})}), "can't block"));
    EXPECT_TRUE(issues({attack(blockAlone, 0, 1)}).isEmpty());
}

TEST_F(RestrictionTest, ConscriptsNeedTwoOtherAttackersOrBlockers)
{
    startGame();
    Server_Card *conscripts = put(players[0], "Test Conscripts");
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *shade = put(players[0], "Test Shade");
    EXPECT_FALSE(issues({attack(conscripts, 0, 1), attack(bear, 0, 1)}).isEmpty());
    EXPECT_TRUE(issues({attack(conscripts, 0, 1), attack(bear, 0, 1), attack(shade, 0, 1)}).isEmpty());
    Server_Card *theirs = put(players[1], "Test Bear");
    EXPECT_FALSE(issues({attack(theirs, 1, 0, {{0, conscripts}, {0, bear}})}).isEmpty());
    EXPECT_TRUE(issues({attack(theirs, 1, 0, {{0, conscripts}, {0, bear}, {0, shade}})}).isEmpty());
}

TEST_F(RestrictionTest, OkkNeedsACompanionWithGreaterPower)
{
    startGame();
    Server_Card *okk = put(players[0], "Test Okk");
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *giant = put(players[0], "Test Giant");
    EXPECT_FALSE(issues({attack(okk, 0, 1), attack(bear, 0, 1)}).isEmpty());
    EXPECT_TRUE(issues({attack(okk, 0, 1), attack(bear, 0, 1)}).size() == 1);
    EXPECT_TRUE(issues({attack(okk, 0, 1), attack(giant, 0, 1)}).isEmpty());
    Server_Card *theirs = put(players[1], "Test Bear");
    EXPECT_FALSE(issues({attack(theirs, 1, 0, {{0, okk}, {0, bear}})}).isEmpty());
    EXPECT_TRUE(issues({attack(theirs, 1, 0, {{0, okk}, {0, giant}})}).isEmpty());
}

TEST_F(RestrictionTest, PumaNeedsABlackOrGreenCompanion)
{
    startGame();
    Server_Card *puma = put(players[0], "Test Puma");
    Server_Card *imp = put(players[0], "Test Imp");
    Server_Card *shade = put(players[0], "Test Shade");
    Server_Card *bear = put(players[0], "Test Bear");
    EXPECT_TRUE(anyIssueContains(issues({attack(puma, 0, 1), attack(imp, 0, 1)}), "can't attack"));
    EXPECT_TRUE(issues({attack(puma, 0, 1), attack(imp, 0, 1), attack(shade, 0, 1)}).isEmpty());
    EXPECT_TRUE(issues({attack(puma, 0, 1), attack(bear, 0, 1)}).isEmpty());
}

TEST_F(RestrictionTest, MarblePriestFlagsOnlyAbleWallsThatDontBlock)
{
    startGame();
    Server_Card *priest = put(players[0], "Test Priest");
    Server_Card *wall = put(players[1], "Test Wall");
    Server_Card *bear = put(players[1], "Test Bear");
    const auto flagged = issues({attack(priest, 0, 1, {{1, bear}})}, true);
    ASSERT_EQ(flagged.size(), 1);
    EXPECT_EQ(flagged[0].cardId, wall->getId());
    EXPECT_TRUE(issues({attack(priest, 0, 1, {{1, wall}})}, true).isEmpty());
    EXPECT_TRUE(issues({attack(priest, 0, 1, {{1, wall}, {1, bear}})}, true).isEmpty());
}

TEST_F(RestrictionTest, PrintedLinesBecomeStatics)
{
    startGame();
    for (const char *name : {"Test Flunkies", "Test Attack Alone", "Test Block Alone", "Test Puma", "Test Priest"}) {
        EXPECT_EQ(faceNamed(server.library, name).statics.size(), 1) << name;
    }
    EXPECT_EQ(faceNamed(server.library, "Test Conscripts").statics.size(), 2);
    EXPECT_EQ(faceNamed(server.library, "Test Okk").statics.size(), 2);
}

TEST_F(RestrictionTest, BlockVerdictDoesNotBarACompanionBlockerJudgedAlone)
{
    // declareBlocker judges one blocker at a time; the companions are checked as advisory issues instead.
    startGame();
    Server_Card *flunkies = put(players[0], "Test Flunkies");
    Server_Card *conscripts = put(players[0], "Test Conscripts");
    Server_Card *okk = put(players[0], "Test Okk");
    Server_Card *theirs = put(players[1], "Test Bear");
    const CombatAttack theAttack = attack(theirs, 1, 0);
    for (const Server_Card *blocker : {flunkies, conscripts, okk}) {
        EXPECT_NE(blockVerdict(game, server.library, theAttack, theirs, blocker).kind, BlockVerdict::Illegal)
            << blocker->getName().toStdString();
    }
}

TEST_F(RestrictionTest, AnotherDefendersBlockerDoesNotSatisfyBlockCompanions)
{
    startGame();
    Server_Card *flunkies = put(players[0], "Test Flunkies");
    Server_Card *otherBlocker = put(players[2], "Test Bear");
    Server_Card *theirs = put(players[1], "Test Bear");
    Server_Card *theirs2 = put(players[1], "Test Giant");
    EXPECT_TRUE(anyIssueContains(
        issues({attack(theirs, 1, 0, {{0, flunkies}}), attack(theirs2, 1, 2, {{2, otherBlocker}})}), "can't block"));
}

TEST_F(RestrictionTest, FilteredAllMustBlockExcusesACreatureBlockingAnotherRequiredAttacker)
{
    startGame();
    Server_Card *priest = put(players[0], "Test Priest");
    Server_Card *priest2 = put(players[0], "Test Priest");
    Server_Card *wall = put(players[1], "Test Wall");
    // The wall blocks the second priest, so it need not also block the first (CR 509.1c).
    const auto list = issues({attack(priest, 0, 1), attack(priest2, 0, 1, {{1, wall}})}, true);
    for (const CombatIssue &issue : list) {
        EXPECT_NE(issue.cardId, wall->getId()) << issue.reason.toStdString();
    }
}
