/** @file t8_491_combat_words_inside_card_loops_test.cpp
 *  @brief t8-491: combat words inside RepeatCards loops, resolved.
 *  - Holga, Relentless Rager: a loop over every creature attacking a player, pumping it by the number of
 *    creatures that player controls (`DefenderCtrlForRemembered` reads the pass attacker's defender).
 *  - Mirror Match: a loop over the creatures attacking the caster, each pass copying one and making the token
 *    block it (`TokenBlocking$ Imprinted`). The token was not declared as a blocker, so a "whenever blocks"
 *    trigger of the copied creature is not offered, and the undo takes the block back with the tokens.
 *  Made-up cards only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_combat.h"
#include "game/server_effect_statics.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_rules_support.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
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

/// A server with a card script library, as Servatrice has when game/forge_cardsfolder is set.
class ScriptedServer : public FakeServer
{
public:
    rules::CardScriptLibrary library;
    const rules::CardScriptLibrary *getCardScriptLibrary() const override
    {
        return &library;
    }
};

// Test Holga is not a creature, so the defender's creature count is exactly the Test Defenders.
const char *kScripts[][2] = {
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"
             "T:Mode$ Blocks | ValidCard$ Card.Self | Execute$ TrigNothing | TriggerZones$ Battlefield | "
             "TriggerDescription$ Whenever this creature blocks, nothing.\n"
             "SVar:TrigNothing:DB$ Nothing\n"},
    {"defender", "Name:Test Defender\nManaCost:1 G\nTypes:Creature Human Soldier\nPT:1/1\n"},
    {"holga", "Name:Test Holga\nManaCost:2 R\nTypes:Artifact\n"
              "A:AB$ RepeatEach | Cost$ 0 | RepeatCards$ Creature.attacking Player | RepeatSubAbility$ DBPump\n"
              "SVar:DBPump:DB$ Pump | Defined$ Remembered | NumAtt$ +X\n"
              "SVar:X:Count$Valid Creature.DefenderCtrlForRemembered\n"},
    {"mirror", "Name:Test Mirror\nManaCost:2 U\nTypes:Artifact\n"
               "A:AB$ RepeatEach | Cost$ 0 | ActivationPhases$ Declare Blockers | "
               "RepeatCards$ Creature.attackingYouOrYourPW | UseImprinted$ True | "
               "RepeatSubAbility$ DBCloneAndBlock | ChangeZoneTable$ True | SubAbility$ DelTrig\n"
               "SVar:DBCloneAndBlock:DB$ CopyPermanent | Defined$ Imprinted | TokenBlocking$ Imprinted | "
               "RememberTokens$ True\n"
               "SVar:DelTrig:DB$ DelayedTrigger | Mode$ Phase | Phase$ EndCombat | Execute$ TrigExile | "
               "RememberObjects$ Remembered | SubAbility$ DBCleanup | TriggerDescription$ Exile those tokens at "
               "end of combat.\n"
               "SVar:TrigExile:DB$ ChangeZone | Defined$ DelayTriggerRememberedLKI | Origin$ Battlefield | "
               "Destination$ Exile\n"
               "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"},
    {"bushi", "Name:Test Bushi\nManaCost:1 R\nTypes:Creature Human Samurai\nPT:2/2\n"
              "T:Mode$ AttackerBlocked | ValidCard$ Card.Self | Execute$ TrigNothing | TriggerZones$ Battlefield | "
              "TriggerDescription$ Whenever this creature becomes blocked, nothing.\n"
              "T:Mode$ AttackerBlockedByCreature | ValidCard$ Card.Self | Execute$ TrigNothing | "
              "TriggerZones$ Battlefield | TriggerDescription$ Whenever this creature becomes blocked by a creature, "
              "nothing.\n"
              "SVar:TrigNothing:DB$ Nothing\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Bear", "Test Defender", "Test Holga", "Test Mirror", "Test Bushi"}) {
        for (int i = 0; i < 4; ++i) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 24; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class T8_491_CombatWordsTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[2];
    QuietUserInterface *uis[2] = {};
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};
    ResponseContainer rc{0};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        for (int i = 0; i < 2; ++i) {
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
                          .maxPlayers = 2,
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
        for (auto *ui : uis) {
            game->addPlayer(ui, rc, GameRoleInfo{}, false);
        }
        const auto all = game->getPlayers();
        for (int i = 0; i < 2; ++i) {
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
        ASSERT_EQ(game->getActivePlayer(), players[0]->getPlayerId());
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from the library to @p to.
    static Server_Card *place(Server_Player *player, const QString &name, const char *to)
    {
        Server_CardZone *deck = zone(player, ZoneNames::DECK);
        Server_CardZone *target = zone(player, to);
        const QList<Server_Card *> cards = deck->getCards();
        for (int index = 0; index < cards.size(); ++index) {
            if (cards[index]->getName() != name) {
                continue;
            }
            CardToMove move;
            move.set_card_id(index); // the library addresses cards by position
            GameEventStorage ges;
            EXPECT_EQ(player->moveCard(ges, deck, {&move}, target, 0, 0), Response::RespOk);
            return target->getCards().last();
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static constexpr int kDeclareAttackers = 5;
    static constexpr int kDeclareBlockers = 6;
    static constexpr int kEndCombat = 8;

    Response::ResponseCode declare(Server_Player *player, const Server_Card *card, int defender)
    {
        Command_DeclareAttacker cmd;
        cmd.set_card_id(card->getId());
        cmd.set_defender_player_id(defender);
        GameEventStorage ges;
        const Response::ResponseCode response = player->cmdDeclareAttacker(cmd, rc, ges);
        game->recomputeStatics(ges); // as processGameCommand does after every command
        ges.sendToGame(game);
        return response;
    }

    Response::ResponseCode confirmAttackers(Server_Player *player)
    {
        Command_ConfirmCombat cmd;
        cmd.set_step(Command_ConfirmCombat::ATTACKERS);
        GameEventStorage ges;
        const Response::ResponseCode response = player->cmdConfirmCombat(cmd, rc, ges);
        game->recomputeStatics(ges); // as processGameCommand does after every command
        ges.sendToGame(game);
        return response;
    }

    Response::ResponseCode confirmBlockers(Server_Player *player)
    {
        Command_ConfirmCombat cmd;
        cmd.set_step(Command_ConfirmCombat::BLOCKERS);
        GameEventStorage ges;
        const Response::ResponseCode response = player->cmdConfirmCombat(cmd, rc, ges);
        game->recomputeStatics(ges); // as processGameCommand does after every command
        ges.sendToGame(game);
        return response;
    }

    static QList<Server_Card *> offeredTriggers(Server_Player *player)
    {
        QList<Server_Card *> offers;
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                offers.append(card);
            }
        }
        return offers;
    }

    /// Puts @p name on @p owner's battlefield and declares it attacking @p defender.
    Server_Card *attacker(Server_Player *owner, const QString &name, int defender)
    {
        Server_Card *card = place(owner, name, ZoneNames::TABLE);
        EXPECT_EQ(declare(owner, card, defender), Response::RespOk);
        return card;
    }

    /// Activates ability @p index of @p card for its controller and resolves it. The resolve may open a prompt:
    /// false then (the caller answers it).
    bool activateAndResolveAs(Server_Player *player, Server_Card *card, int index, bool *pending = nullptr)
    {
        Command_ActivateAbility activate;
        activate.set_card_id(card->getId());
        activate.set_ability_index(index);
        GameEventStorage ges;
        EXPECT_EQ(player->cmdActivateAbility(activate, rc, ges), Response::RespOk);
        ges.sendToGame(game);
        return resolveTop(player->getPlayerId(), pending);
    }

    bool resolveTop(int playerId, bool *pending = nullptr)
    {
        Server_Player *player = nullptr;
        for (Server_Player *p : players) {
            if (p->getPlayerId() == playerId) {
                player = p;
            }
        }
        const QList<Server_Card *> stack = zone(player, ZoneNames::STACK)->getCards();
        if (stack.isEmpty()) {
            return false;
        }
        Command_ResolveCard cmd;
        cmd.set_card_id(stack.last()->getId());
        GameEventStorage ges;
        const Response::ResponseCode response = player->cmdResolveCard(cmd, rc, ges);
        game->recomputeStatics(ges); // as processGameCommand does after every command
        ges.sendToGame(game);
        if (pending) {
            *pending = response == Response::RespOk && game->getPendingResolve() != nullptr;
        }
        return response == Response::RespOk;
    }

    int powerOf(const Server_Card *card) const
    {
        return serverrules::factsOf(server.library, card, true).power;
    }

    static int tokensOf(Server_Player *player)
    {
        int tokens = 0;
        for (const Server_Card *card : zone(player, ZoneNames::TABLE)->getCards()) {
            tokens += card->getDestroyOnZoneChange() ? 1 : 0;
        }
        return tokens;
    }
};

TEST_F(T8_491_CombatWordsTest, HolgaPumpCountsTheDefendersCreatures)
{
    startGame();
    game->setActivePhase(kDeclareAttackers);
    Server_Card *bear = attacker(players[0], QStringLiteral("Test Bear"), players[1]->getPlayerId());
    ASSERT_EQ(confirmAttackers(players[0]), Response::RespOk);
    game->setActivePhase(kDeclareBlockers);
    ASSERT_EQ(powerOf(bear), 2);

    Server_Card *holga = place(players[1], QStringLiteral("Test Holga"), ZoneNames::TABLE);
    place(players[1], QStringLiteral("Test Defender"), ZoneNames::TABLE);
    place(players[1], QStringLiteral("Test Defender"), ZoneNames::TABLE);
    place(players[1], QStringLiteral("Test Defender"), ZoneNames::TABLE);
    ASSERT_TRUE(activateAndResolveAs(players[1], holga, 0));
    EXPECT_EQ(powerOf(bear), 5) << "2/2 plus +1/+0 for each of the three creatures the defender controls";
    EXPECT_EQ(bear->getPT(), QStringLiteral("5/2")) << "what the players see";
}

TEST_F(T8_491_CombatWordsTest, HolgaPumpsEachOfTwoAttackers)
{
    startGame();
    game->setActivePhase(kDeclareAttackers);
    Server_Card *first = attacker(players[0], QStringLiteral("Test Bear"), players[1]->getPlayerId());
    Server_Card *second = attacker(players[0], QStringLiteral("Test Bear"), players[1]->getPlayerId());
    ASSERT_EQ(confirmAttackers(players[0]), Response::RespOk);
    game->setActivePhase(kDeclareBlockers);

    Server_Card *holga = place(players[1], QStringLiteral("Test Holga"), ZoneNames::TABLE);
    place(players[1], QStringLiteral("Test Defender"), ZoneNames::TABLE);
    place(players[1], QStringLiteral("Test Defender"), ZoneNames::TABLE);
    ASSERT_TRUE(activateAndResolveAs(players[1], holga, 0));
    EXPECT_EQ(powerOf(first), 4);
    EXPECT_EQ(powerOf(second), 4);
}

TEST_F(T8_491_CombatWordsTest, MirrorMatchTokenBlocksTheAttackerWithoutABlockTrigger)
{
    startGame();
    game->setActivePhase(kDeclareAttackers);
    Server_Card *bear = attacker(players[0], QStringLiteral("Test Bear"), players[1]->getPlayerId());
    ASSERT_EQ(confirmAttackers(players[0]), Response::RespOk);
    game->setActivePhase(kDeclareBlockers);

    Server_Card *mirror = place(players[1], QStringLiteral("Test Mirror"), ZoneNames::TABLE);
    ASSERT_TRUE(activateAndResolveAs(players[1], mirror, 0));

    const QList<CombatAttack> attacks = game->getCombat().getAttacks();
    ASSERT_EQ(attacks.size(), 1);
    ASSERT_EQ(attacks.first().blockers.size(), 1) << "the copy blocks the attacker";
    EXPECT_TRUE(attacks.first().blocked);
    const QPair<int, int> blocker = attacks.first().blockers.first();
    EXPECT_EQ(blocker.first, players[1]->getPlayerId());
    Server_Card *token = zone(players[1], ZoneNames::TABLE)->getCard(blocker.second);
    ASSERT_NE(token, nullptr);
    EXPECT_TRUE(token->getDestroyOnZoneChange()) << "it is the token copy";
    EXPECT_EQ(token->getName(), QStringLiteral("Test Bear"));
    // The token was not declared as a blocker: the "whenever blocks" trigger of the copied creature is not offered.
    EXPECT_TRUE(offeredTriggers(players[1]).isEmpty()) << "a block trigger must not fire for a token put in blocking";

    // Undo takes the block and the token back together, and the attacker is not left flagged as blocked.
    Command_UndoResolve undo;
    GameEventStorage undone;
    ASSERT_EQ(players[1]->cmdUndoResolve(undo, rc, undone), Response::RespOk);
    undone.sendToGame(game);
    EXPECT_TRUE(game->getCombat().getAttacks().first().blockers.isEmpty()) << "undo takes the block back";
    EXPECT_FALSE(game->getCombat().getAttacks().first().blocked)
        << "removeCard keeps the blocked flag, so the step restores the combat snapshot";
    EXPECT_EQ(tokensOf(players[1]), 0);
    EXPECT_TRUE(bear->getAttacking());
}

TEST_F(T8_491_CombatWordsTest, MirrorMatchTwoAttackersUndoRestoresTheCombat)
{
    startGame();
    game->setActivePhase(kDeclareAttackers);
    Server_Card *first = attacker(players[0], QStringLiteral("Test Bear"), players[1]->getPlayerId());
    Server_Card *second = attacker(players[0], QStringLiteral("Test Bear"), players[1]->getPlayerId());
    ASSERT_EQ(confirmAttackers(players[0]), Response::RespOk);
    game->setActivePhase(kDeclareBlockers);

    Server_Card *mirror = place(players[1], QStringLiteral("Test Mirror"), ZoneNames::TABLE);
    ASSERT_TRUE(activateAndResolveAs(players[1], mirror, 0));
    ASSERT_EQ(tokensOf(players[1]), 2) << "one pass per attacker";
    QList<CombatAttack> attacks = game->getCombat().getAttacks();
    ASSERT_EQ(attacks.size(), 2);
    for (const CombatAttack &attack : attacks) {
        EXPECT_EQ(attack.blockers.size(), 1);
        EXPECT_TRUE(attack.blocked);
    }

    // Each pass snapshotted the combat; undoing them last-first must end on the earliest snapshot, so no
    // attacker is left flagged as blocked with a token that no longer exists.
    Command_UndoResolve undo;
    GameEventStorage undone;
    ASSERT_EQ(players[1]->cmdUndoResolve(undo, rc, undone), Response::RespOk);
    undone.sendToGame(game);
    EXPECT_EQ(tokensOf(players[1]), 0);
    EXPECT_TRUE(game->getEffectStatics().isEmpty()) << "the delayed exile goes with them";
    for (const CombatAttack &attack : game->getCombat().getAttacks()) {
        EXPECT_TRUE(attack.blockers.isEmpty());
        EXPECT_FALSE(attack.blocked) << "the earliest snapshot is restored last";
    }
    EXPECT_TRUE(first->getAttacking());
    EXPECT_TRUE(second->getAttacking());
}

TEST_F(T8_491_CombatWordsTest, MirrorMatchTokenIsNotOfferedABlockTriggerOnConfirmation)
{
    startGame();
    game->setActivePhase(kDeclareAttackers);
    attacker(players[0], QStringLiteral("Test Bear"), players[1]->getPlayerId());
    ASSERT_EQ(confirmAttackers(players[0]), Response::RespOk);
    game->setActivePhase(kDeclareBlockers);

    Server_Card *mirror = place(players[1], QStringLiteral("Test Mirror"), ZoneNames::TABLE);
    ASSERT_TRUE(activateAndResolveAs(players[1], mirror, 0));
    ASSERT_EQ(game->getCombat().getAttacks().first().blockers.size(), 1);

    // Confirming the blockers offers the whole combat's block triggers; the token's own "whenever blocks"
    // ability must not be among them, since the token was never declared as a blocker.
    ASSERT_EQ(confirmBlockers(players[1]), Response::RespOk);
    EXPECT_TRUE(game->getCombat().getBlockersConfirmed());
    EXPECT_TRUE(offeredTriggers(players[1]).isEmpty())
        << "the token's blocks trigger must not be offered when the blockers are confirmed";
}

TEST_F(T8_491_CombatWordsTest, MirrorMatchTokensAreExiledAtEndOfCombat)
{
    startGame();
    game->setActivePhase(kDeclareAttackers);
    attacker(players[0], QStringLiteral("Test Bear"), players[1]->getPlayerId());
    attacker(players[0], QStringLiteral("Test Bear"), players[1]->getPlayerId());
    ASSERT_EQ(confirmAttackers(players[0]), Response::RespOk);
    game->setActivePhase(kDeclareBlockers);

    Server_Card *mirror = place(players[1], QStringLiteral("Test Mirror"), ZoneNames::TABLE);
    ASSERT_TRUE(activateAndResolveAs(players[1], mirror, 0));
    ASSERT_EQ(tokensOf(players[1]), 2);
    ASSERT_EQ(game->getEffectStatics().size(), 1) << "the delayed exile is set up";
    EXPECT_EQ(game->getEffectStatics().first().remembered.size(), 2) << "it remembers both passes' tokens";

    game->setActivePhase(kEndCombat);
    ASSERT_EQ(offeredTriggers(players[1]).size(), 1);
    ASSERT_TRUE(resolveTop(players[1]->getPlayerId()));
    EXPECT_EQ(tokensOf(players[1]), 0) << "the delayed trigger exiled the tokens";
}

TEST_F(T8_491_CombatWordsTest, MirrorMatchOffersTheAttackersBecomesBlockedTriggersAfterBlocksAreConfirmed)
{
    startGame();
    game->setActivePhase(kDeclareAttackers);
    attacker(players[0], QStringLiteral("Test Bushi"), players[1]->getPlayerId());
    ASSERT_EQ(confirmAttackers(players[0]), Response::RespOk);
    game->setActivePhase(kDeclareBlockers);
    ASSERT_EQ(confirmBlockers(players[1]), Response::RespOk);
    ASSERT_TRUE(offeredTriggers(players[0]).isEmpty());

    Server_Card *mirror = place(players[1], QStringLiteral("Test Mirror"), ZoneNames::TABLE);
    ASSERT_TRUE(activateAndResolveAs(players[1], mirror, 0));
    EXPECT_EQ(offeredTriggers(players[0]).size(), 2) << "becomes blocked, and becomes blocked by a creature";

    Command_UndoResolve undo;
    GameEventStorage undone;
    ASSERT_EQ(players[1]->cmdUndoResolve(undo, rc, undone), Response::RespOk);
    undone.sendToGame(game);
    EXPECT_TRUE(offeredTriggers(players[0]).isEmpty()) << "undo withdraws the triggers the block offered";
    EXPECT_FALSE(game->getCombat().getAttacks().first().blocked);
}

TEST_F(T8_491_CombatWordsTest, MirrorMatchBeforeConfirmationOffersTheBecomesBlockedTriggersOnce)
{
    startGame();
    game->setActivePhase(kDeclareAttackers);
    attacker(players[0], QStringLiteral("Test Bushi"), players[1]->getPlayerId());
    ASSERT_EQ(confirmAttackers(players[0]), Response::RespOk);
    game->setActivePhase(kDeclareBlockers);

    Server_Card *mirror = place(players[1], QStringLiteral("Test Mirror"), ZoneNames::TABLE);
    ASSERT_TRUE(activateAndResolveAs(players[1], mirror, 0));
    EXPECT_EQ(offeredTriggers(players[0]).size(), 2);
    ASSERT_EQ(confirmBlockers(players[1]), Response::RespOk);
    EXPECT_EQ(offeredTriggers(players[0]).size(), 2) << "confirming the blockers offers nothing twice";
}

} // namespace
