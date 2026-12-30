/** @file attackers_this_turn_test.cpp
 *  @brief Confirming attackers records them for "attacked this turn" (raid, #3631), played with the commands a client
 *         sends (processGameCommand). Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_card_effects.h"
#include "game/server_cardzone.h"
#include "game/server_combat.h"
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
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deal_combat_damage.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_declare_blocker.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_next_turn.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_active_phase.pb.h>
#include <libcockatrice/protocol/pb/command_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/count_expr.h>
#include <libcockatrice/rules/turn_history.h>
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
    {"squirrel", "Name:Test Squirrel\nManaCost:G\nTypes:Creature Squirrel\nPT:1/1\n"},
    {"guard", "Name:Test Guard\nManaCost:1 W\nTypes:Creature Human\nPT:2/2\nK:Vigilance\n"},
    {"artist", "Name:Test Artist\nManaCost:1 B R\nTypes:Creature Devil\nPT:3/2\n"
               "T:Mode$ Phase | Phase$ End of Turn | ValidPlayer$ You | TriggerZones$ Battlefield | "
               "CheckSVar$ RaidTest | Execute$ TrigDrain | TriggerDescription$ Drain.\n"
               "SVar:TrigDrain:DB$ LoseLife | Defined$ Opponent | LifeAmount$ 3\n"
               "SVar:RaidTest:Count$AttackersDeclared\n"},
    {"altar", "Name:Test Altar\nManaCost:3\nTypes:Artifact\n"
              "A:AB$ Mana | Cost$ Sac<1/Creature> | Produced$ C | Amount$ 2\n"},
    {"doom", "Name:Test Doom\nManaCost:1 B\nTypes:Instant\nA:SP$ Destroy | ValidTgts$ Creature\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const auto &script : kScripts) {
        const QString text = QString::fromLatin1(script[1]);
        for (int i = 0; i < 4; ++i) {
            deck.addCard(text.section(QLatin1Char('\n'), 0, 0).mid(5), "main");
        }
    }
    return deck.writeToString_Native().toStdString();
}

class AttackersThisTurnTest : public ::testing::Test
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

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from the hand or library to @p to.
    static Server_Card *put(Server_Player *player, const QString &name, const char *to = ZoneNames::TABLE)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() != name) {
                    continue;
                }
                const QList<Server_Card *> before = zone(player, to)->getCards();
                CardToMove move;
                move.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? i : cards[i]->getId());
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, to), 0, 0), Response::RespOk);
                for (Server_Card *moved : zone(player, to)->getCards()) {
                    if (!before.contains(moved)) {
                        return moved;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static constexpr int kDeclareAttackers = 5;
    static constexpr int kDeclareBlockers = 6;
    static constexpr int kMainTwo = 9;
    static constexpr int kEndStep = 10;

    /// Sends @p command the way a client does, with everything the server does after a command.
    Response::ResponseCode send(Server_Player *player, const GameCommand &command)
    {
        ResponseContainer rc(0);
        GameEventStorage ges;
        const Response::ResponseCode response = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    /// Moves the game to @p phase, unless the server's own step advance already did.
    void goTo(int phase)
    {
        if (game->getActivePhase() != phase) {
            GameCommand command;
            command.MutableExtension(Command_SetActivePhase::ext)->set_phase(phase);
            ASSERT_EQ(send(players[0], command), Response::RespOk);
        }
        ASSERT_EQ(game->getActivePhase(), phase);
    }

    Response::ResponseCode attack(const Server_Card *card, int defender = 1, int defenderCard = -1)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_DeclareAttacker::ext);
        cmd->set_card_id(card->getId());
        cmd->set_defender_player_id(players[defender]->getPlayerId());
        cmd->set_defender_card_id(defenderCard);
        return send(players[0], command);
    }

    Response::ResponseCode confirm(bool unconfirm = false)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_ConfirmCombat::ext);
        cmd->set_step(Command_ConfirmCombat::ATTACKERS);
        cmd->set_unconfirm(unconfirm);
        return send(players[0], command);
    }

    Response::ResponseCode resolve(Server_Player *player, const Server_Card *card)
    {
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(card->getId());
        return send(player, command);
    }

    Response::ResponseCode undo(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_UndoResolve::ext);
        return send(player, command);
    }

    /// @p player casts @p name on @p target, on the battlefield of @p owner: the spell on the stack, aimed.
    Server_Card *cast(Server_Player *player, const char *name, const Server_Card *target, const Server_Player *owner)
    {
        Server_Card *spell = put(player, name, ZoneNames::STACK);
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_CreateArrow::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(ZoneNames::STACK);
        cmd->set_start_card_id(spell->getId());
        cmd->set_target_player_id(owner->getPlayerId());
        cmd->set_target_zone(ZoneNames::TABLE);
        cmd->set_target_card_id(target->getId());
        EXPECT_EQ(send(player, command), Response::RespOk);
        return spell;
    }

    /// Evaluates a Forge count from @p player's side, with @p source as its source card.
    std::optional<int> count(const Server_Player *player, const QString &text, const Server_Card *source = nullptr)
    {
        return countFor(player, text,
                        source ? std::make_optional(qMakePair(source->getSerial(), source->getZoneChanges()))
                               : std::nullopt);
    }

    /// The same with the source given as identity and zone-change count, for one that may have left since.
    std::optional<int>
    countFor(const Server_Player *player, const QString &text, const std::optional<QPair<quintptr, int>> &source)
    {
        const rules::CountExpr parsed = rules::CountExpr::parse(text, {});
        EXPECT_TRUE(parsed.isSupported()) << text.toStdString();
        rules::BoardView board;
        board.turnHistory = game->getTurnHistory();
        board.viewerId = player->getPlayerId();
        board.registeredPlayerIds = QList<int>();
        for (const Server_Player *each : players) {
            board.registeredPlayerIds->append(each->getPlayerId());
            if (each != player) {
                board.opponentIds.append(each->getPlayerId());
            }
        }
        if (source) {
            board.sourceKey = *source;
        }
        return parsed.evaluate(board);
    }

    /// Both counts of player 0's attackers this turn; they must agree.
    int attacked()
    {
        const std::optional<int> declared = count(players[0], "Count$AttackersDeclared");
        EXPECT_EQ(count(players[0], "Count$CreaturesAttackedThisTurn Creature.YouCtrl"), declared);
        return declared.value_or(-1);
    }

    static int life(Server_Player *player)
    {
        return player->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount();
    }
};

TEST_F(AttackersThisTurnTest, RaidTriggerIsOfferedAfterAnAttack)
{
    startGame();
    ASSERT_NE(put(players[0], "Test Artist"), nullptr);
    const Server_Card *bear = put(players[0], "Test Bear");
    goTo(kDeclareAttackers);
    ASSERT_EQ(attack(bear), Response::RespOk);
    ASSERT_EQ(confirm(), Response::RespOk);
    goTo(kMainTwo);
    goTo(kEndStep);
    const QList<Server_Card *> stack = zone(players[0], ZoneNames::STACK)->getCards();
    ASSERT_EQ(stack.size(), 1);
    ASSERT_EQ(resolve(players[0], stack.first()), Response::RespOk);
    EXPECT_EQ(life(players[0]), 40);
    EXPECT_EQ(life(players[1]), 37);
    EXPECT_EQ(life(players[2]), 37);
}

TEST_F(AttackersThisTurnTest, RaidTriggerIsNotOfferedWithoutAnAttack)
{
    startGame();
    ASSERT_NE(put(players[0], "Test Artist"), nullptr);
    goTo(kDeclareAttackers);
    ASSERT_EQ(confirm(), Response::RespOk);
    goTo(kMainTwo);
    goTo(kEndStep);
    EXPECT_TRUE(zone(players[0], ZoneNames::STACK)->getCards().isEmpty());
}

TEST_F(AttackersThisTurnTest, AttackersCountOnceTheyAreConfirmed)
{
    startGame();
    const Server_Card *bear = put(players[0], "Test Bear");
    const Server_Card *squirrel = put(players[0], "Test Squirrel");
    goTo(kDeclareAttackers);
    ASSERT_EQ(attack(bear), Response::RespOk);
    ASSERT_EQ(attack(squirrel, 2), Response::RespOk);
    EXPECT_EQ(attacked(), 0);
    ASSERT_EQ(confirm(), Response::RespOk);
    EXPECT_EQ(attacked(), 2);
    EXPECT_EQ(count(players[0], "Count$CreaturesAttackedThisTurn Squirrel"), 1);
    EXPECT_EQ(count(players[1], "Count$AttackersDeclared"), 0);
    EXPECT_NE(confirm(), Response::RespOk) << "already confirmed";
    EXPECT_EQ(attacked(), 2);
}

TEST_F(AttackersThisTurnTest, ConfirmingAgainDoesNotCountTwice)
{
    startGame();
    const Server_Card *bear = put(players[0], "Test Bear");
    const Server_Card *squirrel = put(players[0], "Test Squirrel");
    goTo(kDeclareAttackers);
    ASSERT_EQ(attack(bear), Response::RespOk);
    ASSERT_EQ(confirm(), Response::RespOk);
    ASSERT_EQ(confirm(true), Response::RespOk);
    EXPECT_EQ(attacked(), 0);
    ASSERT_EQ(attack(squirrel), Response::RespOk);
    ASSERT_EQ(confirm(), Response::RespOk);
    EXPECT_EQ(attacked(), 2);
    EXPECT_EQ(count(players[0], "Count$CardNumAttacksThisTurn", bear), 1);
}

// Taken out of the combat by an effect, then declared again after an unconfirm: one attack.
TEST_F(AttackersThisTurnTest, RemovedAttackerDeclaredAgainCountsOnce)
{
    startGame();
    const Server_Card *bear = put(players[0], "Test Bear");
    goTo(kDeclareAttackers);
    ASSERT_EQ(attack(bear), Response::RespOk);
    ASSERT_EQ(confirm(), Response::RespOk);
    GameEventStorage ges;
    combat::cardLeft(game, ges, players[0]->getPlayerId(), bear->getId(), true);
    ASSERT_TRUE(game->getCombat().getAttacks().isEmpty());
    EXPECT_EQ(attacked(), 1);
    ASSERT_EQ(confirm(true), Response::RespOk);
    EXPECT_EQ(attacked(), 1);
    GameCommand again;
    auto *cmd = again.MutableExtension(Command_DeclareAttacker::ext);
    cmd->set_card_id(bear->getId());
    cmd->set_defender_player_id(players[1]->getPlayerId());
    cmd->set_force(true); // it is still tapped
    ASSERT_EQ(send(players[0], again), Response::RespOk);
    ASSERT_EQ(confirm(), Response::RespOk);
    EXPECT_EQ(attacked(), 1);
}

TEST_F(AttackersThisTurnTest, CreatureThatEnteredAttackingDoesNotCount)
{
    startGame();
    const Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *squirrel = put(players[0], "Test Squirrel");
    goTo(kDeclareAttackers);
    ASSERT_EQ(attack(bear), Response::RespOk);
    ASSERT_EQ(confirm(), Response::RespOk);
    GameEventStorage ges;
    ASSERT_FALSE(combat::enterAttacking(game, ges, players[0], squirrel, players[1]->getPlayerId(), -1).isEmpty());
    ASSERT_EQ(game->getCombat().getAttacks().size(), 2);
    EXPECT_EQ(attacked(), 1);
    ASSERT_EQ(confirm(true), Response::RespOk);
    EXPECT_EQ(attacked(), 0);
    ASSERT_EQ(confirm(), Response::RespOk);
    EXPECT_EQ(attacked(), 1);
    EXPECT_EQ(count(players[0], "Count$CreaturesAttackedThisTurn Squirrel"), 0);
}

TEST_F(AttackersThisTurnTest, AttackerThatDiedStillCounts)
{
    startGame();
    const Server_Card *bear = put(players[0], "Test Bear");
    const Server_Card *squirrel = put(players[0], "Test Squirrel");
    goTo(kDeclareAttackers);
    ASSERT_EQ(attack(bear), Response::RespOk);
    ASSERT_EQ(attack(squirrel), Response::RespOk);
    ASSERT_EQ(confirm(), Response::RespOk);
    ASSERT_EQ(resolve(players[1], cast(players[1], "Test Doom", bear, players[0])), Response::RespOk);
    ASSERT_EQ(game->getCombat().getAttacks().size(), 1);
    EXPECT_EQ(attacked(), 2);
    ASSERT_EQ(confirm(true), Response::RespOk);
    EXPECT_EQ(attacked(), 1) << "only the squirrel can be declared again";
    ASSERT_EQ(confirm(), Response::RespOk);
    EXPECT_EQ(attacked(), 2);
}

TEST_F(AttackersThisTurnTest, UndoingTheConfirmationForgetsTheAttackers)
{
    startGame();
    const Server_Card *bear = put(players[0], "Test Bear");
    goTo(kDeclareAttackers);
    ASSERT_EQ(attack(bear), Response::RespOk);
    ASSERT_EQ(confirm(), Response::RespOk);
    ASSERT_EQ(attacked(), 1);
    // The server may have noted a step after the command: that is an entry of its own.
    for (int i = 0; i < 3 && game->getCombat().getAttackersConfirmed(); ++i) {
        ASSERT_EQ(undo(players[0]), Response::RespOk);
    }
    ASSERT_FALSE(game->getCombat().getAttackersConfirmed());
    EXPECT_EQ(attacked(), 0);
    ASSERT_EQ(confirm(), Response::RespOk);
    EXPECT_EQ(attacked(), 1);
}

// A payment has its own undo, which can come after the attackers were unconfirmed. It doesn't declare them again.
TEST_F(AttackersThisTurnTest, UndoingAPaymentDoesNotBringUnconfirmedAttackersBack)
{
    startGame();
    const Server_Card *altar = put(players[0], "Test Altar");
    const Server_Card *bear = put(players[0], "Test Bear");
    const Server_Card *squirrel = put(players[0], "Test Squirrel");
    const Server_Card *guard = put(players[0], "Test Guard");
    goTo(kDeclareAttackers);
    ASSERT_EQ(attack(bear), Response::RespOk);
    ASSERT_EQ(confirm(), Response::RespOk);
    GameCommand pay;
    auto *tap = pay.MutableExtension(Command_TapForMana::ext);
    tap->set_card_id(altar->getId());
    tap->set_ability_index(0);
    tap->set_sacrifice_card_id(squirrel->getId());
    ASSERT_EQ(send(players[0], pay), Response::RespOk);
    ASSERT_EQ(confirm(true), Response::RespOk);
    GameCommand takeBack;
    takeBack.MutableExtension(Command_UndoMana::ext);
    ASSERT_EQ(send(players[0], takeBack), Response::RespOk);
    EXPECT_EQ(attacked(), 0);
    GameCommand remove;
    auto *cmd = remove.MutableExtension(Command_DeclareAttacker::ext);
    cmd->set_card_id(bear->getId());
    cmd->set_remove(true);
    ASSERT_EQ(send(players[0], remove), Response::RespOk);
    ASSERT_EQ(attack(guard), Response::RespOk);
    ASSERT_EQ(confirm(), Response::RespOk);
    EXPECT_EQ(attacked(), 1);
    EXPECT_EQ(count(players[0], "Count$CardNumAttacksThisTurn", bear), 0);
}

// The bear attacks player 1 and is blocked, the squirrel attacks player 2 and is not.
TEST_F(AttackersThisTurnTest, OnlyTheUnblockedAttackerDealtCombatDamageToAPlayer)
{
    startGame();
    const Server_Card *bear = put(players[0], "Test Bear");
    const Server_Card *squirrel = put(players[0], "Test Squirrel");
    const Server_Card *guard = put(players[1], "Test Guard");
    const QString damaged = "PlayerCountRegisteredOpponents$HasPropertywasDealtCombatDamageThisTurnBy Card.Self GE1";
    goTo(kDeclareAttackers);
    ASSERT_EQ(attack(bear), Response::RespOk);
    ASSERT_EQ(attack(squirrel, 2), Response::RespOk);
    ASSERT_EQ(confirm(), Response::RespOk);
    goTo(kDeclareBlockers);
    GameCommand block;
    auto *cmd = block.MutableExtension(Command_DeclareBlocker::ext);
    cmd->set_card_id(guard->getId());
    cmd->set_attacker_player_id(players[0]->getPlayerId());
    cmd->set_attacker_card_id(bear->getId());
    ASSERT_EQ(send(players[1], block), Response::RespOk);
    for (int seat : {1, 2}) {
        GameCommand locked;
        locked.MutableExtension(Command_ConfirmCombat::ext)->set_step(Command_ConfirmCombat::BLOCKERS);
        ASSERT_EQ(send(players[seat], locked), Response::RespOk);
    }
    const QPair<quintptr, int> bearKey(bear->getSerial(), bear->getZoneChanges());
    const QPair<quintptr, int> squirrelKey(squirrel->getSerial(), squirrel->getZoneChanges());
    EXPECT_EQ(countFor(players[0], damaged, bearKey), 0);
    EXPECT_EQ(countFor(players[0], damaged, squirrelKey), 0) << "no damage yet";
    GameCommand deal;
    deal.MutableExtension(Command_DealCombatDamage::ext)->set_preview(false);
    ASSERT_EQ(send(players[0], deal), Response::RespOk);
    ASSERT_EQ(life(players[1]), 40);
    ASSERT_EQ(life(players[2]), 39);
    EXPECT_EQ(countFor(players[0], damaged, bearKey), 0) << "blocked";
    EXPECT_EQ(countFor(players[0], damaged, squirrelKey), 1);
}

TEST_F(AttackersThisTurnTest, SecondCombatOfTheTurnCountsAgain)
{
    startGame();
    const Server_Card *guard = put(players[0], "Test Guard");
    for (int combat = 1; combat <= 2; ++combat) {
        goTo(kDeclareAttackers);
        ASSERT_EQ(attack(guard), Response::RespOk);
        ASSERT_EQ(confirm(), Response::RespOk);
        EXPECT_EQ(attacked(), combat);
        EXPECT_EQ(count(players[0], "Count$CardNumAttacksThisTurn", guard), combat);
        goTo(kMainTwo);
    }
}

TEST_F(AttackersThisTurnTest, NextTurnStartsAtNone)
{
    startGame();
    const Server_Card *bear = put(players[0], "Test Bear");
    goTo(kDeclareAttackers);
    ASSERT_EQ(attack(bear), Response::RespOk);
    ASSERT_EQ(confirm(), Response::RespOk);
    goTo(kMainTwo);
    EXPECT_EQ(attacked(), 1);
    GameCommand next;
    next.MutableExtension(Command_NextTurn::ext);
    ASSERT_EQ(send(players[0], next), Response::RespOk);
    ASSERT_EQ(game->getActivePlayer(), players[1]->getPlayerId());
    EXPECT_EQ(attacked(), 0);
    EXPECT_TRUE(game->getTurnHistory()
                    ->attackersLastTurnByController.value(players[0]->getPlayerId())
                    .contains({bear->getSerial(), bear->getZoneChanges()}))
        << "attackedLastTurn";
}

TEST_F(AttackersThisTurnTest, NothingIsRecordedWithoutCardEffects)
{
    startGame(false);
    const Server_Card *bear = put(players[0], "Test Bear");
    goTo(kDeclareAttackers);
    EXPECT_EQ(attack(bear), Response::RespFunctionNotAllowed) << "the server keeps no combat then";
    EXPECT_TRUE(game->getTurnHistory()->attackers.isEmpty());
}

} // namespace
