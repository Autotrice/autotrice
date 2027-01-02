/** @file card_support_cost_fields_test.cpp
 *  @brief The typed cost fields Command_QueryCardSupport and Command_TapForMana answer with. The Leonin
 *         Arbiter case reads the real Forge script (FORGE_CARDSFOLDER; skipped when unset).
 *  @ingroup Tests
 */

#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "movecard_test_fixture.h"
#include "server_response_containers.h"
#include "server_test_helpers.h"

#include <QFile>
#include <QProcessEnvironment>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_query_card_support.pb.h>
#include <libcockatrice/protocol/pb/command_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/response_card_support.pb.h>
#include <libcockatrice/protocol/pb/response_tap_for_mana.pb.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (every grouped movecard test links it).

namespace
{

using movecard_test::LowestRng;
using movecard_test::QuietUserInterface;
using movecard_test::ScriptedServer;

const char *kScripts[][2] = {
    {"pit", "Name:Test Pit\nTypes:Artifact\nA:AB$ Mana | Cost$ T Sac<1/CARDNAME> | Produced$ R\n"},
    {"xpump", "Name:Test Xpump\nTypes:Artifact\nA:AB$ GainLife | Cost$ X R | LifeAmount$ X\nSVar:X:Count$xPaid\n"},
    {"lifealt", "Name:Test Life Alt\nManaCost:2 G\nTypes:Instant\nS:Mode$ AlternativeCost | ValidSA$ Spell.Self | "
                "EffectZone$ All | Cost$ PayLife<3>\nA:SP$ Draw | NumCards$ 1\n"},
    {"altar", "Name:Test Altar\nTypes:Artifact\nA:AB$ Mana | Cost$ Sac<1/Creature> | Produced$ C | Amount$ 2\n"},
    {"twoface", "Name:Test Front\nTypes:Creature Bear\nPT:1/1\nAlternateMode:Modal\n\nALTERNATE\n\n"
                "Name:Test Back\nTypes:Artifact\nA:AB$ Mana | Cost$ T Sac<1/CARDNAME> | Produced$ R\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
};

const QString kArbiter = QStringLiteral("l/leonin_arbiter.txt");

QString realArbiter()
{
    const QString folder = QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER");
    QFile f(folder + "/" + kArbiter);
    return !folder.isEmpty() && f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
}

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Test Pit", "Test Xpump", "Test Life Alt", "Test Altar", "Test Bear", "Leonin Arbiter", "Test Bear"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class CardSupportCostFieldsTest
    : public movecard_test::MoveCardTestBase<2, LowestRng, QuietUserInterface, ScriptedServer>
{
protected:
    void SetUp() override
    {
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        if (!realArbiter().isEmpty()) {
            server.library.addScript("leonin arbiter", realArbiter());
        }
        MoveCardTestBase::SetUp();
        startSeatedGame({.deck = makeDeck()});
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Puts the first card called @p name from hand or library onto the battlefield.
    static Server_Card *put(Server_Player *player, const QString &name)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() == name) {
                    CardToMove move;
                    move.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? i : cards[i]->getId());
                    GameEventStorage ges;
                    EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, ZoneNames::TABLE), 0, 0),
                              Response::RespOk);
                    return zone(player, ZoneNames::TABLE)->getCards().last();
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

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
};

TEST_F(CardSupportCostFieldsTest, ASacrificeManaAbilitySaysSo)
{
    const Response_CardSupport out = query(put(players[0], "Test Pit"));
    ASSERT_EQ(out.abilities_size(), 1);
    const auto &ability = out.abilities(0);
    EXPECT_TRUE(ability.has_sacrifice_cost());
    EXPECT_FALSE(ability.has_x_cost());
    ASSERT_EQ(ability.cost_parts_size(), 2);
    EXPECT_EQ(ability.cost_parts(0).kind(), ServerInfo_CostPart::TAP);
    EXPECT_EQ(ability.cost_parts(1).kind(), ServerInfo_CostPart::SACRIFICE);
    EXPECT_EQ(ability.cost_parts(1).text(), "Sacrifice Test Pit");
    EXPECT_EQ(ability.cost(), "T Sac<1/CARDNAME>") << "the raw cost is unchanged";
}

TEST_F(CardSupportCostFieldsTest, ACostOnOneFaceNamesThatFace)
{
    Command_QueryCardSupport cmd;
    cmd.set_card_name("Test Front");
    cmd.set_face_name("Test Back");
    ResponseContainer rc(0);
    ASSERT_EQ(players[0]->cmdQueryCardSupport(cmd, rc), Response::RespOk);
    const auto *re = dynamic_cast<Response_CardSupport *>(rc.getResponseExtension());
    ASSERT_NE(re, nullptr);
    ASSERT_EQ(re->abilities_size(), 1);
    ASSERT_EQ(re->abilities(0).cost_parts_size(), 2);
    EXPECT_EQ(re->abilities(0).cost_parts(1).text(), "Sacrifice Test Back");
}

TEST_F(CardSupportCostFieldsTest, AnXAbilitySaysSo)
{
    const Response_CardSupport out = query(put(players[0], "Test Xpump"));
    ASSERT_EQ(out.abilities_size(), 1);
    EXPECT_TRUE(out.abilities(0).has_x_cost());
    EXPECT_FALSE(out.abilities(0).has_sacrifice_cost());
    ASSERT_EQ(out.abilities(0).cost_parts_size(), 1);
    EXPECT_TRUE(out.abilities(0).cost_parts(0).amount_is_x());
}

TEST_F(CardSupportCostFieldsTest, AnAlternativeCostHasPartsAndWords)
{
    const Response_CardSupport out = query(put(players[0], "Test Life Alt"));
    ASSERT_EQ(out.alt_costs_size(), 1);
    EXPECT_EQ(out.alt_costs(0).cost(), "PayLife<3>");
    EXPECT_EQ(out.alt_costs(0).text(), "Alternative cost: Pay 3 life");
    ASSERT_EQ(out.alt_costs(0).cost_parts_size(), 1);
    EXPECT_EQ(out.alt_costs(0).cost_parts(0).kind(), ServerInfo_CostPart::PAY_LIFE);
    EXPECT_EQ(out.alt_costs(0).cost_parts(0).amount(), 3);
}

TEST_F(CardSupportCostFieldsTest, LeoninArbiterSaysWhatIgnoringItCosts)
{
    if (realArbiter().isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    EXPECT_EQ(query(put(players[0], "Leonin Arbiter")).ignore_effect_cost(), 2);
    EXPECT_FALSE(query(put(players[0], "Test Bear")).has_ignore_effect_cost());
}

TEST_F(CardSupportCostFieldsTest, ATapForManaSacrificeOptionHasParts)
{
    Server_Card *altar = put(players[0], "Test Altar");
    put(players[0], "Test Bear");
    Command_TapForMana cmd;
    cmd.set_card_id(altar->getId());
    cmd.set_ability_index(0);
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdTapForMana(cmd, rc, ges), Response::RespOk);
    const auto *re = dynamic_cast<Response_TapForMana *>(rc.getResponseExtension());
    ASSERT_NE(re, nullptr);
    ASSERT_EQ(re->detailed_options_size(), 1);
    const auto &option = re->detailed_options(0);
    EXPECT_EQ(option.sacrifice_cost(), "Creature") << "the label is unchanged";
    ASSERT_EQ(option.sacrifice_cost_parts_size(), 1);
    EXPECT_EQ(option.sacrifice_cost_parts(0).kind(), ServerInfo_CostPart::SACRIFICE);
    EXPECT_EQ(option.sacrifice_cost_parts(0).selector(), "Creature");
    EXPECT_EQ(option.sacrifice_cost_parts(0).text(), "Sacrifice a creature");
    EXPECT_EQ(option.sacrifice_cost_parts(0).selector_text(), "creature");
}

} // namespace
