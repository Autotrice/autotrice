/** @file ascend_blessing_test.cpp
 *  @brief CR 702.131 Ascend & City's Blessing: persistent non-exclusive designation, permanent & spell Ascend,
 *         Count$Blessing.A.B, Condition$ Blessing statics/combat, phasing/face-down edges, manual
 * Command_SetDesignation, concede cleanup, and Command_UndoResolve. Scripts are made-up cards in Forge syntax.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_combat_restrictions.h"
#include "game/server_game.h"
#include "game/server_keyword_statics.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_concede.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_designation.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_player.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_playerproperties.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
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
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"charger", "Name:Test Ascend Charger\nManaCost:2 B\nTypes:Creature Horse\nPT:2/2\nK:Ascend\n"
                "S:Mode$ Continuous | AffectedDefined$ Self | AddPower$ 2 | AddToughness$ 2 | Condition$ Blessing\n"
                "S:Mode$ CantBlockBy | ValidAttacker$ Card.Self | Condition$ Blessing\n"},
    {"flyers", "Name:Test Blessing Flyers\nManaCost:2 W\nTypes:Enchantment\n"
               "S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddKeyword$ Flying | Condition$ Blessing\n"},
    {"secrets", "Name:Test Golden Secrets\nManaCost:1 U U\nTypes:Sorcery\nK:Ascend\n"
                "A:SP$ Draw | NumCards$ X\nSVar:X:Count$Blessing.3.2\n"},
    {"targeted_ascend", "Name:Test Targeted Ascend\nManaCost:1 B\nTypes:Instant\nK:Ascend\n"
                        "A:SP$ Destroy | ValidTgts$ Creature | SubAbility$ DBDraw\n"
                        "SVar:DBDraw:DB$ Draw | NumCards$ 1\n"},
    {"token_maker", "Name:Test Make Token\nManaCost:1 W\nTypes:Sorcery\n"
                    "A:SP$ Token | TokenAmount$ 1 | TokenScript$ w_1_1_soldier\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 14; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (const char *name : {"Test Ascend Charger", "Test Ascend Charger", "Test Blessing Flyers",
                             "Test Golden Secrets", "Test Golden Secrets", "Test Targeted Ascend", "Test Make Token"}) {
        deck.addCard(name, "main");
    }
    return deck.writeToString_Native().toStdString();
}

class AscendBlessingTest : public ::testing::Test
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
        server.library.addTokenScript("w_1_1_soldier", "Name:Soldier Token\nManaCost:no cost\nColors:white\n"
                                                       "Types:Creature Soldier\nPT:1/1\nOracle:\n");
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
    }

    Server_Card *put(Server_Player *player, const QString &name, const char *to, bool faceDown = false)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *dest = player->getZones().value(to);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                const QList<Server_Card *> before = dest->getCards();
                CardToMove move;
                move.set_card_id(i);
                move.set_face_down(faceDown);
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, dest, 0, 0), Response::RespOk);
                game->recomputeStatics(ges);
                for (Server_Card *moved : dest->getCards()) {
                    if (!before.contains(moved)) {
                        return moved;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    void moveToGrave(Server_Player *player, Server_Card *card)
    {
        CardToMove move;
        move.set_card_id(card->getId());
        GameEventStorage ges;
        ASSERT_EQ(player->moveCard(ges, player->getZones().value(ZoneNames::TABLE), {&move},
                                   player->getZones().value(ZoneNames::GRAVE), 0, 0),
                  Response::RespOk);
        game->recomputeStatics(ges);
    }

    void recompute()
    {
        GameEventStorage ges;
        game->recomputeStatics(ges);
    }

    static int count(Server_Player *player, const char *zone)
    {
        return static_cast<int>(player->getZones().value(zone)->getCards().size());
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card)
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

    static Response::ResponseCode setBlessing(Server_Player *actor, int targetId, bool clear = false)
    {
        Command_SetDesignation cmd;
        cmd.set_designation(Command_SetDesignation::CITYS_BLESSING);
        cmd.set_player_id(targetId);
        cmd.set_clear(clear);
        ResponseContainer rc(0);
        GameEventStorage ges;
        return actor->cmdSetDesignation(cmd, rc, ges);
    }

    static void drawArrow(Server_Player *player, Server_Card *from, Server_Card *target, int targetOwnerId)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(player->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(from->getId());
        cmd.set_target_player_id(targetOwnerId);
        cmd.set_target_zone(ZoneNames::TABLE);
        cmd.set_target_card_id(target->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(player->cmdCreateArrow(cmd, rc, ges), Response::RespOk);
    }
};

TEST_F(AscendBlessingTest, PermanentAscendAtTenEnablesStaticsAndPersists)
{
    startGame();
    QList<Server_Card *> bears;
    for (int i = 0; i < 7; ++i) {
        bears.append(put(players[0], "Test Bear", ZoneNames::TABLE));
    }
    Server_Card *flyers = put(players[0], "Test Blessing Flyers", ZoneNames::TABLE);
    ASSERT_NE(flyers, nullptr);
    Server_Card *charger = put(players[0], "Test Ascend Charger", ZoneNames::TABLE);
    ASSERT_NE(charger, nullptr);
    // 9 permanents so far: no blessing yet.
    EXPECT_FALSE(game->hasCitysBlessing(0));
    EXPECT_EQ(charger->getPT(), "2/2");
    EXPECT_FALSE(grantedKeywordsOf(game, server.library, charger).keywords.contains("Flying"));

    Server_Card *oppBear = put(players[1], "Test Bear", ZoneNames::TABLE);
    CombatAttack atk;
    atk.attackerPlayerId = 0;
    atk.attackerCardId = charger->getId();
    atk.defenderPlayerId = 1;
    atk.blockers.append({1, oppBear->getId()});
    EXPECT_TRUE(combatRestrictionIssues(game, server.library, {atk}, false).isEmpty());

    // 10th permanent triggers Ascend and turns on P/T, keyword, and CantBlockBy in the same command.
    bears.append(put(players[0], "Test Bear", ZoneNames::TABLE));
    EXPECT_TRUE(game->hasCitysBlessing(0));
    EXPECT_EQ(charger->getPT(), "4/4");
    EXPECT_TRUE(grantedKeywordsOf(game, server.library, charger).keywords.contains("Flying"));
    EXPECT_EQ(combatRestrictionIssues(game, server.library, {atk}, false).size(), 1);

    // Dropping below 10 permanents keeps the city's blessing and its statics.
    moveToGrave(players[0], bears.takeLast());
    EXPECT_TRUE(game->hasCitysBlessing(0));
    EXPECT_EQ(charger->getPT(), "4/4");
    EXPECT_EQ(combatRestrictionIssues(game, server.library, {atk}, false).size(), 1);
}

TEST_F(AscendBlessingTest, TenPermanentsWithoutAscendDoesNotGrantBlessing)
{
    startGame();
    for (int i = 0; i < 10; ++i) {
        put(players[0], "Test Bear", ZoneNames::TABLE);
    }
    EXPECT_FALSE(game->hasCitysBlessing(0));
}

TEST_F(AscendBlessingTest, FaceDownAndPhasedOutEdgeCases)
{
    startGame();
    // Player 0: 9 face-up bears + 1 face-down Ascend creature -> does not ascend until flipped face-up.
    for (int i = 0; i < 9; ++i) {
        put(players[0], "Test Bear", ZoneNames::TABLE);
    }
    Server_Card *faceDownAscend = put(players[0], "Test Ascend Charger", ZoneNames::TABLE, true);
    ASSERT_NE(faceDownAscend, nullptr);
    EXPECT_FALSE(game->hasCitysBlessing(0));
    faceDownAscend->setFaceDown(false);
    recompute();
    EXPECT_TRUE(game->hasCitysBlessing(0));

    // Player 1: 9 face-down permanents + 1 face-up Ascend creature -> face-down permanents count toward 10.
    for (int i = 0; i < 9; ++i) {
        put(players[1], "Test Bear", ZoneNames::TABLE, true);
    }
    put(players[1], "Test Ascend Charger", ZoneNames::TABLE);
    EXPECT_TRUE(game->hasCitysBlessing(1));

    // Player 2: 9 normal permanents + 1 phased-out bear + 1 phased-out Ascend -> phased-out neither counts nor ascends.
    for (int i = 0; i < 8; ++i) {
        put(players[2], "Test Bear", ZoneNames::TABLE);
    }
    Server_Card *phasedBear = put(players[2], "Test Bear", ZoneNames::TABLE);
    phasedBear->setPhasedOut(true);
    Server_Card *phasedAscend = put(players[2], "Test Ascend Charger", ZoneNames::TABLE);
    phasedAscend->setPhasedOut(true);
    recompute();
    EXPECT_FALSE(game->hasCitysBlessing(2));

    // Unphase Ascend with 8 normal + 1 phased bear + 1 Ascend = 9 non-phased permanents -> still false.
    phasedAscend->setPhasedOut(false);
    recompute();
    EXPECT_FALSE(game->hasCitysBlessing(2));

    // Unphase the 10th bear -> now 10 non-phased permanents with face-up Ascend -> true.
    phasedBear->setPhasedOut(false);
    recompute();
    EXPECT_TRUE(game->hasCitysBlessing(2));
}

TEST_F(AscendBlessingTest, NonExclusiveAndConcedeClearsWithoutPassing)
{
    startGame(true, true);
    ASSERT_EQ(setBlessing(players[0], 0), Response::RespOk);
    ASSERT_EQ(setBlessing(players[1], 1), Response::RespOk);
    EXPECT_TRUE(game->hasCitysBlessing(0));
    EXPECT_TRUE(game->hasCitysBlessing(1));
    EXPECT_FALSE(game->hasCitysBlessing(2));

    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdConcede(Command_Concede(), rc, ges), Response::RespOk);
    EXPECT_FALSE(game->hasCitysBlessing(0));
    EXPECT_TRUE(game->hasCitysBlessing(1));
    EXPECT_FALSE(game->hasCitysBlessing(2));
}

TEST_F(AscendBlessingTest, ManualSetDesignationAndProperties)
{
    startGame(false, false);
    EXPECT_EQ(setBlessing(players[0], 0), Response::RespFunctionNotAllowed);
    delete game;
    game = nullptr;

    startGame(true, false);
    ASSERT_EQ(setBlessing(players[0], 0), Response::RespOk);
    ASSERT_EQ(setBlessing(players[1], 1), Response::RespOk);
    EXPECT_TRUE(game->hasCitysBlessing(0));
    EXPECT_TRUE(game->hasCitysBlessing(1));

    ServerInfo_Player info0;
    players[0]->getInfo(&info0, players[0], false, true);
    EXPECT_TRUE(info0.properties().citys_blessing());

    // clear = true clears only player 0; player 1 keeps it.
    ASSERT_EQ(setBlessing(players[0], 0, true), Response::RespOk);
    EXPECT_FALSE(game->hasCitysBlessing(0));
    EXPECT_TRUE(game->hasCitysBlessing(1));

    // #4680: player_id = -1 names everyone, so only a judge may send it.
    EXPECT_EQ(setBlessing(players[0], -1), Response::RespContextError);
    EXPECT_TRUE(game->hasCitysBlessing(1));
    ASSERT_EQ(setBlessing(players[1], 1, true), Response::RespOk);
    EXPECT_FALSE(game->hasCitysBlessing(1));
}

TEST_F(AscendBlessingTest, SpellAscendProjectsCountAndUndoes)
{
    startGame();
    for (int i = 0; i < 9; ++i) {
        put(players[0], "Test Bear", ZoneNames::TABLE);
    }
    const int handBefore = count(players[0], ZoneNames::HAND);
    Server_Card *secrets1 = put(players[0], "Test Golden Secrets", ZoneNames::STACK);
    ASSERT_EQ(resolve(players[0], secrets1), Response::RespOk);
    EXPECT_FALSE(game->hasCitysBlessing(0));
    EXPECT_EQ(count(players[0], ZoneNames::HAND), handBefore + 2);

    // 10th permanent -> next Test Golden Secrets ascends before evaluating Count$Blessing.3.2 -> draws 3.
    put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *secrets2 = put(players[0], "Test Golden Secrets", ZoneNames::STACK);
    ASSERT_EQ(resolve(players[0], secrets2), Response::RespOk);
    EXPECT_TRUE(game->hasCitysBlessing(0));
    EXPECT_EQ(count(players[0], ZoneNames::HAND), handBefore + 2 + 3);

    // Undo reverts both the 3 drawn cards and the city's blessing.
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_FALSE(game->hasCitysBlessing(0));
    EXPECT_EQ(count(players[0], ZoneNames::HAND), handBefore + 2);

    // Fizzled targeted spell with Ascend does NOT grant city's blessing (CR 608.2b).
    Server_Card *oppBear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *targeted = put(players[0], "Test Targeted Ascend", ZoneNames::STACK);
    drawArrow(players[0], targeted, oppBear, 1);
    moveToGrave(players[1], oppBear); // target vanishes -> arrow deleted -> vanishedTargets > 0 -> fizzles
    ASSERT_EQ(resolve(players[0], targeted), Response::RespOk);
    EXPECT_FALSE(game->hasCitysBlessing(0));
}

TEST_F(AscendBlessingTest, TokenSpellTriggeringPermanentAscendUndoesCleanly)
{
    startGame();
    for (int i = 0; i < 8; ++i) {
        put(players[0], "Test Bear", ZoneNames::TABLE);
    }
    Server_Card *charger = put(players[0], "Test Ascend Charger", ZoneNames::TABLE);
    ASSERT_NE(charger, nullptr);
    EXPECT_FALSE(game->hasCitysBlessing(0));

    // Resolving a token spell takes player 0 from 9 -> 10 permanents, triggering charger's Ascend.
    Server_Card *tokenSpell = put(players[0], "Test Make Token", ZoneNames::STACK);
    ASSERT_EQ(resolve(players[0], tokenSpell), Response::RespOk);
    EXPECT_TRUE(game->hasCitysBlessing(0));
    EXPECT_EQ(count(players[0], ZoneNames::TABLE), 10);

    // Undo removes the token AND reverts the city's blessing.
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_FALSE(game->hasCitysBlessing(0));
    EXPECT_EQ(count(players[0], ZoneNames::TABLE), 9);
}

} // namespace
