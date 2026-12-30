/** @file player_leave_control_test.cpp
 *  @brief S5-4: CR 800.4a and 800.4c clean-up when a player leaves.
 *         Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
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
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
#include <libcockatrice/protocol/pb/command_concede.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_leave_game.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (this test is in grouped-tests.cmake).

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
    {"elk", "Name:Test Elk\nManaCost:2 G\nTypes:Creature Elk\nPT:3/3\n"},
    {"steal", "Name:Test Steal\nManaCost:3 U\nTypes:Sorcery\nA:SP$ GainControl | ValidTgts$ Creature\n"},
    {"threaten", "Name:Test Threaten\nManaCost:2 R\nTypes:Sorcery\n"
                 "A:SP$ GainControl | ValidTgts$ Creature | LoseControl$ EOT | Untap$ True | AddKWs$ Haste\n"},
    {"mindaura", "Name:Test Mind Aura\nManaCost:3 U\nTypes:Enchantment Aura\nK:Enchant:Creature\n"
                 "S:Mode$ Continuous | AffectedDefined$ Enchanted | GainControl$ You\n"},
    {"reanimate", "Name:Test Reanimate\nManaCost:3 B\nTypes:Sorcery\n"
                  "A:SP$ ChangeZone | Origin$ Graveyard | Destination$ Battlefield | GainControl$ True | "
                  "ValidTgts$ Creature | TgtZone$ Graveyard\n"},
    {"bolt", "Name:Test Bolt\nManaCost:R\nTypes:Instant\nA:SP$ DealDamage | ValidTgts$ Any | NumDmg$ 3\n"},
    {"lord", "Name:Test Lord\nManaCost:1 W\nTypes:Enchantment\n"
             "S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddPower$ 2 | AddToughness$ 2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Test Bear", "Test Elk", "Test Steal", "Test Threaten", "Test Mind Aura", "Test Reanimate", "Test Lord",
          "Test Bolt"}) {
        for (int i = 0; i < 3; ++i) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class PlayerLeaveControlTest : public ::testing::Test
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

    static Response::ResponseCode
    moveCmd(Server_Player *actor, Server_Card *card, Server_Player *toPlayer, const char *toZone, int x = 0, int y = 0)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(card->getZone()->getPlayer()->getPlayerId());
        cmd->set_start_zone(card->getZone()->getName().toStdString());
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        cmd->set_target_player_id(toPlayer->getPlayerId());
        cmd->set_target_zone(toZone);
        cmd->set_x(x);
        cmd->set_y(y);
        ResponseContainer rc(0);
        GameEventStorage ges;
        return actor->processGameCommand(command, rc, ges);
    }

    static Response::ResponseCode attachCmd(Server_Player *owner, const Server_Card *child, const Server_Card *host)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_AttachCard::ext);
        cmd->set_start_zone(ZoneNames::TABLE);
        cmd->set_card_id(child->getId());
        cmd->set_target_player_id(host->getZone()->getPlayer()->getPlayerId());
        cmd->set_target_zone(ZoneNames::TABLE);
        cmd->set_target_card_id(host->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return owner->processGameCommand(command, rc, ges);
    }

    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *source, const Server_Card *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(source->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(source->getZone()->getName().toStdString());
        cmd.set_start_card_id(source->getId());
        cmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(target->getZone()->getName().toStdString());
        cmd.set_target_card_id(target->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    static Response::ResponseCode resolveCmd(Server_Player *player, Server_Card *card)
    {
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(card ? card->getId() : 12345);
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->processGameCommand(command, rc, ges);
    }

    static Response::ResponseCode castAt(Server_Player *caster, const QString &spellName, Server_Card *target)
    {
        Server_Card *spell = put(caster, spellName, ZoneNames::STACK);
        if (!spell) {
            return Response::RespNameNotFound;
        }
        (void)arrow(caster, spell, target);
        return resolveCmd(caster, spell);
    }

    static Response::ResponseCode concede(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_Concede::ext);
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->processGameCommand(command, rc, ges);
    }

    static int controllerOf(const Server_Card *card)
    {
        return card && card->getZone() && card->getZone()->getName() == ZoneNames::TABLE && card->getZone()->getPlayer()
                   ? card->getZone()->getPlayer()->getPlayerId()
                   : -1;
    }

    static int countNamed(Server_Player *player, const char *zoneName, const QString &name)
    {
        Server_CardZone *z = zone(player, zoneName);
        if (!z) {
            return 0;
        }
        int n = 0;
        for (const Server_Card *c : z->getCards()) {
            if (c->getName() == name) {
                ++n;
            }
        }
        return n;
    }
};

TEST_F(PlayerLeaveControlTest, OwnedStolenPermanentsRemovedFromAllOpponentsOnConcede)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *elk = put(players[0], "Test Elk");

    // P1 steals P0's bear via GainControl; P2 steals P0's elk via Test Mind Aura.
    ASSERT_EQ(castAt(players[1], "Test Steal", bear), Response::RespOk);
    Server_Card *aura = put(players[2], "Test Mind Aura");
    ASSERT_EQ(attachCmd(players[2], aura, elk), Response::RespOk);
    EXPECT_EQ(controllerOf(bear), 1);
    EXPECT_EQ(controllerOf(elk), 2);
    EXPECT_EQ(aura->getParentCard(), elk);

    // P0 also has a card sitting in P1's stack ("Owner: A").
    Server_Card *borrowed = put(players[0], "Test Bear", ZoneNames::EXILE);
    {
        const Server_AbstractPlayer::CrossOwnerMoves cross(players[1]);
        CardToMove move;
        move.set_card_id(borrowed->getId());
        GameEventStorage ges;
        ASSERT_EQ(players[1]->moveCard(ges, zone(players[0], ZoneNames::EXILE), {&move},
                                       zone(players[1], ZoneNames::STACK), 0, 0),
                  Response::RespOk);
    }
    EXPECT_EQ(countNamed(players[1], ZoneNames::STACK, "Test Bear"), 1);

    // P0 concedes: CR 800.4a removes all objects owned by P0 from every opponent's zones.
    ASSERT_EQ(concede(players[0]), Response::RespOk);
    EXPECT_EQ(countNamed(players[1], ZoneNames::TABLE, "Test Bear"), 0);
    EXPECT_EQ(countNamed(players[2], ZoneNames::TABLE, "Test Elk"), 0);
    EXPECT_EQ(countNamed(players[1], ZoneNames::STACK, "Test Bear"), 0);
    EXPECT_EQ(aura->getParentCard(), nullptr);
    EXPECT_TRUE(game->getControlEffects().isEmpty());
}

// CR 608.2b: a spell whose only target was a player who then left has no legal target and does nothing.
TEST_F(PlayerLeaveControlTest, ASpellAimedAtALeavingPlayerRemembersItsTarget)
{
    startGame();
    Server_Card *bolt = put(players[0], "Test Bolt", ZoneNames::STACK);
    ASSERT_NE(bolt, nullptr);
    Command_CreateArrow cmd;
    cmd.set_start_player_id(players[0]->getPlayerId());
    cmd.set_start_zone(ZoneNames::STACK);
    cmd.set_start_card_id(bolt->getId());
    cmd.set_target_player_id(players[1]->getPlayerId());
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdCreateArrow(cmd, rc, ges), Response::RespOk);
    ASSERT_EQ(concede(players[1]), Response::RespOk);
    EXPECT_EQ(bolt->getVanishedTargets(), 1);
    ASSERT_EQ(resolveCmd(players[0], bolt), Response::RespOk);
    EXPECT_EQ(countNamed(players[0], ZoneNames::GRAVE, "Test Bolt"), 1);
}

TEST_F(PlayerLeaveControlTest, OwnedObjectsAndControlEffectsCleanedUpOnRemoveParticipant)
{
    startGame();
    Server_Card *bearA = put(players[0], "Test Bear");
    Server_Card *elkB = put(players[1], "Test Elk");

    // P2 steals P0's bear; P0 steals P1's elk.
    ASSERT_EQ(castAt(players[2], "Test Steal", bearA), Response::RespOk);
    ASSERT_EQ(castAt(players[0], "Test Steal", elkB), Response::RespOk);
    EXPECT_EQ(controllerOf(bearA), 2);
    EXPECT_EQ(controllerOf(elkB), 0);

    // P0 leaves the game (removeParticipant via Command_LeaveGame).
    GameCommand command;
    command.MutableExtension(Command_LeaveGame::ext);
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->processGameCommand(command, rc, ges), Response::RespOk);

    // P0's bear is gone from P2's table, P0's ControlEffect is gone, and P1's elk returned to P1.
    EXPECT_EQ(countNamed(players[2], ZoneNames::TABLE, "Test Bear"), 0);
    EXPECT_EQ(controllerOf(elkB), 1);
    EXPECT_EQ(countNamed(players[1], ZoneNames::TABLE, "Test Elk"), 1);
    EXPECT_TRUE(game->getControlEffects().isEmpty());
}

TEST_F(PlayerLeaveControlTest, LeavingPlayersControlEffectEndsSoEarlierAuraOrDefaultControllerWins)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear");
    Server_Card *elk = put(players[1], "Test Elk");

    // P2 attaches Test Mind Aura (T1) to bear; then P0 steals bear with Threaten (T2 > T1).
    Server_Card *aura = put(players[2], "Test Mind Aura");
    ASSERT_EQ(attachCmd(players[2], aura, bear), Response::RespOk);
    ASSERT_EQ(castAt(players[0], "Test Threaten", bear), Response::RespOk);
    EXPECT_EQ(controllerOf(bear), 0);

    // Make P1 the active player so P0 conceding does not end the turn and expire EOT effects yet.
    game->setActivePlayer(1);

    // P0 also steals elk permanently (T3), then P2 casts Threaten on elk (T4 > T3).
    ASSERT_EQ(castAt(players[0], "Test Steal", elk), Response::RespOk);
    ASSERT_EQ(castAt(players[2], "Test Threaten", elk), Response::RespOk);
    EXPECT_EQ(controllerOf(elk), 2);

    // P0 concedes:
    // - bear's Threaten (P0) ends, so P2's still-attached Mind Aura wins Layer 2 and takes bear to P2.
    // - P0's ControlEffect on elk ends too, while P2's Threaten still holds elk on P2.
    ASSERT_EQ(concede(players[0]), Response::RespOk);
    EXPECT_EQ(controllerOf(bear), 2);
    EXPECT_EQ(aura->getParentCard(), bear);
    EXPECT_EQ(controllerOf(elk), 2);

    // Turn ends: P2's Threaten expires -> elk returns straight to P1 (defaultControllerId), NOT P0.
    game->setActivePlayer(2);
    EXPECT_EQ(controllerOf(elk), 1);
    EXPECT_EQ(controllerOf(bear), 2);
}

TEST_F(PlayerLeaveControlTest, ManualDragToLeavingPlayerReturnsToDefaultController)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear");
    ASSERT_EQ(bear->getDefaultControllerId(), 1);

    // P1 manually drags bear to P0's table (ManualOverride for P0).
    ASSERT_EQ(moveCmd(players[1], bear, players[0], ZoneNames::TABLE), Response::RespOk);
    EXPECT_EQ(controllerOf(bear), 0);

    ASSERT_EQ(concede(players[0]), Response::RespOk);
    EXPECT_EQ(controllerOf(bear), 1);
    EXPECT_TRUE(game->getControlEffects().isEmpty());
}

TEST_F(PlayerLeaveControlTest, ReanimatedPermanentControlledByLeavingPlayerIsExiledNotReturnedToTable)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::GRAVE);

    // P0 reanimates P1's bear onto P0's battlefield -> Owner: B, defaultControllerId = 0.
    ASSERT_EQ(castAt(players[0], "Test Reanimate", bear), Response::RespOk);
    EXPECT_EQ(controllerOf(bear), 0);
    EXPECT_EQ(bear->getDefaultControllerId(), 0);

    // P0 concedes: CR 800.4a exiles bear (owned by P1) to P1's exile, NOT P1's table.
    ASSERT_EQ(concede(players[0]), Response::RespOk);
    EXPECT_EQ(countNamed(players[1], ZoneNames::TABLE, "Test Bear"), 0);
    EXPECT_EQ(countNamed(players[1], ZoneNames::EXILE, "Test Bear"), 1);
    EXPECT_EQ(bear->getDefaultControllerId(), -1);
}

TEST_F(PlayerLeaveControlTest, ReanimatedPermanentStolenByThirdPlayerExilesWhenControlEffectEnds)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::GRAVE);
    Server_Card *elk = put(players[2], "Test Elk", ZoneNames::GRAVE);

    // P0 reanimates P1's bear and P2's elk (defaultControllerId = 0 for both).
    ASSERT_EQ(castAt(players[0], "Test Reanimate", bear), Response::RespOk);
    ASSERT_EQ(castAt(players[0], "Test Reanimate", elk), Response::RespOk);

    // Make P1 active so P0 conceding does not end the turn and expire Threaten immediately.
    game->setActivePlayer(1);

    // P2 steals bear with Test Mind Aura and steals P2's own elk with Test Threaten.
    Server_Card *aura = put(players[2], "Test Mind Aura");
    ASSERT_EQ(attachCmd(players[2], aura, bear), Response::RespOk);
    ASSERT_EQ(castAt(players[2], "Test Threaten", elk), Response::RespOk);
    EXPECT_EQ(controllerOf(bear), 2);
    EXPECT_EQ(controllerOf(elk), 2);

    // P0 concedes: P2's control effects still hold both permanents on P2's battlefield.
    ASSERT_EQ(concede(players[0]), Response::RespOk);
    EXPECT_EQ(controllerOf(bear), 2);
    EXPECT_EQ(controllerOf(elk), 2);

    // 1) Aura leaves: no ControlEffect left on bear, defaultControllerId (0) is gone -> CR 800.4c exiles to P1.
    ASSERT_EQ(moveCmd(players[2], aura, players[2], ZoneNames::GRAVE), Response::RespOk);
    EXPECT_EQ(countNamed(players[2], ZoneNames::TABLE, "Test Bear"), 0);
    EXPECT_EQ(countNamed(players[1], ZoneNames::TABLE, "Test Bear"), 0);
    EXPECT_EQ(countNamed(players[1], ZoneNames::EXILE, "Test Bear"), 1);

    // 2) Turn ends -> Threaten expires on elk, defaultControllerId (0) is gone -> CR 800.4c exiles to P2.
    game->setActivePlayer(2);
    EXPECT_EQ(countNamed(players[2], ZoneNames::TABLE, "Test Elk"), 0);
    EXPECT_EQ(countNamed(players[2], ZoneNames::EXILE, "Test Elk"), 1);
}

TEST_F(PlayerLeaveControlTest, LeavingPlayerAuraDetachesAndLayer7UpdatesInSamePass)
{
    startGame();
    put(players[0], "Test Lord");
    put(players[1], "Test Lord");
    Server_Card *bear = put(players[1], "Test Bear");
    Server_Card *elk = put(players[1], "Test Elk");

    // P0 steals bear with Test Mind Aura (on P0's table, 4/4 from P0's Lord).
    Server_Card *aura = put(players[0], "Test Mind Aura");
    ASSERT_EQ(attachCmd(players[0], aura, bear), Response::RespOk);
    EXPECT_EQ(controllerOf(bear), 0);
    EXPECT_EQ(bear->getPT(), QStringLiteral("4/4"));

    // P0 also steals elk via Test Steal while P0 has Lord.
    ASSERT_EQ(castAt(players[0], "Test Steal", elk), Response::RespOk);
    EXPECT_EQ(elk->getPT(), QStringLiteral("5/5"));

    // P0 concedes directly (like game_end_handler.cpp): aura detaches cleanly and both return to P1 with P1's Lord.
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdConcede(Command_Concede(), rc, ges), Response::RespOk);
    EXPECT_EQ(controllerOf(bear), 1);
    EXPECT_EQ(controllerOf(elk), 1);
    EXPECT_TRUE(bear->getAttachedCards().isEmpty());
    EXPECT_EQ(bear->getPT(), QStringLiteral("4/4"));
    EXPECT_EQ(elk->getPT(), QStringLiteral("5/5"));
}

TEST_F(PlayerLeaveControlTest, BorrowedSpellOnLeavingPlayersStackIsExiled)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::EXILE);
    {
        const Server_AbstractPlayer::CrossOwnerMoves cross(players[0]);
        CardToMove move;
        move.set_card_id(bear->getId());
        GameEventStorage ges;
        ASSERT_EQ(players[0]->moveCard(ges, zone(players[1], ZoneNames::EXILE), {&move},
                                       zone(players[0], ZoneNames::STACK), 0, 0),
                  Response::RespOk);
    }
    EXPECT_EQ(countNamed(players[0], ZoneNames::STACK, "Test Bear"), 1);

    ASSERT_EQ(concede(players[0]), Response::RespOk);
    EXPECT_EQ(countNamed(players[1], ZoneNames::EXILE, "Test Bear"), 1);
}

TEST_F(PlayerLeaveControlTest, AutomationOffKeepsStockReturnCardsFromPlayer)
{
    startGame(false, false);
    Server_Card *bearFromGrave = put(players[1], "Test Bear", ZoneNames::GRAVE);
    Server_Card *elkOwnedByA = put(players[0], "Test Elk");

    // Move bearFromGrave onto P0's table and elkOwnedByA onto P1's table with automation off.
    ASSERT_EQ(moveCmd(players[1], bearFromGrave, players[0], ZoneNames::TABLE), Response::RespOk);
    ASSERT_EQ(moveCmd(players[0], elkOwnedByA, players[1], ZoneNames::TABLE), Response::RespOk);

    ASSERT_EQ(concede(players[0]), Response::RespOk);
    // Stock returnCardsFromPlayer moves Owner: B cards back to B's table (even if from grave) and leaves P1's table
    // untouched for P0's cards.
    EXPECT_EQ(countNamed(players[1], ZoneNames::TABLE, "Test Bear"), 1);
    EXPECT_EQ(countNamed(players[1], ZoneNames::EXILE, "Test Bear"), 0);
    EXPECT_EQ(countNamed(players[1], ZoneNames::TABLE, "Test Elk"), 1);
}

} // namespace
