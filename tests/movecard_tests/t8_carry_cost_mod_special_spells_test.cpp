/** @file t8_carry_cost_mod_special_spells_test.cpp
 *  @brief ReduceCost statics that name the plot special action (`ValidSpell$ Static.Plotting`, Doc Aurlock) price
 *         the plot payment; the unlock and face-down spell forms stay manual. Scripts are made-up cards.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_rules_capabilities.h"
#include "game/server_turn_service.h"
#include "movecard_test_fixture.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QFile>
#include <QList>
#include <QProcessEnvironment>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/event_set_counter.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_card_support.pb.h>
#include <libcockatrice/protocol/pb/response_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/response_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/alt_cast_spec.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/cost_modifier.h>
#include <libcockatrice/rules/mana_ability.h>
#include <libcockatrice/rules/spell_ability_selector.h>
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
    {"mountain", "Name:Mountain\nTypes:Basic Land Mountain\n"},
    {"plotter", "Name:Test Plotter\nManaCost:3 R\nTypes:Creature Bird\nPT:1/2\nK:Plot:1 R\n"},
    {"plotinstant", "Name:Test Plot Instant\nManaCost:3 R\nTypes:Instant\nK:Plot:R\n"
                    "A:SP$ GainLife | Cost$ 3 R | Defined$ You | LifeAmount$ 2\n"},
    {"docplot", "Name:Test Plot Discount\nManaCost:1\nTypes:Creature Bird\nPT:1/1\n"
                "S:Mode$ ReduceCost | ValidSpell$ Static.Plotting | AffectedZone$ Hand | Activator$ You | Amount$ 1\n"},
    {"docopp", "Name:Test Plot Opp Discount\nManaCost:1\nTypes:Creature Bird\nPT:1/1\n"
               "S:Mode$ ReduceCost | ValidSpell$ Static.Plotting | Activator$ Opponent | Amount$ 1\n"},
    {"docweird", "Name:Test Plot Weird\nManaCost:1\nTypes:Creature Bird\nPT:1/1\n"
                 "S:Mode$ ReduceCost | ValidSpell$ Static.Plotting | Activator$ You | Amount$ X\n"},
    {"plain", "Name:Test Plain Creature\nManaCost:2\nTypes:Creature Bear\nPT:2/2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Plotter", "Test Plot Instant", "Test Plain Creature", "Test Plot Discount",
                             "Test Plot Opp Discount", "Test Plot Weird"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Mountain", "main");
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

class PlotTest : public ActivateAbilityTest
{
protected:
    Server_Card *toHand(const QString &name)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            const QList<Server_Card *> cards = zone(players[0], from)->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() == name) {
                    if (qstrcmp(from, ZoneNames::HAND) == 0) {
                        return cards[i];
                    }
                    CardToMove move;
                    move.set_card_id(i);
                    GameEventStorage ges;
                    EXPECT_EQ(players[0]->moveCard(ges, zone(players[0], from), {&move},
                                                   zone(players[0], ZoneNames::HAND), 0, 0),
                              Response::RespOk);
                    return zone(players[0], ZoneNames::HAND)->getCards().last();
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    Server_Card *
    move(Server_Card *card, const char *from, const char *to, bool faceDown, GameEventStorage *use = nullptr)
    {
        CardToMove m;
        m.set_card_id(card->getId());
        m.set_face_down(faceDown);
        GameEventStorage local;
        GameEventStorage &ges = use ? *use : local;
        EXPECT_EQ(players[0]->moveCard(ges, zone(players[0], from), {&m}, zone(players[0], to), 0, 0),
                  Response::RespOk);
        return zone(players[0], to)->getCards().isEmpty() ? nullptr : zone(players[0], to)->getCards().last();
    }

    static void setPool(Server_Player *player, const char *name, int value)
    {
        for (Server_Counter *c : player->getCounters()) {
            if (c->getName() == QLatin1String(name)) {
                ASSERT_TRUE(c->setCount(value) || c->getCount() == value);
                return;
            }
        }
        ADD_FAILURE() << "no counter " << name;
    }

    /// Main phase of player 0's turn with an empty stack: where the plot action is legal.
    void mainPhase()
    {
        game->turn().setActivePlayer(0);
        game->turn().setActivePhase(3);
    }

    /// A later turn of player 0's: the epoch moves on.
    void nextOwnTurn()
    {
        game->turn().setActivePlayer(1);
        game->turn().setActivePlayer(0);
        game->turn().setActivePhase(3);
    }

    Server_Card *plot(const QString &name, GameEventStorage &ges)
    {
        Server_Card *card = toHand(name);
        if (!card) {
            return nullptr;
        }
        Command_MoveCard cmd;
        cmd.set_start_player_id(players[0]->getPlayerId());
        cmd.set_start_zone(ZoneNames::HAND);
        cmd.set_target_player_id(players[0]->getPlayerId());
        cmd.set_target_zone(ZoneNames::EXILE);
        cmd.set_x(0);
        cmd.set_y(0);
        cmd.set_intent(Command_MoveCard::INTENT_PLOT);
        auto *m = cmd.mutable_cards_to_move()->add_card();
        m->set_card_id(card->getId());
        m->set_face_down(false);
        ResponseContainer rc(0);
        EXPECT_EQ(players[0]->cmdMoveCard(cmd, rc, ges), Response::RespOk);
        return zone(players[0], ZoneNames::EXILE)->getCards().isEmpty()
                   ? nullptr
                   : zone(players[0], ZoneNames::EXILE)->getCards().last();
    }

    Response_PayCost preview(Server_Card *spell, Response::ResponseCode *code = nullptr)
    {
        Command_PayCost pay;
        pay.set_card_id(spell->getId());
        pay.set_preview(true);
        ResponseContainer rc(0);
        GameEventStorage ges;
        const Response::ResponseCode result = players[0]->cmdPayCost(pay, rc, ges);
        if (code) {
            *code = result;
        } else {
            EXPECT_EQ(result, Response::RespOk);
        }
        auto *re = dynamic_cast<Response_PayCost *>(rc.getResponseExtension());
        return re ? *re : Response_PayCost();
    }
};

TEST_F(PlotTest, APlotCostStaticTakesItsAmountOffThePlotPayment)
{
    startGame();
    mainPhase();
    ASSERT_NE(put(players[0], QStringLiteral("Test Plot Discount")), nullptr);
    setPool(players[0], "r", 1);
    GameEventStorage ges;
    Server_Card *card = plot(QStringLiteral("Test Plotter"), ges);
    ASSERT_NE(card, nullptr);
    EXPECT_TRUE(card->isPlotted());
    EXPECT_EQ(totalPool(players[0]), 0) << "{1}{R} costs {R} with the static out";
    ASSERT_EQ(noticesOf(ges, Event_GameLogNotice::COST_PAID).size(), 1);
    EXPECT_EQ(noticesOf(ges, Event_GameLogNotice::COST_PAID).first().value(), 1);
}

TEST_F(PlotTest, AnOpponentsOnlyPlotStaticDoesNotDiscountYourPlot)
{
    startGame();
    mainPhase();
    ASSERT_NE(put(players[0], QStringLiteral("Test Plot Opp Discount")), nullptr);
    setPool(players[0], "r", 1);
    setPool(players[0], "x", 1);
    GameEventStorage ges;
    Server_Card *card = plot(QStringLiteral("Test Plotter"), ges);
    ASSERT_NE(card, nullptr);
    EXPECT_EQ(noticesOf(ges, Event_GameLogNotice::COST_PAID).first().value(), 2);
}

TEST_F(PlotTest, AnUnreadablePlotStaticLeavesThePaymentToThePlayer)
{
    startGame();
    mainPhase();
    ASSERT_NE(put(players[0], QStringLiteral("Test Plot Weird")), nullptr);
    setPool(players[0], "r", 1);
    setPool(players[0], "x", 1);
    GameEventStorage ges;
    Server_Card *card = plot(QStringLiteral("Test Plotter"), ges);
    ASSERT_NE(card, nullptr);
    EXPECT_TRUE(card->isPlotted());
    EXPECT_EQ(noticesOf(ges, Event_GameLogNotice::RESOLVE_REFUSED).size(), 1);
    EXPECT_EQ(totalPool(players[0]), 2) << "nothing is taken when the price is unknown";
}

TEST(CarryCostModSpecialSpellsRules, PlottingIsReadAndTheOtherSpecialFormsStayManual)
{
    const auto reasons = [](const char *line) {
        return rules::CostModifier::staticReasons(rules::ScriptAbility::parse(QString::fromLatin1(line)));
    };
    EXPECT_TRUE(reasons("Mode$ ReduceCost | ValidSpell$ Static.Plotting | AffectedZone$ Hand | Activator$ You | "
                        "Amount$ 2")
                    .isEmpty());
    rules::SpellAbilityFacts plot;
    plot.isSpecialAction = true;
    plot.specialAction = rules::SpellAbilityFacts::SpecialAction::Plot;
    const auto selector = rules::SpellAbilitySelector::parse(QStringLiteral("Static.Plotting"));
    EXPECT_EQ(selector.matches(plot), rules::Match::Yes);
    plot.specialAction = rules::SpellAbilityFacts::SpecialAction::Foretell;
    EXPECT_EQ(selector.matches(plot), rules::Match::No);
    // Unlock costs are priced on the unlock action (fully_unlock_test); a face-down cast is priced too.
    EXPECT_TRUE(reasons("Mode$ ReduceCost | ValidSpell$ Static.Unlock | Activator$ You | Amount$ 1").isEmpty());
    EXPECT_TRUE(reasons("Mode$ ReduceCost | ValidCard$ Creature | ValidSpell$ Spell.isCastFaceDown | "
                        "Activator$ You | Amount$ 1")
                    .isEmpty());
}

} // namespace
