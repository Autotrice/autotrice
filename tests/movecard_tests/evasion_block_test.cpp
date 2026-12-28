/** @file evasion_block_test.cpp
 *  @brief Tests for fear, intimidate, skulk and horsemanship on blocks (on top of ILLEGAL-BLOCKS): declareBlocker
 *         refuses a block the server is certain is illegal; force still declares it and it is listed; uncertain
 *         cases only advise. Scripts are made-up cards in Forge syntax.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_combat.h"
#include "game/server_combat_restrictions.h"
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
    {"bear", "Name:Test Bear\nManaCost:1 G\nColors:green\nTypes:Creature Bear\nPT:2/2\n"},
    {"fearful", "Name:Test Fearful\nManaCost:1 B\nColors:black\nTypes:Creature Wraith\nPT:2/2\nK:Fear\n"},
    {"blackguard", "Name:Test Blackguard\nManaCost:1 B\nColors:black\nTypes:Creature Knight\nPT:2/2\n"},
    {"flyer", "Name:Test Flyer\nManaCost:1 B\nColors:black\nTypes:Creature Bird\nPT:2/2\nK:Flying\n"},
    {"golem", "Name:Test Golem\nManaCost:3\nTypes:Artifact Creature Golem\nPT:2/2\n"},
    {"intimid", "Name:Test Intimid\nManaCost:1 R\nColors:red\nTypes:Creature Imp\nPT:2/2\nK:Intimidate\n"},
    {"redguard", "Name:Test Redguard\nManaCost:1 R\nColors:red\nTypes:Creature Goblin\nPT:2/2\n"},
    {"skulker", "Name:Test Skulker\nManaCost:1 B\nTypes:Creature Rogue\nPT:2/2\nK:Skulk\n"},
    {"bigguy", "Name:Test Bigguy\nManaCost:4 G\nTypes:Creature Giant\nPT:3/3\n"},
    {"rider", "Name:Test Rider\nManaCost:2 W\nTypes:Creature Knight\nPT:2/2\nK:Horsemanship\n"},
    {"mount", "Name:Test Mount\nManaCost:2 W\nTypes:Creature Knight\nPT:2/2\nK:Horsemanship\n"},
    {"shade", "Name:Test Shade\nManaCost:1 B\nColors:black\nTypes:Creature Shade\nPT:2/2\nK:Shadow\nK:Haste\n"},
    {"loopa", "Name:Test Loop A\nManaCost:2\nTypes:Enchantment\n"
              "S:Mode$ Continuous | Affected$ Creature.withHaste | AddKeyword$ Vigilance\n"},
    {"loopb", "Name:Test Loop B\nManaCost:2\nTypes:Enchantment\n"
              "S:Mode$ Continuous | Affected$ Creature.withVigilance | AddKeyword$ Haste\n"},
    {"lurebear", "Name:Test Lure Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\nS:Mode$ MustBlock | ValidCreature$ "
                 "Card.Self | Description$ CARDNAME blocks each combat if able.\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Test Bear", "Test Bear", "Test Fearful", "Test Flyer", "Test Blackguard", "Test Golem", "Test Intimid",
          "Test Redguard", "Test Skulker", "Test Bigguy", "Test Rider", "Test Mount", "Test Lure Bear",
          "Test Loop A", "Test Loop B", "Test Shade"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 18; ++i) {
        deck.addCard("Test Bear", "main");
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

QList<Event_CombatChanged> combatEventsOf(const GameEventStorage &ges)
{
    QList<Event_CombatChanged> result;
    for (const auto *item : ges.getGameEventList()) {
        if (item->getGameEvent().HasExtension(Event_CombatChanged::ext)) {
            result.append(item->getGameEvent().GetExtension(Event_CombatChanged::ext));
        }
    }
    return result;
}

constexpr int kDeclareAttackers = 5;
constexpr int kDeclareBlockers = 6;
constexpr int kMain1 = 3;
constexpr int kMain2 = 9;

class CombatTest : public ::testing::Test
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
                            return moved;
                        }
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static Response::ResponseCode declare(Server_Player *player,
                                          const Server_Card *card,
                                          int defenderPlayer,
                                          GameEventStorage &ges,
                                          int defenderCard = -1,
                                          bool force = false,
                                          bool remove = false)
    {
        Command_DeclareAttacker cmd;
        cmd.set_card_id(card->getId());
        cmd.set_defender_player_id(defenderPlayer);
        cmd.set_defender_card_id(defenderCard);
        cmd.set_force(force);
        cmd.set_remove(remove);
        ResponseContainer rc(0);
        return player->cmdDeclareAttacker(cmd, rc, ges);
    }

    static Response::ResponseCode confirm(Server_Player *player, GameEventStorage &ges, bool unconfirm = false)
    {
        Command_ConfirmCombat cmd;
        cmd.set_step(Command_ConfirmCombat::ATTACKERS);
        cmd.set_unconfirm(unconfirm);
        ResponseContainer rc(0);
        return player->cmdConfirmCombat(cmd, rc, ges);
    }

    static Response::ResponseCode block(Server_Player *player,
                                        const Server_Card *card,
                                        int attackerPlayer,
                                        int attackerCard,
                                        GameEventStorage &ges,
                                        bool force = false,
                                        bool remove = false)
    {
        Command_DeclareBlocker cmd;
        cmd.set_card_id(card->getId());
        cmd.set_attacker_player_id(attackerPlayer);
        cmd.set_attacker_card_id(attackerCard);
        cmd.set_force(force);
        cmd.set_remove(remove);
        ResponseContainer rc(0);
        return player->cmdDeclareBlocker(cmd, rc, ges);
    }

    static Response::ResponseCode
    confirmBlocks(Server_Player *player, GameEventStorage &ges, bool unconfirm = false, bool force = false)
    {
        Command_ConfirmCombat cmd;
        cmd.set_step(Command_ConfirmCombat::BLOCKERS);
        cmd.set_unconfirm(unconfirm);
        cmd.set_force(force);
        ResponseContainer rc(0);
        return player->cmdConfirmCombat(cmd, rc, ges);
    }

    /// Declares @p attacker (player 0) at player 1, confirms the attackers and moves to declare blockers.
    void attackAndAdvance(const QList<Server_Card *> &attackers)
    {
        game->setActivePhase(kDeclareAttackers);
        for (Server_Card *card : attackers) {
            declareOk(card);
        }
        GameEventStorage ges;
        ASSERT_EQ(confirm(players[0], ges), Response::RespOk);
        game->setActivePhase(kDeclareBlockers);
        ASSERT_TRUE(game->getCombat().isActive());
    }

    /// Declares @p card against player 1 and expects it to work.
    void declareOk(Server_Card *card, int defender = 1, int defenderCard = -1)
    {
        GameEventStorage ges;
        ASSERT_EQ(declare(players[0], card, defender, ges, defenderCard), Response::RespOk);
    }

    int attackCount() const
    {
        return game->getCombat().getAttacks().size();
    }
};

} // namespace

namespace
{
QString refusalOf(const GameEventStorage &ges)
{
    const auto notices = noticesOf(ges, Event_GameLogNotice::COMBAT_REFUSED);
    return notices.isEmpty() ? QString() : QString::fromStdString(notices.first().reason());
}

bool anyIssueContains(const QList<CombatIssue> &issues, const QString &text)
{
    for (const CombatIssue &issue : issues) {
        if (issue.reason.contains(text)) {
            return true;
        }
    }
    return false;
}
} // namespace

TEST_F(CombatTest, FearOnlyArtifactOrBlackBlock)
{
    startGame();
    Server_Card *fearful = put(players[0], "Test Fearful");
    Server_Card *bear = put(players[1], "Test Bear");
    Server_Card *black = put(players[1], "Test Blackguard");
    Server_Card *golem = put(players[1], "Test Golem");
    attackAndAdvance({fearful});
    GameEventStorage g1, g2, g3;
    EXPECT_EQ(block(players[1], bear, 0, fearful->getId(), g1), Response::RespContextError);
    EXPECT_EQ(block(players[1], black, 0, fearful->getId(), g2), Response::RespOk);
    EXPECT_EQ(block(players[1], golem, 0, fearful->getId(), g3), Response::RespOk);
}

TEST_F(CombatTest, IntimidateNeedsSharedColourOrArtifact)
{
    startGame();
    Server_Card *imp = put(players[0], "Test Intimid");
    Server_Card *bear = put(players[1], "Test Bear");
    Server_Card *red = put(players[1], "Test Redguard");
    Server_Card *golem = put(players[1], "Test Golem");
    attackAndAdvance({imp});
    GameEventStorage g1, g2, g3;
    EXPECT_EQ(block(players[1], bear, 0, imp->getId(), g1), Response::RespContextError);
    EXPECT_EQ(block(players[1], red, 0, imp->getId(), g2), Response::RespOk);
    EXPECT_EQ(block(players[1], golem, 0, imp->getId(), g3), Response::RespOk);
}

TEST_F(CombatTest, SkulkRefusesGreaterPower)
{
    startGame();
    Server_Card *skulker = put(players[0], "Test Skulker");
    Server_Card *big = put(players[1], "Test Bigguy");
    Server_Card *bear = put(players[1], "Test Bear");
    attackAndAdvance({skulker});
    GameEventStorage g1, g2;
    EXPECT_EQ(block(players[1], big, 0, skulker->getId(), g1), Response::RespContextError);
    EXPECT_EQ(block(players[1], bear, 0, skulker->getId(), g2), Response::RespOk);
}

TEST_F(CombatTest, HorsemanshipBothWays)
{
    startGame();
    Server_Card *rider = put(players[0], "Test Rider");
    Server_Card *bear = put(players[1], "Test Bear");
    Server_Card *mount = put(players[1], "Test Mount");
    attackAndAdvance({rider});
    GameEventStorage g1, g2;
    EXPECT_EQ(block(players[1], bear, 0, rider->getId(), g1), Response::RespContextError);
    EXPECT_EQ(block(players[1], mount, 0, rider->getId(), g2), Response::RespOk);
}

TEST_F(CombatTest, BlockVerdictIsIllegalWithReason)
{
    startGame();
    Server_Card *fearful = put(players[0], "Test Fearful");
    Server_Card *bear = put(players[1], "Test Bear");
    attackAndAdvance({fearful});
    const CombatAttack *attack = game->getCombat().findAttack(0, fearful->getId());
    ASSERT_NE(attack, nullptr);
    const BlockVerdict v = blockVerdict(game, server.library, *attack, fearful, bear);
    EXPECT_EQ(v.kind, BlockVerdict::Illegal);
    EXPECT_TRUE(v.reason.contains("fear")) << v.reason.toStdString();
}

TEST_F(CombatTest, AutomationOffIsUnknown)
{
    startGame(false);
    Server_Card *fearful = put(players[0], "Test Fearful");
    Server_Card *bear = put(players[1], "Test Bear");
    CombatAttack attack;
    attack.attackerPlayerId = 0;
    attack.attackerCardId = fearful->getId();
    attack.defenderPlayerId = 1;
    EXPECT_EQ(blockVerdict(game, server.library, attack, fearful, bear).kind, BlockVerdict::Unknown);
}

TEST_F(CombatTest, MustBlockIsExcusedWhenEvasionBarsIt)
{
    startGame();
    Server_Card *fearful = put(players[0], "Test Fearful");
    Server_Card *bear = put(players[0], "Test Bear");
    put(players[1], "Test Lure Bear");
    auto issuesOf = [&](Server_Card *attacker) {
        CombatAttack attack;
        attack.attackerPlayerId = 0;
        attack.attackerCardId = attacker->getId();
        attack.defenderPlayerId = 1;
        QStringList result;
        for (const CombatIssue &issue : combatRestrictionIssues(game, server.library, {attack}, true)) {
            result.append(issue.reason);
        }
        return result.join("|");
    };
    EXPECT_TRUE(issuesOf(bear).contains("must block")) << "control: the lure could block the bear";
    EXPECT_FALSE(issuesOf(fearful).contains("must block")) << "fear: the lure is neither black nor an artifact";
}

TEST_F(CombatTest, ForcedIllegalBlockIsListedOnlyForJudgedKeywords)
{
    startGame();
    Server_Card *fearful = put(players[0], "Test Fearful");
    Server_Card *flyer = put(players[0], "Test Flyer");
    Server_Card *bear = put(players[1], "Test Bear");
    Server_Card *bear2 = put(players[1], "Test Bear");
    attackAndAdvance({fearful, flyer});
    GameEventStorage g1, g2;
    EXPECT_EQ(block(players[1], bear, 0, fearful->getId(), g1, true), Response::RespOk);
    EXPECT_EQ(block(players[1], bear2, 0, flyer->getId(), g2, true), Response::RespOk);
    QString fearIssue, flyerIssue;
    for (const CombatIssue &issue : game->getCombat().getIssues()) {
        if (issue.cardId == fearful->getId()) {
            fearIssue += issue.reason;
        } else if (issue.cardId == flyer->getId()) {
            flyerIssue += issue.reason;
        }
    }
    EXPECT_TRUE(fearIssue.contains("can't be made was forced")) << fearIssue.toStdString();
    EXPECT_FALSE(flyerIssue.contains("can't be made was forced")) << flyerIssue.toStdString();
}

/// The attacker's keywords can't be read (a keyword-grant loop that only it starts) while the blocker's can: the
/// blocker's keyword lookup must not wipe the attacker's "unknown", so shadow is left to the players, not judged.
TEST_F(CombatTest, UnreadableAttackerKeywordsLeaveEvasionToThePlayers)
{
    startGame();
    Server_Card *shade = put(players[0], "Test Shade");
    put(players[0], "Test Loop A");
    put(players[0], "Test Loop B");
    Server_Card *bear = put(players[1], "Test Bear");
    attackAndAdvance({shade});
    const CombatAttack *attack = game->getCombat().findAttack(0, shade->getId());
    ASSERT_NE(attack, nullptr);
    bool unknown = false;
    combatKeywordsOf(server.library, shade, &unknown);
    ASSERT_TRUE(unknown) << "control: the attacker's keywords are unreadable";
    bool bearUnknown = true;
    EXPECT_TRUE(combatKeywordsOf(server.library, bear, &bearUnknown).isEmpty());
    EXPECT_FALSE(bearUnknown) << "control: the blocker's keywords are readable";
    EXPECT_TRUE(combatKeywordsOf(server.library, shade).contains("Shadow"));
    EXPECT_NE(blockVerdict(game, server.library, *attack, shade, bear).kind, BlockVerdict::Illegal)
        << "unreadable keywords must not be judged as a certain shadow refusal";
    GameEventStorage ges;
    EXPECT_EQ(block(players[1], bear, 0, shade->getId(), ges), Response::RespOk);
}
