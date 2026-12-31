/** @file train_t8_198_statics_look_at_hands_haste_for_abilities_rest_test.cpp
 *  @brief A shared `AffectedZone$ Hand | MayLookAt$ Player` static shows the covered hands to everyone, once per card.
 *         Scripts are made-up cards in Forge syntax.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_mana.h"
#include "game/server_player.h"
#include "game/server_rules_capabilities.h"
#include "game/server_top_card_statics.h"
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
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_create_token.pb.h>
#include <libcockatrice/protocol/pb/event_reveal_cards.pb.h>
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
    {"bear", "Name:Test Bear\nManaCost:G\nTypes:Creature Bear\nPT:1/1\n"},
    {"revelation", "Name:Test Revelation\nManaCost:2 U\nTypes:Enchantment\n"
                   "S:Mode$ Continuous | AffectedZone$ Hand | MayLookAt$ Player\n"},
    {"telepathy", "Name:Test Telepathy\nManaCost:U\nTypes:Enchantment\n"
                  "S:Mode$ Continuous | AffectedZone$ Hand | Affected$ Card.OppOwn | MayLookAt$ Player\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Bear", "Test Revelation", "Test Telepathy"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

/// The card ids of every hand reveal event in @p ges, by the zone owner it was queued for.
QList<int> handRevealsFor(const GameEventStorage &ges, int ownerId)
{
    QList<int> ids;
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.player_id() != ownerId || !event.HasExtension(Event_RevealCards::ext)) {
            continue;
        }
        const Event_RevealCards &reveal = event.GetExtension(Event_RevealCards::ext);
        if (reveal.zone_name() != ZoneNames::HAND) {
            continue;
        }
        for (int i = 0; i < reveal.card_id_size(); ++i) {
            ids.append(reveal.card_id(i));
        }
    }
    return ids;
}

class HandsTest : public movecard_test::MoveCardTestBase<2, LowestRng, QuietUserInterface, ScriptedServer>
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

    void move(Server_Card *card, const char *from, const char *to)
    {
        CardToMove what;
        what.set_card_id(card->getId());
        GameEventStorage ges;
        ASSERT_EQ(players[0]->moveCard(ges, zone(players[0], from), {&what}, zone(players[0], to), 0, 0),
                  Response::RespOk);
    }
};

TEST_F(HandsTest, SharedHandRevealShowsEveryHandOnceAndNewCardsLater)
{
    startGame();
    GameEventStorage none;
    serverrules::applyTopCardStatics(game, none, false);
    EXPECT_TRUE(handRevealsFor(none, players[0]->getPlayerId()).isEmpty());

    put(players[0], QStringLiteral("Test Revelation"));
    GameEventStorage first;
    serverrules::applyTopCardStatics(game, first, false);
    const int handSize0 = zone(players[0], ZoneNames::HAND)->getCards().size();
    const int handSize1 = zone(players[1], ZoneNames::HAND)->getCards().size();
    EXPECT_EQ(handRevealsFor(first, players[0]->getPlayerId()).size(), handSize0);
    EXPECT_EQ(handRevealsFor(first, players[1]->getPlayerId()).size(), handSize1);

    GameEventStorage again;
    serverrules::applyTopCardStatics(game, again, false);
    EXPECT_TRUE(handRevealsFor(again, players[0]->getPlayerId()).isEmpty());
    EXPECT_TRUE(handRevealsFor(again, players[1]->getPlayerId()).isEmpty());

    move(zone(players[0], ZoneNames::DECK)->getCards().first(), ZoneNames::DECK, ZoneNames::HAND);
    GameEventStorage drawn;
    serverrules::applyTopCardStatics(game, drawn, false);
    EXPECT_EQ(handRevealsFor(drawn, players[0]->getPlayerId()).size(), 1);
}

TEST_F(HandsTest, OpponentOnlyRevealLeavesTheControllersHandHidden)
{
    startGame();
    put(players[0], QStringLiteral("Test Telepathy"));
    GameEventStorage ges;
    serverrules::applyTopCardStatics(game, ges, false);
    EXPECT_TRUE(handRevealsFor(ges, players[0]->getPlayerId()).isEmpty());
    EXPECT_EQ(handRevealsFor(ges, players[1]->getPlayerId()).size(),
              zone(players[1], ZoneNames::HAND)->getCards().size());
}

} // namespace
