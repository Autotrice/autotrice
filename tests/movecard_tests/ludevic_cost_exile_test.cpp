/** @file ludevic_cost_exile_test.cpp
 *  @brief Issue 4756 (CR 607.2a, 711.4): cards exiled by a cost paid on one face of a double-faced card are exiled with
 * the card, so the other face's `ExiledWithSource` readers find them. Uses the real Ludevic, Necrogenius // Olag
 * script.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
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
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>
#include <utility>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{

using movecard_test::QuietRng;

using movecard_test::QuietUserInterface;

using movecard_test::ScriptedServer;

const char *kScripts[][2] = {
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    // A creature card the server can't copy: it enters under an opponent's control of its owner's choice.
    {"xantcha",
     "Name:Test Xantcha\nManaCost:1 B R\nTypes:Legendary Creature Phyrexian Minion\nPT:5/5\n"
     "R:Event$ Moved | ValidCard$ Card.Self | Destination$ Battlefield | ReplaceWith$ DBChooseOpp | Layer$ Control | "
     "Description$ CARDNAME enters under the control of an opponent of your choice.\n"
     "SVar:DBChooseOpp:DB$ ChoosePlayer | Defined$ You | Choices$ Player.Opponent | ChoiceTitle$ Choose an opponent "
     "to give control to | AILogic$ Curse | SubAbility$ MoveToPlay\n"
     "SVar:MoveToPlay:DB$ ChangeZone | Hidden$ True | Origin$ All | Destination$ Battlefield | Defined$ ReplacedCard | "
     "GainControl$ ChosenPlayer | SubAbility$ DBCleanup\n"
     "SVar:DBCleanup:DB$ Cleanup | ClearChosenPlayer$ True\n"},
    // Ludevic, Necrogenius // Olag, Ludevic's Hubris, as the cardsfolder has it.
    {"ludevic_necrogenius_olag_ludevics_hubris",
     "Name:Ludevic, Necrogenius\n"
     "ManaCost:U B\n"
     "Types:Legendary Creature Human Wizard\n"
     "PT:2/3\n"
     "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ TrigMill | "
     "TriggerDescription$ Whenever CARDNAME enters or attacks, mill a card.\n"
     "T:Mode$ Attacks | ValidCard$ Card.Self | Execute$ TrigMill | Secondary$ True | TriggerDescription$ Whenever "
     "CARDNAME enters or attacks, mill a card.\n"
     "SVar:TrigMill:DB$ Mill | NumCards$ 1 | Defined$ You\n"
     "A:AB$ SetState | Cost$ XMin1 X U U B B ExileFromGrave<X/Creature/creature cards> | Defined$ Self | Mode$ "
     "Transform | SorcerySpeed$ True | SpellDescription$ Transform NICKNAME. X can't be zero. Activate only as a "
     "sorcery.\n"
     "SVar:X:Count$xPaid\n"
     "DeckHas:Ability$Mill|Counters\n"
     "DeckHints:Ability$Graveyard\n"
     "AlternateMode:DoubleFaced\n"
     "Oracle:Whenever Ludevic, Necrogenius enters or attacks, mill a card.\\n{X}{U}{U}{B}{B}, Exile X creature cards "
     "from your graveyard: Transform Ludevic. X can't be zero. Activate only as a sorcery.\n"
     "\n"
     "ALTERNATE\n"
     "\n"
     "Name:Olag, Ludevic's Hubris\n"
     "ManaCost:no cost\n"
     "Colors:blue,black\n"
     "Types:Legendary Creature Zombie\n"
     "PT:4/4\n"
     "R:Event$ Transform | ValidCard$ Card.Self | ReplaceWith$ Copy | Description$ As this creature transforms into "
     "CARDNAME, it becomes a copy of a creature card exiled with it, except its name is Olag, Ludevic's Hubris, it's "
     "4/4, and it's a legendary blue and black Zombie in addition to its other colors and types. Put a number of +1/+1 "
     "counters on NICKNAME equal to the number of creature cards exiled with it.\n"
     "SVar:Copy:DB$ Clone | Choices$ Creature.ExiledWithSource | ChoiceZone$ Exile | NewName$ Olag, Ludevic's Hubris | "
     "SetPower$ 4 | SetToughness$ 4 | AddTypes$ Legendary & Zombie | AddColors$ Blue,Black | SubAbility$ DBPutCounter\n"
     "SVar:DBPutCounter:DB$ PutCounter | CounterNum$ Y | CounterType$ P1P1\n"
     "SVar:Y:Count$ValidExile Creature.ExiledWithSource\n"
     "Oracle:As this creature transforms into Olag, Ludevic's Hubris, it becomes a copy of a creature card exiled with "
     "it, except its name is Olag, Ludevic's Hubris, it's 4/4, and it's a legendary blue and black Zombie in addition "
     "to its other colors and types. Put a number of +1/+1 counters on Olag equal to the number of creature cards "
     "exiled with it.\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Ludevic, Necrogenius"}) {
        deck.addCard(name, "main");
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 28; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (int i = 0; i < 2; ++i) {
        deck.addCard("Test Xantcha", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class LudevicCostExileTest : public movecard_test::MoveCardTestBase<3, QuietRng, QuietUserInterface, ScriptedServer>
{
protected:
    void SetUp() override
    {
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        MoveCardTestBase::SetUp();
    }

    void startGame(bool commander = false, bool automate = true)
    {
        startSeatedGame({.deck = makeDeck(), .commander = commander, .automate = automate});
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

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
};

TEST_F(LudevicCostExileTest, TransformCostExilesAreExiledWithTheCardForTheBackFace)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *ludevic = put(p, "Ludevic, Necrogenius");
    Server_Card *bear = put(p, "Test Bear", ZoneNames::GRAVE);
    ASSERT_NE(ludevic, nullptr);
    ASSERT_NE(bear, nullptr);
    for (const auto &[name, amount] : {std::pair<QString, int>{"u", 2}, {"b", 2}, {"w", 1}}) {
        for (Server_Counter *c : p->getCounters()) {
            if (c->getName() == name) {
                c->setCount(amount);
            }
        }
    }

    Command_ActivateAbility activateCmd;
    activateCmd.set_card_id(ludevic->getId());
    activateCmd.set_ability_index(0);
    activateCmd.set_x(1);
    ResponseContainer rcActivate(0);
    GameEventStorage activateEvents;
    ASSERT_EQ(p->cmdActivateAbility(activateCmd, rcActivate, activateEvents), Response::RespOk);
    Server_Card *token = nullptr;
    for (Server_Card *card : zone(p, ZoneNames::STACK)->getCards()) {
        token = card;
    }
    ASSERT_NE(token, nullptr);

    Command_PayCost payCmd;
    payCmd.set_card_id(token->getId());
    payCmd.set_x(1);
    ResponseContainer rcPay(0);
    GameEventStorage payEvents;
    ASSERT_EQ(p->cmdPayCost(payCmd, rcPay, payEvents), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr) << "the cost asks which creature card to exile";
    GameEventStorage answerEvents;
    ASSERT_EQ(p->answerAltCostPay(*game->getPendingResolve(), {QStringLiteral("c%1").arg(bear->getId())}, answerEvents),
              Response::RespOk);
    ASSERT_EQ(zone(p, ZoneNames::EXILE)->getCards().size(), 1);

    int recorded = 0;
    for (const EffectStatic &entry : game->getEffectStatics()) {
        recorded += entry.exiledWith && entry.sourceCardId == ludevic->getId() && entry.fromCost;
    }
    EXPECT_EQ(recorded, 1) << "Olag reads the cards exiled with it, so the front face's cost exile is recorded";

    Command_ResolveCard resolveCmd;
    resolveCmd.set_card_id(token->getId());
    ResponseContainer rcResolve(0);
    GameEventStorage resolveEvents;
    ASSERT_EQ(p->cmdResolveCard(resolveCmd, rcResolve, resolveEvents), Response::RespOk);
    // Olag copies a creature card exiled with it: the controller picks one (CR 707.9b).
    ASSERT_NE(game->getPendingResolve(), nullptr) << "the copy asks which exiled creature card to copy";
    {
        GameCommand answerCmd;
        auto *answer = answerCmd.MutableExtension(Command_PromptResponse::ext);
        answer->set_prompt_id(game->getPendingResolve()->promptId);
        answer->add_option(0);
        ResponseContainer rcAnswer(0);
        GameEventStorage answerPromptEvents;
        ASSERT_EQ(p->processGameCommand(answerCmd, rcAnswer, answerPromptEvents), Response::RespOk);
    }
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(ludevic->getActiveFace(), QStringLiteral("Olag, Ludevic's Hubris")) << "the card transformed";
    int stillRecorded = 0;
    for (const EffectStatic &entry : game->getEffectStatics()) {
        stillRecorded += entry.exiledWith && entry.sourceCardId == ludevic->getId() && entry.fromCost;
    }
    EXPECT_EQ(stillRecorded, 1) << "the record is still there for Olag to read once the card has turned over";

    // CR 707.9b, 614.1: Olag's transform replacement makes it a copy of the exiled creature card with the stated
    // exceptions, then puts one +1/+1 counter per creature card exiled with it.
    EXPECT_EQ(ludevic->getCopyOf(), QStringLiteral("Test Bear")) << "a copy of the exiled creature card";
    const auto &mods = ludevic->getCopyMods();
    EXPECT_EQ(mods.newName, QStringLiteral("Olag, Ludevic's Hubris"));
    EXPECT_TRUE(mods.setsPower && mods.setsToughness && mods.power == 4 && mods.toughness == 4) << "4/4";
    EXPECT_TRUE(mods.addTypes.contains(QStringLiteral("Legendary")) && mods.addTypes.contains(QStringLiteral("Zombie")))
        << "legendary Zombie in addition to the copied types";
    EXPECT_TRUE(mods.addColors.contains(QStringLiteral("Blue")) && mods.addColors.contains(QStringLiteral("Black")))
        << "blue and black";
    EXPECT_EQ(ludevic->getCounter(ludevic->counterIdForType("+1/+1")), 1) << "one creature card was exiled with it";
}

/// CR 608.2b, 707.9b: with no creature card exiled with it, Olag's copy has nothing to copy and does nothing; the card
/// still transforms, stays a plain Olag with no counters, and the players are not told to copy by hand.
TEST_F(LudevicCostExileTest, TransformWithNoExiledCreatureCardStaysAPlainOlag)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *ludevic = put(p, "Ludevic, Necrogenius");
    Server_Card *bear = put(p, "Test Bear", ZoneNames::GRAVE);
    ASSERT_NE(ludevic, nullptr);
    ASSERT_NE(bear, nullptr);
    for (const auto &[name, amount] : {std::pair<QString, int>{"u", 2}, {"b", 2}, {"w", 1}}) {
        for (Server_Counter *c : p->getCounters()) {
            if (c->getName() == name) {
                c->setCount(amount);
            }
        }
    }

    Command_ActivateAbility activateCmd;
    activateCmd.set_card_id(ludevic->getId());
    activateCmd.set_ability_index(0);
    activateCmd.set_x(1);
    ResponseContainer rcActivate(0);
    GameEventStorage activateEvents;
    ASSERT_EQ(p->cmdActivateAbility(activateCmd, rcActivate, activateEvents), Response::RespOk);
    Server_Card *token = nullptr;
    for (Server_Card *card : zone(p, ZoneNames::STACK)->getCards()) {
        token = card;
    }
    ASSERT_NE(token, nullptr);

    Command_PayCost payCmd;
    payCmd.set_card_id(token->getId());
    payCmd.set_x(1);
    ResponseContainer rcPay(0);
    GameEventStorage payEvents;
    ASSERT_EQ(p->cmdPayCost(payCmd, rcPay, payEvents), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    GameEventStorage answerEvents;
    ASSERT_EQ(p->answerAltCostPay(*game->getPendingResolve(), {QStringLiteral("c%1").arg(bear->getId())}, answerEvents),
              Response::RespOk);
    Server_CardZone *exile = zone(p, ZoneNames::EXILE);
    ASSERT_EQ(exile->getCards().size(), 1);

    // The exiled creature card leaves exile before the transform resolves: nothing is exiled with Ludevic any more.
    {
        CardToMove move;
        move.set_card_id(exile->getCards().first()->getId());
        GameEventStorage ges;
        ASSERT_EQ(p->moveCard(ges, exile, {&move}, zone(p, ZoneNames::HAND), 0, 0), Response::RespOk);
    }
    ASSERT_TRUE(exile->getCards().isEmpty());

    Command_ResolveCard resolveCmd;
    resolveCmd.set_card_id(token->getId());
    ResponseContainer rcResolve(0);
    GameEventStorage resolveEvents;
    EXPECT_EQ(p->cmdResolveCard(resolveCmd, rcResolve, resolveEvents), Response::RespOk);
    bool toldToCopyByHand = false;
    for (const auto *item : resolveEvents.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_GameLogNotice::ext) &&
            QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason())
                .contains(QLatin1String("copy by hand"))) {
            toldToCopyByHand = true;
        }
    }
    EXPECT_FALSE(toldToCopyByHand) << "no 'copy by hand' notice: there was simply nothing to copy";
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(ludevic->getActiveFace(), QStringLiteral("Olag, Ludevic's Hubris")) << "the card transformed";
    EXPECT_TRUE(ludevic->getCopyOf().isEmpty()) << "no copy was made";
    EXPECT_EQ(ludevic->getCounter(ludevic->counterIdForType("+1/+1")), 0) << "no creature card was exiled with it";
}

/// CR 608.2c: every creature card exiled with Olag is one the server can't copy, so the copy is left to the players
/// (with the "copy by hand" notice) but the +1/+1 counters, a later link, still go on; undoing the resolve takes
/// them off again.
TEST_F(LudevicCostExileTest, UncopyableExiledCardsStillGiveTheCountersAndTheNotice)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *ludevic = put(p, "Ludevic, Necrogenius");
    Server_Card *xantcha = put(p, "Test Xantcha", ZoneNames::GRAVE);
    ASSERT_NE(ludevic, nullptr);
    ASSERT_NE(xantcha, nullptr);
    for (const auto &[name, amount] : {std::pair<QString, int>{"u", 2}, {"b", 2}, {"w", 1}}) {
        for (Server_Counter *c : p->getCounters()) {
            if (c->getName() == name) {
                c->setCount(amount);
            }
        }
    }

    Command_ActivateAbility activateCmd;
    activateCmd.set_card_id(ludevic->getId());
    activateCmd.set_ability_index(0);
    activateCmd.set_x(1);
    ResponseContainer rcActivate(0);
    GameEventStorage activateEvents;
    ASSERT_EQ(p->cmdActivateAbility(activateCmd, rcActivate, activateEvents), Response::RespOk);
    Server_Card *token = nullptr;
    for (Server_Card *card : zone(p, ZoneNames::STACK)->getCards()) {
        token = card;
    }
    ASSERT_NE(token, nullptr);

    Command_PayCost payCmd;
    payCmd.set_card_id(token->getId());
    payCmd.set_x(1);
    ResponseContainer rcPay(0);
    GameEventStorage payEvents;
    ASSERT_EQ(p->cmdPayCost(payCmd, rcPay, payEvents), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    GameEventStorage answerEvents;
    ASSERT_EQ(
        p->answerAltCostPay(*game->getPendingResolve(), {QStringLiteral("c%1").arg(xantcha->getId())}, answerEvents),
        Response::RespOk);
    Server_CardZone *exile = zone(p, ZoneNames::EXILE);
    ASSERT_EQ(exile->getCards().size(), 1);

    Command_ResolveCard resolveCmd;
    resolveCmd.set_card_id(token->getId());
    ResponseContainer rcResolve(0);
    GameEventStorage resolveEvents;
    EXPECT_EQ(p->cmdResolveCard(resolveCmd, rcResolve, resolveEvents), Response::RespOk);
    bool toldToCopyByHand = false;
    for (const auto *item : resolveEvents.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_GameLogNotice::ext) &&
            QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason())
                .contains(QLatin1String("copy by hand"))) {
            toldToCopyByHand = true;
        }
    }
    EXPECT_TRUE(toldToCopyByHand) << "the copy alone is left to the players";
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(ludevic->getActiveFace(), QStringLiteral("Olag, Ludevic's Hubris")) << "the card transformed";
    EXPECT_TRUE(ludevic->getCopyOf().isEmpty()) << "no copy was made";
    EXPECT_EQ(ludevic->getCounter(ludevic->counterIdForType("+1/+1")), 1) << "the counter link still happens";

    Command_UndoResolve undoCmd;
    ResponseContainer rcUndo(0);
    GameEventStorage undoEvents;
    ASSERT_EQ(p->cmdUndoResolve(undoCmd, rcUndo, undoEvents), Response::RespOk);
    EXPECT_EQ(ludevic->getCounter(ludevic->counterIdForType("+1/+1")), 0) << "undo takes the counter off again";
    EXPECT_NE(ludevic->getActiveFace(), QStringLiteral("Olag, Ludevic's Hubris")) << "undo turns it back";
}

TEST_F(LudevicCostExileTest, XMin1RefusesAnXOfZero)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *ludevic = put(p, "Ludevic, Necrogenius");
    put(p, "Test Bear", ZoneNames::GRAVE);
    ASSERT_NE(ludevic, nullptr);
    for (const auto &[name, amount] : {std::pair<QString, int>{"u", 2}, {"b", 2}, {"w", 1}}) {
        for (Server_Counter *c : p->getCounters()) {
            if (c->getName() == name) {
                c->setCount(amount);
            }
        }
    }
    Command_ActivateAbility activateCmd;
    activateCmd.set_card_id(ludevic->getId());
    activateCmd.set_ability_index(0);
    activateCmd.set_x(0);
    ResponseContainer rcActivate(0);
    GameEventStorage activateEvents;
    const Response::ResponseCode activated = p->cmdActivateAbility(activateCmd, rcActivate, activateEvents);
    bool refused = activated != Response::RespOk;
    if (!refused) {
        Server_Card *token = nullptr;
        for (Server_Card *card : zone(p, ZoneNames::STACK)->getCards()) {
            token = card;
        }
        ASSERT_NE(token, nullptr);
        Command_PayCost payCmd;
        payCmd.set_card_id(token->getId());
        payCmd.set_x(0);
        ResponseContainer rcPay(0);
        GameEventStorage payEvents;
        refused = p->cmdPayCost(payCmd, rcPay, payEvents) != Response::RespOk;
        if (auto *re = dynamic_cast<Response_PayCost *>(rcPay.getResponseExtension())) {
            refused = refused || re->issues_size() > 0;
        }
    }
    EXPECT_TRUE(refused) << "XMin1 means X can't be zero";
    EXPECT_EQ(zone(p, ZoneNames::GRAVE)->getCards().size(), 1) << "nothing was exiled";
}

} // namespace
