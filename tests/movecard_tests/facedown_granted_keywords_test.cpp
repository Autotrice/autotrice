/** @file facedown_granted_keywords_test.cpp
 *  @brief CR 708.2a: a face-down permanent has no keywords of its own, but keywords granted from outside still apply.
 * Scripts are made-up cards in Forge syntax.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_combat.h"
#include "game/server_game.h"
#include "game/server_keyword_statics.h"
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
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_deal_combat_damage.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_declare_blocker.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/utility/zone_names.h>

namespace
{
using movecard_test::LowestRng;
using movecard_test::QuietUserInterface;
using movecard_test::ScriptedServer;

const QList<QPair<QString, QString>> kScripts = {
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\nK:Flying\nK:Deathtouch\n"},
    {"grunt", "Name:Test Grunt\nManaCost:1 R\nTypes:Creature Goblin\nPT:2/2\n"},
    {"hammer", "Name:Test Warhammer\nManaCost:3\nTypes:Artifact Equipment\n"
               "S:Mode$ Continuous | Affected$ Creature.EquippedBy | AddKeyword$ Lifelink\n"},
    {"banner", "Name:Test Banner\nManaCost:2 W\nTypes:Enchantment\n"
               "S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddKeyword$ Flying\n"},
    {"lodge", "Name:Test Lodge\nManaCost:2 W\nTypes:Enchantment\n"
              "S:Mode$ Continuous | Affected$ Creature.YouCtrl | CanBlockAmount$ 1\n"},
    {"disguiser", "Name:Test Disguiser\nManaCost:3 U\nTypes:Creature Illusion\nPT:3/3\nK:Disguise:3 U\n"},
    {"aegis", "Name:Test Aegis\nManaCost:2 W\nTypes:Enchantment\n"
              "S:Mode$ Continuous | Affected$ Creature.withFlying | AddKeyword$ Indestructible\n"},
    {"veil", "Name:Test Veil\nManaCost:2 U\nTypes:Enchantment\n"
             "S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddKeyword$ Shroud\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Bear", "Test Grunt", "Test Grunt", "Test Warhammer", "Test Banner", "Test Lodge",
                             "Test Disguiser", "Test Aegis", "Test Veil"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class FaceDownGrantedKeywordsTest
    : public movecard_test::MoveCardTestBase<2, LowestRng, QuietUserInterface, ScriptedServer>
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
        startSeatedGame({.deck = makeDeck(), .commander = false, .automate = true});
        if (HasFatalFailure()) {
            return;
        }
        ASSERT_EQ(game->turn().getActivePlayer(), 0);
    }

    static Server_Card *put(Server_Player *player, const QString &name)
    {
        Server_CardZone *table = player->getZones().value(ZoneNames::TABLE);
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            Server_CardZone *source = player->getZones().value(from);
            const QList<Server_Card *> cards = source->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() == name) {
                    const QList<Server_Card *> before = table->getCards();
                    CardToMove move;
                    move.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? i : cards[i]->getId());
                    GameEventStorage ges;
                    EXPECT_EQ(player->moveCard(ges, source, {&move}, table, 0, 0), Response::RespOk);
                    for (Server_Card *moved : table->getCards()) {
                        if (!before.contains(moved)) {
                            moved->setPT(QStringLiteral("2/2"));
                            return moved;
                        }
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    QStringList keywordsOf(const Server_Card *card)
    {
        return combatKeywordsOf(server.library, card);
    }

    /// Attacks player 1 with @p attacker unblocked and deals combat damage.
    void attackUnblocked(Server_Card *attacker)
    {
        game->turn().setActivePhase(5);
        {
            Command_DeclareAttacker cmd;
            cmd.set_card_id(attacker->getId());
            cmd.set_defender_player_id(1);
            cmd.set_defender_card_id(-1);
            ResponseContainer rc(0);
            GameEventStorage ges;
            ASSERT_EQ(players[0]->cmdDeclareAttacker(cmd, rc, ges), Response::RespOk);
        }
        {
            Command_ConfirmCombat cmd;
            cmd.set_step(Command_ConfirmCombat::ATTACKERS);
            ResponseContainer rc(0);
            GameEventStorage ges;
            ASSERT_EQ(players[0]->cmdConfirmCombat(cmd, rc, ges), Response::RespOk);
        }
        game->turn().setActivePhase(6);
        {
            Command_ConfirmCombat cmd;
            cmd.set_step(Command_ConfirmCombat::BLOCKERS);
            ResponseContainer rc(0);
            GameEventStorage ges;
            ASSERT_EQ(players[1]->cmdConfirmCombat(cmd, rc, ges), Response::RespOk);
        }
        Command_DealCombatDamage deal;
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(players[0]->cmdDealCombatDamage(deal, rc, ges), Response::RespOk);
    }
};
} // namespace

TEST_F(FaceDownGrantedKeywordsTest, AFaceDownCreatureWithNoGrantsHasNoKeywords)
{
    startGame();
    Server_Card *down = put(players[0], "Test Bear");
    ASSERT_TRUE(down);
    down->setFaceDown(true);
    EXPECT_TRUE(keywordsOf(down).isEmpty()); // not the printed Flying / Deathtouch
    const rules::CardFacts facts = serverrules::factsOf(server.library, down, true);
    EXPECT_TRUE(facts.keywords.isEmpty());
    EXPECT_TRUE(facts.keywordsKnown);
    EXPECT_FALSE(facts.keywordsIncomplete);
}

TEST_F(FaceDownGrantedKeywordsTest, AFaceDownCreatureGainsAKeywordFromAnAnthemButNotItsPrintedOnes)
{
    startGame();
    Server_Card *down = put(players[0], "Test Bear");
    ASSERT_TRUE(down);
    down->setFaceDown(true);
    put(players[0], "Test Banner");
    EXPECT_EQ(keywordsOf(down), QStringList{QStringLiteral("Flying")});
    const rules::CardFacts facts = serverrules::factsOf(server.library, down, true);
    EXPECT_TRUE(facts.keywordsKnown);
    EXPECT_EQ(facts.keywords, QStringList{QStringLiteral("Flying")});
}

TEST_F(FaceDownGrantedKeywordsTest, AFaceDownCreatureWithLifelinkEquipmentGainsLifeFromCombatDamage)
{
    startGame();
    Server_Card *down = put(players[0], "Test Bear");
    Server_Card *hammer = put(players[0], "Test Warhammer");
    ASSERT_TRUE(down && hammer);
    down->setFaceDown(true);
    hammer->setParentCard(down);
    EXPECT_EQ(keywordsOf(down), QStringList{QStringLiteral("Lifelink")});
    attackUnblocked(down);
    EXPECT_EQ(players[1]->getLifeTotal(), 38);
    EXPECT_EQ(players[0]->getLifeTotal(), 42);
}

TEST_F(FaceDownGrantedKeywordsTest, AFaceDownCreatureWithoutGrantsDealsPlainDamage)
{
    startGame();
    Server_Card *down = put(players[0], "Test Bear");
    ASSERT_TRUE(down);
    down->setFaceDown(true);
    attackUnblocked(down);
    EXPECT_EQ(players[1]->getLifeTotal(), 38);
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
}

TEST_F(FaceDownGrantedKeywordsTest, ACloakedFaceDownCreatureHasWardAndGainsGrantedKeywordsOnTop)
{
    startGame();
    Server_Card *down = put(players[0], "Test Bear");
    ASSERT_TRUE(down);
    down->setFaceDown(true);
    down->setFaceDownBy(FaceDownBy::Cloak);
    EXPECT_EQ(keywordsOf(down), QStringList{QStringLiteral("Ward:2")});
    put(players[0], "Test Banner");
    const QStringList keywords = keywordsOf(down);
    EXPECT_TRUE(keywords.contains(QStringLiteral("Ward:2")));
    EXPECT_TRUE(keywords.contains(QStringLiteral("Flying")));
    EXPECT_FALSE(keywords.contains(QStringLiteral("Deathtouch")));
}

TEST_F(FaceDownGrantedKeywordsTest, ACounterOnAFaceDownCreatureIsAddedToItsTwoByTwoBase)
{
    startGame();
    Server_Card *down = put(players[0], "Test Bear");
    ASSERT_TRUE(down);
    down->setFaceDown(true);
    down->setPT(QString());
    GameCommand command;
    auto *cmd = command.MutableExtension(Command_SetCardCounter::ext);
    cmd->set_zone(ZoneNames::TABLE);
    cmd->set_card_id(down->getId());
    cmd->set_counter_type("+1/+1");
    cmd->set_counter_value(1);
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->processGameCommand(command, rc, ges), Response::RespOk);
    EXPECT_EQ(down->getPT(), QStringLiteral("3/3")); // CR 708.2a base 2/2, CR 613.4 counters on top
}

TEST_F(FaceDownGrantedKeywordsTest, AFaceDownBlockerBlocksAnAdditionalAttackerWhenAStaticGrantsIt)
{
    startGame();
    Server_Card *first = put(players[0], "Test Grunt");
    Server_Card *second = put(players[0], "Test Grunt");
    Server_Card *blocker = put(players[1], "Test Bear");
    ASSERT_TRUE(first && second && blocker);
    blocker->setFaceDown(true);
    game->turn().setActivePhase(5);
    for (Server_Card *attacker : {first, second}) {
        Command_DeclareAttacker cmd;
        cmd.set_card_id(attacker->getId());
        cmd.set_defender_player_id(1);
        cmd.set_defender_card_id(-1);
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(players[0]->cmdDeclareAttacker(cmd, rc, ges), Response::RespOk);
    }
    Command_ConfirmCombat confirm;
    confirm.set_step(Command_ConfirmCombat::ATTACKERS);
    ResponseContainer crc(0);
    GameEventStorage cges;
    ASSERT_EQ(players[0]->cmdConfirmCombat(confirm, crc, cges), Response::RespOk);
    game->turn().setActivePhase(6);
    const auto blockAttacker = [&](const Server_Card *attacker) {
        Command_DeclareBlocker cmd;
        cmd.set_card_id(blocker->getId());
        cmd.set_attacker_player_id(0);
        cmd.set_attacker_card_id(attacker->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return players[1]->cmdDeclareBlocker(cmd, rc, ges);
    };
    ASSERT_EQ(blockAttacker(first), Response::RespOk);
    ASSERT_EQ(blockAttacker(second), Response::RespOk); // without the grant the block moves to the second attacker
    EXPECT_EQ(game->getCombat().blockedAttackCount(1, blocker->getId()), 1);
    put(players[1], "Test Lodge");
    ASSERT_EQ(blockAttacker(first), Response::RespOk);
    EXPECT_EQ(game->getCombat().blockedAttackCount(1, blocker->getId()), 2);
}

TEST_F(FaceDownGrantedKeywordsTest, AFaceDownDisguiseCreatureHasWardButNotItsOtherKeywords)
{
    startGame();
    Server_Card *down = put(players[0], "Test Disguiser");
    ASSERT_TRUE(down);
    down->setFaceDown(true);
    EXPECT_TRUE(keywordsOf(down).isEmpty()) << "the hidden Disguise alone gives nothing";
    down->setFaceDownBy(FaceDownBy::Disguise);
    EXPECT_EQ(keywordsOf(down), QStringList{QStringLiteral("Ward:2")});
    put(players[0], "Test Banner");
    const QStringList keywords = keywordsOf(down);
    EXPECT_TRUE(keywords.contains(QStringLiteral("Ward:2")));
    EXPECT_TRUE(keywords.contains(QStringLiteral("Flying")));
}

TEST_F(FaceDownGrantedKeywordsTest, AKeywordSelectingStaticDoesNotSeeTheHiddenFacesFlying)
{
    startGame();
    Server_Card *down = put(players[0], "Test Bear"); // printed Flying and Deathtouch
    ASSERT_TRUE(down);
    down->setFaceDown(true);
    put(players[0], "Test Aegis"); // creatures with flying gain indestructible
    EXPECT_FALSE(keywordsOf(down).contains(QStringLiteral("Indestructible")));
    put(players[0], "Test Banner"); // now it is granted flying
    EXPECT_TRUE(keywordsOf(down).contains(QStringLiteral("Flying")));
    EXPECT_TRUE(keywordsOf(down).contains(QStringLiteral("Indestructible")));
}

TEST_F(FaceDownGrantedKeywordsTest, ARefusalForAFaceDownCreatureWithGrantedShroudDoesNotNameIt)
{
    startGame();
    Server_Card *down = put(players[0], "Test Bear");
    ASSERT_TRUE(down);
    down->setFaceDown(true);
    put(players[0], "Test Veil");
    QString reason;
    EXPECT_EQ(targetKeywordVerdict(server.library, down, players[0], players[1], nullptr, reason),
              TargetKeywordVerdict::Blocked);
    EXPECT_TRUE(reason.contains(QStringLiteral("Shroud")));
    EXPECT_FALSE(reason.contains(QStringLiteral("Test Bear")));
}
