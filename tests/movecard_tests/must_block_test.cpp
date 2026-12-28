/** @file must_block_test.cpp
 *  @brief Tests for MustBlock (COMBAT-REQS): the block requirement as an end-of-turn buff, the advisory
 *         "must block" combat issue, the static MustBlock mode, undo, reconnect and leaving the battlefield.
 *         Trumpeting Armodon is the real script; the rest are made-up cards.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_combat.h"
#include "game/server_combat_restrictions.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_rules_support.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QFile>
#include <QProcessEnvironment>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/combat_restriction.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/keyword_grant.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (this test is in grouped-tests.cmake).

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
    {"lurebeast", "Name:Test Lure Beast\nManaCost:2 G\nTypes:Creature Beast\nPT:3/3\nA:AB$ MustBlock | Cost$ 1 G | "
                  "ValidTgts$ Creature\n"},
    {"lurewall", "Name:Test Lure Wall\nManaCost:1 W\nTypes:Creature Wall\nPT:0/4\nS:Mode$ MustBlock | ValidCreature$ "
                 "Card.Self | Description$ CARDNAME blocks each combat if able.\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"bird", "Name:Test Bird\nManaCost:1 U\nTypes:Creature Bird\nPT:1/1\nK:Flying\n"},
    {"shade", "Name:Test Shade\nManaCost:1 B\nTypes:Creature Shade\nPT:1/1\nK:Shadow\n"},
    {"paladin", "Name:Test Paladin\nManaCost:1 G\nTypes:Creature Human\nPT:2/2\nK:Protection from white\n"},
    {"walker", "Name:Test Walker\nManaCost:1 G\nTypes:Creature Elf\nPT:2/2\nK:Landwalk:Mountain\n"},
    {"hills", "Name:Test Hills\nTypes:Land Mountain\n"},
    {"ogre", "Name:Test Ogre\nManaCost:2 R\nTypes:Creature Ogre\nPT:3/3\nK:Menace\n"},
    {"ogrelure", "Name:Test Ogre Lure\nManaCost:2 R\nTypes:Creature Ogre\nPT:3/3\nK:Menace\n"
                 "A:AB$ MustBlock | Cost$ 1 G | ValidTgts$ Creature\n"},
    {"snowwalker", "Name:Test Snow Walker\nManaCost:1 G\nTypes:Creature Elf\nPT:2/2\nK:Landwalk:Snow\n"},
    {"snowcreature", "Name:Test Snow Creature\nManaCost:1 G\nTypes:Snow Creature Bear\nPT:2/2\n"},
    {"snowland", "Name:Test Snow Land\nTypes:Snow Land\n"},
    {"ignoremountain", "Name:Test Ignore Mountain\nManaCost:2\nTypes:Enchantment\n"
                       "S:Mode$ IgnoreLandWalk | ValidKeyword$ Landwalk:Mountain\n"},
    {"chosenwalker", "Name:Test Chosen Walker\nManaCost:1 G\nTypes:Creature Elf\nPT:2/2\nK:Landwalk:ChosenType\n"},
    {"basicwalker", "Name:Test Basic Walker\nManaCost:1 G\nTypes:Creature Elf\nPT:2/2\nK:Landwalk:YourBasic\n"},
    {"umbralure", "Name:Test Umbra Lure\nManaCost:2 G\nTypes:Enchantment Aura\nK:Enchant:Creature\n"
                  "S:Mode$ Continuous | AffectedDefined$ Enchanted | Affected$ Creature | AddPower$ 2 | "
                  "AddKeyword$ First Strike | AddHiddenKeyword$ All creatures able to block CARDNAME do so.\n"},
    {"kraken", "Name:Test Kraken\nManaCost:5 U\nTypes:Creature Kraken\nPT:8/8\n"
               "S:Mode$ MinMaxBlocker | ValidCard$ Card.Self | Min$ All\n"},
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
    for (int i = 0; i < 4; ++i) {
        deck.addCard("Trumpeting Armodon", "main");
        deck.addCard("Test Lure Beast", "main");
        deck.addCard("Test Lure Wall", "main");
        deck.addCard("Test Bear", "main");
        deck.addCard("Test Bird", "main");
        deck.addCard("Test Shade", "main");
        deck.addCard("Test Paladin", "main");
        deck.addCard("Test Walker", "main");
        deck.addCard("Test Hills", "main");
        deck.addCard("Test Ogre", "main");
        deck.addCard("Test Ogre Lure", "main");
        deck.addCard("Test Snow Walker", "main");
        deck.addCard("Test Snow Creature", "main");
        deck.addCard("Test Snow Land", "main");
        deck.addCard("Test Ignore Mountain", "main");
        deck.addCard("Test Chosen Walker", "main");
        deck.addCard("Test Basic Walker", "main");
        deck.addCard("Test Umbra Lure", "main");
        deck.addCard("Test Kraken", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class MustBlockTest : public ::testing::Test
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

    /// Activates ability @p index of @p source, targets @p target with it and resolves it.
    static Response::ResponseCode
    activateAt(Server_Player *player, Server_Card *source, Server_Card *target, GameEventStorage &ges)
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(source->getId());
        cmd.set_ability_index(0);
        ResponseContainer rc(0);
        const Response::ResponseCode code = player->cmdActivateAbility(cmd, rc, ges);
        if (code != Response::RespOk) {
            return code;
        }
        Server_Card *ability = player->getZones().value(ZoneNames::STACK)->getCards().last();
        EXPECT_EQ(arrow(player, ability, target), Response::RespOk);
        return resolve(player, ability, ges);
    }

    QString issuesOf(Server_Card *attacker, int attackerPlayer, int defender, const QList<QPair<int, int>> &blockers)
    {
        CombatAttack attack;
        attack.attackerPlayerId = attackerPlayer;
        attack.attackerCardId = attacker->getId();
        attack.defenderPlayerId = defender;
        attack.blockers = blockers;
        QStringList result;
        for (const CombatIssue &issue : combatRestrictionIssues(game, server.library, {attack}, true)) {
            result.append(issue.reason);
        }
        return result.join("|");
    }
};

TEST_F(MustBlockTest, SupportCheck)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("AB$ MustBlock | Cost$ 1 G | ValidTgts$ Creature")), QStringList{});
    EXPECT_EQ(
        checkAbilityLink(ScriptAbility::parse("DB$ MustBlock | ValidTgts$ Creature | Duration$ UntilEndOfCombat")),
        QStringList{});
    EXPECT_EQ(
        checkAbilityLink(ScriptAbility::parse("DB$ MustBlock | Defined$ Targeted | DefinedAttacker$ ParentTarget")),
        QStringList{});
    EXPECT_FALSE(
        checkAbilityLink(ScriptAbility::parse("AB$ MustBlock | Cost$ 1 | Choices$ Creature | Chooser$ Opponent"))
            .isEmpty())
        << "a chosen blocker stays manual";
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("AB$ MustBlock | Cost$ 1 | ValidTgts$ Player")).isEmpty());
}

TEST_F(MustBlockTest, ArmodonMakesTheTargetBlockItAndUndoRemovesIt)
{
    const QString real = realScript("t/trumpeting_armodon.txt");
    if (real.isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    server.library.addScript("armodon", real);
    startGame();
    Server_Card *armodon = put(players[0], "Trumpeting Armodon", ZoneNames::TABLE);
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    GameEventStorage ges;
    ASSERT_EQ(activateAt(players[0], armodon, bear, ges), Response::RespOk) << refusalOf(ges).toStdString();
    ASSERT_EQ(game->getEotBuffs().size(), 1);
    EXPECT_EQ(game->getEotBuffs().first().mustBlockAttackerCardId, armodon->getId());
    EXPECT_EQ(game->getEotBuffs().first().targetCardId, bear->getId());

    EXPECT_TRUE(issuesOf(armodon, 0, 1, {}).contains("must block")) << "the bear stayed home";
    EXPECT_FALSE(issuesOf(armodon, 0, 1, {{1, bear->getId()}}).contains("must block")) << "the bear blocks it";
    EXPECT_FALSE(issuesOf(armodon, 0, 2, {}).contains("must block")) << "it attacks another player";

    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
    EXPECT_FALSE(issuesOf(armodon, 0, 1, {}).contains("must block"));
}

TEST_F(MustBlockTest, RequirementSurvivesReconnectAndEndsWhenTheBlockerLeaves)
{
    startGame();
    Server_Card *beast = put(players[0], "Test Lure Beast", ZoneNames::TABLE);
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    GameEventStorage ges;
    ASSERT_EQ(activateAt(players[0], beast, bear, ges), Response::RespOk) << refusalOf(ges).toStdString();
    ASSERT_EQ(game->getEotBuffs().size(), 1);

    ResponseContainer rc(1);
    game->createGameJoinedEvent(players[1], rc, true);
    ASSERT_EQ(game->getEotBuffs().size(), 1) << "server-side state: a reconnect doesn't touch it";
    EXPECT_TRUE(issuesOf(beast, 0, 1, {}).contains("must block"));

    CardToMove move;
    move.set_card_id(bear->getId());
    GameEventStorage moved;
    ASSERT_EQ(players[1]->moveCard(moved, players[1]->getZones().value(ZoneNames::TABLE), {&move},
                                   players[1]->getZones().value(ZoneNames::GRAVE), 0, 0),
              Response::RespOk);
    EXPECT_TRUE(game->getEotBuffs().isEmpty()) << "dropped when the blocker leaves the battlefield";
    EXPECT_FALSE(issuesOf(beast, 0, 1, {}).contains("must block"));
}

TEST_F(MustBlockTest, FlyingAttackerAndTappedBlockerAreNotRequired)
{
    startGame();
    Server_Card *beast = put(players[0], "Test Lure Beast", ZoneNames::TABLE);
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    GameEventStorage ges;
    ASSERT_EQ(activateAt(players[0], beast, bear, ges), Response::RespOk) << refusalOf(ges).toStdString();
    bear->setTapped(true);
    EXPECT_FALSE(issuesOf(beast, 0, 1, {}).contains("must block")) << "a tapped creature can't block";
}

TEST_F(MustBlockTest, StaticMustBlockFlagsAnIdleWallButNotOneThatCantBlockAFlyer)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *bird = put(players[0], "Test Bird", ZoneNames::TABLE);
    Server_Card *wall = put(players[1], "Test Lure Wall", ZoneNames::TABLE);
    EXPECT_TRUE(issuesOf(bear, 0, 1, {}).contains("must block")) << "the wall could block the bear";
    EXPECT_FALSE(issuesOf(bear, 0, 1, {{1, wall->getId()}}).contains("must block"));
    EXPECT_FALSE(issuesOf(bird, 0, 1, {}).contains("must block")) << "the wall can't block a flyer";
}

TEST_F(MustBlockTest, ShadowProtectionAndLandwalkExcuseTheBlock)
{
    startGame();
    Server_Card *shade = put(players[0], "Test Shade", ZoneNames::TABLE);
    Server_Card *paladin = put(players[0], "Test Paladin", ZoneNames::TABLE);
    Server_Card *walker = put(players[0], "Test Walker", ZoneNames::TABLE);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    put(players[1], "Test Lure Wall", ZoneNames::TABLE);
    EXPECT_TRUE(issuesOf(bear, 0, 1, {}).contains("must block")) << "control: the wall could block the bear";
    EXPECT_FALSE(issuesOf(shade, 0, 1, {}).contains("must block")) << "shadow: only shadow creatures block it";
    EXPECT_FALSE(issuesOf(paladin, 0, 1, {}).contains("must block")) << "protection from white: no white blocker";
    EXPECT_TRUE(issuesOf(walker, 0, 1, {}).contains("must block")) << "no mountain yet";
    put(players[1], "Test Hills", ZoneNames::TABLE);
    EXPECT_FALSE(issuesOf(walker, 0, 1, {}).contains("must block")) << "mountainwalk: the defender has a mountain";
}

TEST_F(MustBlockTest, MenaceNeedsASecondLegalBlocker)
{
    startGame();
    Server_Card *ogreLure = put(players[0], "Test Ogre Lure", ZoneNames::TABLE);
    Server_Card *bear1 = put(players[1], "Test Bear", ZoneNames::TABLE);
    GameEventStorage ges;
    ASSERT_EQ(activateAt(players[0], ogreLure, bear1, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_FALSE(issuesOf(ogreLure, 0, 1, {}).contains("must block"))
        << "lone untapped creature cannot legally block Menace";

    // A second untapped legal blocker (not itself forced) satisfies Menace, so bear1 must block.
    Server_Card *bear2 = put(players[1], "Test Bear", ZoneNames::TABLE);
    EXPECT_TRUE(issuesOf(ogreLure, 0, 1, {}).contains("must block"));

    // If the partner is tapped, Menace cannot be blocked by bear1 alone again.
    bear2->setTapped(true);
    EXPECT_FALSE(issuesOf(ogreLure, 0, 1, {}).contains("must block"));

    // Untapped Shade cannot block non-Shadow Ogre Lure, so it does not count as a Menace partner.
    Server_Card *shade = put(players[1], "Test Shade", ZoneNames::TABLE);
    ASSERT_NE(shade, nullptr);
    EXPECT_FALSE(issuesOf(ogreLure, 0, 1, {}).contains("must block"));
}

TEST_F(MustBlockTest, StaticMustBlockChecksMenacePartner)
{
    startGame();
    Server_Card *ogre = put(players[0], "Test Ogre", ZoneNames::TABLE);
    put(players[1], "Test Lure Wall", ZoneNames::TABLE);
    EXPECT_FALSE(issuesOf(ogre, 0, 1, {}).contains("must block")) << "lone wall cannot block Menace";
    put(players[1], "Test Bear", ZoneNames::TABLE);
    EXPECT_TRUE(issuesOf(ogre, 0, 1, {}).contains("must block")) << "with a second creature, wall must block";
}

TEST_F(MustBlockTest, LandwalkRequiresLandPermanentType)
{
    startGame();
    Server_Card *snowWalker = put(players[0], "Test Snow Walker", ZoneNames::TABLE);
    put(players[1], "Test Lure Wall", ZoneNames::TABLE);
    put(players[1], "Test Snow Creature", ZoneNames::TABLE);
    EXPECT_TRUE(issuesOf(snowWalker, 0, 1, {}).contains("must block"))
        << "non-land Snow permanent must not satisfy Landwalk:Snow";
    put(players[1], "Test Snow Land", ZoneNames::TABLE);
    EXPECT_FALSE(issuesOf(snowWalker, 0, 1, {}).contains("must block")) << "Snow Land satisfies Landwalk:Snow";
}

TEST_F(MustBlockTest, AutomationOffMeansNoIssue)
{
    startGame(false);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    put(players[1], "Test Lure Wall", ZoneNames::TABLE);
    EXPECT_EQ(issuesOf(bear, 0, 1, {}), QString());
}

TEST_F(MustBlockTest, IgnoreLandWalkCancelsMountainwalkInMustBlockAndRespectsPhasingAndFaceDown)
{
    startGame();
    Server_Card *walker = put(players[0], "Test Walker", ZoneNames::TABLE);
    put(players[1], "Test Lure Wall", ZoneNames::TABLE);
    put(players[1], "Test Hills", ZoneNames::TABLE);
    EXPECT_FALSE(issuesOf(walker, 0, 1, {}).contains("must block"));

    Server_Card *ignore = put(players[2], "Test Ignore Mountain", ZoneNames::TABLE);
    ASSERT_NE(ignore, nullptr);
    EXPECT_TRUE(issuesOf(walker, 0, 1, {}).contains("must block"));

    ignore->setPhasedOut(true);
    EXPECT_FALSE(issuesOf(walker, 0, 1, {}).contains("must block"));
    ignore->setPhasedOut(false);

    ignore->setFaceDown(true);
    EXPECT_FALSE(issuesOf(walker, 0, 1, {}).contains("must block"));
    ignore->setFaceDown(false);
    EXPECT_TRUE(issuesOf(walker, 0, 1, {}).contains("must block"));

    // Verify landwalkIgnored directly against IgnoreLandWalk keywords.
    EXPECT_TRUE(landwalkIgnored(game, server.library, QStringLiteral("Landwalk:Mountain")));
    EXPECT_TRUE(landwalkIgnored(game, server.library, QStringLiteral("Mountainwalk")));
    EXPECT_FALSE(landwalkIgnored(game, server.library, QStringLiteral("Landwalk:Forest")));
}

TEST_F(MustBlockTest, LandwalkChosenTypeAndYourBasicResolveFromTheBoard)
{
    startGame();
    Server_Card *chosen = put(players[0], "Test Chosen Walker", ZoneNames::TABLE);
    Server_Card *basic = put(players[0], "Test Basic Walker", ZoneNames::TABLE);
    Server_Card *wall = put(players[1], "Test Lure Wall", ZoneNames::TABLE);
    // No chosen type and no basic land of the walker's controller: both stay blockable, so they must block.
    EXPECT_TRUE(issuesOf(chosen, 0, 1, {}).contains("must block"));
    EXPECT_TRUE(issuesOf(basic, 0, 1, {}).contains("must block"));
    chosen->setChosenType(QStringLiteral("Mountain"));
    Server_Card *hills = put(players[1], "Test Hills", ZoneNames::TABLE);
    {
        bool unknown = false;
        combatKeywordsOf(server.library, chosen, &unknown);
        EXPECT_FALSE(unknown);
        const rules::CardFacts hillsFacts = serverrules::factsOf(server.library, hills, true, false);
        EXPECT_TRUE(hillsFacts.typesKnown);
        EXPECT_TRUE(hillsFacts.types.contains(QStringLiteral("Mountain")));
        CombatAttack probe;
        probe.attackerPlayerId = 0;
        probe.attackerCardId = chosen->getId();
        probe.defenderPlayerId = 1;
        const BlockVerdict verdict = blockVerdict(game, server.library, probe, chosen, wall);
        EXPECT_EQ(verdict.kind, BlockVerdict::Illegal) << verdict.reason.toStdString();
    }
    EXPECT_FALSE(issuesOf(chosen, 0, 1, {}).contains("must block")) << "Landwalk:ChosenType reads the chosen type";
    // Landwalk:YourBasic expands to the basic types the walker's controller controls.
    put(players[0], "Test Hills", ZoneNames::TABLE);
    put(players[1], "Test Hills", ZoneNames::TABLE);
    EXPECT_FALSE(issuesOf(basic, 0, 1, {}).contains("must block"));
}

TEST_F(MustBlockTest, HiddenLureBesideAKeywordGrantStillRequiresEveryBlocker)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *aura = put(players[0], "Test Umbra Lure", ZoneNames::TABLE);
    ASSERT_NE(aura, nullptr);
    aura->setParentCard(bear);
    {
        // The hidden keyword beside a keyword grant is still read as a lure.
        const rules::CardFace face =
            rules::CardScript::parse(
                QStringLiteral("Name:Test\nS:Mode$ Continuous | AffectedDefined$ Enchanted | Affected$ Creature | "
                               "AddPower$ 2 | AddKeyword$ First Strike | "
                               "AddHiddenKeyword$ All creatures able to block CARDNAME do so.\n"))
                .faces[0];
        ASSERT_EQ(face.statics.size(), 1);
        const rules::CombatRestriction restriction = rules::CombatRestriction::parse(face.statics[0]);
        EXPECT_EQ(restriction.kind, rules::CombatRestriction::AllMustBlock)
            << restriction.reasons.join(",").toStdString();
    }
    Server_Card *b1 = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *b2 = put(players[1], "Test Bear", ZoneNames::TABLE);
    EXPECT_TRUE(issuesOf(bear, 0, 1, {}).contains("all creatures able to block"))
        << "AddHiddenKeyword with AddKeyword is still a lure";
    EXPECT_FALSE(issuesOf(bear, 0, 1, {{1, b1->getId()}, {1, b2->getId()}}).contains("all creatures able to block"));
}

TEST_F(MustBlockTest, MinAllRequiresEveryAbleBlocker)
{
    startGame();
    Server_Card *kraken = put(players[0], "Test Kraken", ZoneNames::TABLE);
    Server_Card *b1 = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *b2 = put(players[1], "Test Bear", ZoneNames::TABLE);
    EXPECT_TRUE(issuesOf(kraken, 0, 1, {}).contains("all creatures able to block"));
    EXPECT_FALSE(issuesOf(kraken, 0, 1, {{1, b1->getId()}, {1, b2->getId()}}).contains("all creatures able to block"));
    EXPECT_TRUE(issuesOf(kraken, 0, 1, {{1, b1->getId()}}).contains("all creatures able to block"))
        << "the second able blocker is still required";
}

TEST_F(MustBlockTest, IgnoreLandWalkRespectsAutomationOff)
{
    startGame(false);
    put(players[2], "Test Ignore Mountain", ZoneNames::TABLE);
    EXPECT_FALSE(landwalkIgnored(game, server.library, QStringLiteral("Landwalk:Mountain")));
}

} // namespace
