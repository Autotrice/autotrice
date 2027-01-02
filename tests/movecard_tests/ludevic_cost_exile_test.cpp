/** @file ludevic_cost_exile_test.cpp
 *  @brief Issue 4756 (CR 607.2a, 711.4): cards exiled by a cost paid on one face of a double-faced card are exiled with
 * the card, so the other face's `ExiledWithSource` readers find them. Uses the real Ludevic, Necrogenius // Olag
 * script.
 *  Issue 4809 (CR 614.1c, 707.2): a transform line the server can't work out never stops the turn, and a permanent that
 *  is a copy of something else doesn't have its own card's line. Uses the real Moonmist, Village Ironsmith and Delver
 * of Secrets scripts.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_effect_statics.h"
#include "game/server_exiled_with.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_prompt.h"
#include "game/server_stack_service.h"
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
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_deal_combat_damage.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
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

// RNG_Abstract *rng is provided by movecard_rng.cpp (every grouped movecard test links it).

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
    {"moonmist", "Name:Moonmist\n"
                 "ManaCost:1 G\n"
                 "Types:Instant\n"
                 "A:SP$ SetState | Defined$ Valid Creature.Human | Mode$ Transform | SubAbility$ DBCurseNonWolves | "
                 "StackDescription$ SpellDescription | SpellDescription$ Transform all Humans. Prevent all combat "
                 "damage that would be dealt this turn by creatures other than Werewolves and Wolves. (Only "
                 "double-faced cards can be transformed.)\n"
                 "SVar:DBCurseNonWolves:DB$ Effect | ReplacementEffects$ RPrevent\n"
                 "SVar:RPrevent:Event$ DamageDone | Prevent$ True | IsCombat$ True | ActiveZones$ Command | "
                 "ValidSource$ Creature.nonWerewolf+nonWolf | Description$ Prevent all combat damage that would be "
                 "dealt this turn by creatures other than Werewolves and Wolves.\n"
                 "SVar:NeedsToPlay:Human.YouCtrl+CanTransform\n"
                 "AI:RemoveDeck:All\n"
                 "Oracle:Transform all Humans. Prevent all combat damage that would be dealt this turn by creatures "
                 "other than Werewolves and Wolves. (Only double-faced cards can be transformed.)\n"},
    {"delver_of_secrets_insectile_aberration",
     "Name:Delver of Secrets\n"
     "ManaCost:U\n"
     "Types:Creature Human Wizard\n"
     "PT:1/1\n"
     "T:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ TrigPeek | "
     "TriggerDescription$ At the beginning of your upkeep, look at the top card of your library. You may reveal that "
     "card. If an instant or sorcery card is revealed this way, transform CARDNAME.\n"
     "SVar:TrigPeek:DB$ PeekAndReveal | PeekAmount$ 1 | RevealOptional$ True | RememberRevealed$ True | AILogic$ "
     "InstantOrSorcery | SubAbility$ DBTransform\n"
     "SVar:DBTransform:DB$ SetState | Defined$ Self | Mode$ Transform | ConditionDefined$ Remembered | "
     "ConditionPresent$ Card.Instant,Card.Sorcery | ConditionCompare$ EQ1 | SubAbility$ DBCleanup\n"
     "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"
     "DeckHints:Type$Instant|Sorcery\n"
     "AlternateMode:DoubleFaced\n"
     "Oracle:At the beginning of your upkeep, look at the top card of your library. You may reveal that card. If an "
     "instant or sorcery card is revealed this way, transform Delver of Secrets.\n"
     "\n"
     "ALTERNATE\n"
     "\n"
     "Name:Insectile Aberration\n"
     "ManaCost:no cost\n"
     "Colors:blue\n"
     "Types:Creature Human Insect\n"
     "PT:3/2\n"
     "K:Flying\n"
     "Oracle:Flying\n"},
    {"village_ironsmith_ironfang", "Name:Village Ironsmith\n"
                                   "ManaCost:1 R\n"
                                   "Types:Creature Human Werewolf\n"
                                   "PT:1/1\n"
                                   "K:First Strike\n"
                                   "T:Mode$ Phase | Phase$ Upkeep | WerewolfTransformCondition$ True | TriggerZones$ "
                                   "Battlefield | Execute$ TrigTransform | TriggerDescription$ At the beginning of "
                                   "each upkeep, if no spells were cast last turn, transform CARDNAME.\n"
                                   "SVar:TrigTransform:DB$ SetState | Defined$ Self | Mode$ Transform\n"
                                   "AlternateMode:DoubleFaced\n"
                                   "Oracle:First strike\\nAt the beginning of each upkeep, if no spells were cast last "
                                   "turn, transform Village Ironsmith.\n"
                                   "\n"
                                   "ALTERNATE\n"
                                   "\n"
                                   "Name:Ironfang\n"
                                   "ManaCost:no cost\n"
                                   "Colors:red\n"
                                   "Types:Creature Werewolf\n"
                                   "PT:3/1\n"
                                   "K:First Strike\n"
                                   "T:Mode$ Phase | Phase$ Upkeep | WerewolfUntransformCondition$ True | TriggerZones$ "
                                   "Battlefield | Execute$ TrigTransform | TriggerDescription$ At the beginning of "
                                   "each upkeep, if a player cast two or more spells last turn, transform CARDNAME.\n"
                                   "SVar:TrigTransform:DB$ SetState | Defined$ Self | Mode$ Transform\n"
                                   "Oracle:First strike\\nAt the beginning of each upkeep, if a player cast two or "
                                   "more spells last turn, transform Ironfang.\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Ludevic, Necrogenius", "Moonmist", "Delver of Secrets", "Village Ironsmith"}) {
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

    /// Resolves @p card on player 0's stack and keeps the reasons of the log notices it sent.
    Response::ResponseCode resolve(const Server_Card *card)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        asJudgeIfBuried(players[0], cmd.card_id(), ges);
        const Response::ResponseCode code = players[0]->cmdResolveCard(cmd, rc, ges);
        keepNotices(ges);
        return code;
    }

    void keepNotices(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                notices.append(QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason()));
            }
        }
    }

    int noticed(const QString &text) const
    {
        return static_cast<int>(notices.filter(text).size());
    }

    Response::ResponseCode undo()
    {
        ResponseContainer rc(0);
        GameEventStorage ges;
        return players[0]->cmdUndoResolve(Command_UndoResolve(), rc, ges);
    }

    /// Answers the open question of player 0 with its first option (with none when it only shows cards).
    void answerFirst()
    {
        GameCommand command;
        auto *answer = command.MutableExtension(Command_PromptResponse::ext);
        answer->set_prompt_id(game->getPendingResolve()->promptId);
        const PromptSpec &spec = game->getPendingResolve()->spec;
        if (spec.kind != PromptSpec::PickCards || spec.max > 0) {
            answer->add_option(0);
        }
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(players[0]->processGameCommand(command, rc, ges), Response::RespOk);
        keepNotices(ges);
    }

    /// @p attacker attacks player 1, unblocked, and deals its combat damage.
    void attackUnblocked(const Server_Card *attacker)
    {
        ResponseContainer rc(0);
        GameEventStorage ges;
        game->turn().setActivePhase(5); // declare attackers
        Command_DeclareAttacker declare;
        declare.set_card_id(attacker->getId());
        declare.set_defender_player_id(players[1]->getPlayerId());
        ASSERT_EQ(players[0]->cmdDeclareAttacker(declare, rc, ges), Response::RespOk);
        Command_ConfirmCombat confirm;
        confirm.set_step(Command_ConfirmCombat::ATTACKERS);
        ASSERT_EQ(players[0]->cmdConfirmCombat(confirm, rc, ges), Response::RespOk);
        game->turn().setActivePhase(6); // declare blockers
        confirm.set_step(Command_ConfirmCombat::BLOCKERS);
        ASSERT_EQ(players[1]->cmdConfirmCombat(confirm, rc, ges), Response::RespOk);
        ASSERT_EQ(players[0]->cmdDealCombatDamage(Command_DealCombatDamage(), rc, ges), Response::RespOk);
    }

    /// Goes to player 0's next turn (an upkeep triggers once a turn) and resolves the one trigger it offers, revealing
    /// the instant on top of the library.
    void resolveDelverUpkeep()
    {
        Server_CardZone *deck = zone(players[0], ZoneNames::DECK);
        for (Server_CardZone *from : {deck, zone(players[0], ZoneNames::HAND)}) {
            const QList<Server_Card *> cards = from->getCards();
            for (int i = 0; i < cards.size() && deck->getCards().first()->getName() != "Moonmist"; ++i) {
                if (cards[i]->getName() == "Moonmist") {
                    CardToMove move;
                    move.set_card_id(from == deck ? i : cards[i]->getId());
                    GameEventStorage ges;
                    ASSERT_EQ(players[0]->moveCard(ges, from, {&move}, deck, 0, 0), Response::RespOk);
                    break;
                }
            }
        }
        ASSERT_EQ(deck->getCards().first()->getName(), "Moonmist");
        QList<int> before; // Ludevic's mill trigger
        for (const Server_Card *card : zone(players[0], ZoneNames::STACK)->getCards()) {
            before.append(card->getId());
        }
        do {
            game->turn().nextTurn(true);
        } while (game->turn().getActivePlayer() != players[0]->getPlayerId());
        if (game->turn().getActivePhase() < 1) {
            game->turn().setActivePhase(1);
        }
        QList<Server_Card *> offered = zone(players[0], ZoneNames::STACK)->getCards();
        offered.removeIf([&](Server_Card *card) { return before.contains(card->getId()); });
        ASSERT_EQ(offered.size(), 1) << "Delver's upkeep trigger, in phase " << game->turn().getActivePhase();
        ASSERT_EQ(resolve(offered.first()), Response::RespOk) << notices.join('\n').toStdString();
        while (game->getPendingResolve()) {
            const QString question = game->getPendingResolve()->spec.text;
            ASSERT_TRUE(question.contains(QLatin1String("top"))) // the look at the card, then whether to reveal it
                << "only Delver's own questions are asked: " << question.toStdString();
            ASSERT_NO_FATAL_FAILURE(answerFirst());
        }
    }

    QStringList notices; ///< the reason of every log notice `resolve` and `answerFirst` saw
};

const char *kOlag = "Olag, Ludevic's Hubris";
const char *kLeftToThePlayers = "As this creature transforms into Olag, Ludevic's Hubris";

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

    // CR 405.5: the enters trigger from put() reaches the stack above the ability, so it resolves first.
    const QList<Server_Card *> stacked = zone(p, ZoneNames::STACK)->getCards();
    for (Server_Card *entry : stacked) {
        if (entry != token) {
            Command_ResolveCard etbCmd;
            etbCmd.set_card_id(entry->getId());
            ResponseContainer rcEtb(0);
            GameEventStorage etbEvents;
            ASSERT_EQ(p->cmdResolveCard(etbCmd, rcEtb, etbEvents), Response::RespOk);
        }
    }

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
        if (entry.exiledWith && entry.sourceCardId == ludevic->getId() && entry.fromCost) {
            ++stillRecorded;
            EXPECT_EQ(entry.exiledByCard, QStringLiteral("Ludevic, Necrogenius")) << "both faces are this one card";
        }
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
    // Olag's own text finds it; the text he has as a copy of the bear is another card's.
    const auto olag = server.library.find("Olag, Ludevic's Hubris");
    ASSERT_TRUE(olag);
    EXPECT_EQ(serverrules::exiledWithHost(game, server.library, ludevic, &olag.script->faces[olag.face]),
              QSet<const Server_Card *>{bear});
    EXPECT_EQ(serverrules::exiledWithHost(game, server.library, ludevic), QSet<const Server_Card *>());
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

    // CR 405.5: the enters trigger from put() reaches the stack above the ability, so it resolves first.
    const QList<Server_Card *> stacked = zone(p, ZoneNames::STACK)->getCards();
    for (Server_Card *entry : stacked) {
        if (entry != token) {
            Command_ResolveCard etbCmd;
            etbCmd.set_card_id(entry->getId());
            ResponseContainer rcEtb(0);
            GameEventStorage etbEvents;
            ASSERT_EQ(p->cmdResolveCard(etbCmd, rcEtb, etbEvents), Response::RespOk);
        }
    }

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
    asJudgeIfBuried(p, resolveCmd.card_id(), resolveEvents);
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

/// Ludevic's cost exiles cards and none was ever paid, so what Olag copies can't be worked out. It turns over
/// all the same, with a notice, and so do the Human planned before it and the rest of Moonmist.
TEST_F(LudevicCostExileTest, ALineThatCantBeWorkedOutStopsNeitherTheOthersNorTheRestOfTheEffect)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *ironsmith = put(p, "Village Ironsmith");
    Server_Card *ludevic = put(p, "Ludevic, Necrogenius");
    Server_Card *bear = put(p, "Test Bear");
    ASSERT_TRUE(ironsmith && ludevic && bear);
    const QList<Server_Card *> table = zone(p, ZoneNames::TABLE)->getCards();
    ASSERT_LT(table.indexOf(ironsmith), table.indexOf(ludevic)) << "the Ironsmith is planned first";

    ASSERT_EQ(resolve(put(p, "Moonmist", ZoneNames::STACK)), Response::RespOk) << notices.join('\n').toStdString();
    EXPECT_EQ(ironsmith->getActiveFace(), "Ironfang");
    EXPECT_EQ(ludevic->getActiveFace(), kOlag);
    EXPECT_TRUE(ludevic->getCopyOf().isEmpty());
    EXPECT_EQ(ludevic->getCounter(ludevic->counterIdForType("+1/+1")), 0);
    EXPECT_EQ(noticed(kLeftToThePlayers), 1) << notices.join('\n').toStdString();
    EXPECT_EQ(game->getEffectStatics().size(), 1) << "the damage prevention";

    ASSERT_EQ(undo(), Response::RespOk);
    EXPECT_NE(ironsmith->getActiveFace(), "Ironfang");
    EXPECT_NE(ludevic->getActiveFace(), kOlag);
    EXPECT_TRUE(game->getEffectStatics().isEmpty());

    ASSERT_EQ(resolve(put(p, "Moonmist", ZoneNames::STACK)), Response::RespOk);
    ASSERT_NO_FATAL_FAILURE(attackUnblocked(bear));
    EXPECT_EQ(players[1]->getLifeTotal(), 40) << "the Bear's combat damage is prevented";
}

/// The same with nothing else to turn over: the only subject keeps its turn too.
TEST_F(LudevicCostExileTest, ALineThatCantBeWorkedOutDoesntStopTheOnlyPermanentThatTurns)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *ludevic = put(p, "Ludevic, Necrogenius");
    Server_Card *bear = put(p, "Test Bear");
    ASSERT_TRUE(ludevic && bear);

    ASSERT_EQ(resolve(put(p, "Moonmist", ZoneNames::STACK)), Response::RespOk) << notices.join('\n').toStdString();
    EXPECT_EQ(ludevic->getActiveFace(), kOlag);
    EXPECT_EQ(noticed(kLeftToThePlayers), 1) << notices.join('\n').toStdString();

    ASSERT_EQ(undo(), Response::RespOk);
    EXPECT_NE(ludevic->getActiveFace(), kOlag);
    EXPECT_TRUE(game->getEffectStatics().isEmpty());

    ASSERT_EQ(resolve(put(p, "Moonmist", ZoneNames::STACK)), Response::RespOk);
    ASSERT_NO_FATAL_FAILURE(attackUnblocked(bear));
    EXPECT_EQ(players[1]->getLifeTotal(), 40) << "the Bear's combat damage is prevented";
}

/// CR 707.2: a copy of the card itself has the text, so its line is read (and here left to the players).
TEST_F(LudevicCostExileTest, ACopyOfItsOwnCardStillHasTheLine)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *ludevic = put(p, "Ludevic, Necrogenius");
    ASSERT_NE(ludevic, nullptr);
    ludevic->setCopyOf(ludevic->getName()); // as the copy of a permanent spell is marked

    ASSERT_EQ(resolve(put(p, "Moonmist", ZoneNames::STACK)), Response::RespOk) << notices.join('\n').toStdString();
    EXPECT_EQ(ludevic->getActiveFace(), kOlag);
    EXPECT_EQ(noticed(kLeftToThePlayers), 1) << notices.join('\n').toStdString();
}

/// CR 707.2: Olag as a copy of Delver of Secrets has Delver's text, not its own. Delver's ability turns it to
/// the other side and back; coming back asks for no new copy and adds no counters.
TEST_F(LudevicCostExileTest, OlagAsACopyOfDelverDoesntCopyAgainWhenItTurnsBack)
{
    startGame();
    game->turn().setActivePhase(3); // main phase: this turn's upkeep is over
    Server_Player *p = players[0];
    Server_Card *ludevic = put(p, "Ludevic, Necrogenius");
    Server_Card *delver = put(p, "Delver of Secrets", ZoneNames::GRAVE);
    ASSERT_TRUE(ludevic && delver);
    for (const auto &[name, amount] : {std::pair<QString, int>{"u", 2}, {"b", 2}, {"w", 1}}) {
        for (Server_Counter *c : p->getCounters()) {
            if (c->getName() == name) {
                c->setCount(amount);
            }
        }
    }
    {
        ResponseContainer rc(0);
        GameEventStorage ges;
        Command_ActivateAbility activate;
        activate.set_card_id(ludevic->getId());
        activate.set_ability_index(0);
        activate.set_x(1);
        ASSERT_EQ(p->cmdActivateAbility(activate, rc, ges), Response::RespOk);
    }
    // The mill triggers of putting Ludevic down by hand may wait on the stack too: the ability is the last one.
    Server_Card *ability = zone(p, ZoneNames::STACK)->getCards().last();
    {
        ResponseContainer rc(0);
        GameEventStorage ges;
        Command_PayCost pay;
        pay.set_card_id(ability->getId());
        pay.set_x(1);
        ASSERT_EQ(p->cmdPayCost(pay, rc, ges), Response::RespOk);
        ASSERT_NE(game->getPendingResolve(), nullptr);
        ASSERT_EQ(p->answerAltCostPay(*game->getPendingResolve(), {QStringLiteral("c%1").arg(delver->getId())}, ges),
                  Response::RespOk);
    }
    ASSERT_EQ(resolve(ability), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr) << "which exiled creature card to copy";
    ASSERT_NO_FATAL_FAILURE(answerFirst());
    ASSERT_EQ(ludevic->getActiveFace(), kOlag);
    ASSERT_EQ(ludevic->getCopyOf(), "Delver of Secrets");
    const int counterId = ludevic->counterIdForType("+1/+1");
    ASSERT_EQ(ludevic->getCounter(counterId), 1);
    notices.clear();

    ASSERT_NO_FATAL_FAILURE(resolveDelverUpkeep());
    ASSERT_NE(ludevic->getActiveFace(), kOlag) << "turned to the other side";
    ASSERT_NO_FATAL_FAILURE(resolveDelverUpkeep());
    EXPECT_EQ(ludevic->getActiveFace(), kOlag) << "and back";
    EXPECT_EQ(ludevic->getCopyOf(), "Delver of Secrets");
    EXPECT_EQ(ludevic->getCounter(counterId), 1) << "no new counters";
    EXPECT_EQ(noticed(kLeftToThePlayers), 0) << "it doesn't have that text";

    ASSERT_EQ(undo(), Response::RespOk);
    EXPECT_NE(ludevic->getActiveFace(), kOlag);
    EXPECT_EQ(ludevic->getCopyOf(), "Delver of Secrets");
    EXPECT_EQ(ludevic->getCounter(counterId), 1);
}

} // namespace
