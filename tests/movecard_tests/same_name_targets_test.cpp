/** @file same_name_targets_test.cpp
 *  @brief "Target permanent and all others with the same name": the target sits on a TargetOnly link ahead of the
 *         DestroyAll or ChangeZoneAll. A face-down target has no name, so only it is affected (CR 708.2); a copy has
 *         the copied card's name and a transformed card that of the face that is up. Made-up cards in the shape of
 *         Maelstrom Pulse, Echoing Ruin, Echoing Truth, Declaration in Stone and Detention Sphere.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/effect_support_board_eval.h"
#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_rules_support.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_create_token.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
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
    {"pulse", "Name:Test Pulse\nManaCost:1 B G\nTypes:Sorcery\n"
              "A:SP$ TargetOnly | ValidTgts$ Permanent.nonLand | SubAbility$ DestroyAll\n"
              "SVar:DestroyAll:DB$ DestroyAll | ValidCards$ "
              "TargetedCard.Self,Permanent.NotDefinedTargeted+sharesNameWith Targeted\n"},
    {"ruin", "Name:Test Ruin\nManaCost:1 R\nTypes:Sorcery\n"
             "A:SP$ TargetOnly | ValidTgts$ Artifact | SubAbility$ DBDestroyAll\n"
             "SVar:DBDestroyAll:DB$ DestroyAll | ValidCards$ "
             "TargetedCard.Self,Artifact.NotDefinedTargeted+sharesNameWith Targeted\n"},
    {"truth", "Name:Test Truth\nManaCost:1 U\nTypes:Instant\n"
              "A:SP$ TargetOnly | ValidTgts$ Permanent.nonLand | SubAbility$ DBChangeZoneAll\n"
              "SVar:DBChangeZoneAll:DB$ ChangeZoneAll | Origin$ Battlefield | Destination$ Hand | ChangeType$ "
              "TargetedCard.Self,Permanent.NotDefinedTargeted+sharesNameWith Targeted\n"},
    {"stone", "Name:Test Stone\nManaCost:1 W\nTypes:Sorcery\n"
              "A:SP$ TargetOnly | ValidTgts$ Creature | SubAbility$ DBExile\n"
              "SVar:DBExile:DB$ ChangeZoneAll | Origin$ Battlefield | Destination$ Exile | Defined$ "
              "TargetedController | ChangeType$ "
              "TargetedCard.Self,Creature.NotDefinedTargeted+sharesNameWith Targeted\n"},
    {"sphere", "Name:Test Sphere\nManaCost:1 W U\nTypes:Sorcery\n"
               "A:SP$ TargetOnly | ValidTgts$ Permanent.nonLand | SubAbility$ DBChangeZoneAll\n"
               "SVar:DBChangeZoneAll:DB$ ChangeZoneAll | ChangeType$ Targeted.Self,Targeted.sameName | "
               "Origin$ Battlefield | Destination$ Exile\n"},
    {"villager", "Name:Test Villager\nManaCost:1 G\nTypes:Creature Human\nPT:1/1\n"
                 "AlternateMode:DoubleFaced\n\nALTERNATE\n\nName:Test Wolf\nTypes:Creature Werewolf\nPT:3/3\n"},
    {"bounce", "Name:Test Bounce\nManaCost:U\nTypes:Instant\n"
               "A:SP$ ChangeZone | ValidTgts$ Creature | Origin$ Battlefield | Destination$ Hand\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"wall", "Name:Test Wall\nManaCost:1 W\nTypes:Creature Wall\nPT:0/4\nK:Indestructible\n"},
    {"rock", "Name:Test Rock\nManaCost:1\nTypes:Artifact\n"},
    {"gem", "Name:Test Gem\nManaCost:2\nTypes:Artifact\n"},
    {"meadow", "Name:Test Meadow\nManaCost:no cost\nTypes:Land\n"},
    {"otter", "Name:Test Otter\nManaCost:1 G\nTypes:Creature Otter\nPT:1/1\n"},
    {"qkill", "Name:Test Qual Kill\nManaCost:1 B\nTypes:Sorcery\n"
              "A:SP$ TargetOnly | ValidTgts$ Creature | RememberTargets$ True | SubAbility$ DBKill\n"
              "SVar:DBKill:DB$ DestroyAll | ValidCards$ Creature.!IsRemembered | SubAbility$ DBCleanup\n"
              "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"},
    {"qbounce", "Name:Test Qual Bounce\nManaCost:1 U\nTypes:Sorcery\n"
                "A:SP$ TargetOnly | ValidTgts$ Creature | SubAbility$ DBMove\n"
                "SVar:DBMove:DB$ ChangeZoneAll | Origin$ Battlefield | Destination$ Hand | ChangeType$ "
                "Creature.!targetedBy\n"},
    {"qsearch", "Name:Test Qual Search\nManaCost:1 G\nTypes:Sorcery\n"
                "A:SP$ TargetOnly | ValidTgts$ Creature | SubAbility$ DBSearch\n"
                "SVar:DBSearch:DB$ ChangeZone | Origin$ Library | Destination$ Hand | Hidden$ True | AtRandom$ True | "
                "ChangeNum$ 1 | ChangeType$ Creature.Otter+!targetedBy\n"},
    {"qanimate", "Name:Test Qual Animate\nManaCost:1 G\nTypes:Sorcery\n"
                 "A:SP$ TargetOnly | ValidTgts$ Creature | SubAbility$ DBAnimate\n"
                 "SVar:DBAnimate:DB$ AnimateAll | ValidCards$ Creature.!targetedBy | Power$ 1 | Toughness$ 1\n"},
    {"qsac", "Name:Test Qual Sac\nManaCost:1 B\nTypes:Sorcery\n"
             "A:SP$ DestroyAll | Cost$ Sac<1/Creature> | ValidCards$ Creature.sharesCreatureTypeWith Sacrificed\n"},
    {"qsaczone", "Name:Test Qual Sac Zone\nManaCost:1 U\nTypes:Sorcery\n"
                 "A:SP$ ChangeZoneAll | Cost$ Sac<1/Artifact> | Origin$ Battlefield | Destination$ Hand | ChangeType$ "
                 "Artifact.sharesCardTypeWith Sacrificed\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Pulse", "Test Ruin", "Test Truth", "Test Stone", "Test Sphere", "Test Bounce",
                             "Test Qual Kill", "Test Qual Bounce", "Test Qual Search", "Test Qual Animate",
                             "Test Qual Sac", "Test Qual Sac Zone", "Test Otter"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 8; ++i) {
        for (const char *name : {"Test Bear", "Test Wall", "Test Rock", "Test Gem", "Test Meadow", "Test Villager"}) {
            deck.addCard(name, "main");
        }
    }
    return deck.writeToString_Native().toStdString();
}

class SameNameTargetsTest : public ::testing::Test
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
        server.library.addTokenScript("b_1_1_test_rat", "Name:Test Rat Token\nManaCost:no cost\nColors:black\n"
                                                        "Types:Creature Rat\nPT:1/1\nOracle:\n");
        server.library.addTokenScript("r_1_1_test_imp", "Name:Test Imp Token\nManaCost:no cost\nColors:red\n"
                                                        "Types:Creature Imp\nPT:1/1\nOracle:\n");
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
                const QList<Server_Card *> before = to->getCards();
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, to, 0, 0), Response::RespOk);
                for (Server_Card *moved : to->getCards()) {
                    if (!before.contains(moved)) {
                        return moved;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static Response::ResponseCode resolve(Server_Player *player, const Server_Card *card)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    /// Puts @p name on @p player's stack with an arrow to @p target.
    static Server_Card *aim(Server_Player *player, const QString &name, const Server_Card *target)
    {
        Server_Card *spell = put(player, name, ZoneNames::STACK);
        if (!spell) {
            return nullptr;
        }
        Command_CreateArrow cmd;
        cmd.set_start_player_id(player->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(target->getZone()->getName().toStdString());
        cmd.set_target_card_id(target->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(player->cmdCreateArrow(cmd, rc, ges), Response::RespOk);
        return spell;
    }

    static void createTokens(Server_Player *player, const char *script, int amount)
    {
        Command_CreateToken cmd;
        cmd.set_zone(ZoneNames::TABLE);
        cmd.set_card_name(script);
        cmd.set_token_script(script);
        cmd.set_destroy_on_zone_change(true);
        cmd.set_count(amount);
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(player->cmdCreateToken(cmd, rc, ges), Response::RespOk);
    }

    static QList<Server_Card *> tokens(Server_Player *player, const QString &script)
    {
        QList<Server_Card *> found;
        for (Server_Card *card : player->getZones().value(ZoneNames::TABLE)->getCards()) {
            if (card->getTokenScript() == script) {
                found.append(card);
            }
        }
        return found;
    }

    static QString where(const Server_Card *card)
    {
        return card->getZone()->getName();
    }
};

TEST_F(SameNameTargetsTest, PulseDestroysTheTargetAndItsNameOnEverySide)
{
    startGame();
    Server_Card *target = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *twin = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *mine = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *third = put(players[2], "Test Bear", ZoneNames::TABLE);
    Server_Card *inHand = put(players[1], "Test Bear", ZoneNames::HAND);
    Server_Card *land = put(players[1], "Test Meadow", ZoneNames::TABLE);
    Server_Card *rock = put(players[1], "Test Rock", ZoneNames::TABLE);
    Server_Card *wall = put(players[0], "Test Wall", ZoneNames::TABLE);
    ASSERT_TRUE(target && twin && mine && third && inHand && land && rock && wall);
    Server_Card *spell = aim(players[0], "Test Pulse", target);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    for (const Server_Card *gone : {target, twin, mine, third}) {
        EXPECT_EQ(where(gone), QString(ZoneNames::GRAVE));
    }
    EXPECT_EQ(where(inHand), QString(ZoneNames::HAND));
    for (const Server_Card *kept : {land, rock, wall}) {
        EXPECT_EQ(where(kept), QString(ZoneNames::TABLE));
    }
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    for (const Server_Card *back : {target, twin, mine, third}) {
        EXPECT_EQ(where(back), QString(ZoneNames::TABLE));
    }
}

TEST_F(SameNameTargetsTest, PulseLeavesIndestructiblePermanents)
{
    startGame();
    Server_Card *target = put(players[1], "Test Wall", ZoneNames::TABLE);
    Server_Card *twin = put(players[2], "Test Wall", ZoneNames::TABLE);
    ASSERT_TRUE(target && twin);
    Server_Card *spell = aim(players[0], "Test Pulse", target);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    EXPECT_EQ(where(spell), QString(ZoneNames::GRAVE)) << "it resolved";
    EXPECT_EQ(where(target), QString(ZoneNames::TABLE));
    EXPECT_EQ(where(twin), QString(ZoneNames::TABLE));
}

// CR 608.2b: its only target is gone, so the others with that name stay too.
TEST_F(SameNameTargetsTest, PulseDoesNothingWhenItsTargetLeft)
{
    startGame();
    Server_Card *target = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *twin = put(players[2], "Test Bear", ZoneNames::TABLE);
    ASSERT_TRUE(target && twin);
    Server_Card *spell = aim(players[0], "Test Pulse", target);
    Server_Card *bounce = aim(players[1], "Test Bounce", target);
    ASSERT_TRUE(spell && bounce);
    ASSERT_EQ(resolve(players[1], bounce), Response::RespOk);
    ASSERT_EQ(where(target), QString(ZoneNames::HAND));
    EXPECT_EQ(resolve(players[0], spell), Response::RespOk);
    EXPECT_EQ(where(spell), QString(ZoneNames::GRAVE));
    EXPECT_EQ(where(target), QString(ZoneNames::HAND));
    EXPECT_EQ(where(twin), QString(ZoneNames::TABLE));
}

TEST_F(SameNameTargetsTest, PulseOnATokenTakesTokensWithItsName)
{
    startGame();
    createTokens(players[1], "b_1_1_test_rat", 3);
    createTokens(players[2], "b_1_1_test_rat", 1);
    createTokens(players[1], "r_1_1_test_imp", 1);
    ASSERT_EQ(tokens(players[1], "b_1_1_test_rat").size(), 3);
    ASSERT_EQ(tokens(players[2], "b_1_1_test_rat").size(), 1);
    ASSERT_EQ(tokens(players[1], "r_1_1_test_imp").size(), 1);
    Server_Card *spell = aim(players[0], "Test Pulse", tokens(players[1], "b_1_1_test_rat").first());
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    EXPECT_TRUE(tokens(players[1], "b_1_1_test_rat").isEmpty());
    EXPECT_TRUE(tokens(players[2], "b_1_1_test_rat").isEmpty());
    EXPECT_EQ(tokens(players[1], "r_1_1_test_imp").size(), 1);
}

TEST_F(SameNameTargetsTest, PulseOnAFaceDownCreatureTakesOnlyIt)
{
    startGame();
    Server_Card *target = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *otherDown = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *faceUp = put(players[2], "Test Bear", ZoneNames::TABLE);
    ASSERT_TRUE(target && otherDown && faceUp);
    target->setFaceDown(true);
    otherDown->setFaceDown(true);
    Server_Card *spell = aim(players[0], "Test Pulse", target);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    EXPECT_EQ(where(target), QString(ZoneNames::GRAVE));
    EXPECT_EQ(where(otherDown), QString(ZoneNames::TABLE));
    EXPECT_EQ(where(faceUp), QString(ZoneNames::TABLE));
}

// The other way round: a face-down card doesn't share the name it has when face up.
TEST_F(SameNameTargetsTest, PulseOnAFaceUpCreatureLeavesFaceDownOnes)
{
    startGame();
    Server_Card *target = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *down = put(players[2], "Test Bear", ZoneNames::TABLE);
    ASSERT_TRUE(target && down);
    down->setFaceDown(true);
    Server_Card *spell = aim(players[0], "Test Pulse", target);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    EXPECT_EQ(where(target), QString(ZoneNames::GRAVE));
    EXPECT_EQ(where(down), QString(ZoneNames::TABLE));
}

TEST_F(SameNameTargetsTest, TruthReturnsEveryPermanentWithTheTargetsName)
{
    startGame();
    Server_Card *target = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *twin = put(players[2], "Test Bear", ZoneNames::TABLE);
    Server_Card *rock = put(players[1], "Test Rock", ZoneNames::TABLE);
    ASSERT_TRUE(target && twin && rock);
    Server_Card *spell = aim(players[0], "Test Truth", target);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    EXPECT_EQ(where(target), QString(ZoneNames::HAND));
    EXPECT_EQ(where(twin), QString(ZoneNames::HAND));
    EXPECT_EQ(where(rock), QString(ZoneNames::TABLE));
}

TEST_F(SameNameTargetsTest, TruthOnAMorphReturnsOnlyIt)
{
    startGame();
    Server_Card *target = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *faceUp = put(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_TRUE(target && faceUp);
    target->setFaceDown(true);
    Server_Card *spell = aim(players[0], "Test Truth", target);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    EXPECT_EQ(where(target), QString(ZoneNames::HAND));
    EXPECT_EQ(where(faceUp), QString(ZoneNames::TABLE));
}

TEST_F(SameNameTargetsTest, RuinDestroysArtifactsWithTheTargetsName)
{
    startGame();
    Server_Card *target = put(players[1], "Test Rock", ZoneNames::TABLE);
    Server_Card *mine = put(players[0], "Test Rock", ZoneNames::TABLE);
    Server_Card *gem = put(players[1], "Test Gem", ZoneNames::TABLE);
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_TRUE(target && mine && gem && bear);
    Server_Card *spell = aim(players[0], "Test Ruin", target);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    EXPECT_EQ(where(target), QString(ZoneNames::GRAVE));
    EXPECT_EQ(where(mine), QString(ZoneNames::GRAVE));
    EXPECT_EQ(where(gem), QString(ZoneNames::TABLE));
    EXPECT_EQ(where(bear), QString(ZoneNames::TABLE));
}

/// The spells that take every permanent with the target's name. Test Stone looks only at the target's controller, so
/// these tests keep every card on one side.
const char *kSpells[] = {"Test Pulse", "Test Truth", "Test Stone", "Test Sphere"};

class SameNameSpellsTest : public SameNameTargetsTest, public ::testing::WithParamInterface<const char *>
{
};

TEST_P(SameNameSpellsTest, ACopySharesTheCopiedCardsName)
{
    startGame();
    Server_Card *target = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *copy = put(players[1], "Test Villager", ZoneNames::TABLE);
    Server_Card *otherCopy = put(players[1], "Test Wall", ZoneNames::TABLE);
    Server_Card *villager = put(players[1], "Test Villager", ZoneNames::TABLE);
    ASSERT_TRUE(target && copy && otherCopy && villager);
    copy->setCopyOf("Test Bear");
    otherCopy->setCopyOf("Test Gem");
    Server_Card *spell = aim(players[0], GetParam(), target);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    EXPECT_NE(where(target), QString(ZoneNames::TABLE));
    EXPECT_NE(where(copy), QString(ZoneNames::TABLE));
    EXPECT_EQ(where(otherCopy), QString(ZoneNames::TABLE)) << "a copy of something else neither goes nor refuses";
    EXPECT_EQ(where(villager), QString(ZoneNames::TABLE)) << "the copy's own printed name doesn't count";
}

TEST_P(SameNameSpellsTest, ACopyAsTheTargetTakesTheCopiedCards)
{
    startGame();
    Server_Card *target = put(players[1], "Test Villager", ZoneNames::TABLE);
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *villager = put(players[1], "Test Villager", ZoneNames::TABLE);
    ASSERT_TRUE(target && bear && villager);
    target->setCopyOf("Test Bear");
    Server_Card *spell = aim(players[0], GetParam(), target);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    EXPECT_NE(where(target), QString(ZoneNames::TABLE));
    EXPECT_NE(where(bear), QString(ZoneNames::TABLE));
    EXPECT_EQ(where(villager), QString(ZoneNames::TABLE));
}

// The face-down target itself still goes: `Targeted.Self` is the target, not the spell.
TEST_P(SameNameSpellsTest, AFaceDownTargetGoesAlone)
{
    startGame();
    Server_Card *target = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *copy = put(players[1], "Test Villager", ZoneNames::TABLE);
    ASSERT_TRUE(target && bear && copy);
    target->setFaceDown(true);
    copy->setCopyOf("Test Bear");
    Server_Card *spell = aim(players[0], GetParam(), target);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    EXPECT_NE(where(target), QString(ZoneNames::TABLE));
    EXPECT_EQ(where(bear), QString(ZoneNames::TABLE));
    EXPECT_EQ(where(copy), QString(ZoneNames::TABLE));
}

// CR 712.8: a transformed permanent has only the name of the face that is up.
TEST_P(SameNameSpellsTest, AFrontFaceTargetLeavesTransformedOnes)
{
    startGame();
    Server_Card *target = put(players[1], "Test Villager", ZoneNames::TABLE);
    Server_Card *front = put(players[1], "Test Villager", ZoneNames::TABLE);
    Server_Card *wolf = put(players[1], "Test Villager", ZoneNames::TABLE);
    ASSERT_TRUE(target && front && wolf);
    wolf->setActiveFace("Test Wolf");
    Server_Card *spell = aim(players[0], GetParam(), target);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    EXPECT_NE(where(target), QString(ZoneNames::TABLE));
    EXPECT_NE(where(front), QString(ZoneNames::TABLE));
    EXPECT_EQ(where(wolf), QString(ZoneNames::TABLE));
}

TEST_P(SameNameSpellsTest, ATransformedTargetTakesOnlyTransformedOnes)
{
    startGame();
    Server_Card *target = put(players[1], "Test Villager", ZoneNames::TABLE);
    Server_Card *wolf = put(players[1], "Test Villager", ZoneNames::TABLE);
    Server_Card *front = put(players[1], "Test Villager", ZoneNames::TABLE);
    ASSERT_TRUE(target && wolf && front);
    target->setActiveFace("Test Wolf");
    wolf->setActiveFace("Test Wolf");
    Server_Card *spell = aim(players[0], GetParam(), target);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    EXPECT_NE(where(target), QString(ZoneNames::TABLE));
    EXPECT_NE(where(wolf), QString(ZoneNames::TABLE));
    EXPECT_EQ(where(front), QString(ZoneNames::TABLE));
}

INSTANTIATE_TEST_SUITE_P(Spells, SameNameSpellsTest, ::testing::ValuesIn(kSpells));

// The players read this text, so it names no script words.
TEST_F(SameNameTargetsTest, TheRefusalIsInPlainWords)
{
    startGame();
    const Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    for (const char *valid : {"TargetedCard.Self,Permanent.NotDefinedTargeted+sharesNameWith Targeted",
                              "Targeted.Self,Targeted.sameName"}) {
        const QString reason = effectsupport::sweepUnknownReason(bear, valid);
        EXPECT_TRUE(reason.contains("Test Bear"));
        EXPECT_TRUE(reason.contains("same name as the target"));
        EXPECT_FALSE(reason.contains("Targeted"));
    }
}

// #4240: the shared facts builder reads the named qualifiers for each effect family, not only the one a card first hit.
TEST_F(SameNameTargetsTest, TheSharedResolverReadsNegatedRememberedInDestroyAll)
{
    startGame();
    Server_Card *target = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *other = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *mine = put(players[0], "Test Bear", ZoneNames::TABLE);
    ASSERT_TRUE(target && other && mine);
    Server_Card *spell = aim(players[0], "Test Qual Kill", target);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    EXPECT_EQ(where(target), QString(ZoneNames::TABLE)) << "the remembered target is kept";
    EXPECT_EQ(where(other), QString(ZoneNames::GRAVE));
    EXPECT_EQ(where(mine), QString(ZoneNames::GRAVE));
}

TEST_F(SameNameTargetsTest, TheSharedResolverReadsNegatedTargetedByInChangeZoneAll)
{
    startGame();
    Server_Card *target = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *other = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *mine = put(players[0], "Test Wall", ZoneNames::TABLE);
    ASSERT_TRUE(target && other && mine);
    Server_Card *spell = aim(players[0], "Test Qual Bounce", target);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    EXPECT_EQ(where(target), QString(ZoneNames::TABLE)) << "the targeted creature is not !targetedBy";
    EXPECT_EQ(where(other), QString(ZoneNames::HAND));
    EXPECT_EQ(where(mine), QString(ZoneNames::HAND));
}

TEST_F(SameNameTargetsTest, TheSharedResolverReadsNegatedTargetedByInLibrarySearch)
{
    startGame();
    Server_Card *target = put(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(target, nullptr);
    Server_Card *spell = aim(players[0], "Test Qual Search", target);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    EXPECT_EQ(where(spell), QString(ZoneNames::GRAVE));
    bool found = false;
    for (const Server_Card *card : players[0]->getZones().value(ZoneNames::HAND)->getCards()) {
        found = found || card->getName() == "Test Otter";
    }
    EXPECT_TRUE(found) << "the !targetedBy Otter in the library is found";
}

TEST_F(SameNameTargetsTest, TheSharedResolverReadsNegatedTargetedByInAnimate)
{
    startGame();
    Server_Card *target = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *other = put(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_TRUE(target && other);
    Server_Card *spell = aim(players[0], "Test Qual Animate", target);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    GameEventStorage recompute;
    game->recomputeStatics(recompute);
    EXPECT_EQ(target->getPT(), QStringLiteral("2/2"));
    EXPECT_EQ(other->getPT(), QStringLiteral("1/1"));
}

TEST_F(SameNameTargetsTest, TheSharedResolverReadsSharesCreatureTypeWithSacrificedInDestroyAll)
{
    startGame();
    Server_Card *sacrificed = put(players[0], "Test Bear", ZoneNames::GRAVE);
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *wall = put(players[1], "Test Wall", ZoneNames::TABLE);
    Server_Card *rock = put(players[0], "Test Rock", ZoneNames::TABLE);
    ASSERT_TRUE(sacrificed && bear && wall && rock);
    Server_Card *spell = put(players[0], "Test Qual Sac", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    spell->setPaidCards(QList<rules::CardFacts>{serverrules::factsOf(server.library, sacrificed, true)}, std::nullopt);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    EXPECT_EQ(where(bear), QString(ZoneNames::GRAVE)) << "the other Bear shares a creature type";
    EXPECT_EQ(where(wall), QString(ZoneNames::TABLE));
    EXPECT_EQ(where(rock), QString(ZoneNames::TABLE));
}

TEST_F(SameNameTargetsTest, TheSharedResolverReadsSharesCardTypeWithSacrificedInChangeZoneAll)
{
    startGame();
    Server_Card *sacrificed = put(players[0], "Test Rock", ZoneNames::GRAVE);
    Server_Card *rock = put(players[1], "Test Rock", ZoneNames::TABLE);
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_TRUE(sacrificed && rock && bear);
    Server_Card *spell = put(players[0], "Test Qual Sac Zone", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    spell->setPaidCards(QList<rules::CardFacts>{serverrules::factsOf(server.library, sacrificed, true)}, std::nullopt);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    EXPECT_EQ(where(rock), QString(ZoneNames::HAND)) << "the other Artifact shares a card type";
    EXPECT_EQ(where(bear), QString(ZoneNames::TABLE));
}

} // namespace
