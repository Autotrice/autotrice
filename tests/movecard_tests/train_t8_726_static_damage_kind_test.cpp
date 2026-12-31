/** @file train_t8_726_static_damage_kind_test.cpp
 *  @brief t8-726: `Mode$ CombatDamageNegatePower` (Loot, the Anomaly; Zimone the Calculating): a creature with
 *         negative power assigns combat damage as though its power were positive. Made-up cards.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_combat_restrictions.h"
#include "game/server_effect_statics.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "movecard_test_fixture.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <algorithm>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// The server library refers to the global RNG; a standalone test defines its own (the grouped suite shares one).
RNG_Abstract *rng = nullptr;

namespace
{

using movecard_test::LowestRng;

using movecard_test::QuietUserInterface;

using movecard_test::ScriptedServer;

const char *kScripts[][2] = {
    {"anomaly", "Name:Test Anomaly\nManaCost:1 R\nTypes:Creature Elf\nPT:-1/4\n"
                "S:Mode$ CombatDamageNegatePower | ValidCard$ Card.Self+powerLT0 | Description$ x\n"},
    {"plain", "Name:Test Plain\nManaCost:1 R\nTypes:Creature Elf\nPT:-1/4\n"},
    {"lowpower", "Name:Test Positive\nManaCost:1 R\nTypes:Creature Elf\nPT:2/4\n"
                 "S:Mode$ CombatDamageNegatePower | ValidCard$ Card.Self+powerLT0 | Description$ x\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Anomaly", "Test Plain", "Test Positive"}) {
        deck.addCard(name, "main");
    }
    return deck.writeToString_Native().toStdString();
}

class StaticDamageKindTest : public movecard_test::MoveCardTestBase<3, LowestRng, QuietUserInterface, ScriptedServer>
{
protected:
    void SetUp() override
    {
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
        }
        MoveCardTestBase::SetUp();
    }

    void startGame()
    {
        startSeatedGame({.deck = makeDeck()});
    }

    /// Moves the first card called @p name from the library to @p zone.
    static Server_Card *put(Server_Player *player, const QString &name, const char *zone)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *to = player->getZones().value(zone);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                const QList<Server_Card *> before = to->getCards();
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, to, 0, 0), Response::RespOk);
                for (Server_Card *card : to->getCards()) {
                    if (!before.contains(card)) {
                        return card;
                    }
                }
                return to->getCards().last();
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }
};

} // namespace

using namespace serverrules;

TEST_F(StaticDamageKindTest, NegativePowerCreatureWithTheStaticAssignsAsPositive)
{
    startGame();
    Server_Card *anomaly = put(players[0], "Test Anomaly", ZoneNames::TABLE);
    Server_Card *plain = put(players[0], "Test Plain", ZoneNames::TABLE);
    EXPECT_TRUE(combatAssignsNegativePowerAsPositive(game, server.library, anomaly, 0));
    EXPECT_FALSE(combatAssignsNegativePowerAsPositive(game, server.library, plain, 0));
}

TEST_F(StaticDamageKindTest, TheStaticOnlyHoldsWhilePowerIsNegative)
{
    startGame();
    Server_Card *positive = put(players[0], "Test Positive", ZoneNames::TABLE);
    EXPECT_FALSE(combatAssignsNegativePowerAsPositive(game, server.library, positive, 0));
}

TEST(StaticDamageKindSupport, TheModeIsNoLongerARefusalReason)
{
    const QString text = QStringLiteral("Name:T\nManaCost:1\nTypes:Creature Elf\nPT:-1/4\n"
                                        "S:Mode$ CombatDamageNegatePower | ValidCard$ Card.Self+powerLT0\n");
    const rules::FaceSupport s = rules::checkSupport(rules::CardScript::parse(text).faces[0]);
    EXPECT_FALSE(s.vetoedByStatic) << s.vetoReasons.join(",").toStdString();
}
