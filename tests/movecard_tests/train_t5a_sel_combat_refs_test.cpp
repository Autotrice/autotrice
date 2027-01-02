/** @file train_t5a_sel_combat_refs_test.cpp
 *  @brief The combat-reference selector forms (`attacking <player spec>`, `IsGoaded`,
 *         `enlisted`, `attackingAlone`, `blockingAlone`, ...) are accepted only where the call site sets
 *         allowCombatRefs, and the server fills the attack's defender and the alone facts they read.
 *         Made-up cards only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_buff_store.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_cast_restrictions.h"
#include "game/server_combat.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_rules_support.h"
#include "game/server_turn_service.h"
#include "movecard_test_fixture.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/player_spec.h>
#include <libcockatrice/rules/valid_selector.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (every grouped movecard test links it).

using namespace rules;

namespace
{

const char *kScripts[][2] = {
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"goblin", "Name:Test Goblin\nManaCost:R\nTypes:Creature Goblin\nPT:1/1\n"},
    // An activated pump with the "creatures attacking your opponents" clause.
    {"drummer", "Name:Test Drummer\nManaCost:2\nTypes:Artifact\n"
                "A:AB$ PumpAll | Cost$ 0 | ValidCards$ Creature.attacking Opponent | NumAtt$ +1 | NumDef$ +1\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 27; ++i) {
        deck.addCard("Test Bear", "main");
    }
    deck.addCard("Test Goblin", "main");
    deck.addCard("Test Drummer", "main");
    return deck.writeToString_Native().toStdString();
}

CardFacts creatureFacts()
{
    CardFacts f;
    f.typesKnown = true;
    f.types = {"Creature"};
    return f;
}

/// A selector as a call site that reads combat parses it.
ValidSelector combatSelector(const char *text)
{
    return ValidSelector::parse(QString::fromLatin1(text), {.allowCombatRefs = true});
}

Match test(const char *selector, const CardFacts &facts)
{
    return combatSelector(selector).matches(facts);
}

using movecard_test::QuietRng;

using movecard_test::QuietUserInterface;

class ScriptedServer : public FakeServer
{
public:
    CardScriptLibrary library;
    const CardScriptLibrary *getCardScriptLibrary() const override
    {
        return &library;
    }
};

class TrainT5aSelCombatRefsTest
    : public movecard_test::MoveCardTestBase<3, QuietRng, QuietUserInterface, ScriptedServer>
{
protected:
    void SetUp() override
    {
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        MoveCardTestBase::SetUp();
    }

    void startGame()
    {
        startSeatedGame({.deck = makeDeck()});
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

    /// Puts @p card into the combat as an attacker of @p defender; @p blockers are declared for it when settled.
    void attack(Server_Card *card, int defender, const QList<Server_Card *> &blockers = {}, bool settled = true)
    {
        card->setAttacking(true);
        CombatAttack a;
        a.attackerPlayerId = card->getZone()->getPlayer()->getPlayerId();
        a.attackerCardId = card->getId();
        a.defenderPlayerId = defender;
        for (Server_Card *b : blockers) {
            a.blockers.append({b->getZone()->getPlayer()->getPlayerId(), b->getId()});
        }
        a.blocked = !blockers.isEmpty();
        game->getCombat().setAttack(a);
        game->getCombat().setBlockersConfirmed(settled);
    }

    CardFacts relations(Server_Card *card, Server_Player *you, const QList<Server_Card *> *remembered = nullptr)
    {
        CardFacts facts = serverrules::factsOf(server.library, card, you && card->getZone()->getPlayer() == you);
        serverrules::fillCombatRelations(facts, card, nullptr, nullptr, game->getCombat(), you, remembered);
        return facts;
    }
};

} // namespace

// Every combat-reference form is refused by default and accepted where the call site opts in, so an
// ability reading them anywhere else stays manual.
TEST(CombatRefsParse, GatedByTheCallSite)
{
    const char *gated[] = {"Creature.IsGoaded",
                           "Creature.enlisted",
                           "Creature.enlistedThisCombat",
                           "Creature.attackersBandedWith",
                           "Creature.attackingAlone",
                           "Creature.blockingAlone",
                           "Creature.hadToAttackThisCombat",
                           "Creature.TriggeredAttackers",
                           "Creature.NotDefinedTriggeredAttackers",
                           "Creature.attackingSame",
                           "Creature.attackingYouOrYourPW",
                           "Creature.blockedBySourceThisTurn",
                           "Creature.blockedByThisTurn",
                           "Creature.gotBlockedThisTurn",
                           "Creature.attackedYouThisTurn",
                           "Creature.attacking Opponent",
                           "Creature.attacking Player",
                           "Creature.attacking You",
                           "Creature.attacking TriggeredDefender",
                           "Creature.attacking TriggeredAttackedTarget",
                           "Creature.!attacking Opponent",
                           "Creature.blockingValid Goblin",
                           "Creature.blockedByValidThisTurn Creature.Legendary"};
    for (const char *form : gated) {
        EXPECT_FALSE(ValidSelector::parse(form).isSupported()) << form;
        EXPECT_TRUE(combatSelector(form).isSupported()) << form;
    }
}

// A player form the facts cannot name is refused even with the opt-in: it would answer Unknown forever.
// EnchantedPlayer is nameable (the source's enchanted player), so RememberedController stands in for it.
TEST(CombatRefsParse, UnnameablePlayerFormStaysUnsupported)
{
    EXPECT_TRUE(combatSelector("Creature.attacking EnchantedPlayer").isSupported());
    for (const char *form : {"Creature.attacking RememberedController", "Creature.attacking BogusPlayer",
                             "Creature.blockingValid Creature.nonPurple"}) {
        EXPECT_FALSE(combatSelector(form).isSupported()) << form;
    }
    // TargetSpec and the SVar entry point forward the same opt-in.
    EXPECT_FALSE(TargetSpec::parse("Creature.attacking Opponent").isSupported());
    EXPECT_TRUE(TargetSpec::parse("Creature.attacking Opponent", false, true).isSupported());
    EXPECT_TRUE(ValidSelector::unsupportedWithSVars("Creature.IsGoaded", nullptr, true).isEmpty());
}

// `attacking <player spec>`: the attack's defender decides, and a player the facts don't name is Unknown, never No.
TEST(CombatRefsMatch, AttackingPlayerForms)
{
    CardFacts f = creatureFacts();
    EXPECT_EQ(test("Creature.attacking Player", f), Match::No);
    f.attacking = true;
    EXPECT_EQ(test("Creature.attacking Player", f), Match::Yes);
    EXPECT_EQ(test("Creature.attacking Opponent", f), Match::Unknown); // no defender read
    f.attackingYouKnown = true;
    f.attackingYou = false;
    EXPECT_EQ(test("Creature.attacking Opponent", f), Match::Yes);
    EXPECT_EQ(test("Creature.attacking You", f), Match::No);
    f.attackingYou = true;
    EXPECT_EQ(test("Creature.attacking Opponent", f), Match::No);
    EXPECT_EQ(test("Creature.attacking You", f), Match::Yes);

    f.mutableCold().ownedBy.chosen = 7;
    EXPECT_EQ(test("Creature.attacking ChosenPlayer", f), Match::Unknown);
    f.combat.attackingDefenderKnown = true;
    f.combat.attackingDefenderId = 7;
    EXPECT_EQ(test("Creature.attacking ChosenPlayer", f), Match::Yes);
    f.combat.attackingDefenderId = 9;
    EXPECT_EQ(test("Creature.attacking ChosenPlayer", f), Match::No);
    EXPECT_EQ(test("Creature.!attacking ChosenPlayer", f), Match::Yes);
    f.mutableCold().ownedBy.triggeredDefender = 9;
    EXPECT_EQ(test("Creature.attacking TriggeredDefender", f), Match::Yes);
    EXPECT_EQ(test("Creature.attacking TriggeredAttackedTarget", f), Match::Yes);
    f.mutableCold().ownedBy.triggeredDefender = -1;
    EXPECT_EQ(test("Creature.attacking TriggeredDefender", f), Match::Unknown);
    // Not attacking is a firm No for every player form.
    f.attacking = false;
    EXPECT_EQ(test("Creature.attacking ChosenPlayer", f), Match::No);
}

// The designations and the alone/band facts are Unknown unless the caller filled them.
TEST(CombatRefsMatch, DesignationsAndAlone)
{
    CardFacts f = creatureFacts();
    for (const char *form :
         {"Creature.IsGoaded", "Creature.enlisted", "Creature.enlistedThisCombat", "Creature.attackersBandedWith",
          "Creature.attackingAlone", "Creature.blockingAlone", "Creature.hadToAttackThisCombat",
          "Creature.TriggeredAttackers", "Creature.NotDefinedTriggeredAttackers", "Creature.attackedYouThisTurn"}) {
        EXPECT_EQ(test(form, f), Match::Unknown) << form;
    }
    f.combat.goadedKnown = true;
    EXPECT_EQ(test("Creature.IsGoaded", f), Match::No);
    f.combat.goaded = true;
    EXPECT_EQ(test("Creature.IsGoaded", f), Match::Yes);
    f.combat.enlistedKnown = true;
    EXPECT_EQ(test("Creature.enlisted", f), Match::No);
    f.combat.enlistedThisCombat = true;
    EXPECT_EQ(test("Creature.enlistedThisCombat", f), Match::Yes);
    f.combat.bandedWithSourceKnown = true;
    f.combat.bandedWithSource = true;
    EXPECT_EQ(test("Creature.attackersBandedWith", f), Match::Yes);
    f.combat.attackingAloneKnown = true;
    EXPECT_EQ(test("Creature.attackingAlone", f), Match::No);
    f.combat.attackingAlone = true;
    EXPECT_EQ(test("Creature.attackingAlone", f), Match::Yes);
    f.combat.blockingAloneKnown = true;
    f.combat.blockingAlone = true;
    EXPECT_EQ(test("Creature.blockingAlone", f), Match::Yes);
    f.combat.hadToAttackKnown = true;
    f.combat.hadToAttackThisCombat = true;
    EXPECT_EQ(test("Creature.hadToAttackThisCombat", f), Match::Yes);
    f.combat.triggeredAttackersKnown = true;
    EXPECT_EQ(test("Creature.TriggeredAttackers", f), Match::No);
    EXPECT_EQ(test("Creature.NotDefinedTriggeredAttackers", f), Match::Yes);
    f.combat.isTriggeredAttacker = true;
    EXPECT_EQ(test("Creature.TriggeredAttackers", f), Match::Yes);
    EXPECT_EQ(test("Creature.NotDefinedTriggeredAttackers", f), Match::No);
    f.combat.attackedYouThisTurnKnown = true;
    f.combat.attackedYouThisTurn = true;
    EXPECT_EQ(test("Creature.attackedYouThisTurn", f), Match::Yes);
    // Unknown until the caller reads the combat (attackingSame) or the turn's attacks (attackedBattleThisTurn).
    EXPECT_EQ(test("Creature.attackingSame", f), Match::Unknown);
    EXPECT_EQ(test("Creature.attackedBattleThisTurn", f), Match::Unknown);
}

// The block aliases read the references the existing facts carry; a nested blocker selector only says "not blocking".
TEST(CombatRefsMatch, BlockForms)
{
    CardFacts f = creatureFacts();
    f.blockedBySourceKnown = true;
    f.blockedBySource = true;
    EXPECT_EQ(test("Creature.blockedBySourceThisTurn", f), Match::Yes);
    f.blockedThisTurnKnown = true;
    f.blockedThisTurn = true;
    EXPECT_EQ(test("Creature.blockedByThisTurn", f), Match::Yes);
    f.blockedKnown = true;
    f.blocked = true;
    EXPECT_EQ(test("Creature.gotBlockedThisTurn", f), Match::Yes);
    f.blocked = false;
    EXPECT_EQ(test("Creature.gotBlockedThisTurn", f), Match::No);

    EXPECT_EQ(test("Creature.blockingValid Goblin", f), Match::Unknown); // blocking not read
    f.blockingKnown = true;
    EXPECT_EQ(test("Creature.blockingValid Goblin", f), Match::No); // not blocking at all
    f.blocking = true;
    EXPECT_EQ(test("Creature.blockingValid Goblin", f), Match::Unknown); // the blocked card's facts are absent
    EXPECT_EQ(test("Creature.blockedByValidThisTurn Creature.Legendary", f), Match::No);
    f.blockedKnown = false;
    EXPECT_EQ(test("Creature.blockedByValidThisTurn Creature.Legendary", f), Match::Unknown);
}

TEST_F(TrainT5aSelCombatRefsTest, AttackFactsFollowTheDefender)
{
    startGame();
    Server_Card *toYou = put(players[1], "Test Bear");
    Server_Card *toOther = put(players[1], "Test Bear");
    Server_Card *idle = put(players[1], "Test Bear");
    ASSERT_TRUE(toYou && toOther && idle);
    attack(toYou, players[0]->getPlayerId());
    attack(toOther, players[2]->getPlayerId());
    EXPECT_EQ(test("Creature.attacking You", relations(toYou, players[0])), Match::Yes);
    EXPECT_EQ(test("Creature.attacking Opponent", relations(toYou, players[0])), Match::No);
    EXPECT_EQ(test("Creature.attacking Opponent", relations(toOther, players[0])), Match::Yes);
    EXPECT_EQ(test("Creature.attacking Player", relations(toOther, players[0])), Match::Yes);
    EXPECT_EQ(test("Creature.attacking Player", relations(idle, players[0])), Match::No);
    EXPECT_EQ(test("Creature.attacking Opponent", relations(idle, players[0])), Match::No);
    EXPECT_EQ(test("Creature.attacking You", relations(idle, players[0])), Match::No);
    EXPECT_EQ(test("Creature.!attacking Opponent", relations(idle, players[0])), Match::Yes);
    // attackingAlone: another attacker of the same controller means no.
    EXPECT_EQ(test("Creature.attackingAlone", relations(toYou, players[0])), Match::No);
    game->getCombat().setAttacks({});
    attack(toYou, players[0]->getPlayerId());
    EXPECT_EQ(test("Creature.attackingAlone", relations(toYou, players[0])), Match::Yes);
}

TEST_F(TrainT5aSelCombatRefsTest, PumpAllOfAttackingOpponentSkipsIdleCreatures)
{
    startGame();
    Server_Card *drummer = put(players[0], "Test Drummer");
    Server_Card *attacking = put(players[0], "Test Bear");
    Server_Card *ownIdle = put(players[0], "Test Bear");
    Server_Card *otherIdle = put(players[1], "Test Bear");
    ASSERT_TRUE(drummer && attacking && ownIdle && otherIdle);
    attack(attacking, players[1]->getPlayerId());

    ResponseContainer rc(0);
    GameEventStorage ges;
    Command_ActivateAbility activate;
    activate.set_card_id(drummer->getId());
    activate.set_ability_index(0);
    ASSERT_EQ(players[0]->cmdActivateAbility(activate, rc, ges), Response::RespOk);
    Command_ResolveCard resolve;
    resolve.set_card_id(zone(players[0], ZoneNames::STACK)->getCards().last()->getId());
    ASSERT_EQ(players[0]->cmdResolveCard(resolve, rc, ges), Response::RespOk);
    ges.sendToGame(game);

    EXPECT_EQ(game->buffs().eotSummaryOf(players[0]->getPlayerId(), attacking->getId()), QStringLiteral("+1/+1"));
    EXPECT_TRUE(game->buffs().eotSummaryOf(players[0]->getPlayerId(), ownIdle->getId()).isEmpty());
    EXPECT_TRUE(game->buffs().eotSummaryOf(players[1]->getPlayerId(), otherIdle->getId()).isEmpty());
}

TEST_F(TrainT5aSelCombatRefsTest, BlockingAloneAndBlockedFacts)
{
    startGame();
    Server_Card *attacker = put(players[0], "Test Bear");
    Server_Card *b1 = put(players[1], "Test Bear");
    Server_Card *b2 = put(players[1], "Test Bear");
    Server_Card *bystander = put(players[1], "Test Bear");
    ASSERT_TRUE(attacker && b1 && b2 && bystander);
    attack(attacker, players[1]->getPlayerId(), {b1});
    EXPECT_EQ(test("Creature.blockingAlone", relations(b1, players[1])), Match::Yes);
    EXPECT_EQ(test("Creature.blockingAlone", relations(bystander, players[1])), Match::No);
    EXPECT_EQ(test("Creature.gotBlockedThisTurn", relations(attacker, players[1])), Match::Yes);
    game->getCombat().setAttacks({});
    attack(attacker, players[1]->getPlayerId(), {b1, b2});
    EXPECT_EQ(test("Creature.blockingAlone", relations(b1, players[1])), Match::No);
}

TEST_F(TrainT5aSelCombatRefsTest, AttackedYouThisTurnComesFromTheAttackRecord)
{
    startGame();
    game->turn().setActivePhase(5); // combat
    Server_Card *attacker = put(players[0], "Test Bear");
    ASSERT_TRUE(attacker);
    ResponseContainer rc(0);
    Command_DeclareAttacker declare;
    declare.set_card_id(attacker->getId());
    declare.set_defender_player_id(players[1]->getPlayerId());
    declare.set_defender_card_id(-1);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdDeclareAttacker(declare, rc, ges), Response::RespOk);
    ges.sendToGame(game);
    EXPECT_EQ(test("Creature.attackedYouThisTurn", relations(attacker, players[1])), Match::Yes);
    EXPECT_EQ(test("Creature.attackedYouThisTurn", relations(attacker, players[2])), Match::No);
    // attacking <player> sees the declared defender too, from each player's side.
    EXPECT_EQ(test("Creature.attacking Opponent", relations(attacker, players[2])), Match::Yes);
    EXPECT_EQ(test("Creature.attacking You", relations(attacker, players[1])), Match::Yes);
    EXPECT_EQ(test("Creature.attacking You", relations(attacker, players[2])), Match::No);
}

// #4358: attackingSame compares the two attacks' defenders.
TEST_F(TrainT5aSelCombatRefsTest, AttackingSameComparesDefenders)
{
    startGame();
    Server_Card *source = put(players[0], "Test Bear");
    Server_Card *same = put(players[0], "Test Bear");
    Server_Card *elsewhere = put(players[0], "Test Bear");
    ASSERT_TRUE(source && same && elsewhere);
    attack(source, players[1]->getPlayerId());
    attack(same, players[1]->getPlayerId());
    attack(elsewhere, players[2]->getPlayerId());
    auto answer = [&](Server_Card *card) {
        CardFacts facts = serverrules::factsOf(server.library, card, true);
        serverrules::fillCombatRelations(facts, card, source, nullptr, game->getCombat(), players[0], nullptr);
        return test("Creature.attackingSame", facts);
    };
    EXPECT_EQ(answer(same), Match::Yes);
    EXPECT_EQ(answer(elsewhere), Match::No);
}

// #4358: the block partner selectors judge the creatures on the other side of the block.
TEST_F(TrainT5aSelCombatRefsTest, BlockPartnerSelectorsJudgeThePartners)
{
    startGame();
    Server_Card *goblin = put(players[0], "Test Goblin");
    Server_Card *blocker = put(players[1], "Test Bear");
    Server_Card *bystander = put(players[1], "Test Bear");
    ASSERT_TRUE(goblin && blocker && bystander);
    attack(goblin, players[1]->getPlayerId(), {blocker});
    EXPECT_EQ(test("Creature.blockingValid Goblin", relations(blocker, players[1])), Match::Yes);
    EXPECT_EQ(test("Creature.blockingValid Creature.Elf", relations(blocker, players[1])), Match::No);
    EXPECT_EQ(test("Creature.blockingValid Goblin", relations(bystander, players[1])), Match::No);
    EXPECT_EQ(test("Creature.blockedByValidThisTurn Bear", relations(goblin, players[0])), Match::Yes);
    EXPECT_EQ(test("Creature.blockedByValidThisTurn Goblin", relations(goblin, players[0])), Match::No);
}

// #4358: PlayerTurn$ / OpponentTurn$ on a spell line gate the cast.
TEST_F(TrainT5aSelCombatRefsTest, SpellTurnKeysGateTheCast)
{
    server.library.addScript("mine", "Name:Test Mine\nManaCost:no cost\nTypes:Instant\n"
                                     "A:SP$ GainLife | LifeAmount$ 1 | PlayerTurn$ True\n");
    server.library.addScript("theirs", "Name:Test Theirs\nManaCost:no cost\nTypes:Instant\n"
                                       "A:SP$ GainLife | LifeAmount$ 1 | OpponentTurn$ True\n");
    startGame();
    Server_Card mine({QStringLiteral("Test Mine"), QString()}, 900, 0, 0, zone(players[0], ZoneNames::HAND));
    Server_Card theirs({QStringLiteral("Test Theirs"), QString()}, 901, 0, 0, zone(players[0], ZoneNames::HAND));
    game->turn().setActivePlayer(players[0]->getPlayerId());
    const int me = players[0]->getPlayerId();
    EXPECT_TRUE(serverrules::castTimingRefusal(game, server.library, me, &mine).isEmpty());
    EXPECT_FALSE(serverrules::castTimingRefusal(game, server.library, me, &theirs).isEmpty());
    game->turn().setActivePlayer(players[1]->getPlayerId());
    EXPECT_FALSE(serverrules::castTimingRefusal(game, server.library, me, &mine).isEmpty());
    EXPECT_TRUE(serverrules::castTimingRefusal(game, server.library, me, &theirs).isEmpty());
}
