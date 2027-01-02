/** @file auto_tap_test.cpp
 *  @brief End-to-end server tests for the Autotrice Auto-Tap system:
 *         ManaTapper::autoTapSources, CostPayer::pay, Server_Player::cmdPayCost,
 *         Command_PayCost.excluded_source_ids, Response_PayCost.auto_tap, and Command_UndoMana.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_mana.h"
#include "game/server_player.h"
#include "game/server_rules_support.h"
#include "game/server_text_box_swap.h"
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
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (every grouped movecard test links it).

namespace
{

using movecard_test::LowestRng;

using movecard_test::QuietUserInterface;

using movecard_test::ScriptedServer;

const char *kScripts[][2] = {
    {"Island", "Name:Island\nTypes:Basic Land Island\n"},
    {"Mountain", "Name:Mountain\nTypes:Basic Land Mountain\n"},
    {"Snow-Covered Island", "Name:Snow-Covered Island\nTypes:Basic Snow Land Island\n"},
    {"Swamp", "Name:Swamp\nTypes:Basic Land Swamp\n"},
    {"Forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"Test Dual UB", "Name:Test Dual UB\nTypes:Land\nA:AB$ Mana | Cost$ T | Produced$ Combo U B\n"},
    {"Test Painland", "Name:Test Painland\nTypes:Land\n"
                      "A:AB$ Mana | Cost$ T | Produced$ C\n"
                      "A:AB$ Mana | Cost$ T | Produced$ Combo W U | SubAbility$ DBPain\n"
                      "SVar:DBPain:DB$ DealDamage | Defined$ You | NumDmg$ 1\n"},
    {"Test Creature Land", "Name:Test Creature Land\nTypes:Land\n"
                           "A:AB$ Mana | Cost$ T | Produced$ G | RestrictValid$ Spell.Creature\n"},
    {"Test Dork", "Name:Test Dork\nManaCost:G\nTypes:Creature Elf\nPT:1/1\n"
                  "A:AB$ Mana | Cost$ T | Produced$ G\n"},
    {"Test Haste Dork", "Name:Test Haste Dork\nManaCost:G\nTypes:Creature Elf\nPT:1/1\nK:Haste\n"
                        "A:AB$ Mana | Cost$ T | Produced$ G\n"},
    {"Test Treasure", "Name:Test Treasure\nTypes:Artifact Treasure\n"
                      "A:AB$ Mana | Cost$ T Sac<1/CARDNAME> | Produced$ Any\n"},
    {"Test Mana Doubler",
     "Name:Test Mana Doubler\nManaCost:3 G G\nTypes:Enchantment\n"
     "T:Mode$ TapsForMana | ValidCard$ Land | Activator$ You | Execute$ TrigMana | TriggerZones$ Battlefield | "
     "Static$ True\n"
     "SVar:TrigMana:DB$ Mana | Produced$ G | Amount$ 1 | Defined$ TriggeredCardController\n"},
    {"Test Life Land", "Name:Test Life Land\nTypes:Land\nA:AB$ Mana | Cost$ T PayLife<1> | Produced$ Any\n"},
    {"Test CantPayLife", "Name:Test CantPayLife\nTypes:Enchantment\n"
                         "S:Mode$ CantPayLife | ValidCause$ Spell,Activated | ForCost$ True | ValidPlayer$ You\n"},
    {"Test Sol Ring", "Name:Test Sol Ring\nManaCost:1\nTypes:Artifact\n"
                      "A:AB$ Mana | Cost$ T | Produced$ C | Amount$ 2\n"},
    {"Test Multi Choose Land", "Name:Test Multi Choose Land\nTypes:Land\n"
                               "A:AB$ Mana | Cost$ T | Produced$ Any | Amount$ 2\n"},
    {"Test Wake",
     "Name:Test Wake\nTypes:Enchantment\n"
     "T:Mode$ TapsForMana | ValidCard$ Land | Activator$ You | Execute$ TrigMana | TriggerZones$ Battlefield | "
     "Static$ True\nSVar:TrigMana:DB$ ManaReflected | ColorOrType$ Type | ReflectProperty$ Produced | "
     "Defined$ TriggeredCardController\n"},
    {"Test 1U Instant", "Name:Test 1U Instant\nManaCost:1 U\nTypes:Instant\nA:SP$ Draw | NumCards$ 1\n"},
    {"Test 1S Instant", "Name:Test 1S Instant\nManaCost:1 S\nTypes:Instant\nA:SP$ Draw | NumCards$ 1\n"},
    {"Test UR Instant", "Name:Test UR Instant\nManaCost:U R\nTypes:Instant\nA:SP$ Draw | NumCards$ 1\n"},
    {"Test 1WP Instant", "Name:Test 1WP Instant\nManaCost:1 WP\nTypes:Instant\nA:SP$ Draw | NumCards$ 1\n"},
    {"Test 1 Instant", "Name:Test 1 Instant\nManaCost:1\nTypes:Instant\nA:SP$ Draw | NumCards$ 1\n"},
    {"Test W Instant", "Name:Test W Instant\nManaCost:W\nTypes:Instant\nA:SP$ Draw | NumCards$ 1\n"},
    {"Test G Creature", "Name:Test G Creature\nManaCost:G\nTypes:Creature Bear\nPT:2/2\n"},
    {"Test G Instant", "Name:Test G Instant\nManaCost:G\nTypes:Instant\nA:SP$ Draw | NumCards$ 1\n"},
    {"Test GG Instant", "Name:Test GG Instant\nManaCost:G G\nTypes:Instant\nA:SP$ Draw | NumCards$ 1\n"},
    {"Test Clone", "Name:Test Clone\nManaCost:3 U\nTypes:Creature Shapeshifter\nPT:0/0\n"},
    {"Test Bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"Test Unknown Ability Loss",
     "Name:Test Unknown Ability Loss\nManaCost:2 U\nTypes:Enchantment\n"
     "S:Mode$ Continuous | Affected$ Permanent | RemoveAllAbilities$ True | CheckSVar$ X | SVarCompare$ GE1\n"
     "SVar:X:Count$BogusUnsupported\n"},
};

QString poolString(Server_Player *player)
{
    QString letters;
    const QList<QPair<QString, QChar>> names = {{"w", 'W'}, {"u", 'U'}, {"b", 'B'}, {"r", 'R'}, {"g", 'G'}, {"x", 'C'}};
    for (const auto &[name, letter] : names) {
        for (const Server_Counter *c : player->getCounters()) {
            if (c->getName() == name) {
                letters += QString(qMax(0, c->getCount()), letter);
            }
        }
    }
    return letters;
}

std::string makeDeck()
{
    DeckList deck;
    for (const auto &[name, text] : kScripts) {
        Q_UNUSED(text);
        for (int i = 0; i < 4; ++i) {
            deck.addCard(QString::fromLatin1(name), "main");
        }
    }
    return deck.writeToString_Native().toStdString();
}

struct PayReply
{
    Response::ResponseCode code = Response::RespInternalError;
    Response_PayCost response;
    bool hasResponse = false;
};

class AutoTapServerTest : public movecard_test::MoveCardTestBase<2, LowestRng, QuietUserInterface, ScriptedServer>
{
protected:
    void SetUp() override
    {
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(QString::fromLatin1(path), QString::fromLatin1(text));
        }
        MoveCardTestBase::SetUp();
        startGame();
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
        ResponseContainer rc(0);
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
        game->turn().setActivePhase(3);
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

    static void moveToStack(Server_Player *player, Server_Card *card)
    {
        CardToMove move;
        move.set_card_id(card->getId());
        GameEventStorage ges;
        ASSERT_EQ(player->moveCard(ges, card->getZone(), {&move}, zone(player, ZoneNames::STACK), 0, 0),
                  Response::RespOk);
    }

    static PayReply previewFromHand(Server_Player *player, const Server_Card *card, const QList<int> &excludedIds = {})
    {
        Command_PayCost cmd;
        cmd.set_card_id(card->getId());
        cmd.set_preview(true);
        cmd.set_zone(ZoneNames::HAND);
        for (const int id : excludedIds) {
            cmd.add_excluded_source_ids(id);
        }
        ResponseContainer rc(0);
        GameEventStorage ges;
        PayReply out;
        out.code = player->cmdPayCost(cmd, rc, ges);
        if (const auto *re = dynamic_cast<const Response_PayCost *>(rc.getResponseExtension())) {
            out.response = *re;
            out.hasResponse = true;
        }
        return out;
    }

    static PayReply previewOnStack(Server_Player *player, const Server_Card *spell, const QList<int> &excludedIds = {})
    {
        Command_PayCost cmd;
        cmd.set_card_id(spell->getId());
        cmd.set_preview(true);
        for (const int id : excludedIds) {
            cmd.add_excluded_source_ids(id);
        }
        ResponseContainer rc(0);
        GameEventStorage ges;
        PayReply out;
        out.code = player->cmdPayCost(cmd, rc, ges);
        if (const auto *re = dynamic_cast<const Response_PayCost *>(rc.getResponseExtension())) {
            out.response = *re;
            out.hasResponse = true;
        }
        return out;
    }

    static PayReply
    executeAutoTapPlan(Server_Player *player, const Server_Card *spell, const Response_PayCost::AutoTapPlan &plan)
    {
        Command_PayCost cmd;
        cmd.set_card_id(spell->getId());
        cmd.set_preview(false);
        for (const Response_PayCost::AutoTapStep &step : plan.steps()) {
            auto *src = cmd.add_sources();
            src->set_card_id(step.card_id());
            src->set_ability_index(step.ability_index());
            if (step.has_ability_key() && !step.ability_key().empty()) {
                src->set_ability_key(step.ability_key());
            }
            for (const std::string &c : step.choice()) {
                src->add_choice(c);
            }
        }
        *cmd.mutable_payment() = plan.spend();
        if (plan.life() > 0) {
            cmd.set_life(plan.life());
        }
        ResponseContainer rc(0);
        GameEventStorage ges;
        PayReply out;
        out.code = player->cmdPayCost(cmd, rc, ges);
        if (const auto *re = dynamic_cast<const Response_PayCost *>(rc.getResponseExtension())) {
            out.response = *re;
            out.hasResponse = true;
        }
        return out;
    }

    static void undoMana(Server_Player *player)
    {
        Command_UndoMana cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(player->cmdUndoMana(cmd, rc, ges), Response::RespOk);
    }

    static void tapCard(Server_Player *player, const Server_Card *card, int abilityIndex = 0)
    {
        Command_TapForMana cmd;
        cmd.set_card_id(card->getId());
        cmd.set_ability_index(abilityIndex);
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(player->cmdTapForMana(cmd, rc, ges), Response::RespOk);
    }
};

TEST_F(AutoTapServerTest, PreviewAndExecuteBasicAutoTapAndUndo)
{
    Server_Player *p0 = players[0];
    Server_Card *island = put(p0, "Island");
    Server_Card *swamp = put(p0, "Swamp");
    Server_Card *dual = put(p0, "Test Dual UB");
    Server_Card *spell = put(p0, "Test 1U Instant", ZoneNames::HAND);

    const PayReply preview = previewFromHand(p0, spell);
    ASSERT_EQ(preview.code, Response::RespOk);
    ASSERT_TRUE(preview.hasResponse);
    EXPECT_EQ(preview.response.status(), Response_PayCost::INSUFFICIENT);
    EXPECT_FALSE(preview.response.paid());
    ASSERT_TRUE(preview.response.has_auto_tap());
    const auto &plan = preview.response.auto_tap();
    EXPECT_TRUE(plan.feasible());
    ASSERT_EQ(plan.steps_size(), 2);

    QSet<int> tappedIds;
    for (const auto &step : plan.steps()) {
        tappedIds.insert(step.card_id());
    }
    EXPECT_TRUE(tappedIds.contains(island->getId()));
    EXPECT_TRUE(tappedIds.contains(swamp->getId()));
    EXPECT_FALSE(tappedIds.contains(dual->getId()));
    EXPECT_FALSE(island->getTapped());
    EXPECT_FALSE(swamp->getTapped());
    EXPECT_FALSE(dual->getTapped());

    moveToStack(p0, spell);
    const PayReply paid = executeAutoTapPlan(p0, spell, plan);
    ASSERT_EQ(paid.code, Response::RespOk);
    ASSERT_TRUE(paid.hasResponse);
    EXPECT_TRUE(paid.response.paid());
    EXPECT_TRUE(island->getTapped());
    EXPECT_TRUE(swamp->getTapped());
    EXPECT_FALSE(dual->getTapped());
    EXPECT_TRUE(poolString(p0).isEmpty());

    undoMana(p0);
    EXPECT_FALSE(island->getTapped());
    EXPECT_FALSE(swamp->getTapped());
    EXPECT_FALSE(dual->getTapped());
    EXPECT_TRUE(poolString(p0).isEmpty());
}

TEST_F(AutoTapServerTest, PainlandFallbackAndUndo)
{
    Server_Player *p0 = players[0];
    Server_Card *painland = put(p0, "Test Painland");
    Server_Card *spellOne = put(p0, "Test 1 Instant", ZoneNames::HAND);
    Server_Card *spellW = put(p0, "Test W Instant", ZoneNames::HAND);

    const PayReply previewOne = previewFromHand(p0, spellOne);
    ASSERT_EQ(previewOne.code, Response::RespOk);
    ASSERT_TRUE(previewOne.response.has_auto_tap());
    EXPECT_TRUE(previewOne.response.auto_tap().feasible());
    EXPECT_EQ(previewOne.response.auto_tap().tap_life_loss(), 0);
    ASSERT_EQ(previewOne.response.auto_tap().steps_size(), 1);
    EXPECT_EQ(previewOne.response.auto_tap().steps(0).card_id(), painland->getId());
    EXPECT_EQ(previewOne.response.auto_tap().steps(0).produced(), "C");

    const PayReply previewW = previewFromHand(p0, spellW);
    ASSERT_EQ(previewW.code, Response::RespOk);
    ASSERT_TRUE(previewW.response.has_auto_tap());
    const auto &planW = previewW.response.auto_tap();
    EXPECT_TRUE(planW.feasible());
    EXPECT_EQ(planW.tap_life_loss(), 1);
    ASSERT_EQ(planW.steps_size(), 1);
    EXPECT_EQ(planW.steps(0).card_id(), painland->getId());
    EXPECT_EQ(planW.steps(0).produced(), "W");
    EXPECT_EQ(planW.steps(0).life_loss(), 1);
    EXPECT_FALSE(planW.warnings().empty());

    const int lifeBefore = p0->getLifeTotal();
    moveToStack(p0, spellW);
    const PayReply paid = executeAutoTapPlan(p0, spellW, planW);
    ASSERT_EQ(paid.code, Response::RespOk);
    EXPECT_TRUE(paid.response.paid());
    EXPECT_TRUE(painland->getTapped());
    EXPECT_EQ(p0->getLifeTotal(), lifeBefore - 1);

    undoMana(p0);
    EXPECT_FALSE(painland->getTapped());
    EXPECT_EQ(p0->getLifeTotal(), lifeBefore);
    EXPECT_TRUE(poolString(p0).isEmpty());
}

TEST_F(AutoTapServerTest, ExcludedSourceIdsRespected)
{
    Server_Player *p0 = players[0];
    Server_Card *island = put(p0, "Island");
    Server_Card *swamp = put(p0, "Swamp");
    Server_Card *dual = put(p0, "Test Dual UB");
    Server_Card *spell = put(p0, "Test 1U Instant", ZoneNames::HAND);

    const PayReply initial = previewFromHand(p0, spell);
    ASSERT_EQ(initial.code, Response::RespOk);
    ASSERT_TRUE(initial.response.has_auto_tap());
    ASSERT_TRUE(initial.response.auto_tap().feasible());
    ASSERT_EQ(initial.response.auto_tap().steps_size(), 2);

    // Exclude the Swamp; the server must substitute the U/B dual land instead.
    const PayReply excluded = previewFromHand(p0, spell, {swamp->getId()});
    ASSERT_EQ(excluded.code, Response::RespOk);
    ASSERT_TRUE(excluded.response.has_auto_tap());
    ASSERT_TRUE(excluded.response.auto_tap().feasible());
    ASSERT_EQ(excluded.response.auto_tap().steps_size(), 2);

    QSet<int> tappedIds;
    for (const auto &step : excluded.response.auto_tap().steps()) {
        tappedIds.insert(step.card_id());
    }
    EXPECT_TRUE(tappedIds.contains(island->getId()));
    EXPECT_TRUE(tappedIds.contains(dual->getId()));
    EXPECT_FALSE(tappedIds.contains(swamp->getId()));
}

TEST_F(AutoTapServerTest, SummoningSicknessCreatureExcluded)
{
    Server_Player *p0 = players[0];
    Server_Card *sickDork = put(p0, "Test Dork");
    ASSERT_TRUE(sickDork->getSummoningSick());
    Server_Card *spell = put(p0, "Test G Instant", ZoneNames::HAND);

    const PayReply sickPreview = previewFromHand(p0, spell);
    ASSERT_EQ(sickPreview.code, Response::RespOk);
    ASSERT_TRUE(sickPreview.response.has_auto_tap());
    EXPECT_FALSE(sickPreview.response.auto_tap().feasible());

    // A non-sick creature or Haste creature IS suggested.
    Server_Card *hasteDork = put(p0, "Test Haste Dork");
    const PayReply hastePreview = previewFromHand(p0, spell);
    ASSERT_EQ(hastePreview.code, Response::RespOk);
    ASSERT_TRUE(hastePreview.response.has_auto_tap());
    EXPECT_TRUE(hastePreview.response.auto_tap().feasible());
    ASSERT_EQ(hastePreview.response.auto_tap().steps_size(), 1);
    EXPECT_EQ(hastePreview.response.auto_tap().steps(0).card_id(), hasteDork->getId());

    // And when a plain land is also available, the plain land is preferred over the creature.
    Server_Card *forest = put(p0, "Forest");
    sickDork->setSummoningSick(false);
    const PayReply landPreferred = previewFromHand(p0, spell);
    ASSERT_EQ(landPreferred.code, Response::RespOk);
    ASSERT_TRUE(landPreferred.response.has_auto_tap());
    EXPECT_TRUE(landPreferred.response.auto_tap().feasible());
    ASSERT_EQ(landPreferred.response.auto_tap().steps_size(), 1);
    EXPECT_EQ(landPreferred.response.auto_tap().steps(0).card_id(), forest->getId());
}

TEST_F(AutoTapServerTest, RestrictedManaTappedFirstForMatchingSpell)
{
    Server_Player *p0 = players[0];
    Server_Card *restrictedLand = put(p0, "Test Creature Land");
    Server_Card *forest = put(p0, "Forest");
    Server_Card *creatureSpell = put(p0, "Test G Creature", ZoneNames::HAND);
    Server_Card *instantSpell = put(p0, "Test G Instant", ZoneNames::HAND);

    const PayReply creaturePreview = previewFromHand(p0, creatureSpell);
    ASSERT_EQ(creaturePreview.code, Response::RespOk);
    ASSERT_TRUE(creaturePreview.response.has_auto_tap());
    EXPECT_TRUE(creaturePreview.response.auto_tap().feasible());
    ASSERT_EQ(creaturePreview.response.auto_tap().steps_size(), 1);
    EXPECT_EQ(creaturePreview.response.auto_tap().steps(0).card_id(), restrictedLand->getId());
    EXPECT_TRUE(creaturePreview.response.auto_tap().steps(0).restricted());

    const PayReply instantPreview = previewFromHand(p0, instantSpell);
    ASSERT_EQ(instantPreview.code, Response::RespOk);
    ASSERT_TRUE(instantPreview.response.has_auto_tap());
    EXPECT_TRUE(instantPreview.response.auto_tap().feasible());
    ASSERT_EQ(instantPreview.response.auto_tap().steps_size(), 1);
    EXPECT_EQ(instantPreview.response.auto_tap().steps(0).card_id(), forest->getId());
    EXPECT_FALSE(instantPreview.response.auto_tap().steps(0).restricted());
}

TEST_F(AutoTapServerTest, TapsForManaBonusReflectedInAutoTap)
{
    Server_Player *p0 = players[0];
    Server_Card *forest = put(p0, "Forest");
    put(p0, "Test Mana Doubler");
    Server_Card *spell = put(p0, "Test GG Instant", ZoneNames::HAND);

    const PayReply preview = previewFromHand(p0, spell);
    ASSERT_EQ(preview.code, Response::RespOk);
    ASSERT_TRUE(preview.response.has_auto_tap());
    const auto &plan = preview.response.auto_tap();
    EXPECT_TRUE(plan.feasible());
    ASSERT_EQ(plan.steps_size(), 1);
    EXPECT_EQ(plan.steps(0).card_id(), forest->getId());
    EXPECT_EQ(plan.steps(0).produced(), "GG");

    moveToStack(p0, spell);
    const PayReply paid = executeAutoTapPlan(p0, spell, plan);
    ASSERT_EQ(paid.code, Response::RespOk);
    EXPECT_TRUE(paid.response.paid());
    EXPECT_TRUE(forest->getTapped());
    EXPECT_TRUE(poolString(p0).isEmpty());
}

TEST_F(AutoTapServerTest, TreasureSacrificeExcludedSetsHasManualOnly)
{
    Server_Player *p0 = players[0];
    put(p0, "Test Treasure");
    Server_Card *spell = put(p0, "Test G Instant", ZoneNames::HAND);

    const PayReply preview = previewFromHand(p0, spell);
    ASSERT_EQ(preview.code, Response::RespOk);
    ASSERT_TRUE(preview.response.has_auto_tap());
    EXPECT_FALSE(preview.response.auto_tap().feasible());
    EXPECT_TRUE(preview.response.auto_tap().has_manual_only_sources());
    EXPECT_EQ(preview.response.auto_tap().steps_size(), 0);
}

TEST_F(AutoTapServerTest, ToctouTapBeforeConfirmRefusesCleanly)
{
    Server_Player *p0 = players[0];
    Server_Card *island = put(p0, "Island");
    Server_Card *swamp = put(p0, "Swamp");
    Server_Card *spell = put(p0, "Test 1U Instant", ZoneNames::HAND);
    moveToStack(p0, spell);

    const PayReply preview = previewOnStack(p0, spell);
    ASSERT_EQ(preview.code, Response::RespOk);
    ASSERT_TRUE(preview.response.has_auto_tap());
    const auto plan = preview.response.auto_tap();
    ASSERT_TRUE(plan.feasible());
    ASSERT_EQ(plan.steps_size(), 2);

    // Manually tap Swamp before confirming the auto-tap plan.
    tapCard(p0, swamp);
    const QString poolBeforeConfirm = poolString(p0);
    EXPECT_EQ(poolBeforeConfirm, "B");
    EXPECT_FALSE(island->getTapped());
    EXPECT_TRUE(swamp->getTapped());

    const PayReply confirmed = executeAutoTapPlan(p0, spell, plan);
    EXPECT_NE(confirmed.code, Response::RespOk);
    EXPECT_FALSE(confirmed.response.paid());
    // Atomic refusal: Island was NOT tapped and pool did NOT change.
    EXPECT_FALSE(island->getTapped());
    EXPECT_TRUE(swamp->getTapped());
    EXPECT_EQ(poolString(p0), poolBeforeConfirm);
}

TEST_F(AutoTapServerTest, CantPayLifeBlocksLifeCostLandAndPhyrexianLife)
{
    Server_Player *p0 = players[0];
    put(p0, "Test CantPayLife");
    put(p0, "Test Life Land");
    put(p0, "Swamp");
    Server_Card *spellW = put(p0, "Test W Instant", ZoneNames::HAND);
    Server_Card *spell1WP = put(p0, "Test 1WP Instant", ZoneNames::HAND);

    // CantPayLife blocks both the PayLife<1> mana land and paying 2 life for {W/P}.
    const PayReply previewW = previewFromHand(p0, spellW);
    ASSERT_EQ(previewW.code, Response::RespOk);
    ASSERT_TRUE(previewW.response.has_auto_tap());
    EXPECT_FALSE(previewW.response.auto_tap().feasible());
    EXPECT_EQ(previewW.response.auto_tap().steps_size(), 0);

    const PayReply preview1WP = previewFromHand(p0, spell1WP);
    ASSERT_EQ(preview1WP.code, Response::RespOk);
    ASSERT_TRUE(preview1WP.response.has_auto_tap());
    EXPECT_FALSE(preview1WP.response.auto_tap().feasible());
    EXPECT_EQ(preview1WP.response.auto_tap().steps_size(), 0);

    // A damage-based painland still works under CantPayLife (damage is not life payment).
    Server_Card *painland = put(p0, "Test Painland");
    const PayReply previewPain = previewFromHand(p0, spell1WP);
    ASSERT_EQ(previewPain.code, Response::RespOk);
    ASSERT_TRUE(previewPain.response.has_auto_tap());
    const auto &planPain = previewPain.response.auto_tap();
    EXPECT_TRUE(planPain.feasible());
    EXPECT_EQ(planPain.life(), 0);
    EXPECT_EQ(planPain.tap_life_loss(), 1);
    EXPECT_EQ(planPain.steps_size(), 2);
    QSet<int> tappedIds;
    for (const auto &step : planPain.steps()) {
        tappedIds.insert(step.card_id());
    }
    EXPECT_TRUE(tappedIds.contains(painland->getId()));

    moveToStack(p0, spell1WP);
    const PayReply paid = executeAutoTapPlan(p0, spell1WP, planPain);
    ASSERT_EQ(paid.code, Response::RespOk);
    EXPECT_TRUE(paid.response.paid());
    EXPECT_TRUE(painland->getTapped());
}

TEST_F(AutoTapServerTest, SnowSpellSpendsSnowLandWithSolRing)
{
    Server_Player *p0 = players[0];
    Server_Card *snowIsland = put(p0, "Snow-Covered Island");
    Server_Card *solRing = put(p0, "Test Sol Ring");
    Server_Card *spell = put(p0, "Test 1S Instant", ZoneNames::HAND);

    const PayReply preview = previewFromHand(p0, spell);
    ASSERT_EQ(preview.code, Response::RespOk);
    ASSERT_TRUE(preview.response.has_auto_tap());
    const auto &plan = preview.response.auto_tap();
    ASSERT_TRUE(plan.feasible());
    EXPECT_EQ(plan.steps_size(), 2);
    EXPECT_EQ(plan.spend().u(), 1);
    EXPECT_EQ(plan.spend().c(), 1);
    EXPECT_EQ(plan.excess().c(), 1);
    for (const std::string &w : plan.warnings()) {
        EXPECT_EQ(QString::fromStdString(w).contains("snow", Qt::CaseInsensitive), false) << w;
    }

    moveToStack(p0, spell);
    const PayReply paid = executeAutoTapPlan(p0, spell, plan);
    ASSERT_EQ(paid.code, Response::RespOk);
    EXPECT_TRUE(paid.response.paid());
    EXPECT_TRUE(snowIsland->getTapped());
    EXPECT_TRUE(solRing->getTapped());
    EXPECT_EQ(poolString(p0), "C");
}

TEST_F(AutoTapServerTest, MultiPickChooseWithReflectTriggerExecutesCleanly)
{
    Server_Player *p0 = players[0];
    Server_Card *multiLand = put(p0, "Test Multi Choose Land");
    put(p0, "Test Wake");
    put(p0, "Test Wake");
    Server_Card *spell = put(p0, "Test UR Instant", ZoneNames::HAND);

    // Alone with 2x Mirari's Wake, auto_tap must NOT emit a mixed ["U", "R"] choice that fails execution.
    const PayReply alonePreview = previewFromHand(p0, spell);
    ASSERT_EQ(alonePreview.code, Response::RespOk);
    ASSERT_TRUE(alonePreview.response.has_auto_tap());
    EXPECT_FALSE(alonePreview.response.auto_tap().feasible());

    // With a Mountain available, auto_tap picks homogeneous color on multiLand + Mountain and executes cleanly.
    Server_Card *mountain = put(p0, "Mountain");
    const PayReply preview = previewFromHand(p0, spell);
    ASSERT_EQ(preview.code, Response::RespOk);
    ASSERT_TRUE(preview.response.has_auto_tap());
    const auto &plan = preview.response.auto_tap();
    ASSERT_TRUE(plan.feasible());
    EXPECT_EQ(plan.steps_size(), 2);
    for (const auto &step : plan.steps()) {
        if (step.card_id() == multiLand->getId()) {
            ASSERT_EQ(step.choice_size(), 2);
            EXPECT_EQ(step.choice(0), step.choice(1));
        }
    }

    moveToStack(p0, spell);
    const PayReply paid = executeAutoTapPlan(p0, spell, plan);
    ASSERT_EQ(paid.code, Response::RespOk);
    EXPECT_TRUE(paid.response.paid());
    EXPECT_TRUE(multiLand->getTapped());
    EXPECT_TRUE(mountain->getTapped());
}

TEST_F(AutoTapServerTest, CloneCopyingManaPermanentAutoTapsAndExecutes)
{
    Server_Player *p0 = players[0];
    Server_Card *cloneRing = put(p0, "Test Clone");
    cloneRing->setCopyOf(QStringLiteral("Test Sol Ring"));
    Server_Card *cloneDork = put(p0, "Test Clone");
    cloneDork->setCopyOf(QStringLiteral("Test Dork"));
    cloneDork->setSummoningSick(false);

    // Clone of Sol Ring (artifact, sick ignored) + Clone of Dork pay for {1} and {G}.
    Server_Card *spell1 = put(p0, "Test 1 Instant", ZoneNames::HAND);
    const PayReply preview1 = previewFromHand(p0, spell1);
    ASSERT_EQ(preview1.code, Response::RespOk);
    ASSERT_TRUE(preview1.response.has_auto_tap());
    EXPECT_TRUE(preview1.response.auto_tap().feasible());

    Server_Card *spellG = put(p0, "Test G Instant", ZoneNames::HAND);
    const PayReply previewG = previewFromHand(p0, spellG);
    ASSERT_EQ(previewG.code, Response::RespOk);
    ASSERT_TRUE(previewG.response.has_auto_tap());
    const auto &planG = previewG.response.auto_tap();
    ASSERT_TRUE(planG.feasible());
    ASSERT_EQ(planG.steps_size(), 1);
    EXPECT_EQ(planG.steps(0).card_id(), cloneDork->getId());

    moveToStack(p0, spellG);
    const PayReply paidG = executeAutoTapPlan(p0, spellG, planG);
    ASSERT_EQ(paidG.code, Response::RespOk);
    EXPECT_TRUE(paidG.response.paid());
    EXPECT_TRUE(cloneDork->getTapped());

    // Now only Clone of Sol Ring remains untapped; it pays {1} and leaves {C} floating.
    const PayReply previewRing = previewFromHand(p0, spell1);
    ASSERT_EQ(previewRing.code, Response::RespOk);
    ASSERT_TRUE(previewRing.response.has_auto_tap());
    const auto &planRing = previewRing.response.auto_tap();
    ASSERT_TRUE(planRing.feasible());
    ASSERT_EQ(planRing.steps_size(), 1);
    EXPECT_EQ(planRing.steps(0).card_id(), cloneRing->getId());

    moveToStack(p0, spell1);
    const PayReply paidRing = executeAutoTapPlan(p0, spell1, planRing);
    ASSERT_EQ(paidRing.code, Response::RespOk);
    EXPECT_TRUE(paidRing.response.paid());
    EXPECT_TRUE(cloneRing->getTapped());
    EXPECT_EQ(poolString(p0), "C");
}

TEST_F(AutoTapServerTest, SwappedTextBoxPermanentAutoTapsAndExecutes)
{
    Server_Player *p0 = players[0];
    Server_Card *bear = put(p0, "Test Bear");
    Server_Card *dork = put(p0, "Test Dork");
    bear->setSummoningSick(false);
    dork->setSummoningSick(false);

    const rules::CardFace *bearFace = serverrules::printedFaceOf(server.library, bear);
    const rules::CardFace *dorkFace = serverrules::printedFaceOf(server.library, dork);
    ASSERT_TRUE(bearFace && dorkFace);

    TextBoxSwap swap;
    swap.serialA = bear->getSerial();
    swap.zoneChangesA = bear->getZoneChanges();
    swap.serialB = dork->getSerial();
    swap.zoneChangesB = dork->getZoneChanges();
    swap.endsWithEither = true;
    swap.facesForA = dorkFace;
    swap.facesForB = bearFace;
    game->textBoxSwaps().append(swap);

    Server_Card *spell = put(p0, "Test G Instant", ZoneNames::HAND);
    const PayReply preview = previewFromHand(p0, spell);
    ASSERT_EQ(preview.code, Response::RespOk);
    ASSERT_TRUE(preview.response.has_auto_tap());
    const auto &plan = preview.response.auto_tap();
    ASSERT_TRUE(plan.feasible());
    ASSERT_EQ(plan.steps_size(), 1);
    EXPECT_EQ(plan.steps(0).card_id(), bear->getId());

    moveToStack(p0, spell);
    const PayReply paid = executeAutoTapPlan(p0, spell, plan);
    ASSERT_EQ(paid.code, Response::RespOk);
    EXPECT_TRUE(paid.response.paid());
    EXPECT_TRUE(bear->getTapped());
    EXPECT_FALSE(dork->getTapped());
}

TEST_F(AutoTapServerTest, UnknownAbilityLossOnManaPermanentSetsHasManualOnly)
{
    Server_Player *p0 = players[0];
    put(p0, "Test Unknown Ability Loss");
    put(p0, "Test Bear"); // non-mana permanent: must not trigger hasManualOnly

    ManaTapper tapper(game, p0, server.library);
    bool hasManualOnly = true;
    EXPECT_TRUE(tapper.autoTapSources(nullptr, {}, &hasManualOnly).isEmpty());
    EXPECT_FALSE(hasManualOnly);

    // Adding a mana permanent under AbilityLossKind::Unknown must set hasManualOnly == true.
    put(p0, "Test Sol Ring");
    EXPECT_TRUE(tapper.autoTapSources(nullptr, {}, &hasManualOnly).isEmpty());
    EXPECT_TRUE(hasManualOnly);

    Server_Card *spell = put(p0, "Test 1 Instant", ZoneNames::HAND);
    const PayReply preview = previewFromHand(p0, spell);
    ASSERT_EQ(preview.code, Response::RespOk);
    ASSERT_TRUE(preview.response.has_auto_tap());
    EXPECT_FALSE(preview.response.auto_tap().feasible());
    EXPECT_TRUE(preview.response.auto_tap().has_manual_only_sources());
}

TEST_F(AutoTapServerTest, FaceDownBasicLandAppearsInAutoTapAndExecutes)
{
    Server_Player *p0 = players[0];
    Server_Card *hidden = put(p0, "Test Bear");
    hidden->setFaceDown(true);
    EndOfTurnBuff landBuff;
    landBuff.targetPlayerId = p0->getPlayerId();
    landBuff.targetCardId = hidden->getId();
    landBuff.removeCardTypes = true;
    landBuff.addTypes = {QStringLiteral("Land"), QStringLiteral("Forest")};
    landBuff.duration = serverrules::Duration::permanent();
    effecthandlers::addBuffsRecordedByCaller(game, {landBuff});

    ManaTapper tapper(game, p0, server.library);
    const QList<ManaSource> srcs = tapper.sources();
    ASSERT_EQ(srcs.size(), 1);
    EXPECT_EQ(srcs[0].cardId, hidden->getId());
    EXPECT_TRUE(srcs[0].cardName.isEmpty()) << "hidden card name must not leak";
    EXPECT_EQ(srcs[0].produces, QStringLiteral("G"));

    const QList<rules::AutoTapPermanent> autoSrcs = tapper.autoTapSources(nullptr);
    ASSERT_EQ(autoSrcs.size(), 1);
    EXPECT_EQ(autoSrcs[0].cardId, hidden->getId());
    EXPECT_TRUE(autoSrcs[0].cardName.isEmpty()) << "hidden card name must not leak";
    EXPECT_TRUE(autoSrcs[0].isLand);
    EXPECT_FALSE(autoSrcs[0].isCreature);

    Server_Card *spell = put(p0, "Test G Instant", ZoneNames::HAND);
    const PayReply preview = previewFromHand(p0, spell);
    ASSERT_EQ(preview.code, Response::RespOk);
    ASSERT_TRUE(preview.response.has_auto_tap());
    const auto &plan = preview.response.auto_tap();
    ASSERT_TRUE(plan.feasible());
    ASSERT_EQ(plan.steps_size(), 1);
    EXPECT_EQ(plan.steps(0).card_id(), hidden->getId());

    moveToStack(p0, spell);
    const PayReply paid = executeAutoTapPlan(p0, spell, plan);
    ASSERT_EQ(paid.code, Response::RespOk);
    EXPECT_TRUE(paid.response.paid());
    EXPECT_TRUE(hidden->getTapped());
}

TEST_F(AutoTapServerTest, FaceDownBasicLandRefusalDoesNotLeakHiddenName)
{
    Server_Player *p0 = players[0];
    Server_Card *hidden = put(p0, "Test Bear");
    hidden->setFaceDown(true);
    EndOfTurnBuff landBuff;
    landBuff.targetPlayerId = p0->getPlayerId();
    landBuff.targetCardId = hidden->getId();
    landBuff.removeCardTypes = true;
    landBuff.addTypes = {QStringLiteral("Land"), QStringLiteral("Forest")};
    landBuff.duration = serverrules::Duration::permanent();
    effecthandlers::addBuffsRecordedByCaller(game, {landBuff});
    put(p0, "Test Unknown Ability Loss");

    ManaTapper tapper(game, p0, server.library);
    const ManaTapResult unknownLoss = tapper.check(hidden, 0, {});
    EXPECT_EQ(unknownLoss.status, ManaTapResult::Refused);
    EXPECT_TRUE(unknownLoss.reason.contains(QStringLiteral("a face-down permanent")))
        << unknownLoss.reason.toStdString();
    EXPECT_FALSE(unknownLoss.reason.contains(QStringLiteral("Test Bear"))) << unknownLoss.reason.toStdString();

    hidden->setPhasedOut(true);
    const ManaTapResult phasedOut = tapper.check(hidden, 0, {});
    EXPECT_EQ(phasedOut.status, ManaTapResult::Refused);
    EXPECT_TRUE(phasedOut.reason.contains(QStringLiteral("a face-down permanent"))) << phasedOut.reason.toStdString();
    EXPECT_FALSE(phasedOut.reason.contains(QStringLiteral("Test Bear"))) << phasedOut.reason.toStdString();
}

} // namespace
