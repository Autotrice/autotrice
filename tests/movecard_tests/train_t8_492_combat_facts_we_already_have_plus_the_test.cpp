/** @file train_t8_492_combat_facts_we_already_have_plus_the_test.cpp
 *  @brief t8-492: firstTurnControlled means "came under control this turn", the LKI "attacking you" spelling,
 *         ValidAll over combat facts, damage taken last turn, wasAttackedThisTurnBy and MustAttack's
 *         AffectedZone$ Battlefield. Made-up scripts and facts only.
 *  @ingroup Tests
 */

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/combat_restriction.h>
#include <libcockatrice/rules/count_expr.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/turn_history.h>
#include <libcockatrice/rules/trigger_mode.h>
#include <libcockatrice/rules/trigger_spec.h>
#include <libcockatrice/rules/valid_selector.h>
#include <libcockatrice/rng/rng_abstract.h>

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_combat.h"
#include "game/server_eval_cache.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_rules_support.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

#include <memory>

using namespace rules;

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{

CardFacts creature(const QStringList &types)
{
    CardFacts card;
    card.typesKnown = true;
    card.types = types;
    return card;
}

} // namespace

// ------------------------------------------------------------------ firstTurnControlled

TEST(T8_492CombatFacts, FirstTurnControlledMeansCameUnderControlThisTurn)
{
    const ValidSelector plain = ValidSelector::parse(QStringLiteral("Creature.firstTurnControlled"));
    const ValidSelector negated = ValidSelector::parse(QStringLiteral("Creature.!firstTurnControlled"));
    ASSERT_TRUE(plain.isSupported());
    ASSERT_TRUE(negated.isSupported());

    CardFacts bear = creature({QStringLiteral("Creature"), QStringLiteral("Bear")});
    EXPECT_EQ(plain.matches(bear), Match::Unknown);

    bear.controlledSinceTurnKnown = true;
    // Summoning sick: it came under its controller's control this turn, so firstTurnControlled holds.
    bear.controlledSinceTurnStart = false;
    EXPECT_EQ(plain.matches(bear), Match::Yes);
    EXPECT_EQ(negated.matches(bear), Match::No);

    // Controlled since the turn began: it did not come under control this turn.
    bear.controlledSinceTurnStart = true;
    EXPECT_EQ(plain.matches(bear), Match::No);
    EXPECT_EQ(negated.matches(bear), Match::Yes);
}

// ------------------------------------------------------------------ attackingYouOrYourPWLKI

TEST(T8_492CombatFacts, AttackingYouOrYourPWLKIReadsTheSameFact)
{
    const ValidSelector plain =
        ValidSelector::parse(QStringLiteral("Creature.attackingYouOrYourPW"), false, false, true);
    const ValidSelector lki =
        ValidSelector::parse(QStringLiteral("Creature.attackingYouOrYourPWLKI"), false, false, true);
    ASSERT_TRUE(plain.isSupported());
    ASSERT_TRUE(lki.isSupported());

    CardFacts attacker = creature({QStringLiteral("Creature")});
    attacker.attacking = true;
    attacker.attackingYouKnown = true;
    attacker.attackingYou = true;
    EXPECT_EQ(plain.matches(attacker), Match::Yes);
    attacker.attackingYouLkiKnown = true;
    attacker.attackingYouLki = true;
    EXPECT_EQ(lki.matches(attacker), Match::Yes);
    // plain still reads the live fact, which is unchanged: attackingYou is still true.
    EXPECT_EQ(plain.matches(attacker), Match::Yes);
    // Now simulate the creature leaving combat: attackingYou becomes false but LKI stays true.
    attacker.attackingYou = false;
    EXPECT_EQ(plain.matches(attacker), Match::No);
    EXPECT_EQ(lki.matches(attacker), Match::Yes);
    attacker.attackingYouLki = false;
    EXPECT_EQ(plain.matches(attacker), Match::No);
    EXPECT_EQ(lki.matches(attacker), Match::No);

    attacker.attackingYouLkiKnown = false;
    EXPECT_EQ(lki.matches(attacker), Match::Unknown);
    attacker.attackingYouKnown = false;
    EXPECT_EQ(plain.matches(attacker), Match::Unknown);
    EXPECT_EQ(lki.matches(attacker), Match::Unknown);
}

// ------------------------------------------------------------------ ValidAll over combat facts

TEST(T8_492CombatFacts, ValidAllLeavesOutHandAndLibraryForCombatSelectors)
{
    const CountExpr count = CountExpr::parse(QStringLiteral("Count$ValidAll Creature.attackingYouOrYourPWLKI"), {});
    ASSERT_TRUE(count.isSupported());

    BoardView board;
    board.viewerId = 0;
    board.opponentIds = {1};
    CardFacts attacker = creature({QStringLiteral("Creature")});
    attacker.attackingYouLkiKnown = true;
    attacker.attackingYouLki = true;
    attacker.youControl = true;
    attacker.attacking = true;
    attacker.attackingYouKnown = true;
    attacker.attackingYou = true;
    board.battlefield = {attacker};
    board.commandKnown = true;
    board.exileKnown = true;
    // The caster's hand and library hold cards whose combat references are unreadable: nothing there is in combat,
    // so a combat selector must not make the count manual.
    CardFacts inHand = creature({QStringLiteral("Creature")});
    inHand.offBattlefield = true;
    board.yourHand = QList<CardFacts>{inHand};
    board.yourLibrary = QList<CardFacts>{inHand};

    EXPECT_EQ(count.evaluate(board), std::optional<int>(1));
}

TEST(T8_492CombatFacts, ValidAllStillKeepsTheHandGuardForOrdinarySelectors)
{
    // A selector that could match another player's hidden cards still stays manual.
    const CountExpr count = CountExpr::parse(QStringLiteral("Count$ValidAll Creature.OppCtrl"), {});
    EXPECT_FALSE(count.isSupported());
}

TEST(T8_492CombatFacts, ValidAllKeepsHandAndLibraryForNegatedCombatSelectors)
{
    // `!attacking` matches every non-attacking card, hand and library included: the zones must not be dropped.
    const CountExpr count = CountExpr::parse(QStringLiteral("Count$ValidAll Creature.!attacking+YouCtrl"), {});
    ASSERT_TRUE(count.isSupported());

    BoardView board;
    board.viewerId = 0;
    board.opponentIds = {1};
    board.commandKnown = true;
    board.exileKnown = true;
    CardFacts attacker = creature({QStringLiteral("Creature")});
    attacker.youControl = true;
    attacker.attacking = true;
    attacker.attackingYouKnown = true;
    attacker.attackingYou = true;
    board.battlefield = {attacker};
    CardFacts inHand = creature({QStringLiteral("Creature")});
    inHand.youControl = true;
    inHand.offBattlefield = true;
    board.yourHand = QList<CardFacts>{inHand};
    board.yourLibrary = QList<CardFacts>{};

    EXPECT_EQ(count.evaluate(board), std::optional<int>(1)) << "the hand card is not attacking, the attacker is";

    // Without a caster-limited selector the guard stays: another player's hidden cards can't be judged.
    EXPECT_FALSE(CountExpr::parse(QStringLiteral("Count$ValidAll Creature.!attacking"), {}).isSupported());
}

// ------------------------------------------------------------------ damage taken last turn

TEST(T8_492CombatFacts, DamageTakenLastTurnReadsTheCarriedHistory)
{
    const CountExpr count =
        CountExpr::parse(QStringLiteral("PlayerCountOpponents$HasPropertywasDealtDamageLastTurn"), {});
    ASSERT_TRUE(count.isSupported());
    const CountExpr combat =
        CountExpr::parse(QStringLiteral("PlayerCountOpponents$HasPropertywasDealtCombatDamageLastTurn"), {});
    ASSERT_TRUE(combat.isSupported());

    auto history = std::make_shared<TurnHistory>();
    history->damageTakenLastTurn = {{0, 5}, {1, 2}, {2, 3}};
    history->combatDamageTakenLastTurn = {{0, 4}, {1, 1}, {2, 0}};
    // This turn's damage is different and must not be read.
    history->damageTaken = {{0, 7}, {1, 6}, {2, 6}};
    history->combatDamageTaken = {{0, 7}, {1, 6}, {2, 6}};

    BoardView board;
    board.viewerId = 0;
    board.opponentIds = {1, 2};
    board.turnHistory = history;
    EXPECT_EQ(count.evaluate(board), std::optional<int>(2));
    EXPECT_EQ(combat.evaluate(board), std::optional<int>(1));

    // A first turn has no last turn: the carried maps are empty and the count is 0, not this turn's total.
    auto fresh = std::make_shared<TurnHistory>();
    fresh->damageTaken = {{1, 6}};
    board.turnHistory = fresh;
    EXPECT_EQ(count.evaluate(board), std::optional<int>(0));
}

// ------------------------------------------------------------------ MustAttack AffectedZone

TEST(T8_492CombatFacts, MustAttackReadsAffectedZoneBattlefield)
{
    const CombatRestriction battlefield = CombatRestriction::parse(ScriptAbility::parse(
        QStringLiteral("Mode$ MustAttack | ValidCreature$ Creature | MustAttack$ Player | AffectedZone$ Battlefield")));
    EXPECT_EQ(battlefield.kind, CombatRestriction::MustAttack);
    EXPECT_TRUE(battlefield.isSupported()) << battlefield.reasons.join(QLatin1Char(',')).toStdString();

    // Another zone is not enforced, so it keeps its reason instead of being counted automated.
    const CombatRestriction other = CombatRestriction::parse(ScriptAbility::parse(
        QStringLiteral("Mode$ MustAttack | ValidCreature$ Creature | MustAttack$ Player | AffectedZone$ Graveyard")));
    EXPECT_FALSE(other.isSupported());
}

// ------------------------------------------------------------------ a declared attacker that left combat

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

std::string makeLkiDeck()
{
    DeckList deck;
    for (int i = 0; i < 8; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (int i = 0; i < 52; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class CombatLkiTest : public ::testing::Test
{
protected:
    QuietRng testRng;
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
        server.library.addScript("bear", "Name:Test Bear\nTypes:Creature Bear\nPT:2/2\n");
        server.library.addScript("forest", "Name:Forest\nTypes:Basic Land Forest\n");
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
            cmd.set_deck(makeLkiDeck());
            GameEventStorage ges;
            ASSERT_EQ(players[i]->cmdDeckSelect(cmd, rc, ges), Response::RespOk);
            players[i]->setReadyStart(true);
        }
        QMetaObject::invokeMethod(game, "doStartGameIfReady", Qt::DirectConnection, Q_ARG(bool, false));
        ASSERT_TRUE(game->getGameStarted());
        keepAllOpeningHands(game);
    }

    static Server_Card *put(Server_Player *player, const QString &name, const char *to = ZoneNames::TABLE)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *zone = player->getZones().value(to);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() != name) {
                continue;
            }
            CardToMove move;
            move.set_card_id(i); // hidden zones address a card by position
            GameEventStorage ges;
            EXPECT_EQ(player->moveCard(ges, deck, {&move}, zone, 0, 0), Response::RespOk);
            return zone->getCards().last();
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    void declareAttack(Server_Player *who, Server_Card *card, int defender)
    {
        game->setActivePhase(combat::DECLARE_ATTACKERS_PHASE);
        Command_DeclareAttacker declareCmd;
        declareCmd.set_card_id(card->getId());
        declareCmd.set_defender_player_id(defender);
        GameEventStorage ges;
        ASSERT_EQ(who->cmdDeclareAttacker(declareCmd, rc, ges), Response::RespOk);
        ges.sendToGame(game);
        Command_ConfirmCombat confirmCmd;
        confirmCmd.set_step(Command_ConfirmCombat::ATTACKERS);
        confirmCmd.set_unconfirm(false);
        GameEventStorage confirmed;
        ASSERT_EQ(who->cmdConfirmCombat(confirmCmd, rc, confirmed), Response::RespOk);
        confirmed.sendToGame(game);
    }

    /// The bear's facts as the attacked player (the viewer) sees them.
    static CardFacts factsFor(Server_Game *game,
                              const rules::CardScriptLibrary &library,
                              Server_Player *viewer,
                              const QList<Server_Player *> &everyone,
                              Server_Card *card)
    {
        const std::shared_ptr<const BoardView> board =
            serverrules::buildBoardShared(everyone, library, viewer, card, false, false);
        for (const CardFacts &facts : board->battlefield) {
            if (facts.name == card->getName()) {
                return facts;
            }
        }
        return {};
    }
};

} // namespace

TEST_F(CombatLkiTest, AttackingYouSurvivesTheAttackerLeavingCombat)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    ASSERT_NE(bear, nullptr);
    declareAttack(players[0], bear, players[1]->getPlayerId());

    const QList<Server_Player *> everyone = {players[0], players[1]};
    // The attacked player is the viewer: the bear is attacking "you".
    const CardFacts live = factsFor(game, server.library, players[1], everyone, bear);
    EXPECT_TRUE(live.attackingYouKnown);
    EXPECT_TRUE(live.attackingYou);

    GameEventStorage ges;
    ASSERT_TRUE(combat::removeFromCombat(game, ges, players[0]->getPlayerId(), bear->getId(), false));
    ges.sendToGame(game);
    EXPECT_FALSE(bear->getAttacking());
    serverrules::invalidateActiveEvalCache(game);
    const CardFacts after = factsFor(game, server.library, players[1], everyone, bear);
    EXPECT_FALSE(after.attackingYou) << "the creature left combat so it is no longer attacking";
    EXPECT_TRUE(after.attackingYouLki) << "the turn history keeps the declared attack";
}
