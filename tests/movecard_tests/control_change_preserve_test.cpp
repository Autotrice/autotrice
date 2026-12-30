/** @file control_change_preserve_test.cpp
 *  @brief S5-2: Non-zone-move control change (preserve buffs, arrows, attachments).
 *         Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_card_effects.h"
#include "game/server_cardzone.h"
#include "game/server_combat.h"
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
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_attach_card.pb.h>
#include <libcockatrice/protocol/pb/event_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/event_delete_arrow.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_move_card.pb.h>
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
    {"blade", "Name:Test Blade\nManaCost:2\nTypes:Artifact Equipment\nK:Equip:1\n"},
    {"mindaura", "Name:Test Mind Aura\nManaCost:3 U\nTypes:Enchantment Aura\nK:Enchant:Creature\n"
                 "S:Mode$ Continuous | AffectedDefined$ Enchanted | GainControl$ You\n"},
    {"growth", "Name:Test Giant Growth\nManaCost:G\nTypes:Instant\n"
               "A:SP$ Pump | ValidTgts$ Creature | NumAtt$ +3 | NumDef$ +3\n"},
    {"bolt", "Name:Test Bolt\nManaCost:R\nTypes:Instant\n"
             "A:SP$ DealDamage | ValidTgts$ Creature | NumDmg$ 2\n"},
    {"shatter", "Name:Test Shatter\nManaCost:1 R\nTypes:Instant\n"
                "A:SP$ Destroy | ValidTgts$ Artifact\n"},
    {"steal", "Name:Test Steal\nManaCost:3 U\nTypes:Sorcery\nA:SP$ GainControl | ValidTgts$ Creature\n"},
    {"borrowart", "Name:Test Borrow Artifact\nManaCost:3 U\nTypes:Sorcery\n"
                  "A:SP$ GainControl | ValidTgts$ Artifact | LoseControl$ EOT\n"},
    {"swap", "Name:Test Swap\nManaCost:3 U\nTypes:Sorcery\n"
             "A:SP$ ExchangeControl | ValidTgts$ Creature | TargetMin$ 2 | TargetMax$ 2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Bear", "Test Blade", "Test Mind Aura", "Test Giant Growth", "Test Bolt",
                             "Test Shatter", "Test Steal", "Test Borrow Artifact", "Test Swap"}) {
        for (int i = 0; i < 4; ++i) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 16; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class ControlChangePreserveTest : public ::testing::Test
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

    static Server_Card *
    put(Server_Player *player, const QString &name, const char *to = ZoneNames::TABLE, int x = 0, int y = 0)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() == name) {
                    const QList<Server_Card *> before = zone(player, to)->getCards();
                    CardToMove move;
                    move.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? i : cards[i]->getId());
                    GameEventStorage ges;
                    EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, to), x, y),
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
        const Response::ResponseCode code = player->cmdResolveCard(cmd, rc, ges);
        if (code == Response::RespOk) {
            player->getGame()->recomputeStatics(ges);
        }
        return code;
    }

    static Response::ResponseCode undoResolve(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        const Response::ResponseCode code = player->cmdUndoResolve(cmd, rc, ges);
        if (code == Response::RespOk) {
            player->getGame()->recomputeStatics(ges);
        }
        return code;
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

    static Response::ResponseCode
    attach(Server_Player *player, const Server_Card *child, const Server_Card *host, GameEventStorage &ges)
    {
        Command_AttachCard cmd;
        cmd.set_start_zone(ZoneNames::TABLE);
        cmd.set_card_id(child->getId());
        cmd.set_target_player_id(host->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(ZoneNames::TABLE);
        cmd.set_target_card_id(host->getId());
        ResponseContainer rc(0);
        return player->cmdAttachCard(cmd, rc, ges);
    }

    static Response::ResponseCode moveCmd(Server_Player *actor,
                                          Server_Card *card,
                                          Server_Player *toPlayer,
                                          const char *toZone,
                                          int x,
                                          int y,
                                          GameEventStorage &ges)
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
        return actor->processGameCommand(command, rc, ges);
    }

    static QList<QString> eventSequence(const GameEventStorage &ges)
    {
        QList<QString> out;
        for (const GameEventStorageItem *item : ges.getGameEventList()) {
            const GameEvent &ev = item->getGameEvent();
            if (ev.HasExtension(Event_DeleteArrow::ext)) {
                out.append(QStringLiteral("DeleteArrow"));
            } else if (ev.HasExtension(Event_MoveCard::ext)) {
                out.append(QStringLiteral("MoveCard"));
            } else if (ev.HasExtension(Event_CreateArrow::ext)) {
                out.append(QStringLiteral("CreateArrow"));
            } else if (ev.HasExtension(Event_AttachCard::ext)) {
                out.append(QStringLiteral("AttachCard"));
            }
        }
        return out;
    }
};

TEST_F(ControlChangePreserveTest, ControlMagicStealsWhenSlotZeroIsOccupiedAndPreservesArrowsAndBuffs)
{
    startGame();
    Server_Card *ownBear = put(players[0], "Test Bear");
    ASSERT_EQ(ownBear->getX(), 0);
    ASSERT_EQ(ownBear->getY(), 0);
    Server_Card *oppBear = put(players[1], "Test Bear");
    oppBear->setSummoningSick(false);
    const int zcBefore = oppBear->getZoneChanges();

    // Another player targets oppBear with Giant Growth on the stack.
    Server_Card *growth = put(players[2], "Test Giant Growth", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[2], growth, oppBear), Response::RespOk);

    // Player 0 attaches Test Mind Aura (Control Magic) while player 0's x=0 slot is occupied.
    Server_Card *aura = put(players[0], "Test Mind Aura");
    GameEventStorage ges;
    ASSERT_EQ(attach(players[0], aura, oppBear, ges), Response::RespOk);
    game->recomputeStatics(ges);

    EXPECT_EQ(oppBear->getZone(), zone(players[0], ZoneNames::TABLE));
    EXPECT_NE(oppBear->getX(), 0) << "must land in a free column, not collide with ownBear at x=0";
    EXPECT_EQ(aura->getParentCard(), oppBear);
    EXPECT_EQ(oppBear->getZoneChanges(), zcBefore);
    EXPECT_TRUE(oppBear->getSummoningSick());
    EXPECT_TRUE(oppBear->getAnnotation().contains(QStringLiteral("Owner: B")));

    // Arrow from Giant Growth survived the control change.
    EXPECT_EQ(growth->getVanishedTargets(), 0);
    ASSERT_EQ(players[2]->getArrows().size(), 1);
    EXPECT_EQ(players[2]->getArrows().first()->getTargetItem(), oppBear);

    const QList<QString> seq = eventSequence(ges);
    const int delIdx = seq.indexOf(QStringLiteral("DeleteArrow"));
    const int moveIdx = seq.indexOf(QStringLiteral("MoveCard"));
    const int createIdx = seq.indexOf(QStringLiteral("CreateArrow"));
    ASSERT_GE(delIdx, 0);
    ASSERT_GT(moveIdx, delIdx);
    ASSERT_GT(createIdx, moveIdx);

    // Giant Growth resolves onto the stolen creature, and the pump survives when the aura leaves.
    GameEventStorage growthGes;
    ASSERT_EQ(resolve(players[2], growth, growthGes), Response::RespOk);
    EXPECT_EQ(oppBear->getPT(), QStringLiteral("5/5"));

    GameEventStorage unattachGes;
    ASSERT_EQ(moveCmd(players[0], aura, players[0], ZoneNames::GRAVE, 0, 0, unattachGes), Response::RespOk);
    EXPECT_EQ(oppBear->getZone(), zone(players[1], ZoneNames::TABLE));
    EXPECT_EQ(oppBear->getPT(), QStringLiteral("5/5"));
}

TEST_F(ControlChangePreserveTest, GainControlPreservesBuffsArrowsCombatExitRingBearerAndSummoningSick)
{
    startGame();
    Server_Card *oppBear = put(players[1], "Test Bear");
    oppBear->setSummoningSick(false);
    oppBear->setRingBearer(true);
    const int zcBefore = oppBear->getZoneChanges();

    // Put oppBear into active combat as an attacker.
    CombatAttack atk;
    atk.attackerPlayerId = 1;
    atk.attackerCardId = oppBear->getId();
    atk.defenderPlayerId = 0;
    game->getCombat().setAttack(atk);
    ASSERT_TRUE(game->getCombat().isActive());

    // Pump oppBear with Giant Growth (+3/+3) and point a Bolt on the stack at it.
    Server_Card *growth = put(players[1], "Test Giant Growth", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[1], growth, oppBear), Response::RespOk);
    GameEventStorage growthGes;
    ASSERT_EQ(resolve(players[1], growth, growthGes), Response::RespOk);
    ASSERT_EQ(oppBear->getPT(), QStringLiteral("5/5"));

    Server_Card *bolt = put(players[2], "Test Bolt", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[2], bolt, oppBear), Response::RespOk);

    // Outgoing pointer arrow from oppBear to another bear must also survive.
    Server_Card *thirdBear = put(players[2], "Test Bear");
    ASSERT_EQ(arrow(players[1], oppBear, thirdBear), Response::RespOk);

    // Player 0 casts Test Steal targeting oppBear.
    Server_Card *steal = put(players[0], "Test Steal", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], steal, oppBear), Response::RespOk);
    GameEventStorage stealGes;
    ASSERT_EQ(resolve(players[0], steal, stealGes), Response::RespOk);

    EXPECT_EQ(oppBear->getZone(), zone(players[0], ZoneNames::TABLE));
    EXPECT_EQ(oppBear->getZoneChanges(), zcBefore);
    EXPECT_EQ(oppBear->getPT(), QStringLiteral("5/5"));
    EXPECT_FALSE(oppBear->isRingBearer());
    EXPECT_TRUE(oppBear->getSummoningSick());
    EXPECT_TRUE(game->getCombat().getAttacks().isEmpty());
    EXPECT_TRUE(oppBear->getAnnotation().contains(QStringLiteral("Owner: B")));

    // Both the incoming Bolt arrow and outgoing pointer arrow survived.
    EXPECT_EQ(bolt->getVanishedTargets(), 0);
    ASSERT_EQ(players[2]->getArrows().size(), 1);
    EXPECT_EQ(players[2]->getArrows().first()->getTargetItem(), oppBear);
    ASSERT_EQ(players[1]->getArrows().size(), 1);
    EXPECT_EQ(players[1]->getArrows().first()->getStartCard(), oppBear);

    const QList<QString> seq = eventSequence(stealGes);
    const int delIdx = seq.indexOf(QStringLiteral("DeleteArrow"));
    const int moveIdx = seq.indexOf(QStringLiteral("MoveCard"));
    const int createIdx = seq.indexOf(QStringLiteral("CreateArrow"));
    ASSERT_GE(delIdx, 0);
    ASSERT_GT(moveIdx, delIdx);
    ASSERT_GT(createIdx, moveIdx);

    // Bolt still resolves against oppBear instead of fizzling.
    GameEventStorage boltGes;
    ASSERT_EQ(resolve(players[2], bolt, boltGes), Response::RespOk);
    EXPECT_EQ(oppBear->getDamage(), 2);
}

TEST_F(ControlChangePreserveTest, GainControlOnAttachedCardPreservesArrowAndEmitsAttachEvent)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear");
    Server_Card *blade = put(players[1], "Test Blade");
    GameEventStorage attachGes;
    ASSERT_EQ(attach(players[1], blade, bear, attachGes), Response::RespOk);
    ASSERT_EQ(blade->getParentCard(), bear);

    // Player 2 casts Test Shatter targeting the equipped Test Blade.
    Server_Card *shatter = put(players[2], "Test Shatter", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[2], shatter, blade), Response::RespOk);

    // Player 0 temporarily steals Test Blade until EOT.
    Server_Card *borrow = put(players[0], "Test Borrow Artifact", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], borrow, blade), Response::RespOk);
    GameEventStorage borrowGes;
    ASSERT_EQ(resolve(players[0], borrow, borrowGes), Response::RespOk);

    EXPECT_EQ(blade->getZone(), zone(players[0], ZoneNames::TABLE));
    EXPECT_EQ(blade->getParentCard(), bear);
    EXPECT_EQ(blade->getX(), -1);
    EXPECT_EQ(shatter->getVanishedTargets(), 0);
    ASSERT_EQ(players[2]->getArrows().size(), 1);
    EXPECT_EQ(players[2]->getArrows().first()->getTargetItem(), blade);

    const QList<QString> seq = eventSequence(borrowGes);
    const int delIdx = seq.indexOf(QStringLiteral("DeleteArrow"));
    const int moveIdx = seq.indexOf(QStringLiteral("MoveCard"));
    const int createIdx = seq.indexOf(QStringLiteral("CreateArrow"));
    const int attachIdx = seq.indexOf(QStringLiteral("AttachCard"));
    ASSERT_GE(delIdx, 0);
    ASSERT_GT(moveIdx, delIdx);
    ASSERT_GT(createIdx, moveIdx);
    ASSERT_GT(attachIdx, moveIdx);

    // When gain control returns Test Blade, it stays attached and still targeted.
    effecthandlers::returnGainedControl(*game);
    EXPECT_EQ(blade->getZone(), zone(players[1], ZoneNames::TABLE));
    EXPECT_EQ(blade->getParentCard(), bear);
    EXPECT_EQ(shatter->getVanishedTargets(), 0);
    ASSERT_EQ(players[2]->getArrows().size(), 1);

    GameEventStorage shatterGes;
    ASSERT_EQ(resolve(players[2], shatter, shatterGes), Response::RespOk);
    EXPECT_EQ(blade->getZone(), zone(players[1], ZoneNames::GRAVE));
}

TEST_F(ControlChangePreserveTest, GainControlAndExchangeUndoRestoreTableSlotsAndSpellArrows)
{
    startGame();
    Server_Card *bearA = put(players[0], "Test Bear", ZoneNames::TABLE, 3, 0);
    Server_Card *bearB = put(players[1], "Test Bear", ZoneNames::TABLE, 3, 0);
    ASSERT_EQ(bearA->getX(), 3);
    ASSERT_EQ(bearB->getX(), 3);

    // GainControl undo restores both table slot (x=3) and spell arrow.
    Server_Card *steal = put(players[0], "Test Steal", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], steal, bearB), Response::RespOk);
    GameEventStorage stealGes;
    ASSERT_EQ(resolve(players[0], steal, stealGes), Response::RespOk);
    ASSERT_EQ(bearB->getZone(), zone(players[0], ZoneNames::TABLE));

    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(bearB->getZone(), zone(players[1], ZoneNames::TABLE));
    EXPECT_EQ(bearB->getX(), 3);
    EXPECT_EQ(bearB->getY(), 0);
    ASSERT_EQ(players[0]->getArrows().size(), 1);
    EXPECT_EQ(players[0]->getArrows().first()->getStartCard(), steal);
    EXPECT_EQ(players[0]->getArrows().first()->getTargetItem(), bearB);

    // Clean up steal from stack, then test ExchangeControl undo.
    GameEventStorage clearGes;
    ASSERT_EQ(moveCmd(players[0], steal, players[0], ZoneNames::GRAVE, 0, 0, clearGes), Response::RespOk);

    Server_Card *swap = put(players[0], "Test Swap", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], swap, bearA), Response::RespOk);
    ASSERT_EQ(arrow(players[0], swap, bearB), Response::RespOk);
    GameEventStorage swapGes;
    ASSERT_EQ(resolve(players[0], swap, swapGes), Response::RespOk);
    ASSERT_EQ(bearA->getZone(), zone(players[1], ZoneNames::TABLE));
    ASSERT_EQ(bearB->getZone(), zone(players[0], ZoneNames::TABLE));

    GameEventStorage swapUndoGes;
    ASSERT_EQ(undoResolve(players[0], swapUndoGes), Response::RespOk);
    EXPECT_EQ(bearA->getZone(), zone(players[0], ZoneNames::TABLE));
    EXPECT_EQ(bearB->getZone(), zone(players[1], ZoneNames::TABLE));
    EXPECT_EQ(bearA->getX(), 3);
    EXPECT_EQ(bearB->getX(), 3);
    ASSERT_EQ(players[0]->getArrows().size(), 2);
}

TEST_F(ControlChangePreserveTest, ManualTableToTableMovePreservesBuffsArrowsAndAttachments)
{
    startGame();
    Server_Card *ownBear = put(players[0], "Test Bear");
    ASSERT_EQ(ownBear->getX(), 0);

    Server_Card *oppBear = put(players[1], "Test Bear");
    oppBear->setSummoningSick(false);
    Server_Card *blade = put(players[1], "Test Blade");
    GameEventStorage attachGes;
    ASSERT_EQ(attach(players[1], blade, oppBear, attachGes), Response::RespOk);

    // Pump oppBear (+3/+3) and point a Bolt arrow at it.
    Server_Card *growth = put(players[1], "Test Giant Growth", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[1], growth, oppBear), Response::RespOk);
    GameEventStorage growthGes;
    ASSERT_EQ(resolve(players[1], growth, growthGes), Response::RespOk);
    ASSERT_EQ(oppBear->getPT(), QStringLiteral("5/5"));

    Server_Card *bolt = put(players[2], "Test Bolt", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[2], bolt, oppBear), Response::RespOk);

    const int zcBefore = oppBear->getZoneChanges();

    // Manual drag of host oppBear from TABLE_1 to TABLE_0 targeting x=0 (which is occupied by ownBear).
    GameEventStorage moveGes;
    ASSERT_EQ(moveCmd(players[1], oppBear, players[0], ZoneNames::TABLE, 0, 0, moveGes), Response::RespOk);
    EXPECT_EQ(oppBear->getZone(), zone(players[0], ZoneNames::TABLE));
    EXPECT_NE(oppBear->getX(), 0) << "host with attachment must not stack onto occupied x=0";
    EXPECT_EQ(blade->getParentCard(), oppBear);
    EXPECT_EQ(oppBear->getPT(), QStringLiteral("5/5"));
    EXPECT_EQ(oppBear->getZoneChanges(), zcBefore);
    EXPECT_TRUE(oppBear->getSummoningSick());
    EXPECT_EQ(bolt->getVanishedTargets(), 0);
    ASSERT_EQ(players[2]->getArrows().size(), 1);
    EXPECT_EQ(players[2]->getArrows().first()->getTargetItem(), oppBear);

    // Manual drag of attached card (blade) from TABLE_1 to TABLE_0 preserves attachment and emits AttachCard.
    GameEventStorage bladeGes;
    ASSERT_EQ(moveCmd(players[1], blade, players[0], ZoneNames::TABLE, 0, 0, bladeGes), Response::RespOk);
    EXPECT_EQ(blade->getZone(), zone(players[0], ZoneNames::TABLE));
    EXPECT_EQ(blade->getParentCard(), oppBear);
    EXPECT_EQ(blade->getX(), -1);
    EXPECT_TRUE(eventSequence(bladeGes).contains(QStringLiteral("AttachCard")));

    // Same-table attachment rules remain enforced: moving an attached card on its own table is still refused.
    GameEventStorage sameTableGes;
    EXPECT_EQ(moveCmd(players[0], blade, players[0], ZoneNames::TABLE, 3, 1, sameTableGes), Response::RespContextError);
}

TEST_F(ControlChangePreserveTest, EotBuffsFollowControlChangeWithoutDepartedTriggerBuffsAndUndoWorks)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear");

    // Apply a non-perpetual Pump (+3/+3) via Giant Growth.
    Server_Card *growth = put(players[1], "Test Giant Growth", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[1], growth, bear), Response::RespOk);
    GameEventStorage growthGes;
    ASSERT_EQ(resolve(players[1], growth, growthGes), Response::RespOk);
    ASSERT_EQ(bear->getPT(), QStringLiteral("5/5"));

    // Also attach a non-perpetual granted-trigger EOT buff to verify neither path records departedTriggerBuffs.
    EndOfTurnBuff trigBuff;
    trigBuff.targetPlayerId = players[1]->getPlayerId();
    trigBuff.targetCardId = bear->getId();
    trigBuff.addTriggers = {QStringLiteral("TrigDie")};
    trigBuff.sourceName = QStringLiteral("Test Bear");
    game->addEotBuffs({trigBuff});

    // 1. Control change via serverrules::changeController (Control Magic static).
    Server_Card *aura = put(players[0], "Test Mind Aura");
    GameEventStorage attachGes;
    ASSERT_EQ(attach(players[0], aura, bear, attachGes), Response::RespOk);
    game->recomputeStatics(attachGes);
    ASSERT_EQ(bear->getZone(), zone(players[0], ZoneNames::TABLE));
    EXPECT_EQ(bear->getPT(), QStringLiteral("5/5"));
    EXPECT_TRUE(game->getDepartedTriggerBuffs().isEmpty());

    bool sawGrowthBuffOnP0 = false;
    bool sawTrigBuffOnP0 = false;
    for (const EndOfTurnBuff &buff : game->getEotBuffs()) {
        if (buff.targetPlayerId == players[0]->getPlayerId() && buff.targetCardId == bear->getId()) {
            if (buff.addPower == 3 && buff.addToughness == 3) {
                sawGrowthBuffOnP0 = true;
            }
            if (buff.addTriggers == QStringList{QStringLiteral("TrigDie")}) {
                sawTrigBuffOnP0 = true;
            }
        }
    }
    EXPECT_TRUE(sawGrowthBuffOnP0);
    EXPECT_TRUE(sawTrigBuffOnP0);

    // 2. Aura leaves -> returns bear to player 1, still keeping both EOT buffs and no departedTriggerBuffs.
    GameEventStorage unattachGes;
    ASSERT_EQ(moveCmd(players[0], aura, players[0], ZoneNames::GRAVE, 0, 0, unattachGes), Response::RespOk);
    ASSERT_EQ(bear->getZone(), zone(players[1], ZoneNames::TABLE));
    EXPECT_EQ(bear->getPT(), QStringLiteral("5/5"));
    EXPECT_TRUE(game->getDepartedTriggerBuffs().isEmpty());

    // 3. Manual TABLE -> TABLE move via processMoveCard to player 2.
    GameEventStorage moveGes;
    ASSERT_EQ(moveCmd(players[1], bear, players[2], ZoneNames::TABLE, 0, 0, moveGes), Response::RespOk);
    ASSERT_EQ(bear->getZone(), zone(players[2], ZoneNames::TABLE));
    EXPECT_EQ(bear->getPT(), QStringLiteral("5/5"));
    EXPECT_TRUE(game->getDepartedTriggerBuffs().isEmpty());

    bool sawGrowthBuffOnP2 = false;
    bool sawTrigBuffOnP2 = false;
    for (const EndOfTurnBuff &buff : game->getEotBuffs()) {
        if (buff.targetPlayerId == players[2]->getPlayerId() && buff.targetCardId == bear->getId()) {
            if (buff.addPower == 3 && buff.addToughness == 3) {
                sawGrowthBuffOnP2 = true;
            }
            if (buff.addTriggers == QStringList{QStringLiteral("TrigDie")}) {
                sawTrigBuffOnP2 = true;
            }
        }
    }
    EXPECT_TRUE(sawGrowthBuffOnP2);
    EXPECT_TRUE(sawTrigBuffOnP2);

    // 4. Since #2131 every command is its own undo entry, so the hand moves are taken back, newest first, before
    // Giant Growth can be: player 1's move to player 2, then player 0's aura move, which hands the bear back to the
    // aura's controller. Undoing Giant Growth then still removes the EOT buff that followed the control change.
    GameEventStorage undoMoveGes;
    ASSERT_EQ(undoResolve(players[1], undoMoveGes), Response::RespOk);
    EXPECT_EQ(bear->getZone(), zone(players[1], ZoneNames::TABLE));
    EXPECT_EQ(bear->getPT(), QStringLiteral("5/5"));
    GameEventStorage undoAuraGes;
    ASSERT_EQ(undoResolve(players[0], undoAuraGes), Response::RespOk);
    EXPECT_EQ(bear->getPT(), QStringLiteral("5/5"));
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[1], undoGes), Response::RespOk);
    EXPECT_EQ(bear->getPT(), QStringLiteral("2/2"));
}

// G14: undo finds the stolen permanent by object, not by the table slot it was put in. Since #2131 the hand move is
// its own undo entry and is taken back first, so by the time the steal is undone the bear is back in its slot: through
// commands, a card that "changed hands again" can no longer reach the steal's undo, and this now checks only the
// ordinary newest-first order. The by-object lookup is no longer exercised here.
TEST_F(ControlChangePreserveTest, UndoFindsTheStolenCardAfterItChangedHandsAgain)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear");
    Server_Card *steal = put(players[0], "Test Steal", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], steal, bear), Response::RespOk);
    GameEventStorage stealGes;
    ASSERT_EQ(resolve(players[0], steal, stealGes), Response::RespOk);
    ASSERT_EQ(bear->getZone(), zone(players[0], ZoneNames::TABLE));

    // The thief hands it on by hand: it now stands on a third table under another id.
    GameEventStorage moveGes;
    ASSERT_EQ(moveCmd(players[0], bear, players[2], ZoneNames::TABLE, 0, 0, moveGes), Response::RespOk);
    ASSERT_EQ(bear->getZone(), zone(players[2], ZoneNames::TABLE));

    GameEventStorage undoMoveGes;
    ASSERT_EQ(undoResolve(players[0], undoMoveGes), Response::RespOk);
    EXPECT_EQ(bear->getZone(), zone(players[0], ZoneNames::TABLE));
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    // The control effect is gone: the bear is back with its owner, and the spell is back on the stack.
    EXPECT_EQ(bear->getZone(), zone(players[1], ZoneNames::TABLE));
    EXPECT_EQ(steal->getZone(), zone(players[0], ZoneNames::STACK));
}

TEST_F(ControlChangePreserveTest, ManualTableToTableMoveBackGivesOldIdAndDropsOwnerNote)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear");
    bear->setAnnotation(QStringLiteral("my note"));
    const int originalId = bear->getId();
    GameEventStorage there;
    ASSERT_EQ(moveCmd(players[1], bear, players[0], ZoneNames::TABLE, 0, 0, there), Response::RespOk);
    ASSERT_EQ(bear->getZone(), zone(players[0], ZoneNames::TABLE));
    ASSERT_EQ(bear->getAnnotation(), QStringLiteral("Owner: B\n\nmy note"));
    GameEventStorage back;
    ASSERT_EQ(moveCmd(players[0], bear, players[1], ZoneNames::TABLE, 0, 0, back), Response::RespOk);
    ASSERT_EQ(bear->getZone(), zone(players[1], ZoneNames::TABLE));
    EXPECT_EQ(bear->getId(), originalId);
    EXPECT_EQ(bear->getAnnotation(), QStringLiteral("my note"));
}

TEST_F(ControlChangePreserveTest, TableToTableMoveOnTheNewControllersBoardKeepsTheOldIdForTheReturn)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear");
    const int originalId = bear->getId();
    GameEventStorage there;
    ASSERT_EQ(moveCmd(players[1], bear, players[0], ZoneNames::TABLE, 0, 0, there), Response::RespOk);
    ASSERT_EQ(bear->getZone(), zone(players[0], ZoneNames::TABLE));
    // A drag to another spot on the new controller's board is not a zone change: the id to return with must stay.
    GameEventStorage around;
    ASSERT_EQ(moveCmd(players[0], bear, players[0], ZoneNames::TABLE, 2, 2, around), Response::RespOk);
    ASSERT_EQ(bear->getZone(), zone(players[0], ZoneNames::TABLE));
    GameEventStorage back;
    ASSERT_EQ(moveCmd(players[0], bear, players[1], ZoneNames::TABLE, 0, 0, back), Response::RespOk);
    ASSERT_EQ(bear->getZone(), zone(players[1], ZoneNames::TABLE));
    EXPECT_EQ(bear->getId(), originalId);
}

} // namespace
