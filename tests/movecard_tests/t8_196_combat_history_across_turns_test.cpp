/** @file t8_196_combat_history_across_turns_test.cpp
 *  @brief Combat history kept long enough to answer across turns: the attackers of this combat, blocks
 *         since a player's last upkeep, and damage to a player who attacked you on their last turn.
 *         Made-up cards in Forge syntax.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_combat.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_rules_support.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_next_turn.pb.h>
#include <libcockatrice/protocol/pb/command_set_active_phase.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/trigger_mode.h>
#include <libcockatrice/rules/trigger_spec.h>
#include <libcockatrice/rules/turn_history.h>
#include <libcockatrice/rules/valid_selector.h>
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

// ---- Parser and selector reads -------------------------------------------------------------------------------

rules::TriggerSpec specOf(const QString &params)
{
    return rules::TriggerSpec::parse(rules::ScriptAbility::parse(params));
}

rules::CardFacts creature(bool youControl = true, bool isSource = false)
{
    rules::CardFacts facts;
    facts.typesKnown = true;
    facts.types = {QStringLiteral("Creature")};
    facts.youControl = youControl;
    facts.isSource = isSource;
    return facts;
}

const rules::TriggerEventRule &damageRule()
{
    const rules::TriggerEventRule *rule =
        rules::TriggerModeRegistry::instance().ruleFor(rules::TriggerSpec::Event::DamageDone);
    EXPECT_NE(rule, nullptr);
    return *rule;
}

// ---- The server: two players, a library of made-up cards -----------------------------------------------------

class QuietUserInterface : public Server_AbstractUserInterface
{
public:
    QuietUserInterface(Server *server, const ServerInfo_User &info) : Server_AbstractUserInterface(server)
    {
        setUserInfo(info);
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
    {"bear", "Name:Test Bear\nManaCost:1\nTypes:Creature Bear\nPT:2/2\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 2; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class CombatHistoryTest : public ::testing::Test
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
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    Server_Card *move(Server_Player *player, const QString &name, const char *fromZone, const char *toZone)
    {
        const QList<Server_Card *> cards = zone(player, fromZone)->getCards();
        for (int index = 0; index < cards.size(); ++index) {
            Server_Card *card = cards[index];
            if (card->getName() == name) {
                const QList<Server_Card *> before = zone(player, toZone)->getCards();
                CardToMove cm;
                cm.set_card_id(QString(fromZone) == ZoneNames::DECK ? index : card->getId());
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, zone(player, fromZone), {&cm}, zone(player, toZone), 0, 0),
                          Response::RespOk);
                for (Server_Card *c : zone(player, toZone)->getCards()) {
                    if (!before.contains(c)) {
                        return c;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString() << " in " << fromZone;
        return nullptr;
    }

    Response::ResponseCode nextTurn(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_NextTurn::ext);
        GameEventStorage ges;
        return player->processGameCommand(command, rc, ges);
    }

    /// The player whose turn it is.
    Server_Player *active() const
    {
        return qobject_cast<Server_Player *>(game->getPlayers().value(game->getActivePlayer()));
    }

    Response::ResponseCode setPhase(Server_Player *player, int phase)
    {
        GameCommand command;
        command.MutableExtension(Command_SetActivePhase::ext)->set_phase(phase);
        GameEventStorage ges;
        return player->processGameCommand(command, rc, ges);
    }

    /// A combat where @p attacker (of @p attackerPlayer) is blocked by @p blocker (of @p blockerPlayer).
    void
    noteBlock(Server_Player *attackerPlayer, Server_Card *attacker, Server_Player *blockerPlayer, Server_Card *blocker)
    {
        CombatAttack attack;
        attack.attackerPlayerId = attackerPlayer->getPlayerId();
        attack.attackerCardId = attacker->getId();
        attack.defenderPlayerId = blockerPlayer->getPlayerId();
        attack.blockers.append({blockerPlayer->getPlayerId(), blocker->getId()});
        game->getCombat().setAttacks({attack});
        game->noteBlocksLocked(true);
    }
};

} // namespace

// ---- DamageDone: ValidTarget$ Player.attackedYouTheirLastTurn ------------------------------------------------

TEST(CombatHistoryDamageDone, AttackedYouTheirLastTurnParsesOnTheTargetOnly)
{
    const rules::TriggerSpec target = specOf("Mode$ DamageDone | ValidSource$ Card.Self | "
                                             "ValidTarget$ Player.attackedYouTheirLastTurn | Execute$ X");
    EXPECT_TRUE(target.unsupported.isEmpty()) << target.unsupported.join(", ").toStdString();
    EXPECT_TRUE(target.damageDone.target.attackedYouTheirLastTurn);
    EXPECT_FALSE(target.damageDone.target.attackedYouTheirLastTurnOpponent);

    const rules::TriggerSpec opponent = specOf("Mode$ DamageDone | ValidSource$ Card.Self | "
                                               "ValidTarget$ Opponent.attackedYouTheirLastTurn | Execute$ X");
    EXPECT_TRUE(opponent.unsupported.isEmpty()) << opponent.unsupported.join(", ").toStdString();
    EXPECT_TRUE(opponent.damageDone.target.attackedYouTheirLastTurn);
    EXPECT_TRUE(opponent.damageDone.target.attackedYouTheirLastTurnOpponent);

    // The damage source is a card, not a player: the same term there stays manual.
    EXPECT_EQ(specOf("Mode$ DamageDone | ValidSource$ Player.attackedYouTheirLastTurn | ValidTarget$ Player | "
                     "Execute$ X")
                  .unsupported,
              QStringList{"trigger-valid:ValidSource.Player.attackedYouTheirLastTurn"});
    // A player property the event can't judge is still unread (#2520 reads Player.EnchantedBy here now).
    EXPECT_EQ(specOf("Mode$ DamageDone | ValidSource$ Card.Self | ValidTarget$ Player.SomeUnreadProp | Execute$ X")
                  .unsupported,
              QStringList{"trigger-valid:ValidTarget.Player.SomeUnreadProp"});
    EXPECT_TRUE(specOf("Mode$ DamageDone | ValidSource$ Card.Self | ValidTarget$ Player.EnchantedBy | Execute$ X")
                    .unsupported.isEmpty());
}

TEST(CombatHistoryDamageDone, AttackedYouTheirLastTurnMatchesTheDamagedPlayer)
{
    const rules::TriggerSpec spec =
        specOf("Mode$ DamageDone | ValidSource$ Card.Self | ValidTarget$ Player.attackedYouTheirLastTurn | Execute$ X");
    rules::TriggerContext context;
    context.facts = creature(true, true);
    context.damageToPlayer = true;
    context.damageTargetYours = true;
    context.damageTargetAttackedYouLastTurn = true;
    EXPECT_TRUE(damageRule().matches(spec, context));
    context.damageTargetAttackedYouLastTurn = false;
    EXPECT_FALSE(damageRule().matches(spec, context));

    // The Opponent form also requires the damaged player not to be you.
    const rules::TriggerSpec opponent = specOf(
        "Mode$ DamageDone | ValidSource$ Card.Self | ValidTarget$ Opponent.attackedYouTheirLastTurn | Execute$ X");
    context.damageTargetAttackedYouLastTurn = true;
    context.damageTargetYours = true;
    EXPECT_FALSE(damageRule().matches(opponent, context));
    context.damageTargetYours = false;
    EXPECT_TRUE(damageRule().matches(opponent, context));
}

// ---- ValidSelector: attackedThisCombat <op><n> ---------------------------------------------------------------

TEST(CombatHistorySelectors, AttackedThisCombatCount)
{
    // A combat reference: refused without a caller that reads the combat state.
    EXPECT_FALSE(rules::ValidSelector::parse("Creature.attackedThisCombat GE3").isSupported());
    EXPECT_TRUE(rules::ValidSelector::parse("Creature.attackedThisCombat GE3", false, false, true).isSupported());
    for (const char *op : {"GE", "GT", "EQ", "NE", "LE", "LT"}) {
        EXPECT_TRUE(rules::ValidSelector::parse(QStringLiteral("Creature.attackedThisCombat ") + QLatin1String(op) +
                                                    QStringLiteral("3"),
                                                false, false, true)
                        .isSupported())
            << op;
    }
    // An X/SVar operand is not the literal form.
    EXPECT_FALSE(rules::ValidSelector::parse("Creature.attackedThisCombat GEX", false, false, true).isSupported());
    // The plain property is unchanged.
    EXPECT_TRUE(rules::ValidSelector::parse("Creature.attackedThisCombat", false, false, true).isSupported());

    rules::CardFacts facts;
    facts.typesKnown = true;
    facts.types = {QStringLiteral("Creature")};
    facts.attacking = true;
    const rules::ValidSelector selector =
        rules::ValidSelector::parse("Creature.attackedThisCombat GE3", false, false, true);
    facts.combat.attackersThisCombat = 3;
    EXPECT_EQ(selector.matches(facts), rules::Match::Yes);
    facts.combat.attackersThisCombat = 2;
    EXPECT_EQ(selector.matches(facts), rules::Match::No);
    // No history: unknown, never a guess.
    facts.combat.attackersThisCombat = -1;
    EXPECT_EQ(selector.matches(facts), rules::Match::Unknown);
    // A card that did not attack is not part of the combat.
    facts.combat.attackersThisCombat = 3;
    facts.attacking = false;
    EXPECT_EQ(selector.matches(facts), rules::Match::No);
}

// ---- ValidSelector: blockedOrBeenBlockedSinceYourLastUpkeep --------------------------------------------------

TEST(CombatHistorySelectors, BlockedSinceUpkeep)
{
    const rules::ValidSelector selector =
        rules::ValidSelector::parse("Creature.blockedOrBeenBlockedSinceYourLastUpkeep");
    EXPECT_TRUE(selector.isSupported());
    rules::CardFacts facts;
    facts.typesKnown = true;
    facts.types = {QStringLiteral("Creature")};
    EXPECT_EQ(selector.matches(facts), rules::Match::Unknown);
    facts.blockedSinceUpkeepKnown = true;
    EXPECT_EQ(selector.matches(facts), rules::Match::No);
    facts.blockedOrBeenBlockedSinceUpkeep = true;
    EXPECT_EQ(selector.matches(facts), rules::Match::Yes);
}

// ---- The server records --------------------------------------------------------------------------------------

TEST_F(CombatHistoryTest, AttackersThisCombatCountsDeclarations)
{
    startGame();
    Server_Player *first = active();
    ASSERT_NE(first, nullptr);
    Server_Player *second = first == players[0] ? players[1] : players[0];
    Server_Card *one = move(first, "Test Bear", ZoneNames::DECK, ZoneNames::TABLE);
    Server_Card *two = move(first, "Test Bear", ZoneNames::DECK, ZoneNames::TABLE);
    ASSERT_NE(one, nullptr);
    ASSERT_NE(two, nullptr);
    ASSERT_EQ(setPhase(first, 5), Response::RespOk); // declare attackers
    CombatAttack firstAttack;
    firstAttack.attackerPlayerId = first->getPlayerId();
    firstAttack.attackerCardId = one->getId();
    firstAttack.defenderPlayerId = second->getPlayerId();
    CombatAttack secondAttack = firstAttack;
    secondAttack.attackerCardId = two->getId();
    game->getCombat().setAttacks({firstAttack, secondAttack});
    Command_ConfirmCombat cmd;
    GameEventStorage ges;
    ASSERT_TRUE(combat::confirmCombat(game, first, server.library, cmd, ges).isEmpty());

    const auto history = game->getTurnHistory();
    EXPECT_EQ(history->attackersByCombat.value(history->combatsBegun), 2);
    const rules::CardFacts facts = serverrules::factsOf(server.library, one, true);
    EXPECT_EQ(facts.combat.attackersThisCombat, 2);
    rules::CardFacts attackingFacts = facts;
    attackingFacts.attacking = true;
    EXPECT_EQ(
        rules::ValidSelector::parse("Creature.attackedThisCombat GE3", false, false, true).matches(attackingFacts),
        rules::Match::No);
    EXPECT_EQ(
        rules::ValidSelector::parse("Creature.attackedThisCombat GE2", false, false, true).matches(attackingFacts),
        rules::Match::Yes);
}

TEST_F(CombatHistoryTest, BlocksSinceUpkeepClearsWhenThatPlayersUpkeepEnds)
{
    startGame();
    Server_Player *first = active();
    ASSERT_NE(first, nullptr);
    Server_Player *second = first == players[0] ? players[1] : players[0];
    Server_Card *attacker = move(first, "Test Bear", ZoneNames::DECK, ZoneNames::TABLE);
    Server_Card *blocker = move(second, "Test Bear", ZoneNames::DECK, ZoneNames::TABLE);
    ASSERT_NE(attacker, nullptr);
    ASSERT_NE(blocker, nullptr);
    const auto attackerKey = qMakePair(attacker->getSerial(), attacker->getZoneChanges());
    const auto blockerKey = qMakePair(blocker->getSerial(), blocker->getZoneChanges());
    // Past the upkeep, so the phases below are walked in order.
    ASSERT_EQ(setPhase(first, 8), Response::RespOk);
    noteBlock(first, attacker, second, blocker);
    {
        const auto history = game->getTurnHistory();
        EXPECT_TRUE(history->blockedSinceUpkeep.value(first->getPlayerId()).contains(attackerKey));
        EXPECT_TRUE(history->blockedSinceUpkeep.value(second->getPlayerId()).contains(blockerKey));
    }
    EXPECT_TRUE(serverrules::factsOf(server.library, attacker, true).blockedOrBeenBlockedSinceUpkeep);
    EXPECT_TRUE(serverrules::factsOf(server.library, blocker, true).blockedOrBeenBlockedSinceUpkeep);

    // The upkeep trigger still reads it; the record goes when that upkeep ends, not when it begins.
    ASSERT_EQ(setPhase(first, 1), Response::RespOk);
    EXPECT_TRUE(serverrules::factsOf(server.library, attacker, true).blockedOrBeenBlockedSinceUpkeep);
    ASSERT_EQ(setPhase(first, 2), Response::RespOk);
    EXPECT_FALSE(serverrules::factsOf(server.library, attacker, true).blockedOrBeenBlockedSinceUpkeep);
    // The other player's window is their own: it is untouched by this upkeep.
    EXPECT_TRUE(serverrules::factsOf(server.library, blocker, true).blockedOrBeenBlockedSinceUpkeep);
}

TEST_F(CombatHistoryTest, BlocksSinceUpkeepAreCarriedIntoTheNextTurn)
{
    startGame();
    Server_Player *first = active();
    ASSERT_NE(first, nullptr);
    Server_Player *second = first == players[0] ? players[1] : players[0];
    Server_Card *attacker = move(first, "Test Bear", ZoneNames::DECK, ZoneNames::TABLE);
    Server_Card *blocker = move(second, "Test Bear", ZoneNames::DECK, ZoneNames::TABLE);
    ASSERT_NE(attacker, nullptr);
    ASSERT_NE(blocker, nullptr);
    const auto attackerKey = qMakePair(attacker->getSerial(), attacker->getZoneChanges());
    ASSERT_EQ(setPhase(first, 8), Response::RespOk);
    noteBlock(first, attacker, second, blocker);
    ASSERT_EQ(nextTurn(first), Response::RespOk);
    // The record outlives the turn that made it.
    EXPECT_TRUE(game->getTurnHistory()->blockedSinceUpkeep.value(first->getPlayerId()).contains(attackerKey));
    EXPECT_TRUE(serverrules::factsOf(server.library, attacker, true).blockedOrBeenBlockedSinceUpkeep);
}

TEST_F(CombatHistoryTest, TurnEndingInUpkeepClearsTheUpkeepingPlayersWindow)
{
    startGame();
    Server_Player *first = active();
    ASSERT_NE(first, nullptr);
    Server_Player *second = first == players[0] ? players[1] : players[0];
    Server_Card *attacker = move(first, "Test Bear", ZoneNames::DECK, ZoneNames::TABLE);
    Server_Card *blocker = move(second, "Test Bear", ZoneNames::DECK, ZoneNames::TABLE);
    ASSERT_NE(attacker, nullptr);
    ASSERT_NE(blocker, nullptr);
    const auto attackerKey = qMakePair(attacker->getSerial(), attacker->getZoneChanges());
    const auto blockerKey = qMakePair(blocker->getSerial(), blocker->getZoneChanges());
    ASSERT_EQ(setPhase(first, 8), Response::RespOk);
    noteBlock(first, attacker, second, blocker);
    ASSERT_EQ(setPhase(first, 1), Response::RespOk);
    // A turn that ends during its upkeep (a concession, or an end-the-turn effect): the incoming player is made
    // active before the phase moves on, but the upkeep that ends is the outgoing player's.
    game->nextTurn();
    const auto history = game->getTurnHistory();
    EXPECT_FALSE(history->blockedSinceUpkeep.value(first->getPlayerId()).contains(attackerKey));
    EXPECT_TRUE(history->blockedSinceUpkeep.value(second->getPlayerId()).contains(blockerKey));
}

TEST_F(CombatHistoryTest, UnconfirmedAttackersAreCountedOnce)
{
    startGame();
    Server_Player *first = active();
    ASSERT_NE(first, nullptr);
    Server_Player *second = first == players[0] ? players[1] : players[0];
    Server_Card *bear = move(first, "Test Bear", ZoneNames::DECK, ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    ASSERT_EQ(setPhase(first, 5), Response::RespOk); // declare attackers
    CombatAttack attack;
    attack.attackerPlayerId = first->getPlayerId();
    attack.attackerCardId = bear->getId();
    attack.defenderPlayerId = second->getPlayerId();
    game->getCombat().setAttacks({attack});
    const auto count = [this] {
        const auto history = game->getTurnHistory();
        return history->attackersByCombat.value(history->combatsBegun, 0);
    };
    Command_ConfirmCombat cmd;
    GameEventStorage ges;
    EXPECT_TRUE(combat::confirmCombat(game, first, server.library, cmd, ges).isEmpty());
    EXPECT_EQ(count(), 1);
    cmd.set_unconfirm(true);
    GameEventStorage undoGes;
    EXPECT_TRUE(combat::confirmCombat(game, first, server.library, cmd, undoGes).isEmpty());
    EXPECT_EQ(count(), 0);
    // Re-confirming offers the Attacks event again: one attacker, not two.
    cmd.set_unconfirm(false);
    GameEventStorage redoGes;
    EXPECT_TRUE(combat::confirmCombat(game, first, server.library, cmd, redoGes).isEmpty());
    EXPECT_EQ(count(), 1);
}

TEST_F(CombatHistoryTest, UnconfirmedBlocksAreUnrecorded)
{
    startGame();
    Server_Card *attacker = move(players[1], "Test Bear", ZoneNames::DECK, ZoneNames::TABLE);
    Server_Card *blocker = move(players[0], "Test Bear", ZoneNames::DECK, ZoneNames::TABLE);
    ASSERT_NE(attacker, nullptr);
    ASSERT_NE(blocker, nullptr);
    noteBlock(players[1], attacker, players[0], blocker);
    EXPECT_FALSE(game->getTurnHistory()->blockedSinceUpkeep.isEmpty());
    game->noteBlocksLocked(false);
    EXPECT_TRUE(game->getTurnHistory()->blockedSinceUpkeep.isEmpty());
}
