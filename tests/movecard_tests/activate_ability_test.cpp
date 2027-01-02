/** @file activate_ability_test.cpp
 *  @brief Tests for Command_ActivateAbility (docs/forge-rules.md, "Activated abilities"): an activated
 *         ability goes on the stack as an ability token that resolves through the ordinary resolver. Costs
 *         are advisory. Scripts are made-up cards in Forge syntax.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_rules_capabilities.h"
#include "movecard_test_fixture.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_query_card_support.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_create_token.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/event_set_counter.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_card_support.pb.h>
#include <libcockatrice/protocol/pb/response_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/response_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_card.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/mana_ability.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (every grouped movecard test links it).

namespace
{

using movecard_test::LowestRng;

using movecard_test::QuietUserInterface;

using movecard_test::ScriptedServer;

const char *kScripts[][2] = {
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"seer", "Name:Test Seer\nManaCost:1 U\nTypes:Creature Human Wizard\nPT:1/1\n"
             "A:AB$ Mana | Cost$ T | Produced$ U\n"
             "A:AB$ Draw | Cost$ 1 T | NumCards$ 1 | SpellDescription$ Draw a card.\n"
             "A:AB$ Bogus | Cost$ T | SpellDescription$ Does something unknown.\n"
             "A:AB$ GainLife | Cost$ 5 | LifeAmount$ 3\n"},
    {"tapper", "Name:Test Tapper\nManaCost:2\nTypes:Artifact Creature Test\nPT:1/1\n"
               "A:AB$ GainLife | Cost$ T | LifeAmount$ 3\n"
               "A:AB$ GainLife | Cost$ 1 T | LifeAmount$ 1\n"
               "A:AB$ GainLife | Cost$ T Sac<1/CARDNAME> | LifeAmount$ 2\n"},
    {"walker", "Name:Test Walker\nManaCost:2 U\nTypes:Legendary Planeswalker Test\nLoyalty:4\n"
               "A:AB$ Draw | Cost$ AddCounter<1/LOYALTY> | Planeswalker$ True | NumCards$ 1\n"
               "A:AB$ GainLife | Cost$ SubCounter<5/LOYALTY> | Planeswalker$ True | Ultimate$ True | LifeAmount$ 3\n"
               "A:AB$ GainLife | Cost$ SubCounter<2/LOYALTY> | Planeswalker$ True | LifeAmount$ 1\n"},
    {"limiter", "Name:Test Limiter\nManaCost:2\nTypes:Creature Test\nPT:1/1\n"
                "A:AB$ Draw | Cost$ 1 | NumCards$ 1 | ActivationLimit$ 2\n"
                "A:AB$ PutCounter | Cost$ 1 | Defined$ Self | CounterType$ P1P1 | CounterNum$ 1 | SorcerySpeed$ True\n"
                "A:AB$ GainLife | Cost$ 1 | LifeAmount$ 1 | ActivationLimit$ lots\n"
                "A:AB$ Discard | Cost$ 1 | Defined$ You | NumCards$ 1 | Mode$ TgtChoose | SorcerySpeed$ True\n"
                // t8-096: a limit read from a count, and one whose count is 0.
                "A:AB$ GainLife | Cost$ 0 | LifeAmount$ 1 | ActivationLimit$ X\n"
                "A:AB$ GainLife | Cost$ 0 | LifeAmount$ 1 | ActivationLimit$ Z\n"
                "SVar:X:Count$Valid Creature.YouCtrl\n"
                "SVar:Z:Count$Valid Artifact.YouCtrl\n"},
    {"charm", "Name:Test Charm\nManaCost:1\nTypes:Instant\nA:SP$ Draw | Cost$ 1 | NumCards$ 1\n"},
    {"moon", "Name:Test Moon\nManaCost:2 R\nTypes:Enchantment\n"
             "S:Mode$ CantStormCast | ValidCard$ Creature | Description$ Creatures can't be cast.\n"
             "A:AB$ Draw | Cost$ 1 | NumCards$ 1\n"},
    // Forge's own script text for the legendary creature of webatrice #120 (token script rg_a_heartwood below).
    {"elder", "Name:Test Elder\nManaCost:1 R G G\nTypes:Legendary Creature Elder Sphinx\nPT:5/4\nK:Flying\n"
              "A:AB$ Token | Cost$ 6 | TokenScript$ rg_a_heartwood | TokenOwner$ You | SubAbility$ DBPump | "
              "SpellDescription$ Create a Heartwood token. Then CARDNAME gets +X/+0 until end of turn, where X is "
              "the number of artifacts you control.\n"
              "SVar:DBPump:DB$ Pump | Defined$ Self | NumAtt$ +X\n"
              "SVar:X:Count$Valid Artifact.YouCtrl\n"},
    // U5-S: a static's AddAbility$ gift, a printed Cycling and a GainsAbilitiesOf$ source.
    {"giver", "Name:Test Giver\nManaCost:2\nTypes:Enchantment\n"
              "S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddAbility$ Gain\n"
              "SVar:Gain:AB$ GainLife | Cost$ 0 | LifeAmount$ 1 | SpellDescription$ Gain a life.\n"},
    {"cycler", "Name:Test Cycler\nManaCost:2\nTypes:Creature Beast\nPT:2/2\nK:Cycling:2\n"},
    {"snatcher", "Name:Test Snatcher\nManaCost:2\nTypes:Creature Horror\nPT:2/2\n"
                 "S:Mode$ Continuous | AffectedDefined$ Self | GainsAbilitiesOf$ Creature | GainsAbilitiesOfZones$ "
                 "Graveyard | Description$ x\n"},
    {"spirit", "Name:Test Spirit\nManaCost:1\nTypes:Creature Spirit\nPT:1/1\n"
               "A:AB$ GainLife | Cost$ 0 | LifeAmount$ 2 | SpellDescription$ Gain 2 life.\n"},
    {"copier", "Name:Test Copier\nManaCost:1 U\nTypes:Instant\n"
               "A:SP$ CopySpellAbility | ValidTgts$ Card | TargetType$ Activated | "
               "SpellDescription$ Copy target activated ability.\n"},
    {"paid_giver", "Name:Test Paid Giver\nManaCost:2\nTypes:Enchantment\n"
                   "S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddAbility$ PaidGain\n"
                   "SVar:PaidGain:AB$ GainLife | Cost$ 1 | LifeAmount$ 2 | SpellDescription$ Gain 2 life.\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Test Seer", "Test Charm", "Test Moon", "Test Elder", "Test Walker", "Test Limiter", "Test Giver",
          "Test Cycler", "Test Snatcher", "Test Spirit", "Test Tapper", "Test Copier", "Test Paid Giver"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

QList<Event_GameLogNotice> noticesOf(const GameEventStorage &ges, Event_GameLogNotice::NoticeType type)
{
    QList<Event_GameLogNotice> result;
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_GameLogNotice::ext) &&
            event.GetExtension(Event_GameLogNotice::ext).notice_type() == type) {
            result.append(event.GetExtension(Event_GameLogNotice::ext));
        }
    }
    return result;
}

class ActivateAbilityTest : public movecard_test::MoveCardTestBase<2, LowestRng, QuietUserInterface, ScriptedServer>
{
protected:
    void SetUp() override
    {
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        server.library.addTokenScript("rg_a_heartwood",
                                      "Name:Heartwood\nManaCost:no cost\nColors:red,green\nTypes:Artifact Heartwood\n"
                                      "A:AB$ Mana | Cost$ T | Produced$ Combo R G | Amount$ 1 | SpellDescription$ Add "
                                      "{R} or {G}.\nOracle:{T}: Add {R} or {G}.\n");
        server.library.addTokenScript("c_a_clue_draw",
                                      "Name:Clue Token\nManaCost:no cost\nTypes:Artifact Clue\n"
                                      "A:AB$ Draw | Cost$ 2 Sac<1/CARDNAME/this token> | NumCards$ 1 | "
                                      "SpellDescription$ Draw a card.\n"
                                      "SVar:SacMe:1\n"
                                      "Oracle:{2}, Sacrifice this token: Draw a card.\n");
        server.library.addTokenScript("c_a_food_sac",
                                      "Name:Food Token\nManaCost:no cost\nTypes:Artifact Food\n"
                                      "A:AB$ GainLife | Cost$ 2 T Sac<1/CARDNAME/this token> | LifeAmount$ 3 | "
                                      "SpellDescription$ You gain 3 life.\n"
                                      "Oracle:{2}, {T}, Sacrifice this token: You gain 3 life.\n");
        server.library.addTokenScript("g_1_1_elf",
                                      "Name:Elf Token\nManaCost:no cost\nColors:green\nTypes:Creature Elf\nPT:1/1\n");
        MoveCardTestBase::SetUp();
    }

    void startGame(bool automate = true)
    {
        startSeatedGame({.deck = makeDeck(), .automate = automate});
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from hand or library to the battlefield and returns it.
    static Server_Card *put(Server_Player *player, const QString &name)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() == name) {
                    const QList<Server_Card *> before = zone(player, ZoneNames::TABLE)->getCards();
                    CardToMove move;
                    move.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? i : cards[i]->getId());
                    GameEventStorage ges;
                    EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, ZoneNames::TABLE), 0, 0),
                              Response::RespOk);
                    for (Server_Card *moved : zone(player, ZoneNames::TABLE)->getCards()) {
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

    static int pool(Server_Player *player, const QString &counterName)
    {
        for (const Server_Counter *c : player->getCounters()) {
            if (c->getName() == counterName) {
                return c->getCount();
            }
        }
        return -1;
    }

    static int totalPool(Server_Player *player)
    {
        int n = 0;
        for (const char *name : {"w", "u", "b", "r", "g", "x"}) {
            n += pool(player, QString::fromLatin1(name));
        }
        return n;
    }

    struct Tapped
    {
        Response::ResponseCode code;
        Response_TapForMana response;
        bool hasResponse = false;
    };

    static Tapped tap(Server_Player *player,
                      const Server_Card *card,
                      GameEventStorage &ges,
                      int ability = 0,
                      const QStringList &choice = {})
    {
        Command_TapForMana cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        cmd.set_ability_index(ability);
        for (const QString &c : choice) {
            cmd.add_choice(c.toStdString());
        }
        ResponseContainer rc(0);
        Tapped result;
        result.code = player->cmdTapForMana(cmd, rc, ges);
        if (auto *re = dynamic_cast<Response_TapForMana *>(rc.getResponseExtension())) {
            result.response = *re;
            result.hasResponse = true;
        }
        return result;
    }

    static Response::ResponseCode undoMana(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoMana cmd;
        ResponseContainer rc(0);
        return player->cmdUndoMana(cmd, rc, ges);
    }

    static QString reasonOf(const GameEventStorage &ges, Event_GameLogNotice::NoticeType type)
    {
        const auto notices = noticesOf(ges, type);
        return notices.isEmpty() ? QString() : QString::fromStdString(notices.first().reason());
    }
};

class ActivateTest : public ActivateAbilityTest
{
protected:
    /// Puts the seer on the battlefield and returns it.
    Server_Card *seer()
    {
        return put(players[0], QStringLiteral("Test Seer"));
    }

    Response::ResponseCode
    activate(Server_Card *card, int index, GameEventStorage &ges, bool payCost = false, Server_Player *who = nullptr)
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        cmd.set_ability_index(index);
        cmd.set_pay_cost(payCost);
        ResponseContainer rc(0);
        return (who ? who : players[0])->cmdActivateAbility(cmd, rc, ges);
    }

    Response::ResponseCode resolve(Server_Card *token, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(token->getId());
        ResponseContainer rc(0);
        return players[0]->cmdResolveCard(cmd, rc, ges);
    }

    /// Command_QueryCardSupport for @p card by id and name, as players[0].
    Response_CardSupport query(Server_Card *card)
    {
        Command_QueryCardSupport cmd;
        cmd.set_card_name(card->getName().toStdString());
        cmd.set_card_id(static_cast<uint32_t>(card->getId()));
        ResponseContainer rc(0);
        EXPECT_EQ(players[0]->cmdQueryCardSupport(cmd, rc), Response::RespOk);
        Response_CardSupport answer;
        if (auto *re = dynamic_cast<Response_CardSupport *>(rc.getResponseExtension())) {
            answer = *re;
        }
        return answer;
    }

    static int life(Server_Player *player)
    {
        return player->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount();
    }

    Server_Card *stackTop()
    {
        const QList<Server_Card *> cards = zone(players[0], ZoneNames::STACK)->getCards();
        return cards.isEmpty() ? nullptr : cards.last();
    }
};

TEST_F(ActivateTest, PutsAnAbilityTokenOnTheStackAndResolvesIt)
{
    startGame();
    Server_Card *card = seer();
    ASSERT_NE(card, nullptr);
    const int handBefore = zone(players[0], ZoneNames::HAND)->getCards().size();
    GameEventStorage ges;
    ASSERT_EQ(activate(card, 1, ges), Response::RespOk);
    Server_Card *token = stackTop();
    ASSERT_NE(token, nullptr);
    EXPECT_TRUE(token->isOfferedAbility());
    EXPECT_EQ(token->getOfferedAbility(), 1);
    EXPECT_EQ(token->getName(), QStringLiteral("Test Seer"));
    EXPECT_NE(token->getAnnotation().indexOf(QStringLiteral("Draw a card.")), -1);
    const auto notices = noticesOf(ges, Event_GameLogNotice::ABILITY_ACTIVATED);
    ASSERT_EQ(notices.size(), 1);
    EXPECT_EQ(notices[0].card_id(), token->getId());
    EXPECT_EQ(notices[0].value(), 1);
    // The ability is not paid by activating it: the permanent stays untapped, the pool untouched.
    EXPECT_FALSE(card->getTapped());
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), handBefore);

    GameEventStorage ges2;
    ASSERT_EQ(resolve(token, ges2), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), handBefore + 1);
    EXPECT_EQ(zone(players[0], ZoneNames::STACK)->getCards().size(), 0);
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().contains(card), true);
}

namespace
{
/// The first Event_CreateToken in @p ges, or false when there is none.
bool createTokenOf(const GameEventStorage &ges, Event_CreateToken &out)
{
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_CreateToken::ext)) {
            out = event.GetExtension(Event_CreateToken::ext);
            return true;
        }
    }
    return false;
}
} // namespace

TEST_F(ActivateTest, AnAbilityTokenIsMarkedAsAnAbilityNotACopyOfItsSource)
{
    startGame();
    Server_Card *card = seer();
    GameEventStorage ges;
    ASSERT_EQ(activate(card, 1, ges), Response::RespOk);
    Server_Card *token = stackTop();
    ASSERT_NE(token, nullptr);

    Event_CreateToken created;
    ASSERT_TRUE(createTokenOf(ges, created));
    EXPECT_TRUE(created.ability_token());
    EXPECT_EQ(created.ability_source_id(), card->getId());
    EXPECT_EQ(created.ability_index(), 1);
    EXPECT_EQ(created.card_id(), token->getId());

    ServerInfo_Card info;
    token->getInfo(&info);
    EXPECT_TRUE(info.ability_token());
    EXPECT_EQ(info.ability_source_id(), card->getId());
    EXPECT_EQ(info.ability_index(), 1);

    const auto notices = noticesOf(ges, Event_GameLogNotice::ABILITY_ACTIVATED);
    ASSERT_EQ(notices.size(), 1);
    EXPECT_EQ(notices[0].source_card_id(), card->getId());
    EXPECT_EQ(notices[0].card_name(), "Test Seer");

    // The permanent itself is not marked.
    ServerInfo_Card sourceInfo;
    card->getInfo(&sourceInfo);
    EXPECT_FALSE(sourceInfo.ability_token());
    EXPECT_FALSE(sourceInfo.has_ability_index());
}

TEST_F(ActivateTest, TokenThenCountedPumpCountsTheNewToken)
{
    // The +X is counted over the board as the earlier link will leave it: the new Heartwood is an artifact you
    // control, so X is 1 (webatrice #120: the ability "did nothing").
    startGame();
    Server_Card *elder = put(players[0], QStringLiteral("Test Elder"));
    ASSERT_NE(elder, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(activate(elder, 0, ges), Response::RespOk);
    Server_Card *token = stackTop();
    ASSERT_NE(token, nullptr);
    const int tableBefore = zone(players[0], ZoneNames::TABLE)->getCards().size();

    GameEventStorage ges2;
    ASSERT_EQ(resolve(token, ges2), Response::RespOk);
    EXPECT_TRUE(noticesOf(ges2, Event_GameLogNotice::RESOLVE_REFUSED).isEmpty());
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().size(), tableBefore + 1);
    ASSERT_EQ(game->buffs().getEotBuffs().size(), 1);
    EXPECT_EQ(game->buffs().getEotBuffs().first().addPower, 1);
    EXPECT_EQ(game->buffs().getEotBuffs().first().targetCardId, elder->getId());
}

TEST_F(ActivateTest, UndoingAResolveBringsTheAbilityTokenBackMarked)
{
    startGame();
    Server_Card *card = seer();
    GameEventStorage ges;
    ASSERT_EQ(activate(card, 1, ges), Response::RespOk);
    GameEventStorage ges2;
    ASSERT_EQ(resolve(stackTop(), ges2), Response::RespOk);
    ASSERT_EQ(zone(players[0], ZoneNames::STACK)->getCards().size(), 0);
    Command_UndoResolve undo;
    ResponseContainer rc(0);
    GameEventStorage ges3;
    ASSERT_EQ(players[0]->cmdUndoResolve(undo, rc, ges3), Response::RespOk);
    ASSERT_NE(stackTop(), nullptr);
    Event_CreateToken created;
    ASSERT_TRUE(createTokenOf(ges3, created));
    EXPECT_TRUE(created.ability_token());
    EXPECT_EQ(created.ability_source_id(), card->getId());
    EXPECT_EQ(created.ability_index(), 1);
}

TEST_F(ActivateTest, DecliningIsMovingTheTokenOffTheStack)
{
    startGame();
    Server_Card *card = seer();
    const int handBefore = zone(players[0], ZoneNames::HAND)->getCards().size();
    GameEventStorage ges;
    ASSERT_EQ(activate(card, 1, ges), Response::RespOk);
    Server_Card *token = stackTop();
    ASSERT_NE(token, nullptr);
    CardToMove move;
    move.set_card_id(token->getId());
    GameEventStorage ges2;
    ASSERT_EQ(players[0]->moveCard(ges2, zone(players[0], ZoneNames::STACK), {&move},
                                   zone(players[0], ZoneNames::GRAVE), 0, 0),
              Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::STACK)->getCards().size(), 0);
    EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().size(), 0); // an ability token is not a card
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), handBefore);
}

TEST_F(ActivateTest, RefusesOnlyWhatCannotRun)
{
    startGame();
    Server_Card *card = seer();
    GameEventStorage ges;
    // Ability 0 is a mana ability: it stays on TapForMana.
    EXPECT_EQ(activate(card, 0, ges), Response::RespFunctionNotAllowed);
    // No such index, and an index that is not an activated ability.
    EXPECT_EQ(activate(card, 9, ges), Response::RespContextError);
    // An unsupported chain keeps the existing reason.
    GameEventStorage gesBogus;
    EXPECT_EQ(activate(card, 2, gesBogus), Response::RespFunctionNotAllowed);
    EXPECT_NE(reasonOf(gesBogus, Event_GameLogNotice::RESOLVE_REFUSED).indexOf(QStringLiteral("Bogus")), -1);
    // A card that is not on the sender's battlefield.
    EXPECT_EQ(activate(nullptr, 1, ges), Response::RespNameNotFound);
    EXPECT_EQ(zone(players[0], ZoneNames::STACK)->getCards().size(), 0);
    // A face with an unsupported static keeps the whole card manual.
    Server_Card *moon = put(players[0], QStringLiteral("Test Moon"));
    GameEventStorage ges2;
    // (an unknown Mode$ has no spec; the Continuous Moon effect is supported since LOSE-ABILITIES.)
    EXPECT_EQ(activate(moon, 0, ges2), Response::RespFunctionNotAllowed);
    EXPECT_NE(reasonOf(ges2, Event_GameLogNotice::RESOLVE_REFUSED).indexOf(QStringLiteral("CantStormCast")), -1);
    EXPECT_EQ(zone(players[0], ZoneNames::STACK)->getCards().size(), 0);
    // Only the controller can activate it.
    EXPECT_EQ(activate(card, 1, ges2, false, players[1]), Response::RespNameNotFound);
}

TEST_F(ActivateTest, AutomationOffAutomatesNothing)
{
    startGame(false);
    Server_Card *card = seer();
    GameEventStorage ges;
    EXPECT_EQ(activate(card, 1, ges), Response::RespFunctionNotAllowed);
    EXPECT_EQ(zone(players[0], ZoneNames::STACK)->getCards().size(), 0);
    EXPECT_TRUE(ges.getGameEventList().isEmpty());
}

TEST_F(ActivateTest, CostIsOfferedThroughPayCostNeverRequired)
{
    startGame();
    Server_Card *card = seer();
    Server_Card *forest = put(players[0], QStringLiteral("Forest"));
    GameEventStorage ges;
    ASSERT_EQ(tap(players[0], forest, ges).code, Response::RespOk);
    ASSERT_EQ(pool(players[0], QStringLiteral("g")), 1);

    // pay_cost off: nothing is spent. The token then answers PayCost with the ability's own cost ({1}).
    GameEventStorage ges2;
    ASSERT_EQ(activate(card, 1, ges2), Response::RespOk);
    EXPECT_EQ(pool(players[0], QStringLiteral("g")), 1);
    Server_Card *token = stackTop();
    ASSERT_NE(token, nullptr);
    Command_PayCost pay;
    pay.set_card_id(token->getId());
    pay.set_preview(true);
    ResponseContainer rc(0);
    GameEventStorage ges3;
    ASSERT_EQ(players[0]->cmdPayCost(pay, rc, ges3), Response::RespOk);
    auto *re = dynamic_cast<Response_PayCost *>(rc.getResponseExtension());
    ASSERT_NE(re, nullptr);
    EXPECT_EQ(re->cost(), "1");
    EXPECT_TRUE(re->needs_tap()); // {T} stays by hand
    EXPECT_EQ(pool(players[0], QStringLiteral("g")), 1);

    // pay_cost on: paid from the pool when there is one way to, and recorded as one undo step.
    GameEventStorage ges4;
    ASSERT_EQ(activate(card, 1, ges4, true), Response::RespOk);
    EXPECT_EQ(pool(players[0], QStringLiteral("g")), 0);
    EXPECT_TRUE(reasonOf(ges4, Event_GameLogNotice::ABILITY_ACTIVATED).isEmpty() ||
                reasonOf(ges4, Event_GameLogNotice::ABILITY_ACTIVATED).contains(QStringLiteral("tap")));
    GameEventStorage ges5;
    ASSERT_EQ(undoMana(players[0], ges5), Response::RespOk);
    EXPECT_EQ(pool(players[0], QStringLiteral("g")), 1);
}

TEST_F(ActivateTest, AShortPoolDoesNotBlockActivation)
{
    startGame();
    Server_Card *card = seer();
    GameEventStorage ges;
    ASSERT_EQ(activate(card, 3, ges, true), Response::RespOk); // GainLife costs {5}; the pool is empty
    const auto notices = noticesOf(ges, Event_GameLogNotice::ABILITY_ACTIVATED);
    ASSERT_EQ(notices.size(), 1);
    EXPECT_NE(notices[0].reason().find("not paid"), std::string::npos);
    ASSERT_NE(stackTop(), nullptr);
    const int before = life(players[0]);
    GameEventStorage ges2;
    ASSERT_EQ(resolve(stackTop(), ges2), Response::RespOk);
    EXPECT_EQ(life(players[0]), before + 3);
}

TEST_F(ActivateTest, ManualTappingStaysUnchanged)
{
    startGame();
    Server_Card *card = seer();
    card->setSummoningSick(false);
    GameEventStorage ges;
    ASSERT_EQ(activate(card, 1, ges), Response::RespOk);
    // Tapping by hand, and tapping for mana, work as before with an ability token on the stack.
    GameEventStorage ges2;
    ASSERT_EQ(tap(players[0], card, ges2, 0).code, Response::RespOk);
    EXPECT_TRUE(card->getTapped());
    EXPECT_EQ(pool(players[0], QStringLiteral("u")), 1);
}

TEST_F(ActivateTest, ACostOfOnlyTapIsPaidByActivating)
{
    startGame();
    Server_Card *card = put(players[0], QStringLiteral("Test Tapper"));
    ASSERT_NE(card, nullptr);
    card->setSummoningSick(false);
    const int lifeBefore = life(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(activate(card, 0, ges), Response::RespOk); // no pay_cost: there is nothing to choose
    EXPECT_TRUE(card->getTapped());
    EXPECT_TRUE(reasonOf(ges, Event_GameLogNotice::ABILITY_ACTIVATED).isEmpty());

    // It is part of the activation, not a mana action of its own (undone with it: undo_top_rewind_test).
    GameEventStorage undoGes;
    EXPECT_NE(undoMana(players[0], undoGes), Response::RespOk);
    EXPECT_TRUE(card->getTapped());

    ASSERT_NE(stackTop(), nullptr);
    GameEventStorage resolveGes;
    ASSERT_EQ(resolve(stackTop(), resolveGes), Response::RespOk);
    EXPECT_EQ(life(players[0]), lifeBefore + 3);
}

TEST_F(ActivateTest, ATapOnlyCostThatCannotBePaidIsLeftToThePlayer)
{
    startGame();
    Server_Card *card = put(players[0], QStringLiteral("Test Tapper"));
    ASSERT_NE(card, nullptr);
    // Tapped by hand first, then activated: that tap was the cost.
    card->setSummoningSick(false);
    card->setTapped(true);
    GameEventStorage ges;
    ASSERT_EQ(activate(card, 0, ges), Response::RespOk);
    EXPECT_TRUE(card->getTapped());
    EXPECT_TRUE(reasonOf(ges, Event_GameLogNotice::ABILITY_ACTIVATED).isEmpty());
    GameEventStorage undoGes;
    EXPECT_NE(undoMana(players[0], undoGes), Response::RespOk) << "nothing was paid by the server";

    // Summoning sick: activation is never refused for it, but the server does not tap.
    card->setTapped(false);
    card->setSummoningSick(true);
    GameEventStorage ges2;
    ASSERT_EQ(activate(card, 0, ges2), Response::RespOk);
    EXPECT_FALSE(card->getTapped());
}

TEST_F(ActivateTest, PayCostTapsForAPrintedAbilityWithItsMana)
{
    startGame();
    Server_Card *card = put(players[0], QStringLiteral("Test Tapper"));
    Server_Card *forest = put(players[0], QStringLiteral("Forest"));
    ASSERT_TRUE(card && forest);
    card->setSummoningSick(false);

    // The mana is short, so nothing of the cost is paid.
    GameEventStorage shortGes;
    ASSERT_EQ(activate(card, 1, shortGes, true), Response::RespOk);
    EXPECT_FALSE(card->getTapped());

    GameEventStorage tapGes;
    ASSERT_EQ(tap(players[0], forest, tapGes).code, Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(activate(card, 1, ges, true), Response::RespOk);
    EXPECT_TRUE(card->getTapped());
    EXPECT_EQ(pool(players[0], QStringLiteral("g")), 0);

    GameEventStorage undoGes;
    ASSERT_EQ(undoMana(players[0], undoGes), Response::RespOk);
    EXPECT_FALSE(card->getTapped());
    EXPECT_EQ(pool(players[0], QStringLiteral("g")), 1);
}

TEST_F(ActivateTest, ASourceItsOwnCostSacrificesIsNotTappedInTheGraveyard)
{
    startGame();
    Server_Card *card = put(players[0], QStringLiteral("Test Tapper"));
    ASSERT_NE(card, nullptr);
    card->setSummoningSick(false);
    GameEventStorage ges;
    ASSERT_EQ(activate(card, 2, ges, true), Response::RespOk);
    const QList<Server_Card *> grave = zone(players[0], ZoneNames::GRAVE)->getCards();
    ASSERT_EQ(grave.size(), 1);
    EXPECT_FALSE(grave.first()->getTapped());

    GameEventStorage undoGes;
    ASSERT_EQ(undoMana(players[0], undoGes), Response::RespOk);
    EXPECT_TRUE(zone(players[0], ZoneNames::GRAVE)->getCards().isEmpty());
}

TEST_F(ActivateTest, AbilityListUsesTheIndicesActivationExpects)
{
    startGame();
    Server_Card *card = seer();
    Response_CardSupport support;
    ASSERT_TRUE(serverrules::describeCardSupport(&server.library, QStringLiteral("Test Seer"), QString(), support));
    ASSERT_EQ(support.abilities_size(), 4);
    for (const auto &entry : support.abilities()) {
        GameEventStorage ges;
        const Response::ResponseCode code = activate(card, static_cast<int>(entry.ability_index()), ges);
        // The list agrees with what Command_ActivateAbility does for every index it names.
        EXPECT_EQ(code == Response::RespOk, entry.automated()) << entry.ability_index();
        EXPECT_EQ(entry.reason().empty(), entry.automated()) << entry.ability_index();
    }
    // Mana ability: flagged, not automated, with a reason.
    EXPECT_EQ(support.abilities(0).ability_index(), 0u);
    EXPECT_TRUE(support.abilities(0).is_mana_ability());
    EXPECT_FALSE(support.abilities(0).automated());
    EXPECT_FALSE(support.abilities(0).reason().empty());
    // A supported ability carries its description and cost.
    EXPECT_EQ(support.abilities(1).ability_index(), 1u);
    EXPECT_FALSE(support.abilities(1).is_mana_ability());
    EXPECT_TRUE(support.abilities(1).automated());
    EXPECT_EQ(support.abilities(1).text(), "Draw a card.");
    EXPECT_EQ(support.abilities(1).cost(), "1 T");
    // An unsupported chain says why, and falls back to the cost and API name when it has no description.
    EXPECT_FALSE(support.abilities(2).automated());
    EXPECT_NE(support.abilities(2).reason().find("Bogus"), std::string::npos);
    EXPECT_EQ(support.abilities(3).text(), "5: GainLife");
}

TEST_F(ActivateTest, AbilityListSkipsSpellsAndIsAnsweredWithAutomationOff)
{
    startGame(false);
    Response_CardSupport charm;
    ASSERT_TRUE(serverrules::describeCardSupport(&server.library, QStringLiteral("Test Charm"), QString(), charm));
    EXPECT_EQ(charm.abilities_size(), 0); // an SP line is cast, not activated
    Response_CardSupport seerInfo;
    ASSERT_TRUE(serverrules::describeCardSupport(&server.library, QStringLiteral("Test Seer"), QString(), seerInfo));
    EXPECT_EQ(seerInfo.abilities_size(), 4);
}

TEST_F(ActivateTest, EntriesCarryTheZoneTheyActivateFrom)
{
    startGame();
    Server_Card *card = seer();
    ASSERT_NE(card, nullptr);
    const Response_CardSupport support = query(card);
    ASSERT_EQ(support.abilities_size(), 4);
    for (const auto &entry : support.abilities()) {
        EXPECT_EQ(entry.zone(), "table") << entry.ability_index();
    }
    // A Cycling keyword is activated from the hand, even while the card is on the battlefield.
    Server_Card *cycler = put(players[0], QStringLiteral("Test Cycler"));
    ASSERT_NE(cycler, nullptr);
    const Response_CardSupport cycling = query(cycler);
    ASSERT_EQ(cycling.abilities_size(), 1);
    EXPECT_TRUE(cycling.abilities(0).is_cycling());
    EXPECT_EQ(cycling.abilities(0).zone(), "hand");
}

TEST_F(ActivateTest, AGrantedAbilityIsListedWithItsKeyAndActivatesByIt)
{
    startGame();
    Server_Card *giver = put(players[0], QStringLiteral("Test Giver"));
    ASSERT_NE(giver, nullptr);
    Server_Card *card = seer();
    ASSERT_NE(card, nullptr);
    const Response_CardSupport support = query(card);
    ASSERT_EQ(support.abilities_size(), 5); // the four printed ones, then the granted one
    const auto &entry = support.abilities(4);
    const std::string key =
        QStringLiteral("G:%1:%2:Gain").arg(players[0]->getPlayerId()).arg(giver->getId()).toStdString();
    EXPECT_EQ(entry.ability_key(), key);
    EXPECT_EQ(entry.zone(), "table");
    EXPECT_EQ(entry.text(), "Gain a life.");
    EXPECT_EQ(entry.cost(), "0");
    EXPECT_TRUE(entry.automated());
    EXPECT_TRUE(entry.reason().empty());
    EXPECT_FALSE(entry.is_mana_ability());
    // The listed key is what Command_ActivateAbility takes.
    Command_ActivateAbility cmd;
    cmd.set_card_id(card->getId());
    cmd.set_ability_key(entry.ability_key());
    ResponseContainer rc(0);
    GameEventStorage ges;
    EXPECT_EQ(players[0]->cmdActivateAbility(cmd, rc, ges), Response::RespOk);
}

TEST_F(ActivateTest, AGainedAbilityIsListedAndActivatesByItsKey)
{
    startGame();
    Server_Card *snatcher = put(players[0], QStringLiteral("Test Snatcher"));
    ASSERT_NE(snatcher, nullptr);
    Server_Card *spirit = put(players[0], QStringLiteral("Test Spirit"));
    ASSERT_NE(spirit, nullptr);
    CardToMove move;
    move.set_card_id(spirit->getId());
    GameEventStorage ges;
    ASSERT_EQ(players[0]->moveCard(ges, zone(players[0], ZoneNames::TABLE), {&move}, zone(players[0], ZoneNames::GRAVE),
                                   0, 0),
              Response::RespOk);
    const std::string key =
        QStringLiteral("G:%1:%2:Test Spirit#0").arg(players[0]->getPlayerId()).arg(snatcher->getId()).toStdString();
    const Response_CardSupport support = query(snatcher);
    bool listed = false;
    for (const auto &entry : support.abilities()) {
        if (entry.ability_key() == key) {
            listed = true;
            EXPECT_EQ(entry.zone(), "table");
            EXPECT_TRUE(entry.automated());
            EXPECT_EQ(entry.text(), "Gain 2 life.");
        }
    }
    EXPECT_TRUE(listed);
    Command_ActivateAbility cmd;
    cmd.set_card_id(snatcher->getId());
    cmd.set_ability_key(key);
    ResponseContainer rc(0);
    GameEventStorage activateGes;
    EXPECT_EQ(players[0]->cmdActivateAbility(cmd, rc, activateGes), Response::RespOk);
}

class LoyaltyTest : public ActivateTest
{
protected:
    static int loyaltyOf(const Server_Card *card)
    {
        return card->getCounters().value(card->counterIdForType(QStringLiteral("loyalty")), 0);
    }

    Server_Card *walker()
    {
        Server_Card *card = put(players[0], QStringLiteral("Test Walker"));
        GameEventStorage ges;
        game->applyEnterReplacements(ges);
        return card;
    }

    Response::ResponseCode payToken(GameEventStorage &ges)
    {
        Command_PayCost pay;
        pay.set_card_id(stackTop()->getId());
        ResponseContainer rc(0);
        return players[0]->cmdPayCost(pay, rc, ges);
    }
};

TEST_F(LoyaltyTest, EntersWithPrintedLoyaltyAndAbilitiesAreSupported)
{
    startGame();
    Server_Card *card = walker();
    EXPECT_EQ(loyaltyOf(card), 4);
    Response_CardSupport info;
    ASSERT_TRUE(serverrules::describeCardSupport(&server.library, QStringLiteral("Test Walker"), QString(), info));
    EXPECT_EQ(info.abilities_size(), 3);
}

TEST_F(LoyaltyTest, PlusCostAddsCountersAndSecondActivationIsRefused)
{
    startGame();
    Server_Card *card = walker();
    GameEventStorage ges;
    ASSERT_EQ(activate(card, 0, ges, true), Response::RespOk);
    EXPECT_EQ(loyaltyOf(card), 5);
    GameEventStorage ges2;
    EXPECT_NE(activate(card, 2, ges2, true), Response::RespOk);
    EXPECT_FALSE(reasonOf(ges2, Event_GameLogNotice::RESOLVE_REFUSED).isEmpty());
    EXPECT_EQ(loyaltyOf(card), 5);
}

TEST_F(LoyaltyTest, MinusCostUltimateAndUndo)
{
    startGame();
    Server_Card *card = walker();
    GameEventStorage ges;
    ASSERT_EQ(activate(card, 2, ges, true), Response::RespOk);
    EXPECT_EQ(loyaltyOf(card), 2);
    GameEventStorage ges2;
    ASSERT_EQ(undoMana(players[0], ges2), Response::RespOk);
    EXPECT_EQ(loyaltyOf(card), 4);
    // The undo gives the turn's activation back.
    GameEventStorage ges3;
    ASSERT_EQ(activate(card, 0, ges3, true), Response::RespOk);
    EXPECT_EQ(loyaltyOf(card), 5);
}

TEST_F(LoyaltyTest, LoyaltyCostIsPaidAtActivationWithoutPayCost)
{
    startGame();
    Server_Card *card = walker();
    GameEventStorage ges;
    ASSERT_EQ(activate(card, 0, ges, false), Response::RespOk); // the web client sends no pay_cost
    EXPECT_EQ(loyaltyOf(card), 5);
    GameEventStorage ges2;
    EXPECT_NE(activate(card, 2, ges2, false), Response::RespOk); // one loyalty ability per turn
    EXPECT_EQ(loyaltyOf(card), 5);
    GameEventStorage ges3;
    ASSERT_EQ(undoMana(players[0], ges3), Response::RespOk);
    EXPECT_EQ(loyaltyOf(card), 4);
    GameEventStorage ges4;
    ASSERT_EQ(activate(card, 2, ges4, false), Response::RespOk); // -2
    EXPECT_EQ(loyaltyOf(card), 2);
    GameEventStorage ges5;
    ASSERT_EQ(undoMana(players[0], ges5), Response::RespOk);
    EXPECT_EQ(loyaltyOf(card), 4);
}

TEST_F(LoyaltyTest, InsufficientLoyaltyIsRefusedAndNothingChanges) // CR 606.6
{
    startGame();
    Server_Card *card = walker();
    Server_CardZone *stack = players[0]->getZones().value(ZoneNames::STACK);
    Server_CardZone *table = players[0]->getZones().value(ZoneNames::TABLE);
    const int stackBefore = stack->getCards().size();
    const int tableBefore = table->getCards().size();
    for (const bool payCost : {false, true}) {
        GameEventStorage ges;
        EXPECT_EQ(activate(card, 1, ges, payCost), Response::RespContextError); // -5 with 4 loyalty
        EXPECT_EQ(loyaltyOf(card), 4);
        EXPECT_EQ(stack->getCards().size(), stackBefore);
        EXPECT_EQ(table->getCards().size(), tableBefore);
        EXPECT_TRUE(reasonOf(ges, Event_GameLogNotice::RESOLVE_REFUSED).contains(QStringLiteral("loyalty")));
    }
    // The refused attempt did not use up the turn's loyalty ability.
    GameEventStorage ges;
    EXPECT_EQ(activate(card, 0, ges, false), Response::RespOk);
    EXPECT_EQ(loyaltyOf(card), 5);
}

TEST_F(LoyaltyTest, ExactLoyaltyIsAllowedAndLeavesZero)
{
    startGame();
    Server_Card *card = walker();
    ASSERT_TRUE(card->setCounterByType(QStringLiteral("loyalty"), 2));
    GameEventStorage ges;
    ASSERT_EQ(activate(card, 2, ges, true), Response::RespOk);
    EXPECT_EQ(loyaltyOf(card), 0);
    EXPECT_TRUE(reasonOf(ges, Event_GameLogNotice::ABILITY_ACTIVATED).contains(QStringLiteral("graveyard")));
}

TEST_F(LoyaltyTest, AutomationOffLeavesLoyaltyToManualPlay)
{
    startGame(false);
    Server_Card *card = walker();
    const int before = loyaltyOf(card);
    GameEventStorage ges;
    EXPECT_EQ(activate(card, 1, ges, true), Response::RespFunctionNotAllowed); // nothing automated, as before
    EXPECT_EQ(loyaltyOf(card), before);
    EXPECT_TRUE(card->setCounterByType(QStringLiteral("loyalty"), 1)); // manual counter edits stay free
    EXPECT_EQ(loyaltyOf(card), 1);
}

class LimitTest : public ActivateTest
{
protected:
    Server_Card *limiter()
    {
        return put(players[0], QStringLiteral("Test Limiter"));
    }

    void finish(Server_Card *token)
    {
        GameEventStorage ges;
        ASSERT_EQ(resolve(token, ges), Response::RespOk);
    }
};

TEST_F(LimitTest, SupportReadsTheTimingParamsOnAnyApi)
{
    startGame();
    Response_CardSupport info;
    ASSERT_TRUE(serverrules::describeCardSupport(&server.library, QStringLiteral("Test Limiter"), QString(), info));
    ASSERT_EQ(info.abilities_size(), 6);
    // Draw with a limit and PutCounter with sorcery speed are automated; a limit that is not a number is not.
    EXPECT_TRUE(info.abilities(0).automated());
    EXPECT_TRUE(info.abilities(1).automated());
    EXPECT_FALSE(info.abilities(2).automated());
    // t8-096: a limit the server can count from the board is automated.
    EXPECT_TRUE(info.abilities(4).automated());
    EXPECT_TRUE(info.abilities(5).automated());
}

TEST_F(LimitTest, LimitRefusesTheThirdActivationAndResetsNextTurn)
{
    startGame();
    Server_Card *card = limiter();
    for (int i = 0; i < 2; ++i) {
        GameEventStorage ges;
        ASSERT_EQ(activate(card, 0, ges), Response::RespOk);
        finish(stackTop());
    }
    GameEventStorage refusedGes;
    EXPECT_EQ(activate(card, 0, refusedGes), Response::RespContextError);
    EXPECT_FALSE(reasonOf(refusedGes, Event_GameLogNotice::RESOLVE_REFUSED).isEmpty());
    EXPECT_EQ(zone(players[0], ZoneNames::STACK)->getCards().size(), 0);
    // Another ability of the same card has its own count.
    GameEventStorage other;
    EXPECT_EQ(activate(card, 1, other), Response::RespOk);
    finish(stackTop());
    // A new turn clears the count.
    game->turn().nextTurn();
    GameEventStorage again;
    EXPECT_EQ(activate(card, 0, again), Response::RespOk);
}

TEST_F(LimitTest, LeavingAndReturningResetsTheCount)
{
    startGame();
    Server_Card *card = limiter();
    for (int i = 0; i < 2; ++i) {
        GameEventStorage ges;
        ASSERT_EQ(activate(card, 0, ges), Response::RespOk);
        finish(stackTop());
    }
    EXPECT_EQ(card->getActivationCount(0, game->getTurnEpoch()), 2);
    card->clearActivations();
    EXPECT_EQ(card->getActivationCount(0, game->getTurnEpoch()), 0);
}

TEST_F(LimitTest, CountedLimitRefusesAtTheCount)
{
    startGame();
    Server_Card *card = limiter();
    // X counts the creatures you control; the limiter itself is one, so one activation is allowed and the next refused.
    GameEventStorage first;
    ASSERT_EQ(activate(card, 4, first), Response::RespOk);
    finish(stackTop());
    GameEventStorage refused;
    EXPECT_EQ(activate(card, 4, refused), Response::RespContextError);
    // A limit whose count is 0 refuses the first activation.
    GameEventStorage zero;
    EXPECT_EQ(activate(card, 5, zero), Response::RespContextError);
}

TEST_F(LimitTest, UndoingAResolveKeepsTheActivationCounted)
{
    startGame();
    Server_Card *card = limiter();
    GameEventStorage ges;
    ASSERT_EQ(activate(card, 0, ges), Response::RespOk);
    finish(stackTop());
    Command_UndoResolve undo;
    ResponseContainer rc(0);
    GameEventStorage undoGes;
    ASSERT_EQ(players[0]->cmdUndoResolve(undo, rc, undoGes), Response::RespOk);
    // The ability is back on the stack: still one activation this turn, so one more is allowed and a third is not.
    EXPECT_EQ(card->getActivationCount(0, game->getTurnEpoch()), 1);
    GameEventStorage second;
    EXPECT_EQ(activate(card, 0, second), Response::RespOk);
    GameEventStorage third;
    EXPECT_EQ(activate(card, 0, third), Response::RespContextError);
}

TEST_F(LimitTest, SorcerySpeedIsAdvisoryOutsideYourMainPhase)
{
    startGame();
    Server_Card *card = limiter();
    game->turn().setActivePlayer(0);
    game->turn().setActivePhase(4); // combat
    GameEventStorage late;
    ASSERT_EQ(activate(card, 1, late), Response::RespOk);
    EXPECT_NE(reasonOf(late, Event_GameLogNotice::ABILITY_ACTIVATED).indexOf(QStringLiteral("sorcery speed")), -1);
    finish(stackTop());
    game->turn().setActivePhase(3); // first main phase, empty stack
    GameEventStorage ok;
    ASSERT_EQ(activate(card, 1, ok), Response::RespOk);
    EXPECT_EQ(reasonOf(ok, Event_GameLogNotice::ABILITY_ACTIVATED).indexOf(QStringLiteral("sorcery speed")), -1);
    // With another object on the stack the advisory is back.
    GameEventStorage stacked;
    ASSERT_EQ(activate(card, 1, stacked), Response::RespOk);
    EXPECT_NE(reasonOf(stacked, Event_GameLogNotice::ABILITY_ACTIVATED).indexOf(QStringLiteral("sorcery speed")), -1);
}

TEST_F(LimitTest, DecliningAnActivationGivesTheUseBack)
{
    startGame();
    Server_Card *card = limiter();
    for (int i = 0; i < 3; ++i) {
        GameEventStorage ges;
        ASSERT_EQ(activate(card, 0, ges), Response::RespOk) << i;
        Server_Card *token = stackTop();
        CardToMove move;
        move.set_card_id(token->getId());
        GameEventStorage ges2;
        ASSERT_EQ(players[0]->moveCard(ges2, zone(players[0], ZoneNames::STACK), {&move},
                                       zone(players[0], ZoneNames::GRAVE), 0, 0),
                  Response::RespOk);
        EXPECT_EQ(card->getActivationCount(0, game->getTurnEpoch()), 0);
    }
    // Resolving, unlike declining, keeps the use.
    GameEventStorage ges;
    ASSERT_EQ(activate(card, 0, ges), Response::RespOk);
    finish(stackTop());
    EXPECT_EQ(card->getActivationCount(0, game->getTurnEpoch()), 1);
}

TEST_F(LimitTest, AutomationOffCountsAndRestrictsNothing)
{
    startGame(false);
    Server_Card *card = limiter();
    for (int i = 0; i < 3; ++i) {
        GameEventStorage ges;
        EXPECT_EQ(activate(card, 0, ges), Response::RespFunctionNotAllowed);
    }
    EXPECT_EQ(card->getActivationCount(0, game->getTurnEpoch()), 0);
    EXPECT_EQ(zone(players[0], ZoneNames::STACK)->getCards().size(), 0);
}

TEST_F(ActivateTest, ClueTokenActivatesPaysCostResolvesAndUndoes)
{
    startGame();
    Server_Player *p0 = players[0];
    Server_CardZone *table = zone(p0, ZoneNames::TABLE);
    Server_CardZone *stack = zone(p0, ZoneNames::STACK);
    Server_CardZone *hand = zone(p0, ZoneNames::HAND);

    Server_Card *forest1 = put(p0, QStringLiteral("Forest"));
    Server_Card *forest2 = put(p0, QStringLiteral("Forest"));
    ASSERT_NE(forest1, nullptr);
    ASSERT_NE(forest2, nullptr);
    {
        GameEventStorage tapGes;
        ASSERT_EQ(tap(p0, forest1, tapGes).code, Response::RespOk);
        ASSERT_EQ(tap(p0, forest2, tapGes).code, Response::RespOk);
    }
    ASSERT_EQ(pool(p0, QStringLiteral("g")), 2);

    GameEventStorage createGes;
    Server_Card *clue = p0->createTokenCard(table, {"Clue Token", QString(), "c_a_clue_draw", "Artifact Clue"}, 0, 0,
                                            QStringLiteral("{2}, Sacrifice this token: Draw a card."), true, createGes);
    ASSERT_NE(clue, nullptr);

    const Response_CardSupport support = query(clue);
    ASSERT_EQ(support.abilities_size(), 1);
    EXPECT_TRUE(support.abilities(0).automated());
    EXPECT_FALSE(support.abilities(0).is_mana_ability());

    // Activating with pay_cost=true spends {2} from the pool and sacrifices the Clue token.
    GameEventStorage actGes;
    ASSERT_EQ(activate(clue, 0, actGes, /*payCost=*/true), Response::RespOk);
    ASSERT_EQ(stack->getCards().size(), 1);
    Server_Card *abilityToken = stack->getCards().first();
    EXPECT_EQ(abilityToken->getTokenScript(), QStringLiteral("c_a_clue_draw"));
    EXPECT_EQ(pool(p0, QStringLiteral("g")), 0);
    EXPECT_EQ(table->getCards().size(), 2) << "the Clue token was sacrificed to pay the cost";

    // Undoing the payment restores the mana and the Clue token, and re-links the ability's source so
    // Command_PayCost can pay the cost again.
    GameEventStorage undoManaGes;
    ASSERT_EQ(undoMana(p0, undoManaGes), Response::RespOk);
    EXPECT_EQ(pool(p0, QStringLiteral("g")), 2);
    EXPECT_EQ(table->getCards().size(), 3) << "undo restored the sacrificed Clue token";
    ASSERT_NE(abilityToken->getOfferedTriggerSource(), nullptr)
        << "undo re-attached the recreated Clue token as the ability's source";
    EXPECT_EQ(abilityToken->getOfferedTriggerSource()->getTokenScript(), QStringLiteral("c_a_clue_draw"));

    Command_PayCost payCmd;
    payCmd.set_card_id(abilityToken->getId());
    ResponseContainer payRc(0);
    GameEventStorage payGes;
    const Response::ResponseCode payCode = p0->cmdPayCost(payCmd, payRc, payGes);
    auto *payRe = dynamic_cast<Response_PayCost *>(payRc.getResponseExtension());
    ASSERT_EQ(payCode, Response::RespOk) << (payRe ? payRe->DebugString() : std::string("no response"));
    EXPECT_EQ(pool(p0, QStringLiteral("g")), 0);
    EXPECT_EQ(table->getCards().size(), 2) << "re-paying sacrificed the restored Clue token";

    // Resolving the ability draws a card even though the Clue token is gone.
    const int handBefore = hand->getCards().size();
    GameEventStorage resolveGes;
    ASSERT_EQ(resolve(abilityToken, resolveGes), Response::RespOk);
    EXPECT_EQ(hand->getCards().size(), handBefore + 1);
    EXPECT_TRUE(stack->getCards().isEmpty());

    // Undoing the resolve puts the Clue ability back on the stack with its token script intact, so it resolves again.
    Command_UndoResolve undoResolveCmd;
    ResponseContainer undoRc(0);
    GameEventStorage undoResolveGes;
    ASSERT_EQ(p0->cmdUndoResolve(undoResolveCmd, undoRc, undoResolveGes), Response::RespOk);
    EXPECT_EQ(hand->getCards().size(), handBefore);
    ASSERT_EQ(stack->getCards().size(), 1);
    EXPECT_EQ(stack->getCards().first()->getTokenScript(), QStringLiteral("c_a_clue_draw"));

    GameEventStorage resolveAgainGes;
    ASSERT_EQ(resolve(stack->getCards().first(), resolveAgainGes), Response::RespOk);
    EXPECT_EQ(hand->getCards().size(), handBefore + 1);
}

TEST_F(ActivateTest, FoodTokenActivatesPaysCostAndResolves)
{
    startGame();
    Server_Player *p0 = players[0];
    Server_CardZone *table = zone(p0, ZoneNames::TABLE);
    Server_CardZone *stack = zone(p0, ZoneNames::STACK);

    Server_Card *forest1 = put(p0, QStringLiteral("Forest"));
    Server_Card *forest2 = put(p0, QStringLiteral("Forest"));
    ASSERT_TRUE(forest1 && forest2);
    {
        GameEventStorage tapGes;
        ASSERT_EQ(tap(p0, forest1, tapGes).code, Response::RespOk);
        ASSERT_EQ(tap(p0, forest2, tapGes).code, Response::RespOk);
    }
    ASSERT_EQ(pool(p0, QStringLiteral("g")), 2);

    GameEventStorage createGes;
    Server_Card *food =
        p0->createTokenCard(table, {"Food Token", QString(), "c_a_food_sac", "Artifact Food"}, 0, 0,
                            QStringLiteral("{2}, {T}, Sacrifice this token: You gain 3 life."), true, createGes);
    ASSERT_NE(food, nullptr);

    const int lifeBefore = pool(p0, QStringLiteral("life"));
    GameEventStorage actGes;
    ASSERT_EQ(activate(food, 0, actGes, /*payCost=*/true), Response::RespOk);
    ASSERT_EQ(stack->getCards().size(), 1);
    EXPECT_EQ(pool(p0, QStringLiteral("g")), 0);
    EXPECT_EQ(table->getCards().size(), 2) << "the Food token was sacrificed to pay the cost";

    GameEventStorage resolveGes;
    ASSERT_EQ(resolve(stack->getCards().first(), resolveGes), Response::RespOk);
    EXPECT_EQ(pool(p0, QStringLiteral("life")), lifeBefore + 3);
}

TEST_F(ActivateTest, CopiedClueAbilityOnStackResolves)
{
    startGame();
    Server_Player *p0 = players[0];
    Server_CardZone *table = zone(p0, ZoneNames::TABLE);
    Server_CardZone *stack = zone(p0, ZoneNames::STACK);
    Server_CardZone *hand = zone(p0, ZoneNames::HAND);

    GameEventStorage createGes;
    Server_Card *clue = p0->createTokenCard(table, {"Clue Token", QString(), "c_a_clue_draw", "Artifact Clue"}, 0, 0,
                                            QStringLiteral("{2}, Sacrifice this token: Draw a card."), true, createGes);
    ASSERT_NE(clue, nullptr);

    GameEventStorage actGes;
    ASSERT_EQ(activate(clue, 0, actGes, /*payCost=*/false), Response::RespOk);
    ASSERT_EQ(stack->getCards().size(), 1);
    Server_Card *abilityToken = stack->getCards().first();

    // Put Test Copier on the stack targeting the Clue's activated ability.
    Server_Card *copier = nullptr;
    for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
        const QList<Server_Card *> cards = zone(p0, from)->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == QLatin1String("Test Copier")) {
                CardToMove move;
                move.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? i : cards[i]->getId());
                GameEventStorage moveGes;
                ASSERT_EQ(p0->moveCard(moveGes, zone(p0, from), {&move}, stack, int(stack->getCards().size()), 0),
                          Response::RespOk);
                copier = stack->getCards().last();
                break;
            }
        }
        if (copier) {
            break;
        }
    }
    ASSERT_NE(copier, nullptr);

    Command_CreateArrow arrowCmd;
    arrowCmd.set_start_player_id(p0->getPlayerId());
    arrowCmd.set_start_zone(ZoneNames::STACK);
    arrowCmd.set_start_card_id(copier->getId());
    arrowCmd.set_target_player_id(p0->getPlayerId());
    arrowCmd.set_target_zone(ZoneNames::STACK);
    arrowCmd.set_target_card_id(abilityToken->getId());
    ResponseContainer arrowRc(0);
    GameEventStorage arrowGes;
    ASSERT_EQ(p0->cmdCreateArrow(arrowCmd, arrowRc, arrowGes), Response::RespOk);

    GameEventStorage copyGes;
    ASSERT_EQ(resolve(copier, copyGes), Response::RespOk)
        << reasonOf(copyGes, Event_GameLogNotice::RESOLVE_REFUSED).toStdString();
    ASSERT_EQ(stack->getCards().size(), 2);
    Server_Card *copiedAbility = stack->getCards().last();
    EXPECT_EQ(copiedAbility->getTokenScript(), QStringLiteral("c_a_clue_draw"));

    const int handBefore = hand->getCards().size();
    GameEventStorage resolveCopyGes;
    ASSERT_EQ(resolve(copiedAbility, resolveCopyGes), Response::RespOk);
    EXPECT_EQ(hand->getCards().size(), handBefore + 1);
}

TEST_F(ActivateTest, GrantedManaCostAbilityOnTokenActivatesPaysAndResolves)
{
    startGame();
    Server_Player *p0 = players[0];
    Server_CardZone *table = zone(p0, ZoneNames::TABLE);
    Server_CardZone *stack = zone(p0, ZoneNames::STACK);

    ASSERT_NE(put(p0, QStringLiteral("Test Paid Giver")), nullptr);
    Server_Card *forest = put(p0, QStringLiteral("Forest"));
    ASSERT_NE(forest, nullptr);
    {
        GameEventStorage tapGes;
        ASSERT_EQ(tap(p0, forest, tapGes).code, Response::RespOk);
    }
    ASSERT_EQ(pool(p0, QStringLiteral("g")), 1);

    GameEventStorage createGes;
    Server_Card *elf =
        p0->createTokenCard(table, {"Elf Token", QString(), "g_1_1_elf", "Creature Elf"}, 0, 0, QString(), true,
                            createGes, false, QStringLiteral("G"), QStringLiteral("1/1"));
    ASSERT_NE(elf, nullptr);

    const Response_CardSupport support = query(elf);
    ASSERT_EQ(support.abilities_size(), 1);
    EXPECT_TRUE(support.abilities(0).automated());
    ASSERT_FALSE(support.abilities(0).ability_key().empty());

    const int lifeBefore = pool(p0, QStringLiteral("life"));
    Command_ActivateAbility cmd;
    cmd.set_card_id(elf->getId());
    cmd.set_ability_index(support.abilities(0).ability_index());
    cmd.set_ability_key(support.abilities(0).ability_key());
    cmd.set_pay_cost(true);
    ResponseContainer rc(0);
    GameEventStorage actGes;
    ASSERT_EQ(p0->cmdActivateAbility(cmd, rc, actGes), Response::RespOk);
    ASSERT_EQ(stack->getCards().size(), 1);
    EXPECT_EQ(stack->getCards().first()->getTokenScript(), QStringLiteral("g_1_1_elf"));
    EXPECT_EQ(pool(p0, QStringLiteral("g")), 0) << "granted ability cost {1} was paid from the pool";

    GameEventStorage resolveGes;
    ASSERT_EQ(resolve(stack->getCards().first(), resolveGes), Response::RespOk);
    EXPECT_EQ(pool(p0, QStringLiteral("life")), lifeBefore + 2);
}

} // namespace
