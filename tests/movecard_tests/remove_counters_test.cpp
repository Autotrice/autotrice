/** @file remove_counters_test.cpp
 *  @brief effecthandlers::removeCounters, the one place a counter comes off a card (CR 122.1): at most what is held
 *         comes off, one undo step records it, and the removal triggers fire (the last time counter of a suspended
 *         card offers its free cast, CR 702.62a). Made-up cards, three players.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_card_effects.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_keyword_statics.h"
#include "game/server_mana.h"
#include "game/server_mutators.h"
#include "game/server_player.h"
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
#include <iostream>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
#include <libcockatrice/protocol/pb/command_concede.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_create_token.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_draw_cards.pb.h>
#include <libcockatrice/protocol/pb/command_flip_card.pb.h>
#include <libcockatrice/protocol/pb/command_inc_counter.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_next_turn.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_active_phase.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/command_set_phase_stops.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_delete_arrow.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_card.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/unless_spec.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (every grouped movecard test links it).

namespace
{

using movecard_test::LowestRng;
using QuietUserInterface = movecard_test::NoticeRecordingUserInterface;
using movecard_test::ScriptedServer;

const char *kScripts[][2] = {
    {"test_beast", "Name:Test Beast\nManaCost:9 R\nTypes:Creature Beast\nPT:2/2\nK:Suspend:3:R\n"
                   "Oracle:Suspend 3 - {R}\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

std::string makeDeck()
{
    DeckList deck;
    deck.addCard("Test Beast", "main");
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class RemoveCountersTest : public movecard_test::MoveCardTestBase<3, LowestRng, QuietUserInterface, ScriptedServer>
{
protected:
    ResponseContainer rc{0};

    void SetUp() override
    {
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, QString::fromUtf8(text));
        }
        MoveCardTestBase::SetUp();
        startSeatedGame({.deck = makeDeck(), .automate = true}, rc);
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from the library to @p to outside any command.
    static Server_Card *place(Server_Player *player, const QString &name, const char *to)
    {
        const QList<Server_Card *> cards = zone(player, ZoneNames::DECK)->getCards();
        for (int index = 0; index < cards.size(); ++index) {
            if (cards[index]->getName() != name) {
                continue;
            }
            const QList<Server_Card *> before = zone(player, to)->getCards();
            CardToMove move;
            move.set_card_id(index); // hidden zones address a card by position
            GameEventStorage ges;
            EXPECT_EQ(player->moveCard(ges, zone(player, ZoneNames::DECK), {&move}, zone(player, to), 0, 0),
                      Response::RespOk);
            for (Server_Card *card : zone(player, to)->getCards()) {
                if (!before.contains(card)) {
                    return card;
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static int held(const Server_Card *card, const QString &type)
    {
        const int id = card->counterIdForType(type);
        return id >= 0 ? card->getCounter(id) : 0;
    }

    void give(Server_Player *player, Server_CardZone *where, Server_Card *card, const QString &type, int amount)
    {
        GameEventStorage ges;
        mutators::setCardCounterByType(ges, player->getPlayerId(), where, card, type, amount, nullptr, false);
    }

    static int offerCount(Server_Player *player)
    {
        int n = 0;
        for (const Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            n += card->isOfferedTrigger() ? 1 : 0;
        }
        return n;
    }
};

TEST_F(RemoveCountersTest, TakesAtMostWhatIsHeldAndRecordsOneUndoStep)
{
    Server_Card *beast = place(players[0], "Test Beast", ZoneNames::TABLE);
    ASSERT_NE(beast, nullptr);
    Server_CardZone *table = zone(players[0], ZoneNames::TABLE);
    give(players[0], table, beast, "P1P1", 3);
    ASSERT_EQ(held(beast, "P1P1"), 3);

    GameEventStorage ges;
    QList<ResolveUndoStep> steps;
    EXPECT_EQ(effecthandlers::removeCounters(ges, players[0], table, beast, "P1P1", 5, &steps), 3);
    EXPECT_EQ(held(beast, "P1P1"), 0);
    ASSERT_EQ(steps.size(), 1);
    EXPECT_EQ(steps[0].kind, ResolveUndoStep::CardCounter);
    EXPECT_EQ(steps[0].cardId, beast->getId());
    EXPECT_EQ(steps[0].delta, -3);

    // Nothing held, a kind the card never had, and a non-positive amount change nothing and record nothing.
    EXPECT_EQ(effecthandlers::removeCounters(ges, players[0], table, beast, "P1P1", 1, &steps), 0);
    EXPECT_EQ(effecthandlers::removeCounters(ges, players[0], table, beast, "CHARGE", 1, &steps), 0);
    EXPECT_EQ(effecthandlers::removeCounters(ges, players[0], table, beast, "P1P1", 0, &steps), 0);
    EXPECT_EQ(steps.size(), 1);
}

TEST_F(RemoveCountersTest, UndoingTheStepPutsTheCountersBack)
{
    Server_Card *beast = place(players[0], "Test Beast", ZoneNames::TABLE);
    ASSERT_NE(beast, nullptr);
    Server_CardZone *table = zone(players[0], ZoneNames::TABLE);
    give(players[0], table, beast, "P1P1", 4);

    GameEventStorage ges;
    ResolveRecord record;
    record.noSpell = true;
    record.casterPlayerId = players[0]->getPlayerId();
    EXPECT_EQ(effecthandlers::removeCounters(ges, players[0], table, beast, "P1P1", 3, &record.steps), 3);
    ASSERT_EQ(held(beast, "P1P1"), 1);
    EXPECT_TRUE(CardEffectResolver::undo(game, record, ges).isEmpty());
    EXPECT_EQ(held(beast, "P1P1"), 4);
}

TEST_F(RemoveCountersTest, UndoingARemovalFromExileFindsTheCardThere)
{
    Server_Card *beast = place(players[0], "Test Beast", ZoneNames::EXILE);
    ASSERT_NE(beast, nullptr);
    Server_CardZone *exile = zone(players[0], ZoneNames::EXILE);
    give(players[0], exile, beast, "TIME", 3);

    GameEventStorage ges;
    ResolveRecord record;
    record.noSpell = true;
    record.casterPlayerId = players[0]->getPlayerId();
    EXPECT_EQ(effecthandlers::removeCounters(ges, players[0], exile, beast, "TIME", 2, &record.steps), 2);
    ASSERT_EQ(held(beast, "TIME"), 1);
    ASSERT_EQ(record.steps.size(), 1);
    EXPECT_EQ(record.steps[0].counterZone, QString(ZoneNames::EXILE));
    EXPECT_TRUE(CardEffectResolver::undo(game, record, ges).isEmpty());
    EXPECT_EQ(held(beast, "TIME"), 3);
}

TEST_F(RemoveCountersTest, TheLastTimeCounterOffersTheSuspendCastAndAnEarlierOneDoesNot)
{
    Server_Card *beast = place(players[0], "Test Beast", ZoneNames::EXILE);
    ASSERT_NE(beast, nullptr);
    Server_CardZone *exile = zone(players[0], ZoneNames::EXILE);
    give(players[0], exile, beast, "TIME", 2);
    ASSERT_EQ(held(beast, "TIME"), 2);

    {
        GameEventStorage ges;
        EXPECT_EQ(effecthandlers::removeCounters(ges, players[0], exile, beast, "TIME", 1), 1);
        game->offerTriggers(ges);
        ges.sendToGame(game);
    }
    EXPECT_EQ(offerCount(players[0]), 0) << "a time counter is still on it";
    {
        GameEventStorage ges;
        EXPECT_EQ(effecthandlers::removeCounters(ges, players[0], exile, beast, "TIME", 1), 1);
        game->offerTriggers(ges);
        ges.sendToGame(game);
    }
    EXPECT_EQ(held(beast, "TIME"), 0);
    EXPECT_EQ(offerCount(players[0]), 1) << "the last time counter came off: the free cast is offered";
    EXPECT_EQ(offerCount(players[1]), 0);
}

TEST_F(RemoveCountersTest, ARemovalThatIsNotATriggerRaisesNoOffer)
{
    Server_Card *beast = place(players[0], "Test Beast", ZoneNames::EXILE);
    ASSERT_NE(beast, nullptr);
    Server_CardZone *exile = zone(players[0], ZoneNames::EXILE);
    give(players[0], exile, beast, "TIME", 1);
    GameEventStorage ges;
    EXPECT_EQ(effecthandlers::removeCounters(ges, players[0], exile, beast, "TIME", 1, nullptr, false), 1);
    game->offerTriggers(ges);
    ges.sendToGame(game);
    EXPECT_EQ(offerCount(players[0]), 0);
}

} // namespace
