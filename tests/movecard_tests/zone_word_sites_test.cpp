/** @file zone_word_sites_test.cpp
 *  @brief Server sites that read a Forge zone word through the shared table (rules/zone_words.h): a library card is
 *         found by an `EffectZone$ Library` alternative cost, a mana ability lists its ActivationZone$, and a
 * price-only flash line reads its AffectedZone$ word.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_mana.h"
#include "game/server_play_permissions.h"
#include "game/server_player.h"
#include "game/server_rules_capabilities.h"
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
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_card_support.pb.h>
#include <libcockatrice/protocol/pb/response_pay_cost.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (every grouped movecard test links it).

namespace
{

using movecard_test::LowestRng;
using movecard_test::ScriptedServer;
using QuietUserInterface = movecard_test::NoticeRecordingUserInterface;

const char *kScripts[][2] = {
    {"bear", "Name:Test Bear\nManaCost:1\nTypes:Creature Bear\nPT:2/2\n"},
    // An alternative cost that works only from the library (ZoneWord "Library").
    {"libalt", "Name:Test Library Alt\nManaCost:2 G\nTypes:Instant\n"
               "S:Mode$ AlternativeCost | ValidSA$ Spell.Self | EffectZone$ Library | Cost$ 0\n"
               "A:SP$ Draw | NumCards$ 1\n"},
    // A mana ability whose ActivationZone$ is the exile zone.
    {"exilemana", "Name:Test Exile Mana\nManaCost:1\nTypes:Artifact\n"
                  "A:AB$ Mana | Cost$ T | Produced$ G | ActivationZone$ Exile\n"},
    // A price-only flash line over the zone word Stack: a spell cast from the library is not on it.
    {"flashstack", "Name:Test Flash Stack\nManaCost:1\nTypes:Enchantment\n"
                   "S:Mode$ Continuous | Affected$ Card.YouOwn | AffectedZone$ Stack | MayPlay$ True | "
                   "MayPlayDontGrantZonePermissions$ True | MayPlayWithFlash$ True\n"},
    {"flashlib", "Name:Test Flash Lib\nManaCost:1\nTypes:Enchantment\n"
                 "S:Mode$ Continuous | Affected$ Card.YouOwn | AffectedZone$ Library | MayPlay$ True | "
                 "MayPlayDontGrantZonePermissions$ True | MayPlayWithFlash$ True\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Library Alt", "Test Bear", "Test Flash Stack", "Test Flash Lib"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class ZoneWordSitesTest : public movecard_test::MoveCardTestBase<2, LowestRng, QuietUserInterface, ScriptedServer>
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
        if (HasFatalFailure()) {
            return;
        }
        game->turn().setActivePhase(3);
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from hand or library to @p to (hand first, so the result is in @p to).
    static Server_Card *put(Server_Player *player, const QString &name, const char *to)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() != name) {
                    continue;
                }
                const QList<Server_Card *> before = zone(player, to)->getCards();
                CardToMove move;
                move.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? i : cards[i]->getId());
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, to), 0, 0), Response::RespOk);
                for (Server_Card *moved : zone(player, to)->getCards()) {
                    if (!before.contains(moved)) {
                        return moved;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    /// @p name as a card of @p player's library, whether the opening hand drew it or not.
    static Server_Card *inLibrary(Server_Player *player, const QString &name)
    {
        for (Server_Card *card : zone(player, ZoneNames::DECK)->getCards()) {
            if (card->getName() == name) {
                return card;
            }
        }
        Server_Card *card = put(player, name, ZoneNames::TABLE);
        if (!card) {
            return nullptr;
        }
        return put(player, name, ZoneNames::DECK);
    }
};

/// An `EffectZone$ Library` alternative cost is offered to a spell cast from the library (server_mana forgeZone).
TEST_F(ZoneWordSitesTest, LibraryEffectZoneAlternativeCostWorksFromTheLibrary)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *inDeck = inLibrary(p, QStringLiteral("Test Library Alt"));
    ASSERT_NE(inDeck, nullptr);
    ASSERT_EQ(inDeck->getZone()->getName(), QString(ZoneNames::DECK));
    const int id = inDeck->getId();
    CardToMove move;
    for (int i = 0; i < zone(p, ZoneNames::DECK)->getCards().size(); ++i) {
        if (zone(p, ZoneNames::DECK)->getCards()[i]->getId() == id) {
            move.set_card_id(i);
        }
    }
    GameEventStorage moveEvents;
    ASSERT_EQ(p->moveCard(moveEvents, zone(p, ZoneNames::DECK), {&move}, zone(p, ZoneNames::STACK), 0, 0),
              Response::RespOk);
    Server_Card *spell = zone(p, ZoneNames::STACK)->getCard(id);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(spell->getCastFromZone(), QString(ZoneNames::DECK));

    Command_PayCost cmd;
    cmd.set_card_id(id);
    cmd.set_preview(true);
    cmd.set_alt_cost(true);
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(p->cmdPayCost(cmd, rc, ges), Response::RespOk);
    auto *response = dynamic_cast<Response_PayCost *>(rc.getResponseExtension());
    ASSERT_NE(response, nullptr);
    EXPECT_TRUE(response->alt_cost_paid()) << response->DebugString();
    EXPECT_EQ(response->cost(), "0");
}

/// A mana ability's listed zone is the one its ActivationZone$ names (server_rules_capabilities listAbilities).
TEST_F(ZoneWordSitesTest, ManaAbilityListsItsActivationZone)
{
    Response_CardSupport out;
    ASSERT_TRUE(serverrules::describeCardSupport(&server.library, QStringLiteral("Test Exile Mana"), QString(), out));
    ASSERT_GE(out.abilities_size(), 1) << out.DebugString();
    EXPECT_EQ(out.abilities(0).zone(), std::string(ZoneNames::EXILE)) << out.DebugString();
}

/// A price-only flash line over `AffectedZone$ Stack` does not cover a spell cast from the library; one over
/// `Library` does (server_play_permissions castFlashThroughPriceOnlyStatic).
TEST_F(ZoneWordSitesTest, PriceOnlyFlashLineReadsItsZoneWord)
{
    startGame();
    Server_Player *p = players[0];
    const auto castFromLibrary = [&]() {
        Server_Card *inDeck = inLibrary(p, QStringLiteral("Test Bear"));
        EXPECT_NE(inDeck, nullptr);
        CardToMove move;
        const QList<Server_Card *> cards = zone(p, ZoneNames::DECK)->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i] == inDeck) {
                move.set_card_id(i);
            }
        }
        GameEventStorage ges;
        EXPECT_EQ(p->moveCard(ges, zone(p, ZoneNames::DECK), {&move}, zone(p, ZoneNames::STACK), 0, 0),
                  Response::RespOk);
        return zone(p, ZoneNames::STACK)->getCards().first();
    };
    Server_Card *spell = castFromLibrary();
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(spell->getCastFromZone(), QString(ZoneNames::DECK));
    ASSERT_NE(put(p, QStringLiteral("Test Flash Stack"), ZoneNames::TABLE), nullptr);
    EXPECT_FALSE(serverrules::castFlashThroughPriceOnlyStatic(game, server.library, p->getPlayerId(), spell));
    ASSERT_NE(put(p, QStringLiteral("Test Flash Lib"), ZoneNames::TABLE), nullptr);
    EXPECT_TRUE(serverrules::castFlashThroughPriceOnlyStatic(game, server.library, p->getPlayerId(), spell));
}

} // namespace
