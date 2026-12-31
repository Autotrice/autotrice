/** @file storage_mana_test.cpp
 *  @brief CHARGE-MANA: `SubCounter<X/CHARGE>` mana abilities: the player picks X, the counters go, X mana is added
 *         and undo puts both back. Made-up cards.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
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
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/event_set_counter.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_tap_for_mana.pb.h>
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
    {"cell", "Name:Test Cell\nTypes:Land\nA:AB$ Mana | Cost$ T SubCounter<2/CHARGE> | Produced$ G\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Cell"}) {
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

class ManaTest : public movecard_test::MoveCardTestBase<2, LowestRng, QuietUserInterface, ScriptedServer>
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

int charge(const Server_Card *card)
{
    return card->getCounters().value(card->counterIdForType(QStringLiteral("CHARGE")), 0);
}

TEST(ManaSubCounterParseTest, FixedAmountIsReadAndVariableIsRefused)
{
    const auto face = rules::CardScript::parse("Name:N\nTypes:Land\n"
                                               "A:AB$ Mana | Cost$ T SubCounter<2/CHARGE> | Produced$ G\n")
                          .faces[0];
    const rules::ManaAbility ability = rules::manaAbilities(face).value(0);
    EXPECT_TRUE(ability.isSupported());
    EXPECT_EQ(ability.counterCostType, QStringLiteral("CHARGE"));
    EXPECT_EQ(ability.counterCostAmount, 2);
    EXPECT_TRUE(ability.taps);
    EXPECT_TRUE(rules::manaAbilityReasons(face, 0).isEmpty());
    const auto variable = rules::CardScript::parse("Name:N\nTypes:Land\n"
                                                   "A:AB$ Mana | Cost$ T SubCounter<X/CHARGE> | Produced$ G\n")
                              .faces[0];
    EXPECT_TRUE(rules::manaAbilities(variable).value(0).counterCostType.isEmpty());
    const auto twice = rules::CardScript::parse("Name:N\nTypes:Land\n"
                                                "A:AB$ Mana | Cost$ T SubCounter<1/CHARGE> SubCounter<1/TIME> | "
                                                "Produced$ G\n")
                           .faces[0];
    EXPECT_FALSE(rules::manaAbilityReasons(twice, 0).isEmpty());
}

TEST_F(ManaTest, NeedsNCountersRemovesThemAndUndoRestoresThem)
{
    startGame();
    Server_Card *cell = put(players[0], "Test Cell");
    GameEventStorage none;
    tap(players[0], cell, none);
    EXPECT_FALSE(cell->getTapped()) << "no counters: refused";

    cell->setCounterByType(QStringLiteral("CHARGE"), 1, nullptr);
    GameEventStorage one;
    tap(players[0], cell, one);
    EXPECT_FALSE(cell->getTapped()) << "one is not enough";
    EXPECT_EQ(charge(cell), 1);
    EXPECT_EQ(totalPool(players[0]), 0);

    cell->setCounterByType(QStringLiteral("CHARGE"), 3, nullptr);
    GameEventStorage ges;
    EXPECT_EQ(tap(players[0], cell, ges).code, Response::RespOk);
    EXPECT_TRUE(cell->getTapped());
    EXPECT_EQ(charge(cell), 1);
    EXPECT_EQ(pool(players[0], "g"), 1);

    GameEventStorage undo;
    EXPECT_EQ(undoMana(players[0], undo), Response::RespOk);
    EXPECT_FALSE(cell->getTapped());
    EXPECT_EQ(charge(cell), 3);
    EXPECT_EQ(pool(players[0], "g"), 0);
}

} // namespace
