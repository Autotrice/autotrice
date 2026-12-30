/** @file multi_targets_test.cpp
 *  @brief Tests for spells with several targets (AMT-S2): TargetMin$/TargetMax$ above 1 read from several
 *         arrows, damage to a mix of players and cards, the arrow-count refusal, undo. Made-up cards.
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

#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_query_valid_targets.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_designation.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/response_valid_targets.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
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
    {"volley", "Name:Test Volley\nManaCost:2 R\nTypes:Instant\nA:SP$ DealDamage | ValidTgts$ Any | TargetMin$ 1 | "
               "TargetMax$ 3 | NumDmg$ 2\n"},
    {"pair", "Name:Test Pair\nManaCost:2 B\nTypes:Instant\nA:SP$ Destroy | ValidTgts$ Creature | TargetMin$ 2 | "
             "TargetMax$ 2\n"},
    {"split", "Name:Test Split\nManaCost:2 R\nTypes:Instant\nA:SP$ DealDamage | Defined$ You | TargetMax$ 2 | NumDmg$ "
              "2 | DividedAsYouChoose$ 2\n"},
    {"xtargets", "Name:Test X Targets\nManaCost:2 R\nTypes:Instant\nA:SP$ DealDamage | ValidTgts$ Any | TargetMax$ X | "
                 "NumDmg$ 2\n"},
    {"tapper",
     "Name:Test Tapper\nManaCost:2 U\nTypes:Instant\nA:SP$ Pump | ValidTgts$ Creature | TargetMax$ 2 | NumAtt$ 1\n"},
    {"samectl", "Name:Test Same Controller\nManaCost:2 B\nTypes:Instant\nA:SP$ Destroy | ValidTgts$ Creature | "
                "TargetMin$ 2 | TargetMax$ 2 | TargetsWithSameController$ True\n"},
    {"countx", "Name:Test Count X\nManaCost:2 U\nTypes:Instant\nA:SP$ Pump | ValidTgts$ Creature | TargetMax$ X | "
               "NumAtt$ 1\nSVar:X:Count$Valid Creature.YouCtrl\n"},
    {"strike", "Name:Test Strike\nManaCost:1 R\nTypes:Instant\nA:SP$ Destroy | ValidTgts$ Creature.YouDontCtrl | "
               "SubAbility$ DBHit\nSVar:DBHit:DB$ DealDamage | ValidTgts$ Player | NumDmg$ 3\n"},
    {"flex",
     "Name:Test Flex\nManaCost:1 R\nTypes:Instant\nA:SP$ Pump | ValidTgts$ Creature | TargetMin$ 0 | TargetMax$ 2 | "
     "NumAtt$ 1 | SubAbility$ DBHit\nSVar:DBHit:DB$ DealDamage | ValidTgts$ Player | NumDmg$ 3\n"},
    {"flexreq",
     "Name:Test Flex Req\nManaCost:1 R\nTypes:Instant\nA:SP$ Pump | ValidTgts$ Creature | TargetMin$ 1 | TargetMax$ 2 | "
     "NumAtt$ 1 | SubAbility$ DBHit\nSVar:DBHit:DB$ DealDamage | ValidTgts$ Player | NumDmg$ 3\n"},
    {"crown", "Name:Test Crown\nManaCost:1 W\nTypes:Instant\nA:SP$ BecomeMonarch | ValidTgts$ Opponent\n"},
    {"divide", "Name:Test Divide\nManaCost:2 R\nTypes:Instant\nA:SP$ DealDamage | ValidTgts$ Any | "
               "DividedAsYouChoose$ 2 | NumDmg$ 2\n"},
    {"counter", "Name:Test Counter\nManaCost:1 U\nTypes:Instant\nA:SP$ Counter | TargetType$ Spell | TgtZone$ Stack | "
                "ValidTgts$ Card\n"},
    {"veil", "Name:Test Veil\nManaCost:1 G\nTypes:Instant\nA:SP$ Pump | ValidTgts$ Creature | KW$ Hexproof\n"},
    {"decimate", "Name:Test Decimate\nManaCost:2 R G\nTypes:Sorcery\n"
                 "A:SP$ Destroy | ValidTgts$ Artifact | SubAbility$ DBDestroyCreature\n"
                 "SVar:DBDestroyCreature:DB$ Destroy | ValidTgts$ Creature | SubAbility$ DBDestroyEnchantment\n"
                 "SVar:DBDestroyEnchantment:DB$ Destroy | ValidTgts$ Enchantment | SubAbility$ DBDestroyLand\n"
                 "SVar:DBDestroyLand:DB$ Destroy | ValidTgts$ Land\n"},
    {"twin", "Name:Test Twin\nManaCost:U U\nTypes:Instant\n"
             "A:SP$ CopySpellAbility | ValidTgts$ Instant,Sorcery | TargetType$ Spell | MayChooseTarget$ True\n"},
    {"shared", "Name:Test Shared\nManaCost:1 R\nTypes:Sorcery\n"
               "A:SP$ Destroy | ValidTgts$ Artifact | SubAbility$ DBDmgAny\n"
               "SVar:DBDmgAny:DB$ DealDamage | ValidTgts$ Any | NumDmg$ 2\n"},
    {"herald",
     "Name:Test Herald\nManaCost:2 R\nTypes:Creature Herald\nPT:2/2\n"
     "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ TrigBoth\n"
     "SVar:TrigBoth:DB$ Destroy | ValidTgts$ Artifact | SubAbility$ DBDmgCreature\n"
     "SVar:DBDmgCreature:DB$ DealDamage | ValidTgts$ Creature | NumDmg$ 2\n"},
    {"automaton", "Name:Test Automaton\nManaCost:2\nTypes:Artifact Creature Construct\nPT:2/2\n"},
    {"relic", "Name:Test Relic\nManaCost:1\nTypes:Artifact\n"},
    {"idol", "Name:Test Idol\nManaCost:1 W\nTypes:Enchantment\n"},
    {"grove", "Name:Test Grove\nTypes:Land\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"golem", "Name:Test Golem\nManaCost:4\nTypes:Creature Golem\nPT:4/4\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Test Volley", "Test Pair", "Test Split", "Test X Targets", "Test Tapper", "Test Same Controller",
          "Test Count X", "Test Strike", "Test Flex", "Test Flex Req", "Test Crown", "Test Divide", "Test Counter"}) {
        deck.addCard(name, "main");
    }
    for (const char *name :
         {"Test Decimate", "Test Twin", "Test Shared", "Test Herald", "Test Automaton", "Test Relic", "Test Idol",
          "Test Grove"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 2; ++i) {
        deck.addCard("Test Veil", "main");
    }
    for (int i = 0; i < 6; ++i) {
        deck.addCard("Test Bear", "main");
        deck.addCard("Test Golem", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class MultiTargetsTest : public ::testing::Test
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
                          .commanderRules = true,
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

    /// Asks for @p card's valid targets as @p player (the card is on their stack). @p out is filled when the command
    /// succeeds.
    static Response::ResponseCode query(Server_Player *player, const Server_Card *card, Response_ValidTargets &out)
    {
        Command_QueryValidTargets cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        const auto code = player->cmdQueryValidTargets(cmd, rc, ges);
        if (code == Response::RespOk) {
            const auto *re = dynamic_cast<const Response_ValidTargets *>(rc.getResponseExtension());
            EXPECT_NE(re, nullptr);
            if (re) {
                out = *re;
            }
        }
        return code;
    }

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }
};

TEST_F(MultiTargetsTest, SupportCheck)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("SP$ DealDamage | ValidTgts$ Any | TargetMin$ 1 | TargetMax$ 3 | NumDmg$ 2")),
              QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("SP$ Destroy | ValidTgts$ Creature | TargetMin$ 2 | TargetMax$ 2")),
              QStringList{});
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("SP$ DealDamage | ValidTgts$ Any | TargetMax$ X | NumDmg$ 2")).isEmpty());
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("SP$ DealDamage | ValidTgts$ Any | TargetMin$ 3 | TargetMax$ 2 | NumDmg$ 2")).isEmpty());
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("SP$ DealDamage | Defined$ You | TargetMax$ 2 | NumDmg$ 2 | DividedAsYouChoose$ 2")).isEmpty());
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("SP$ Pump | ValidTgts$ Creature | TargetMax$ 2 | NumAtt$ 1")), QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("SP$ Tap | ValidTgts$ Creature | TargetMin$ 0 | TargetMax$ 3")), QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("SP$ Destroy | ValidTgts$ Creature | TargetMin$ 2 | TargetMax$ 2 | "
                                                    "TargetsWithDifferentControllers$ True")),
              QStringList{});
    EXPECT_EQ(
        checkAbilityLink(ScriptAbility::parse("SP$ Animate | ValidTgts$ Creature | TargetMax$ 2 | Colors$ Green")),
        QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("SP$ Clone | ValidTgts$ Creature | TargetMax$ 2")),
              QStringList{"targets:many"});
}

TEST_F(MultiTargetsTest, PumpTakesSeveralTargetsAndUndoes)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *golem = put(players[2], "Test Golem", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Tapper", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    ASSERT_EQ(arrow(players[0], spell, golem), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
}

TEST_F(MultiTargetsTest, SameControllerIsCheckedOnResolve)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *golem = put(players[2], "Test Golem", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Same Controller", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    ASSERT_EQ(arrow(players[0], spell, golem), Response::RespOk);
    GameEventStorage ges;
    EXPECT_EQ(resolve(players[0], spell, ges), Response::RespContextError);
    EXPECT_TRUE(refusalOf(ges).contains("share one controller")) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 1);
}

TEST_F(MultiTargetsTest, TargetMaxFromAnAmountIsWorkedOutAtResolve)
{
    startGame();
    // X counts the caster's creatures: one, so a second arrow is one too many.
    put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *golem = put(players[2], "Test Golem", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Count X", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    ASSERT_EQ(arrow(players[0], spell, golem), Response::RespOk);
    GameEventStorage ges;
    EXPECT_EQ(resolve(players[0], spell, ges), Response::RespContextError);
    EXPECT_TRUE(refusalOf(ges).contains("1 target") || refusalOf(ges).contains("one target"))
        << refusalOf(ges).toStdString();
}

TEST_F(MultiTargetsTest, DamageToAMixOfPlayersAndCardsAndUndo)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *golem = put(players[2], "Test Golem", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Volley", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    ASSERT_EQ(arrow(players[0], spell, players[1]), Response::RespOk);
    ASSERT_EQ(arrow(players[0], spell, golem), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(life(players[1]), 38);
    EXPECT_EQ(life(players[2]), 40);
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Bear"), 1); // 2 damage kills a 2/2
    EXPECT_EQ(golem->getDamage(), 2);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(life(players[1]), 40);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 1);
    EXPECT_EQ(golem->getDamage(), 0);
}

TEST_F(MultiTargetsTest, TwoPlayersTakeTheDamageTogether)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Volley", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, players[1]), Response::RespOk);
    ASSERT_EQ(arrow(players[0], spell, players[2]), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(life(players[1]), 38);
    EXPECT_EQ(life(players[2]), 38);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(life(players[1]), 40);
    EXPECT_EQ(life(players[2]), 40);
}

TEST_F(MultiTargetsTest, TooFewArrowsIsRefusedNamingTheCount)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Pair", ZoneNames::STACK);
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    EXPECT_EQ(resolve(players[0], spell, ges), Response::RespContextError);
    EXPECT_TRUE(refusalOf(ges).contains("needs 2 targets")) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 1);
}

TEST_F(MultiTargetsTest, TooManyArrowsIsRefusedNamingTheRange)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Volley", ZoneNames::STACK);
    for (Server_ArrowTarget *t : std::initializer_list<Server_ArrowTarget *>{players[0], players[1], players[2], bear}) {
        ASSERT_EQ(arrow(players[0], spell, t), Response::RespOk);
    }
    GameEventStorage ges;
    EXPECT_EQ(resolve(players[0], spell, ges), Response::RespContextError);
    EXPECT_TRUE(refusalOf(ges).contains("1 to 3 targets")) << refusalOf(ges).toStdString();
    EXPECT_EQ(life(players[1]), 40);
}

TEST_F(MultiTargetsTest, DestroysEveryTarget)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *golem = put(players[2], "Test Golem", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Pair", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    ASSERT_EQ(arrow(players[0], spell, golem), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Bear"), 1);
    EXPECT_EQ(count(players[2], ZoneNames::GRAVE, "Test Golem"), 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 1);
    EXPECT_EQ(count(players[2], ZoneNames::TABLE, "Test Golem"), 1);
}

TEST_F(MultiTargetsTest, ManualCasesStayManual)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Split", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, players[1]), Response::RespOk);
    GameEventStorage ges;
    EXPECT_EQ(resolve(players[0], spell, ges), Response::RespContextError);
    EXPECT_EQ(life(players[1]), 40);
}


TEST_F(MultiTargetsTest, TwoTargetedLinksTakeArrowsInDeclarationOrder)
{
    startGame();
    Server_Card *golem = put(players[1], "Test Golem", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Strike", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, golem), Response::RespOk);
    ASSERT_EQ(arrow(players[0], spell, players[2]), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Golem"), 1);
    EXPECT_EQ(life(players[2]), 37);
    EXPECT_EQ(life(players[1]), 40);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Golem"), 1);
    EXPECT_EQ(life(players[2]), 40);
}

TEST_F(MultiTargetsTest, TwoTargetedLinksNeedAnArrowForEach)
{
    startGame();
    Server_Card *golem = put(players[1], "Test Golem", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Strike", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, golem), Response::RespOk);
    GameEventStorage ges;
    EXPECT_EQ(resolve(players[0], spell, ges), Response::RespContextError);
    EXPECT_FALSE(refusalOf(ges).isEmpty());
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Golem"), 1);
}

// A mandatory link left with no legal target after its illegal arrow is dropped, and with no vanished target to
// excuse the shortfall, refuses the spell instead of resolving the other link alone (CR 601.2c).
TEST_F(MultiTargetsTest, AnIllegalTargetLeavingAMandatoryLinkShortIsRefused)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE); // own creature: not a legal Destroy target
    Server_Card *spell = put(players[0], "Test Strike", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    ASSERT_EQ(arrow(players[0], spell, players[2]), Response::RespOk);
    GameEventStorage ges;
    EXPECT_EQ(resolve(players[0], spell, ges), Response::RespContextError);
    EXPECT_TRUE(refusalOf(ges).contains("usable arrows")) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Bear"), 1);
    EXPECT_EQ(count(players[0], ZoneNames::STACK, "Test Strike"), 1);
    EXPECT_EQ(life(players[2]), 40);
}

// CR 608.2b: a target that became illegal after its arrow was drawn is dropped and the spell still resolves for the
// targets that are left (the Kolaghan's Command shape: creature hexproof in response, player still takes the damage).
TEST_F(MultiTargetsTest, TargetGainingHexproofInResponseStillResolvesRemainingTargets)
{
    startGame();
    Server_Card *golem = put(players[1], "Test Golem", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Strike", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, golem), Response::RespOk);
    ASSERT_EQ(arrow(players[0], spell, players[2]), Response::RespOk);
    Server_Card *veil = put(players[1], "Test Veil", ZoneNames::STACK);
    ASSERT_NE(veil, nullptr);
    ASSERT_EQ(arrow(players[1], veil, golem), Response::RespOk);
    GameEventStorage veilGes;
    ASSERT_EQ(resolve(players[1], veil, veilGes), Response::RespOk) << refusalOf(veilGes).toStdString();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Golem"), 1);
    EXPECT_EQ(life(players[2]), 37);
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, "Test Strike"), 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(life(players[2]), 40);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Golem"), 1);
}

// CR 608.2b: every target became illegal after its arrow was drawn, so the spell leaves the stack without resolving.
TEST_F(MultiTargetsTest, EveryTargetGainingHexproofInResponseLeavesTheStackWithoutResolving)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *golem = put(players[1], "Test Golem", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Pair", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    ASSERT_EQ(arrow(players[0], spell, golem), Response::RespOk);
    for (Server_Card *target : {bear, golem}) {
        Server_Card *veil = put(players[1], "Test Veil", ZoneNames::STACK);
        ASSERT_NE(veil, nullptr);
        ASSERT_EQ(arrow(players[1], veil, target), Response::RespOk);
        GameEventStorage veilGes;
        ASSERT_EQ(resolve(players[1], veil, veilGes), Response::RespOk) << refusalOf(veilGes).toStdString();
    }
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 1);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Golem"), 1);
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, "Test Pair"), 1);
    EXPECT_EQ(count(players[0], ZoneNames::STACK, "Test Pair"), 0);
}

// The PickMode branch excuses a shortfall when the only arrow that fits the link became illegal after it was drawn:
// the optional creature link takes nothing and the mandatory player link still resolves (CR 608.2b).
TEST_F(MultiTargetsTest, PickModePromptExcusesATargetThatBecameIllegalAfterTheArrowWasDrawn)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Flex", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    ASSERT_EQ(arrow(players[0], spell, players[2]), Response::RespOk);
    Server_Card *veil = put(players[1], "Test Veil", ZoneNames::STACK);
    ASSERT_NE(veil, nullptr);
    ASSERT_EQ(arrow(players[1], veil, bear), Response::RespOk);
    GameEventStorage veilGes;
    ASSERT_EQ(resolve(players[1], veil, veilGes), Response::RespOk) << refusalOf(veilGes).toStdString();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(life(players[2]), 37);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 1);
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, "Test Flex"), 1);
}

// CR 608.2b: a copied spell's arrows carry their drawn legality and link mask too. A copy of Decimate with one target
// gaining hexproof drops that target and resolves the other three links instead of being refused.
TEST_F(MultiTargetsTest, CopyOfDecimateWithATargetGainingHexproofStillResolvesRemainingTargets)
{
    startGame();
    Server_Card *relic = put(players[1], "Test Relic", ZoneNames::TABLE);
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *idol = put(players[1], "Test Idol", ZoneNames::TABLE);
    Server_Card *grove = put(players[1], "Test Grove", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Decimate", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, relic), Response::RespOk);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    ASSERT_EQ(arrow(players[0], spell, idol), Response::RespOk);
    ASSERT_EQ(arrow(players[0], spell, grove), Response::RespOk);
    put(players[0], "Test Twin", ZoneNames::STACK);
    Server_Card *twin = nullptr;
    Server_Card *copy = nullptr;
    for (Server_Card *each : players[0]->getZones().value(ZoneNames::STACK)->getCards()) {
        if (each->getName() == "Test Twin") {
            twin = each;
        }
    }
    ASSERT_NE(twin, nullptr);
    ASSERT_EQ(arrow(players[0], twin, spell), Response::RespOk);
    GameEventStorage twinGes;
    ASSERT_EQ(resolve(players[0], twin, twinGes), Response::RespOk) << refusalOf(twinGes).toStdString();
    for (Server_Card *each : players[0]->getZones().value(ZoneNames::STACK)->getCards()) {
        if (each->getName() == "Test Decimate" && each != spell) {
            copy = each;
        }
    }
    ASSERT_NE(copy, nullptr);
    Server_Card *veil = put(players[1], "Test Veil", ZoneNames::STACK);
    ASSERT_NE(veil, nullptr);
    ASSERT_EQ(arrow(players[1], veil, bear), Response::RespOk);
    GameEventStorage veilGes;
    ASSERT_EQ(resolve(players[1], veil, veilGes), Response::RespOk) << refusalOf(veilGes).toStdString();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], copy, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Relic"), 1);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 1);
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Idol"), 1);
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Grove"), 1);
    EXPECT_EQ(count(players[0], ZoneNames::STACK, "Test Decimate"), 1); // the original is still there
}

// CR 707.10, 608.2b: a copy inherits the original's targets as drawn on cast, not re-judged when the copy spell
// resolves. If a Decimate target gains hexproof BEFORE the copy spell resolves, the copy still resolves the other
// three links instead of being refused.
TEST_F(MultiTargetsTest, CopyOfDecimateAfterHexproofResolvesBeforeCopyStillResolvesRemainingTargets)
{
    startGame();
    Server_Card *relic = put(players[1], "Test Relic", ZoneNames::TABLE);
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *idol = put(players[1], "Test Idol", ZoneNames::TABLE);
    Server_Card *grove = put(players[1], "Test Grove", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Decimate", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, relic), Response::RespOk);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    ASSERT_EQ(arrow(players[0], spell, idol), Response::RespOk);
    ASSERT_EQ(arrow(players[0], spell, grove), Response::RespOk);
    put(players[0], "Test Twin", ZoneNames::STACK);
    Server_Card *twin = nullptr;
    for (Server_Card *each : players[0]->getZones().value(ZoneNames::STACK)->getCards()) {
        if (each->getName() == "Test Twin") {
            twin = each;
        }
    }
    ASSERT_NE(twin, nullptr);
    ASSERT_EQ(arrow(players[0], twin, spell), Response::RespOk);
    put(players[1], "Test Veil", ZoneNames::STACK);
    Server_Card *veil = nullptr;
    for (Server_Card *each : players[1]->getZones().value(ZoneNames::STACK)->getCards()) {
        if (each->getName() == "Test Veil") {
            veil = each;
        }
    }
    ASSERT_NE(veil, nullptr);
    ASSERT_EQ(arrow(players[1], veil, bear), Response::RespOk);
    GameEventStorage veilGes;
    ASSERT_EQ(resolve(players[1], veil, veilGes), Response::RespOk) << refusalOf(veilGes).toStdString();
    GameEventStorage twinGes;
    ASSERT_EQ(resolve(players[0], twin, twinGes), Response::RespOk) << refusalOf(twinGes).toStdString();
    Server_Card *copy = nullptr;
    for (Server_Card *each : players[0]->getZones().value(ZoneNames::STACK)->getCards()) {
        if (each->getName() == "Test Decimate" && each != spell) {
            copy = each;
        }
    }
    ASSERT_NE(copy, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], copy, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Relic"), 1);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 1);
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Idol"), 1);
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Grove"), 1);
    EXPECT_EQ(count(players[0], ZoneNames::STACK, "Test Decimate"), 1);
}

// CR 601.2c: one lost arrow that was legal at draw for two links cannot excuse both short links alongside an arrow
// that was illegal at draw for all links.
TEST_F(MultiTargetsTest, OneSharedLostArrowWithIllegalArrowIsRefused)
{
    startGame();
    Server_Card *automaton = put(players[1], "Test Automaton", ZoneNames::TABLE);
    Server_Card *grove = put(players[1], "Test Grove", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Shared", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, automaton), Response::RespOk);
    ASSERT_EQ(arrow(players[0], spell, grove), Response::RespOk);
    Server_Card *veil = put(players[1], "Test Veil", ZoneNames::STACK);
    ASSERT_NE(veil, nullptr);
    ASSERT_EQ(arrow(players[1], veil, automaton), Response::RespOk);
    GameEventStorage veilGes;
    ASSERT_EQ(resolve(players[1], veil, veilGes), Response::RespOk) << refusalOf(veilGes).toStdString();
    GameEventStorage ges;
    EXPECT_EQ(resolve(players[0], spell, ges), Response::RespContextError);
    EXPECT_TRUE(refusalOf(ges).contains("usable arrows")) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Automaton"), 1);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Grove"), 1);
    EXPECT_EQ(count(players[0], ZoneNames::STACK, "Test Shared"), 1);
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, "Test Shared"), 0);
}

// CR 608.2b: a multi-link offered trigger whose arrows are unjudged at draw still resolves its remaining legal
// target when another target gains hexproof in response.
TEST_F(MultiTargetsTest, MultiLinkTriggerWithTargetGainingHexproofResolvesRemainingTarget)
{
    startGame();
    Server_Card *relic = put(players[1], "Test Relic", ZoneNames::TABLE);
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *herald = put(players[0], "Test Herald", ZoneNames::HAND);
    ASSERT_NE(herald, nullptr);
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(players[0]->getPlayerId());
        cmd->set_start_zone(ZoneNames::HAND);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(herald->getId());
        cmd->set_target_player_id(players[0]->getPlayerId());
        cmd->set_target_zone(ZoneNames::TABLE);
        cmd->set_x(0);
        cmd->set_y(0);
        ResponseContainer rc(0);
        GameEventStorage moveGes;
        ASSERT_EQ(players[0]->processGameCommand(command, rc, moveGes), Response::RespOk);
    }
    Server_Card *trigger = nullptr;
    for (Server_Card *each : players[0]->getZones().value(ZoneNames::STACK)->getCards()) {
        if (each->isOfferedTrigger() && !each->isOfferedAbility()) {
            trigger = each;
        }
    }
    ASSERT_NE(trigger, nullptr);
    ASSERT_EQ(arrow(players[0], trigger, relic), Response::RespOk);
    ASSERT_EQ(arrow(players[0], trigger, bear), Response::RespOk);
    Server_Card *veil = put(players[1], "Test Veil", ZoneNames::STACK);
    ASSERT_NE(veil, nullptr);
    ASSERT_EQ(arrow(players[1], veil, bear), Response::RespOk);
    GameEventStorage veilGes;
    ASSERT_EQ(resolve(players[1], veil, veilGes), Response::RespOk) << refusalOf(veilGes).toStdString();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], trigger, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Relic"), 1);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 1);
    EXPECT_EQ(bear->getDamage(), 0);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Relic"), 1);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 1);
}

// Every mandatory link short after its illegal arrows are dropped, with no vanished target: refused, not fizzled.
TEST_F(MultiTargetsTest, EveryTargetIllegalIsRefusedRatherThanFizzling)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Strike", ZoneNames::STACK);
    Server_Card *second = put(players[0], "Test Bear", ZoneNames::TABLE);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    ASSERT_EQ(arrow(players[0], spell, second), Response::RespOk);
    GameEventStorage ges;
    EXPECT_EQ(resolve(players[0], spell, ges), Response::RespContextError);
    EXPECT_TRUE(refusalOf(ges).contains("usable arrows")) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Bear"), 2);
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, "Test Strike"), 0);
    EXPECT_EQ(count(players[0], ZoneNames::STACK, "Test Strike"), 1);
    EXPECT_EQ(life(players[2]), 40);
}

TEST_F(MultiTargetsTest, AnOpenSplitAsksWhichArrowsGoToTheFirstLink)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *golem = put(players[2], "Test Golem", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Flex", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    ASSERT_EQ(arrow(players[0], spell, golem), Response::RespOk);
    ASSERT_EQ(arrow(players[0], spell, players[1]), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    // Only the two creature arrows fit the first (creature) link; the player arrow belongs to the second link.
    ASSERT_EQ(game->getPendingResolve()->spec.options.size(), 2);
    EXPECT_EQ(game->getPendingResolve()->spec.options.at(0).label, QStringLiteral("Test Bear"));
    EXPECT_EQ(game->getPendingResolve()->spec.options.at(1).label, QStringLiteral("Test Golem"));
    Command_PromptResponse reply;
    reply.set_prompt_id(game->getPendingResolve()->promptId);
    reply.add_option(0);
    reply.add_option(1);
    ResponseContainer rc(0);
    GameEventStorage ges2;
    ASSERT_EQ(players[0]->cmdPromptResponse(reply, rc, ges2), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(life(players[1]), 37);
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, "Test Flex"), 1);
}

TEST_F(MultiTargetsTest, OpenSplitWithNoArrowFittingRequiredLinkRefuses)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Flex Req", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, players[1]), Response::RespOk);
    ASSERT_EQ(arrow(players[0], spell, players[2]), Response::RespOk);
    GameEventStorage ges;
    EXPECT_NE(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(count(players[0], ZoneNames::STACK, "Test Flex Req"), 1);
    EXPECT_EQ(life(players[1]), 40);
    EXPECT_EQ(life(players[2]), 40);
}

TEST_F(MultiTargetsTest, BecomeMonarchGivesTheCrownToTheTargetedPlayerAndUndoes)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Crown", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, players[2]), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(game->getDesignationHolder(Command_SetDesignation::MONARCH), players[2]->getPlayerId());
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(game->getDesignationHolder(Command_SetDesignation::MONARCH), -1);
}

// U6-S: the valid-target answer carries how many targets the first targeted link takes.

TEST_F(MultiTargetsTest, ValidTargetsAnswerOfASingleTargetLinkIsOneToOne)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Crown", ZoneNames::STACK);
    Response_ValidTargets answer;
    ASSERT_EQ(query(players[0], spell, answer), Response::RespOk);
    ASSERT_EQ(answer.status(), Response_ValidTargets::OK);
    EXPECT_EQ(answer.min_targets(), 1);
    EXPECT_EQ(answer.max_targets(), 1);
}

TEST_F(MultiTargetsTest, ValidTargetsAnswerOfAnAnyNumberLinkAllowsNone)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Tapper", ZoneNames::STACK);
    Response_ValidTargets answer;
    ASSERT_EQ(query(players[0], spell, answer), Response::RespOk);
    ASSERT_EQ(answer.status(), Response_ValidTargets::OK);
    EXPECT_EQ(answer.min_targets(), 0);
    EXPECT_EQ(answer.max_targets(), 2);
}

TEST_F(MultiTargetsTest, ValidTargetsAnswerKeepsADividedLinkAboveOne)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Divide", ZoneNames::STACK);
    Response_ValidTargets answer;
    ASSERT_EQ(query(players[0], spell, answer), Response::RespOk);
    ASSERT_EQ(answer.status(), Response_ValidTargets::OK);
    EXPECT_EQ(answer.min_targets(), 0); // several targets may be picked, so Forge's minimum is 0
    EXPECT_EQ(answer.max_targets(), 2); // the divided amount, though TargetMax$ is not written
}

TEST_F(MultiTargetsTest, ValidTargetsAnswerOfACounterspellIsOneToOne)
{
    startGame();
    put(players[1], "Test Volley", ZoneNames::STACK); // something to counter
    Server_Card *spell = put(players[0], "Test Counter", ZoneNames::STACK);
    Response_ValidTargets answer;
    ASSERT_EQ(query(players[0], spell, answer), Response::RespOk);
    ASSERT_EQ(answer.status(), Response_ValidTargets::OK);
    EXPECT_EQ(answer.min_targets(), 1);
    EXPECT_EQ(answer.max_targets(), 1);
}

TEST_F(MultiTargetsTest, ValidTargetsAnswerWorksOutAnAmountMax)
{
    startGame();
    put(players[0], "Test Bear", ZoneNames::TABLE);
    put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Count X", ZoneNames::STACK);
    Response_ValidTargets answer;
    ASSERT_EQ(query(players[0], spell, answer), Response::RespOk);
    ASSERT_EQ(answer.status(), Response_ValidTargets::OK);
    EXPECT_EQ(answer.min_targets(), 0);
    EXPECT_EQ(answer.max_targets(), 2); // X = the caster's two creatures
}

} // namespace
