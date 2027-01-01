/** @file zone_all_test.cpp
 *  @brief Tests for ChangeZoneAll and SacrificeAll (ZONE-S3): graveyard and battlefield origins, the support check,
 *         Auras left alone, unknown-type refusal, the 100 card cap and undo. Scripts are made-up cards.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_card_effects.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "movecard_test_fixture.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>
#include <tuple>

// RNG_Abstract *rng is provided by movecard_rng.cpp (every grouped movecard test links it).

namespace
{

using movecard_test::LowestRng;

using movecard_test::QuietUserInterface;

using movecard_test::ScriptedServer;

const char *kScripts[][2] = {
    {"replenish", "Name:Test Replenish\nManaCost:3 W\nTypes:Sorcery\nA:SP$ ChangeZoneAll | ChangeType$ "
                  "Enchantment.YouOwn | Origin$ Graveyard | Destination$ Battlefield\n"},
    {"bury", "Name:Test Exile Graves\nManaCost:3 W\nTypes:Sorcery\nA:SP$ ChangeZoneAll | ChangeType$ Creature | "
             "Origin$ Graveyard | Destination$ Exile\n"},
    {"bounce", "Name:Test Bounce All\nManaCost:3 U\nTypes:Sorcery\nA:SP$ ChangeZoneAll | ChangeType$ Creature | "
               "Origin$ Battlefield | Destination$ Hand\n"},
    {"unsummon", "Name:Test Unsummon\nManaCost:U\nTypes:Instant\nA:SP$ ChangeZone | ValidTgts$ Creature | "
                 "Origin$ Battlefield | Destination$ Hand | TgtPrompt$ Select target creature\n"},
    {"sac", "Name:Test Sacrifice All\nManaCost:3 B\nTypes:Sorcery\nA:SP$ SacrificeAll | ValidCards$ Creature\n"},
    {"sacyou", "Name:Test Sacrifice Yours\nManaCost:3 B\nTypes:Sorcery\nA:SP$ SacrificeAll | ValidCards$ Creature | "
               "Controller$ You\n"},
    {"rise",
     "Name:Test Rise\nManaCost:7 B B\nTypes:Sorcery\n"
     "A:SP$ ChangeZoneAll | ChangeType$ Creature | Origin$ Graveyard | Destination$ Battlefield | GainControl$ True\n"},
    {"eotrise",
     "Name:Test EOT Rise\nManaCost:3 B\nTypes:Sorcery\n"
     "A:SP$ ChangeZoneAll | ChangeType$ Creature | Origin$ Graveyard | Destination$ Battlefield | AtEOT$ Sacrifice\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"ench", "Name:Test Enchantment\nManaCost:1 W\nTypes:Enchantment\n"},
    {"enchbear", "Name:Test Enchantment Bear\nManaCost:1 G\nTypes:Enchantment Creature Bear\nPT:2/2\n"},
    // Two links of one resolve matching the same card, as Farewell's creature and enchantment modes do.
    {"multiexile", "Name:Test Multi Exile\nManaCost:3 W\nTypes:Sorcery\n"
                   "A:SP$ ChangeZoneAll | ChangeType$ Creature | Origin$ Battlefield | Destination$ Exile | "
                   "SubAbility$ DBSecond\n"
                   "SVar:DBSecond:DB$ ChangeZoneAll | ChangeType$ Enchantment | Origin$ Battlefield | "
                   "Destination$ Exile\n"},
    {"multibounce", "Name:Test Exile Then Bounce\nManaCost:3 W U\nTypes:Sorcery\n"
                    "A:SP$ ChangeZoneAll | ChangeType$ Creature | Origin$ Battlefield | Destination$ Exile | "
                    "SubAbility$ DBSecond\n"
                    "SVar:DBSecond:DB$ ChangeZoneAll | ChangeType$ Permanent | Origin$ Battlefield | "
                    "Destination$ Hand\n"},
    {"multireturn", "Name:Test Exile Return Sacrifice\nManaCost:3 W B\nTypes:Sorcery\n"
                    "A:SP$ ChangeZoneAll | ChangeType$ Creature | Origin$ Battlefield | Destination$ Exile | "
                    "SubAbility$ DBBack\n"
                    "SVar:DBBack:DB$ ChangeZoneAll | ChangeType$ Creature | Origin$ Exile | "
                    "Destination$ Battlefield | SubAbility$ DBSac\n"
                    "SVar:DBSac:DB$ SacrificeAll | ValidCards$ Creature\n"},
    {"multiremember", "Name:Test Exile Remember Sacrifice\nManaCost:3 W B\nTypes:Sorcery\n"
                      "A:SP$ ChangeZoneAll | ChangeType$ Creature | Origin$ Battlefield | Destination$ Exile | "
                      "RememberChanged$ True | SubAbility$ DBBack\n"
                      "SVar:DBBack:DB$ ChangeZoneAll | ChangeType$ Card.IsRemembered | Origin$ Exile | "
                      "Destination$ Battlefield | SubAbility$ DBSac\n"
                      "SVar:DBSac:DB$ SacrificeAll | ValidCards$ Creature\n"},
    {"multisplit", "Name:Test Exile Then Sacrifice\nManaCost:3 W B\nTypes:Sorcery\n"
                   "A:SP$ ChangeZoneAll | ChangeType$ Creature | Origin$ Battlefield | Destination$ Exile | "
                   "SubAbility$ DBSecond\n"
                   "SVar:DBSecond:DB$ SacrificeAll | ValidCards$ Creature\n"},
    // The Maelstrom Pulse shape: the target and every other permanent with its name.
    {"pulse", "Name:Test Pulse\nManaCost:1 B G\nTypes:Sorcery\n"
              "A:SP$ TargetOnly | ValidTgts$ Permanent.nonLand | SubAbility$ DestroyAll\n"
              "SVar:DestroyAll:DB$ DestroyAll | ValidCards$ TargetedCard.Self,Permanent.NotDefinedTargeted+"
              "sharesNameWith Targeted\n"},
    {"study", "Name:Test Study\nVariant:UniversesWithin:FlavorName:Test Harmonics\nManaCost:2 U\n"
              "Types:Enchantment\n"},
    {"aura", "Name:Test Aura\nManaCost:1 W\nTypes:Enchantment Aura\nK:Enchant creature\n"},
};

std::string makeDeck(bool alternateTitles)
{
    DeckList deck;
    for (int i = 0; alternateTitles && i < 4; ++i) {
        for (const char *name : {"Test Pulse", "Test Study", "Test Harmonics"}) {
            deck.addCard(name, "main");
        }
    }
    for (const char *name : {"Test Replenish", "Test Exile Graves", "Test Bounce All", "Test Sacrifice All",
                             "Test Sacrifice Yours", "Test Rise", "Test Aura", "Mystery Card", "Test Multi Exile",
                             "Test Exile Then Sacrifice", "Test Exile Then Bounce", "Test Exile Return Sacrifice",
                             "Test Exile Remember Sacrifice", "Test Enchantment Bear"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 12; ++i) {
        deck.addCard("Test Unsummon", "main");
    }
    for (int i = 0; i < 4; ++i) {
        deck.addCard("Test EOT Rise", "main"); // one may sit in the opening hand
    }
    for (int i = 0; i < 3; ++i) {
        deck.addCard("Test Enchantment", "main");
    }
    for (int i = 0; i < 260; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class ZoneAllTest : public movecard_test::MoveCardTestBase<3, LowestRng, QuietUserInterface, ScriptedServer>
{
protected:
    bool alternateTitles = false; ///< puts the same-name cards into the decks

    void SetUp() override
    {
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
        }
        MoveCardTestBase::SetUp();
    }

    void startGame()
    {
        startSeatedGame({.deck = makeDeck(alternateTitles)});
    }

    /// Moves the first card called @p name from the library to @p zone.
    static Server_Card *put(Server_Player *player, const QString &name, const char *zone)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *to = player->getZones().value(zone);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, to, 0, 0), Response::RespOk);
                return to->getCards().last();
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static int count(Server_Player *player, const char *zone)
    {
        return player->getZones().value(zone)->getCards().size();
    }

    static int countNamed(Server_Player *player, const char *zone, const QString &name)
    {
        int n = 0;
        for (const Server_Card *card : player->getZones().value(zone)->getCards()) {
            n += card->getName() == name ? 1 : 0;
        }
        return n;
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }
};

// #4302: a card printed under an alternate title has the same name as every other printing, whichever is targeted.
TEST_F(ZoneAllTest, SameNameReachesCopiesPrintedUnderAnAlternateTitle)
{
    alternateTitles = true;
    startGame();
    for (const char *targetTitle : {"Test Harmonics", "Test Study"}) {
        SCOPED_TRACE(targetTitle);
        Server_Card *target = put(players[1], targetTitle, ZoneNames::TABLE);
        put(players[2], "Test Harmonics", ZoneNames::TABLE);
        put(players[2], "Test Study", ZoneNames::TABLE);
        Server_Card *other = put(players[2], "Test Enchantment", ZoneNames::TABLE);
        Server_Card *spell = put(players[0], "Test Pulse", ZoneNames::STACK);
        Command_CreateArrow arrow;
        arrow.set_start_player_id(players[0]->getPlayerId());
        arrow.set_start_zone(ZoneNames::STACK);
        arrow.set_start_card_id(spell->getId());
        arrow.set_target_player_id(players[1]->getPlayerId());
        arrow.set_target_zone(ZoneNames::TABLE);
        arrow.set_target_card_id(target->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(players[0]->cmdCreateArrow(arrow, rc, ges), Response::RespOk);
        ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
        EXPECT_EQ(countNamed(players[1], ZoneNames::TABLE, targetTitle), 0);
        EXPECT_EQ(countNamed(players[2], ZoneNames::TABLE, "Test Harmonics"), 0);
        EXPECT_EQ(countNamed(players[2], ZoneNames::TABLE, "Test Study"), 0);
        EXPECT_TRUE(players[2]->getZones().value(ZoneNames::TABLE)->getCards().contains(other));
    }
}

/// (title of the card, title of the printing the copy copied, whether the copy is the target)
class AlternateTitleCopyTest : public ZoneAllTest,
                               public ::testing::WithParamInterface<std::tuple<const char *, const char *, bool>>
{
};

// A copy of a card printed under an alternate title has the real card's name too, as the target and as another card.
TEST_P(AlternateTitleCopyTest, SharesTheRealCardsName)
{
    const auto [title, copiedTitle, targetTheCopy] = GetParam();
    alternateTitles = true;
    startGame();
    Server_Card *card = put(players[1], title, ZoneNames::TABLE);
    Server_Card *copy = put(players[2], "Test Bear", ZoneNames::TABLE);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Pulse", ZoneNames::STACK);
    ASSERT_TRUE(card && copy && bear && spell);
    copy->setCopyOf(copiedTitle);
    Command_CreateArrow arrow;
    arrow.set_start_player_id(players[0]->getPlayerId());
    arrow.set_start_zone(ZoneNames::STACK);
    arrow.set_start_card_id(spell->getId());
    arrow.set_target_player_id(players[targetTheCopy ? 2 : 1]->getPlayerId());
    arrow.set_target_zone(ZoneNames::TABLE);
    arrow.set_target_card_id(targetTheCopy ? copy->getId() : card->getId());
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdCreateArrow(arrow, rc, ges), Response::RespOk);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE), 0);
    EXPECT_EQ(count(players[2], ZoneNames::TABLE), 0);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE), 1) << "the copy's own printed name doesn't count";
}

INSTANTIATE_TEST_SUITE_P(BothDirections,
                         AlternateTitleCopyTest,
                         ::testing::Combine(::testing::Values("Test Harmonics", "Test Study"),
                                            ::testing::Values("Test Harmonics", "Test Study"),
                                            ::testing::Bool()));

TEST_F(ZoneAllTest, SupportCheck)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse(
                  "SP$ ChangeZoneAll | ChangeType$ Enchantment.YouOwn | Origin$ Graveyard | Destination$ Battlefield")),
              QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse(
                  "SP$ ChangeZoneAll | ChangeType$ Creature | Origin$ Battlefield | Destination$ Exile")),
              QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("SP$ SacrificeAll | ValidCards$ Creature.OppCtrl")), QStringList{});
    // SACRIFICE-PARAMS: Defined$ Self / Enchanted / Equipped and Controller$ You are read; Defined$ Targeted beside a
    // card ValidTgts$ names the same subject (its controller sacrifices it), and DelayTriggerRememberedLKI is the
    // delayed trigger's carried cards, which DefinedSpec reads as Remembered.
    for (const char *ok :
         {"SP$ SacrificeAll | Defined$ Self", "SP$ SacrificeAll | Defined$ Self | Controller$ You",
          "SP$ SacrificeAll | Defined$ Enchanted", "SP$ SacrificeAll | ValidCards$ Creature | Controller$ You",
          "SP$ SacrificeAll | ValidCards$ Creature | SacMessage$ a creature",
          "SP$ SacrificeAll | Defined$ Targeted | ValidTgts$ Creature",
          "SP$ SacrificeAll | Defined$ DelayTriggerRememberedLKI",
          "DB$ Sacrifice | SacValid$ Creature | SacMessage$ a creature",
          "DB$ Sacrifice | SacValid$ Creature | ConditionPresent$ Card.cmcLE3 | ConditionCompare$ GE1"}) {
        EXPECT_EQ(checkAbilityLink(ScriptAbility::parse(ok)), QStringList{}) << ok;
    }
    // Library origins and ordered library destinations are now automated; remaining unsupported parameters stay manual.
    for (const char *ok : {
             "SP$ ChangeZoneAll | ChangeType$ Card | Origin$ Hand | Destination$ Exile",
             "SP$ ChangeZoneAll | ChangeType$ Card | Origin$ Library | Destination$ Exile",
             "SP$ ChangeZoneAll | ChangeType$ Card | Origin$ Graveyard | Destination$ Library",
             // A missing ChangeType$ is every card, as the resolver reads it.
             "SP$ ChangeZoneAll | Origin$ Graveyard | Destination$ Hand",
             // SacrificeAll reads Defined$ Targeted with its own card target (#1983), and a delayed trigger's
             // remembered cards (#1857), which the parser rewrites to Remembered.
             "SP$ SacrificeAll | Defined$ Targeted | ValidTgts$ Creature",
             "SP$ SacrificeAll | Defined$ DelayTriggerRememberedLKI",
             // The triggering player (Archfiend of Depravity): the server resolves Controller$ through the shared
             // player reader and keeps only that player's permanents.
             "SP$ SacrificeAll | ValidCards$ Creature | Controller$ TriggeredPlayer",
         }) {
        EXPECT_EQ(checkAbilityLink(ScriptAbility::parse(ok)), QStringList{}) << ok;
    }
    for (const char *manual : {
             "SP$ ChangeZoneAll | ChangeType$ Card | Origin$ Graveyard | Destination$ Hand | Tapped$ True",
             "SP$ ChangeZoneAll | ChangeType$ Card | Origin$ Graveyard | Destination$ Hand | ChangeNum$ 2",
             "SP$ ChangeZoneAll | ChangeType$ Card | Origin$ Graveyard | Destination$ Graveyard",
             "SP$ SacrificeAll | Defined$ Self | ValidCards$ Creature",
             "SP$ SacrificeAll",
         }) {
        EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse(manual)).isEmpty()) << manual;
    }
    EXPECT_NE(EffectHandlerRegistry::instance().find(QStringLiteral("ChangeZoneAll")), nullptr);
    EXPECT_NE(EffectHandlerRegistry::instance().find(QStringLiteral("SacrificeAll")), nullptr);
}

TEST_F(ZoneAllTest, ReplenishReturnsOwnEnchantmentsLeavesAurasAndUndoes)
{
    startGame();
    put(players[0], "Test Enchantment", ZoneNames::GRAVE);
    put(players[0], "Test Enchantment", ZoneNames::GRAVE);
    put(players[0], "Test Aura", ZoneNames::GRAVE);
    put(players[0], "Test Bear", ZoneNames::GRAVE);
    put(players[1], "Test Enchantment", ZoneNames::GRAVE); // not the caster's
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Replenish", ZoneNames::STACK)), Response::RespOk);
    EXPECT_EQ(countNamed(players[0], ZoneNames::TABLE, "Test Enchantment"), 2);
    EXPECT_EQ(countNamed(players[0], ZoneNames::TABLE, "Test Aura"), 0);
    EXPECT_EQ(countNamed(players[0], ZoneNames::GRAVE, "Test Aura"), 1);
    EXPECT_EQ(countNamed(players[0], ZoneNames::GRAVE, "Test Bear"), 1);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE), 0);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE), 0);
    EXPECT_EQ(countNamed(players[0], ZoneNames::GRAVE, "Test Enchantment"), 2);
    EXPECT_EQ(countNamed(players[1], ZoneNames::GRAVE, "Test Enchantment"), 1);
}

TEST_F(ZoneAllTest, AtEotSacrificesTheReturnedPermanentsAtTheEndStep)
{
    startGame();
    put(players[0], "Test Bear", ZoneNames::GRAVE);
    put(players[0], "Test Bear", ZoneNames::GRAVE);
    ASSERT_EQ(resolve(players[0], put(players[0], "Test EOT Rise", ZoneNames::STACK)), Response::RespOk);
    EXPECT_EQ(countNamed(players[0], ZoneNames::TABLE, "Test Bear"), 2);
    ASSERT_EQ(game->getEndStepDuties().size(), 2);
    game->turn().setActivePhase(10); // the end step
    EXPECT_EQ(countNamed(players[0], ZoneNames::TABLE, "Test Bear"), 0);
    EXPECT_EQ(countNamed(players[0], ZoneNames::GRAVE, "Test Bear"), 2);
    EXPECT_TRUE(game->getEndStepDuties().isEmpty());
}

TEST_F(ZoneAllTest, AtEotDutyUndoneWithTheSpell)
{
    startGame();
    put(players[0], "Test Bear", ZoneNames::GRAVE);
    put(players[0], "Test Bear", ZoneNames::GRAVE);
    ASSERT_EQ(resolve(players[0], put(players[0], "Test EOT Rise", ZoneNames::STACK)), Response::RespOk);
    EXPECT_EQ(countNamed(players[0], ZoneNames::TABLE, "Test Bear"), 2);
    ASSERT_EQ(game->getEndStepDuties().size(), 2);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(game->getEndStepDuties().isEmpty());
    EXPECT_EQ(countNamed(players[0], ZoneNames::TABLE, "Test Bear"), 0);
    EXPECT_EQ(countNamed(players[0], ZoneNames::GRAVE, "Test Bear"), 2);
}

TEST_F(ZoneAllTest, UndoRefusedWhenAMovedCardLeftItsDestination)
{
    startGame();
    put(players[0], "Test Enchantment", ZoneNames::GRAVE);
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Replenish", ZoneNames::STACK)), Response::RespOk);
    Server_CardZone *table = players[0]->getZones().value(ZoneNames::TABLE);
    ASSERT_EQ(table->getCards().size(), 1);
    CardToMove move;
    move.set_card_id(table->getCards().first()->getId());
    GameEventStorage ges;
    ASSERT_EQ(players[0]->moveCard(ges, table, {&move}, players[0]->getZones().value(ZoneNames::HAND), 0, 0),
              Response::RespOk);
    EXPECT_EQ(undoResolve(players[0]), Response::RespContextError);
}

TEST_F(ZoneAllTest, GraveyardsToExileForEveryPlayerAndUndoKeepsOrder)
{
    startGame();
    put(players[1], "Test Bear", ZoneNames::GRAVE);
    put(players[1], "Test Enchantment", ZoneNames::GRAVE);
    put(players[1], "Test Bear", ZoneNames::GRAVE);
    put(players[2], "Test Bear", ZoneNames::GRAVE);
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Exile Graves", ZoneNames::STACK)), Response::RespOk);
    EXPECT_EQ(count(players[1], ZoneNames::EXILE), 2);
    EXPECT_EQ(count(players[2], ZoneNames::EXILE), 1);
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE), 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(count(players[1], ZoneNames::EXILE), 0);
    const QList<Server_Card *> grave = players[1]->getZones().value(ZoneNames::GRAVE)->getCards();
    ASSERT_EQ(grave.size(), 3);
    EXPECT_EQ(grave[0]->getName(), QString("Test Bear"));
    EXPECT_EQ(grave[1]->getName(), QString("Test Enchantment"));
    EXPECT_EQ(grave[2]->getName(), QString("Test Bear"));
}

TEST_F(ZoneAllTest, BattlefieldToHandAndUndo)
{
    startGame();
    put(players[1], "Test Bear", ZoneNames::TABLE)->setTapped(true);
    put(players[2], "Test Bear", ZoneNames::TABLE);
    put(players[2], "Test Enchantment", ZoneNames::TABLE);
    const int hand1 = count(players[1], ZoneNames::HAND);
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Bounce All", ZoneNames::STACK)), Response::RespOk);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE), 0);
    EXPECT_EQ(count(players[2], ZoneNames::TABLE), 1); // the enchantment stays
    EXPECT_EQ(count(players[1], ZoneNames::HAND), hand1 + 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    ASSERT_EQ(count(players[1], ZoneNames::TABLE), 1);
    EXPECT_TRUE(players[1]->getZones().value(ZoneNames::TABLE)->getCards().first()->getTapped());
    EXPECT_EQ(count(players[1], ZoneNames::HAND), hand1);
}

TEST_F(ZoneAllTest, MassBounceExilesUnearthedAndExileIfLeavesCreaturesAndReturnsRest)
{
    startGame();
    Server_Card *unearthed = put(players[1], "Test Bear", ZoneNames::TABLE);
    unearthed->setUnearthed(true);
    Server_Card *marked = put(players[2], "Test Bear", ZoneNames::TABLE);
    EndOfTurnBuff buff;
    buff.targetPlayerId = players[2]->getPlayerId();
    buff.targetCardId = marked->getId();
    buff.exileIfLeaves = true;
    effecthandlers::addBuffsRecordedByCaller(game, {buff});
    put(players[0], "Test Bear", ZoneNames::TABLE);
    const int hand0 = countNamed(players[0], ZoneNames::HAND, "Test Bear");
    const int hand1 = countNamed(players[1], ZoneNames::HAND, "Test Bear");
    const int hand2 = countNamed(players[2], ZoneNames::HAND, "Test Bear");
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Bounce All", ZoneNames::STACK)), Response::RespOk);
    EXPECT_EQ(countNamed(players[1], ZoneNames::EXILE, "Test Bear"), 1);
    EXPECT_EQ(countNamed(players[2], ZoneNames::EXILE, "Test Bear"), 1);
    EXPECT_EQ(countNamed(players[1], ZoneNames::HAND, "Test Bear"), hand1);
    EXPECT_EQ(countNamed(players[2], ZoneNames::HAND, "Test Bear"), hand2);
    EXPECT_EQ(countNamed(players[0], ZoneNames::HAND, "Test Bear"), hand0 + 1);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE), 0);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE), 1);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE), 1);
    EXPECT_EQ(count(players[2], ZoneNames::TABLE), 1);
    EXPECT_EQ(count(players[1], ZoneNames::EXILE), 0);
    EXPECT_EQ(count(players[2], ZoneNames::EXILE), 0);
    EXPECT_EQ(countNamed(players[0], ZoneNames::HAND, "Test Bear"), hand0);
}

TEST_F(ZoneAllTest, TargetedBounceExilesAnUnearthedCreatureAndReturnsANormalOne)
{
    startGame();
    Server_Card *unearthed = put(players[1], "Test Bear", ZoneNames::TABLE);
    unearthed->setUnearthed(true);
    Server_Card *normal = put(players[2], "Test Bear", ZoneNames::TABLE);
    const int hand1 = countNamed(players[1], ZoneNames::HAND, "Test Bear");
    const int hand2 = countNamed(players[2], ZoneNames::HAND, "Test Bear");
    auto bounce = [&](const char *name, Server_Card *target, const char *spellName) {
        Server_Card *spell = put(players[0], spellName, ZoneNames::STACK);
        ASSERT_NE(spell, nullptr);
        Command_CreateArrow arrow;
        arrow.set_start_player_id(players[0]->getPlayerId());
        arrow.set_start_zone(ZoneNames::STACK);
        arrow.set_start_card_id(spell->getId());
        arrow.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        arrow.set_target_zone(ZoneNames::TABLE);
        arrow.set_target_card_id(target->getId());
        ResponseContainer rc(0);
        GameEventStorage arrowGes;
        ASSERT_EQ(players[0]->cmdCreateArrow(arrow, rc, arrowGes), Response::RespOk) << name;
        EXPECT_EQ(resolve(players[0], spell), Response::RespOk) << name;
    };
    bounce("unearthed", unearthed, "Test Unsummon");
    EXPECT_EQ(countNamed(players[1], ZoneNames::EXILE, "Test Bear"), 1);
    EXPECT_EQ(countNamed(players[1], ZoneNames::HAND, "Test Bear"), hand1);
    EXPECT_EQ(countNamed(players[1], ZoneNames::TABLE, "Test Bear"), 0);
    bounce("normal", normal, "Test Unsummon");
    EXPECT_EQ(countNamed(players[2], ZoneNames::HAND, "Test Bear"), hand2 + 1);
    EXPECT_EQ(countNamed(players[2], ZoneNames::EXILE, "Test Bear"), 0);
}

TEST_F(ZoneAllTest, SacrificeAllExilesAnUnearthedCreatureAndSacrificesTheRest)
{
    startGame();
    Server_Card *unearthed = put(players[0], "Test Bear", ZoneNames::TABLE);
    unearthed->setUnearthed(true);
    put(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Sacrifice All", ZoneNames::STACK)), Response::RespOk);
    EXPECT_EQ(countNamed(players[0], ZoneNames::EXILE, "Test Bear"), 1);
    EXPECT_EQ(countNamed(players[0], ZoneNames::GRAVE, "Test Bear"), 0);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE), 0);
    EXPECT_EQ(countNamed(players[1], ZoneNames::GRAVE, "Test Bear"), 1);
    EXPECT_EQ(count(players[1], ZoneNames::EXILE), 0);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE), 0);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE), 1);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE), 1);
    EXPECT_EQ(countNamed(players[0], ZoneNames::EXILE, "Test Bear"), 0);
    EXPECT_EQ(countNamed(players[1], ZoneNames::GRAVE, "Test Bear"), 0);
}

TEST_F(ZoneAllTest, SacrificeAllSendsCreaturesToTheGraveyardAndUndoes)
{
    startGame();
    put(players[0], "Test Bear", ZoneNames::TABLE);
    put(players[1], "Test Bear", ZoneNames::TABLE);
    put(players[1], "Test Bear", ZoneNames::TABLE);
    put(players[2], "Test Enchantment", ZoneNames::TABLE);
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Sacrifice All", ZoneNames::STACK)), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE), 0);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE), 0);
    EXPECT_EQ(countNamed(players[1], ZoneNames::GRAVE, "Test Bear"), 2);
    EXPECT_EQ(count(players[2], ZoneNames::TABLE), 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE), 2);
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE), 0);
}

TEST_F(ZoneAllTest, SacrificeAllControllerYouTakesOnlyTheCastersCreaturesAndUndoes)
{
    startGame();
    put(players[0], "Test Bear", ZoneNames::TABLE);
    put(players[0], "Test Bear", ZoneNames::TABLE);
    put(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Sacrifice Yours", ZoneNames::STACK)), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE), 0);
    EXPECT_EQ(countNamed(players[0], ZoneNames::GRAVE, "Test Bear"), 2);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE), 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE), 2);
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE), 0);
}

TEST_F(ZoneAllTest, AnUnknownTypeRefusesAndChangesNothing)
{
    startGame();
    put(players[1], "Test Bear", ZoneNames::GRAVE);
    put(players[2], "Mystery Card", ZoneNames::GRAVE); // no script: its types are unknown
    EXPECT_EQ(resolve(players[0], put(players[0], "Test Exile Graves", ZoneNames::STACK)), Response::RespContextError);
    EXPECT_EQ(count(players[1], ZoneNames::EXILE), 0);
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE), 1);
}

TEST_F(ZoneAllTest, CapsAtOneHundredCards)
{
    startGame();
    for (int i = 0; i < 60; ++i) {
        put(players[1], "Test Bear", ZoneNames::GRAVE);
        put(players[2], "Test Bear", ZoneNames::GRAVE);
    }
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Exile Graves", ZoneNames::STACK)), Response::RespOk);
    EXPECT_EQ(count(players[1], ZoneNames::EXILE) + count(players[2], ZoneNames::EXILE), 100);
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE) + count(players[2], ZoneNames::GRAVE), 20);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(count(players[1], ZoneNames::EXILE) + count(players[2], ZoneNames::EXILE), 0);
}

TEST_F(ZoneAllTest, GainControlReanimatesAllGraveyardsUnderCasterControlAndUndoes)
{
    startGame();
    put(players[0], "Test Bear", ZoneNames::GRAVE);
    put(players[1], "Test Bear", ZoneNames::GRAVE);
    put(players[1], "Test Enchantment", ZoneNames::GRAVE);
    put(players[2], "Test Bear", ZoneNames::GRAVE);

    ASSERT_EQ(resolve(players[0], put(players[0], "Test Rise", ZoneNames::STACK)), Response::RespOk);
    EXPECT_EQ(countNamed(players[0], ZoneNames::TABLE, "Test Bear"), 3)
        << "all three creatures enter under caster's control";
    EXPECT_EQ(count(players[1], ZoneNames::TABLE), 0);
    EXPECT_EQ(count(players[2], ZoneNames::TABLE), 0);
    EXPECT_EQ(countNamed(players[1], ZoneNames::GRAVE, "Test Enchantment"), 1) << "noncreatures stay in graveyard";

    // Opponent-owned creatures carry Owner: annotations on caster's battlefield.
    int ownedByOpponents = 0;
    for (const Server_Card *card : players[0]->getZones().value(ZoneNames::TABLE)->getCards()) {
        if (card->getAnnotation().contains("Owner: B") || card->getAnnotation().contains("Owner: C")) {
            ++ownedByOpponents;
        }
    }
    EXPECT_EQ(ownedByOpponents, 2);

    // Undo returns every creature back to its true owner's graveyard.
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE), 0);
    EXPECT_EQ(countNamed(players[0], ZoneNames::GRAVE, "Test Bear"), 1);
    EXPECT_EQ(countNamed(players[1], ZoneNames::GRAVE, "Test Bear"), 1);
    EXPECT_EQ(countNamed(players[2], ZoneNames::GRAVE, "Test Bear"), 1);
}

// #1754: Farewell's creature and enchantment modes both match an enchantment creature. It leaves once.
TEST_F(ZoneAllTest, ModesMatchingTheSameCardExileItOnceAndUndo)
{
    startGame();
    put(players[1], "Test Enchantment Bear", ZoneNames::TABLE);
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Multi Exile", ZoneNames::STACK)), Response::RespOk);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE), 0);
    EXPECT_EQ(countNamed(players[1], ZoneNames::EXILE, "Test Enchantment Bear"), 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(countNamed(players[1], ZoneNames::TABLE, "Test Enchantment Bear"), 1);
    EXPECT_EQ(count(players[1], ZoneNames::EXILE), 0);
}

// An earlier instruction's move takes the card away before a later one looks at it (CR 608.2c, 400.7): exile
// then SacrificeAll resolves, exiles the card, and does not also sacrifice it.
TEST_F(ZoneAllTest, ExileThenSacrificeAllMovesTheCardOnceWithoutRefusing)
{
    startGame();
    put(players[1], "Test Enchantment Bear", ZoneNames::TABLE);
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Exile Then Sacrifice", ZoneNames::STACK)), Response::RespOk);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE), 0);
    EXPECT_EQ(countNamed(players[1], ZoneNames::EXILE, "Test Enchantment Bear"), 1);
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE), 0);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(countNamed(players[1], ZoneNames::TABLE, "Test Enchantment Bear"), 1);
    EXPECT_EQ(count(players[1], ZoneNames::EXILE), 0);
}

// An earlier instruction moves a card away; a later ChangeZoneAll to another zone finds nothing of it (CR 608.2c).
TEST_F(ZoneAllTest, LaterInstructionSkipsACardAnEarlierOneMovedAway)
{
    startGame();
    put(players[1], "Test Enchantment Bear", ZoneNames::TABLE);
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Exile Then Bounce", ZoneNames::STACK)), Response::RespOk);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE), 0);
    EXPECT_EQ(countNamed(players[1], ZoneNames::EXILE, "Test Enchantment Bear"), 1);
    EXPECT_EQ(countNamed(players[1], ZoneNames::HAND, "Test Enchantment Bear"), 0);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(countNamed(players[1], ZoneNames::TABLE, "Test Enchantment Bear"), 1);
    EXPECT_EQ(count(players[1], ZoneNames::EXILE), 0);
    EXPECT_EQ(count(players[1], ZoneNames::HAND), 0);
}

// Exile, return, then SacrificeAll: the returned card is a new object (CR 400.7). The return can't be planned while the
// card is still on the battlefield, so the chain stays manual rather than skip it.
TEST_F(ZoneAllTest, ExileReturnThenSacrificeAllDoesNotHideTheReturnedCard)
{
    startGame();
    put(players[1], "Test Enchantment Bear", ZoneNames::TABLE);
    EXPECT_EQ(resolve(players[0], put(players[0], "Test Exile Return Sacrifice", ZoneNames::STACK)),
              Response::RespContextError);
    EXPECT_EQ(countNamed(players[1], ZoneNames::TABLE, "Test Enchantment Bear"), 1);
    EXPECT_EQ(count(players[1], ZoneNames::EXILE), 0);
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE), 0);
}

// The return follows the remembered card, so the returned object is a new one (CR 400.7) and the sacrifice takes it.
TEST_F(ZoneAllTest, ExileRememberedReturnThenSacrificeAllSacrificesTheReturnedCard)
{
    startGame();
    put(players[1], "Test Enchantment Bear", ZoneNames::TABLE);
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Exile Remember Sacrifice", ZoneNames::STACK)),
              Response::RespOk);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE), 0);
    EXPECT_EQ(count(players[1], ZoneNames::EXILE), 0);
    EXPECT_EQ(countNamed(players[1], ZoneNames::GRAVE, "Test Enchantment Bear"), 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(countNamed(players[1], ZoneNames::TABLE, "Test Enchantment Bear"), 1);
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE), 0);
}

} // namespace
