/** @file t8_697_trigger_valid_filters_test.cpp
 *  @brief t8-697: trigger valid filters that compare stats against a chosen number. Scripts are made-up copies in
 *         Forge syntax.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_rules_support.h"
#include "movecard_test_fixture.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QDebug>
#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/valid_selector.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (every grouped movecard test links it).

namespace
{
QStringList reasonsOf(const char *body)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Creature Pilot\nPT:2/2\n") +
                         QString::fromLatin1(body) + QLatin1Char('\n');
    const rules::FaceSupport s = rules::checkSupport(rules::CardScript::parse(text).faces[0]);
    QStringList out = s.vetoReasons;
    for (const rules::AbilitySupport &a : s.abilities) {
        out += a.reasons;
    }
    return out;
}
using movecard_test::QuietRng;

using movecard_test::QuietUserInterface;

using movecard_test::ScriptedServer;

const char *kScripts[][2] = {
    {"walker", "Name:Test Walker\nManaCost:2 U\nTypes:Legendary Planeswalker Test\nLoyalty:4\n"},
    {"siege", "Name:Test Siege\nManaCost:3 R\nTypes:Battle Siege\nDefense:5\n"},
};

std::string makeDeck()
{
    DeckList deck;
    deck.addCard("Test Walker", "main");
    deck.addCard("Test Siege", "main");
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Test Walker", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class PrintedLoyaltyTest : public movecard_test::MoveCardTestBase<2, QuietRng, QuietUserInterface, ScriptedServer>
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
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Puts @p name on @p player's battlefield (from hand or library).
    static Server_Card *put(Server_Player *player, const QString &name, const char *to = ZoneNames::TABLE)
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
};
} // namespace

// A number not named as the permanent enters is not kept on it, so a stat test against it stays manual.
TEST(TriggerValidFilters, SpellStatsAgainstChosenNumberStayManual)
{
    const QStringList r = reasonsOf(
        "A:AB$ ChooseNumber | Cost$ T | Min$ 1\n"
        "T:Mode$ SpellCast | ValidCard$ Card.powerEQX,Card.toughnessEQX,Card.baseLoyaltyEQX | ValidActivatingPlayer$ "
        "You | TriggerZones$ Battlefield | Execute$ TrigAnim\n"
        "SVar:TrigAnim:DB$ Animate | ValidTgts$ Artifact,Creature | Types$ Artifact,Creature | Power$ X | "
        "Toughness$ X\n"
        "SVar:X:Count$ChosenNumber");
    EXPECT_EQ(r.join(",").toStdString(),
              "choosenumber:unused,trigger-valid:Card.powerEQX,Card.toughnessEQX,Card.baseLoyaltyEQX");
}

TEST(TriggerValidFilters, SpellStatsAgainstBoardCountStillTrigger)
{
    const QStringList r =
        reasonsOf("T:Mode$ SpellCast | ValidCard$ Card.powerEQX,Card.baseLoyaltyEQX | ValidActivatingPlayer$ You | "
                  "TriggerZones$ Battlefield | Execute$ TrigDraw\n"
                  "SVar:TrigDraw:DB$ Draw | NumCards$ 1\n"
                  "SVar:X:Count$CardPower");
    EXPECT_EQ(r.join(",").toStdString(), "");
}

TEST(TriggerValidFilters, BaseLoyaltyStat)
{
    rules::CardFacts planeswalker;
    planeswalker.baseLoyaltyKnown = true;
    planeswalker.baseLoyalty = 4;
    const rules::ValidSelector eq4 = rules::ValidSelector::parse(QStringLiteral("Card.baseLoyaltyEQ4"));
    EXPECT_TRUE(eq4.isSupported());
    EXPECT_EQ(eq4.matches(planeswalker), rules::Match::Yes);
    planeswalker.baseLoyalty = 3;
    EXPECT_EQ(eq4.matches(planeswalker), rules::Match::No);
    planeswalker.baseLoyaltyKnown = false;
    EXPECT_EQ(eq4.matches(planeswalker), rules::Match::Unknown);
}

// CR 306.5 / 310.4: a Battle's Defense is kept in the face's loyalty field but is not a printed loyalty.
TEST_F(PrintedLoyaltyTest, BattleDefenseIsNotPrintedLoyalty)
{
    startGame();
    Server_Card *walker = put(players[0], "Test Walker");
    Server_Card *siege = put(players[0], "Test Siege");
    ASSERT_NE(walker, nullptr);
    ASSERT_NE(siege, nullptr);
    const rules::CardFacts w = serverrules::factsOf(server.library, walker, true);
    EXPECT_TRUE(w.baseLoyaltyKnown);
    EXPECT_EQ(w.baseLoyalty, 4);
    const rules::CardFacts b = serverrules::factsOf(server.library, siege, true);
    EXPECT_TRUE(b.baseLoyaltyKnown);
    EXPECT_EQ(b.baseLoyalty, 0);
}
