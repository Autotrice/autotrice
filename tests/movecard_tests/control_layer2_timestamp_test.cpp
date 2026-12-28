/** @file control_layer2_timestamp_test.cpp
 *  @brief S5-3: Unified Layer 2 ControlEffect stack ordered by timestamps.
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
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_create_token.pb.h>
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
    {"steal", "Name:Test Steal\nManaCost:3 U\nTypes:Sorcery\nA:SP$ GainControl | ValidTgts$ Creature\n"},
    {"steal_perm", "Name:Test Steal Perm\nManaCost:3 U\nTypes:Sorcery\nA:SP$ GainControl | ValidTgts$ Permanent\n"},
    {"unsummon", "Name:Test Unsummon\nManaCost:U\nTypes:Instant\n"
                 "A:SP$ ChangeZone | ValidTgts$ Creature | Origin$ Battlefield | Destination$ Hand\n"},
    {"borrow", "Name:Test Borrow\nManaCost:3 U\nTypes:Sorcery\n"
               "A:SP$ GainControl | ValidTgts$ Creature | LoseControl$ EOT\n"},
    {"threaten", "Name:Test Threaten\nManaCost:2 R\nTypes:Sorcery\n"
                 "A:SP$ GainControl | ValidTgts$ Creature | LoseControl$ EOT | Untap$ True | AddKWs$ Haste\n"},
    {"mindaura", "Name:Test Mind Aura\nManaCost:3 U\nTypes:Enchantment Aura\nK:Enchant:Creature\n"
                 "S:Mode$ Continuous | AffectedDefined$ Enchanted | GainControl$ You\n"},
    {"aladdin", "Name:Test Aladdin\nManaCost:2 R R\nTypes:Creature Human\nPT:1/1\n"
                "A:AB$ GainControl | Cost$ T | ValidTgts$ Creature | LoseControl$ LeavesPlay,LoseControl\n"},
    {"aladdin_perm", "Name:Test Aladdin Perm\nManaCost:2 R R\nTypes:Creature Human\nPT:1/1\n"
                     "A:AB$ GainControl | Cost$ T | ValidTgts$ Permanent | LoseControl$ LeavesPlay,LoseControl\n"},
    {"lord", "Name:Test Lord\nManaCost:1 W\nTypes:Enchantment\n"
             "S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddPower$ 2 | AddToughness$ 2\n"},
    {"unsupported_control", "Name:Test Unsupported Control\nManaCost:3 U\nTypes:Sorcery\n"
                            "A:SP$ GainControl | ValidTgts$ Creature | LoseControl$ UntilSourceUnattached\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Test Bear", "Test Steal", "Test Steal Perm", "Test Borrow", "Test Threaten", "Test Mind Aura",
          "Test Aladdin", "Test Aladdin Perm", "Test Lord", "Test Unsupported Control", "Test Unsummon"}) {
        for (int i = 0; i < 3; ++i) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class ControlLayer2TimestampTest : public ::testing::Test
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

    static Response::ResponseCode undoCmd(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_UndoResolve::ext);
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

    static Response::ResponseCode activateAt(Server_Player *caster, Server_Card *source, Server_Card *target)
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(source->getId());
        cmd.set_ability_index(0);
        ResponseContainer rc(0);
        GameEventStorage ges;
        const Response::ResponseCode code = caster->cmdActivateAbility(cmd, rc, ges);
        if (code != Response::RespOk) {
            return code;
        }
        Server_Card *token = caster->getZones().value(ZoneNames::STACK)->getCards().last();
        (void)arrow(caster, token, target);
        return resolveCmd(caster, token);
    }

    static int controllerOf(const Server_Card *card)
    {
        return card && card->getZone() && card->getZone()->getPlayer() ? card->getZone()->getPlayer()->getPlayerId()
                                                                       : -1;
    }
};

TEST_F(ControlLayer2TimestampTest, DefaultControllerIdSetOnEnterPreservedAcrossControlChangeClearedOnLeave)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::HAND);
    EXPECT_EQ(bear->getDefaultControllerId(), -1);

    ASSERT_EQ(moveCmd(players[1], bear, players[1], ZoneNames::TABLE), Response::RespOk);
    EXPECT_EQ(bear->getDefaultControllerId(), 1);

    // Control change via GainControl preserves defaultControllerId.
    ASSERT_EQ(castAt(players[0], "Test Steal", bear), Response::RespOk);
    EXPECT_EQ(controllerOf(bear), 0);
    EXPECT_EQ(bear->getDefaultControllerId(), 1);

    // Leaving TABLE clears defaultControllerId.
    ASSERT_EQ(moveCmd(players[0], bear, players[0], ZoneNames::GRAVE), Response::RespOk);
    EXPECT_EQ(bear->getDefaultControllerId(), -1);

    // Token created directly on TABLE sets defaultControllerId.
    Command_CreateToken tokenCmd;
    tokenCmd.set_zone(ZoneNames::TABLE);
    tokenCmd.set_card_name("Test Token");
    tokenCmd.set_pt("1/1");
    tokenCmd.set_destroy_on_zone_change(true);
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[2]->cmdCreateToken(tokenCmd, rc, ges), Response::RespOk);
    Server_Card *token = zone(players[2], ZoneNames::TABLE)->getCards().last();
    EXPECT_EQ(token->getDefaultControllerId(), 2);
}

TEST_F(ControlLayer2TimestampTest, EotStealThenControlMagicLayersByTimestampAndReturnsCleanly)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear");
    ASSERT_EQ(bear->getDefaultControllerId(), 1);

    // 1. P0 casts Test Borrow (EOT, T1).
    ASSERT_EQ(castAt(players[0], "Test Borrow", bear), Response::RespOk);
    EXPECT_EQ(controllerOf(bear), 0);

    // 2. P2 attaches Test Mind Aura (StaticAura, T2 > T1).
    Server_Card *aura = put(players[2], "Test Mind Aura");
    ASSERT_EQ(attachCmd(players[2], aura, bear), Response::RespOk);
    EXPECT_EQ(controllerOf(bear), 2);

    // 3. Test Mind Aura leaves before EOT: P0's EOT effect is still active (T1), so bear goes to P0, NOT P1.
    ASSERT_EQ(moveCmd(players[2], aura, players[2], ZoneNames::GRAVE), Response::RespOk);
    EXPECT_EQ(controllerOf(bear), 0);

    // 4. Turn ends: P0's EOT effect expires, so bear returns to defaultControllerId (P1).
    game->setActivePlayer(1);
    EXPECT_EQ(controllerOf(bear), 1);
}

TEST_F(ControlLayer2TimestampTest, ControlMagicThenThreatenReturnsToAuraControllerAtEot)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear");
    Server_Card *aura = put(players[0], "Test Mind Aura");
    ASSERT_EQ(attachCmd(players[0], aura, bear), Response::RespOk);
    EXPECT_EQ(controllerOf(bear), 0);

    // P2 casts Test Threaten (EOT, T2 > T1) over Control Magic.
    ASSERT_EQ(castAt(players[2], "Test Threaten", bear), Response::RespOk);
    EXPECT_EQ(controllerOf(bear), 2);
    EXPECT_TRUE(game->eotKeywordsOf(2, bear->getId()).contains("Haste"));

    // Turn ends: Threaten expires, so bear returns to P0 (Control Magic), NOT P1.
    game->setActivePlayer(1);
    EXPECT_EQ(controllerOf(bear), 0);

    // When Control Magic leaves, bear returns to P1.
    ASSERT_EQ(moveCmd(players[0], aura, players[0], ZoneNames::GRAVE), Response::RespOk);
    EXPECT_EQ(controllerOf(bear), 1);
}

TEST_F(ControlLayer2TimestampTest, WhileSourceThenControlMagicThenAuraLeavesRestoresWhileSource)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear");
    Server_Card *aladdin = put(players[0], "Test Aladdin");
    ASSERT_EQ(activateAt(players[0], aladdin, bear), Response::RespOk);
    EXPECT_EQ(controllerOf(bear), 0);

    Server_Card *aura = put(players[2], "Test Mind Aura");
    ASSERT_EQ(attachCmd(players[2], aura, bear), Response::RespOk);
    EXPECT_EQ(controllerOf(bear), 2);

    // Control Magic leaves -> Aladdin's WhileSource effect is still live -> bear returns to P0.
    ASSERT_EQ(moveCmd(players[2], aura, players[2], ZoneNames::GRAVE), Response::RespOk);
    EXPECT_EQ(controllerOf(bear), 0);

    // Aladdin leaves -> no live ControlEffect remains -> bear returns to P1.
    ASSERT_EQ(moveCmd(players[0], aladdin, players[0], ZoneNames::GRAVE), Response::RespOk);
    EXPECT_EQ(controllerOf(bear), 1);
}

TEST_F(ControlLayer2TimestampTest, StealingControlMagicKeepsItsAttachTimestampRelativeToNewerAura)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear");
    Server_Card *auraA = put(players[0], "Test Mind Aura");
    ASSERT_EQ(attachCmd(players[0], auraA, bear), Response::RespOk);
    EXPECT_EQ(controllerOf(bear), 0);

    Server_Card *auraB = put(players[2], "Test Mind Aura");
    ASSERT_EQ(attachCmd(players[2], auraB, bear), Response::RespOk);
    EXPECT_EQ(controllerOf(bear), 2);

    // P1 steals Aura A (permanent GainControl). Aura A keeps its original attach timestamp (< Aura B's),
    // so Aura B still controls the bear until Aura B leaves.
    ASSERT_EQ(castAt(players[1], "Test Steal Perm", auraA), Response::RespOk);
    EXPECT_EQ(controllerOf(auraA), 1);
    EXPECT_EQ(controllerOf(bear), 2);

    // Now Aura B leaves: Aura A (now controlled by P1) wins Layer 2 and gives bear to P1.
    ASSERT_EQ(moveCmd(players[2], auraB, players[2], ZoneNames::GRAVE), Response::RespOk);
    EXPECT_EQ(controllerOf(bear), 1);
}

TEST_F(ControlLayer2TimestampTest, ManualOverrideWinsOverEarlierEffectsAndLosesToLaterEffectsAndUndo)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear");
    Server_Card *aura = put(players[0], "Test Mind Aura");
    ASSERT_EQ(attachCmd(players[0], aura, bear), Response::RespOk);
    EXPECT_EQ(controllerOf(bear), 0);

    // Player manually drags bear back to P1 -> ManualOverride gets T2 > T1.
    ASSERT_EQ(moveCmd(players[0], bear, players[1], ZoneNames::TABLE), Response::RespOk);
    EXPECT_EQ(controllerOf(bear), 1);

    // A later GainControl (T3 > T2) overrides the ManualOverride.
    ASSERT_EQ(castAt(players[2], "Test Steal", bear), Response::RespOk);
    EXPECT_EQ(controllerOf(bear), 2);

    // Undoing P2's GainControl pops T3 and restores T2 (ManualOverride to P1), NOT T1 (Aura to P0).
    ASSERT_EQ(undoCmd(players[2]), Response::RespOk);
    EXPECT_EQ(controllerOf(bear), 1);
}

// The undo of the bounce makes the manual override again, with a new stamp. Undoing the arrow before it leaves that one
// alone, so it must not take the counter back below it: the next control effect is the later one.
TEST_F(ControlLayer2TimestampTest, ControlEffectAfterAnUndoneArrowIsLaterThanAnOverrideAnUndoMadeAgain)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear");
    ASSERT_EQ(moveCmd(players[1], bear, players[0], ZoneNames::TABLE), Response::RespOk);
    ASSERT_EQ(controllerOf(bear), 0);

    Server_Card *spell = put(players[0], "Test Unsummon", ZoneNames::STACK);
    GameCommand aim;
    auto *cmd = aim.MutableExtension(Command_CreateArrow::ext);
    cmd->set_start_player_id(0);
    cmd->set_start_zone(ZoneNames::STACK);
    cmd->set_start_card_id(spell->getId());
    cmd->set_target_player_id(0);
    cmd->set_target_zone(ZoneNames::TABLE);
    cmd->set_target_card_id(bear->getId());
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->processGameCommand(aim, rc, ges), Response::RespOk);
    ASSERT_EQ(resolveCmd(players[0], spell), Response::RespOk);
    ASSERT_NE(bear->getZone()->getName(), QString(ZoneNames::TABLE));

    ASSERT_EQ(undoCmd(players[0]), Response::RespOk) << "the spell";
    ASSERT_EQ(controllerOf(bear), 0);
    const quint64 stamp = game->nextTimestamp();
    ASSERT_EQ(undoCmd(players[0]), Response::RespOk) << "the arrow";
    EXPECT_GT(game->nextTimestamp(), stamp);
    ASSERT_EQ(castAt(players[2], "Test Steal", bear), Response::RespOk);
    EXPECT_EQ(controllerOf(bear), 2);
}

TEST_F(ControlLayer2TimestampTest, UndoOfGainControlRestoresEarlierStaticAuraOrDefaultController)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear");
    Server_Card *aura = put(players[0], "Test Mind Aura");
    ASSERT_EQ(attachCmd(players[0], aura, bear), Response::RespOk);
    EXPECT_EQ(controllerOf(bear), 0);

    // P2 steals bear with Test Steal (T2 > T1).
    ASSERT_EQ(castAt(players[2], "Test Steal", bear), Response::RespOk);
    EXPECT_EQ(controllerOf(bear), 2);

    // Undo pops T2 -> Layer 2 restores T1 (Test Mind Aura on P0).
    ASSERT_EQ(undoCmd(players[2]), Response::RespOk);
    EXPECT_EQ(controllerOf(bear), 0);

    // Destroy Test Mind Aura, re-cast T2, then undo T2 -> falls back to defaultControllerId (P1). Since #2131 every
    // command is its own undo entry, so the aura must leave before T2: a later aura move would be taken back first
    // (and P2's undo of P0's move asks P0 instead of running). With the aura gone before T2, the undo restores the
    // controller T2 saw (P1); the recompute after a mid-history aura departure is no longer reachable by commands.
    ASSERT_EQ(moveCmd(players[0], aura, players[0], ZoneNames::GRAVE), Response::RespOk);
    EXPECT_EQ(controllerOf(bear), 1);
    ASSERT_EQ(castAt(players[2], "Test Steal", bear), Response::RespOk);
    EXPECT_EQ(controllerOf(bear), 2);
    ASSERT_EQ(undoCmd(players[2]), Response::RespOk);
    EXPECT_EQ(controllerOf(bear), 1);
}

TEST_F(ControlLayer2TimestampTest, Layer2RunsBeforeLayer7InSameRecomputePass)
{
    startGame();
    put(players[0], "Test Lord");
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::HAND);
    ASSERT_EQ(moveCmd(players[1], bear, players[1], ZoneNames::TABLE), Response::RespOk);
    EXPECT_EQ(bear->getPT(), QStringLiteral("2/2"));

    // Attaching Test Mind Aura runs one command/recomputeStatics pass: Layer 2 moves bear to P0 before Layer 7 runs.
    Server_Card *aura = put(players[0], "Test Mind Aura");
    ASSERT_EQ(attachCmd(players[0], aura, bear), Response::RespOk);
    EXPECT_EQ(controllerOf(bear), 0);
    EXPECT_EQ(bear->getPT(), QStringLiteral("4/4"));

    // Removing the aura returns bear to P1 before Layer 7 runs, dropping the +2/+2 buff in the same pass.
    ASSERT_EQ(moveCmd(players[0], aura, players[0], ZoneNames::GRAVE), Response::RespOk);
    EXPECT_EQ(controllerOf(bear), 1);
    EXPECT_EQ(bear->getPT(), QStringLiteral("2/2"));
}

TEST_F(ControlLayer2TimestampTest, AutomationOffAndUnsupportedControlStayManual)
{
    startGame(false, false);
    Server_Card *bear = put(players[1], "Test Bear");
    Server_Card *aura = put(players[0], "Test Mind Aura");
    ASSERT_EQ(attachCmd(players[0], aura, bear), Response::RespOk);
    EXPECT_EQ(controllerOf(bear), 1);
    EXPECT_TRUE(game->getControlEffects().isEmpty());

    // Unsupported shape stays manual with automation on.
    delete game;
    game = nullptr;
    startGame(false, true);
    Server_Card *bear2 = put(players[1], "Test Bear");
    EXPECT_EQ(castAt(players[0], "Test Unsupported Control", bear2), Response::RespContextError);
    EXPECT_EQ(controllerOf(bear2), 1);
}

TEST_F(ControlLayer2TimestampTest, WhileSourceEndingOnControlAuraUpdatesEnchantedPermanentAndLayer7InSamePass)
{
    startGame();
    put(players[0], "Test Lord");
    Server_Card *aladdin = put(players[0], "Test Aladdin Perm");
    Server_Card *bear = put(players[1], "Test Bear");
    Server_Card *aura = put(players[1], "Test Mind Aura");
    ASSERT_EQ(attachCmd(players[1], aura, bear), Response::RespOk);
    EXPECT_EQ(controllerOf(bear), 1);
    EXPECT_EQ(bear->getPT(), QStringLiteral("2/2"));

    // P0 steals the Control Magic aura itself via a whileSource effect -> both aura and bear move to P0 and get +2/+2.
    ASSERT_EQ(activateAt(players[0], aladdin, aura), Response::RespOk);
    EXPECT_EQ(controllerOf(aura), 0);
    EXPECT_EQ(controllerOf(bear), 0);
    EXPECT_EQ(bear->getPT(), QStringLiteral("4/4"));

    // Aladdin leaves: in the same recomputeStatics pass, aura returns to P1, StaticAura controllerId updates to P1,
    // bear returns to P1, and Layer 7 drops the +2/+2 buff.
    ASSERT_EQ(moveCmd(players[0], aladdin, players[0], ZoneNames::GRAVE), Response::RespOk);
    EXPECT_EQ(controllerOf(aura), 1);
    EXPECT_EQ(controllerOf(bear), 1);
    EXPECT_EQ(bear->getPT(), QStringLiteral("2/2"));
}

TEST_F(ControlLayer2TimestampTest, WhileSourceOverridingPermanentStealOnAuraLeavesUpdatesEnchantedPermanent)
{
    startGame();
    put(players[0], "Test Lord");
    Server_Card *aladdin = put(players[0], "Test Aladdin Perm");
    Server_Card *bear = put(players[1], "Test Bear");
    Server_Card *aura = put(players[1], "Test Mind Aura");
    ASSERT_EQ(attachCmd(players[1], aura, bear), Response::RespOk);

    // P2 steals P1's Test Mind Aura permanently (T1) -> P2 controls both aura and bear.
    ASSERT_EQ(castAt(players[2], "Test Steal Perm", aura), Response::RespOk);
    EXPECT_EQ(controllerOf(aura), 2);
    EXPECT_EQ(controllerOf(bear), 2);

    // P0 overrides with Aladdin's whileSource effect (T2 > T1) -> P0 controls aura and bear (4/4 via Test Lord).
    ASSERT_EQ(activateAt(players[0], aladdin, aura), Response::RespOk);
    EXPECT_EQ(controllerOf(aura), 0);
    EXPECT_EQ(controllerOf(bear), 0);
    EXPECT_EQ(bear->getPT(), QStringLiteral("4/4"));

    // Aladdin leaves: in the same pass, aura returns to P2 (not default P1), bear returns to P2, and buff drops.
    ASSERT_EQ(moveCmd(players[0], aladdin, players[0], ZoneNames::GRAVE), Response::RespOk);
    EXPECT_EQ(controllerOf(aura), 2);
    EXPECT_EQ(controllerOf(bear), 2);
    EXPECT_EQ(bear->getPT(), QStringLiteral("2/2"));
}

} // namespace
